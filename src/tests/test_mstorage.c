/**
 * @file test_mstorage.c
 * @brief Exercise Flash initialization and scheduling using memory devices.
 * @author Codex
 * @date 2026-12-31
 */
#include "modus.h"
#include "mstorage.h"
#include <assert.h>
#include <string.h>

#ifdef NDEBUG
#error "Storage tests require active assertions."
#endif

enum { SECOND_ID = MODUS_STORAGE + 1, EXTRA_ID = MODUS_STORAGE + 2 };

typedef struct {
    uint8_t achData[UINT16_MAX + 2U];
    uint32_t wReads;
    uint32_t wWrites;
    uint32_t wErases;
    uint32_t wLocks;
    bool bReadError;
    bool bShortRead;
    bool bCorruptRead;
    bool bClockOnErase;
    bool bWriteError;
    bool bLockError;
    bool bUnlocked;
    bool bErased;
} test_flash_t;

/** @brief Require unlocking before every erase or write.
 * @param pDevice Memory Flash. @return Success. */
static int32_t test_Unlock(void *pDevice)
{
    test_flash_t *ptDev = pDevice;
    assert(!ptDev->bUnlocked);
    ptDev->bUnlocked = true;
    ptDev->bErased = false;
    return 0;
}

/** @brief Check that every operation ends by locking the device.
 * @param pDevice Memory Flash. @return Driver status. */
static int32_t test_Lock(void *pDevice)
{
    test_flash_t *ptDev = pDevice;
    assert(ptDev->bUnlocked);
    ++ptDev->wLocks;
    if (ptDev->bLockError) {
        return MODUS_EIO;
    }
    ptDev->bUnlocked = false;
    return 0;
}

/** @brief Erase a writable range.
 * @param pDevice Memory Flash. @param wAddr Byte address.
 * @param wLen Byte count. @return Success. */
static int32_t test_Erase(void *pDevice, uint32_t wAddr, uint32_t wLen)
{
    test_flash_t *ptDev = pDevice;
    assert(ptDev->bUnlocked && wAddr + wLen <= sizeof(ptDev->achData));
    ++ptDev->wErases;
    if (ptDev->bClockOnErase) {
        modus_Clock();
    }
    memset(&ptDev->achData[wAddr], 0xFF, wLen);
    ptDev->bErased = true;
    return 0;
}

/** @brief Require erase before write, including on retries.
 * @param pDevice Memory Flash. @param wAddr Byte address.
 * @param pchData Record. @param wLen Byte count. @return Driver status. */
static int32_t test_Write(void *pDevice, uint32_t wAddr,
                          const uint8_t *pchData, uint32_t wLen)
{
    test_flash_t *ptDev = pDevice;
    assert(ptDev->bUnlocked && ptDev->bErased);
    assert(wAddr + wLen <= sizeof(ptDev->achData));
    ++ptDev->wWrites;
    if (ptDev->bWriteError) {
        return MODUS_EIO;
    }
    memcpy(&ptDev->achData[wAddr], pchData, wLen);
    return (int32_t)wLen;
}

/** @brief Emulate a board read with optional I/O failure.
 * @param pDevice Memory Flash. @param wAddr Byte address.
 * @param pchData Destination. @param wLen Byte count.
 * @return Status or transferred byte count. */
static int32_t test_Read(void *pDevice, uint32_t wAddr,
                         uint8_t *pchData, uint32_t wLen)
{
    test_flash_t *ptDev = pDevice;
    assert(!ptDev->bUnlocked && wAddr + wLen <= sizeof(ptDev->achData));
    ++ptDev->wReads;
    if (ptDev->bReadError || ptDev->bShortRead) {
        assert(wLen > 6U);
        memcpy(pchData, &ptDev->achData[wAddr], 6U);
        return ptDev->bReadError ? MODUS_EIO : 6;
    }
    memcpy(pchData, &ptDev->achData[wAddr], wLen);
    if (ptDev->bCorruptRead) {
        pchData[1] ^= 1U;
    }
    return wLen > 64U ? (int32_t)wLen : 0;
}

/** @brief Bind a test device to the public Flash interface.
 * @param ptDev Flash backing store. @return Device descriptor. */
static mdi_flash_t test_Device(test_flash_t *ptDev)
{
    return (mdi_flash_t){
        .pPriv = ptDev, .fnRead = test_Read, .fnWrite = test_Write,
        .fnErase = test_Erase, .fnUnlock = test_Unlock, .fnLock = test_Lock,
    };
}

/* CRC-16/MODBUS check vector, low byte first. */
static const uint8_t s_achRecord[] = {
    '1', '2', '3', '4', '5', '6', '7', '8', '9', 0x37U, 0x4BU,
};
static uint8_t s_achDefaults[11] = "123456789";
static uint8_t s_achSecond[11];
static mdi_flash_t s_tExplicit;
static const mstorage_data_t s_tPrimaryData = {
    .pchStorageStartAddr = s_achDefaults,
    .hwStorageLength = 9U,
};
static const mstorage_data_t s_tSecondData = {
    .ptFlash = &s_tExplicit,
    .wFlashAddr = 7U,
    .pchStorageStartAddr = s_achSecond,
    .hwStorageLength = 9U,
};

MODUS_DECLARE_OBJECT(mstorage, Primary,
    .ptStorageObject = &s_tPrimaryData, .hwStorageTimeOut = 1U);
MODUS_DECLARE_OBJECT(mstorage, Second,
    .ptStorageObject = &s_tSecondData, .wId = SECOND_ID,
    .hwStorageTimeOut = 3U);

static test_flash_t s_tExtraFlash;
/* The two CRC bytes bring the record beyond the 16-bit payload limit. */
static uint8_t s_achExtra[UINT16_MAX + 2U];
static uint8_t s_achReadBuffer[sizeof(s_achExtra)];

/** @brief Test failure and retry before startup seals the registry.
 * @return None. */
static void test_Retry(void)
{
    static mstorage_t tExtra;
    static mdi_flash_t tDev;
    s_achExtra[0] = 0xA5U;
    tDev = test_Device(&s_tExtraFlash);
    mstorage_data_t tData = {
        .ptFlash = &tDev,
        .pchStorageStartAddr = s_achExtra,
        .hwStorageLength = sizeof(s_achExtra) - 2U,
    };
    mstorage_cfg_t tCfg = {.ptStorageObject = &tData, .wId = EXTRA_ID};
    const uintptr_t wObj = (uintptr_t)&tExtra;
    const uintptr_t wCfg = (uintptr_t)&tCfg;
    assert(mstorage_Init(0U, wCfg) < 0);
    assert(mstorage_Init(wObj, 0U) < 0);
    assert(mstorage_Init(wObj, wCfg) == MODUS_EINVAL);
    tCfg.pchReadBuffer = s_achReadBuffer;
    tCfg.wReadBufferSize = sizeof(s_achExtra) - 1U;
    assert(mstorage_Init(wObj, wCfg) == MODUS_EINVAL);
    tCfg.pchReadBuffer = &s_achExtra[1];
    tCfg.wReadBufferSize = sizeof(s_achExtra);
    assert(mstorage_Init(wObj, wCfg) == MODUS_EINVAL);
    tCfg.pchReadBuffer = s_achReadBuffer;
    tDev.fnWrite = NULL;
    assert(mstorage_Init(wObj, wCfg) == MODUS_EINVAL);
    tDev = test_Device(&s_tExtraFlash);
    tDev.fnLock = NULL;
    assert(mstorage_Init(wObj, wCfg) == MODUS_EINVAL);
    tDev = test_Device(&s_tExtraFlash);
    tData.pchStorageStartAddr = NULL;
    assert(mstorage_Init(wObj, wCfg) < 0);
    tData.pchStorageStartAddr = s_achExtra;
    tData.wFlashAddr = UINT32_MAX - UINT16_MAX;
    assert(mstorage_Init(wObj, wCfg) == MODUS_EINVAL);
    tData.wFlashAddr = 0U;
    assert(s_tExtraFlash.wReads == 0U);
    s_tExtraFlash.bReadError = true;
    assert(mstorage_Init(wObj, wCfg) == MODUS_EFAIL);
    assert(s_achExtra[0] == 0xA5U);
    s_tExtraFlash.bReadError = false;
    s_tExtraFlash.bShortRead = true;
    assert(mstorage_Init(wObj, wCfg) == MODUS_EFAIL);
    assert(s_achExtra[0] == 0xA5U);
    s_tExtraFlash.bShortRead = false;
    assert(mbase_EventPost(EXTRA_ID, Event_Storage) == MODUS_ENODEV);
    memset(s_tExtraFlash.achData, 0xFF, sizeof(s_tExtraFlash.achData));
    assert(mstorage_Init(wObj, wCfg) == MODUS_SUCCESS);
    /* Reject a reused object and a distinct object using the same ID. */
    mstorage_t tDuplicate = {0};
    const uint32_t wReads = s_tExtraFlash.wReads;
    tCfg.wId = SECOND_ID;
    assert(mstorage_Init(wObj, wCfg) == MODUS_EBUSY);
    tCfg.wId = EXTRA_ID;
    assert(mstorage_Init((uintptr_t)&tDuplicate, wCfg) == MODUS_EEXIST);
    assert(s_tExtraFlash.wReads == wReads);
}

/** @brief Check the copied descriptors after their stack lifetime.
 * @return None. */
static void test_Extra(void)
{
    assert(s_tExtraFlash.wWrites == 1U && s_tExtraFlash.achData[0] == 0xA5U);
    s_achExtra[0] = 0U;
    modus_Clock();
    modus_Run();
    assert(s_tExtraFlash.wWrites == 1U);
    s_tExtraFlash.bShortRead = true;
    assert(mbase_EventPost(EXTRA_ID, Event_GetData) == MODUS_SUCCESS);
    modus_Run();
    assert(s_achExtra[0] == 0U);
    s_tExtraFlash.bShortRead = false;
    s_tExtraFlash.bCorruptRead = true;
    assert(mbase_EventPost(EXTRA_ID, Event_GetData) == MODUS_SUCCESS);
    modus_Run();
    assert(s_achExtra[0] == 0U && s_achExtra[1] == 0U);
    s_tExtraFlash.bCorruptRead = false;
    assert(mbase_EventPost(EXTRA_ID, Event_GetData) == MODUS_SUCCESS);
    modus_Run();
    assert(s_achExtra[0] == 0xA5U);
    s_tExtraFlash.achData[0] = 0U;
    assert(mbase_EventPost(EXTRA_ID, Event_GetData) == MODUS_SUCCESS);
    modus_Run();
    assert(s_achExtra[0] == 0xA5U);
}

/** @brief Verify lock failure isolates a device, including its other records.
 * @param ptBoard Default device shared with the primary record.
 * @param ptShared Memory behind the default device.
 * @param ptOther Independent device behind the second record. */
static void test_SharedDevice(modus_t *ptBoard, test_flash_t *ptShared,
                              test_flash_t *ptOther)
{
    static mstorage_t tPeer;
    static uint8_t achPeer[11] = "123456789";
    const mstorage_data_t tData = {
        .ptFlash = ptBoard->ptAppFlash, .wFlashAddr = 4096U,
        .pchStorageStartAddr = achPeer, .hwStorageLength = 9U,
    };
    const mstorage_cfg_t tCfg = {
        .ptStorageObject = &tData, .wId = EXTRA_ID, .hwStorageTimeOut = 1U,
    };
    assert(mstorage_Init((uintptr_t)&tPeer, (uintptr_t)&tCfg) == MODUS_SUCCESS);
    assert(modus_Init(ptBoard) == MODUS_SUCCESS);
    assert(tPeer.tStorageObject.ptFlash == tPrimary.tStorageObject.ptFlash);
    assert(ptShared->wReads == 2U);
    ptShared->bLockError = true;
    assert(mbase_EventPost(SECOND_ID, Event_Storage) == MODUS_SUCCESS);
    modus_Run(); /* Peer saves first. Primary's blank record must not retry. */
    assert(ptShared->wErases == 1U && ptShared->wLocks == 1U);
    assert(ptShared->bUnlocked && ptOther->wWrites == 1U);
    assert(tPeer.bLockFailed && tPrimary.bLockFailed && !tSecond.bLockFailed);
    assert(tPeer.nLastError == MODUS_EIO && tPrimary.nLastError == MODUS_EIO);
    assert(mbase_EventPost(MODUS_STORAGE, Event_GetData) == MODUS_SUCCESS);
    modus_Clock();
    modus_Run();
    assert(ptShared->wErases == 1U && ptShared->wReads == 2U);
    assert(ptShared->wLocks == 1U);

    /* Only an explicit command can attempt to re-lock the shared controller. */
    assert(mbase_EventPost(MODUS_STORAGE, Event_Storage) == MODUS_SUCCESS);
    modus_Run();
    assert(ptShared->wLocks == 2U && ptShared->wErases == 1U);
    ptShared->bLockError = false;
    assert(mbase_EventPost(MODUS_STORAGE, Event_Storage) == MODUS_SUCCESS);
    modus_Run();
    assert(ptShared->wLocks == 4U && ptShared->wErases == 2U);
    assert(!ptShared->bUnlocked && !tPrimary.bLockFailed && !tPeer.bLockFailed);
    assert(tPrimary.nLastError == MODUS_SUCCESS);
    assert(memcmp(ptShared->achData, s_achRecord, sizeof(s_achRecord)) == 0);
    assert(memcmp(ptShared->achData + 4096U, s_achRecord, sizeof(s_achRecord)) == 0);
    /* Peer may now read the saved data without issuing another Lock. */
    assert(mbase_EventPost(EXTRA_ID, Event_GetData) == MODUS_SUCCESS);
    modus_Run();
    assert(ptShared->wReads == 3U && tPeer.nLastError == MODUS_SUCCESS);
    assert(ptShared->wLocks == 4U && ptShared->wErases == 2U);
}

/** @brief Exercise actual init records, event delivery and clock isolation.
 * @param argc Extra argument selects failed startup.
 * @param argv Unused. @return Zero on success. */
int main(int argc, char **argv)
{
    static test_flash_t tFirst;
    static test_flash_t tOther;
    mdi_flash_t tDefault = test_Device(&tFirst);
    s_tExplicit = test_Device(&tOther);
    memset(tFirst.achData, 0xFF, sizeof(tFirst.achData));
    memcpy(&tOther.achData[7], s_achRecord, sizeof(s_achRecord));
    modus_t tModus = {.ptAppFlash = &tDefault};

    /* No default is bound before framework startup. */
    assert(mstorage_Init((uintptr_t)&tPrimary, (uintptr_t)&tPrimaryCfg)
           == MODUS_ENODEV);
    assert(mbase_EventPost(MODUS_STORAGE, Event_Storage) == MODUS_ENODEV);
    if (argc > 1 && strcmp(argv[1], "shared-device") == 0) {
        test_SharedDevice(&tModus, &tFirst, &tOther);
        return 0;
    }
    if (argc > 1 && strcmp(argv[1], "crc-error") == 0) {
        tOther.bCorruptRead = true;
        s_achSecond[0] = 0x77U;
        assert(modus_Init(&tModus) == MODUS_SUCCESS);
        assert(tSecond.nLastError == MODUS_EIO);
        assert(s_achSecond[0] == 0x77U && s_achSecond[1] == 0U);
        modus_Clock();
        modus_Clock();
        modus_Clock();
        modus_Run();
        assert(tOther.wErases == 0U && tOther.wWrites == 0U);
        return 0;
    }
    if (argc > 1) {
        tOther.bReadError = true;
        assert(modus_Init(&tModus) == MODUS_EFAIL);
        assert(tOther.wReads == 1U && s_achSecond[0] == 0U);
        assert(mbase_EventPost(SECOND_ID, Event_Storage) == MODUS_ENODEV);
        modus_Run();
        assert(tFirst.wWrites == 1U && tOther.wWrites == 0U);
        return 0;
    }

    test_Retry();
    assert(modus_Init(&tModus) == MODUS_SUCCESS);
    assert(s_tPrimaryData.ptFlash == NULL);
    assert(tPrimary.tBase.wId == MODUS_STORAGE);
    assert(tSecond.tBase.wId == SECOND_ID);
    assert(tFirst.wReads == 1U && tOther.wReads == 1U);
    assert(tFirst.wWrites == 0U && tOther.wWrites == 0U);
    assert(memcmp(s_achDefaults, s_achRecord, 9U) == 0);
    assert(memcmp(s_achSecond, s_achRecord, sizeof(s_achRecord)) == 0);
    assert(tSecond.hwLastCrc == 0x4B37U);

    mstorage_SetDefaultFlash(NULL);
    modus_Run();
    assert(memcmp(tFirst.achData, s_achRecord, sizeof(s_achRecord)) == 0);
    assert(tFirst.wWrites == 1U && tOther.wWrites == 0U);

    /* A one-tick check must see RAM changes after the ISR returns. */
    s_achSecond[0] = 0x55U;
    tFirst.bWriteError = true;
    modus_Clock();
    assert(tFirst.wWrites == 1U && tOther.wWrites == 0U);
    s_achDefaults[0] = 0xAAU;
    modus_Run();
    assert(tFirst.wWrites == 2U && !tFirst.bUnlocked);
    assert(tPrimary.nLastError == MODUS_EIO);
    assert(tPrimary.hwLastCrc == 0x4B37U && tOther.wWrites == 0U);
    tFirst.bWriteError = false;
    modus_Clock();
    modus_Run();
    assert(tFirst.wWrites == 3U && tFirst.achData[0] == 0xAAU);
    assert(tPrimary.nLastError == MODUS_SUCCESS);
    assert(tOther.wWrites == 0U);
    modus_Clock();
    modus_Run();
    assert(tOther.wWrites == 1U && tOther.achData[7] == 0x55U);

    /* A mutable device losing an operation must not erase good data. */
    s_tExplicit.fnWrite = NULL;
    assert(mbase_EventPost(SECOND_ID, Event_Storage) == MODUS_SUCCESS);
    modus_Run();
    assert(tOther.wErases == 1U && tOther.achData[7] == 0x55U);
    assert(tSecond.nLastError == MODUS_EINVAL);
    s_tExplicit.fnWrite = test_Write;

    /* Reset beats a pending check and save, including a tick in erase. */
    tFirst.bClockOnErase = true;
    s_achDefaults[0] = 0xCCU;
    modus_Clock();
    assert(mbase_EventPost(MODUS_STORAGE,
           Event_ResetDefault | Event_Storage) == MODUS_SUCCESS);
    modus_Run();
    tFirst.bClockOnErase = false;
    assert(tFirst.wWrites == 3U && tFirst.achData[0] == 0xFFU);
    assert(s_achDefaults[0] == 0xCCU);
    s_achDefaults[0] = 0x77U;
    modus_Run();
    modus_Clock();
    modus_Run();
    assert(tFirst.achData[0] == 0xFFU && tFirst.wWrites == 3U);
    assert(mbase_EventPost(MODUS_STORAGE, Event_Storage) == MODUS_SUCCESS);
    modus_Run();
    assert(tFirst.achData[0] == 0x77U && tFirst.wWrites == 4U);
    s_achDefaults[0] = 0x88U;
    modus_Clock();
    modus_Run();
    assert(tFirst.achData[0] == 0x88U && tFirst.wWrites == 5U);
    /* A failed forced write erased the last copy, even if RAM matches. */
    tFirst.bWriteError = true;
    assert(mbase_EventPost(MODUS_STORAGE, Event_Storage) == MODUS_SUCCESS);
    modus_Run();
    assert(tFirst.achData[0] == 0xFFU && tFirst.wWrites == 6U);
    tFirst.bWriteError = false;
    modus_Clock();
    modus_Run();
    assert(tFirst.achData[0] == 0x88U && tFirst.wWrites == 7U);
    /* A failed lock must not trigger repeated erase attempts. */
    tFirst.bLockError = true;
    s_achDefaults[0] = 0x99U;
    modus_Clock();
    modus_Run();
    assert(tPrimary.nLastError == MODUS_EIO && tFirst.bUnlocked);
    const uint32_t wErases = tFirst.wErases;
    modus_Clock();
    modus_Run();
    modus_Clock();
    modus_Run();
    assert(tFirst.wErases == wErases);
    assert(mbase_EventPost(MODUS_STORAGE, Event_Storage) == MODUS_SUCCESS);
    modus_Run();
    assert(tFirst.wErases == wErases && tFirst.bUnlocked);
    tFirst.bLockError = false;
    assert(mbase_EventPost(MODUS_STORAGE, Event_Storage) == MODUS_SUCCESS);
    modus_Run();
    assert(tFirst.wErases == wErases + 1U && !tFirst.bUnlocked);
    assert(tPrimary.nLastError == MODUS_SUCCESS);
    test_Extra();
    return 0;
}
