#include "global_define.h"
#include "utilities/mlist.h"
#include "mdebug/util_debug.h"
#include "mbase.h"
#include "arch/perfc_port.h"
#include <string.h>

#ifdef LINUX_POSIX
#include <stdio.h>
#include <assert.h>
#endif

static mlist_t s_tListObject = MLIST_STATIC_INIT(s_tListObject);

int mbase_ShareMemInit(modus_base_t *ptBase, share_mem_t *ptShareMem);

/**
 * @brief Publish a fully initialized object to both scheduler paths.
 * @param ptBase Caller-owned storage, possibly uninitialized.
 * @param ptCfg Configuration whose callback table outlives registration.
 * @return EAGAIN for a missing parent, EBUSY for repeated registration,
 * EINVAL for invalid dependencies, or MODUS_SUCCESS.
 */
int mbase_Init(modus_base_t *ptBase, modus_base_cfg_t *ptCfg)
{
    if (ptBase == NULL || ptCfg == NULL) {
        return MODUS_EINVAL;
    }
    if (ptCfg->wParent == 0U) {
        return MODUS_EAGAIN;
    }
    if (ptCfg->FcnInterface.Run == NULL || ptCfg->FcnInterface.Clock == NULL) {
        return MODUS_EINVAL;
    }

    /* Inspect the registry, not uninitialized links in the caller's storage. */
    const mlist_item_t *ptListEnd = &s_tListObject.tListEnd;
    for (const mlist_item_t *ptListItem = ptListEnd->ptNext;
         ptListItem != ptListEnd; ptListItem = ptListItem->ptNext) {
        if (ptListItem == &ptBase->tListItem) {
            return MODUS_EBUSY;
        }
    }

    if (ptCfg->ptShareMem != NULL) {
        int wRet = mbase_ShareMemInit(ptBase, ptCfg->ptShareMem);
        if (wRet != MODUS_SUCCESS) {
            return wRet;
        }
    } else {
        ptBase->ptShareMem = NULL;
    }
    ptBase->wId = ptCfg->wId;
    ptBase->wEvent = 0U;
    ptBase->wParent = ptCfg->wParent;
    ptBase->pFcnInterface = &ptCfg->FcnInterface;
    ptBase->tRingBuffer = (object_ring_buffer_t){
        .buffer = ptCfg->pchRingBuffer,
        .hwBufferSize = ptCfg->hwRingSize,
    };
    mlist_Init(&ptBase->tListMessage);
    mlist_ItemInit(&ptBase->tListItem);
    ptBase->tListItem.wItemValue = ptBase->wId;
    ptBase->tListItem.pvOwner = ptBase;
    mlist_Insert(&s_tListObject, &ptBase->tListItem);
    return MODUS_SUCCESS;
}

/** @brief Merge flags after the producer has published its data.
 * @param ptBase Registered recipient. @param wEvent Bits to set.
 * @return None. Repeated flags coalesce until consumed. */
static void _mbase_PostEvents(modus_base_t *ptBase, uint32_t wEvent)
{
    if (__atomic_always_lock_free(sizeof(ptBase->wEvent), 0)) {
        (void)__atomic_fetch_or(&ptBase->wEvent, wEvent, __ATOMIC_RELEASE);
        return;
    }
    /* A library lock could block an ISR that preempted its owner. */
    const perfc_global_interrupt_status_t wMask =
        perfc_port_disable_global_interrupt();
    __atomic_signal_fence(__ATOMIC_RELEASE);
    ptBase->wEvent |= wEvent;
    perfc_port_resume_global_interrupt(wMask);
}

/** @brief Preserve tail-first lookup, including equal IDs.
 * @param wId Object ID. @param pptBase Registered owner on success.
 * @return MODUS_ENODEV for no match, MODUS_EIO for an orphaned node. */
static int _mbase_Find(uint32_t wId, modus_base_t **pptBase)
{
    const mlist_item_t *ptEnd = &s_tListObject.tListEnd;
    for (const mlist_item_t *ptItem = ptEnd->ptPrevious;
         ptItem != ptEnd; ptItem = ptItem->ptPrevious) {
        if (ptItem->wItemValue == wId) {
            if (ptItem->pvOwner == NULL) {
                return MODUS_EIO;
            }
            *pptBase = ptItem->pvOwner;
            return MODUS_SUCCESS;
        }
    }
    return MODUS_ENODEV;
}

/** @brief Post flags without clearing other producers' bits.
 * @param wId Recipient ID. @param wEvent Nonzero event mask.
 * @return MODUS_SUCCESS, MODUS_EINVAL, MODUS_ENODEV or MODUS_EIO. */
int mbase_EventPost(uint32_t wId, uint32_t wEvent)
{
    if (wId == 0U || wEvent == 0U) {
        return MODUS_EINVAL;
    }

    modus_base_t *ptBase = NULL;
    const int wRet = _mbase_Find(wId, &ptBase);
    if (wRet != MODUS_SUCCESS) {
        return wRet;
    }
    _mbase_PostEvents(ptBase, wEvent);
    return MODUS_SUCCESS;
}

/** @brief Consume all pending flags in a single operation.
 * @param ptBase Recipient. @return Pending mask, or zero for NULL. */
uint32_t mbase_EventPend(modus_base_t *ptBase)
{
    if (ptBase == NULL) {
        return 0U;
    }
    if (__atomic_always_lock_free(sizeof(ptBase->wEvent), 0)) {
        return __atomic_exchange_n(&ptBase->wEvent, 0U, __ATOMIC_ACQUIRE);
    }
    const perfc_global_interrupt_status_t wMask =
        perfc_port_disable_global_interrupt();
    const uint32_t wEvent = ptBase->wEvent;
    ptBase->wEvent = 0U;
    __atomic_signal_fence(__ATOMIC_ACQUIRE);
    perfc_port_resume_global_interrupt(wMask);
    return wEvent;
}

/**
 * @brief Queue one nonempty message without copying the payload.
 * @param wId Recipient ID. @param ptMsgItem Sender-owned list node.
 * @return MODUS_EINVAL for invalid data, MODUS_EBUSY for a queued node,
 * MODUS_ENODEV for a missing recipient, or MODUS_SUCCESS.
 */
int mbase_MessagePost(uint32_t wId, message_item_t *ptMsgItem)
{
    // Check for valid input
    if (wId == 0U || ptMsgItem == NULL) {
        return MODUS_EINVAL;
    }

    if (ptMsgItem->pchMessage == NULL || ptMsgItem->hwLength == 0U ||
        ptMsgItem->hwLength > ptMsgItem->hwMaxSize) {
        return MODUS_EINVAL;
    }
    if (ptMsgItem->tListItem.ptContainer != NULL) {
        return MODUS_EBUSY;
    }

    modus_base_t *ptBase = NULL;
    const int wRet = _mbase_Find(wId, &ptBase);
    if (wRet != MODUS_SUCCESS) {
        return wRet;
    }
    ptMsgItem->tListItem.pvOwner = ptMsgItem;
    mlist_Insert(&ptBase->tListMessage, &ptMsgItem->tListItem);
    _mbase_PostEvents(ptBase, Modus_Event_Transition);
    return MODUS_SUCCESS;
}

/**
 * @brief Copy and dequeue only when the destination fits the payload.
 * @param ptBase Recipient. @param ptMsg Destination with declared capacity.
 * @return Bytes copied, MODUS_ENODEV if empty, MODUS_EINVAL for invalid
 * storage, or MODUS_E2BIG if the caller needs a larger buffer.
 */
int mbase_MessagePend(modus_base_t *ptBase, message_t *ptMsg)
{
    if (ptBase == NULL || ptMsg == NULL || ptMsg->pchMessage == NULL) {
        return MODUS_EINVAL;
    }
    mlist_item_t *ptListItem = ptBase->tListMessage.tListEnd.ptPrevious;
    if (ptListItem == &ptBase->tListMessage.tListEnd) {
        return MODUS_ENODEV;
    }

    const message_item_t *ptMsgItem = ptListItem->pvOwner;
    if (ptMsgItem == NULL || ptMsgItem->pchMessage == NULL ||
        ptMsgItem->hwLength == 0U ||
        ptMsgItem->hwLength > ptMsgItem->hwMaxSize) {
        return MODUS_EINVAL;
    }
    if (ptMsgItem->hwLength > ptMsg->hwMaxSize) {
        return MODUS_E2BIG;
    }

    memcpy(ptMsg->pchMessage, ptMsgItem->pchMessage, ptMsgItem->hwLength);
    ptMsg->hwLength = ptMsgItem->hwLength;
    (void)mlist_Remove(ptListItem);
    return ptMsg->hwLength;
}

/** @brief Count unread bytes between the two cursors.
 * @param ptRing Bound ring. @return Bytes available to read. */
static uint16_t _mbase_RingUsed(const object_ring_buffer_t *ptRing)
{
    uint32_t wEnd = ptRing->hwWriteIndex;
    if (wEnd < ptRing->hwReadIndex) {
        wEnd += ptRing->hwBufferSize;
    }
    return (uint16_t)(wEnd - ptRing->hwReadIndex);
}

/** @brief Reject invalid storage before reading either cursor.
 * @param ptRing Recipient ring. @return Status of the storage and indices. */
static int _mbase_CheckRing(const object_ring_buffer_t *ptRing)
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
static uint16_t _mbase_Advance(uint16_t hwIndex, uint16_t hwCount,
                               uint16_t hwSize)
{
    const uint32_t wNext = (uint32_t)hwIndex + hwCount;
    return (uint16_t)(wNext < hwSize ? wNext : wNext - hwSize);
}

/** @copydoc mbase_MessagePostToRing */
int mbase_MessagePostToRing(uint32_t wId, uint8_t *pchMsgBuffer,
                            uint16_t hwLength)
{
    if (wId == 0U || pchMsgBuffer == NULL || hwLength == 0U) {
        return MODUS_EINVAL;
    }
    modus_base_t *ptBase = NULL;
    int wRet = _mbase_Find(wId, &ptBase);
    if (wRet != MODUS_SUCCESS) {
        return wRet;
    }
    object_ring_buffer_t *ptRing = &ptBase->tRingBuffer;
    wRet = _mbase_CheckRing(ptRing);
    if (wRet != MODUS_SUCCESS) {
        return wRet;
    }

    const uint16_t hwSize = ptRing->hwBufferSize;
    const uint32_t wRequired = (uint32_t)hwLength + 2U;
    if (wRequired >= hwSize) {
        return MODUS_EMAX;
    }
    if (wRequired + _mbase_RingUsed(ptRing) >= hwSize) {
        return MODUS_EAGAIN;
    }

    const uint16_t hwHeader = ptRing->hwWriteIndex;
    ptRing->buffer[hwHeader] = (uint8_t)(hwLength & 0xFFU);
    ptRing->buffer[_mbase_Advance(hwHeader, 1U, hwSize)] =
        (uint8_t)(hwLength >> 8U);
    const uint16_t hwStart = _mbase_Advance(hwHeader, 2U, hwSize);
    const uint16_t hwTail = (uint16_t)(hwSize - hwStart);
    const uint16_t hwFirst = hwLength < hwTail ? hwLength : hwTail;
    memcpy(&ptRing->buffer[hwStart], pchMsgBuffer, hwFirst);
    if (hwFirst < hwLength) {
        memcpy(ptRing->buffer, &pchMsgBuffer[hwFirst], hwLength - hwFirst);
    }

    /* Only a complete record can become visible to the next foreground call. */
    ptRing->hwWriteIndex = _mbase_Advance(hwStart, hwLength, hwSize);
    _mbase_PostEvents(ptBase, Modus_Event_Transition);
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
    const int wRet = _mbase_CheckRing(ptRing);
    if (wRet != MODUS_SUCCESS) {
        return wRet;
    }
    const uint16_t hwUsed = _mbase_RingUsed(ptRing);
    if (hwUsed == 0U) {
        return 0;
    }
    if (hwUsed < 2U) {
        return MODUS_EIO;
    }

    const uint16_t hwSize = ptRing->hwBufferSize;
    const uint16_t hwHeader = ptRing->hwReadIndex;
    const uint16_t hwHigh = _mbase_Advance(hwHeader, 1U, hwSize);
    const uint16_t hwLength = (uint16_t)(ptRing->buffer[hwHeader] |
        ((uint32_t)ptRing->buffer[hwHigh] << 8U));
    if (hwLength == 0U || (uint32_t)hwLength + 2U > hwUsed) {
        return MODUS_EIO;
    }
    if (hwLength > hwMaxSize) {
        return MODUS_EMAX;
    }

    const uint16_t hwStart = _mbase_Advance(hwHeader, 2U, hwSize);
    const uint16_t hwTail = (uint16_t)(hwSize - hwStart);
    const uint16_t hwFirst = hwLength < hwTail ? hwLength : hwTail;
    memcpy(pchMsgBuffer, &ptRing->buffer[hwStart], hwFirst);
    if (hwFirst < hwLength) {
        memcpy(&pchMsgBuffer[hwFirst], ptRing->buffer, hwLength - hwFirst);
    }
    ptRing->hwReadIndex = _mbase_Advance(hwStart, hwLength, hwSize);
    return (int)hwLength;
}

/**
 * Function: mbase_ShareMemInit
 * ----------------------------
 * This function initializes the shared memory for a base object. It checks if
 * the base and shared memory
 * pointers are not NULL, clears the shared memory buffer, and returns a status
 * code indicating the result.
 *
 * Parameters: 
 * ptBase: A pointer to the modus_base_t structure to initialize.
 * ptShareMem: A pointer to the share_mem_t structure containing the shared
 * memory configuration.
 *
 * Returns: 
 * MODUS_SUCCESS if the function runs successfully, MODUS_EINVAL if any of the
 * pointers is NULL or if the
 * shared memory buffer is NULL or has a size of zero.
 */
int mbase_ShareMemInit(modus_base_t *ptBase, share_mem_t *ptShareMem)
{
    if (ptBase == NULL || ptShareMem == NULL ||
        ptShareMem->pchBuffer == NULL || ptShareMem->hwSize == 0U) {
        return MODUS_EINVAL;
    }
    memset(ptShareMem->pchBuffer, 0, ptShareMem->hwSize);
    ptBase->ptShareMem = ptShareMem;
    return MODUS_SUCCESS;
}

/**
 * Function: mbase_ShareMemRead
 * ----------------------------
 * This function retrieves the shared memory pointer for a base object with a
 * specific ID. It traverses
 * a list of base objects, finds the one with the given ID, and returns its
 * shared memory pointer.
 * If no base object with the given ID is found, it returns NULL.
 *
 * Parameters: 
 * wId: The ID of the base object to retrieve the shared memory pointer from.
 *
 * Returns: 
 * A pointer to the shared memory structure of the base object, or NULL if no
 * base object with the given ID is found.
 */
share_mem_t* mbase_ShareMemRead(uint32_t wId)
{
    // Check for valid input
    if (wId == 0) {
        return NULL;
    }

    modus_base_t *ptBase = NULL;
    if (_mbase_Find(wId, &ptBase) != MODUS_SUCCESS) {
        return NULL;
    }
    return ptBase->ptShareMem;
}

/**
 * Function: mbase_DebugListBase
 * ----------------------------
 * This function prints the IDs of all objects in the global list object.
 *
 * Parameters: 
 * None
 *
 * Returns: 
 * None
 */
void mbase_DebugListBase(void)
{
    MLOG(D, "List all object:\n");

    if (s_tListObject.tListEnd.ptPrevious == NULL ||
        s_tListObject.tListEnd.ptNext == NULL ||
        s_tListObject.wNumberOfItems == 0) {
        MLOG(D, "    <empty>\n");
        return;
    }

    /* ID peers are adjacent. The end marker can share a valid object's ID. */
    const mlist_item_t *ptEnd = &s_tListObject.tListEnd;
    for (const mlist_item_t *ptItem = ptEnd->ptPrevious; ptItem != ptEnd;
         ptItem = ptItem->ptPrevious) {
        if (ptItem->ptPrevious != ptEnd &&
            ptItem->wItemValue == ptItem->ptPrevious->wItemValue) {
            MLOGF(W, "duplicate id=0x%x\r\n", (unsigned)ptItem->wItemValue);
        }
        MLOGF(D, "    item id: 0x%x\n", (unsigned)ptItem->wItemValue);
    }
}

/**
 * Function: mbase_GetBaseList
 * ----------------------------
 * This function returns a reference to the global list object.
 *
 * Parameters: 
 * None
 *
 * Returns: 
 * A pointer to the global list object.
 */
mlist_t* mbase_GetBaseList(void)
{
    // Return a reference to the global list object
    return &s_tListObject;
}
