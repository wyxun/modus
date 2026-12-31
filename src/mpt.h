/**
 * @file    mpt.h
 * @brief   Stackless, cancellable tasks for a cooperative caller.
 * @author  Modus contributors
 * @date    2026-12-31
 */

#ifndef MODUS_MPT_H
#define MODUS_MPT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "global_define.h"
#include "mtime.h"

/** @brief Keep saved label addresses valid across calls and LTO. */
#if defined(__clang__)
#define MPT_TASK __attribute__((noinline))
#elif defined(__GNUC__)
#define MPT_TASK __attribute__((noinline, noclone))
#else
#error "MPT requires GNU C labels as values (GCC, Clang or Arm Compiler 6)"
#endif

/** @brief Zero-initialize before first use. One owner per live task. */
typedef struct {
    void *pResume;              /**< Private label, NULL when idle. */
    uint32_t wStartTick;        /**< Start of the current timed wait. */
} mpt_t;

/** @brief Complete, pending or a negative MODUS error code. */
typedef int32_t mpt_result_t;

#define MPT_COMPLETE INT32_C(0)
#define MPT_PENDING  INT32_C(1)

/** @brief Cancel is idempotent on an idle instance. */
typedef enum {
    MPT_ACTION_RUN,
    MPT_ACTION_CANCEL
} mpt_action_t;

/**
 * @brief   Enter one task body per MPT_TASK function.
 * @param   pt Pointer to an independent, zero-initialized mpt_t.
 * @param   ... Optional mpt_action_t, defaults to MPT_ACTION_RUN.
 * @return  MPT_PENDING, MPT_COMPLETE or a negative MODUS error.
 * @note    Serialize polls in one caller. Neither copy a live frame nor
 *          switch task functions on it. End each path with MPT_FINISH
 *          or MPT_FAIL. Never return or jump across a guard. Store data
 *          used after suspension in the caller's object. Avoid VLAs.
 */
#define MPT(...) \
    MPT_SELECT_(__VA_ARGS__, MPT_ENTER_, MPT_RUN_)(__VA_ARGS__)
#define MPT_SELECT_(pt, action, enter, ...) enter
#define MPT_RUN_(pt) MPT_ENTER_(pt, MPT_ACTION_RUN)

#define MPT_ENTER_(pt, action) \
    mpt_t *const pMpt_ = (pt); \
    mpt_action_t tMptAction_ = (action); \
    mpt_result_t tMptResult_ = MPT_COMPLETE; \
    static void *const pMptExit_ = &&mpt_return_; \
    if ((pMpt_ == NULL) || ((tMptAction_ != MPT_ACTION_RUN) && \
                             (tMptAction_ != MPT_ACTION_CANCEL))) { \
        return MODUS_EINVAL; \
    } \
    if (pMpt_->pResume != NULL) { \
        goto *pMpt_->pResume; \
    } \
    if (tMptAction_ == MPT_ACTION_CANCEL) { \
    mpt_return_: \
        pMpt_->pResume = NULL; \
        pMpt_->wStartTick = 0U; \
        return tMptResult_; \
    } else

/* GCC 12 mistakes labels for stack variables. Suppress this diagnostic
 * only for this store of a label owned by the current function. */
#if defined(__GNUC__) && !defined(__clang__) && (__GNUC__ == 12)
#define MPT_STORE_LABEL_(label) \
    _Pragma("GCC diagnostic push") \
    _Pragma("GCC diagnostic ignored \"-Wdangling-pointer\"") \
    pMpt_->pResume = (label); \
    _Pragma("GCC diagnostic pop")
#else
#define MPT_STORE_LABEL_(label) pMpt_->pResume = (label)
#endif

#define MPT_SUSPEND_(target) \
    do { \
        static void *const pMptTarget_ = &&target; \
        MPT_STORE_LABEL_(pMptTarget_); \
        return MPT_PENDING; \
    } while (0)

/** @brief Finish successfully, running the active cleanup chain. */
#define MPT_FINISH() \
    do { \
        tMptResult_ = MPT_COMPLETE; \
        goto *pMptExit_; \
    } while (0)

/**
 * @brief   Fail the task and run the active cleanup chain.
 * @param   error Negative error. Nonnegative codes become MODUS_EINVAL.
 */
#define MPT_FAIL(error) \
    do { \
        tMptResult_ = (error); \
        if (tMptResult_ >= MPT_COMPLETE) { \
            tMptResult_ = MODUS_EINVAL; \
        } \
        goto *pMptExit_; \
    } while (0)

/**
 * @brief   Check a synchronous operation exactly once.
 * @param   expr Zero for success or a negative error. Pending is invalid.
 */
#define MPT_TRY(expr) \
    do { \
        const mpt_result_t tMptCheck_ = (expr); \
        if (tMptCheck_ != MPT_COMPLETE) { \
            MPT_FAIL(tMptCheck_); \
        } \
    } while (0)

/*
 * Each cleanup jumps to the exit visible before its own declaration.
 * Shadowing binds later exit sites to the innermost active cleanup.
 * All targets are compile-time constants, even after a suspension.
 */
#define MPT_GUARD_(when, expr, id) MPT_BIND_(when, expr, id)
#define MPT_BIND_(when, expr, id) \
    if (false) { \
    mpt_cleanup_##id: \
        if (when) { \
            (expr); \
        } \
        goto *pMptExit_; \
    } \
    _Pragma("GCC diagnostic push") \
    _Pragma("GCC diagnostic ignored \"-Wshadow\"") \
    static void *const pMptExit_ = &&mpt_cleanup_##id; \
    _Pragma("GCC diagnostic pop")

/**
 * @brief   Run cleanup on task success, failure or cancellation.
 * @param   expr Bounded, synchronous void expression.
 * @note    One DEFER or ERRDEFER per block. Nest blocks for LIFO cleanup.
 *          Enclose each guarded switch case in braces. Otherwise another
 *          case can enter the cleanup scope without acquiring the resource.
 *          Never fall through or break past a guard. End the task with
 *          MPT_FINISH or MPT_FAIL. A raw return or closing brace skips
 *          cleanup.
 */
#define MPT_DEFER(expr) MPT_GUARD_(true, expr, __COUNTER__)

/**
 * @brief   Like MPT_DEFER, but skip cleanup on ordinary success.
 * @param   expr Bounded, synchronous void expression.
 * @note    Follow MPT_DEFER's switch braces and explicit exit rules.
 */
#define MPT_ERRDEFER(expr) \
    MPT_GUARD_((tMptAction_ == MPT_ACTION_CANCEL) || \
               (tMptResult_ < MPT_COMPLETE), expr, __COUNTER__)

#define MPT_CHECK_CANCEL_() \
    do { \
        if (tMptAction_ == MPT_ACTION_CANCEL) { \
            MPT_FINISH(); \
        } \
    } while (0)

/** @brief Suspend until the next call. */
#define MPT_YIELD() \
    do { \
        __label__ mpt_resume; \
        MPT_SUSPEND_(mpt_resume); \
    mpt_resume: \
        MPT_CHECK_CANCEL_(); \
    } while (0)

/**
 * @brief   Delay for at least the given time in microseconds.
 * @param   us Stable period. Zero continues, nonzero yields at least once.
 */
#define MPT_DELAY(us) \
    do { \
        __label__ mpt_resume; \
        if ((us) != 0U) { \
            pMpt_->wStartTick = mtime_Now(); \
            MPT_SUSPEND_(mpt_resume); \
        mpt_resume: \
            MPT_CHECK_CANCEL_(); \
            if (!mtime_IsExpired(pMpt_->wStartTick, (us))) { \
                MPT_SUSPEND_(mpt_resume); \
            } \
        } \
    } while (0)

/**
 * @brief   Wait until a condition becomes true.
 * @param   condition Evaluated once on entry and on each RUN poll.
 */
#define MPT_WAIT(condition) \
    do { \
        __label__ mpt_resume; \
    mpt_resume: \
        MPT_CHECK_CANCEL_(); \
        if (!(condition)) { \
            MPT_SUSPEND_(mpt_resume); \
        } \
    } while (0)

/**
 * @brief   Wait or fail with MODUS_ETIMEDOUT.
 * @param   condition Evaluated first, including at the deadline.
 * @param   us Stable timeout in microseconds.
 */
#define MPT_WAIT_TIMEOUT(condition, us) \
    do { \
        __label__ mpt_resume; \
        pMpt_->wStartTick = mtime_Now(); \
    mpt_resume: \
        MPT_CHECK_CANCEL_(); \
        if (!(condition)) { \
            if (mtime_IsExpired(pMpt_->wStartTick, (us))) { \
                MPT_FAIL(MODUS_ETIMEDOUT); \
            } \
            MPT_SUSPEND_(mpt_resume); \
        } \
    } while (0)

/**
 * @brief   Poll an operation with no cancellation protocol.
 * @param   expr Returns mpt_result_t. Cancellation skips this expression.
 * @note    Use MPT_AWAIT_OP for a child that owns resources.
 */
#define MPT_AWAIT(expr) \
    do { \
        __label__ mpt_resume; \
    mpt_resume: \
        MPT_CHECK_CANCEL_(); \
        const mpt_result_t tMptChild_ = (expr); \
        if (tMptChild_ == MPT_PENDING) { \
            MPT_SUSPEND_(mpt_resume); \
        } \
        MPT_TRY(tMptChild_); \
    } while (0)

#define MPT_PROPAGATE_(out, value) MPT_TRY(value)
#define MPT_CAPTURE_(out, value) \
    ((out) = ((value) > MPT_COMPLETE) ? MODUS_EINVAL : (value))

/*
 * Distinct continuation labels remember why the child is cancelling.
 * Keep mpt_cancel separate. LLVM 18 can merge the RUN and CANCEL labels
 * if the assignment is inside an action == CANCEL branch.
 * CANCEL supersedes timeout and stays latched through subsequent RUNs.
 * Cleanup failures always propagate, even for MPT_AWAIT_OP_RESULT.
 */
#define MPT_OP_(timed, us, done, out, fn, ...) \
    do { \
        __label__ mpt_resume, mpt_cancel, mpt_timeout, mpt_call; \
        if (timed) { \
            pMpt_->wStartTick = mtime_Now(); \
        } \
        goto mpt_call; \
    mpt_cancel: \
        tMptAction_ = MPT_ACTION_CANCEL; \
        goto mpt_call; \
    mpt_resume: \
        if (!(timed) || (tMptAction_ == MPT_ACTION_CANCEL) || \
            !mtime_IsExpired(pMpt_->wStartTick, (us))) { \
            goto mpt_call; \
        } \
    mpt_timeout: \
        tMptResult_ = MODUS_ETIMEDOUT; \
    mpt_call: ; \
        const mpt_action_t tMptChildAction_ = \
            ((timed) && (tMptResult_ < MPT_COMPLETE)) \
            ? MPT_ACTION_CANCEL : tMptAction_; \
        const mpt_result_t tMptChild_ = \
            (fn)(__VA_ARGS__, tMptChildAction_); \
        if (tMptChild_ == MPT_PENDING) { \
            if (tMptAction_ == MPT_ACTION_CANCEL) { \
                MPT_SUSPEND_(mpt_cancel); \
            } \
            if ((timed) && (tMptResult_ < MPT_COMPLETE)) { \
                MPT_SUSPEND_(mpt_timeout); \
            } \
            MPT_SUSPEND_(mpt_resume); \
        } \
        if (tMptChildAction_ == MPT_ACTION_CANCEL) { \
            MPT_TRY(tMptChild_); \
            if ((timed) && (tMptAction_ != MPT_ACTION_CANCEL)) { \
                MPT_FAIL(MODUS_ETIMEDOUT); \
            } \
            MPT_FINISH(); \
        } \
        done(out, tMptChild_); \
    } while (0)

/**
 * @brief   Await a cancellable child, propagating errors.
 * @param   fn Child operation returning mpt_result_t.
 * @param   ... Context and stable arguments, followed by mpt_action_t.
 */
#define MPT_AWAIT_OP(fn, ...) \
    MPT_OP_(false, 0U, MPT_PROPAGATE_, 0, fn, __VA_ARGS__)

/**
 * @brief   Capture ordinary child completion or failure for local handling.
 * @param   out Result lvalue. Never assigned while pending or cancelling.
 * @param   fn Child operation returning mpt_result_t.
 * @param   ... Context and stable arguments, followed by mpt_action_t.
 */
#define MPT_AWAIT_OP_RESULT(out, fn, ...) \
    MPT_OP_(false, 0U, MPT_CAPTURE_, out, fn, __VA_ARGS__)

/**
 * @brief   Poll once, then cancel a pending child on timeout.
 * @param   us Stable timeout in microseconds, checked before later polls.
 * @param   fn Child operation returning mpt_result_t.
 * @param   ... Context and stable arguments, followed by mpt_action_t.
 * @note    Parent stays pending until the child acknowledges cancellation.
 */
#define MPT_AWAIT_OP_TIMEOUT(us, fn, ...) \
    MPT_OP_(true, us, MPT_PROPAGATE_, 0, fn, __VA_ARGS__)

#endif /* MODUS_MPT_H */
