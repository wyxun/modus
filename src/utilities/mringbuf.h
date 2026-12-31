/**
 * @file    mringbuf.h
 * @brief   Fixed-storage byte ring for one producer and one consumer.
 * @author  Modus contributors
 * @date    2026-12-31
 */
#ifndef __MODUS_MRINGBUF_H__
#define __MODUS_MRINGBUF_H__

#include <stdint.h>
#include <stdbool.h>

/**
 * @brief Single-core ISR/foreground byte stream.
 * @note Serialize each side independently. The producer owns Write and
 *       WriteBulk. The consumer owns Read, ReadBulk and PeekBulk. Keep
 *       the object naturally aligned and all storage in ordinary RAM.
 *       Both sides may query counts. Do not modify live cursors, read or
 *       write the backing store directly, or use this for DMA or SMP.
 */
typedef struct {
    uint8_t             *pchBuffer;
    volatile uint16_t    hwHead;
    volatile uint16_t    hwTail;
    uint16_t             hwSizeMask;
} mringbuf_t;

/**
 * @brief Initialize before enabling either owner.
 * @param ptRB Queue object.
 * @param pchBuf Dedicated storage valid for the queue's lifetime.
 * @param hwLen Power of two in bytes. One byte remains reserved.
 * @return MODUS_SUCCESS or MODUS_EINVAL for a bad size or NULL pointer.
 */
int mringbuf_Init(mringbuf_t *ptRB, uint8_t *pchBuf, uint16_t hwLen);

/** @brief Append one byte.
 * @param ptRB Initialized queue. @param chByte Byte to append.
 * @return One on success, zero when full. */
uint16_t mringbuf_Write(mringbuf_t *ptRB, uint8_t chByte);

/** @brief Take the oldest byte.
 * @param ptRB Initialized queue. @param pchByte Output, NULL to discard.
 * @return One on success, zero when empty. */
uint16_t mringbuf_Read(mringbuf_t *ptRB, uint8_t *pchByte);

/** @brief Append as many bytes as fit and publish them together.
 * @param ptRB Initialized queue. @param pchData Non-overlapping source.
 * @param hwLen Requested length. @return Bytes copied, zero for NULL. */
uint16_t mringbuf_WriteBulk(mringbuf_t *ptRB, const uint8_t *pchData,
                             uint16_t hwLen);

/** @brief Take up to the requested number of bytes.
 * @param ptRB Initialized queue. @param pchData Output, NULL to discard.
 * @param hwLen Maximum length. @return Bytes copied or discarded. */
uint16_t mringbuf_ReadBulk(mringbuf_t *ptRB, uint8_t *pchData,
                            uint16_t hwLen);

/** @brief Inspect queued bytes without consuming them.
 * @param ptRB Initialized queue. @param pchData Output, NULL to count.
 * @param hwLen Maximum length. @return Bytes copied or counted. */
uint16_t mringbuf_PeekBulk(mringbuf_t *ptRB, uint8_t *pchData,
                            uint16_t hwLen);

/** @brief Sample queue occupancy.
 * @param ptRB Initialized queue. @return Unread bytes in this snapshot. */
uint16_t mringbuf_GetUsed(mringbuf_t *ptRB);

/** @brief Sample available capacity.
 * @param ptRB Initialized queue. @return Writable bytes in this snapshot. */
uint16_t mringbuf_GetFree(mringbuf_t *ptRB);

#endif /* __MODUS_MRINGBUF_H__ */
