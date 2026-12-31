/**
 * @file    mtime_port.h
 * @brief   Internal timer register access and monotonic clock adapters.
 * @author  MODUS contributors
 * @date    2026-12-31
 */
#ifndef MODUS_MTIME_PORT_H
#define MODUS_MTIME_PORT_H

#include <stdbool.h>
#include <stdint.h>

/* Application-profile Arm hosts use the OS monotonic clock. */
#if defined(__CORTEX_M) || \
    (defined(__ARM_ARCH_PROFILE) && (__ARM_ARCH_PROFILE == 'M'))
#define MTIME_CORTEX_M 1
#elif defined(__riscv) && !defined(__unix__) && !defined(MTIME_RAW_SOURCE)
#define MTIME_CH592 1
#endif

#if defined(MTIME_CORTEX_M) || defined(MTIME_CH592)
#ifndef MTIME_READ32
#define MTIME_READ32(addr) (*(volatile uint32_t *)(uintptr_t)(addr))
#endif
#endif

#if defined(MTIME_CORTEX_M)
#ifdef MTIME_RAW_SOURCE
#error "Cortex-M mtime requires SysTick"
#endif
#define MTIME_CTRL   0xE000E010U
#define MTIME_LOAD   0xE000E014U
#define MTIME_VAL    0xE000E018U
#define MTIME_ICSR   0xE000ED04U
#define MTIME_SHCSR  0xE000ED24U

/** @brief Test PENDSTSET. @return True for an unaccepted wrap. */
static inline bool mtime_port_Pending(void)
{
    return (MTIME_READ32(MTIME_ICSR) & (1U << 26U)) != 0U;
}

/**
 * @brief Check HCLK, ENABLE, TICKINT and the inclusive reload.
 * @param wPeriod Raw ticks per millisecond.
 * @return True if the supplied board clock is usable and not pending.
 */
static inline bool mtime_port_Attach(uint32_t wPeriod)
{
    return (wPeriod > 1U) && (MTIME_READ32(MTIME_LOAD) == wPeriod - 1U)
        && (MTIME_READ32(MTIME_VAL) < wPeriod)
        && ((MTIME_READ32(MTIME_CTRL) & 7U) == 7U)
        && !mtime_port_Pending();
}

/** @brief Identify a suspended SysTick. @return True in its preemptor. */
static inline bool mtime_port_Preempted(void)
{
#if defined(__ARM_ARCH_6M__) || defined(__ARM_ARCH_8M_BASE__)
    /* Baseline cores require SysTick above all readers. */
    return false;
#else
    /* SYSTICKACT persists while suspended. VECTACTIVE identifies self. */
    return ((MTIME_READ32(MTIME_SHCSR) & (1U << 11U)) != 0U)
        && ((MTIME_READ32(MTIME_ICSR) & 0x1FFU) != 15U);
#endif
}

/** @brief Consume COUNTFLAG. @return True once for each observed wrap. */
static inline bool mtime_port_Acknowledge(void)
{
    return (MTIME_READ32(MTIME_CTRL) & (1U << 16U)) != 0U;
}

/** @brief Read the down-counter. @return Current SysTick VAL. */
static inline uint32_t mtime_port_Count(void)
{
    return MTIME_READ32(MTIME_VAL);
}

/**
 * @brief Convert a down-counter sample, including the zero edge.
 * @param wCount Captured SysTick VAL.
 * @param wPeriod LOAD plus one.
 * @return Elapsed ticks in this millisecond.
 */
static inline uint32_t mtime_port_Phase(uint32_t wCount, uint32_t wPeriod)
{
    return (wCount == 0U) ? 0U : wPeriod - wCount;
}

#elif defined(MTIME_CH592)
#define MTIME_CTLR   0xE000F000U
#define MTIME_SR     0xE000F004U
#define MTIME_CNT    0xE000F008U
#define MTIME_CNTH   0xE000F00CU
#define MTIME_CMP    0xE000F010U
#define MTIME_CMPH   0xE000F014U

#ifndef MTIME_WRITE32
#define MTIME_WRITE32(addr, value) (MTIME_READ32(addr) = (value))
#endif

/** @brief Test CNTIF without clearing it. @return True on compare. */
static inline bool mtime_port_Pending(void)
{
    return (MTIME_READ32(MTIME_SR) & 1U) != 0U;
}

/**
 * @brief Check HCLK, auto-reload, up-count, timer and IRQ enable.
 * @param wPeriod Raw ticks per millisecond.
 * @return True if the supplied board clock is usable and not pending.
 */
static inline bool mtime_port_Attach(uint32_t wPeriod)
{
    return ((MTIME_READ32(MTIME_CTLR) & 0x1FU) == 0x0FU)
        && (MTIME_READ32(MTIME_CMPH) == 0U)
        && (MTIME_READ32(MTIME_CMP) == wPeriod - 1U)
        && (MTIME_READ32(MTIME_CNTH) == 0U)
        && (MTIME_READ32(MTIME_CNT) < wPeriod)
        && !mtime_port_Pending();
}

/** @brief Acknowledge CNTIF once in the SysTick hook. */
static inline void mtime_port_Acknowledge(void)
{
    MTIME_WRITE32(MTIME_SR, 0U);
}

/** @brief Read the up-counter. @return Current SysTick CNT. */
static inline uint32_t mtime_port_Count(void)
{
    return MTIME_READ32(MTIME_CNT);
}

/**
 * @brief Convert a CH592 up-counter sample.
 * @param wCount Captured SysTick CNT.
 * @param wPeriod Raw ticks per millisecond, guaranteed to fit in 32 bits.
 * @return Elapsed ticks in this millisecond.
 */
static inline uint32_t mtime_port_Phase(uint32_t wCount, uint32_t wPeriod)
{
    (void)wPeriod;
    return wCount;
}

#elif defined(MTIME_RAW_SOURCE)
/* Provide this monotonic tick function at link time for a native RISC-V
 * counter or a deterministic host clock. Its origin is caller-defined. */
extern uint64_t MTIME_RAW_SOURCE(void);

#else
#if defined(_WIN32)
#include <windows.h>
#else
#include <time.h>
#endif

static uint64_t s_ullOrigin;
static uint32_t s_wHostHz;

/**
 * @brief Sample the host monotonic clock.
 * @param pullCounter Destination in host clock units.
 * @return False if the OS failed to provide a sample.
 */
static inline bool mtime_port_HostCounter(uint64_t *pullCounter)
{
#if defined(_WIN32)
    LARGE_INTEGER tValue = {0};
    if (!QueryPerformanceCounter(&tValue)) {
        return false;
    }
    *pullCounter = (uint64_t)tValue.QuadPart;
#else
    struct timespec tValue = {0};
    if (clock_gettime(CLOCK_MONOTONIC, &tValue) != 0) {
        return false;
    }
    *pullCounter = (uint64_t)tValue.tv_sec * 1000000000U
                 + (uint64_t)tValue.tv_nsec;
#endif
    return true;
}

/** @brief Capture the host epoch. @return False on OS clock failure. */
static inline bool mtime_port_HostInit(void)
{
#if defined(_WIN32)
    LARGE_INTEGER tRate = {0};
    if (!QueryPerformanceFrequency(&tRate) || (tRate.QuadPart <= 0)
        || ((uint64_t)tRate.QuadPart > UINT32_MAX)) {
        return false;
    }
    s_wHostHz = (uint32_t)tRate.QuadPart;
#else
    s_wHostHz = 1000000000U;
#endif
    return mtime_port_HostCounter(&s_ullOrigin);
}

/**
 * @brief Scale whole seconds and the remainder separately to avoid overflow.
 * @param wHz Requested raw tick rate.
 * @return Elapsed raw ticks.
 */
static inline uint64_t mtime_port_HostRaw(uint32_t wHz)
{
    uint64_t ullCounter = 0U;
    if (!mtime_port_HostCounter(&ullCounter)) {
        return 0U;
    }
    const uint64_t ullDelta = ullCounter - s_ullOrigin;
    return (ullDelta / s_wHostHz) * wHz
         + ((ullDelta % s_wHostHz) * wHz) / s_wHostHz;
}
#endif
#endif /* MODUS_MTIME_PORT_H */
