/**
 * @file    template_class.h
 * @brief   Foreground sensor control, events and optional gain messages.
 * @author  MODUS contributors
 * @date    2026-12-31
 */
#ifndef TEMPLATE_CLASS_H
#define TEMPLATE_CLASS_H

#include "template_driver.h"

/* Application budget for each enabled gain ring and its receive buffer. */
#define TEMPLATE_RING_BYTES 8U

#define TEMPLATE_START Modus_Event00
#define TEMPLATE_STOP  Modus_Event01
#define TEMPLATE_RESET Modus_Event02

typedef enum {
    TEMPLATE_IDLE,
    TEMPLATE_RUNNING,
    TEMPLATE_ERROR
} template_state_t;

typedef struct {
    template_state_t tState;
    int32_t nFault;
    uint8_t chGain;
} template_class_status_t;

typedef struct {
    uint32_t wId;
    uint8_t *pchRingBuffer;
    uint16_t hwRingSize;
    template_driver_cfg_t tDriverCfg;
} template_class_cfg_t;

typedef struct {
    modus_base_t tBase;
    template_driver_t tDriver;
    template_state_t tState;
    int32_t nFault;
} template_class_t;

int template_class_Init(uintptr_t wObjectAddr, uintptr_t wCfgAddr);

/* Registered instances only. Serialize these calls with modus_Run(). */
modus_result_t template_class_Start(template_class_t *ptThis);
modus_result_t template_class_Stop(template_class_t *ptThis);
modus_result_t template_class_Reset(template_class_t *ptThis);
modus_result_t template_class_GetStatus(const template_class_t *ptThis,
                                        template_class_status_t *ptStatus);

#endif /* TEMPLATE_CLASS_H */
