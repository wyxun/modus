/**
 * @file mbase_internal.h
 * @brief Private startup recovery for the framework dispatcher.
 * @author Modus contributors
 * @date 2026-12-31
 */
#ifndef MODUS_MBASE_INTERNAL_H
#define MODUS_MBASE_INTERNAL_H

#include <stdint.h>

/**
 * @brief Unlink objects published by a failed startup callback.
 * @param wParent Owner that was unregistered before the callback.
 * @return None. No effect for a missing owner or after mbase_Seal.
 * @note Dispatcher only. The caller must rule out an existing owner before
 * invoking the callback. Hardware cleanup stays with the failed initializer.
 */
void mbase_DiscardInit(uintptr_t wParent);

#endif /* MODUS_MBASE_INTERNAL_H */
