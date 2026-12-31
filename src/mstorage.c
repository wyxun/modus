/**
 * @file mstorage.c
 * @brief Restore, save and reset independent Flash-backed RAM mirrors.
 * @author MODUS contributors
 * @date 2026-12-31
 */
#include "mstorage.h"
#include "mdebug/util_debug.h"
#include <string.h>

/* Clock requests a foreground comparison, never an unconditional save. */
enum {
    MSTORAGE_CHECK_DIRTY = Modus_Event03,
    /* Blank records must never authorize recovery of a failed lock. */
    MSTORAGE_INITIAL_SAVE = Modus_Event04,
};

static const modus_interface_t s_tInterface;

/* Only the startup binding is global. Each instance snapshots its device. */
static mdi_flash_t *s_ptDefaultFlash = NULL;

/** @brief Supply the device for subsequent Init calls.
 * @param ptFlash Board Flash device, or NULL. @return None. */
void mstorage_SetDefaultFlash(void *ptFlash)
{
    s_ptDefaultFlash = (mdi_flash_t *)ptFlash;
}

/** @brief Compute the CRC-16/MODBUS payload checksum.
 * @param pchData Bytes to include. @param hwLen Byte count.
 * @return Checksum after processing these bytes. */
static uint16_t mstorage_CalculateCrc16(const uint8_t *pchData,
                                        uint16_t hwLen)
{
    uint16_t hwCrc = 0xFFFFU;
    for (uint16_t i = 0U; i < hwLen; ++i) {
        hwCrc ^= (uint16_t)pchData[i];
        for (uint8_t j = 0U; j < 8U; ++j) {
            if ((hwCrc & 1U) != 0U) {
                hwCrc = (uint16_t)((hwCrc >> 1U) ^ 0xA001U);
            } else {
                hwCrc >>= 1U;
            }
        }
    }
    return hwCrc;
}

/** @brief Prevent an erase if the full update cannot be issued.
 * @param ptDev Flash binding. @return True for complete devices. */
static bool mstorage_HasOps(const mdi_flash_t *ptDev)
{
    return ptDev != NULL && ptDev->fnRead != NULL &&
           ptDev->fnWrite != NULL && ptDev->fnErase != NULL &&
           ptDev->fnUnlock != NULL && ptDev->fnLock != NULL;
}

/** @brief Verify the staged read cannot overwrite the live RAM mirror.
 * @param ptCfg Valid storage configuration. @return True for safe staging. */
static bool mstorage_HasReadBuffer(const mstorage_cfg_t *ptCfg)
{
    const mstorage_data_t *ptObj = ptCfg->ptStorageObject;
    const uint32_t wSize = (uint32_t)ptObj->hwStorageLength + 2U;
    if (ptCfg->pchReadBuffer == NULL) {
        return ptCfg->wReadBufferSize == 0U &&
               wSize <= MSTORAGE_LOCAL_READ_SIZE;
    }
    const uintptr_t wRam = (uintptr_t)ptObj->pchStorageStartAddr;
    const uintptr_t wBuffer = (uintptr_t)ptCfg->pchReadBuffer;
    if (ptCfg->wReadBufferSize < wSize) {
        return false;
    }
    return wBuffer > wRam ? wBuffer - wRam >= wSize :
                            wRam - wBuffer >= ptCfg->wReadBufferSize;
}

/** @brief Restore only the exact bytes that passed the CRC check.
 * @param ptThis Storage instance. @param pbBlank True for erased Flash.
 * @return MODUS_EFAIL on incomplete I/O, MODUS_EIO on bad CRC, else zero. */
static int mstorage_Load(mstorage_t *ptThis, bool *pbBlank)
{
    const mstorage_data_t *ptObj = &ptThis->tStorageObject;
    const uint32_t wSize = (uint32_t)ptObj->hwStorageLength + 2U;
    uint8_t achLocal[MSTORAGE_LOCAL_READ_SIZE] = {0};
    uint8_t *pchRead = ptThis->pchReadBuffer != NULL ?
                       ptThis->pchReadBuffer : achLocal;
    const int32_t nRead = mdi_flash_Read(ptObj->ptFlash,
        ptObj->wFlashAddr, pchRead, wSize);
    if (nRead != 0 && nRead != (int32_t)wSize) {
        MLOGF(E, "MStorage: Read failed (%d).\n", (int)nRead);
        return MODUS_EFAIL;
    }

    *pbBlank = true;
    for (uint32_t i = 0U; i < wSize; ++i) {
        if (pchRead[i] != 0xFFU) {
            *pbBlank = false;
            break;
        }
    }
    if (*pbBlank) {
        return MODUS_SUCCESS;
    }
    const uint16_t hwCrc = mstorage_CalculateCrc16(
        pchRead, ptObj->hwStorageLength);
    const uint16_t hwStored = (uint16_t)(pchRead[wSize - 2U] |
                               ((uint16_t)pchRead[wSize - 1U] << 8U));
    if (hwCrc != hwStored) {
        MLOG(E, "MStorage: CRC mismatch, keeping RAM.\n");
        return MODUS_EIO;
    }
    memcpy(ptObj->pchStorageStartAddr, pchRead, wSize);
    ptThis->hwLastCrc = hwCrc;
    ptThis->bRetrySave = false;
    return MODUS_SUCCESS;
}

/** @brief Propagate controller state on failure or successful recovery only.
 * @param ptFlash Shared board descriptor.
 * @param bFailed True if no I/O is safe until an explicit relock succeeds.
 * @note The registry is immutable here. Only foreground callbacks use this
 * state. Keep the last error until each record has performed its own I/O. */
static void mstorage_SetLockFailure(const mdi_flash_t *ptFlash, bool bFailed)
{
    for (const modus_base_t *it = mbase_First(); it; it = it->ptNext) {
        if (it->ptInterface != &s_tInterface) {
            continue;
        }
        mstorage_t *ptPeer = (mstorage_t *)it->wParent;
        if (ptPeer->tStorageObject.ptFlash == ptFlash) {
            ptPeer->bLockFailed = bFailed;
            if (bFailed) {
                ptPeer->nLastError = MODUS_EIO;
            }
        }
    }
}

/** @brief Erase or replace a record and always relock after unlocking.
 * @param ptThis Storage instance. @param bReset Leave Flash erased.
 * @param hwCrc Payload checksum for a save, ignored on reset.
 * @return MODUS_EINVAL for a lost operation, MODUS_EIO on Flash failure. */
static int mstorage_Write(mstorage_t *ptThis, bool bReset, uint16_t hwCrc)
{
    const mstorage_data_t *ptObj = &ptThis->tStorageObject;
    mdi_flash_t *ptFlash = ptObj->ptFlash;
    const uint32_t wSize = (uint32_t)ptObj->hwStorageLength + 2U;
    if (!mstorage_HasOps(ptFlash)) {
        return MODUS_EINVAL;
    }
    if (ptThis->bLockFailed) {
        /* An explicit command must restore a known state before any erase. */
        if (mdi_flash_Lock(ptFlash) < 0) {
            return MODUS_EIO;
        }
        mstorage_SetLockFailure(ptFlash, false);
    }
    if (mdi_flash_Unlock(ptFlash) < 0) {
        return MODUS_EIO;
    }
    int32_t nResult = mdi_flash_Erase(ptFlash, ptObj->wFlashAddr, wSize);
    if (nResult >= 0 && !bReset) {
        uint8_t *pchRam = ptObj->pchStorageStartAddr;
        pchRam[wSize - 2U] = (uint8_t)(hwCrc & 0xFFU);
        pchRam[wSize - 1U] = (uint8_t)(hwCrc >> 8U);
        nResult = mdi_flash_Write(ptFlash, ptObj->wFlashAddr, pchRam, wSize);
        if (nResult > 0 && nResult != (int32_t)wSize) {
            nResult = MODUS_EIO;
        }
    }
    const int32_t nLock = mdi_flash_Lock(ptFlash);
    if (nLock < 0) {
        mstorage_SetLockFailure(ptFlash, true);
    }
    if (nResult < 0 || nLock < 0) {
        MLOGF(E, "MStorage: Flash update failed (%d/%d).\n",
              (int)nResult, (int)nLock);
        return MODUS_EIO;
    }

    if (!bReset) {
        ptThis->hwLastCrc = hwCrc;
        ptThis->bAutoSaveSuspended = false;
    }
    return MODUS_SUCCESS;
}

/** @brief Run all RAM, CRC and Flash operations in foreground context.
 * @param wObjectAddr Registered instance. @return Operation status. */
static int mstorage_Run(uintptr_t wObjectAddr)
{
    mstorage_t *ptThis = (mstorage_t *)wObjectAddr;
    if (ptThis == NULL) {
        return MODUS_EINVAL;
    }
    const uint32_t wEvent = mbase_EventPend(&ptThis->tBase);
    if (ptThis->bLockFailed &&
        (wEvent & (Event_Storage | Event_ResetDefault)) == 0U) {
        return ptThis->nLastError;
    }
    if ((wEvent & Event_ResetDefault) != 0U) {
        /* A tick during erase can leave another check pending. It cannot
         * cancel the reset, even if RAM changes before the next pass. */
        ptThis->bAutoSaveSuspended = true;
        ptThis->bRetrySave = false;
        ptThis->nLastError = mstorage_Write(ptThis, true, 0U);
        return ptThis->nLastError;
    }

    const bool bSave = (wEvent & (Event_Storage | MSTORAGE_INITIAL_SAVE)) != 0U;
    const bool bLoad = (wEvent & Event_GetData) != 0U;
    const bool bCheck = (wEvent & MSTORAGE_CHECK_DIRTY) != 0U &&
                        !ptThis->bAutoSaveSuspended && !bLoad;
    if (bSave || bCheck) {
        const mstorage_data_t *ptObj = &ptThis->tStorageObject;
        const uint16_t hwCrc = mstorage_CalculateCrc16(
            ptObj->pchStorageStartAddr, ptObj->hwStorageLength);
        if (bSave || ptThis->bRetrySave || hwCrc != ptThis->hwLastCrc) {
            ptThis->nLastError = mstorage_Write(ptThis, false, hwCrc);
            /* Erase can succeed before a failed write of unchanged RAM. */
            ptThis->bRetrySave = ptThis->nLastError != MODUS_SUCCESS;
            if (ptThis->bRetrySave) {
                return ptThis->nLastError;
            }
        }
    }
    if (bLoad) {
        bool bBlank = false;
        ptThis->nLastError = mstorage_Load(ptThis, &bBlank);
        return ptThis->nLastError;
    }
    return MODUS_SUCCESS;
}

/** @brief Post a coalescing check every N ticks, independent of record size.
 * @param wObjectAddr Registered storage instance. @return Post status. */
static int mstorage_Clock(uintptr_t wObjectAddr)
{
    mstorage_t *ptThis = (mstorage_t *)wObjectAddr;
    if (ptThis == NULL) {
        return MODUS_EINVAL;
    }
    if (ptThis->hwStorageTimeOut == 0U) {
        return MODUS_SUCCESS;
    }
    if (ptThis->wTimer > 1U) {
        --ptThis->wTimer;
        return MODUS_SUCCESS;
    }
    ptThis->wTimer = ptThis->hwStorageTimeOut;
    return mbase_EventPost(ptThis->tBase.wId, MSTORAGE_CHECK_DIRTY);
}

static const modus_interface_t s_tInterface = {
    .Run = mstorage_Run,
    .Clock = mstorage_Clock,
};

/** @brief Publish a storage instance only after its initial Flash read.
 * @param wObjectAddr Storage object. @param wObjectCfgAddr Configuration.
 * @return Storage or registration status. */
int mstorage_Init(uintptr_t wObjectAddr, uintptr_t wObjectCfgAddr)
{
    mstorage_t *ptThis = (mstorage_t *)wObjectAddr;
    const mstorage_cfg_t *ptCfg = (const mstorage_cfg_t *)wObjectCfgAddr;
    if (ptThis == NULL || ptCfg == NULL) {
        return MODUS_EINVAL;
    }

    const uint32_t wId = ptCfg->wId == 0U ? MODUS_STORAGE : ptCfg->wId;
    int32_t nRet = mbase_CanRegister(&ptThis->tBase, wId);
    if (nRet != MODUS_SUCCESS) {
        return nRet;
    }

    const mstorage_data_t *ptObj = ptCfg->ptStorageObject;
    if (ptObj == NULL || ptObj->pchStorageStartAddr == NULL ||
        ptObj->hwStorageLength == 0U ||
        ptObj->wFlashAddr > UINT32_MAX - ptObj->hwStorageLength - 1U) {
        return MODUS_EINVAL;
    }
    mdi_flash_t *ptFlash = ptObj->ptFlash != NULL ? ptObj->ptFlash :
                           s_ptDefaultFlash;
    if (ptFlash == NULL) {
        return MODUS_ENODEV;
    }

    if (!mstorage_HasOps(ptFlash) || !mstorage_HasReadBuffer(ptCfg)) {
        return MODUS_EINVAL;
    }

    ptThis->tStorageObject = *ptObj;
    ptThis->tStorageObject.ptFlash = ptFlash;
    ptThis->pchReadBuffer = ptCfg->pchReadBuffer;
    ptThis->hwStorageTimeOut = ptCfg->hwStorageTimeOut;
    ptThis->wTimer = ptCfg->hwStorageTimeOut;
    ptThis->hwLastCrc = 0U;
    ptThis->bAutoSaveSuspended = false;
    ptThis->bRetrySave = false;
    ptThis->bLockFailed = false;
    bool bBlank = false;
    ptThis->nLastError = mstorage_Load(ptThis, &bBlank);
    if (ptThis->nLastError != MODUS_SUCCESS) {
        if (ptThis->nLastError != MODUS_EIO) {
            return ptThis->nLastError;
        }
        /* Do not silently replace a bad record with unchanged defaults. */
        ptThis->hwLastCrc = mstorage_CalculateCrc16(
            ptObj->pchStorageStartAddr, ptObj->hwStorageLength);
    }

    const modus_base_cfg_t tBaseCfg = {
        .wId = wId,
        .wParent = wObjectAddr,
        .ptInterface = &s_tInterface,
    };
    nRet = mbase_Init(&ptThis->tBase, &tBaseCfg);
    if (nRet == MODUS_SUCCESS && bBlank) {
        return mbase_EventPost(wId, MSTORAGE_INITIAL_SAVE);
    }
    return nRet;
}
