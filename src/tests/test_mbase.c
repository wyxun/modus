/**
 * @file test_mbase.c
 * @brief Registration and message delivery through the real MODUS list.
 * @author Codex
 * @date 2026-12-19
 * @note From the MODUS root, compile the following as one command:
 * gcc -std=c11 -O2 -Wall -Wextra -Werror -Wno-deprecated-declarations
 * -D__NO_USE_ASSERT -D__NO_USE_LOG__ -Isrc -Ilib/plooc
 * src/tests/test_mbase.c src/mbase.c src/utilities/mlist.c -o test_mbase
 */
#include "mbase.h"
#include <assert.h>
#include <string.h>

static int _mbase_test_Dispatch(uintptr_t wParent)
{
    return wParent == 0U ? MODUS_EINVAL : MODUS_SUCCESS;
}

/** @brief Rejected sends must leave both delivery paths idle.
 * @param ptBase Registered recipient. @return None. */
static void _mbase_test_RejectEmpty(modus_base_t *ptBase)
{
    MODUS_MSG_ITEM_DECLARE(1U, Empty, 1U)
    MODUS_MSG_ITEM_INITIALISE_LIST(Empty);
    MODUS_MSG_DECLARE(Output, 1U)
    message_item_t *ptTx = MODUS_MSG_ITEM_GET_HANDLE(Empty);
    message_t *ptRx = MODUS_MSG_GET_HANDLE(Output);
    assert(mbase_MessagePost(1U, ptTx) == MODUS_EINVAL);
    assert(mbase_MessagePostToRing(1U, ptTx->pchMessage, 0U) == MODUS_EINVAL);
    ptTx->pchMessage = NULL;
    assert(mbase_MessagePost(1U, ptTx) == MODUS_EINVAL);
    assert(mbase_MessagePostToRing(1U, NULL, 0U) == MODUS_EINVAL);
    ptTx->hwLength = 1U;
    assert(mbase_MessagePost(1U, ptTx) == MODUS_EINVAL);
    assert(mbase_MessagePostToRing(1U, NULL, 1U) == MODUS_EINVAL);
    assert(mbase_EventPend(ptBase) == 0U);
    assert(mbase_MessagePend(ptBase, ptRx) == MODUS_ENODEV);
    assert(mbase_MessagePendFromRing(ptBase, ptRx->pchMessage, 1U) == 0);
}

/** @brief Verify FIFO order, rollback and wrap at every byte offset.
 * @param ptBase Registered receiver with 17 bytes of storage. @return None. */
static void _mbase_test_Ring(modus_base_t *ptBase)
{
    object_ring_buffer_t *ptRing = &ptBase->tRingBuffer;
    uint8_t chData[17] = {0};
    uint8_t chSaved[17] = {0};
    uint8_t chOut[17] = {0};
    for (uint16_t hwIndex = 0U; hwIndex < sizeof(chData); ++hwIndex) {
        chData[hwIndex] = (uint8_t)(hwIndex + 1U);
    }
    assert(mbase_MessagePostToRing(0U, chData, 1U) == MODUS_EINVAL);
    assert(mbase_MessagePostToRing(9U, chData, 1U) == MODUS_ENODEV);
    assert(mbase_MessagePostToRing(3U, chData, UINT16_MAX) == MODUS_EMAX);
    assert(mbase_EventPend(ptBase) == 0U);
    for (uint16_t hwStart = 0U; hwStart < sizeof(chData); ++hwStart) {
        ptRing->hwReadIndex = hwStart;
        ptRing->hwWriteIndex = hwStart;
        assert(mbase_EventPost(3U, Modus_Event01) == MODUS_SUCCESS);
        assert(mbase_MessagePostToRing(3U, chData, 5U) == MODUS_SUCCESS);
        assert(mbase_MessagePostToRing(3U, &chData[5], 7U) == MODUS_SUCCESS);
        assert(mbase_EventPend(ptBase) ==
               (Modus_Event01 | Modus_Event_Transition));
        const uint16_t hwEnd = ptRing->hwWriteIndex;
        memcpy(chSaved, ptRing->buffer, sizeof(chSaved));
        assert(mbase_MessagePostToRing(3U, chData, 1U) == MODUS_EAGAIN);
        assert(mbase_EventPend(ptBase) == 0U);
        memset(chOut, 0xAA, sizeof(chOut));
        assert(mbase_MessagePendFromRing(ptBase, chOut, 4U) == MODUS_EMAX);
        assert(chOut[0] == 0xAAU);
        assert(memcmp(chSaved, ptRing->buffer, sizeof(chSaved)) == 0);
        assert(ptRing->hwReadIndex == hwStart);
        assert(ptRing->hwWriteIndex == hwEnd);
        assert(mbase_MessagePendFromRing(ptBase, chOut, 17U) == 5);
        assert(memcmp(chOut, chData, 5U) == 0);
        assert(mbase_MessagePendFromRing(ptBase, chOut, 17U) == 7);
        assert(memcmp(chOut, &chData[5], 7U) == 0);
        assert(mbase_MessagePendFromRing(ptBase, chOut, 17U) == 0);
        assert(mbase_MessagePostToRing(3U, chData, 14U) == MODUS_SUCCESS);
        assert(mbase_MessagePendFromRing(ptBase, chOut, 17U) == 14);
        assert(memcmp(chOut, chData, 14U) == 0);
        assert(mbase_EventPend(ptBase) == Modus_Event_Transition);
    }
}

/** @brief Corrupt a production record and verify non-destructive failures.
 * @param ptBase Registered recipient. @return None. */
static void _mbase_test_Corruption(modus_base_t *ptBase)
{
    object_ring_buffer_t *ptRing = &ptBase->tRingBuffer;
    uint8_t chData[300] = {0};
    uint8_t chOut[300] = {0};
    uint8_t chStorage[303] = {0};
    const object_ring_buffer_t tSaved = *ptRing;
    assert(mbase_MessagePendFromRing(NULL, chOut, 1U) == MODUS_EINVAL);
    assert(mbase_MessagePendFromRing(ptBase, NULL, 1U) == MODUS_EINVAL);
    assert(mbase_MessagePendFromRing(ptBase, chOut, 0U) == MODUS_EINVAL);
    ptRing->hwBufferSize = 3U;
    assert(mbase_MessagePostToRing(3U, chData, 1U) == MODUS_ENXIO);
    assert(mbase_MessagePendFromRing(ptBase, chOut, 1U) == MODUS_ENXIO);
    ptBase->tListItem.pvOwner = NULL;
    assert(mbase_MessagePostToRing(3U, chData, 1U) == MODUS_EIO);
    ptBase->tListItem.pvOwner = ptBase;
    assert(mbase_EventPend(ptBase) == 0U);
    *ptRing = (object_ring_buffer_t){chStorage, 302U, 302U, 303U};
    memset(chData, 0x5A, sizeof(chData));
    assert(mbase_MessagePostToRing(3U, chData, 300U) == MODUS_SUCCESS);
    assert(chStorage[302] == 44U && chStorage[0] == 1U);
    assert(mbase_EventPend(ptBase) == Modus_Event_Transition);
    const uint16_t hwEnd = ptRing->hwWriteIndex;

    ptRing->hwWriteIndex = 0U;
    assert(mbase_MessagePendFromRing(ptBase, chOut, 300U) == MODUS_EIO);
    ptRing->hwWriteIndex = 1U;
    assert(mbase_MessagePendFromRing(ptBase, chOut, 300U) == MODUS_EIO);
    ptRing->hwWriteIndex = hwEnd;
    chStorage[302] = 0U;
    chStorage[0] = 0U;
    assert(mbase_MessagePendFromRing(ptBase, chOut, 300U) == MODUS_EIO);
    assert(ptRing->hwReadIndex == 302U && ptRing->hwWriteIndex == hwEnd);
    assert(chOut[0] == 0U);
    assert(chStorage[302] == 0U && chStorage[0] == 0U);
    chStorage[302] = 44U;
    chStorage[0] = 1U;
    assert(mbase_MessagePendFromRing(ptBase, chOut, 300U) == 300);
    assert(memcmp(chOut, chData, 300U) == 0);

    ptRing->hwReadIndex = 303U;
    assert(mbase_MessagePostToRing(3U, chData, 1U) == MODUS_EIO);
    assert(mbase_MessagePendFromRing(ptBase, chOut, 1U) == MODUS_EIO);
    ptRing->hwReadIndex = hwEnd;
    ptRing->hwWriteIndex = 303U;
    assert(mbase_MessagePostToRing(3U, chData, 1U) == MODUS_EIO);
    assert(mbase_MessagePendFromRing(ptBase, chOut, 1U) == MODUS_EIO);
    assert(mbase_EventPend(ptBase) == 0U);
    *ptRing = tSaved;
}

int main(void)
{
    modus_base_t tBase = {0};
    uint8_t chRing[8] = {0};
    modus_base_cfg_t tCfg = {
        .FcnInterface = {
            .Run = _mbase_test_Dispatch,
            .Clock = _mbase_test_Dispatch,
        },
        .wId = 1U, .wParent = (uintptr_t)&tBase,
        .pchRingBuffer = chRing, .hwRingSize = sizeof(chRing),
    };
    assert(mbase_Init(&tBase, &tCfg) == MODUS_SUCCESS);
    assert(mbase_EventPost(1U, Modus_Event00) == MODUS_SUCCESS);
    assert(mbase_EventPend(&tBase) == Modus_Event00);
    assert(mbase_EventPend(&tBase) == 0U);

    uint8_t chPayload[] = {1U, 2U, 3U};
    uint8_t chReadback[sizeof(chPayload)] = {0};
    assert(mbase_MessagePostToRing(1U, chPayload, sizeof(chPayload)) == 0);
    assert(mbase_MessagePendFromRing(&tBase, chReadback,
                                     sizeof(chReadback)) == 3);
    assert(memcmp(chPayload, chReadback, sizeof(chPayload)) == 0);
    assert(mbase_EventPend(&tBase) == Modus_Event_Transition);

    MODUS_MSG_ITEM_DECLARE(1U, Tx, 3U)
    MODUS_MSG_ITEM_INITIALISE_LIST(Tx);
    MODUS_MSG_ITEM_UPDATE(Tx, chPayload, sizeof(chPayload));
    MODUS_MSG_DECLARE(Rx, 3U)
    message_item_t *ptTx = MODUS_MSG_ITEM_GET_HANDLE(Tx);
    message_t *ptRx = MODUS_MSG_GET_HANDLE(Rx);
    assert(mbase_MessagePost(1U, ptTx) == MODUS_SUCCESS);
    assert(mbase_MessagePend(&tBase, ptRx) == 3);
    assert(memcmp(chPayload, ptRx->pchMessage, sizeof(chPayload)) == 0);

    assert(mbase_EventPend(&tBase) == Modus_Event_Transition);
    _mbase_test_RejectEmpty(&tBase);
    assert(mbase_MessagePostToRing(1U, chPayload, sizeof(chPayload)) == 0);
    assert(mbase_MessagePendFromRing(&tBase, chReadback,
                                     sizeof(chReadback)) == 3);
    assert(memcmp(chPayload, chReadback, sizeof(chPayload)) == 0);

    modus_base_t tSecond = {0};
    modus_base_cfg_t tSecondCfg = {.wId = 2U};
    assert(mbase_Init(&tSecond, &tSecondCfg) == MODUS_EAGAIN);
    assert(mbase_EventPost(2U, Modus_Event00) == MODUS_ENODEV);
    share_mem_t tShared = {0};
    tSecondCfg.wParent = (uintptr_t)&tSecond;
    assert(mbase_Init(&tSecond, &tSecondCfg) == MODUS_EINVAL);
    tSecondCfg.FcnInterface.Run = _mbase_test_Dispatch;
    assert(mbase_Init(&tSecond, &tSecondCfg) == MODUS_EINVAL);
    tSecondCfg.FcnInterface = tCfg.FcnInterface;
    tSecondCfg.ptShareMem = &tShared;
    assert(mbase_Init(&tSecond, &tSecondCfg) == MODUS_EINVAL);
    assert(mbase_GetBaseList()->wNumberOfItems == 1U);
    tShared.pchBuffer = chReadback;
    tShared.hwSize = sizeof(chReadback);
    assert(mbase_Init(&tSecond, &tSecondCfg) == MODUS_SUCCESS);
    assert(chReadback[0] == 0U);
    chReadback[0] = 42U;
    assert(mbase_Init(&tSecond, &tSecondCfg) == MODUS_EBUSY);
    assert(chReadback[0] == 42U);
    assert(mbase_GetBaseList()->wNumberOfItems == 2U);
    assert(mbase_MessagePostToRing(2U, chPayload, 3U) == MODUS_ENXIO);
    assert(mbase_EventPend(&tSecond) == 0U);
    assert(mbase_MessagePendFromRing(&tSecond, chReadback, 1U) == MODUS_ENXIO);

    modus_base_t tThird = {0};
    uint8_t chSmall[17] = {0};
    modus_base_cfg_t tThirdCfg = {
        .wId = 3U, .wParent = (uintptr_t)&tThird,
        .FcnInterface = tCfg.FcnInterface,
        .pchRingBuffer = chSmall, .hwRingSize = sizeof(chSmall),
    };
    assert(mbase_Init(&tThird, &tThirdCfg) == MODUS_SUCCESS);
    _mbase_test_Ring(&tThird);
    _mbase_test_Corruption(&tThird);

    assert(mbase_MessagePost(1U, ptTx) == MODUS_SUCCESS);
    assert(mbase_MessagePost(2U, ptTx) == MODUS_EBUSY);
    assert(mbase_MessagePend(&tBase, NULL) == MODUS_EINVAL);
    ptRx->hwMaxSize = 2U;
    ptRx->pchMessage[2] = 99U;
    assert(mbase_MessagePend(&tBase, ptRx) == MODUS_E2BIG);
    assert(ptRx->pchMessage[2] == 99U);
    ptRx->hwMaxSize = 3U;
    assert(mbase_MessagePend(&tBase, ptRx) == 3);
    assert(memcmp(chPayload, ptRx->pchMessage, sizeof(chPayload)) == 0);
    assert(mbase_MessagePend(&tBase, ptRx) == MODUS_ENODEV);
    ptTx->hwLength = 4U;
    assert(mbase_MessagePost(1U, ptTx) == MODUS_EINVAL);
    return 0;
}
