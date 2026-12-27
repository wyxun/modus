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

#ifdef NDEBUG
#error "These regression tests require active assertions."
#endif

/** @brief Supply the scheduler callbacks required by mbase_Init.
 * @param wParent Registered owner. @return Owner validation status. */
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

/** @brief Fail a read against a nonzero destination and an unrelated flag.
 * @param ptBase Receiver with storage. @param hwCapacity Advertised capacity.
 * @param nExpected Expected failure status. @return None. */
static void _mbase_test_RejectRead(modus_base_t *ptBase, uint16_t hwCapacity,
                                  int nExpected)
{
    const object_ring_buffer_t tBefore = ptBase->tRingBuffer;
    uint8_t chStorage[303] = {0};
    uint8_t chOut[300] = {0};
    uint8_t chSaved[sizeof(chOut)] = {0};
    assert(tBefore.hwBufferSize <= sizeof(chStorage));
    assert(hwCapacity <= sizeof(chOut));
    (void)memcpy(chStorage, tBefore.buffer, tBefore.hwBufferSize);
    (void)memset(chOut, 0xA5, sizeof(chOut));
    (void)memcpy(chSaved, chOut, sizeof(chOut));
    assert(mbase_EventPost(ptBase->wId, Modus_Event29) == MODUS_SUCCESS);
    assert(mbase_MessagePendFromRing(ptBase, chOut, hwCapacity) == nExpected);
    assert(memcmp(chOut, chSaved, sizeof(chOut)) == 0);
    assert(memcmp(tBefore.buffer, chStorage, tBefore.hwBufferSize) == 0);
    assert(ptBase->tRingBuffer.hwReadIndex == tBefore.hwReadIndex);
    assert(ptBase->tRingBuffer.hwWriteIndex == tBefore.hwWriteIndex);
    assert(mbase_EventPend(ptBase) == Modus_Event29);
}

/** @brief Verify FIFO order, rollback and wrap at every byte offset.
 * @param ptBase Registered receiver with 17 bytes of storage. @return None. */
static void _mbase_test_Ring(modus_base_t *ptBase)
{
    const object_ring_buffer_t *ptRing = &ptBase->tRingBuffer;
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

    /* Real records advance 7 + 9 + 7 + 16 bytes, visiting all 17 offsets. */
    for (uint16_t hwPass = 0U; hwPass < sizeof(chData); ++hwPass) {
        const uint16_t hwStart = ptRing->hwReadIndex;
        assert(hwStart == (hwPass * 39U) % sizeof(chData));
        assert(ptRing->hwWriteIndex == hwStart);
        assert(mbase_EventPost(3U, Modus_Event01) == MODUS_SUCCESS);
        assert(mbase_MessagePostToRing(3U, chData, 5U) == MODUS_SUCCESS);
        assert(mbase_MessagePostToRing(3U, &chData[5], 7U) == MODUS_SUCCESS);
        assert(mbase_EventPend(ptBase) ==
               (Modus_Event01 | Modus_Event_Transition));
        const uint16_t hwEnd = ptRing->hwWriteIndex;
        (void)memcpy(chSaved, ptRing->buffer, sizeof(chSaved));
        assert(mbase_EventPost(3U, Modus_Event00) == MODUS_SUCCESS);
        assert(mbase_MessagePostToRing(3U, chData, 1U) == MODUS_EAGAIN);
        assert(mbase_MessagePostToRing(3U, &chData[12], 5U) == MODUS_EAGAIN);
        assert(mbase_MessagePostToRing(3U, chData, 15U) == MODUS_EMAX);
        assert(mbase_EventPend(ptBase) == Modus_Event00);
        assert(memcmp(chSaved, ptRing->buffer, sizeof(chSaved)) == 0);
        assert(ptRing->hwReadIndex == hwStart);
        assert(ptRing->hwWriteIndex == hwEnd);
        _mbase_test_RejectRead(ptBase, 4U, MODUS_EMAX);
        assert(mbase_MessagePendFromRing(ptBase, chOut, 5U) == 5);
        assert(memcmp(chOut, chData, 5U) == 0);

        /* The retry fits only after the first read. It must follow record 2. */
        assert(mbase_MessagePostToRing(3U, &chData[12], 5U) == MODUS_SUCCESS);
        assert(mbase_MessagePendFromRing(ptBase, chOut, 17U) == 7);
        assert(memcmp(chOut, &chData[5], 7U) == 0);
        assert(mbase_MessagePendFromRing(ptBase, chOut, 17U) == 5);
        assert(memcmp(chOut, &chData[12], 5U) == 0);
        assert(memcmp(&chOut[5], &chData[10], 2U) == 0);
        assert(mbase_EventPend(ptBase) == Modus_Event_Transition);
        (void)memcpy(chSaved, chOut, sizeof(chSaved));
        assert(mbase_MessagePendFromRing(ptBase, chOut, 17U) == 0);
        assert(memcmp(chOut, chSaved, sizeof(chOut)) == 0);
        assert(mbase_MessagePostToRing(3U, chData, 14U) == MODUS_SUCCESS);
        assert(mbase_MessagePendFromRing(ptBase, chOut, 17U) == 14);
        assert(memcmp(chOut, chData, 14U) == 0);
        assert(mbase_EventPend(ptBase) == Modus_Event_Transition);
    }
}

/** @brief Corrupt a real split header, then recover the original frame.
 * @param ptBase Registered receiver with 303 bytes of storage. @return None. */
static void _mbase_test_Corruption(modus_base_t *ptBase)
{
    object_ring_buffer_t *ptRing = &ptBase->tRingBuffer;
    uint8_t chData[300] = {0};
    uint8_t chOut[300] = {0};
    for (uint16_t hwIndex = 0U; hwIndex < sizeof(chData); ++hwIndex) {
        chData[hwIndex] = (uint8_t)(hwIndex & 0xFFU);
    }
    assert(mbase_MessagePostToRing(4U, chData, 300U) == MODUS_SUCCESS);
    assert(mbase_MessagePendFromRing(ptBase, chOut, 300U) == 300);
    assert(memcmp(chOut, chData, 300U) == 0);
    assert(ptRing->hwReadIndex == 302U && ptRing->hwWriteIndex == 302U);
    chData[0] = 0x5AU;
    assert(mbase_MessagePostToRing(4U, chData, 300U) == MODUS_SUCCESS);
    const uint8_t chLow = ptRing->buffer[302];
    const uint8_t chHigh = ptRing->buffer[0];
    assert(chLow == 44U && chHigh == 1U);
    assert(mbase_EventPend(ptBase) == Modus_Event_Transition);
    const uint16_t hwEnd = ptRing->hwWriteIndex;

    /* Expose a partial header, a header alone, then all but one payload byte.
     * The storage still contains the entire original record in each case. */
    ptRing->hwWriteIndex = 0U;
    _mbase_test_RejectRead(ptBase, 300U, MODUS_EIO);
    ptRing->hwWriteIndex = 1U;
    _mbase_test_RejectRead(ptBase, 300U, MODUS_EIO);
    ptRing->hwWriteIndex = (uint16_t)(hwEnd - 1U);
    _mbase_test_RejectRead(ptBase, 300U, MODUS_EIO);
    ptRing->hwWriteIndex = hwEnd;
    ptRing->buffer[302] = 0U;
    ptRing->buffer[0] = 0U;
    _mbase_test_RejectRead(ptBase, 300U, MODUS_EIO);
    ptRing->buffer[302] = chLow;
    ptRing->buffer[0] = chHigh;
    _mbase_test_RejectRead(ptBase, 299U, MODUS_EMAX);
    assert(mbase_MessagePendFromRing(ptBase, chOut, 300U) == 300);
    assert(memcmp(chOut, chData, 300U) == 0);

    assert(mbase_MessagePendFromRing(NULL, chOut, 1U) == MODUS_EINVAL);
    assert(mbase_MessagePendFromRing(ptBase, NULL, 1U) == MODUS_EINVAL);
    _mbase_test_RejectRead(ptBase, 0U, MODUS_EINVAL);
    ptRing->hwReadIndex = 303U;
    assert(mbase_MessagePostToRing(4U, chData, 1U) == MODUS_EIO);
    _mbase_test_RejectRead(ptBase, 1U, MODUS_EIO);
    ptRing->hwReadIndex = hwEnd;
    ptRing->hwWriteIndex = 303U;
    assert(mbase_MessagePostToRing(4U, chData, 1U) == MODUS_EIO);
    _mbase_test_RejectRead(ptBase, 1U, MODUS_EIO);
    ptRing->hwWriteIndex = hwEnd;
    ptRing->hwBufferSize = 3U;
    assert(mbase_MessagePostToRing(4U, chData, 1U) == MODUS_ENXIO);
    _mbase_test_RejectRead(ptBase, 1U, MODUS_ENXIO);
    ptRing->hwBufferSize = 303U;
    ptBase->tListItem.pvOwner = NULL;
    assert(mbase_MessagePostToRing(4U, chData, 1U) == MODUS_EIO);
    assert(mbase_EventPost(4U, Modus_Event01) == MODUS_EIO);
    ptBase->tListItem.pvOwner = ptBase;
    assert(mbase_EventPend(ptBase) == 0U);
}

/** @brief The legacy queue takes the highest key, newest equal key first.
 * @param ptBase First recipient. @return None. */
static void _mbase_test_Legacy(modus_base_t *ptBase)
{
    const uint8_t chFirst[] = {0x31U};
    const uint8_t chLast[] = {0x42U, 0x43U};
    const uint8_t chHigh[] = {0x51U, 0x52U, 0x53U};
    const uint8_t chSaved[] = {0x91U, 0x92U, 0x93U};
    MODUS_MSG_ITEM_DECLARE(1U, First, 1U)
    MODUS_MSG_ITEM_DECLARE(1U, Last, 2U)
    MODUS_MSG_ITEM_DECLARE(1U, High, 3U)
    MODUS_MSG_ITEM_INITIALISE_LIST(First);
    MODUS_MSG_ITEM_INITIALISE_LIST(Last);
    MODUS_MSG_ITEM_INITIALISE_LIST(High);
    MODUS_MSG_ITEM_UPDATE(First, chFirst, sizeof(chFirst));
    MODUS_MSG_ITEM_UPDATE(Last, chLast, sizeof(chLast));
    MODUS_MSG_ITEM_UPDATE(High, chHigh, sizeof(chHigh));
    MODUS_MSG_DECLARE(Rx, 3U)
    MODUS_MSG_UPDATE(Rx, chSaved, sizeof(chSaved));
    MODUS_MSG_UPDATE(Rx, chSaved, 1U);
    message_t *ptRx = MODUS_MSG_GET_HANDLE(Rx);
    message_item_t *ptHigh = MODUS_MSG_ITEM_GET_HANDLE(High);
    MLIST_SET_ITEM_VALUE(&ptHigh->tListItem, 7U);
    assert(mbase_MessagePost(1U, ptHigh) == MODUS_SUCCESS);
    assert(mbase_MessagePost(1U, MODUS_MSG_ITEM_GET_HANDLE(First)) == 0);
    assert(mbase_MessagePost(1U, MODUS_MSG_ITEM_GET_HANDLE(Last)) == 0);
    assert(mbase_EventPend(ptBase) == Modus_Event_Transition);
    assert(mbase_MessagePost(2U, ptHigh) == MODUS_EBUSY);
    assert(mbase_MessagePend(ptBase, NULL) == MODUS_EINVAL);
    ptRx->hwMaxSize = 2U;
    assert(mbase_MessagePend(ptBase, ptRx) == MODUS_E2BIG);
    assert(ptRx->hwLength == 1U);
    assert(memcmp(ptRx->pchMessage, chSaved, sizeof(chSaved)) == 0);
    assert(mbase_MessagePost(1U, ptHigh) == MODUS_EBUSY);
    assert(mbase_EventPend(ptBase) == 0U);

    ptRx->hwMaxSize = 3U;
    assert(mbase_MessagePend(ptBase, ptRx) == 3);
    assert(memcmp(ptRx->pchMessage, chHigh, sizeof(chHigh)) == 0);
    assert(mbase_MessagePend(ptBase, ptRx) == 2);
    assert(memcmp(ptRx->pchMessage, chLast, sizeof(chLast)) == 0);
    assert(ptRx->pchMessage[2] == chHigh[2]);
    assert(mbase_MessagePend(ptBase, ptRx) == 1);
    assert(ptRx->hwLength == 1U && ptRx->pchMessage[0] == chFirst[0]);
    assert(ptRx->pchMessage[1] == chLast[1]);
    assert(mbase_MessagePend(ptBase, ptRx) == MODUS_ENODEV);
    assert(ptRx->hwLength == 1U && ptRx->pchMessage[0] == chFirst[0]);
    assert(mbase_MessagePost(1U, ptHigh) == MODUS_SUCCESS);
    assert(mbase_MessagePend(ptBase, ptRx) == 3);
    assert(mbase_EventPend(ptBase) == Modus_Event_Transition);
    ptHigh->hwLength = 4U;
    assert(mbase_MessagePost(1U, ptHigh) == MODUS_EINVAL);
}

/** @brief Confirm the legacy path copies one complete message.
 * @param ptBase Registered recipient. @return None. */
static void _mbase_test_LegacyDelivery(modus_base_t *ptBase)
{
    const uint8_t chPayload[] = {1U, 2U, 3U};
    MODUS_MSG_ITEM_DECLARE(1U, Tx, 3U)
    MODUS_MSG_ITEM_INITIALISE_LIST(Tx);
    MODUS_MSG_ITEM_UPDATE(Tx, chPayload, sizeof(chPayload));
    MODUS_MSG_DECLARE(Rx, 3U)
    message_item_t *ptTx = MODUS_MSG_ITEM_GET_HANDLE(Tx);
    message_t *ptRx = MODUS_MSG_GET_HANDLE(Rx);
    assert(mbase_MessagePost(1U, ptTx) == MODUS_SUCCESS);
    assert(mbase_MessagePend(ptBase, ptRx) == 3);
    assert(memcmp(chPayload, ptRx->pchMessage, sizeof(chPayload)) == 0);
    assert(mbase_EventPend(ptBase) == Modus_Event_Transition);
}

/** @brief Register before delivery and inject errors after normal traffic.
 * @return Zero on success. */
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

    _mbase_test_LegacyDelivery(&tBase);
    _mbase_test_RejectEmpty(&tBase);
    assert(mbase_MessagePostToRing(1U, chPayload, sizeof(chPayload)) == 0);
    assert(mbase_MessagePendFromRing(&tBase, chReadback,
                                     sizeof(chReadback)) == 3);
    assert(memcmp(chPayload, chReadback, sizeof(chPayload)) == 0);
    assert(mbase_EventPend(&tBase) == Modus_Event_Transition);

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

    modus_base_t tFourth = {0};
    uint8_t chLarge[303] = {0};
    modus_base_cfg_t tFourthCfg = {
        .wId = 4U, .wParent = (uintptr_t)&tFourth,
        .FcnInterface = tCfg.FcnInterface,
        .pchRingBuffer = chLarge, .hwRingSize = sizeof(chLarge),
    };
    assert(mbase_Init(&tFourth, &tFourthCfg) == MODUS_SUCCESS);
    _mbase_test_Corruption(&tFourth);
    _mbase_test_Legacy(&tBase);
    assert(mbase_EventPend(&tSecond) == 0U);
    return 0;
}
