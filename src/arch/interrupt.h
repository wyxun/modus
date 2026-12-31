/**
 * @file interrupt.h
 * @brief Save and restore the local interrupt mask around bounded work.
 * @author Modus contributors
 * @date 2026-12-31
 */
#ifndef MODUS_ARCH_INTERRUPT_H
#define MODUS_ARCH_INTERRUPT_H

#include <stdint.h>

typedef uint32_t modus_irq_state_t;

/**
 * @brief Mask configurable interrupts on a single MCU core.
 * @return Previous PRIMASK or MIE bit, for the matching restore.
 * @note No task switching or waiting inside the protected region.
 *       Host builds use real atomics for events, not this compiler fence.
 */
static inline modus_irq_state_t modus_irq_save(void)
{
    modus_irq_state_t mask = 0U;
#if defined(__riscv) && !defined(__unix__)
    uintptr_t state = 0U;
    __asm__ volatile ("csrrci %0, mstatus, 8" : "=r"(state) :: "memory");
    mask = (modus_irq_state_t)(state & 8U);
#elif defined(__CORTEX_M) || \
      (defined(__ARM_ARCH_PROFILE) && (__ARM_ARCH_PROFILE == 'M'))
    __asm__ volatile ("mrs %0, primask\n\tcpsid i"
                      : "=r"(mask) :: "memory");
#else
    __atomic_signal_fence(__ATOMIC_SEQ_CST);
#endif
    return mask;
}

/**
 * @brief Restore exactly the saved interrupt-enable state.
 * @param mask Token returned by the matching save on this core.
 * @return None.
 * @note Nested callers must restore in reverse order.
 */
static inline void modus_irq_restore(modus_irq_state_t mask)
{
#if defined(__riscv) && !defined(__unix__)
    if ((mask & 8U) != 0U) {
        __asm__ volatile ("csrsi mstatus, 8" ::: "memory");
    } else {
        __asm__ volatile ("csrci mstatus, 8" ::: "memory");
    }
#elif defined(__CORTEX_M) || \
      (defined(__ARM_ARCH_PROFILE) && (__ARM_ARCH_PROFILE == 'M'))
    __asm__ volatile ("msr primask, %0" :: "r"(mask) : "memory");
#else
    (void)mask;
    __atomic_signal_fence(__ATOMIC_SEQ_CST);
#endif
}

#endif
