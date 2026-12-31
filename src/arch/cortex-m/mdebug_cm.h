#ifndef __MDEBUG_CM_H__
#define __MDEBUG_CM_H__

#include <stdint.h>

/* Sentinel: when defined, IT files skip their stub fault handlers
 * because fault_cm.c provides real ones. */
#if defined(__ARM_ARCH_PROFILE) && (__ARM_ARCH_PROFILE == 'M') && \
    !defined(__ARM_ARCH_6M__) && !defined(__ARM_ARCH_8M_BASE__) && \
    MSHELL_ENABLE && !defined(__NO_USE_LOG__) && \
    !defined(CORE_DEBUG_OVERRIDE_FAULT_HANDLER)
#define MDEBUG_CM_FAULT_HANDLERS_ACTIVE
#endif

/**
 * @brief Register all Cortex-M debug shell commands (regs, peek, poke, stack, cfsr).
 *        Called automatically via MODUS_SHELL_CMD macro; no manual init needed.
 */
#endif /* __MDEBUG_CM_H__ */
