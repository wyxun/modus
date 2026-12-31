/**
 * @file mbase.h
 * @brief Startup registration, event flags and foreground Ring messages.
 * @author Modus contributors
 * @date 2026-12-31
 */
#ifndef MODUS_MBASE_H
#define MODUS_MBASE_H

#include "global_define.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Share one static const table per class. Only Clock is optional. */
typedef struct {
    int (*Clock)(uintptr_t wObjectAddr);
    int (*Run)(uintptr_t wObjectAddr);
} modus_interface_t;

typedef struct {
    uint8_t *buffer;
    uint16_t hwReadIndex;
    uint16_t hwWriteIndex;
    uint16_t hwBufferSize;
} object_ring_buffer_t;

/** Borrowed during mbase_Init. Omit both Ring fields to disable messages. */
typedef struct {
    uint32_t wId;
    uintptr_t wParent;
    uint8_t *pchRingBuffer;
    uint16_t hwRingSize;
    const modus_interface_t *ptInterface;
} modus_base_cfg_t;

/** Keep ID, links, parent and interface fixed after publication. */
typedef struct modus_base_t {
    uint32_t wId;
    uint32_t wEvent; /**< Access flags through the event operations. */
    object_ring_buffer_t tRingBuffer;
    const modus_interface_t *ptInterface;
    uintptr_t wParent;
    struct modus_base_t *ptNext;
} modus_base_t;

/**
 * @brief Check before clearing the instance or initializing hardware.
 * @param ptBase Object storage, which may be uninitialized.
 * @param wId Proposed nonzero ID.
 * @return MODUS_SUCCESS, MODUS_EINVAL for NULL or zero ID, MODUS_EBUSY
 * for an existing address or sealed registry, MODUS_EEXIST for a used ID.
 * @note Startup is serialized. This check does not reserve an ID.
 */
int32_t mbase_CanRegister(const modus_base_t *ptBase, uint32_t wId);

/**
 * @brief Publish a ready object during startup. Failure changes nothing.
 * @param ptBase Object storage. Keep the object, parent, interface and
 * optional Ring storage alive for the remaining framework lifetime.
 * @param ptCfg Temporary configuration. Ring size must be at least four
 * bytes with storage or zero without storage.
 * @return mbase_CanRegister status, MODUS_EAGAIN for a missing parent,
 * MODUS_EINVAL for missing configuration, interface, Run or invalid Ring.
 */
int32_t mbase_Init(modus_base_t *ptBase, const modus_base_cfg_t *ptCfg);

/** @brief Traverse in descending ID order. @return First object or NULL. */
const modus_base_t *mbase_First(void);

/** @brief Close registration before enabling concurrent producers.
 * @return None. Repeated calls have no effect. */
void mbase_Seal(void);

/** @brief Log the registered IDs in dispatch order. @return None. */
void mbase_DebugListBase(void);

/**
 * @brief Atomically merge flags. Repeated posts of one bit coalesce.
 * @param wId Registered recipient. @param wEvent Nonzero mask.
 * @return MODUS_SUCCESS, MODUS_EINVAL for zero ID or mask, MODUS_ENODEV
 * for an unknown ID.
 * @note ISR posts are allowed once startup registration is complete.
 */
int mbase_EventPost(uint32_t wId, uint32_t wEvent);

/** @brief Atomically take and clear all pending flags.
 * @param ptBase Recipient. @return Pending mask, or zero for NULL. */
uint32_t mbase_EventPend(modus_base_t *ptBase);

/**
 * @brief Copy one complete message and post Modus_Event_Transition.
 * @param wId Destination object ID.
 * @param pchMsgBuffer Non-overlapping source, reusable after return.
 * @param hwLength Nonzero payload length. Storage needs length + 3 bytes.
 * @return MODUS_SUCCESS, MODUS_EAGAIN if full, MODUS_EMAX if too large,
 * MODUS_ENODEV if absent, MODUS_ENXIO for missing or undersized storage,
 * MODUS_EINVAL for arguments, MODUS_EIO for invalid cursors.
 * @note One serialized foreground context only. No ISR or reentrant use.
 * Failure preserves all data, cursors and flags.
 */
int mbase_MessagePostToRing(uint32_t wId, const uint8_t *pchMsgBuffer,
                            uint16_t hwLength);

/**
 * @brief Receive the oldest complete message without clearing events.
 * @param ptBase Receiving object.
 * @param pchMsgBuffer Destination outside the Ring storage.
 * @param hwMaxSize Nonzero destination capacity in bytes.
 * @return Payload length, zero if empty, MODUS_EMAX if too small,
 * MODUS_EINVAL for arguments, MODUS_ENXIO for missing or undersized
 * storage, MODUS_EIO for invalid cursors or a corrupt front record.
 * @note Same foreground context as posting. Poll even if flags coalesce.
 * Failure leaves the queue and destination unchanged. Retry with a larger
 * buffer on MODUS_EMAX. A corrupt record requires caller recovery.
 */
int mbase_MessagePendFromRing(modus_base_t *ptBase, uint8_t *pchMsgBuffer,
                              uint16_t hwMaxSize);

#ifdef __cplusplus
}
#endif

#endif /* MODUS_MBASE_H */
