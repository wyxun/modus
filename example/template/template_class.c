/**
 * @file    template_class.c
 * @brief   Route sensor commands and advance one driver per instance.
 * @author  MODUS contributors
 * @date    2026-12-31
 */
#include "template_class.h"

/** @brief Consume at most one gain setting, even without a new event.
 *  @param ptThis Message recipient.
 *  @return MODUS_SUCCESS, a ring error, or MODUS_EINVAL for a bad frame. */
static int32_t template_class_Receive(template_class_t *ptThis)
{
    /* Drain malformed records too, so they cannot block the next gain. */
    uint8_t chData[sizeof(ptThis->chRing)] = {0};
    const int32_t nSize = mbase_MessagePendFromRing(
        &ptThis->tBase, chData, sizeof(chData));
    if (nSize == 1) {
        template_driver_SetGain(&ptThis->tDriver, chData[0]);
        return MODUS_SUCCESS;
    }
    return (nSize > 1) ? MODUS_EINVAL : nSize;
}

/** @brief Handle commands before resuming the current wait.
 *  @param wObjectAddr Registered sensor.
 *  @return MODUS_SUCCESS or the first error that stopped this sensor. */
static int template_class_Run(uintptr_t wObjectAddr)
{
    template_class_t *ptThis = (template_class_t *)wObjectAddr;
    const uint32_t wEvents = mbase_EventPend(&ptThis->tBase);
    if (ptThis->tState == TEMPLATE_ERROR) {
        if ((wEvents & TEMPLATE_RESET) != 0U &&
            template_driver_CanReset(&ptThis->tDriver)) {
            ptThis->nFault = MODUS_SUCCESS;
            ptThis->tState = TEMPLATE_IDLE;
        }
        return MODUS_SUCCESS;
    }

    int32_t nStatus = template_class_Receive(ptThis);
    const bool bStop = (wEvents & TEMPLATE_STOP) != 0U || nStatus < 0;
    if (!bStop && (wEvents & TEMPLATE_START) != 0U) {
        ptThis->tState = TEMPLATE_RUNNING;
    }
    if (ptThis->tState == TEMPLATE_RUNNING) {
        const mpt_action_t tAction = bStop ? MPT_ACTION_CANCEL
                                           : MPT_ACTION_RUN;
        const mpt_result_t nResult = template_driver_Run(
            &ptThis->tDriver, tAction);
        if (nResult == MPT_PENDING) {
            return MODUS_SUCCESS;
        }
        if (nResult < 0) {
            nStatus = nResult;
        }
    }
    ptThis->nFault = nStatus;
    ptThis->tState = nStatus < 0 ? TEMPLATE_ERROR : TEMPLATE_IDLE;
    return nStatus;
}

static const modus_interface_t s_tInterface = {
    .Run = template_class_Run,
    .Clock = NULL,
};

/** @brief Initialize a new sensor before publishing it to the scheduler.
 *  @param wObjectAddr Address of the instance.
 *  @param wCfgAddr Address of its immutable configuration.
 *  @return MODUS_SUCCESS or a configuration or registration error. */
int template_class_Init(uintptr_t wObjectAddr, uintptr_t wCfgAddr)
{
    template_class_t *ptThis = (template_class_t *)wObjectAddr;
    const template_class_cfg_t *ptCfg =
        (const template_class_cfg_t *)wCfgAddr;
    if (ptThis == NULL || ptCfg == NULL) {
        return MODUS_EINVAL;
    }
    int32_t nResult = mbase_CanRegister(&ptThis->tBase, ptCfg->wId);
    if (nResult != MODUS_SUCCESS) {
        return nResult;
    }
    nResult = template_driver_Init(&ptThis->tDriver, &ptCfg->tDriverCfg);
    if (nResult != MODUS_SUCCESS) {
        return nResult;
    }
    ptThis->tState = TEMPLATE_IDLE;
    ptThis->nFault = MODUS_SUCCESS;
    const modus_base_cfg_t tCfg = {
        .wId = ptCfg->wId,
        .wParent = wObjectAddr,
        .pchRingBuffer = ptThis->chRing,
        .hwRingSize = sizeof(ptThis->chRing),
        .ptInterface = &s_tInterface,
    };
    return mbase_Init(&ptThis->tBase, &tCfg);
}
