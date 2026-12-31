/**
 * @file mlog.c
 * @brief Report signed Modus results and source locations.
 * @author Modus contributors
 * @date 2026-12-31
 */
#include "mlog.h"
#include "mdebug/util_debug.h"
#include "global_define.h"
#include <stddef.h>

/** @brief Print an error at its call site.
 * @param code Modus result or legacy positive error number.
 * @param file Source filename.
 * @param line Source line.
 * @return None.
 */
void gerr_Printf(int code, const char *file, int line)
{
#ifndef __NO_USE_LOG__
    static const char *const errors[] = {
        "Success", "Operation not permitted", "No such file or directory",
        "No such process", "Interrupted system call", "I/O error",
        "No such device or address", "Argument list too long",
        "Invalid argument", "Bad file number", "No child processes",
        "Try again", "Out of memory", "Permission denied", "Bad address",
        "Block device required", "Device or resource busy", "File exists",
        "Cross-device link", "No such device", "Failure",
        "Capacity exceeded", "Timed out", "Canceled"
    };
    const unsigned index = code < 0 ? 0U - (unsigned)code : (unsigned)code;
    const char *name = index < sizeof(errors) / sizeof(errors[0])
                     ? errors[index] : "Unknown error";
    MLOGF(E, "%s (%d) at %s:%d\n", name, code, file, line);
#else
    (void)code;
    (void)file;
    (void)line;
#endif
}

/** @brief Log text at its call site.
 * @param text Message.
 * @param file Source filename.
 * @param line Source line.
 * @return None.
 */
void mlog_Printf(const char *text, const char *file, int line)
{
#ifndef __NO_USE_LOG__
    MLOGF(I, "%s at %s:%d\n", text, file, line);
#else
    (void)text;
    (void)file;
    (void)line;
#endif
}

/** @brief Log a named value at its call site.
 * @param name Expression or variable name.
 * @param value Signed integer value.
 * @param file Source filename.
 * @param line Source line.
 * @return None.
 */
void gval_Printf(const char *name, int value, const char *file, int line)
{
#ifndef __NO_USE_LOG__
    MLOGF(I, "%s=%d at %s:%d\n", name, value, file, line);
#else
    (void)name;
    (void)value;
    (void)file;
    (void)line;
#endif
}
