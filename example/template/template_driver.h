/**
 * @file    template_driver.h
 * @brief   Per-instance state for a periodic sensor operation.
 * @author  MODUS contributors
 * @date    2026-12-31
 */
#ifndef TEMPLATE_DRIVER_H
#define TEMPLATE_DRIVER_H

#include "modus.h"

/** Simulated sensor registers and counters for the host demonstration. */
typedef struct {
    uint16_t hwInput;
    bool bFault;
    uint32_t wOutput;
    uint32_t wSamples;
    uint32_t wStops;
} template_port_t;

typedef struct {
    template_port_t *ptPort;
    mtime_tick_t wPeriodUs;
} template_driver_cfg_t;

typedef struct {
    mpt_t tRunPt;
    template_port_t *ptPort;
    mtime_tick_t wPeriodUs;
    uint16_t hwSample;
    uint8_t chGain;
} template_driver_t;

int32_t template_driver_Init(template_driver_t *ptThis,
                             const template_driver_cfg_t *ptCfg);
void template_driver_SetGain(template_driver_t *ptThis, uint8_t chGain);
bool template_driver_CanReset(const template_driver_t *ptThis);
mpt_result_t template_driver_Run(template_driver_t *ptThis,
                                 mpt_action_t tAction);

#endif /* TEMPLATE_DRIVER_H */
