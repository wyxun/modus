/*****************************************************************************
 *   Copyright(C)2009-2019 by GorgonMeducer<embedded_zhuoran@hotmail.com>    *
 *                                                                           *
 *  Licensed under the Apache License, Version 2.0 (the "License");          *
 *  you may not use this file except in compliance with the License.         *
 *  You may obtain a copy of the License at                                  *
 *                                                                           *
 *     http://www.apache.org/licenses/LICENSE-2.0                            *
 *                                                                           *
 *  Unless required by applicable law or agreed to in writing, software      *
 *  distributed under the License is distributed on an "AS IS" BASIS,        *
 *  WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied. *
 *  See the License for the specific language governing permissions and      *
 *  limitations under the License.                                           *
 *                                                                           *
 ****************************************************************************/

/**
 * @file    trace.h
 * @brief   Typed trace output and C11 scalar or stream dispatch.
 * @author  MODUS contributors
 * @date    2026-12-31
 */
#ifndef MODUS_TRACE_H
#define MODUS_TRACE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef int trace_low_level_io_write(uintptr_t pStream, uint_fast16_t hwSize);

typedef struct trace_cfg_t {
    trace_low_level_io_write *fnWriteIO;
} trace_cfg_t;

/** Explicit methods are available in C99, C11 and C++. */
typedef struct i_trace_t {
    void (*Init)(trace_cfg_t *ptCFG);
    struct {
        void (*Double)(double value);
        void (*Float)(float value);
        void (*UInt32)(uint32_t value);
        void (*Int32)(int32_t value);
        void (*UInt16)(uint16_t value);
        void (*Int16)(int16_t value);
        void (*UInt8)(uint8_t value);
        void (*Int8)(int8_t value);
        void (*String)(const char *text);
        void (*Buffer)(const char *data, uint_fast16_t size);
        void (*Words)(const uint32_t *data, uint_fast16_t count);
        void (*HWords)(const uint16_t *data, uint_fast16_t count);
        void (*Bytes)(const uint8_t *data, uint_fast16_t count);
    } ToString;
} i_trace_t;

extern const i_trace_t TRACE;

#ifdef __cplusplus
}
#endif

#if defined(__STDC_VERSION__) && (__STDC_VERSION__ >= 201112L) \
    && !defined(__cplusplus)

/* int32_t may alias int or long. Nested selectors avoid duplicate
 * compatible types and still accept plain integer literals on both. */
#define MODUS_TRACE_VALUE(value) \
    _Generic((value), \
        const char *: TRACE.ToString.String, \
        char *: TRACE.ToString.String, \
        int8_t: TRACE.ToString.Int8, \
        uint8_t: TRACE.ToString.UInt8, \
        int16_t: TRACE.ToString.Int16, \
        uint16_t: TRACE.ToString.UInt16, \
        int32_t: TRACE.ToString.Int32, \
        uint32_t: TRACE.ToString.UInt32, \
        float: TRACE.ToString.Float, \
        double: TRACE.ToString.Double, \
        default: _Generic((value), \
            int: TRACE.ToString.Int32, \
            unsigned int: TRACE.ToString.UInt32, \
            default: (void)0))((value))

/* A signed stream is displayed using its unsigned bit representation.
 * The selector checks the element type before conversion via const void *. */
#define MODUS_TRACE_STREAM(data, count) \
    _Generic((data), \
        int8_t *: TRACE.ToString.Bytes, \
        const int8_t *: TRACE.ToString.Bytes, \
        uint8_t *: TRACE.ToString.Bytes, \
        const uint8_t *: TRACE.ToString.Bytes, \
        int16_t *: TRACE.ToString.HWords, \
        const int16_t *: TRACE.ToString.HWords, \
        uint16_t *: TRACE.ToString.HWords, \
        const uint16_t *: TRACE.ToString.HWords, \
        int32_t *: TRACE.ToString.Words, \
        const int32_t *: TRACE.ToString.Words, \
        uint32_t *: TRACE.ToString.Words, \
        const uint32_t *: TRACE.ToString.Words, \
        default: _Generic((data), \
            int *: TRACE.ToString.Words, \
            const int *: TRACE.ToString.Words, \
            unsigned int *: TRACE.ToString.Words, \
            const unsigned int *: TRACE.ToString.Words, \
            default: (void)0))((const void *)(data), (count))

#define MODUS_TRACE_SELECT(first, second, emit, ...) emit
/** Print one scalar/string, or a typed array and its element count. */
#define TRACE_TOSTR(...) \
    MODUS_TRACE_SELECT(__VA_ARGS__, MODUS_TRACE_STREAM, \
                       MODUS_TRACE_VALUE, 0)(__VA_ARGS__)

#endif
#endif /* MODUS_TRACE_H */
