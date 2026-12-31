/**
 * @file    test_mtime_systick.c
 * @brief   Drive the actual SysTick code through deterministic interleavings.
 * @author  MODUS contributors
 * @date    2026-12-31
 */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>

/* Replace only MMIO. Including the implementation lets us seed the
 * half-epoch directly instead of executing 49 days of interrupts. */
static uint32_t test_Read(uint32_t wAddress);
#define MTIME_READ32(addr) test_Read(addr)
#if defined(MTIME_CH592)
static void test_Write(uint32_t wAddress, uint32_t wValue);
#define MTIME_WRITE32(addr, value) test_Write((addr), (value))
#endif
#include "mtime.c"

typedef enum {
    IDLE,
    WRAP_AFTER_PHASE,
    IRQ_AFTER_PHASE,
    IRQ_AFTER_PENDING,
    BEFORE_ACK,
    AFTER_ACK
} injection_t;

static injection_t s_tInject;
static uint32_t s_wPeriod;
static uint32_t s_wPhase;
static uint32_t s_wControl;
static uint64_t s_ullExpected;
static bool s_bPending;
static bool s_bActive;
static bool s_bHigh;
static bool s_bFlag;

/**
 * @brief Verify all time domains against an independent extended epoch.
 * @param ullMs Expected absolute milliseconds.
 */
static void test_Check(uint64_t ullMs)
{
    const uint64_t ullRaw = ullMs * s_wPeriod + s_wPhase;
    const uint64_t ullUs = ullMs * 1000U + s_wPhase * 1000U / s_wPeriod;
    assert(mtime_RawNow() == ullRaw);
    assert(mtime_Now() == (uint32_t)ullUs);
    assert(mtime_NowMs() == (uint32_t)ullMs);
}

/** @brief Cross a hardware boundary without entering the handler. */
static void test_Wrap(void)
{
    s_wPhase = 0U;
    s_bPending = true;
    s_bFlag = true;
}

/** @brief Model exception acceptance and return. */
static void test_Interrupt(void)
{
    s_bActive = true;
#if defined(MTIME_CORTEX_M)
    s_bPending = false;
#endif
    mtime_OnSysTick();
    s_bActive = false;
    assert(!s_bPending && !s_bFlag);
}

/**
 * @brief Preempt the writer on either side of the hardware acknowledge.
 * @param tPoint Selected point within the MMIO access.
 */
static void test_Preempt(injection_t tPoint)
{
    if (s_tInject == tPoint) {
        s_tInject = IDLE;
        assert(s_bActive && !s_bHigh);
        assert(s_tClock.wVisible == (uint32_t)s_ullExpected);
        assert(s_tClock.wCommitted == (uint32_t)(s_ullExpected - 1U));
        s_bHigh = true;
        test_Check(s_ullExpected);
        test_Check(s_ullExpected);
        s_bHigh = false;
    }
}

#if defined(MTIME_CH592)
/**
 * @brief Model a CH592 status clear.
 * @param wAddress Only SR may be written.
 * @param wValue Expected acknowledgement.
 */
static void test_Write(uint32_t wAddress, uint32_t wValue)
{
    assert((wAddress == MTIME_SR) && (wValue == 0U));
    test_Preempt(BEFORE_ACK);
    s_bFlag = false;
    s_bPending = false;
    test_Preempt(AFTER_ACK);
}
#endif

/**
 * @brief Read one simulated register and inject a wrap or an interrupt.
 * @param wAddress Register address from the production adapter.
 * @return Sample before any injected action.
 */
static uint32_t test_Read(uint32_t wAddress)
{
    uint32_t wValue = 0U;
    switch (wAddress) {
#if defined(MTIME_CORTEX_M)
        case MTIME_LOAD:
            return s_wPeriod - 1U;
        case MTIME_CTRL:
            test_Preempt(BEFORE_ACK);
            wValue = s_wControl | (s_bFlag ? 1U << 16U : 0U);
            s_bFlag = false;
            test_Preempt(AFTER_ACK);
            return wValue;
        case MTIME_SHCSR:
            return s_bActive ? 1U << 11U : 0U;
        case MTIME_ICSR:
            wValue = s_bPending ? 1U << 26U : 0U;
            wValue |= s_bHigh ? 16U : (s_bActive ? 15U : 0U);
            break;
        case MTIME_VAL:
            wValue = (s_wPhase == 0U) ? 0U : s_wPeriod - s_wPhase;
            wValue &= 0x00FFFFFFU;
#else
        case MTIME_CMP:
            return s_wPeriod - 1U;
        case MTIME_CMPH:
        case MTIME_CNTH:
            return 0U;
        case MTIME_CTLR:
            return s_wControl;
        case MTIME_SR:
            wValue = s_bPending ? 1U : 0U;
            break;
        case MTIME_CNT:
            wValue = s_wPhase;
#endif
            if (s_tInject == WRAP_AFTER_PHASE) {
                s_tInject = IDLE;
                test_Wrap();
            } else if (s_tInject == IRQ_AFTER_PHASE) {
                s_tInject = IDLE;
                test_Wrap();
                test_Interrupt();
            } else {
                /* Ordinary read. */
            }
            return wValue;
        default:
            assert(false);
            return 0U;
    }
    if (s_tInject == IRQ_AFTER_PENDING) {
        s_tInject = IDLE;
        test_Interrupt();
    }
    return wValue;
}

/**
 * @brief Verify continuity across one epoch boundary and a race.
 * @param ullNext Absolute milliseconds at the next wrap.
 * @param tInject Hardware or interrupt transition to insert.
 */
static void test_Boundary(uint64_t ullNext, injection_t tInject)
{
    s_ullExpected = ullNext;
    s_tClock.wCommitted = (uint32_t)(ullNext - 1U);
    s_tClock.wVisible = s_tClock.wCommitted;
    s_tClock.wHalfEpoch = (uint32_t)((ullNext - 1U) >> 31U);
    s_wPhase = s_wPeriod - 1U;
    test_Check(ullNext - 1U);
    s_tInject = tInject;
    if ((tInject == WRAP_AFTER_PHASE) || (tInject == IRQ_AFTER_PHASE)) {
        assert(mtime_RawNow() == ullNext * s_wPeriod);
    } else {
        test_Wrap();
    }
    if (tInject == IRQ_AFTER_PENDING) {
        test_Check(ullNext);
    }
    if (tInject == IDLE) {
        /* A higher-priority handler can run before the very first
         * instruction in the accepted SysTick exception. */
        test_Check(ullNext);
        assert(s_bFlag);
        s_bActive = true;
        s_bHigh = true;
#if defined(MTIME_CORTEX_M)
        s_bPending = false;
#endif
        test_Check(ullNext);
        s_wPhase = 1U;
        test_Check(ullNext);
        s_bHigh = false;
        s_bActive = false;
    }
    if (s_tClock.wCommitted != (uint32_t)ullNext) {
        test_Interrupt();
    }
    assert(s_tInject == IDLE);
    assert(s_tClock.wCommitted == (uint32_t)ullNext);
    assert(s_tClock.wHalfEpoch == (uint32_t)(ullNext >> 31U));
    test_Check(ullNext);
    /* Preempt after commit but before the half-epoch update. */
    s_bActive = true;
    s_bHigh = true;
    s_tClock.wHalfEpoch = (uint32_t)((ullNext - 1U) >> 31U);
    test_Check(ullNext);
    s_tClock.wHalfEpoch = (uint32_t)(ullNext >> 31U);
    s_bHigh = false;
    test_Check(ullNext);
    s_bActive = false;
}

/**
 * @brief Simulate a fresh boot at one timer frequency.
 * @param wPeriod Number of ticks per ms.
 */
static void test_Rate(uint32_t wPeriod)
{
    const uint32_t wHz = wPeriod * 1000U;
    s_tClock.wTicksPerMs = 0U;
    s_tClock.wCommitted = 0U;
    s_tClock.wVisible = 0U;
    s_tClock.wHalfEpoch = 0U;
    s_wPeriod = wPeriod;
    s_wControl = 0U;
    assert(!mtime_Init(wHz));
    s_wControl = 0x0FU;
    assert(!mtime_Init(wHz - 1000U));
    s_wPhase = wPeriod + 1U;
    assert(!mtime_Init(wHz));
    s_wPhase = 0U;
    test_Wrap();
    assert(!mtime_Init(wHz));
    assert(s_bPending);
    test_Interrupt();
    assert(mtime_RawFrequency() == 0U);
    s_wPhase = wPeriod / 2U;
    assert(mtime_Init(wHz));
    test_Check(0U);
    for (uint32_t i = 0U; i < wPeriod; i++) {
        s_wPhase = i;
        test_Check(0U);
    }
    /* The first microsecond wrap happens 296 us into millisecond
     * 4,294,967. Raw ticks and the millisecond view stay continuous. */
    s_tClock.wCommitted = UINT32_MAX / 1000U;
    s_tClock.wVisible = s_tClock.wCommitted;
    s_wPhase = (296U * wPeriod + 999U) / 1000U - 1U;
    const mtime_raw_t ullBefore = mtime_RawNow();
    assert(mtime_Now() == UINT32_MAX);
    s_wPhase++;
    assert(mtime_Now() == 0U);
    assert(mtime_NowMs() == UINT32_MAX / 1000U);
    assert(mtime_RawNow() == ullBefore + 1U);
    assert(mtime_IsExpired(UINT32_MAX, 1U));
    assert(!mtime_IsExpired(UINT32_MAX, 2U));

    static const uint64_t aullMs[] = {
        1U, 4294968U, 0x80000000U, UINT64_C(0x100000000),
        UINT64_C(0x180000000), UINT64_C(0x200000000)
    };
    for (uint32_t i = 0U; i < sizeof(aullMs) / sizeof(aullMs[0]); i++) {
        for (uint32_t j = IDLE; j <= AFTER_ACK; j++) {
            test_Boundary(aullMs[i], (injection_t)j);
        }
    }
    assert(mtime_Init(wHz));
    assert(!mtime_Init(wHz - 1000U));
    test_Check(UINT64_C(0x200000000));
}

/** @brief Run all supported clock scenarios. @return Zero on success. */
int main(void)
{
    test_Rate(170000U);
    test_Rate(200000U);
    test_Rate(60000U);
    test_Rate(32768U);
    test_Rate(UINT32_MAX / 1000U);
    return 0;
}
