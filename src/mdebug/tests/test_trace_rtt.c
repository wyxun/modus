/**
 * @file    test_trace_rtt.c
 * @brief   Check the MCU log-only default against the actual RTT buffer.
 * @author  MODUS contributors
 * @date    2026-12-31
 */
#include "mdebug/util_debug.h"
#include "mdebug/segger_rtt/SEGGER_RTT.h"
#include <assert.h>
#include <float.h>
#include <math.h>
#include "mdebug/trace_fmt.h"
#include <string.h>

/** @brief Verify string and length-delimited writes. @return Zero. */
int main(void)
{
    static const char expected[] = "[I] ready[E] code=-5:A\0B";
    const SEGGER_RTT_BUFFER_UP *terminal = &_SEGGER_RTT.aUp[0];

    /* The MCU formatter must never cast a non-finite or out-of-range value. */
    char text[24];
    assert(strcmp(trace_fmt_float(NAN, text, 4), "nan") == 0);
    assert(strcmp(trace_fmt_float(-INFINITY, text, 4), "-inf") == 0);
    assert(strcmp(trace_fmt_float(INFINITY, text, 4), "inf") == 0);
    assert(strcmp(trace_fmt_float(DBL_MAX, text, 4), "ovf") == 0);
    assert(strcmp(trace_fmt_float(-2147483648.0, text, 4), "-ovf") == 0);
    assert(strcmp(trace_fmt_float(2147483647.5, text, 4), "2147483647.5000") == 0);
    TRACE.Init(NULL);
    MLOG(I, "ready");
    MLOGF(E, "code=%d:", -5);
    TRACE.ToString.Buffer("A\0B", 3U);
    assert(terminal->WrOff == sizeof(expected) - 1U);
    assert(memcmp(terminal->pBuffer, expected, sizeof(expected) - 1U) == 0);
    assert(_SEGGER_RTT.aUp[1].WrOff == 0U);
    return 0;
}
