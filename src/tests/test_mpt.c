/**
 * @file    test_mpt.c
 * @brief   Check resumption and cleanup against the production MPT macros.
 * @author  MODUS contributors
 * @date    2026-12-31
 * @note    Run python tests/test_mpt.py from the repository root.
 */
#include "mpt.h"
#if __STDC_HOSTED__
#include <assert.h>
#ifdef NDEBUG
#error "MPT regression tests require assertions."
#endif
#define CHECK(expr) assert(expr)
#else
#define CHECK(expr) do { if (!(expr)) { __builtin_trap(); } } while (0)
#endif

_Static_assert(MPT_COMPLETE == 0 && MPT_PENDING == 1, "MPT protocol");
_Static_assert(sizeof(mpt_result_t) == sizeof(int32_t), "MPT result width");
_Static_assert((mpt_result_t)-1 < 0, "MPT errors must stay signed");
#if UINTPTR_MAX == UINT32_MAX
_Static_assert(sizeof(mpt_t) == 8U, "One resume pointer and one timestamp");
#endif

static volatile uint32_t s_wNow;

/** @brief Supply a deterministic wrapping clock. @return Microseconds. */
mtime_tick_t mtime_Now(void)
{
    return s_wNow;
}

/** @brief Model the clock port without linking a hardware timer.
 * @param start Recorded tick. @param period Timeout in microseconds.
 * @return True when the unsigned elapsed interval reaches the timeout. */
bool mtime_IsExpired(mtime_tick_t start, mtime_tick_t period)
{
    return (mtime_Now() - start) >= period;
}

typedef enum {
    WAIT, DELAY, WAIT_LIMIT, FAIL, PLAIN, CHILD, OP, OP_LIMIT, RETRY
} path_t;

typedef struct {
    mpt_t tFrame;
    mpt_t tChild;
    path_t tPath;
    uint32_t wLimit;
    bool bReady;
    mpt_result_t tSync;
    mpt_result_t tRun;
    mpt_result_t tCancel;
    mpt_result_t tResult;
    unsigned int wEntries;
    unsigned int wChecks;
    unsigned int wTrace;
    unsigned int wRuns;
    unsigned int wCancels;
    unsigned int wCancelWaits;
    unsigned int wResults;
    unsigned int wFinished;
} job_t;

/** @brief Append a digit to the observable exit order.
 * @param p Job. @param wDigit Event. @return None.
 * @note Outer DEFER 1, ERRDEFER 2, inner DEFER 3, separate cases 4 and 5,
 *       child 8, OP cancel 9. */
static void mpt_test_Mark(job_t *p, unsigned int wDigit)
{
    p->wTrace = 10U * p->wTrace + wDigit;
}

/** @brief Count polls to detect duplicated or cancelled work.
 * @param p Job. @return Current condition. */
static bool mpt_test_Ready(job_t *p)
{
    ++p->wChecks;
    return p->bReady;
}

/** @brief Detect repeated evaluation of a synchronous operation.
 * @param p Job. @return Scripted synchronous status. */
static mpt_result_t mpt_test_Sync(job_t *p)
{
    ++p->wEntries;
    return p->tSync;
}

/** @brief Suspend inside native switch cases and nested cleanup scopes.
 * @param p Job. @param a Requested action. @return MPT status. */
static MPT_TASK mpt_result_t mpt_test_Flow(job_t *p, mpt_action_t a)
{
    MPT(&p->tFrame, a) {
        MPT_DEFER(mpt_test_Mark(p, 1U));
        {
            MPT_ERRDEFER(mpt_test_Mark(p, 2U));
            MPT_TRY(mpt_test_Sync(p));
            {
                MPT_DEFER(mpt_test_Mark(p, 3U));
                switch (p->tPath) {
                case WAIT:
                    MPT_WAIT(mpt_test_Ready(p));
#if MPT_TEST_EXTRA
                    MPT_YIELD();
#endif
                    /* Both sites must be distinct on one physical line. */
                    MPT_YIELD(); MPT_YIELD();
                    break;
                case DELAY:
                    MPT_DELAY(MTIME_MS(5));
                    break;
                case WAIT_LIMIT:
                    MPT_WAIT_TIMEOUT(mpt_test_Ready(p), MTIME_MS(10));
                    break;
                default:
                    MPT_FAIL(p->tRun);
                    break;
                }
                MPT_FINISH();
            }
        }
    }
}

/** @brief Exercise the implicit RUN form.
 * @param pt Independent frame. @return Immediate success. */
static MPT_TASK mpt_result_t mpt_test_Zero(mpt_t *pt)
{
    MPT(pt) {
        MPT_DELAY(0U);
        MPT_FINISH();
    }
}

/** @brief Give each switch branch an independent cleanup guard.
 * @param p Job. @param a Requested action. @return MPT status.
 * @note A case label opens no scope. Each guard needs its own braces. */
static MPT_TASK mpt_result_t mpt_test_Branch(job_t *p, mpt_action_t a)
{
    MPT(&p->tFrame, a) {
        switch (p->tPath) {
        case WAIT: {
            MPT_DEFER(mpt_test_Mark(p, 4U));
            MPT_WAIT(p->bReady);
            MPT_FINISH();
            break;
        }
        case DELAY: {
            MPT_DEFER(mpt_test_Mark(p, 5U));
            MPT_DELAY(MTIME_MS(1));
            MPT_FINISH();
            break;
        }
        default:
            MPT_FAIL(MODUS_EINVAL);
            break;
        }
    }
}

/** @brief Simulate an operation whose cancellation can itself suspend.
 * @param p Job. @param wTag User argument before the appended action.
 * @param a Action forwarded by the parent. @return Scripted status. */
static mpt_result_t mpt_test_Op(job_t *p, unsigned int wTag, mpt_action_t a)
{
    CHECK(wTag == 42U);
    if (a == MPT_ACTION_RUN) {
        ++p->wRuns;
        return p->tRun;
    }
    CHECK(a == MPT_ACTION_CANCEL);
    ++p->wCancels;
    if (p->wCancels <= p->wCancelWaits) {
        return MPT_PENDING;
    }
    mpt_test_Mark(p, 9U);
    return p->tCancel;
}

/** @brief Give a real child its own resumption and cleanup.
 * @param p Job. @param a Requested action. @return MPT status. */
static MPT_TASK mpt_result_t mpt_test_Child(job_t *p, mpt_action_t a)
{
    MPT(&p->tChild, a) {
        MPT_DEFER(mpt_test_Mark(p, 8U));
        MPT_YIELD();
        MPT_TRY(p->tRun);
        MPT_FINISH();
    }
}

/** @brief Compare plain polls, child tasks and cancellable operations.
 * @param p Job. @param a Requested action. @return MPT status. */
static MPT_TASK mpt_result_t mpt_test_Parent(job_t *p, mpt_action_t a)
{
    MPT(&p->tFrame, a) {
        MPT_DEFER(mpt_test_Mark(p, 1U));
        {
            MPT_ERRDEFER(mpt_test_Mark(p, 2U));
            switch (p->tPath) {
            case PLAIN:
                MPT_AWAIT(mpt_test_Op(p, 42U, MPT_ACTION_RUN));
                break;
            case CHILD:
                MPT_AWAIT_OP(mpt_test_Child, p);
                break;
            case OP:
                MPT_AWAIT_OP(mpt_test_Op, p, 42U);
                break;
            case OP_LIMIT:
                MPT_AWAIT_OP_TIMEOUT(p->wLimit, mpt_test_Op, p, 42U);
                break;
            case RETRY:
                do {
                    MPT_AWAIT_OP_RESULT(p->tResult, mpt_test_Op, p, 42U);
                    ++p->wResults;
                    if (p->tResult == MODUS_EAGAIN) {
                        MPT_YIELD();
                    }
                } while (p->tResult == MODUS_EAGAIN);
                break;
            default:
                MPT_FAIL(MODUS_EINVAL);
                break;
            }
            ++p->wFinished;
            MPT_FINISH();
        }
    }
}

/** @brief Interleave two frames and resume past the original case selector.
 * @return None. */
static void mpt_test_Interleave(void)
{
    job_t t = {.tPath = WAIT};
    job_t u = {.tPath = DELAY};
    CHECK(mpt_test_Zero(NULL) == MODUS_EINVAL);
    CHECK(mpt_test_Zero(&u.tFrame) == MPT_COMPLETE);
    CHECK(mpt_test_Flow(&t, MPT_ACTION_CANCEL) == MPT_COMPLETE);
    CHECK(t.wEntries == 0U && t.wTrace == 0U);
    CHECK(mpt_test_Flow(&t, MPT_ACTION_RUN) == MPT_PENDING);
    CHECK(t.wChecks == 1U && t.tFrame.pResume != NULL);
    CHECK(mpt_test_Flow(&t, (mpt_action_t)7) == MODUS_EINVAL);
    CHECK(t.wChecks == 1U && t.tFrame.pResume != NULL);
    s_wNow = UINT32_MAX - 4999U;
    CHECK(mpt_test_Flow(&u, MPT_ACTION_RUN) == MPT_PENDING);
    CHECK(u.tFrame.wStartTick == s_wNow);
    t.tPath = FAIL;
    t.tSync = MODUS_EIO;
    CHECK(mpt_test_Flow(&t, MPT_ACTION_RUN) == MPT_PENDING);
    CHECK(t.wChecks == 2U && t.wTrace == 0U);
    s_wNow = UINT32_MAX;
    CHECK(mpt_test_Flow(&u, MPT_ACTION_RUN) == MPT_PENDING);
    CHECK(u.wTrace == 0U);
    t.bReady = true;
    CHECK(mpt_test_Flow(&t, MPT_ACTION_RUN) == MPT_PENDING);
    CHECK(t.wChecks == 3U);
    s_wNow = 0U;
    CHECK(mpt_test_Flow(&u, MPT_ACTION_RUN) == MPT_COMPLETE);
    CHECK(u.wTrace == 31U && u.tFrame.pResume == NULL);
#if MPT_TEST_EXTRA
    CHECK(mpt_test_Flow(&t, MPT_ACTION_RUN) == MPT_PENDING);
#endif
    CHECK(mpt_test_Flow(&t, MPT_ACTION_RUN) == MPT_PENDING);
    CHECK(t.wTrace == 0U);
    CHECK(mpt_test_Flow(&t, MPT_ACTION_RUN) == MPT_COMPLETE);
    CHECK(t.wTrace == 31U && t.wEntries == 1U && t.wChecks == 3U);
    CHECK(t.tFrame.pResume == NULL);

    u.wTrace = 0U;
    CHECK(mpt_test_Flow(&u, MPT_ACTION_RUN) == MPT_PENDING);
    CHECK(u.wEntries == 2U);
    s_wNow = 2500U;
    CHECK(mpt_test_Flow(&u, MPT_ACTION_CANCEL) == MPT_COMPLETE);
    CHECK(u.wTrace == 321U && u.tFrame.pResume == NULL);
    CHECK(mpt_test_Flow(&u, MPT_ACTION_CANCEL) == MPT_COMPLETE);
    CHECK(u.wTrace == 321U && u.wEntries == 2U);
}

/** @brief Cancelling case two must never run case one's cleanup.
 * @return None. */
static void mpt_test_CaseGuards(void)
{
    job_t t = {.tPath = WAIT};
    job_t u = {.tPath = DELAY};
    CHECK(mpt_test_Branch(&t, MPT_ACTION_RUN) == MPT_PENDING);
    CHECK(mpt_test_Branch(&u, MPT_ACTION_RUN) == MPT_PENDING);
    CHECK(t.wTrace == 0U && u.wTrace == 0U);
    CHECK(mpt_test_Branch(&u, MPT_ACTION_CANCEL) == MPT_COMPLETE);
    CHECK(u.wTrace == 5U && t.wTrace == 0U);
    t.bReady = true;
    CHECK(mpt_test_Branch(&t, MPT_ACTION_RUN) == MPT_COMPLETE);
    CHECK(t.wTrace == 4U && u.wTrace == 5U);
}

/** @brief Verify signed failures and reject nonterminal sync results.
 * @return None. */
static void mpt_test_Errors(void)
{
    job_t t = {.tPath = FAIL, .tSync = MODUS_EBUSY};
    CHECK(mpt_test_Flow(&t, MPT_ACTION_RUN) == MODUS_EBUSY);
    CHECK(t.wTrace == 21U && t.wEntries == 1U);
    t.tSync = MPT_PENDING;
    CHECK(mpt_test_Flow(&t, MPT_ACTION_RUN) == MODUS_EINVAL);
    t.tSync = 7;
    CHECK(mpt_test_Flow(&t, MPT_ACTION_RUN) == MODUS_EINVAL);
    t.tSync = MPT_COMPLETE;
    t.tRun = INT32_MIN;
    t.wTrace = 0U;
    CHECK(mpt_test_Flow(&t, MPT_ACTION_RUN) == INT32_MIN);
    CHECK(t.wTrace == 321U && t.tFrame.pResume == NULL);
    t.tRun = MPT_COMPLETE;
    CHECK(mpt_test_Flow(&t, MPT_ACTION_RUN) == MODUS_EINVAL);
    t.tRun = MPT_PENDING;
    CHECK(mpt_test_Flow(&t, MPT_ACTION_RUN) == MODUS_EINVAL);
}

/** @brief A true condition wins even on the exact deadline after wrap.
 * @return None. */
static void mpt_test_Deadline(void)
{
    for (unsigned int i = 0U; i < 2U; ++i) {
        job_t t = {.tPath = WAIT_LIMIT};
        s_wNow = UINT32_MAX - 9U;
        CHECK(mpt_test_Flow(&t, MPT_ACTION_RUN) == MPT_PENDING);
        s_wNow = 9989U;
        CHECK(mpt_test_Flow(&t, MPT_ACTION_RUN) == MPT_PENDING);
        CHECK(t.wTrace == 0U && t.wChecks == 2U);
        t.bReady = i != 0U;
        s_wNow = 9990U;
        const mpt_result_t tExpected = t.bReady ? MPT_COMPLETE
                                                : MODUS_ETIMEDOUT;
        CHECK(mpt_test_Flow(&t, MPT_ACTION_RUN) == tExpected);
        CHECK(t.wChecks == 3U && t.wTrace == (t.bReady ? 31U : 321U));
    }
    job_t t = {.tPath = WAIT_LIMIT};
    CHECK(mpt_test_Flow(&t, MPT_ACTION_RUN) == MPT_PENDING);
    t.bReady = true;
    CHECK(mpt_test_Flow(&t, MPT_ACTION_CANCEL) == MPT_COMPLETE);
    CHECK(t.wChecks == 1U && t.wTrace == 321U);
}

/** @brief Propagate child errors and unwind both frames in order.
 * @return None. */
static void mpt_test_Await(void)
{
    const path_t tPaths[] = {PLAIN, OP, OP_LIMIT};
    for (size_t i = 0U; i < sizeof(tPaths) / sizeof(tPaths[0]); ++i) {
        job_t t = {.tPath = tPaths[i], .wLimit = MTIME_MS(1),
                   .tRun = MPT_PENDING};
        CHECK(mpt_test_Parent(&t, MPT_ACTION_RUN) == MPT_PENDING);
        CHECK(t.wTrace == 0U && t.wRuns == 1U);
        t.tRun = MODUS_EIO;
        CHECK(mpt_test_Parent(&t, MPT_ACTION_RUN) == MODUS_EIO);
        CHECK(t.wTrace == 21U && t.wRuns == 2U && t.wFinished == 0U);
        t.tRun = 2;
        CHECK(mpt_test_Parent(&t, MPT_ACTION_RUN) == MODUS_EINVAL);
        t.tRun = MPT_COMPLETE;
        CHECK(mpt_test_Parent(&t, MPT_ACTION_RUN) == MPT_COMPLETE);
        CHECK(t.wRuns == 4U && t.wFinished == 1U && t.wCancels == 0U);
    }

    job_t t = {.tPath = CHILD, .tRun = MODUS_EIO};
    CHECK(mpt_test_Parent(&t, MPT_ACTION_RUN) == MPT_PENDING);
    CHECK(t.tFrame.pResume != NULL && t.tChild.pResume != NULL);
    CHECK(mpt_test_Parent(&t, MPT_ACTION_RUN) == MODUS_EIO);
    CHECK(t.wTrace == 821U && t.wFinished == 0U);
    CHECK(t.tFrame.pResume == NULL && t.tChild.pResume == NULL);
    t.wTrace = 0U;
    CHECK(mpt_test_Parent(&t, MPT_ACTION_RUN) == MPT_PENDING);
    CHECK(mpt_test_Parent(&t, MPT_ACTION_CANCEL) == MPT_COMPLETE);
    CHECK(t.wTrace == 821U && t.wFinished == 0U);
    CHECK(t.tFrame.pResume == NULL && t.tChild.pResume == NULL);
}

/** @brief Capture only terminal RUN results and retry at the same site.
 * @return None. */
static void mpt_test_Results(void)
{
    job_t t = {.tPath = RETRY, .tRun = MPT_PENDING, .tResult = MODUS_EIO};
    CHECK(mpt_test_Parent(&t, MPT_ACTION_RUN) == MPT_PENDING);
    CHECK(t.tResult == MODUS_EIO && t.wResults == 0U);
    t.tRun = MODUS_EAGAIN;
    CHECK(mpt_test_Parent(&t, MPT_ACTION_RUN) == MPT_PENDING);
    CHECK(t.tResult == MODUS_EAGAIN && t.wResults == 1U);
    t.tRun = MPT_PENDING;
    CHECK(mpt_test_Parent(&t, MPT_ACTION_RUN) == MPT_PENDING);
    CHECK(t.tResult == MODUS_EAGAIN && t.wResults == 1U);
    CHECK(t.wTrace == 0U && t.wRuns == 3U);
    t.tRun = MPT_COMPLETE;
    CHECK(mpt_test_Parent(&t, MPT_ACTION_RUN) == MPT_COMPLETE);
    CHECK(t.tResult == MPT_COMPLETE && t.wResults == 2U);
    CHECK(t.wRuns == 4U && t.wTrace == 1U && t.wFinished == 1U);
    t.tRun = 7;
    CHECK(mpt_test_Parent(&t, MPT_ACTION_RUN) == MPT_COMPLETE);
    CHECK(t.tResult == MODUS_EINVAL);
}

/** @brief Pending cleanup owns the child until acknowledgement.
 * @return None. */
static void mpt_test_Cancel(void)
{
    job_t t = {.tPath = PLAIN, .tRun = MPT_PENDING};
    CHECK(mpt_test_Parent(&t, MPT_ACTION_RUN) == MPT_PENDING);
    CHECK(mpt_test_Parent(&t, MPT_ACTION_CANCEL) == MPT_COMPLETE);
    CHECK(t.wRuns == 1U && t.wCancels == 0U && t.wTrace == 21U);

    /* Cancellation between attempts must leave the finished child alone. */
    job_t v = {.tPath = RETRY, .tRun = MODUS_EAGAIN};
    CHECK(mpt_test_Parent(&v, MPT_ACTION_RUN) == MPT_PENDING);
    CHECK(mpt_test_Parent(&v, MPT_ACTION_CANCEL) == MPT_COMPLETE);
    CHECK(v.wRuns == 1U && v.wCancels == 0U && v.wTrace == 21U);
    CHECK(v.tResult == MODUS_EAGAIN && v.wFinished == 0U);

    const path_t tPaths[] = {OP, RETRY};
    for (size_t i = 0U; i < sizeof(tPaths) / sizeof(tPaths[0]); ++i) {
        job_t u = {.tPath = tPaths[i], .tRun = MPT_PENDING,
                   .tCancel = MODUS_EAGAIN, .wCancelWaits = 1U,
                   .tResult = MODUS_EIO};
        CHECK(mpt_test_Parent(&u, MPT_ACTION_CANCEL) == MPT_COMPLETE);
        CHECK(u.wRuns == 0U && u.wCancels == 0U && u.wTrace == 0U);
        CHECK(mpt_test_Parent(&u, MPT_ACTION_RUN) == MPT_PENDING);
        CHECK(mpt_test_Parent(&u, MPT_ACTION_CANCEL) == MPT_PENDING);
        CHECK(u.wRuns == 1U && u.wCancels == 1U && u.wTrace == 0U);
        CHECK(mpt_test_Parent(&u, MPT_ACTION_RUN) == MODUS_EAGAIN);
        CHECK(u.wRuns == 1U && u.wCancels == 2U && u.wTrace == 921U);
        CHECK(u.tResult == MODUS_EIO && u.wResults == 0U);
        CHECK(u.wFinished == 0U && u.tFrame.pResume == NULL);

        /* A fresh attempt must not inherit the previous cancel state. */
        u.tCancel = MPT_COMPLETE;
        u.wTrace = 0U;
        CHECK(mpt_test_Parent(&u, MPT_ACTION_RUN) == MPT_PENDING);
        CHECK(mpt_test_Parent(&u, MPT_ACTION_CANCEL) == MPT_COMPLETE);
        CHECK(u.wRuns == 2U && u.wCancels == 3U && u.wTrace == 921U);
        CHECK(u.tResult == MODUS_EIO && u.wFinished == 0U);
    }
}

/** @brief Check timeout, external cancellation and cleanup priority.
 * @return None. */
static void mpt_test_Timeout(void)
{
    static const struct {
        mpt_action_t tAtDeadline;
        mpt_action_t tWhilePending;
        mpt_result_t tCancel;
        mpt_result_t tExpected;
    } tCases[] = {
        {MPT_ACTION_RUN, MPT_ACTION_RUN, MPT_COMPLETE, MODUS_ETIMEDOUT},
        {MPT_ACTION_CANCEL, MPT_ACTION_RUN, MPT_COMPLETE, MPT_COMPLETE},
        {MPT_ACTION_CANCEL, MPT_ACTION_CANCEL, MPT_COMPLETE, MPT_COMPLETE},
        {MPT_ACTION_RUN, MPT_ACTION_CANCEL, MPT_COMPLETE, MPT_COMPLETE},
        {MPT_ACTION_RUN, MPT_ACTION_RUN, MODUS_EIO, MODUS_EIO},
        {MPT_ACTION_RUN, MPT_ACTION_CANCEL, MODUS_EIO, MODUS_EIO},
        {MPT_ACTION_RUN, MPT_ACTION_RUN, 7, MODUS_EINVAL},
    };
    for (size_t i = 0U; i < sizeof(tCases) / sizeof(tCases[0]); ++i) {
        job_t t = {.tPath = OP_LIMIT, .wLimit = MTIME_MS(10),
                   .tRun = MPT_PENDING, .wCancelWaits = 2U,
                   .tCancel = tCases[i].tCancel};
        s_wNow = UINT32_MAX - 9U;
        CHECK(mpt_test_Parent(&t, MPT_ACTION_RUN) == MPT_PENDING);
        s_wNow = 9989U;
        CHECK(mpt_test_Parent(&t, MPT_ACTION_RUN) == MPT_PENDING);
        CHECK(t.wRuns == 2U && t.wCancels == 0U);
        t.tRun = MPT_COMPLETE;
        s_wNow = 9990U;
        CHECK(mpt_test_Parent(&t, tCases[i].tAtDeadline) == MPT_PENDING);
        CHECK(t.wCancels == 1U && t.wTrace == 0U);
        CHECK(mpt_test_Parent(&t, tCases[i].tWhilePending) == MPT_PENDING);
        CHECK(t.wCancels == 2U && t.wTrace == 0U);
        CHECK(mpt_test_Parent(&t, MPT_ACTION_RUN) == tCases[i].tExpected);
        CHECK(t.wRuns == 2U && t.wCancels == 3U && t.wTrace == 921U);
        CHECK(t.wFinished == 0U && t.tFrame.pResume == NULL);
    }

    /* Even timeout zero gives the operation its first RUN. */
    job_t t = {.tPath = OP_LIMIT, .tRun = MPT_PENDING};
    CHECK(mpt_test_Parent(&t, MPT_ACTION_RUN) == MPT_PENDING);
    CHECK(t.wRuns == 1U && t.wCancels == 0U);
    CHECK(mpt_test_Parent(&t, MPT_ACTION_RUN) == MODUS_ETIMEDOUT);
    CHECK(t.wRuns == 1U && t.wCancels == 1U && t.wTrace == 921U);
    t.tRun = MPT_COMPLETE;
    CHECK(mpt_test_Parent(&t, MPT_ACTION_RUN) == MPT_COMPLETE);
    CHECK(t.wRuns == 2U && t.wCancels == 1U && t.wFinished == 1U);
}

/** @brief Run all deterministic protocol checks. @return Zero on success. */
int main(void)
{
    mpt_test_Interleave();
    mpt_test_CaseGuards();
    mpt_test_Errors();
    mpt_test_Deadline();
    mpt_test_Await();
    mpt_test_Results();
    mpt_test_Cancel();
    mpt_test_Timeout();
    return 0;
}
