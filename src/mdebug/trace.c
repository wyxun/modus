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
 * @file    trace.c
 * @brief   Typed trace output for hosts and embedded transports.
 * @author  MODUS contributors
 * @date    2026-12-31
 */
#include "trace.h"

#ifndef TRACE_USE_LIBC_PRINTF
#   if defined(_MSC_VER) || defined(_WIN32) || defined(__linux__) \
        || defined(__APPLE__)
#       define TRACE_USE_LIBC_PRINTF 1
#   else
#       define TRACE_USE_LIBC_PRINTF 0
#   endif
#endif

#if TRACE_USE_LIBC_PRINTF
#   include <inttypes.h>
#   include <stdio.h>
#   include <string.h>
#   ifndef TRACE_DISPLAY_WIDTH
#       define TRACE_DISPLAY_WIDTH 16U
#   endif
#else
#   include "trace_fmt.h"
#   ifdef MODUS_CFG_USER_CONFIG_INCLUSION
#       include MODUS_CFG_USER_CONFIG_INCLUSION
#   endif
/* A custom string-only transport must receive text fragments too. */
#   ifndef TRACE_MCU_WRITE_STRING
#       include "segger_rtt/SEGGER_RTT.h"
#       define TRACE_MCU_WRITE_STRING(s) \
            ((void)SEGGER_RTT_WriteString(0U, (s)))
#       ifndef TRACE_MCU_WRITE_BUFFER
#           define TRACE_MCU_WRITE_BUFFER(p, n) \
                ((void)SEGGER_RTT_Write(0U, (p), (unsigned)(n)))
#       endif
#   endif
#endif

/**
 * @brief Retain the initialization slot for statically bound transports.
 * @param config Reserved.
 */
static void trace_Init(trace_cfg_t *config)
{
    (void)config;
}

/**
 * @brief Write a NUL-terminated string.
 * @param text Input string.
 */
static void trace_String(const char *text)
{
#if TRACE_USE_LIBC_PRINTF
    (void)fputs(text, stdout);
#else
    TRACE_MCU_WRITE_STRING(text);
#endif
}

/**
 * @brief Write a text fragment without requiring a terminator.
 * @param data Start of the fragment.
 * @param size Number of characters.
 */
static void trace_Buffer(const char *data, uint_fast16_t size)
{
    if ((data == NULL) || (size == 0U)) {
        return;
    }
#if TRACE_USE_LIBC_PRINTF
    (void)fwrite(data, 1U, size, stdout);
#elif defined(TRACE_MCU_WRITE_BUFFER)
    TRACE_MCU_WRITE_BUFFER(data, size);
#else
    for (uint_fast16_t i = 0U; i < size; i++) {
        char text[2] = {data[i], '\0'};
        trace_String(text);
    }
#endif
}

/** @brief Write eight hex digits. @param value Unsigned word. */
static void trace_UInt32(uint32_t value)
{
#if TRACE_USE_LIBC_PRINTF
    (void)printf("%08" PRIx32, value);
#else
    char text[12] = {0};
    trace_String(trace_fmt_hex32(value, text));
#endif
}

/** @brief Write four hex digits. @param value Unsigned halfword. */
static void trace_UInt16(uint16_t value)
{
#if TRACE_USE_LIBC_PRINTF
    (void)printf("%04x", (unsigned)value);
#else
    char text[8] = {0};
    trace_String(trace_fmt_hex16(value, text));
#endif
}

/** @brief Write two hex digits. @param value Unsigned byte. */
static void trace_UInt8(uint8_t value)
{
#if TRACE_USE_LIBC_PRINTF
    (void)printf("%02x", (unsigned)value);
#else
    char text[6] = {0};
    trace_String(trace_fmt_hex8(value, text));
#endif
}

/** @brief Write a decimal integer. @param value Signed word. */
static void trace_Int32(int32_t value)
{
#if TRACE_USE_LIBC_PRINTF
    (void)printf("%" PRId32, value);
#else
    char text[12] = {0};
    trace_String(trace_fmt_int32(value, text));
#endif
}

/** @brief Write a decimal integer. @param value Signed halfword. */
static void trace_Int16(int16_t value)
{
    trace_Int32((int32_t)value);
}

/** @brief Write a decimal integer. @param value Signed byte. */
static void trace_Int8(int8_t value)
{
    trace_Int32((int32_t)value);
}

/** @brief Write a decimal number. @param value Double precision input. */
static void trace_Double(double value)
{
#if TRACE_USE_LIBC_PRINTF
    (void)printf("%f", value);
#else
    char text[24] = {0};
    trace_String(trace_fmt_float(value, text, 4U));
#endif
}

/** @brief Write a decimal number. @param value Single precision input. */
static void trace_Float(float value)
{
    trace_Double((double)value);
}

#if TRACE_USE_LIBC_PRINTF
/**
 * @brief Print hex columns followed by the printable bytes in memory order.
 * @param data Start of the input array.
 * @param count Number of elements.
 * @param width Element width in bytes.
 */
static void trace_Dump(const void *data, size_t count, size_t width)
{
    const unsigned char *row = data;
    const size_t columns = TRACE_DISPLAY_WIDTH / width;
    const int digits = (int)(2U * width);

    while ((count != 0U) && (columns != 0U)) {
        const size_t used = count < columns ? count : columns;
        for (size_t i = 0U; i < used; i++) {
            const unsigned char *element = &row[i * width];
            uint32_t value = 0U;
            if (width == sizeof(uint32_t)) {
                (void)memcpy(&value, element, sizeof(value));
            } else if (width == sizeof(uint16_t)) {
                uint16_t half = 0U;
                (void)memcpy(&half, element, sizeof(half));
                value = (uint32_t)half;
            } else {
                value = (uint32_t)*element;
            }
            (void)printf("%0*" PRIX32 " ", digits, value);
        }
        for (size_t i = used; i < columns; i++) {
            (void)printf("%*s ", digits, "");
        }
        (void)putchar('\t');
        for (size_t i = 0U; i < used * width; i++) {
            const unsigned char ch = row[i];
            (void)putchar(((ch >= 32U) && (ch < 127U)) ? (int)ch : '.');
        }
        trace_String("\r\n");
        row += used * width;
        count -= used;
    }
}
#else
/**
 * @brief Write unpadded hex streams without a temporary row buffer.
 * @param data Start of the input array.
 * @param count Number of elements.
 * @param width Element width in bytes.
 */
static void trace_Dump(const void *data, size_t count, size_t width)
{
    const unsigned char *bytes = data;
    char text[12] = {0};
    for (size_t i = 0U; i < count; i++) {
        if (width == sizeof(uint32_t)) {
            uint32_t value = 0U;
            /* int and int32_t can be distinct 32-bit types. Read
             * their native byte representation without aliasing them. */
            unsigned char *raw = (unsigned char *)&value;
            for (size_t n = 0U; n < sizeof(value); n++) {
                raw[n] = bytes[n];
            }
            (void)trace_fmt_hex32(value, text);
        } else if (width == sizeof(uint16_t)) {
            (void)trace_fmt_hex16(((const uint16_t *)data)[i], text);
        } else {
            (void)trace_fmt_hex8(*bytes, text);
        }
        trace_String(text);
        trace_String(" ");
        bytes += width;
    }
    trace_String("\r\n");
}
#endif

/**
 * @brief Write a stream of words.
 * @param data Start of the input array.
 * @param count Number of elements.
 */
static void trace_Words(const uint32_t *data, uint_fast16_t count)
{
    trace_Dump(data, count, sizeof(*data));
}

/** @copydoc trace_Words */
static void trace_HWords(const uint16_t *data, uint_fast16_t count)
{
    trace_Dump(data, count, sizeof(*data));
}

/** @copydoc trace_Words */
static void trace_Bytes(const uint8_t *data, uint_fast16_t count)
{
    trace_Dump(data, count, sizeof(*data));
}

const i_trace_t TRACE = {
    .Init = trace_Init,
    .ToString = {
        .Double = trace_Double,
        .Float = trace_Float,
        .UInt32 = trace_UInt32,
        .Int32 = trace_Int32,
        .UInt16 = trace_UInt16,
        .Int16 = trace_Int16,
        .UInt8 = trace_UInt8,
        .Int8 = trace_Int8,
        .String = trace_String,
        .Buffer = trace_Buffer,
        .Words = trace_Words,
        .HWords = trace_HWords,
        .Bytes = trace_Bytes,
    },
};
