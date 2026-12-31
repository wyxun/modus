/**
 * @file    util_debug.h
 * @brief   Compile-time logging levels, runtime filters and assertions.
 * @author  MODUS contributors
 * @date    2026-12-31
 */
#ifndef MODUS_UTIL_DEBUG_H
#define MODUS_UTIL_DEBUG_H

#include <stdbool.h>
#include "trace.h"

#ifdef MODUS_CFG_USER_CONFIG_INCLUSION
#   include MODUS_CFG_USER_CONFIG_INCLUSION
#endif

#ifdef __cplusplus
extern "C" {
#endif

int utildebug_LedBreathe(void *ptVoid);
void utildebug_LedInit(void (*fcnLedSet)(bool bStatus));
void util_debug_Printf(const char *format, ...);
void assert_failed(char *file, uint32_t line);

/** Runtime filter, also used by the shell's log command. */
extern uint8_t g_chGLogMask;

#ifdef __cplusplus
}
#endif

#define MODUS_LOG_LEVEL_NONE    0
#define MODUS_LOG_LEVEL_ERROR   1
#define MODUS_LOG_LEVEL_WARN    2
#define MODUS_LOG_LEVEL_INFO    3
#define MODUS_LOG_LEVEL_DEBUG   4

#ifndef MODUS_LOG_LEVEL
#   ifdef __NO_USE_LOG__
#       define MODUS_LOG_LEVEL MODUS_LOG_LEVEL_NONE
#   else
#       define MODUS_LOG_LEVEL MODUS_LOG_LEVEL_INFO
#   endif
#endif

#define MLOG_MASK_E     (1U << 0)
#define MLOG_MASK_W     (1U << 1)
#define MLOG_MASK_I     (1U << 2)
#define MLOG_MASK_D     (1U << 3)
#define MLOG_MASK_T     (1U << 4)
#define MLOG_MASK_ALL   0x1FU

#ifndef MLOG_MASK_DEFAULT
#   define MLOG_MASK_DEFAULT MLOG_MASK_ALL
#endif

#ifdef __NO_USE_LOG__
#   define MLOG(level, ...)  do {} while (0)
#   define MLOGF(level, ...) do {} while (0)
#else

#define MODUS_LOG_GATE_E MODUS_LOG_LEVEL_ERROR
#define MODUS_LOG_GATE_W MODUS_LOG_LEVEL_WARN
#define MODUS_LOG_GATE_I MODUS_LOG_LEVEL_INFO
#define MODUS_LOG_GATE_D MODUS_LOG_LEVEL_DEBUG
/* T shares the INFO compile-time level but has an independent mask bit. */
#define MODUS_LOG_GATE_T MODUS_LOG_LEVEL_INFO

#define MODUS_LOG_ENABLED(gate, bit) \
    ((MODUS_LOG_LEVEL >= (gate)) && \
     ((g_chGLogMask & (bit)) != 0U))

#ifdef TRACE_TOSTR
#define MLOG(level, ...) \
    do { \
        if (MODUS_LOG_ENABLED(MODUS_LOG_GATE_##level, MLOG_MASK_##level)) { \
            TRACE.ToString.String("[" #level "] "); \
            TRACE_TOSTR(__VA_ARGS__); \
        } \
    } while (0)
#endif

#define MLOGF(level, ...) \
    do { \
        if (MODUS_LOG_ENABLED(MODUS_LOG_GATE_##level, MLOG_MASK_##level)) { \
            util_debug_Printf("[" #level "] " __VA_ARGS__); \
        } \
    } while (0)
#endif

#ifdef TRACE_TOSTR
#   define LOG_OUT(...) TRACE_TOSTR(__VA_ARGS__)
#endif

#ifdef __NO_USE_ASSERT
#   define MODUS_ASSERT(...)
#else
#   define MODUS_ASSERT(expr) \
        ((expr) ? (void)0 : assert_failed((char *)__FILE__, __LINE__))
#endif

#endif /* MODUS_UTIL_DEBUG_H */
