/**
 * @file    mtime.h
 * @brief   Monotonic time, wrap-safe timeouts and blocking delays.
 * @author  MODUS contributors
 * @date    2026-12-31
 */
#ifndef MODUS_MTIME_H
#define MODUS_MTIME_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef uint32_t mtime_tick_t;  /**< Microseconds modulo 2^32. */
typedef uint64_t mtime_raw_t;   /**< Ticks at mtime_RawFrequency(). */

/**
 * @brief Attach to the board's running 1 kHz SysTick, or a host clock.
 * @param wTimerFrequencyHz Input clock in Hz, divisible by 1000.
 * @return False for invalid timing, a pending wrap during attachment or
 *         a different rate after attachment.
 * @note Call during startup before using timestamps. Reads return zero
 *       until attached. The first period may already be in progress.
 */
bool mtime_Init(uint32_t wTimerFrequencyHz);

/**
 * @brief Account for one rollover. Call first in the SysTick handler.
 * @note Finish the handler, including preemptions, before the next wrap.
 *       This hook acknowledges CH592 SR even before attachment.
 *       Only mtime may read Cortex-M SysTick CTRL.
 *       ISRs reading time above SysTick must share one preemption level.
 *       On cores without SYSTICKACT, readers must not preempt SysTick.
 */
void mtime_OnSysTick(void);

/** @brief Read elapsed time. @return Microseconds modulo 2^32. */
mtime_tick_t mtime_Now(void);

/** @brief Read elapsed time. @return Milliseconds modulo 2^32. */
uint32_t mtime_NowMs(void);

/** @brief Read the extended counter. @return Elapsed raw timer ticks. */
mtime_raw_t mtime_RawNow(void);

/** @brief Query the raw timer. @return Ticks per second, zero if unready. */
uint32_t mtime_RawFrequency(void);

/**
 * @brief Check a timeout using unsigned elapsed time.
 * @param start Timestamp from mtime_Now().
 * @param period Interval in microseconds. Zero expires immediately.
 * @return True once period has elapsed and before a full 2^32 us lap.
 */
bool mtime_IsExpired(mtime_tick_t start, mtime_tick_t period);

/**
 * @brief Busy-wait with SysTick interrupts running, outside an ISR.
 * @param wUs Delay in microseconds. Ignored before attachment.
 */
void mtime_DelayUs(uint32_t wUs);

/**
 * @brief Busy-wait with SysTick interrupts running, outside an ISR.
 * @param wMs Delay in milliseconds. Ignored before attachment.
 */
void mtime_DelayMs(uint32_t wMs);

/* Unsigned durations saturate before multiplication. GCC and Clang also
 * allow literal durations in static initializers. */
#define MTIME_SCALE_CONST(n, scale)                                         \
    (((uint64_t)(n) > (UINT32_MAX / (scale))) ? UINT32_MAX :                \
     ((mtime_tick_t)(n) * (scale)))

/**
 * @brief Convert a dynamic duration, evaluating its argument once.
 * @param n Unsigned duration.
 * @param scale Microseconds per unit, either 1 or 1000.
 * @return Microseconds saturated at UINT32_MAX.
 */
static inline mtime_tick_t mtime_Scale(uint64_t n, uint32_t scale)
{
    return MTIME_SCALE_CONST(n, scale);
}

#if defined(__GNUC__) || defined(__clang__)
#define MTIME_SCALE(n, scale)                                               \
    (__builtin_constant_p(n) ? MTIME_SCALE_CONST(n, scale) :                \
     mtime_Scale((uint64_t)(n), (scale)))
#else
#define MTIME_SCALE(n, scale) mtime_Scale((uint64_t)(n), (scale))
#endif

#define MTIME_US(n) MTIME_SCALE((n), 1U)
#define MTIME_MS(n) MTIME_SCALE((n), 1000U)

#ifdef __cplusplus
}
#endif
#endif /* MODUS_MTIME_H */
