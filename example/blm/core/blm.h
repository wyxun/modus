/**
 * @file    blm.h
 * @brief   One Modus receiver object per bootloader.
 * @author  Codex
 * @date    2026-12-31
 */
#ifndef BLM_H
#define BLM_H

#include "modus.h"
#include "blm_protocol.h"
#include "userconfig.h"

#define BLM_OBJECT_ID ((MODUS_ID_CLASS << 8) + 1U)

typedef enum {
    BLM_IDLE,
    BLM_INSPECT,
    BLM_HEADER,
    BLM_DATA,
    BLM_SECOND_EOT,
    BLM_TRAILER,
    BLM_VERIFY,
    BLM_COMPLETE,
    BLM_ERROR
} blm_state_t;

typedef struct {
    uint32_t wId;
} blm_cfg_t;

typedef struct {
    modus_base_t tBase;
    mpt_t tPt;
    blm_protocol_t tRx;
    blm_state_t tState;
    int32_t iError;
    uint32_t wFileSize;
    uint32_t wReceived;
    uint8_t chRetry;
    uint8_t achVectors[8];
    uint8_t achPrevious[YMODEM_DATA_SIZE];
} blm_t;

int blm_Start(blm_t *self);
int blm_Init(uintptr_t obj, uintptr_t cfg);

#endif
