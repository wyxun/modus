/**
 * @file    mtime.c
 * @brief   Interruptible 1 kHz SysTick extension and public time API.
 * @author  MODUS contributors
 * @date    2026-12-31
 */
#if !defined(_POSIX_C_SOURCE) && (defined(__unix__) || defined(__APPLE__))
#define _POSIX_C_SOURCE 200809L
#endif

#include "mtime.h"
#include "arch/mtime_port.h"

typedef struct {
    uint32_t wMs;
    uint32_t wPhase;
} mtime_sample_t;

/* Keep the hot words together. Each aligned transfer is indivisible
 * on the target core. Publish the nonzero rate last at startup. */
_Alignas(4) static volatile struct {
    uint32_t wTicksPerMs;
#if defined(MTIME_CORTEX_M) || defined(MTIME_CH592)
    uint32_t wCommitted;
    uint32_t wVisible;
    uint32_t wHalfEpoch;
#endif
} s_tClock;

#if defined(MTIME_CORTEX_M) || defined(MTIME_CH592)
/** @brief Publish the wrap before acknowledging the hardware flag. */
void mtime_OnSysTick(void)
{
    if (s_tClock.wTicksPerMs == 0U) {
        (void)mtime_port_Acknowledge();
        return;
    }
    const uint32_t wNext = s_tClock.wCommitted + 1U;
    s_tClock.wVisible = wNext;
    (void)mtime_port_Acknowledge();
    s_tClock.wCommitted = wNext;
    if ((wNext & 0x7FFFFFFFU) == 0U) {
        s_tClock.wHalfEpoch = s_tClock.wHalfEpoch + 1U;
    }
}

/**
 * @brief Obtain a consistent epoch and phase without masking interrupts.
 * @param wPeriod Raw ticks per millisecond.
 * @return One coherent sample, including an unserviced rollover.
 */
static inline mtime_sample_t mtime_Sample(uint32_t wPeriod)
{
    mtime_sample_t tSample = {0U, 0U};
    uint32_t wCount;
#if defined(MTIME_CORTEX_M)
    if (mtime_port_Preempted()) {
        /* Exception acceptance already cleared PENDSTSET. If this reader
         * consumes COUNTFLAG, it must publish the exact same next epoch
         * as the interrupted writer for all later readers at this level. */
        wCount = mtime_port_Count();
        if (mtime_port_Acknowledge()) {
            s_tClock.wVisible = s_tClock.wCommitted + 1U;
            wCount = mtime_port_Count();
        }
        tSample.wMs = s_tClock.wVisible;
        tSample.wPhase = mtime_port_Phase(wCount, wPeriod);
        return tSample;
    }
#endif
    uint32_t wBefore = 0U;
    do {
        wBefore = s_tClock.wCommitted;
        wCount = mtime_port_Count();
        if (mtime_port_Pending()) {
            tSample.wMs = wBefore + 1U;
            wCount = mtime_port_Count();
        } else {
#if defined(MTIME_CH592)
            /* CNTIF may have just been cleared by a suspended writer. */
            tSample.wMs = s_tClock.wVisible;
#else
            tSample.wMs = wBefore;
#endif
        }
    } while (s_tClock.wCommitted != wBefore);
    tSample.wPhase = mtime_port_Phase(wCount, wPeriod);
    return tSample;
}

/** @brief Read extended time. @return Raw ticks modulo 2^64. */
mtime_raw_t mtime_RawNow(void)
{
    const uint32_t wPeriod = s_tClock.wTicksPerMs;
    if (wPeriod == 0U) {
        return 0U;
    }
    /* Bit 31 overlaps. The half-epoch can lag by one transition when
     * preempted, or while a wrap is pending. Advance it only on mismatch. */
    uint32_t wHalf = s_tClock.wHalfEpoch;
    const mtime_sample_t tSample = mtime_Sample(wPeriod);
    wHalf += (wHalf ^ (tSample.wMs >> 31U)) & 1U;
    const uint64_t ullMs = ((uint64_t)(wHalf >> 1U) << 32U) | tSample.wMs;
    return ullMs * wPeriod + tSample.wPhase;
}
#else
/** @brief Native clocks advance without a software rollover hook. */
void mtime_OnSysTick(void)
{
}

/** @brief Read native time. @return Raw ticks modulo 2^64. */
mtime_raw_t mtime_RawNow(void)
{
    const uint32_t wPeriod = s_tClock.wTicksPerMs;
    if (wPeriod == 0U) {
        return 0U;
    }
#if defined(MTIME_RAW_SOURCE)
    return MTIME_RAW_SOURCE();
#else
    return mtime_port_HostRaw(wPeriod * 1000U);
#endif
}

/**
 * @brief Split native ticks before converting the sub-millisecond part.
 * @param wPeriod Raw ticks per millisecond.
 * @return Milliseconds and remaining ticks.
 */
static inline mtime_sample_t mtime_Sample(uint32_t wPeriod)
{
    const mtime_raw_t ullRaw = mtime_RawNow();
#if defined(__riscv) && (__riscv_xlen == 32)
    /* Freestanding RV32 need not link a 64-bit division runtime. Each
     * partial remainder is below wPeriod, so appending a byte fits. */
    mtime_sample_t tSample = {
        (uint32_t)ullRaw, (uint32_t)(ullRaw >> 32U) % wPeriod
    };
    for (uint32_t i = 0U; i < 4U; i++) {
        const uint32_t wNext = (tSample.wPhase << 8U)
                             | (tSample.wMs >> 24U);
        tSample.wMs = (tSample.wMs << 8U) | (wNext / wPeriod);
        tSample.wPhase = wNext % wPeriod;
    }
#else
    const mtime_sample_t tSample = {
        (uint32_t)(ullRaw / wPeriod), (uint32_t)(ullRaw % wPeriod)
    };
#endif
    return tSample;
}
#endif

/**
 * @brief Validate the running timer without reprogramming it.
 * @param wTimerFrequencyHz Raw ticks per second.
 * @return True on attachment or a repeat call at the original rate.
 */
bool mtime_Init(uint32_t wTimerFrequencyHz)
{
    if ((wTimerFrequencyHz == 0U) || ((wTimerFrequencyHz % 1000U) != 0U)) {
        return false;
    }
    const uint32_t wPeriod = wTimerFrequencyHz / 1000U;
    if (s_tClock.wTicksPerMs != 0U) {
        return s_tClock.wTicksPerMs == wPeriod;
    }
#if defined(MTIME_CORTEX_M) || defined(MTIME_CH592)
    if (!mtime_port_Attach(wPeriod)) {
        return false;
    }
#elif !defined(MTIME_RAW_SOURCE)
    if (!mtime_port_HostInit()) {
        return false;
    }
#endif
    s_tClock.wTicksPerMs = wPeriod;
    return true;
}

/** @brief Read timer rate. @return Raw ticks per second. */
uint32_t mtime_RawFrequency(void)
{
    return s_tClock.wTicksPerMs * 1000U;
}

/** @brief Read elapsed time. @return Microseconds modulo 2^32. */
mtime_tick_t mtime_Now(void)
{
    const uint32_t wPeriod = s_tClock.wTicksPerMs;
    if (wPeriod == 0U) {
        return 0U;
    }
    const mtime_sample_t tSample = mtime_Sample(wPeriod);
    /* phase * 1000 < input Hz, even at non-integral MHz rates. */
    return tSample.wMs * 1000U + (tSample.wPhase * 1000U) / wPeriod;
}

/** @brief Read elapsed time. @return Milliseconds modulo 2^32. */
uint32_t mtime_NowMs(void)
{
    const uint32_t wPeriod = s_tClock.wTicksPerMs;
    return (wPeriod == 0U) ? 0U : mtime_Sample(wPeriod).wMs;
}

/**
 * @brief Test elapsed time within one unsigned microsecond lap.
 * @param start Reference timestamp.
 * @param period Delay in microseconds.
 * @return True at or after the deadline.
 */
bool mtime_IsExpired(mtime_tick_t start, mtime_tick_t period)
{
    return (mtime_tick_t)(mtime_Now() - start) >= period;
}

/**
 * @brief Wait for raw time using the extended counter.
 * @param ullTicks Requested elapsed ticks.
 */
static void mtime_Wait(mtime_raw_t ullTicks)
{
    if (ullTicks != 0U) {
        const mtime_raw_t ullStart = mtime_RawNow();
        while ((mtime_RawNow() - ullStart) < ullTicks) {
            /* SysTick must be able to advance during this blocking wait. */
        }
    }
}

/**
 * @brief Wait for a whole number of microseconds, rounding ticks up.
 * @param wUs Delay in microseconds.
 */
void mtime_DelayUs(uint32_t wUs)
{
    const uint32_t wPeriod = s_tClock.wTicksPerMs;
    const uint32_t wPart = ((wUs % 1000U) * wPeriod + 999U) / 1000U;
    mtime_Wait((mtime_raw_t)(wUs / 1000U) * wPeriod + wPart);
}

/**
 * @brief Wait for a whole number of milliseconds.
 * @param wMs Delay in milliseconds.
 */
void mtime_DelayMs(uint32_t wMs)
{
    mtime_Wait((mtime_raw_t)wMs * s_tClock.wTicksPerMs);
}
