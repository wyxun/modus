/**
 * @file mlog.h
 * @brief Source-location wrappers for Modus logging.
 * @author Modus contributors
 * @date 2026-12-31
 */
#ifndef MODUS_MLOG_H
#define MODUS_MLOG_H

#ifdef __cplusplus
extern "C" {
#endif

void mlog_Printf(const char *text, const char *file, int line);
void gerr_Printf(int code, const char *file, int line);
void gval_Printf(const char *name, int value, const char *file, int line);

#ifdef __cplusplus
}
#endif

#ifdef __NO_USE_LOG__
#define MLOG_PRINTF(text) ((void)0)
#define GERR_PRINTF(code) ((void)0)
#define GVAL_PRINTF(expr) ((void)0)
#else
#define MLOG_PRINTF(text) mlog_Printf((text), __FILE__, __LINE__)
#define GERR_PRINTF(code) gerr_Printf((code), __FILE__, __LINE__)
#define GVAL_PRINTF(expr) gval_Printf(#expr, (expr), __FILE__, __LINE__)
#endif

#endif
