/**
 * @file modus.h
 * @brief Static object declarations and the foreground dispatcher.
 * @author Modus contributors
 * @date 2026-12-31
 */
#ifndef MODUS_H
#define MODUS_H

#include "mbase.h"
#include "mtime.h"
#include "mpt.h"
#include "mdebug/util_debug.h"
#include "mlog.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Optional default device for mstorage. The board retains ownership. */
typedef struct {
    void *ptAppFlash;
} modus_t;

/**
 * @brief Define an independent object, immutable config and linker record.
 * @param type Prefix of type_t, type_cfg_t and type_Init.
 * @param name Unique identifier. The resulting object is named t##name.
 * @param ... Designated initializers for type_cfg_t.
 * @note Use once per name at file scope in a single C file.
 */
#define MODUS_DECLARE_OBJECT(type, name, ...)                              \
    const type##_cfg_t t##name##Cfg = { __VA_ARGS__ };                     \
    type##_t t##name;                                                      \
    INIT_SECTION const modus_init_info_t init_info_##name = {              \
        .pfcnInitFunc = type##_Init,                                       \
        .wObjectAddr = (uintptr_t)&t##name,                                \
        .wConfigAddr = (uintptr_t)&t##name##Cfg                            \
    };

/**
 * @brief Prepare board services, initialize objects and seal registration.
 * @param ptModus Board dependencies, valid throughout this call.
 * @return Zero on success, EINVAL for NULL, EBUSY on repeat or the first
 *         startup error. Other successfully registered objects stay usable.
 * @note Call once from the foreground before enabling event producers.
 */
modus_result_t modus_Init(modus_t *ptModus);

/** @brief Run one cooperative pass. No effect before startup completes. */
void modus_Run(void);

/** @brief Run optional board and class tick hooks, independent of mtime. */
void modus_Clock(void);

/* Board overrides. Define MODUS_EXTERNAL_MDI=1 if supplying all three
 * when the linker cannot resolve weak definitions across object files. */
void mdi_Init(void);
void mdi_Service(void);
void mdi_Clock(void);

#ifdef __cplusplus
}
#endif

#endif
