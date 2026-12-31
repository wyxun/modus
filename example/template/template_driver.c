/**
 * @file    template_driver.c
 * @brief   Periodically sample a sensor and apply its current gain.
 * @author  MODUS contributors
 * @date    2026-12-31
 */
#include "template_driver.h"

/** @brief Prepare a new driver with unity gain.
 *  @param ptThis Unregistered instance.
 *  @param ptCfg Dedicated port and nonzero period.
 *  @return MODUS_SUCCESS or MODUS_EINVAL for invalid configuration. */
int32_t template_driver_Init(template_driver_t *ptThis,
                             const template_driver_cfg_t *ptCfg)
{
    if (ptThis == NULL || ptCfg == NULL || ptCfg->ptPort == NULL ||
        ptCfg->wPeriodUs == 0U) {
        return MODUS_EINVAL;
    }
    *ptThis = (template_driver_t){
        .ptPort = ptCfg->ptPort,
        .wPeriodUs = ptCfg->wPeriodUs,
        .chGain = 1U,
    };
    return MODUS_SUCCESS;
}

/** @brief Set the gain for the next sample, leaving the wait intact.
 *  @param ptThis Initialized driver.
 *  @param chGain Unsigned multiplier, zero to mute the output. */
void template_driver_SetGain(template_driver_t *ptThis, uint8_t chGain)
{
    ptThis->chGain = chGain;
}

/** @brief Read a simulated sensor.
 *  @param ptThis Running driver.
 *  @return MODUS_EIO if the sensor has failed, otherwise MODUS_SUCCESS. */
static int32_t template_driver_Sample(template_driver_t *ptThis)
{
    const template_port_t *ptPort = ptThis->ptPort;
    if (ptPort->bFault) {
        return MODUS_EIO;
    }
    ptThis->hwSample = ptPort->hwInput;
    return MODUS_SUCCESS;
}

/** @brief Publish the scaled sample.
 *  @param ptThis Driver with a valid sample. */
static void template_driver_Apply(const template_driver_t *ptThis)
{
    template_port_t *ptPort = ptThis->ptPort;
    ptPort->wOutput = (uint32_t)ptThis->hwSample * ptThis->chGain;
    ++ptPort->wSamples;
}

/** @brief Force the simulated output to zero synchronously.
 *  @param ptThis Driver being stopped. */
static void template_driver_Stop(const template_driver_t *ptThis)
{
    template_port_t *ptPort = ptThis->ptPort;
    ptPort->wOutput = 0U;
    ++ptPort->wStops;
}

/** @brief Check whether the sensor has recovered and its output is safe.
 *  @param ptThis Stopped driver.
 *  @return True if the class may clear its fault. */
bool template_driver_CanReset(const template_driver_t *ptThis)
{
    const template_port_t *ptPort = ptThis->ptPort;
    return !ptPort->bFault && ptPort->wOutput == 0U;
}

/** @brief Advance a single periodic operation, or cancel it.
 *  @param ptThis Initialized driver owned by the calling class.
 *  @param tAction RUN or CANCEL, issued by the foreground only.
 *  @return MPT_PENDING while active, MPT_COMPLETE on cancel, or an error. */
MPT_TASK mpt_result_t template_driver_Run(template_driver_t *ptThis,
                                          mpt_action_t tAction)
{
    MPT(&ptThis->tRunPt, tAction) {
        MPT_DEFER(template_driver_Stop(ptThis));
        for (;;) {
            MPT_DELAY(ptThis->wPeriodUs);
            MPT_TRY(template_driver_Sample(ptThis));
            template_driver_Apply(ptThis);
        }
    }
}
