/**
 * @file modus.c
 * @brief One-shot class startup and fixed-order cooperative dispatch.
 * @author Modus contributors
 * @date 2026-12-31
 */
#include "modus.h"
#include "mbase_internal.h"
#if MSHELL_ENABLE
#include "mdebug/mshell.h"
#endif
#if MWAVEFORM_ENABLE
#include "mdebug/mwaveform.h"
extern void mwaveform_Default_Step_Callback(void);
#endif

#ifndef MODUS_CLASS_CLOCK_ENABLE
#define MODUS_CLASS_CLOCK_ENABLE 1
#endif

#if MSTORAGE_ENABLE
extern void mstorage_SetDefaultFlash(void *ptFlash);
#else
__attribute__((weak)) void mstorage_SetDefaultFlash(void *ptFlash)
{
    (void)ptFlash;
}
#endif

#if !defined(MODUS_EXTERNAL_MDI) || !MODUS_EXTERNAL_MDI
__attribute__((weak)) void mdi_Init(void) {}
__attribute__((weak)) void mdi_Service(void) {}
__attribute__((weak)) void mdi_Clock(void) {}
#endif

const struct {
    uint8_t chPurpose;
    uint8_t chInterface;
    uint8_t chMajor;
    uint8_t chMinor;
} MODUSVersion = MODUS_VERSION;

enum {
    MODUS_COLD,
    MODUS_STARTING,
    MODUS_READY
};

/* A single foreground writer publishes the immutable list to local ISRs.
 * A compiler fence also works on M0 without a libatomic dependency. */
static volatile uint32_t s_wState = MODUS_COLD;

#if defined(__ARMCC_VERSION) || defined(__ARMCOMPILER_VERSION)
extern const uint8_t Image$$init_infos$$Base;
extern const uint8_t Image$$init_infos$$Limit;
#define MODUS_TABLE_BEGIN ((uintptr_t)&Image$$init_infos$$Base)
#define MODUS_TABLE_END   ((uintptr_t)&Image$$init_infos$$Limit)
#else
/* Byte symbols preserve the alignment check even under LTO. */
extern const uint8_t __start_init_infos[] __attribute__((weak));
extern const uint8_t __stop_init_infos[] __attribute__((weak));
#define MODUS_TABLE_BEGIN ((uintptr_t)__start_init_infos)
#define MODUS_TABLE_END   ((uintptr_t)__stop_init_infos)
#endif

/**
 * @brief Guard a live object against a second initializer overwriting it.
 * @param info One immutable descriptor from the linker table.
 * @return Registration status or the callback's negative error.
 */
static modus_result_t _modus_InitOne(const modus_init_info_t *info)
{
    /* Shell descriptors have a command object but no configuration. */
    if (info->pfcnInitFunc == NULL || info->wObjectAddr == 0U) {
        return MODUS_EINVAL;
    }
    for (const modus_base_t *it = mbase_First(); it; it = it->ptNext) {
        if (it->wParent == info->wObjectAddr) {
            return MODUS_EBUSY;
        }
    }
    const int rc = info->pfcnInitFunc(info->wObjectAddr, info->wConfigAddr);
    if (rc != MODUS_SUCCESS) {
        mbase_DiscardInit(info->wObjectAddr);
        return rc < 0 ? rc : MODUS_EFAIL;
    }
    return MODUS_SUCCESS;
}

/** @brief Initialize all complete records and retain the first error.
 *  @return Zero for an absent optional table, EINVAL for bad boundaries. */
static modus_result_t _modus_InitTable(void)
{
    const uintptr_t begin = MODUS_TABLE_BEGIN;
    const uintptr_t end = MODUS_TABLE_END;
    if (begin > end || (begin == 0U && end != 0U) ||
        begin % _Alignof(modus_init_info_t) != 0U ||
        (end - begin) % sizeof(modus_init_info_t) != 0U) {
        return MODUS_EINVAL;
    }

    modus_result_t status = MODUS_SUCCESS;
    for (uintptr_t addr = begin; addr < end;
         addr += sizeof(modus_init_info_t)) {
        const modus_init_info_t *info = (const modus_init_info_t *)addr;
        const modus_result_t rc = _modus_InitOne(info);
        if (rc != MODUS_SUCCESS) {
            if (status == MODUS_SUCCESS) {
                status = rc;
            }
            MLOGF(E, "init[%u] obj=%p err=%d\r\n",
                  (unsigned)((addr - begin) / sizeof(*info)),
                  (void *)info->wObjectAddr, (int)rc);
        }
    }
    return status;
}

/** @copydoc modus_Init */
modus_result_t modus_Init(modus_t *ptModus)
{
    if (ptModus == NULL) {
        return MODUS_EINVAL;
    }
    if (s_wState != MODUS_COLD) {
        return MODUS_EBUSY;
    }
    s_wState = MODUS_STARTING;
    mdi_Init();
    MLOG(I, "MODUS VERSION :");
    MLOG(I, (const uint8_t *)&MODUSVersion, 4);
    MLOG(I, "\n");

    mstorage_SetDefaultFlash(ptModus->ptAppFlash);
    const modus_result_t status = _modus_InitTable();
    mbase_Seal();
    mbase_DebugListBase();
    __atomic_signal_fence(__ATOMIC_RELEASE);
    s_wState = MODUS_READY;
    return status;
}

/** @copydoc modus_Run */
void modus_Run(void)
{
    if (s_wState != MODUS_READY) {
        return;
    }
    __atomic_signal_fence(__ATOMIC_ACQUIRE);
    mdi_Service();
    for (const modus_base_t *it = mbase_First(); it; it = it->ptNext) {
        /* Each class retains its own fault and decides when to restart. */
        (void)it->ptInterface->Run(it->wParent);
    }
#if MSHELL_ENABLE
    mshell_Poll();
#endif
#if MWAVEFORM_ENABLE
    mwaveform.Poll();
#endif
}

/** @copydoc modus_Clock */
void modus_Clock(void)
{
    if (s_wState != MODUS_READY) {
        return;
    }
    __atomic_signal_fence(__ATOMIC_ACQUIRE);
    mdi_Clock();
#if MODUS_CLASS_CLOCK_ENABLE
    for (const modus_base_t *it = mbase_First(); it; it = it->ptNext) {
        if (it->ptInterface->Clock != NULL) {
            (void)it->ptInterface->Clock(it->wParent);
        }
    }
#endif
#if MWAVEFORM_ENABLE
    mwaveform_Default_Step_Callback();
#endif
}

#ifndef __NO_USE_ASSERT
/** @brief Default assertion failure hook. Boards may supply a strong override.
 *  @param file Calling source file.
 *  @param line Calling source line. */
#if !defined(_WIN32)
/* GNU PE cannot resolve weak definitions from another translation unit. */
__attribute__((weak))
#endif
void assert_failed(char *file, uint32_t line)
{
    (void)file;
    (void)line;
    MLOGF(E, "assert failed in %s at line %u\r\n", file, (unsigned)line);
    for (;;) {
        /* Stop at the fault instead of returning to invalid state. */
    }
}
#endif
