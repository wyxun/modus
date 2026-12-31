/**
 * @file tick.h
 * @brief Static MDI contract for an unscaled raw tick source.
 */
#ifndef MDI_CORE_TICK_H
#define MDI_CORE_TICK_H

#include "mdi/core/contract.h"

/* A board can bind mtime_RawNow() or its own monotonic raw counter.
 * Unsigned differences preserve elapsed ticks across a wrap. */
typedef uint64_t mdi_tick_t;

#define MDI_TICK_Now(R) ((mdi_tick_t)MDI_OP(R, _tick_Now)())

/* Keep the raw baseline in the caller. Microsecond deadlines instead use
 * a start from mtime_Now() with mtime_IsExpired(start, interval). */

#endif /* MDI_CORE_TICK_H */
