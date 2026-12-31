/**
 * @file    test_mtime.c
 * @brief   Verify the public API with a deterministic or real host clock.
 * @author  MODUS contributors
 * @date    2026-12-31
 */
#include "mtime.h"
#include <assert.h>

_Static_assert(MTIME_US(0U) == 0U, "zero us");
_Static_assert(MTIME_MS(1U) == 1000U, "one ms");
_Static_assert(MTIME_US(UINT64_MAX) == UINT32_MAX, "saturate us");
_Static_assert(MTIME_MS(UINT64_MAX) == UINT32_MAX, "saturate ms");
_Static_assert(MTIME_MS(4294967U) == 4294967000U, "last whole ms");
_Static_assert(MTIME_MS(4294968U) == UINT32_MAX, "first saturated ms");

#ifdef MTIME_RAW_SOURCE
static mtime_raw_t s_ullRaw;
static mtime_raw_t s_ullStep;

/** @brief Supply simulated ticks. @return Value before stepping. */
mtime_raw_t MTIME_RAW_SOURCE(void)
{
    const mtime_raw_t ullValue = s_ullRaw;
    s_ullRaw += s_ullStep;
    return ullValue;
}

/** @brief Exercise unit conversion, rollover and long blocking delays. */
static void test_Fake(void)
{
    const uint32_t wPeriod = 32769U;
    const uint64_t ullMsWrap = (UINT64_C(1) << 32U) * wPeriod;
    assert(mtime_Init(wPeriod * 1000U));
    assert(mtime_Init(wPeriod * 1000U));
    assert(!mtime_Init(1000000U));
    assert(mtime_RawFrequency() == wPeriod * 1000U);
    s_ullRaw = ullMsWrap - 1U;
    assert(mtime_NowMs() == UINT32_MAX);
    assert(mtime_Now() == UINT32_MAX);
    const mtime_tick_t tStart = mtime_Now();
    assert(mtime_IsExpired(tStart, 0U));
    assert(!mtime_IsExpired(tStart, 1U));
    s_ullRaw++;
    mtime_OnSysTick();
    assert(mtime_NowMs() == 0U);
    assert(mtime_Now() == 0U);
    assert(mtime_RawNow() == ullMsWrap);
    assert(mtime_IsExpired(tStart, 1U));
    assert(mtime_IsExpired(UINT32_MAX - 3U, 4U));
    assert(!mtime_IsExpired(UINT32_MAX - 3U, 5U));
    assert(!mtime_IsExpired(tStart, 2U));
    s_ullRaw += 32U;
    assert(!mtime_IsExpired(tStart, 2U));
    s_ullRaw++;
    assert(mtime_IsExpired(tStart, 2U));

    /* A 64-bit raw source may outlive thousands of millisecond laps. */
    for (uint32_t i = 0U; i < 10000U; i++) {
        s_ullRaw = s_ullRaw * UINT64_C(6364136223846793005) + 1U;
        const uint64_t ullMs = s_ullRaw / wPeriod;
        const uint64_t ullUs = (s_ullRaw % wPeriod) * 1000U / wPeriod;
        assert(mtime_NowMs() == (uint32_t)ullMs);
        assert(mtime_Now() == (uint32_t)(ullMs * 1000U + ullUs));
    }
    s_ullRaw = UINT64_MAX - 8U;
    s_ullStep = 1U;
    mtime_DelayUs(1U);  /* ceil(32.769) ticks, plus the last read */
    assert(s_ullRaw == 25U);
    s_ullRaw = 0U;
    s_ullStep = (uint64_t)UINT32_MAX * wPeriod;
    mtime_DelayMs(UINT32_MAX);
    assert(s_ullRaw == 2U * s_ullStep);
    s_ullRaw = 0U;
    s_ullStep = ((uint64_t)UINT32_MAX * wPeriod) / 1000U;
    mtime_DelayUs(UINT32_MAX);
    assert(s_ullRaw == 3U * s_ullStep);
}
#else
/** @brief Verify real host time advances without an ISR. */
static void test_Host(void)
{
    assert(mtime_Init(1000000000U));
    assert(mtime_RawFrequency() == 1000000000U);
    const mtime_raw_t ullStart = mtime_RawNow();
    const uint32_t wMs = mtime_NowMs();
    const mtime_tick_t tUs = mtime_Now();
    mtime_DelayUs(50U);
    mtime_DelayMs(2U);
    assert(mtime_RawNow() - ullStart >= 2050000U);
    assert(mtime_IsExpired(tUs, MTIME_US(2050U)));
    assert(mtime_NowMs() - wMs >= 2U);
}
#endif

/** @brief Run public checks. @return Zero on success. */
int main(void)
{
    uint32_t wValue = 3U;
    assert(MTIME_US(wValue++) == 3U);
    assert(MTIME_MS(wValue++) == 4000U);
    assert(wValue == 5U);
    assert(!mtime_Init(0U));
    assert(!mtime_Init(1000001U));
    mtime_OnSysTick();
    mtime_DelayUs(10U);
    mtime_DelayMs(10U);
    assert(mtime_RawFrequency() == 0U);
    assert(mtime_RawNow() == 0U);
    assert(mtime_NowMs() == 0U);
    assert(mtime_Now() == 0U);
#ifdef MTIME_RAW_SOURCE
    test_Fake();
#else
    test_Host();
#endif
    return 0;
}
