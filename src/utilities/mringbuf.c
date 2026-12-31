/**
 * @file    mringbuf.c
 * @brief   Single-producer, single-consumer byte queue for one MCU core.
 * @author  Modus contributors
 * @date    2026-12-31
 */
#include "mringbuf.h"
#include "global_define.h"
#include <string.h>

/* Aligned volatile halfwords keep cursor accesses indivisible. Compiler
 * fences keep the payload between observing the other owner's cursor and
 * publishing ours, even when inlined into an interruptible foreground. */

/** @copydoc mringbuf_Init */
int mringbuf_Init(mringbuf_t *ptRB, uint8_t *pchBuf, uint16_t hwLen)
{
    if (ptRB == NULL || pchBuf == NULL || hwLen == 0U ||
        (hwLen & (hwLen - 1U)) != 0U) {
        return MODUS_EINVAL;
    }
    ptRB->pchBuffer = pchBuf;
    ptRB->hwHead = 0U;
    ptRB->hwTail = 0U;
    ptRB->hwSizeMask = (uint16_t)(hwLen - 1U);
    return MODUS_SUCCESS;
}

/** @copydoc mringbuf_GetUsed */
uint16_t mringbuf_GetUsed(mringbuf_t *ptRB)
{
    const uint32_t wHead = ptRB->hwHead;
    const uint32_t wTail = ptRB->hwTail;
    /* Both bulk operations acquire the peer's cursor here. */
    __atomic_signal_fence(__ATOMIC_ACQUIRE);
    return (uint16_t)((wHead - wTail) & ptRB->hwSizeMask);
}

/** @copydoc mringbuf_GetFree */
uint16_t mringbuf_GetFree(mringbuf_t *ptRB)
{
    return (uint16_t)(ptRB->hwSizeMask - mringbuf_GetUsed(ptRB));
}

/** @copydoc mringbuf_Write */
uint16_t mringbuf_Write(mringbuf_t *ptRB, uint8_t chByte)
{
    const uint16_t hwHead = ptRB->hwHead;
    const uint16_t hwNext = (uint16_t)((hwHead + 1U) & ptRB->hwSizeMask);
    if (hwNext == ptRB->hwTail) {
        return 0U;
    }

    __atomic_signal_fence(__ATOMIC_ACQUIRE);
    ptRB->pchBuffer[hwHead] = chByte;
    __atomic_signal_fence(__ATOMIC_RELEASE);
    ptRB->hwHead = hwNext;
    return 1U;
}

/** @copydoc mringbuf_Read */
uint16_t mringbuf_Read(mringbuf_t *ptRB, uint8_t *pchByte)
{
    const uint16_t hwTail = ptRB->hwTail;
    if (hwTail == ptRB->hwHead) {
        return 0U;
    }

    __atomic_signal_fence(__ATOMIC_ACQUIRE);
    if (pchByte != NULL) {
        *pchByte = ptRB->pchBuffer[hwTail];
    }
    __atomic_signal_fence(__ATOMIC_RELEASE);
    ptRB->hwTail = (uint16_t)((hwTail + 1U) & ptRB->hwSizeMask);
    return 1U;
}

/** @copydoc mringbuf_WriteBulk */
uint16_t mringbuf_WriteBulk(mringbuf_t *ptRB, const uint8_t *pchData,
                             uint16_t hwLen)
{
    if (pchData == NULL || hwLen == 0U) {
        return 0U;
    }
    const uint16_t hwFree = mringbuf_GetFree(ptRB);
    if (hwFree == 0U) {
        return 0U;
    }
    const uint16_t hwCount = hwLen < hwFree ? hwLen : hwFree;
    const uint16_t hwHead = ptRB->hwHead;
    const uint16_t hwRoom = (uint16_t)(ptRB->hwSizeMask + 1U - hwHead);
    const uint16_t hwFirst = hwCount < hwRoom ? hwCount : hwRoom;
    (void)memcpy(&ptRB->pchBuffer[hwHead], pchData, hwFirst);
    if (hwCount > hwFirst) {
        (void)memcpy(ptRB->pchBuffer, &pchData[hwFirst],
                     (size_t)(hwCount - hwFirst));
    }

    __atomic_signal_fence(__ATOMIC_RELEASE);
    ptRB->hwHead = (uint16_t)((hwHead + hwCount) & ptRB->hwSizeMask);
    return hwCount;
}

/** @copydoc mringbuf_ReadBulk */
uint16_t mringbuf_ReadBulk(mringbuf_t *ptRB, uint8_t *pchData,
                            uint16_t hwLen)
{
    const uint16_t hwCount = mringbuf_PeekBulk(ptRB, pchData, hwLen);
    if (hwCount != 0U) {
        const uint16_t hwTail = ptRB->hwTail;
        __atomic_signal_fence(__ATOMIC_RELEASE);
        ptRB->hwTail = (uint16_t)((hwTail + hwCount) & ptRB->hwSizeMask);
    }
    return hwCount;
}

/** @copydoc mringbuf_PeekBulk */
uint16_t mringbuf_PeekBulk(mringbuf_t *ptRB, uint8_t *pchData,
                            uint16_t hwLen)
{
    if (hwLen == 0U) {
        return 0U;
    }
    const uint16_t hwUsed = mringbuf_GetUsed(ptRB);
    const uint16_t hwCount = hwLen < hwUsed ? hwLen : hwUsed;
    if (hwCount == 0U || pchData == NULL) {
        return hwCount;
    }
    const uint16_t hwTail = ptRB->hwTail;
    const uint16_t hwRoom = (uint16_t)(ptRB->hwSizeMask + 1U - hwTail);
    const uint16_t hwFirst = hwCount < hwRoom ? hwCount : hwRoom;
    (void)memcpy(pchData, &ptRB->pchBuffer[hwTail], hwFirst);
    if (hwCount > hwFirst) {
        (void)memcpy(&pchData[hwFirst], ptRB->pchBuffer,
                     (size_t)(hwCount - hwFirst));
    }
    return hwCount;
}
