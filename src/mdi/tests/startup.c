/**
 * @file startup.c
 * @brief Compile the actual modus_Init body with startup dependency stubs.
 * @author Codex
 * @date 2026-10-10
 */
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "global_define.h"
#include "mdebug/mshell.h"

typedef struct { void *ptAppFlash; } modus_t;

static const modus_init_info_t *s_ptStart;
static const modus_init_info_t *s_ptStop;
#define __start_init_infos s_ptStart
#define __stop_init_infos s_ptStop

static bool s_bModusInit;
static uint32_t s_wMdiCalls;
static uint32_t s_wBusinessCalls;
static uint32_t s_wShellCalls;
static uint32_t s_wErrorCalls;
static bool s_bFlashReady;
static bool s_bCoroutineReady;
static bool s_bListPrinted;

#ifdef __NO_USE_LOG__
#define MLOG(...) ((void)0)
#define MLOGF(...) ((void)0)
#else
static const uint8_t MODUSVersion[] = MODUS_VERSION;
static uint32_t s_wInfoCalls;

/** @brief Only the invalid startup argument may log before board init.
 * @param pchLevel Severity. @return None. */
static void _startup_Log(const char *pchLevel, ...)
{
    if (pchLevel[0] == 'I') {
        assert(s_wMdiCalls == 1U);
        ++s_wInfoCalls;
    } else {
        assert(pchLevel[0] == 'E' && s_wMdiCalls == 0U);
    }
}

/** @brief Check raw arguments before any host pointer formatting.
 * @param pchFormat Severity and format. @param wIndex Table offset.
 * @param pObject Failed object. @param nResult Callback code.
 * @return None. */
static inline void _startup_Error(const char *pchFormat, unsigned wIndex,
                                  const void *pObject, int nResult)
{
    assert(strcmp(pchFormat, "[E] init[%u] obj=%p err=%d\r\n") == 0);
    assert(s_wErrorCalls < 2U);
    assert(wIndex == (s_wErrorCalls == 0U ? 2U : 4U));
    assert((uintptr_t)pObject == s_ptStart[wIndex].wObjectAddr);
    assert(nResult == (s_wErrorCalls == 0U ? MODUS_EIO : 7));
    ++s_wErrorCalls;
}
#define MLOG(LEVEL, ...) _startup_Log(#LEVEL, __VA_ARGS__)
#define MLOGF(LEVEL, ...) _startup_Error("[" #LEVEL "] " __VA_ARGS__)
#endif

/** @brief Record board readiness. @return None. */
static void mdi_Init(void)
{
    ++s_wMdiCalls;
}

/** @brief Verify that the board and version banner precede storage.
 * @param pFlash Optional default flash. @return None. */
static void mstorage_SetDefaultFlash(void *pFlash)
{
    assert(s_wMdiCalls == 1U);
#ifndef __NO_USE_LOG__
    assert(s_wInfoCalls > 0U);
#endif
    assert(pFlash == NULL);
    s_bFlashReady = true;
}

/** @brief Verify that failures do not prevent coroutine startup.
 * @return MODUS_SUCCESS. */
static int mcoroutine_Init(void)
{
    assert(s_wBusinessCalls == 4U && s_wShellCalls == 1U);
    assert(!s_bCoroutineReady);
    s_bCoroutineReady = true;
    return MODUS_SUCCESS;
}

/** @brief Verify that clock callbacks stay gated until the end.
 * @return None. */
static void mbase_DebugListBase(void)
{
    assert(s_bCoroutineReady && !s_bListPrinted && !s_bModusInit);
    s_bListPrinted = true;
}

MODUS_SHELL_CMD(probe, NULL, "startup probe");

/** @brief Accept the zero-config record emitted by MODUS_SHELL_CMD.
 * @param wAddr Shell descriptor. @param wUnused Unused config.
 * @return MODUS_SUCCESS. */
int mshell_RegisterCmd(uintptr_t wAddr, uintptr_t wUnused)
{
    assert(wAddr == (uintptr_t)&shell_cmd_probe && wUnused == 0U);
    assert(s_wBusinessCalls == 2U);
    ++s_wShellCalls;
    return MODUS_SUCCESS;
}

static const int s_nResults[] = {MODUS_SUCCESS, MODUS_EIO, 7, MODUS_SUCCESS};

/** @brief Check the object and configuration for every attempted init.
 * @param wObjectAddr Result storage. @param wConfigAddr Call ordinal.
 * @return The injected callback result. */
static int _startup_BusinessInit(uintptr_t wObjectAddr, uintptr_t wConfigAddr)
{
    assert(s_bFlashReady && s_wBusinessCalls < 4U);
    assert(wObjectAddr == (uintptr_t)&s_nResults[s_wBusinessCalls]);
    assert(wConfigAddr == s_wBusinessCalls + 1U);
    ++s_wBusinessCalls;
    return *(const int *)wObjectAddr;
}

/* The runner extracts the unmodified function from modus.c. */
#include "modus_init_under_test.h"

/** @brief Exercise a mixed table at startup. @return Zero on success. */
int main(void)
{
    modus_t tModus = {NULL};
    const modus_init_info_t tRecords[] = {
        {_startup_BusinessInit, (uintptr_t)&s_nResults[0], 1U},
        {NULL, 1U, 2U},
        {_startup_BusinessInit, (uintptr_t)&s_nResults[1], 2U},
        shell_init_probe,
        {_startup_BusinessInit, (uintptr_t)&s_nResults[2], 3U},
        {_startup_BusinessInit, (uintptr_t)&s_nResults[3], 4U},
    };
    s_ptStart = tRecords;
    s_ptStop = tRecords + sizeof(tRecords) / sizeof(tRecords[0]);

    modus_Init(NULL);
    assert(s_wMdiCalls == 0U && !s_bModusInit);
    modus_Init(&tModus);
    assert(s_wMdiCalls == 1U && s_bListPrinted && s_bModusInit);
#ifdef __NO_USE_LOG__
    assert(s_wErrorCalls == 0U);
#else
    assert(s_wErrorCalls == 2U);
#endif
    return 0;
}
