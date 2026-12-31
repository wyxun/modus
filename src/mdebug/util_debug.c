/**
 * @file    util_debug.c
 * @brief   Trace formatting and debug LED helpers.
 * @author  MODUS contributors
 * @date    2026-12-31
 */
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdarg.h>
#include "trace.h"
#include "util_debug.h"

#define ABS(__N)    ((__N) < 0 ? -(__N) : (__N))
#define _BV(__N)    ((uint32_t)1<<(__N))
#define TOP         (0x0FFF)

/* 运行期日志掩码，初始值由 MLOG_MASK_DEFAULT 决定（默认全开 0x1F）
 * 可通过 mshell log 命令动态修改，或在 userconfig.h 中覆盖 MLOG_MASK_DEFAULT */
uint8_t g_chGLogMask = MLOG_MASK_DEFAULT;

void (*pfcnLedSet)(bool bStatus);

/**
 * @brief Write unsigned decimal values beyond the signed trace range.
 * @param value Unsigned magnitude, including that of INT64_MIN.
 */
static void util_debug_Unsigned(uint64_t value)
{
    if (value <= (uint64_t)INT32_MAX) {
        TRACE.ToString.Int32((int32_t)value);
        return;
    }

    /* Long division in base 2^16 keeps each dividend below 10 * 2^16.
     * A 32-bit MCU needs no 64-bit division runtime for this formatter. */
    uint16_t parts[4] = {
        (uint16_t)(value >> 48U), (uint16_t)(value >> 32U),
        (uint16_t)(value >> 16U), (uint16_t)value
    };
    char digits[20] = {0};
    size_t pos = sizeof(digits);
    uint32_t remaining = 0U;
    do {
        uint32_t remainder = 0U;
        remaining = 0U;
        for (size_t i = 0U; i < 4U; i++) {
            const uint32_t dividend = (remainder << 16U) | parts[i];
            parts[i] = (uint16_t)(dividend / 10U);
            remaining |= parts[i];
            remainder = dividend % 10U;
        }
        pos--;
        digits[pos] = (char)((uint32_t)'0' + remainder);
    } while (remaining != 0U);
    const uint_fast16_t count = (uint_fast16_t)(sizeof(digits) - pos);
    TRACE.ToString.Buffer(&digits[pos], count);
}

/**
 * @brief Write one or two hex words, high word first.
 * @param value Pointer or unsigned value.
 * @param size Width of the original type in bytes.
 */
static void util_debug_Hex(uint64_t value, size_t size)
{
    if (size > sizeof(uint32_t)) {
        TRACE.ToString.UInt32((uint32_t)(value >> 32U));
    }
    TRACE.ToString.UInt32((uint32_t)value);
}

/**
 * @brief Emit a lightweight formatted record using the trace backend.
 * @param format Format string. Integer conversions accept l and ll.
 * @note Width and precision are skipped. Trace sets the output precision.
 */
void util_debug_Printf(const char *format, ...)
{
    if (format == NULL) {
        return;
    }

    va_list args;
    va_start(args, format);
    const char *start = format;
    const char *p = format;

    while (*p != '\0') {
        if (*p != '%') {
            p++;
            continue;
        }
        if (p > start) {
            TRACE.ToString.Buffer(start, (uint_fast16_t)(p - start));
        }
        start = p;
        p++;
        while ((*p >= '0' && *p <= '9') || *p == '.' || *p == '+' ||
               *p == '-' || *p == '#') {
            p++;
        }
        unsigned length = 0U;
        while (*p == 'l' && length < 2U) {
            length++;
            p++;
        }
        if (*p == '\0') {
            break;
        }

        switch (*p) {
            case 'd':
            case 'i': {
                const int64_t value = length == 2U ? va_arg(args, long long)
                                    : length == 1U ? va_arg(args, long)
                                                   : va_arg(args, int);
                if ((value >= INT32_MIN) && (value <= INT32_MAX)) {
                    TRACE.ToString.Int32((int32_t)value);
                } else if (value < 0) {
                    TRACE.ToString.String("-");
                    /* Negating INT64_MIN directly overflows. */
                    const uint64_t magnitude = (uint64_t)(-(value + 1)) + 1U;
                    util_debug_Unsigned(magnitude);
                } else {
                    util_debug_Unsigned((uint64_t)value);
                }
                break;
            }
            case 'u':
            case 'x':
            case 'X': {
                const uint64_t value =
                    length == 2U ? va_arg(args, unsigned long long)
                  : length == 1U ? va_arg(args, unsigned long)
                                 : va_arg(args, unsigned int);
                if (*p == 'u') {
                    util_debug_Unsigned(value);
                } else {
                    const size_t size = length == 2U ? sizeof(long long)
                                      : length == 1U ? sizeof(long)
                                                     : sizeof(int);
                    util_debug_Hex(value, size);
                }
                break;
            }
            case 'p':
                util_debug_Hex((uintptr_t)va_arg(args, void *),
                               sizeof(uintptr_t));
                break;
            case 's':
                TRACE.ToString.String(va_arg(args, const char *));
                break;
            case 'c': {
                const char ch = (char)va_arg(args, int);
                TRACE.ToString.Buffer(&ch, 1U);
                break;
            }
            case 'f':
                TRACE.ToString.Float((float)va_arg(args, double));
                break;
            case '%':
                TRACE.ToString.Buffer("%", 1U);
                break;
            default:
                TRACE.ToString.Buffer(p - 1, 2U);
                break;
        }
        p++;
        start = p;
    }
    if (p > start) {
        TRACE.ToString.Buffer(start, (uint_fast16_t)(p - start));
    }
    va_end(args);
}

/*! \brief set the 16-level led gradation
 *! \param hwLevel gradation
 *! \return none
 */
static void set_led_gradation(uint16_t hwLevel)
{
    static uint16_t s_hwCounter = 0;
    
    if (hwLevel >= s_hwCounter) {
        pfcnLedSet(0);
    } else {
        pfcnLedSet(1);
    }
    
    s_hwCounter++;
    s_hwCounter &= TOP;
}

int utildebug_LedBreathe(void *ptVoid) 
{
    static uint16_t s_hwCounter = 0;
    static int16_t s_nGray = (TOP >> 1);
    
    (void)ptVoid;
    s_hwCounter++;
    if (!(s_hwCounter & (_BV(11)-1))) {
        s_nGray++; 
        if (s_nGray == TOP) {
            s_nGray = 0;
        }
    }
    
    set_led_gradation(ABS(s_nGray - (TOP >> 1)));
    return 0;
}

void utildebug_LedInit(void (*fcnLedSet)(bool bStatus))
{
    pfcnLedSet = fcnLedSet;
}


