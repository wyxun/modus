/**
 * @file test_mbase_events.c
 * @brief Exercise dispatch, coalescing and event races from a cold start.
 * @author Codex
 * @date 2026-12-27
 * @note Run python src/tests/run_mbase_events.py from the MODUS root.
 */
#include "modus.h"
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>

#ifdef NDEBUG
#error "These regression tests require active assertions."
#endif

enum { ROUNDS = 100000 };

typedef modus_base_cfg_t event_client_cfg_t;
typedef struct {
    modus_base_t tBase;
    share_mem_t tShared;
    uint8_t chStatus;
    uint8_t chStorage[9];
    uint8_t chReceived[3];
    int nLength;
    uint32_t wEvents;
    unsigned int wClockOrder;
    unsigned int wRunOrder;
} event_client_t;

/* Track actual registration order, which can differ from source order. */
static struct {
    event_client_t *ptFirst;
    event_client_t *ptLast;
    unsigned int wClocks;
    unsigned int wRuns;
} s_tTrace;

extern const modus_init_info_t __start_init_infos[];
extern const modus_init_info_t __stop_init_infos[];

/** @brief Register the fixture using the same linker records as the host.
 * @param wObject Client address. @param wCfg Persistent base configuration.
 * @return Registration status.
 * @note A tick while the registry is only partly populated must do nothing. */
static int event_client_Init(uintptr_t wObject, uintptr_t wCfg)
{
    event_client_t *ptThis = (event_client_t *)wObject;
    event_client_cfg_t *ptCfg = (event_client_cfg_t *)wCfg;
    assert(ptThis != NULL && ptCfg != NULL);
    ptThis->tShared.pchBuffer = &ptThis->chStatus;
    ptThis->tShared.hwSize = sizeof(ptThis->chStatus);
    ptCfg->wParent = wObject;
    ptCfg->ptShareMem = &ptThis->tShared;
    ptCfg->pchRingBuffer = ptThis->chStorage;
    ptCfg->hwRingSize = sizeof(ptThis->chStorage);
    const int nStatus = mbase_Init(&ptThis->tBase, ptCfg);
    assert(nStatus == MODUS_SUCCESS);
    if (ptCfg->wId == 1U) {
        if (s_tTrace.ptFirst == NULL) {
            s_tTrace.ptFirst = ptThis;
        }
        s_tTrace.ptLast = ptThis;
    }
    modus_Clock();
    assert(s_tTrace.wClocks == 0U);
    return nStatus;
}

/** @brief Post a flag from the higher-ID clock, never touch queues.
 * @param wObject Scheduled client. @return Producer status. */
static int _event_client_Clock(uintptr_t wObject)
{
    event_client_t *ptThis = (event_client_t *)wObject;
    ++s_tTrace.wClocks;
    ptThis->wClockOrder = s_tTrace.wClocks;
    if (ptThis->tBase.wId == 2U) {
        const int nStatus = mbase_EventPost(1U, Modus_Event01);
        assert(nStatus == MODUS_SUCCESS);
        return nStatus;
    }
    return MODUS_SUCCESS;
}

/** @brief Consume one record per foreground pass even without a fresh flag.
 * @param wObject Scheduled client. @return Status for a valid queue. */
static int _event_client_Run(uintptr_t wObject)
{
    event_client_t *ptThis = (event_client_t *)wObject;
    ++s_tTrace.wRuns;
    ptThis->wRunOrder = s_tTrace.wRuns;
    ptThis->wEvents = mbase_EventPend(&ptThis->tBase);
    ptThis->nLength = mbase_MessagePendFromRing(
        &ptThis->tBase, ptThis->chReceived, sizeof(ptThis->chReceived));
    assert(ptThis->nLength >= 0);
    return MODUS_SUCCESS;
}

MODUS_DECLARE_OBJECT(event_client, Alpha,
    .wId = 1U,
    .FcnInterface = {.Run = _event_client_Run, .Clock = _event_client_Clock},
)
MODUS_DECLARE_OBJECT(event_client, Producer,
    .wId = 2U,
    .FcnInterface = {.Run = _event_client_Run, .Clock = _event_client_Clock},
)
MODUS_DECLARE_OBJECT(event_client, Beta,
    .wId = 1U,
    .FcnInterface = {.Run = _event_client_Run, .Clock = _event_client_Clock},
)

/** @brief Check merged notifications, ID routing and independent draining.
 * @param ptFirst Earlier client. @param ptLast Later client. @return None. */
static void _mbase_test_Delivery(event_client_t *ptFirst,
                                 event_client_t *ptLast)
{
    uint8_t chData[] = {0x31U, 0U, 0x33U};
    const uint8_t chFirst[] = {0x31U, 0U, 0x33U};
    const uint8_t chSecond[] = {0x42U, 0U, 0x33U};
    MODUS_MSG_ITEM_DECLARE(1U, Legacy, 3U)
    MODUS_MSG_ITEM_INITIALISE_LIST(Legacy);
    MODUS_MSG_ITEM_UPDATE(Legacy, chData, sizeof(chData));
    MODUS_MSG_DECLARE(Output, 3U)
    message_t *ptRx = MODUS_MSG_GET_HANDLE(Output);

    modus_Clock();
    modus_Clock();
    assert(s_tTrace.wClocks == 6U);
    assert(tProducer.wClockOrder == 4U);
    assert(ptLast->wClockOrder == 5U && ptFirst->wClockOrder == 6U);
    const uint32_t wFlags = Modus_Event29 | Modus_Event_Timeout;
    assert(mbase_EventPost(1U, wFlags) == MODUS_SUCCESS);
    assert(mbase_EventPost(1U, Modus_Event29) == MODUS_SUCCESS);
    assert(mbase_EventPost(2U, Modus_Event00) == MODUS_SUCCESS);
    assert(mbase_MessagePostToRing(1U, chData, 3U) == MODUS_SUCCESS);
    chData[0] = 0x42U;
    assert(mbase_MessagePostToRing(1U, chData, 1U) == MODUS_SUCCESS);
    (void)memset(chData, 0, sizeof(chData));
    assert(mbase_MessagePost(1U, MODUS_MSG_ITEM_GET_HANDLE(Legacy)) == 0);
    assert(mbase_ShareMemRead(1U) == &ptLast->tShared);
    ptLast->chStatus = 0x7EU;
    event_client_cfg_t *ptCfg = (ptLast == &tAlpha) ? &tAlphaCfg : &tBetaCfg;
    assert(mbase_Init(&ptLast->tBase, ptCfg) == MODUS_EBUSY);
    assert(ptLast->chStatus == 0x7EU);
    assert(mbase_GetBaseList()->wNumberOfItems == 3U);

    modus_Run();
    assert(s_tTrace.wRuns == 3U);
    assert(tProducer.wRunOrder == 1U && tProducer.wEvents == Modus_Event00);
    assert(ptLast->wRunOrder == 2U && ptFirst->wRunOrder == 3U);
    assert(ptFirst->wEvents == 0U && ptFirst->nLength == 0);
    assert(ptLast->wEvents == UINT32_C(0xE0000002));
    assert(ptLast->nLength == 3);
    assert(memcmp(ptLast->chReceived, chFirst, sizeof(chFirst)) == 0);
    assert(mbase_MessagePend(&ptFirst->tBase, ptRx) == MODUS_ENODEV);
    assert(mbase_MessagePend(&ptLast->tBase, ptRx) == 3);
    assert(memcmp(ptRx->pchMessage, chFirst, sizeof(chFirst)) == 0);

    modus_Run();
    assert(ptLast->wEvents == 0U && ptLast->nLength == 1);
    assert(memcmp(ptLast->chReceived, chSecond, sizeof(chSecond)) == 0);
    assert(tProducer.wEvents == 0U);
    modus_Run();
    assert(ptLast->wEvents == 0U && ptLast->nLength == 0);
    assert(memcmp(ptLast->chReceived, chSecond, sizeof(chSecond)) == 0);
}

/** @brief Reject bad posts without disturbing an already pending bit.
 * @param ptBase Registered client. @return None. */
static void _mbase_test_Reject(modus_base_t *ptBase)
{
    assert(mbase_EventPost(1U, Modus_Event00) == MODUS_SUCCESS);
    assert(mbase_EventPost(0U, Modus_Event01) == MODUS_EINVAL);
    assert(mbase_EventPost(1U, 0U) == MODUS_EINVAL);
    assert(mbase_EventPost(9U, Modus_Event01) == MODUS_ENODEV);
    assert(mbase_EventPend(NULL) == 0U);
    assert(mbase_EventPend(ptBase) == Modus_Event00);
    assert(mbase_EventPend(ptBase) == 0U);
}

/** @brief Rendezvous without spinning when the test runs on a single CPU.
 * @param ptBarrier Two-party barrier. @return None. */
static void _mbase_test_Wait(pthread_barrier_t *ptBarrier)
{
    const int nStatus = pthread_barrier_wait(ptBarrier);
    assert(nStatus == 0 || nStatus == PTHREAD_BARRIER_SERIAL_THREAD);
}

/** @brief Race the foreground take with a single distinct event bit.
 * @param pArg Start and completion barrier. @return NULL. */
static void *_mbase_test_Post(void *pArg)
{
    pthread_barrier_t *ptBarrier = pArg;
    for (unsigned int wRound = 0U; wRound < ROUNDS; ++wRound) {
        _mbase_test_Wait(ptBarrier);
        assert(mbase_EventPost(1U, Modus_Event01) == MODUS_SUCCESS);
        _mbase_test_Wait(ptBarrier);
    }
    return NULL;
}

/** @brief A late post must survive until the second take in this round.
 * @param ptBase Registered recipient. @return None.
 * @note Only flags race. Queue calls and registration stay serialized. */
static void _mbase_test_Race(modus_base_t *ptBase)
{
    pthread_barrier_t tBarrier = {0};
    pthread_t tProducerThread = {0};
    unsigned int wLatePosts = 0U;
    assert(pthread_barrier_init(&tBarrier, NULL, 2U) == 0);
    assert(pthread_create(&tProducerThread, NULL, _mbase_test_Post,
                          &tBarrier) == 0);
    for (unsigned int wRound = 0U; wRound < ROUNDS; ++wRound) {
        assert(mbase_EventPost(1U, Modus_Event00) == MODUS_SUCCESS);
        _mbase_test_Wait(&tBarrier);
        const uint32_t wFirst = mbase_EventPend(ptBase);
        _mbase_test_Wait(&tBarrier);
        const uint32_t wSecond = mbase_EventPend(ptBase);
        assert((wFirst & Modus_Event00) != 0U);
        assert((wFirst & wSecond) == 0U);
        assert((wFirst | wSecond) == (Modus_Event00 | Modus_Event01));
        assert(mbase_EventPend(ptBase) == 0U);
        if (wSecond != 0U) {
            ++wLatePosts;
        }
    }
    assert(pthread_join(tProducerThread, NULL) == 0);
    assert(pthread_barrier_destroy(&tBarrier) == 0);
    assert(printf("Producer bit observed on first take %u, second take %u\n",
                  ROUNDS - wLatePosts, wLatePosts) >= 0);
}

/** @brief Enter production startup with an empty registry.
 * @return Zero when all checks pass. */
int main(void)
{
    modus_t tModus = {.ptAppFlash = NULL};
    const uintptr_t wSpan =
        (uintptr_t)__stop_init_infos - (uintptr_t)__start_init_infos;
    assert(wSpan == 3U * sizeof(modus_init_info_t));
    assert(mbase_GetBaseList()->wNumberOfItems == 0U);
    modus_Init(&tModus);
    assert(mbase_GetBaseList()->wNumberOfItems == 3U);
    assert(s_tTrace.ptFirst != NULL && s_tTrace.ptLast != NULL);
    assert(s_tTrace.ptFirst != s_tTrace.ptLast);
    _mbase_test_Delivery(s_tTrace.ptFirst, s_tTrace.ptLast);
    _mbase_test_Reject(&s_tTrace.ptLast->tBase);
    _mbase_test_Race(&s_tTrace.ptLast->tBase);
    assert(puts("PASS startup, duplicate IDs, notifications and event race")
           >= 0);
    return 0;
}
