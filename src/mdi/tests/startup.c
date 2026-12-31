/**
 * @file startup.c
 * @brief Exercise linked startup records and public MDI dispatch boundaries.
 * @author Codex
 * @date 2026-12-31
 */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "modus.h"
#include "mstorage.h"
#include "mdebug/mshell.h"

typedef struct {
    modus_base_t tBase;
    unsigned wRuns;
    unsigned wClocks;
} probe_t;

typedef struct {
    uint32_t wId;
    int iResult;
} probe_cfg_t;

static int probe_Init(uintptr_t wObject, uintptr_t wConfig);

MODUS_DECLARE_OBJECT(probe, Alive, .wId = 1U, .iResult = MODUS_SUCCESS);
MODUS_DECLARE_OBJECT(probe, Failed, .wId = 2U, .iResult = MODUS_EIO);
MODUS_DECLARE_OBJECT(probe, NoClock, .wId = 3U, .iResult = MODUS_SUCCESS);
/* A legacy initializer may still return a positive failure code. */
MODUS_DECLARE_OBJECT(probe, LateFail, .wId = 4U, .iResult = 7);
MODUS_SHELL_CMD(probe, NULL, "startup probe");

static unsigned s_wBoardInits;
static unsigned s_wServices;
static unsigned s_wBoardClocks;
static unsigned s_wObjectInits;
static unsigned s_wShellInits;
static unsigned s_wPolls;
static int s_iFirstError;
static bool s_bFlashReady;
static bool s_bStarted;

#ifndef __NO_USE_LOG__
uint8_t g_chGLogMask = MLOG_MASK_ALL;
static unsigned s_wInfo;
static unsigned s_wErrors;
static char s_achExpected[80];

/** @brief Check board readiness at the banner. @param text Log fragment.
 * @return None. */
static void startup_Text(const char *text)
{
    if (strncmp(text, "[I]", 3U) == 0) {
        assert(s_wBoardInits == 1U);
        ++s_wInfo;
    }
}

/** @brief Check the binary version. @param data Version. @param count Bytes.
 * @return None. */
static void startup_Bytes(const uint8_t *data, uint_fast16_t count)
{
    const uint8_t version[] = MODUS_VERSION;
    assert(s_wBoardInits == 1U && count == sizeof(version));
    assert(memcmp(data, version, count) == 0);
}

const i_trace_t TRACE = {
    .ToString = {.String = startup_Text, .Bytes = startup_Bytes},
};

/** @brief Check each failure reports its owner and code.
 * @param format Log format. @return None. */
void util_debug_Printf(const char *format, ...)
{
    startup_Text(format);
    if (strstr(format, "[E] init[") != NULL) {
        char text[128] = {0};
        va_list args;
        va_start(args, format);
        const int len = vsnprintf(text, sizeof(text), format, args);
        va_end(args);
        assert(len > 0 && (size_t)len < sizeof(text));
        assert(s_achExpected[0] != '\0' && strstr(text, s_achExpected));
        s_achExpected[0] = '\0';
        ++s_wErrors;
    }
}
#endif

/** @brief Assert startup does not admit partial dispatch. @return None. */
static void startup_ExpectBlocked(void)
{
    modus_Run();
    modus_Clock();
    assert(s_wServices == 0U && s_wBoardClocks == 0U && s_wPolls == 0U);
}

/** @brief Override the board hook before normal logging. @return None. */
void mdi_Init(void)
{
    assert(s_wBoardInits == 0U && !s_bFlashReady);
    ++s_wBoardInits;
    startup_ExpectBlocked();
}

/** @brief Verify storage follows the board. @param flash Default memory.
 * @return None. */
void mstorage_SetDefaultFlash(void *flash)
{
    assert(s_wBoardInits == 1U && !s_bFlashReady && flash == NULL);
#ifndef __NO_USE_LOG__
    assert(s_wInfo != 0U);
#endif
    s_bFlashReady = true;
}

/** @brief Count one board service per foreground pass. @return None. */
void mdi_Service(void)
{
    assert(s_bStarted && s_wServices == s_wPolls);
    ++s_wServices;
}

/** @brief Count board ticks independently of class ticks. @return None. */
void mdi_Clock(void)
{
    assert(s_bStarted);
    ++s_wBoardClocks;
}

/** @brief Verify the shell record. @param addr Descriptor. @param cfg Zero.
 * @return MODUS_SUCCESS. */
int mshell_RegisterCmd(uintptr_t addr, uintptr_t cfg)
{
    assert(s_bFlashReady && addr == (uintptr_t)&shell_cmd_probe && cfg == 0U);
    ++s_wShellInits;
    return MODUS_SUCCESS;
}

/** @brief Check polling follows successful objects. @return None. */
void mshell_Poll(void)
{
    assert(tAlive.wRuns == s_wServices && tNoClock.wRuns == s_wServices);
    ++s_wPolls;
}

/** @brief Check board service ordering. @param addr Parent.
 * @return MODUS_SUCCESS. */
static int probe_Run(uintptr_t addr)
{
    probe_t *self = (probe_t *)addr;
    assert(self == &tAlive || self == &tNoClock);
    assert(self->wRuns + 1U == s_wServices);
    ++self->wRuns;
    return MODUS_SUCCESS;
}

/** @brief Verify board clock ordering. @param addr Parent.
 * @return MODUS_SUCCESS. */
static int probe_Clock(uintptr_t addr)
{
    assert(addr == (uintptr_t)&tAlive);
    assert(tAlive.wClocks + 1U == s_wBoardClocks);
    ++tAlive.wClocks;
    return MODUS_SUCCESS;
}

/** @brief Fail before or after registration to verify rollback.
 * @param wObject Parent. @param wConfig Read-only configuration.
 * @return Injected status. */
static int probe_Init(uintptr_t wObject, uintptr_t wConfig)
{
    static const modus_interface_t ops = { .Run = probe_Run,
                                           .Clock = probe_Clock };
    static const modus_interface_t runOnly = { .Run = probe_Run };
    probe_t *self = (probe_t *)wObject;
    const probe_cfg_t *cfg = (const probe_cfg_t *)wConfig;
    const modus_base_cfg_t base = {
        .wId = cfg->wId, .wParent = wObject,
        .ptInterface = self == &tNoClock ? &runOnly : &ops,
    };
    assert(s_bFlashReady && !s_bStarted);
    ++s_wObjectInits;
    assert(mbase_CanRegister(&self->tBase, cfg->wId) == MODUS_SUCCESS);
    if (self != &tFailed) {
        assert(mbase_Init(&self->tBase, &base) == MODUS_SUCCESS);
    }
    startup_ExpectBlocked();
    if (cfg->iResult != MODUS_SUCCESS) {
        const int expected = self == &tLateFail ? MODUS_EFAIL : MODUS_EIO;
        /* Link order does not have to match declaration order. */
        if (s_iFirstError == MODUS_SUCCESS) {
            s_iFirstError = expected;
        }
#ifndef __NO_USE_LOG__
        assert(s_achExpected[0] == '\0');
        const unsigned index = s_wObjectInits + s_wShellInits - 1U;
        const int len = snprintf(s_achExpected, sizeof(s_achExpected),
                                 "init[%u] obj=%p err=%d", index,
                                 (void *)self, expected);
        assert(len > 0 && (size_t)len < sizeof(s_achExpected));
#endif
    }
    return cfg->iResult;
}

/** @brief Run two full passes after partial startup. @return Zero. */
int main(void)
{
    modus_t hw = {0};
    modus_base_t late = {0};
    startup_ExpectBlocked();
    assert(modus_Init(NULL) == MODUS_EINVAL);
    assert(s_wBoardInits == 0U);
    startup_ExpectBlocked();
    const int32_t status = modus_Init(&hw);
    assert(status < 0 && status == s_iFirstError);
    assert(s_wObjectInits == 4U && s_wShellInits == 1U);
    assert(modus_Init(&hw) == MODUS_EBUSY && s_wBoardInits == 1U);
    assert(mbase_CanRegister(&late, 5U) == MODUS_EBUSY);
    assert(mbase_EventPost(2U, 1U) == MODUS_ENODEV);
    assert(mbase_EventPost(4U, 1U) == MODUS_ENODEV);
#ifndef __NO_USE_LOG__
    assert(s_wErrors == 2U);
#endif
    s_bStarted = true;
    for (unsigned pass = 1U; pass <= 2U; ++pass) {
        modus_Run();
        modus_Clock();
        assert(s_wServices == pass && s_wPolls == pass);
        assert(s_wBoardClocks == pass && tNoClock.wClocks == 0U);
#if MODUS_CLASS_CLOCK_ENABLE
        assert(tAlive.wClocks == pass);
#else
        assert(tAlive.wClocks == 0U);
#endif
    }
    return 0;
}
