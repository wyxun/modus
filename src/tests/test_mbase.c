/**
 * @file test_mbase.c
 * @brief Check registration, event delivery and complete Ring messages.
 * @author Modus contributors
 * @date 2026-12-31
 * @note Run python tests/test_message_ring.py from the MODUS root.
 */
#include "mbase.h"
#include "mbase_internal.h"
#include <assert.h>
#include <string.h>

#ifdef NDEBUG
#error "These regression tests require active assertions."
#endif

/** @brief Verify delivery of the stored parent address.
 * @param wParent Registered owner. @return Owner validation status. */
static int mbase_test_Dispatch(uintptr_t wParent)
{
    return wParent == 0U ? MODUS_EINVAL : MODUS_SUCCESS;
}

static const modus_interface_t s_tInterface = {
    .Run = mbase_test_Dispatch,
};
static const modus_interface_t s_tTimed = {
    .Run = mbase_test_Dispatch,
    .Clock = mbase_test_Dispatch,
};

/** @brief Reject invalid configurations before modifying caller storage.
 * @param ptBase Unregistered storage reused after failure. @return None. */
static void mbase_test_RejectConfig(modus_base_t *ptBase)
{
    uint8_t chRing[4] = {0};
    uint8_t chSaved[sizeof(*ptBase)] = {0};
    (void)memset(ptBase, 0xA5, sizeof(*ptBase));
    (void)memcpy(chSaved, ptBase, sizeof(chSaved));
    modus_base_cfg_t tCfg = {0};
    assert(mbase_First() == NULL);
    mbase_DebugListBase();
    assert(mbase_CanRegister(NULL, 1U) == MODUS_EINVAL);
    assert(mbase_CanRegister(ptBase, 0U) == MODUS_EINVAL);
    assert(mbase_Init(NULL, &tCfg) == MODUS_EINVAL);
    assert(mbase_Init(ptBase, NULL) == MODUS_EINVAL);
    assert(mbase_Init(ptBase, &tCfg) == MODUS_EINVAL);
    tCfg.wId = 1U;
    assert(mbase_Init(ptBase, &tCfg) == MODUS_EAGAIN);
    tCfg.wParent = (uintptr_t)ptBase;
    assert(mbase_Init(ptBase, &tCfg) == MODUS_EINVAL);
    const modus_interface_t tMissingRun = {.Clock = mbase_test_Dispatch};
    tCfg.ptInterface = &tMissingRun;
    assert(mbase_Init(ptBase, &tCfg) == MODUS_EINVAL);
    tCfg.ptInterface = &s_tInterface;
    tCfg.hwRingSize = sizeof(chRing);
    assert(mbase_Init(ptBase, &tCfg) == MODUS_EINVAL);
    tCfg.pchRingBuffer = chRing;
    tCfg.hwRingSize = 0U;
    assert(mbase_Init(ptBase, &tCfg) == MODUS_EINVAL);
    tCfg.hwRingSize = 3U;
    assert(mbase_Init(ptBase, &tCfg) == MODUS_EINVAL);
    assert(memcmp(chSaved, ptBase, sizeof(chSaved)) == 0);
    assert(mbase_First() == NULL);
    assert(mbase_EventPost(1U, Modus_Event00) == MODUS_ENODEV);
    assert(mbase_CanRegister(ptBase, 1U) == MODUS_SUCCESS);
}

/** @brief Register with a short-lived configuration and shared callbacks.
 * @param ptBase Object storage. @param wId Unique nonzero object ID.
 * @param pchRing Optional storage. @param hwSize Ring size in bytes.
 * @return None. */
static void mbase_test_Register(modus_base_t *ptBase, uint32_t wId,
                                uint8_t *pchRing, uint16_t hwSize)
{
    const modus_base_cfg_t tCfg = {
        .wId = wId,
        .wParent = (uintptr_t)ptBase,
        .pchRingBuffer = pchRing,
        .hwRingSize = hwSize,
        .ptInterface = wId == 2U ? &s_tTimed : &s_tInterface,
    };
    assert(mbase_CanRegister(ptBase, wId) == MODUS_SUCCESS);
    assert(mbase_Init(ptBase, &tCfg) == MODUS_SUCCESS);
    assert(ptBase->wId == wId && ptBase->wParent == (uintptr_t)ptBase);
    assert(ptBase->ptInterface == tCfg.ptInterface);
    assert(ptBase->tRingBuffer.buffer == pchRing);
    assert(ptBase->tRingBuffer.hwBufferSize == hwSize);
    assert(ptBase->tRingBuffer.hwReadIndex == 0U);
    assert(ptBase->tRingBuffer.hwWriteIndex == 0U);
    assert(mbase_EventPend(ptBase) == 0U);
}

/** @brief Remove a failed parent's links without touching other objects.
 * @param ptReady Previously registered object with ID 3. @return None. */
static void mbase_test_Discard(const modus_base_t *ptReady)
{
    modus_base_t tFailed[3] = {0};
    const uintptr_t wParent = (uintptr_t)&tFailed[0];
    const uint32_t wIds[] = {1U, 4U, 5U};
    for (unsigned int i = 0U; i < 3U; ++i) {
        const modus_base_cfg_t tCfg = {
            .wId = wIds[i], .wParent = wParent, .ptInterface = &s_tTimed,
        };
        assert(mbase_Init(&tFailed[i], &tCfg) == MODUS_SUCCESS);
    }
    mbase_DiscardInit(0U);
    mbase_DiscardInit((uintptr_t)&tFailed[1]);
    assert(mbase_First() == &tFailed[2]);
    assert(tFailed[2].ptNext == &tFailed[1]);
    assert(tFailed[1].ptNext == ptReady);
    assert(ptReady->ptNext == &tFailed[0]);
    assert(mbase_EventPost(3U, Modus_Event01) == MODUS_SUCCESS);
    mbase_DiscardInit(wParent);
    assert(mbase_First() == ptReady && ptReady->ptNext == NULL);
    for (unsigned int i = 0U; i < 3U; ++i) {
        assert(tFailed[i].ptNext == NULL);
        assert(mbase_EventPost(wIds[i], Modus_Event00) == MODUS_ENODEV);
        assert(mbase_CanRegister(&tFailed[i], wIds[i]) == MODUS_SUCCESS);
    }
    mbase_test_Register(&tFailed[0], 1U, NULL, 0U);
    assert(ptReady->ptNext == &tFailed[0]);
    mbase_DiscardInit(wParent);
    assert(ptReady->ptNext == NULL);
}

/** @brief Check the minimum Ring size and registry failure isolation.
 * @param ptBase Registered receiver with four bytes. @return None. */
static void mbase_test_Duplicate(modus_base_t *ptBase)
{
    const uint8_t chValue = 0x7EU;
    uint8_t chOut = 0U;
    assert(mbase_MessagePostToRing(1U, &chValue, 0U) == MODUS_EINVAL);
    assert(mbase_MessagePostToRing(1U, NULL, 0U) == MODUS_EINVAL);
    assert(mbase_MessagePostToRing(1U, NULL, 1U) == MODUS_EINVAL);
    assert(mbase_EventPend(ptBase) == 0U);
    assert(mbase_MessagePendFromRing(ptBase, &chOut, 1U) == 0);
    assert(mbase_EventPost(1U, Modus_Event00) == MODUS_SUCCESS);
    assert(mbase_MessagePostToRing(1U, &chValue, 1U) == MODUS_SUCCESS);
    assert(mbase_MessagePostToRing(1U, &chValue, 1U) == MODUS_EAGAIN);

    modus_base_t tOther = {0};
    modus_base_cfg_t tCfg = {
        .wId = 1U, .wParent = (uintptr_t)&tOther, .ptInterface = &s_tTimed,
    };
    assert(mbase_CanRegister(&tOther, 1U) == MODUS_EEXIST);
    assert(mbase_Init(&tOther, &tCfg) == MODUS_EEXIST);
    assert(tOther.wId == 0U && tOther.ptInterface == NULL);
    assert(mbase_Init(ptBase, &tCfg) == MODUS_EBUSY);
    /* ID 4 is encountered before this address in the registry. */
    tCfg.wId = 4U;
    assert(mbase_CanRegister(ptBase, 4U) == MODUS_EBUSY);
    assert(mbase_Init(ptBase, &tCfg) == MODUS_EBUSY);
    tCfg.wId = 9U;
    assert(mbase_CanRegister(&tOther, 9U) == MODUS_SUCCESS);
    assert(mbase_Init(ptBase, &tCfg) == MODUS_EBUSY);
    assert(ptBase->ptInterface == &s_tInterface && ptBase->wId == 1U);
    assert(ptBase->wParent == (uintptr_t)ptBase);
    assert(mbase_EventPend(ptBase) ==
           (Modus_Event00 | Modus_Event_Transition));
    assert(mbase_MessagePendFromRing(ptBase, &chOut, 1U) == 1);
    assert(chOut == chValue);
    assert(mbase_MessagePendFromRing(ptBase, &chOut, 1U) == 0);
}

/** @brief Check explicit Ring opt-out and independent event delivery.
 * @param ptBase Registered receiver without storage. @return None. */
static void mbase_test_NoRing(modus_base_t *ptBase)
{
    const uint8_t chValue = 3U;
    uint8_t chOut = 0U;
    assert(mbase_EventPost(2U, Modus_Event01) == MODUS_SUCCESS);
    assert(mbase_EventPost(0U, Modus_Event00) == MODUS_EINVAL);
    assert(mbase_EventPost(2U, 0U) == MODUS_EINVAL);
    assert(mbase_EventPend(NULL) == 0U);
    assert(mbase_MessagePostToRing(2U, &chValue, 1U) == MODUS_ENXIO);
    assert(mbase_MessagePendFromRing(ptBase, &chOut, 1U) == MODUS_ENXIO);
    assert(chOut == 0U);
    assert(mbase_EventPend(ptBase) == Modus_Event01);
}

/** @brief Fail a read against a nonzero destination and an unrelated flag.
 * @param ptBase Receiver with storage. @param hwCapacity Advertised capacity.
 * @param nExpected Expected failure status. @return None. */
static void mbase_test_RejectRead(modus_base_t *ptBase, uint16_t hwCapacity,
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
 * @param ptBase Receiver with 17 bytes of storage. @return None. */
static void mbase_test_Ring(modus_base_t *ptBase)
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
        mbase_test_RejectRead(ptBase, 4U, MODUS_EMAX);
        assert(mbase_MessagePendFromRing(ptBase, chOut, 5U) == 5);
        assert(memcmp(chOut, chData, 5U) == 0);

        /* Only the first read frees room. Retry follows record 2. */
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
 * @param ptBase Receiver with 303 bytes of storage. @return None. */
static void mbase_test_Corruption(modus_base_t *ptBase)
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
    mbase_test_RejectRead(ptBase, 300U, MODUS_EIO);
    ptRing->hwWriteIndex = 1U;
    mbase_test_RejectRead(ptBase, 300U, MODUS_EIO);
    ptRing->hwWriteIndex = (uint16_t)(hwEnd - 1U);
    mbase_test_RejectRead(ptBase, 300U, MODUS_EIO);
    ptRing->hwWriteIndex = hwEnd;
    ptRing->buffer[302] = 0U;
    ptRing->buffer[0] = 0U;
    mbase_test_RejectRead(ptBase, 300U, MODUS_EIO);
    ptRing->buffer[302] = chLow;
    ptRing->buffer[0] = chHigh;
    mbase_test_RejectRead(ptBase, 299U, MODUS_EMAX);
    assert(mbase_MessagePendFromRing(ptBase, chOut, 300U) == 300);
    assert(memcmp(chOut, chData, 300U) == 0);

    assert(mbase_MessagePendFromRing(NULL, chOut, 1U) == MODUS_EINVAL);
    assert(mbase_MessagePendFromRing(ptBase, NULL, 1U) == MODUS_EINVAL);
    mbase_test_RejectRead(ptBase, 0U, MODUS_EINVAL);
    ptRing->hwReadIndex = 303U;
    assert(mbase_MessagePostToRing(4U, chData, 1U) == MODUS_EIO);
    mbase_test_RejectRead(ptBase, 1U, MODUS_EIO);
    ptRing->hwReadIndex = hwEnd;
    ptRing->hwWriteIndex = 303U;
    assert(mbase_MessagePostToRing(4U, chData, 1U) == MODUS_EIO);
    mbase_test_RejectRead(ptBase, 1U, MODUS_EIO);
    ptRing->hwWriteIndex = hwEnd;
    ptRing->hwBufferSize = 3U;
    assert(mbase_MessagePostToRing(4U, chData, 1U) == MODUS_ENXIO);
    mbase_test_RejectRead(ptBase, 1U, MODUS_ENXIO);
    ptRing->hwBufferSize = 303U;
    assert(mbase_EventPend(ptBase) == 0U);
}

/** @brief Exercise 16-bit limits with a full, wrapped Ring.
 * @param ptBase Receiver with UINT16_MAX bytes. @return None. */
static void mbase_test_Maximum(modus_base_t *ptBase)
{
    static uint8_t chData[UINT16_MAX - 3U];
    const uint16_t hwMax = sizeof(chData);
    for (uint32_t wIndex = 0U; wIndex < hwMax; ++wIndex) {
        chData[wIndex] = (uint8_t)(wIndex & 0xFFU);
    }
    for (unsigned int wPass = 0U; wPass < 2U; ++wPass) {
        assert(mbase_MessagePostToRing(UINT32_MAX, chData, hwMax) ==
               MODUS_SUCCESS);
        (void)memset(chData, 0xAA, sizeof(chData));
        assert(mbase_MessagePendFromRing(ptBase, chData, hwMax) == hwMax);
        for (uint32_t wIndex = 0U; wIndex < hwMax; ++wIndex) {
            assert(chData[wIndex] == (uint8_t)(wIndex & 0xFFU));
        }
        assert(mbase_EventPend(ptBase) == Modus_Event_Transition);
    }
}

/** @brief Lock the registry without changing dispatch or event delivery.
 * @param ptBases Expected nodes in ascending ID order. @return None. */
static void mbase_test_Seal(const modus_base_t *ptBases)
{
    modus_base_t tLate = {0};
    const modus_base_cfg_t tCfg = {
        .wId = 9U, .wParent = (uintptr_t)&tLate, .ptInterface = &s_tTimed,
    };
    assert(mbase_CanRegister(&tLate, tCfg.wId) == MODUS_SUCCESS);
    mbase_Seal();
    mbase_Seal();
    mbase_DiscardInit(ptBases[4].wParent);
    assert(mbase_CanRegister(&tLate, tCfg.wId) == MODUS_EBUSY);
    assert(mbase_Init(&tLate, &tCfg) == MODUS_EBUSY);
    assert(tLate.wId == 0U);
    assert(mbase_EventPost(tCfg.wId, Modus_Event00) == MODUS_ENODEV);
    const modus_base_t *ptNode = mbase_First();
    for (uint32_t wIndex = 5U; wIndex > 0U; --wIndex) {
        assert(ptNode == &ptBases[wIndex - 1U]);
        assert(ptNode->ptInterface->Run(ptNode->wParent) == MODUS_SUCCESS);
        ptNode = ptNode->ptNext;
    }
    assert(ptNode == NULL);
    mbase_DebugListBase();
}

/** @brief Register in mixed order, then test preservation and delivery.
 * @return Zero on success. */
int main(void)
{
    modus_base_t tBases[5] = {0};
    uint8_t chMinimum[4] = {0xAAU};
    uint8_t chSmall[17] = {0};
    uint8_t chLarge[303] = {0};
    static uint8_t chMaximum[UINT16_MAX];
    mbase_test_RejectConfig(&tBases[0]);
    mbase_test_Register(&tBases[2], 3U, chSmall, sizeof(chSmall));
    mbase_test_Discard(&tBases[2]);
    assert(mbase_EventPend(&tBases[2]) == Modus_Event01);
    mbase_test_Register(&tBases[0], 1U, chMinimum, sizeof(chMinimum));
    assert(chMinimum[0] == 0xAAU);
    mbase_test_Register(&tBases[4], UINT32_MAX, chMaximum,
                        sizeof(chMaximum));
    mbase_test_Register(&tBases[1], 2U, NULL, 0U);
    mbase_test_Register(&tBases[3], 4U, chLarge, sizeof(chLarge));
    assert(tBases[2].ptInterface == tBases[0].ptInterface);
    assert(tBases[2].ptInterface->Clock == NULL);
    assert(tBases[1].ptInterface->Clock == mbase_test_Dispatch);
    mbase_test_Duplicate(&tBases[0]);
    mbase_test_Seal(tBases);
    mbase_test_NoRing(&tBases[1]);
    mbase_test_Ring(&tBases[2]);
    mbase_test_Corruption(&tBases[3]);
    mbase_test_Maximum(&tBases[4]);
    return 0;
}
