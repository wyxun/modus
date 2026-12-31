/**
 * @file    test_trace.c
 * @brief   Exercise the public trace table and C11 logging dispatch.
 * @author  MODUS contributors
 * @date    2026-12-31
 */
#include "mdebug/util_debug.h"
#include <limits.h>
#include <stddef.h>

#if defined(this)
#   error "Trace headers must leave application identifiers untouched"
#endif

#if defined(TRACE_TOSTR) && !defined(__NO_USE_LOG__)
/**
 * @brief Count evaluations without mutating the value under test.
 * @param calls Evaluation counter.
 * @return One, regardless of invocation count.
 */
static unsigned test_Argument(unsigned *calls)
{
    (*calls)++;
    return 1U;
}
#endif

/**
 * @brief Emit known records for comparison by the test runner.
 * @return Zero if each enabled argument was evaluated exactly once.
 */
int main(void)
{
    MLOGF(I, "ready");
#ifdef __NO_USE_LOG__
    MLOG(E, must_not_be_evaluated());
    MLOGF(W, "%u", must_not_be_evaluated());
    return 0;
#else
    TRACE.Init(NULL);
    TRACE.ToString.Buffer("XYZ", 2U);
    TRACE.ToString.Int32(-42);
    MLOGF(W, "%d/%s/%c/%%", -7, "str", 'Z');
    MLOGF(I, "%u/%ld/%lu/%lld/%llu/%d", UINT_MAX, LONG_MIN, ULONG_MAX,
          LLONG_MIN, ULLONG_MAX, 27);
    MLOGF(W, "%lx/%llX/%p", ULONG_MAX, ULLONG_MAX,
          (void *)(uintptr_t)UINTPTR_MAX);
#   if defined(__STDC_VERSION__) && (__STDC_VERSION__ >= 201112L)
    const int8_t bytes[] = {-1, 65};
    uint16_t halves[] = {0x4141U};
    const int32_t words[] = {
        -1, 0, 0x41414141, 0x42424242, 0x7F7F7F7F
    };
    const uint8_t data[] = {0U, 0xFFU};
    unsigned calls = 0U;
    unsigned reads = 0U;
    const uint32_t positive = 0xabcdef01U;
    char text[] = "|";
    const char *separator = text;

    MLOG(E, "ok");
    MLOG(I, (int8_t)-8);
    MLOG(W, (uint8_t)0xab);
    MLOG(T, (int16_t)-16);
    MLOG(I, (uint16_t)0x12cd);
    MLOG(E, (int32_t)INT32_MIN);
    MLOG(W, positive);
    MLOG(I, -32);
    MLOG(I, test_Argument(&calls));
    LOG_OUT(text);
    TRACE_TOSTR(0.25f);
    LOG_OUT(separator);
    TRACE_TOSTR(-1.5);
    LOG_OUT("|");
    MLOG(I, bytes, 2U);
    TRACE_TOSTR(halves, 1U);
    LOG_OUT(words, 5U);
    MLOG(I, &data[test_Argument(&reads)], test_Argument(&calls));

    MLOG(D, test_Argument(&calls));
    g_chGLogMask = MLOG_MASK_T;
    MLOG(I, test_Argument(&calls));
    MLOGF(E, "%u", test_Argument(&calls));
    MLOG(T, "done");
    return (calls == 2U && reads == 1U) ? 0 : 1;
#   else
    return 0;
#   endif
#endif
}
