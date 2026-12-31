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

typedef struct {
    uint32_t wId;
    bool bNoClock;
    bool bFail;
} event_client_cfg_t;

typedef struct {
    modus_base_t tBase;
    uint8_t chStorage[9];
    uint8_t chReceived[3];
    int nLength;
    uint32_t wEvents;
    unsigned int wClockOrder;
    unsigned int wRunOrder;
} event_client_t;

static event_client_t *s_first;
static unsigned s_wClocks;
static unsigned s_wRuns;
static unsigned s_wDuplicates;
static unsigned s_wRejected;
static unsigned s_wBoardTicks;
static int s_iFirstError;

extern const uint8_t __start_init_infos[];
extern const uint8_t __stop_init_infos[];

/** @brief Probe the order without relying on link order. */
static int event_client_Clock(uintptr_t addr)
{
    event_client_t *self = (event_client_t *)addr;
    self->wClockOrder = ++s_wClocks;
    if (self->tBase.wId == 3U) {
        return mbase_EventPost(1U, Modus_Event01);
    }
    return MODUS_SUCCESS;
}

/** @brief Drain only one message per pass even if two posts coalesced. */
static int event_client_Run(uintptr_t addr)
{
    event_client_t *self = (event_client_t *)addr;
    self->wRunOrder = ++s_wRuns;
    self->wEvents = mbase_EventPend(&self->tBase);
    self->nLength = mbase_MessagePendFromRing(
        &self->tBase, self->chReceived, sizeof(self->chReceived));
    assert(self->nLength >= 0);
    return MODUS_SUCCESS;
}

/** @brief Independent board hooks still run with class Clock stripped. */
void mdi_Init(void) {}
void mdi_Service(void) {}
void mdi_Clock(void) { ++s_wBoardTicks; }

/** @brief Register an instance or deliberately fail after publication. */
static int event_client_Init(uintptr_t addr, uintptr_t config)
{
    static const modus_interface_t full = {
        .Run = event_client_Run, .Clock = event_client_Clock,
    };
    static const modus_interface_t runOnly = {.Run = event_client_Run};
    event_client_t *self = (event_client_t *)addr;
    const event_client_cfg_t *cfg = (const event_client_cfg_t *)config;
    const modus_base_cfg_t base = {
        .wId = cfg->wId,
        .wParent = addr,
        .pchRingBuffer = self->chStorage,
        .hwRingSize = sizeof(self->chStorage),
        .ptInterface = cfg->bNoClock ? &runOnly : &full,
    };
    int rc = mbase_CanRegister(&self->tBase, cfg->wId);
    if (rc == MODUS_EEXIST) {
        assert(cfg->wId == 1U && s_first != NULL);
        ++s_wDuplicates;
    } else {
        assert(rc == 0 && mbase_Init(&self->tBase, &base) == 0);
        assert(mbase_CanRegister(&self->tBase, cfg->wId) == MODUS_EBUSY);
        if (cfg->wId == 1U) {
            s_first = self;
        }
        if (cfg->bFail) {
            rc = MODUS_EIO;
            ++s_wRejected;
        }
    }
    if (rc < 0 && s_iFirstError == 0) {
        s_iFirstError = rc;
    }
    modus_Run();
    modus_Clock();
    assert(s_wRuns == 0U && s_wBoardTicks == 0U);
    return rc;
}

MODUS_DECLARE_OBJECT(event_client, Alpha, .wId = 1U)
MODUS_DECLARE_OBJECT(event_client, Slow, .wId = 2U, .bNoClock = true)
MODUS_DECLARE_OBJECT(event_client, Producer, .wId = 3U)
MODUS_DECLARE_OBJECT(event_client, Beta, .wId = 1U)
MODUS_DECLARE_OBJECT(event_client, Broken, .wId = 4U, .bFail = true)

/** @brief Confirm order, ID routing, isolation and independent draining. */
static void _mbase_test_Delivery(event_client_t *first)
{
    const uint8_t chFirst[] = {0x31U, 0U, 0x33U};
    uint8_t second = 0x42U;
    modus_Clock();
    assert(s_wBoardTicks == 1U);
#if MODUS_CLASS_CLOCK_ENABLE
    assert(s_wClocks == 2U && tProducer.wClockOrder == 1U);
    assert(first->wClockOrder == 2U);
    const uint32_t clockEvent = Modus_Event01;
#else
    assert(s_wClocks == 0U);
    const uint32_t clockEvent = 0U;
#endif
    assert(tSlow.wClockOrder == 0U);
    assert(mbase_EventPost(1U, Modus_Event29 | Modus_Event_Timeout) == 0);
    assert(mbase_EventPost(1U, Modus_Event29) == 0);
    assert(mbase_EventPost(2U, Modus_Event00) == 0);
    assert(mbase_MessagePostToRing(1U, chFirst, 3U) == 0);
    assert(mbase_MessagePostToRing(1U, &second, 1U) == 0);
    second = 0U;
    modus_Run();
    assert(s_wRuns == 3U && tProducer.wRunOrder == 1U);
    assert(tSlow.wRunOrder == 2U && first->wRunOrder == 3U);
    assert(tSlow.wEvents == Modus_Event00 && tSlow.nLength == 0);
    assert(first->wEvents == (UINT32_C(0xE0000000) | clockEvent));
    assert(first->nLength == 3);
    assert(memcmp(first->chReceived, chFirst, sizeof(chFirst)) == 0);
    modus_Run();
    assert(s_wRuns == 6U && first->nLength == 1);
    assert(first->wEvents == 0U && first->chReceived[0] == 0x42U);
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

/** @brief Enter actual startup with an empty registry. */
int main(void)
{
    modus_t hw = {0};
    const uintptr_t span =
        (uintptr_t)__stop_init_infos - (uintptr_t)__start_init_infos;
    assert(span == 5U * sizeof(modus_init_info_t));
    assert(mbase_First() == NULL);
    const int rc = modus_Init(&hw);
    assert(rc == s_iFirstError && rc < 0);
    assert(s_wDuplicates == 1U && s_wRejected == 1U);
    assert(s_first == &tAlpha || s_first == &tBeta);
    assert(mbase_First() == &tProducer.tBase);
    assert(tProducer.tBase.ptNext == &tSlow.tBase);
    assert(tSlow.tBase.ptNext == &s_first->tBase);
    assert(s_first->tBase.ptNext == NULL);
    assert(mbase_EventPost(4U, Modus_Event01) == MODUS_ENODEV);
    assert(modus_Init(&hw) == MODUS_EBUSY);
    assert(mbase_CanRegister(&tBroken.tBase, 4U) == MODUS_EBUSY);
    _mbase_test_Delivery(s_first);
    _mbase_test_Reject(&s_first->tBase);
    _mbase_test_Race(&s_first->tBase);
    assert(puts("PASS startup, rollback, routing, clock and event race") >= 0);
    return 0;
}
