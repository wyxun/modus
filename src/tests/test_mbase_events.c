/**
 * @file test_mbase_events.c
 * @brief Race the production event producer against foreground consumption.
 * @author Codex
 * @date 2026-12-21
 * @note Use the test_mbase.c build command with this file and -pthread.
 */
#include "mbase.h"
#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>

enum { ROUNDS = 100000 };

typedef struct {
    atomic_uint wStart;
    atomic_uint wDone;
} event_race_t;

/** @brief Supply required scheduler callbacks. @param wParent Owner.
 * @return Registration fixture status. */
static int _mbase_test_Dispatch(uintptr_t wParent)
{
    return wParent == 0U ? MODUS_EINVAL : MODUS_SUCCESS;
}

/** @brief Post once per round, allowing either side to win the race.
 * @param pArg Shared round counters. @return NULL. */
static void *_mbase_test_Post(void *pArg)
{
    event_race_t *ptRace = pArg;
    for (unsigned int wRound = 1U; wRound <= ROUNDS; ++wRound) {
        while (atomic_load(&ptRace->wStart) != wRound) {
            /* The previous round must be fully drained. */
        }
        assert(mbase_EventPost(1U, Modus_Event01) == MODUS_SUCCESS);
        atomic_store(&ptRace->wDone, wRound);
    }
    return NULL;
}

int main(void)
{
    event_race_t tRace = {0};
    modus_base_t tBase = {0};
    modus_base_cfg_t tCfg = {
        .wId = 1U,
        .wParent = (uintptr_t)&tBase,
        .FcnInterface = {
            .Run = _mbase_test_Dispatch,
            .Clock = _mbase_test_Dispatch,
        },
    };
    pthread_t tProducer = {0};
    assert(mbase_Init(&tBase, &tCfg) == MODUS_SUCCESS);
    assert(pthread_create(&tProducer, NULL, _mbase_test_Post, &tRace) == 0);
    for (unsigned int wRound = 1U; wRound <= ROUNDS; ++wRound) {
        assert(mbase_EventPost(1U, Modus_Event00) == MODUS_SUCCESS);
        atomic_store(&tRace.wStart, wRound);
        const uint32_t wFirst = mbase_EventPend(&tBase);
        while (atomic_load(&tRace.wDone) != wRound) {
            /* A late post must remain available to the second take. */
        }
        const uint32_t wSecond = mbase_EventPend(&tBase);
        assert((wFirst & Modus_Event00) != 0U);
        assert((wFirst & wSecond) == 0U);
        assert((wFirst | wSecond) == (Modus_Event00 | Modus_Event01));
    }
    assert(pthread_join(tProducer, NULL) == 0);
    puts("Concurrent event delivery passed");
    return 0;
}
