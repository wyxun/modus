/**
 * @file    blm_protocol.c
 * @brief   Incrementally receive one Ymodem control or SOH frame.
 * @author  Codex
 * @date    2026-12-31
 */
#include "blm_protocol.h"
#include "port/mdi_hw.h"
#include "modus.h"

/**
 * @brief Compute CRC-16/XMODEM with initial value zero.
 * @param data Bytes to check.
 * @param len Number of bytes.
 * @return Frame CRC, transmitted high byte first.
 */
uint16_t blm_protocol_Crc16(const uint8_t *data, uint32_t len)
{
    uint32_t crc = 0U;
    for (uint32_t i = 0U; i < len; ++i) {
        crc ^= (uint32_t)data[i] << 8;
        for (unsigned j = 0U; j < 8U; ++j) {
            crc = (crc << 1) ^ ((crc & 0x8000U) ? 0x1021U : 0U);
        }
    }
    return (uint16_t)crc;
}

/** @brief Send one control byte. A short write is an I/O error. */
int blm_protocol_Send(uint8_t byte)
{
    uint32_t count = 0U;
    mdi_status_t status = MDI_STREAM_Write(blm_uart, &byte, 1U, &count);
    return (status == MDI_OK && count == 1U) ? MODUS_SUCCESS : MODUS_EIO;
}

/** @brief Start the deadline for one frame, including a possible CAN pair. */
void blm_protocol_Begin(blm_protocol_t *rx)
{
    rx->wStart = mtime_Now();
    rx->wCount = 0U;
    rx->tResult = PROTO_PENDING;
}

/**
 * @brief Poll once without consuming any part of the next frame.
 * @param rx Per-object partial frame, deadline and expected number.
 * @return True once tResult describes the frame or failure.
 */
bool blm_protocol_Poll(blm_protocol_t *rx)
{
    uint8_t *frame = rx->achFrame;
    if (mtime_IsExpired(rx->wStart, MTIME_MS(BLM_PACKET_TIMEOUT_MS))) {
        rx->tResult = PROTO_TIMEOUT;
        return true;
    }

    uint32_t target = 1U;
    if (rx->wCount > 0U) {
        target = (frame[0] == YMODEM_CAN) ? 2U : YMODEM_FRAME_SIZE;
    }
    uint32_t need = target - rx->wCount;
    uint32_t count = 0U;
    mdi_status_t rc = MDI_STREAM_Read(blm_uart, &frame[rx->wCount],
                                      need, &count);
    if (rc != MDI_OK || count > need) {
        rx->tResult = PROTO_ERROR;
        return true;
    }
    rx->wCount += count;
    if (rx->wCount < target) {
        return false;
    }

    if (target == 1U) {
        /* The body has its own deadline even when SOH arrived late. */
        rx->wStart = mtime_Now();
    }
    if (frame[0] == YMODEM_EOT) {
        rx->tResult = PROTO_EOT;
    } else if (frame[0] == YMODEM_CAN) {
        if (rx->wCount < 2U) {
            return false;
        }
        rx->tResult = (frame[1] == YMODEM_CAN) ? PROTO_CANCEL : PROTO_ERROR;
    } else if (frame[0] != YMODEM_SOH) {
        /* Reject unsupported formats before interpreting any payload. */
        rx->tResult = PROTO_ERROR;
    } else if (rx->wCount < YMODEM_FRAME_SIZE) {
        return false;
    } else {
        uint32_t crc = ((uint32_t)frame[131] << 8) | frame[132];
        if ((uint32_t)frame[1] + frame[2] != 0xFFU ||
            blm_protocol_Crc16(&frame[3], YMODEM_DATA_SIZE) != crc) {
            rx->tResult = PROTO_BAD_FRAME;
        } else if (frame[1] == rx->chExpected) {
            rx->tResult = PROTO_OK;
        } else if (frame[1] == (uint8_t)(rx->chExpected - 1U)) {
            rx->tResult = PROTO_PREVIOUS;
        } else {
            rx->tResult = PROTO_BAD_FRAME;
        }
    }
    return true;
}

/**
 * @brief Parse filename NUL decimal-size inside one 128-byte header.
 * @param data Header payload. Optional metadata follows a space.
 * @return File size, or zero for empty, malformed or oversized input.
 */
uint32_t blm_protocol_FileSize(const uint8_t data[YMODEM_DATA_SIZE])
{
    uint32_t pos = 0U;
    while (pos < YMODEM_DATA_SIZE && data[pos] != 0U) {
        ++pos;
    }
    if (pos == 0U || pos >= YMODEM_DATA_SIZE - 1U) {
        return 0U;
    }
    ++pos;

    uint32_t size = 0U;
    while (pos < YMODEM_DATA_SIZE) {
        uint8_t ch = data[pos];
        if (ch == 0U || ch == (uint8_t)' ') {
            return size;
        }
        if (ch < (uint8_t)'0' || ch > (uint8_t)'9') {
            return 0U;
        }
        uint32_t digit = (uint32_t)ch - (uint32_t)'0';
        if (size > (BLM_APP_MAX_SIZE - digit) / 10U) {
            return 0U;
        }
        size = size * 10U + digit;
        ++pos;
    }
    return 0U;
}
