/**
 * @file    template_class.h
 * @brief   A sensor class controlled through event flags and a byte FIFO.
 * @author  MODUS contributors
 * @date    2026-12-31
 */
#ifndef TEMPLATE_CLASS_H
#define TEMPLATE_CLASS_H

#include "template_driver.h"

#define TEMPLATE_START Modus_Event00
#define TEMPLATE_STOP  Modus_Event01
#define TEMPLATE_RESET Modus_Event02

typedef enum {
    TEMPLATE_IDLE,
    TEMPLATE_RUNNING,
    TEMPLATE_ERROR
} template_state_t;

typedef struct {
    uint32_t wId;
    template_driver_cfg_t tDriverCfg;
} template_class_cfg_t;

typedef struct {
    modus_base_t tBase;
    template_driver_t tDriver;
    template_state_t tState;
    int32_t nFault;
    uint8_t chRing[8];  /**< Two one-byte messages plus framing and slack. */
} template_class_t;

int template_class_Init(uintptr_t wObjectAddr, uintptr_t wCfgAddr);

#endif /* TEMPLATE_CLASS_H */
