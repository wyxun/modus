/**
 * @file    blm.c
 * @brief   One-shot Modus boot decision and Ymodem receive operation.
 * @author  Codex
 * @date    2026-12-31
 */
#include "blm.h"
#include "port/blm_port.h"
#include <string.h>

/** @brief Decode a little-endian word from an unaligned UART payload. */
static uint32_t blm_Word(const uint8_t *data)
{
    return (uint32_t)data[0] | ((uint32_t)data[1] << 8) |
           ((uint32_t)data[2] << 16) | ((uint32_t)data[3] << 24);
}

/**
 * @brief Require an aligned RAM stack and a Thumb entry inside this image.
 * @param data First eight bytes of the image.
 * @param size Declared image length, or the slot limit on cold boot.
 * @return True if two bytes of code fit at the reset vector.
 */
static bool blm_ValidVectors(const uint8_t *data, uint32_t size)
{
    uint32_t sp = blm_Word(data);
    uint32_t reset = blm_Word(&data[4]);
    uint32_t entry = reset & ~1U;
    return size >= 10U && size <= BLM_APP_MAX_SIZE &&
           sp > BLM_RAM_START && sp <= BLM_RAM_END && (sp & 7U) == 0U &&
           (reset & 1U) != 0U && entry >= BLM_APP_ADDR + 8U &&
           entry <= BLM_APP_ADDR + size - 2U;
}

/**
 * @brief Relock before returning, including after partial unlock failures.
 * @param addr App start for erase or destination for programming.
 * @param data NULL selects erase, otherwise at most one packet.
 * @param len Bytes to erase or write.
 * @return Zero only after the requested operation and checks succeed.
 */
static int blm_Store(uint32_t addr, const uint8_t *data, uint32_t len)
{
    uint8_t check[YMODEM_DATA_SIZE];
    if (!blm_port_InApp(addr, len) ||
        (data == NULL && addr != BLM_APP_ADDR) ||
        (data != NULL && len > sizeof(check))) {
        return MODUS_EINVAL;
    }

    int rc = blm_port_FlashUnlock();
    if (rc == 0) {
        if (data == NULL) {
            rc = blm_port_FlashErase(addr, len);
        } else {
            int n = blm_port_FlashWrite(addr, data, len);
            rc = (n == (int)len) ? MODUS_SUCCESS : MODUS_EIO;
        }
    }
    if (blm_port_FlashLock() != 0 || rc != 0) {
        return MODUS_EIO;
    }
    if (data != NULL) {
        int n = blm_port_FlashRead(addr, check, len);
        if (n != (int)len || memcmp(check, data, len) != 0) {
            return MODUS_EIO;
        }
    }
    return MODUS_SUCCESS;
}

/**
 * @brief Program only actual file bytes, holding the vectors until commit.
 * @param self Receiver owning the verified frame.
 * @return Zero after readback, or a negative Modus error.
 */
static int blm_WritePacket(blm_t *self)
{
    if (self->wReceived >= self->wFileSize) {
        return MODUS_EINVAL;
    }
    const uint8_t *data = &self->tRx.achFrame[3];
    uint32_t len = self->wFileSize - self->wReceived;
    if (len > YMODEM_DATA_SIZE) {
        len = YMODEM_DATA_SIZE;
    }

    uint32_t skip = 0U;
    if (self->wReceived == 0U) {
        if (!blm_ValidVectors(data, self->wFileSize)) {
            return MODUS_EINVAL;
        }
        skip = sizeof(self->achVectors);
        memcpy(self->achVectors, data, skip);
        int rc = blm_Store(BLM_APP_ADDR, NULL, self->wFileSize);
        if (rc != MODUS_SUCCESS) {
            return rc;
        }
    }

    int rc = blm_Store(BLM_APP_ADDR + self->wReceived + skip,
                       &data[skip], len - skip);
    if (rc == MODUS_SUCCESS) {
        self->wReceived += len;
        self->tRx.chExpected = (uint8_t)(self->tRx.chExpected + 1U);
    }
    return rc;
}

/** @brief Acknowledge a transition and request the following block. */
static int blm_AckAndRequest(void)
{
    int rc = blm_protocol_Send(YMODEM_ACK);
    return (rc == MODUS_SUCCESS) ? blm_protocol_Send(YMODEM_C) : rc;
}

/**
 * @brief Handle exactly one completed receive attempt.
 * @param self Active object. No hardware lock is held across a suspension.
 * @return Zero to continue or a negative terminal error.
 */
static int blm_Dispatch(blm_t *self)
{
    blm_result_t result = self->tRx.tResult;
    const uint8_t *data = &self->tRx.achFrame[3];
    if (result == PROTO_PREVIOUS) {
        /* Sequence 0 can also be data after wrap. Compare all 128 bytes. */
        if (self->tState == BLM_DATA &&
            memcmp(self->achPrevious, data, YMODEM_DATA_SIZE) == 0) {
            self->chRetry = 0U;
            return (self->wReceived == 0U) ? blm_AckAndRequest()
                                           : blm_protocol_Send(YMODEM_ACK);
        }
        result = PROTO_BAD_FRAME;
    }
    if (result == PROTO_CANCEL) {
        return MODUS_ECANCELED;
    }
    if (result == PROTO_TIMEOUT || result == PROTO_BAD_FRAME) {
        bool header = self->tState == BLM_HEADER;
        if (header && result == PROTO_TIMEOUT && self->tRx.wCount == 0U) {
            /* Without an app there is no deadline to leave the loader. */
            return blm_protocol_Send(YMODEM_C);
        }
        ++self->chRetry;
        if (self->chRetry >= BLM_MAX_RETRY) {
            return MODUS_ETIMEDOUT;
        }
        bool request = (self->tState == BLM_TRAILER) ||
                       (self->tState == BLM_DATA && self->wReceived == 0U);
        bool idle = result == PROTO_TIMEOUT && self->tRx.wCount == 0U;
        uint8_t reply = ((header && result == PROTO_TIMEOUT) ||
                         (request && idle)) ? YMODEM_C : YMODEM_NAK;
        return blm_protocol_Send(reply);
    }

    self->chRetry = 0U;
    if (result == PROTO_EOT) {
        if (self->tState == BLM_DATA && self->wReceived == self->wFileSize) {
            self->tState = BLM_SECOND_EOT;
            return blm_protocol_Send(YMODEM_NAK);
        }
        if (self->tState == BLM_SECOND_EOT || self->tState == BLM_TRAILER) {
            self->tState = BLM_TRAILER;
            self->tRx.chExpected = 0U;
            return blm_AckAndRequest();
        }
        return MODUS_EINVAL;
    }
    if (result != PROTO_OK) {
        return MODUS_EIO;
    }

    if (self->tState == BLM_HEADER) {
        self->wFileSize = blm_protocol_FileSize(data);
        if (self->wFileSize < 10U) {
            return MODUS_EINVAL;
        }
        memcpy(self->achPrevious, data, YMODEM_DATA_SIZE);
        self->tState = BLM_DATA;
        self->tRx.chExpected = 1U;
        return blm_AckAndRequest();
    }
    if (self->tState == BLM_DATA) {
        int rc = blm_WritePacket(self);
        if (rc != MODUS_SUCCESS) {
            return rc;
        }
        memcpy(self->achPrevious, data, YMODEM_DATA_SIZE);
        return blm_protocol_Send(YMODEM_ACK);
    }
    if (self->tState == BLM_TRAILER) {
        for (uint32_t i = 0U; i < YMODEM_DATA_SIZE; ++i) {
            if (data[i] != 0U) {
                return MODUS_EINVAL;
            }
        }
        int rc = blm_Store(BLM_APP_ADDR, self->achVectors,
                           sizeof(self->achVectors));
        if (rc != MODUS_SUCCESS) {
            return rc;
        }
        self->tState = BLM_VERIFY;
        return blm_protocol_Send(YMODEM_ACK);
    }
    return MODUS_EINVAL;
}

/**
 * @brief Run a single boot attempt, leaving all waits to the foreground.
 * @param self Receiver with persistent frame and timer state.
 * @return MPT_PENDING, MPT_COMPLETE or a negative terminal error.
 */
MPT_TASK static mpt_result_t blm_Task(blm_t *self)
{
    MPT(&self->tPt, MPT_ACTION_RUN) {
        if (!blm_port_IsUpgradeButtonPressed()) {
            int n = blm_port_FlashRead(BLM_APP_ADDR, self->achVectors, 8U);
            if (n != 8) {
                MPT_FAIL(MODUS_EIO);
            }
            if (blm_ValidVectors(self->achVectors, BLM_APP_MAX_SIZE)) {
                MPT_FINISH();
            }
        }
        self->tState = BLM_HEADER;
        MPT_TRY(blm_protocol_Send(YMODEM_C));
        do {
            blm_protocol_Begin(&self->tRx);
            /* Bound each dispatch to one frame, even for repeated EOT. */
            MPT_YIELD();
            MPT_WAIT(blm_protocol_Poll(&self->tRx));
            MPT_TRY(blm_Dispatch(self));
        } while (self->tState != BLM_VERIFY);

        MPT_DELAY(MTIME_MS(100U));
        MPT_FINISH();
    }
}

/** @brief Latch a terminal state so later polls cannot restart the task. */
static int blm_Run(uintptr_t obj)
{
    blm_t *self = (blm_t *)obj;
    if (self->tState == BLM_IDLE || self->tState == BLM_COMPLETE ||
        self->tState == BLM_ERROR) {
        return self->iError;
    }
    mpt_result_t rc = blm_Task(self);
    if (rc == MPT_PENDING) {
        return MODUS_SUCCESS;
    }
    if (rc == MPT_COMPLETE) {
        uint8_t vectors[8] = {0U};
        int n = blm_port_FlashRead(BLM_APP_ADDR, vectors, sizeof(vectors));
        if (n == (int)sizeof(vectors) &&
            memcmp(vectors, self->achVectors, sizeof(vectors)) == 0 &&
            blm_port_JumpToApp(BLM_APP_ADDR) == 0) {
            self->tState = BLM_COMPLETE;
            return MODUS_SUCCESS;
        }
        rc = MODUS_EIO;
    } else if (rc != MODUS_ECANCELED && self->tState != BLM_INSPECT) {
        int first = blm_protocol_Send(YMODEM_CAN);
        int second = blm_protocol_Send(YMODEM_CAN);
        if (first != MODUS_SUCCESS || second != MODUS_SUCCESS) {
            rc = MODUS_EIO;
        }
    } else {
        /* No reply to peer cancellation or failed local boot inspection. */
    }
    self->iError = rc;
    self->tState = BLM_ERROR;
    return rc;
}

static const modus_interface_t s_ops = { .Run = blm_Run, .Clock = NULL };

/** @brief Start once after registration. Terminal errors require reset. */
int blm_Start(blm_t *self)
{
    if (self == NULL || self->tBase.wId != BLM_OBJECT_ID) {
        return MODUS_EINVAL;
    }
    if (self->tState != BLM_IDLE) {
        return MODUS_EBUSY;
    }
    self->tState = BLM_INSPECT;
    return MODUS_SUCCESS;
}

/** @brief Register the statically bound UART and app slot with Modus. */
int blm_Init(uintptr_t obj, uintptr_t config)
{
    blm_t *self = (blm_t *)obj;
    const blm_cfg_t *cfg = (const blm_cfg_t *)config;
    if (self == NULL || cfg == NULL || cfg->wId != BLM_OBJECT_ID) {
        return MODUS_EINVAL;
    }
    int rc = mbase_CanRegister(&self->tBase, cfg->wId);
    if (rc != MODUS_SUCCESS) {
        return rc;
    }
    *self = (blm_t){0};
    const modus_base_cfg_t base = {
        .wId = cfg->wId, .wParent = obj, .ptInterface = &s_ops,
    };
    return mbase_Init(&self->tBase, &base);
}
