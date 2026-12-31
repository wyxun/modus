/**
 * @file mbase.c
 * @brief Registered objects, atomic event delivery and foreground messages.
 * @author Modus contributors
 * @date 2026-12-31
 */
#include "mbase.h"
#include "mbase_internal.h"
#include "arch/interrupt.h"
#include "mdebug/util_debug.h"
#include <string.h>

#if UINTPTR_MAX == UINT32_MAX
_Static_assert(sizeof(modus_base_t) == 32U, "ILP32 object layout changed");
#endif

static modus_base_t *s_ptFirst = NULL;
static bool s_bSealed = false;

/** @copydoc mbase_First */
const modus_base_t *mbase_First(void)
{
    return s_ptFirst;
}

/** @copydoc mbase_Seal */
void mbase_Seal(void)
{
    s_bSealed = true;
}

/** @copydoc mbase_DiscardInit */
void mbase_DiscardInit(uintptr_t wParent)
{
    if (s_bSealed || wParent == 0U) {
        return;
    }
    modus_base_t **pptLink = &s_ptFirst;
    while (*pptLink != NULL) {
        modus_base_t *ptNode = *pptLink;
        if (ptNode->wParent == wParent) {
            *pptLink = ptNode->ptNext;
            ptNode->ptNext = NULL;
        } else {
            pptLink = &ptNode->ptNext;
        }
    }
}

/** @copydoc mbase_CanRegister */
int32_t mbase_CanRegister(const modus_base_t *ptBase, uint32_t wId)
{
    if (ptBase == NULL || wId == 0U) {
        return MODUS_EINVAL;
    }
    if (s_bSealed) {
        return MODUS_EBUSY;
    }

    /* Never inspect uninitialized candidate storage. A live address takes
     * precedence even when an earlier node already owns the requested ID. */
    bool bDuplicate = false;
    for (const modus_base_t *ptNode = s_ptFirst; ptNode != NULL;
         ptNode = ptNode->ptNext) {
        if (ptNode == ptBase) {
            return MODUS_EBUSY;
        }
        if (ptNode->wId == wId) {
            bDuplicate = true;
        }
    }
    return bDuplicate ? MODUS_EEXIST : MODUS_SUCCESS;
}

/** @copydoc mbase_Init */
int32_t mbase_Init(modus_base_t *ptBase, const modus_base_cfg_t *ptCfg)
{
    if (ptBase == NULL || ptCfg == NULL) {
        return MODUS_EINVAL;
    }
    const int32_t wStatus = mbase_CanRegister(ptBase, ptCfg->wId);
    if (wStatus != MODUS_SUCCESS) {
        return wStatus;
    }
    if (ptCfg->wParent == 0U) {
        return MODUS_EAGAIN;
    }
    if (ptCfg->ptInterface == NULL || ptCfg->ptInterface->Run == NULL) {
        return MODUS_EINVAL;
    }
    if ((ptCfg->pchRingBuffer == NULL && ptCfg->hwRingSize != 0U) ||
        (ptCfg->pchRingBuffer != NULL && ptCfg->hwRingSize < 4U)) {
        return MODUS_EINVAL;
    }

    /* Publish last. The scheduler and ISR lookup share this fixed order. */
    modus_base_t **pptLink = &s_ptFirst;
    while (*pptLink != NULL && (*pptLink)->wId > ptCfg->wId) {
        pptLink = &(*pptLink)->ptNext;
    }
    *ptBase = (modus_base_t){
        .wId = ptCfg->wId,
        .tRingBuffer = {
            .buffer = ptCfg->pchRingBuffer,
            .hwBufferSize = ptCfg->hwRingSize,
        },
        .ptInterface = ptCfg->ptInterface,
        .wParent = ptCfg->wParent,
        .ptNext = *pptLink,
    };
    *pptLink = ptBase;
    return MODUS_SUCCESS;
}

/** @brief Locate a registered object in descending ID order.
 * @param wId Recipient ID. @return Registered object or NULL. */
static modus_base_t *mbase_Find(uint32_t wId)
{
    for (modus_base_t *ptBase = s_ptFirst;
         ptBase != NULL && ptBase->wId >= wId; ptBase = ptBase->ptNext) {
        if (ptBase->wId == wId) {
            return ptBase;
        }
    }
    return NULL;
}

/** @brief Merge flags after the producer has published its data.
 * @param ptBase Registered recipient. @param wEvent Bits to set.
 * @return None. Repeated flags coalesce until consumed. */
static void mbase_PostEvents(modus_base_t *ptBase, uint32_t wEvent)
{
    if (__atomic_always_lock_free(sizeof(ptBase->wEvent), 0)) {
        (void)__atomic_fetch_or(&ptBase->wEvent, wEvent, __ATOMIC_RELEASE);
        return;
    }
    /* A library lock could block an ISR that preempted its owner. */
    const modus_irq_state_t wMask = modus_irq_save();
    __atomic_signal_fence(__ATOMIC_RELEASE);
    ptBase->wEvent |= wEvent;
    modus_irq_restore(wMask);
}

/** @copydoc mbase_EventPost */
int mbase_EventPost(uint32_t wId, uint32_t wEvent)
{
    if (wId == 0U || wEvent == 0U) {
        return MODUS_EINVAL;
    }
    modus_base_t *ptBase = mbase_Find(wId);
    if (ptBase == NULL) {
        return MODUS_ENODEV;
    }
    mbase_PostEvents(ptBase, wEvent);
    return MODUS_SUCCESS;
}

/** @copydoc mbase_EventPend */
uint32_t mbase_EventPend(modus_base_t *ptBase)
{
    if (ptBase == NULL) {
        return 0U;
    }
    if (__atomic_always_lock_free(sizeof(ptBase->wEvent), 0)) {
        return __atomic_exchange_n(&ptBase->wEvent, 0U, __ATOMIC_ACQUIRE);
    }
    const modus_irq_state_t wMask = modus_irq_save();
    const uint32_t wEvent = ptBase->wEvent;
    ptBase->wEvent = 0U;
    __atomic_signal_fence(__ATOMIC_ACQUIRE);
    modus_irq_restore(wMask);
    return wEvent;
}

/** @brief Count unread bytes between the two cursors.
 * @param ptRing Bound ring. @return Bytes available to read. */
static uint16_t mbase_RingUsed(const object_ring_buffer_t *ptRing)
{
    uint32_t wEnd = ptRing->hwWriteIndex;
    if (wEnd < ptRing->hwReadIndex) {
        wEnd += ptRing->hwBufferSize;
    }
    return (uint16_t)(wEnd - ptRing->hwReadIndex);
}

/** @brief Reject invalid storage before reading either cursor.
 * @param ptRing Recipient ring. @return Status of the storage and indices. */
static int mbase_CheckRing(const object_ring_buffer_t *ptRing)
{
    if (ptRing->buffer == NULL || ptRing->hwBufferSize < 4U) {
        return MODUS_ENXIO;
    }
    if (ptRing->hwReadIndex >= ptRing->hwBufferSize ||
        ptRing->hwWriteIndex >= ptRing->hwBufferSize) {
        return MODUS_EIO;
    }
    return MODUS_SUCCESS;
}

/** @brief Advance at most one lap, including a split length header.
 * @param hwIndex Current offset. @param hwCount Bytes to advance.
 * @param hwSize Storage size. @return Wrapped offset. */
static uint16_t mbase_Advance(uint16_t hwIndex, uint16_t hwCount,
                              uint16_t hwSize)
{
    const uint32_t wNext = (uint32_t)hwIndex + hwCount;
    return (uint16_t)(wNext < hwSize ? wNext : wNext - hwSize);
}

/** @copydoc mbase_MessagePostToRing */
int mbase_MessagePostToRing(uint32_t wId, const uint8_t *pchMsgBuffer,
                            uint16_t hwLength)
{
    if (wId == 0U || pchMsgBuffer == NULL || hwLength == 0U) {
        return MODUS_EINVAL;
    }
    modus_base_t *ptBase = mbase_Find(wId);
    if (ptBase == NULL) {
        return MODUS_ENODEV;
    }
    object_ring_buffer_t *ptRing = &ptBase->tRingBuffer;
    const int wRet = mbase_CheckRing(ptRing);
    if (wRet != MODUS_SUCCESS) {
        return wRet;
    }

    const uint16_t hwSize = ptRing->hwBufferSize;
    const uint32_t wRequired = (uint32_t)hwLength + 2U;
    if (wRequired >= hwSize) {
        return MODUS_EMAX;
    }
    if (wRequired + mbase_RingUsed(ptRing) >= hwSize) {
        return MODUS_EAGAIN;
    }

    const uint16_t hwHeader = ptRing->hwWriteIndex;
    ptRing->buffer[hwHeader] = (uint8_t)(hwLength & 0xFFU);
    ptRing->buffer[mbase_Advance(hwHeader, 1U, hwSize)] =
        (uint8_t)(hwLength >> 8U);
    const uint16_t hwStart = mbase_Advance(hwHeader, 2U, hwSize);
    const uint16_t hwTail = (uint16_t)(hwSize - hwStart);
    const uint16_t hwFirst = hwLength < hwTail ? hwLength : hwTail;
    (void)memcpy(&ptRing->buffer[hwStart], pchMsgBuffer, hwFirst);
    if (hwFirst < hwLength) {
        (void)memcpy(ptRing->buffer, &pchMsgBuffer[hwFirst],
                     (size_t)(hwLength - hwFirst));
    }

    /* Only complete records may reach the foreground consumer. */
    ptRing->hwWriteIndex = mbase_Advance(hwStart, hwLength, hwSize);
    mbase_PostEvents(ptBase, Modus_Event_Transition);
    return MODUS_SUCCESS;
}

/** @copydoc mbase_MessagePendFromRing */
int mbase_MessagePendFromRing(modus_base_t *ptBase, uint8_t *pchMsgBuffer,
                              uint16_t hwMaxSize)
{
    if (ptBase == NULL || pchMsgBuffer == NULL || hwMaxSize == 0U) {
        return MODUS_EINVAL;
    }
    object_ring_buffer_t *ptRing = &ptBase->tRingBuffer;
    const int wRet = mbase_CheckRing(ptRing);
    if (wRet != MODUS_SUCCESS) {
        return wRet;
    }
    const uint16_t hwUsed = mbase_RingUsed(ptRing);
    if (hwUsed == 0U) {
        return 0;
    }
    if (hwUsed < 2U) {
        return MODUS_EIO;
    }

    const uint16_t hwSize = ptRing->hwBufferSize;
    const uint16_t hwHeader = ptRing->hwReadIndex;
    const uint16_t hwHigh = mbase_Advance(hwHeader, 1U, hwSize);
    const uint16_t hwLength = (uint16_t)(ptRing->buffer[hwHeader] |
        ((uint32_t)ptRing->buffer[hwHigh] << 8U));
    if (hwLength == 0U || (uint32_t)hwLength + 2U > hwUsed) {
        return MODUS_EIO;
    }
    if (hwLength > hwMaxSize) {
        return MODUS_EMAX;
    }

    const uint16_t hwStart = mbase_Advance(hwHeader, 2U, hwSize);
    const uint16_t hwTail = (uint16_t)(hwSize - hwStart);
    const uint16_t hwFirst = hwLength < hwTail ? hwLength : hwTail;
    (void)memcpy(pchMsgBuffer, &ptRing->buffer[hwStart], hwFirst);
    if (hwFirst < hwLength) {
        (void)memcpy(&pchMsgBuffer[hwFirst], ptRing->buffer,
                     (size_t)(hwLength - hwFirst));
    }
    ptRing->hwReadIndex = mbase_Advance(hwStart, hwLength, hwSize);
    return (int)hwLength;
}

/** @copydoc mbase_DebugListBase */
void mbase_DebugListBase(void)
{
#if !defined(__NO_USE_LOG__) && MODUS_LOG_LEVEL >= MODUS_LOG_LEVEL_DEBUG
    MLOGF(D, "Registered objects\n");
    if (s_ptFirst == NULL) {
        MLOGF(D, "    <empty>\n");
    }
    for (const modus_base_t *ptBase = s_ptFirst; ptBase != NULL;
         ptBase = ptBase->ptNext) {
        MLOGF(D, "    item id: 0x%x\n", (unsigned)ptBase->wId);
    }
#endif
}
