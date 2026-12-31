/**
 * @file    blm_protocol.h
 * @brief   Ymodem SOH frames with CRC-16/XMODEM.
 * @author  Codex
 * @date    2026-12-31
 */
#ifndef BLM_PROTOCOL_H
#define BLM_PROTOCOL_H

#include <stdbool.h>
#include <stdint.h>

#define YMODEM_SOH        0x01U
#define YMODEM_EOT        0x04U
#define YMODEM_ACK        0x06U
#define YMODEM_NAK        0x15U
#define YMODEM_CAN        0x18U
#define YMODEM_C          0x43U
#define YMODEM_DATA_SIZE  128U
#define YMODEM_FRAME_SIZE (3U + YMODEM_DATA_SIZE + 2U)

typedef enum {
    PROTO_PENDING,
    PROTO_OK,
    PROTO_TIMEOUT,
    PROTO_BAD_FRAME,
    PROTO_PREVIOUS,
    PROTO_CANCEL,
    PROTO_EOT,
    PROTO_ERROR
} blm_result_t;

typedef struct {
    uint8_t achFrame[YMODEM_FRAME_SIZE];
    uint32_t wCount;
    uint32_t wStart;
    uint8_t chExpected;
    blm_result_t tResult;
} blm_protocol_t;

uint16_t blm_protocol_Crc16(const uint8_t *data, uint32_t len);
void blm_protocol_Begin(blm_protocol_t *rx);
bool blm_protocol_Poll(blm_protocol_t *rx);
int blm_protocol_Send(uint8_t byte);
uint32_t blm_protocol_FileSize(const uint8_t data[YMODEM_DATA_SIZE]);

#endif
