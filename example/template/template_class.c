/**
 * @file    template_class.c
 * @brief   Route sensor commands and advance one driver per instance.
 * @author  MODUS contributors
 * @date    2026-12-31
 */
#include "template_class.h"

/** @brief Check the binding installed by mbase_Init.
 *  @param ptThis Static instance. @return True for its registered address. */
static bool template_class_Ready(const template_class_t *ptThis)
{
    return ptThis != NULL && ptThis->tBase.wParent == (uintptr_t)ptThis;
}

/** @brief Translate one driver step into class state.
 *  @param ptThis Registered instance. @param tAction RUN or CANCEL.
 *  @return MODUS_SUCCESS while running or stopped, or a latched fault. */
static modus_result_t template_class_Step(template_class_t *ptThis,
                                          mpt_action_t tAction)
{
    const mpt_result_t nResult = template_driver_Run(&ptThis->tDriver,
                                                     tAction);
    if (nResult == MPT_PENDING) {
        ptThis->tState = TEMPLATE_RUNNING;
        return MODUS_SUCCESS;
    }
    ptThis->nFault = nResult;
    ptThis->tState = nResult < 0 ? TEMPLATE_ERROR : TEMPLATE_IDLE;
    return nResult;
}

/** @brief Arm a new period without restarting an active wait.
 *  @param ptThis Registered instance.
 *  @return MODUS_SUCCESS, MODUS_EINVAL or the latched fault. */
modus_result_t template_class_Start(template_class_t *ptThis)
{
    if (!template_class_Ready(ptThis)) {
        return MODUS_EINVAL;
    }
    if (ptThis->tState != TEMPLATE_IDLE) {
        return ptThis->nFault;
    }
    return template_class_Step(ptThis, MPT_ACTION_RUN);
}

/** @brief Cancel the wait synchronously, preserving any existing fault.
 *  @param ptThis Registered instance.
 *  @return MODUS_SUCCESS, MODUS_EINVAL or a stop error. */
modus_result_t template_class_Stop(template_class_t *ptThis)
{
    if (!template_class_Ready(ptThis)) {
        return MODUS_EINVAL;
    }
    if (ptThis->tState != TEMPLATE_RUNNING) {
        return MODUS_SUCCESS;
    }
    return template_class_Step(ptThis, MPT_ACTION_CANCEL);
}

/** @brief Clear a fault after the stopped port has recovered.
 *  @param ptThis Registered instance.
 *  @return MODUS_SUCCESS, MODUS_EINVAL or MODUS_EBUSY if unsafe. */
modus_result_t template_class_Reset(template_class_t *ptThis)
{
    if (!template_class_Ready(ptThis)) {
        return MODUS_EINVAL;
    }
    if (ptThis->tState == TEMPLATE_RUNNING ||
        !template_driver_CanReset(&ptThis->tDriver)) {
        return MODUS_EBUSY;
    }
    ptThis->nFault = MODUS_SUCCESS;
    ptThis->tState = TEMPLATE_IDLE;
    return MODUS_SUCCESS;
}

/** @brief Copy a foreground snapshot without consuming events.
 *  @param ptThis Registered instance. @param ptStatus Snapshot destination.
 *  @return MODUS_SUCCESS or MODUS_EINVAL. */
modus_result_t template_class_GetStatus(const template_class_t *ptThis,
                                        template_class_status_t *ptStatus)
{
    if (!template_class_Ready(ptThis) || ptStatus == NULL) {
        return MODUS_EINVAL;
    }
    *ptStatus = (template_class_status_t){
        .tState = ptThis->tState,
        .nFault = ptThis->nFault,
        .chGain = ptThis->tDriver.chGain,
    };
    return MODUS_SUCCESS;
}

/** @brief Consume at most one gain setting, even without a new event.
 *  @param ptThis Message recipient.
 *  @return MODUS_SUCCESS, a ring error, or MODUS_EINVAL for a bad frame. */
static int32_t template_class_Receive(template_class_t *ptThis)
{
    if (ptThis->tBase.tRingBuffer.buffer == NULL) {
        return MODUS_SUCCESS;
    }
    /* Even a bad gain must fit. A short read would leave it queued. */
    uint8_t chData[TEMPLATE_RING_BYTES - 3U] = {0};
    const int32_t nSize = mbase_MessagePendFromRing(
        &ptThis->tBase, chData, sizeof(chData));
    if (nSize == 1) {
        template_driver_SetGain(&ptThis->tDriver, chData[0]);
        return MODUS_SUCCESS;
    }
    return (nSize > 1) ? MODUS_EINVAL : nSize;
}

/** @brief Route events through the same foreground control functions.
 *  @param wObjectAddr Registered sensor.
 *  @return MODUS_SUCCESS or a command, message or driver error. */
static int template_class_Run(uintptr_t wObjectAddr)
{
    template_class_t *ptThis = (template_class_t *)wObjectAddr;
    const uint32_t wEvents = mbase_EventPend(&ptThis->tBase);
    if (ptThis->tState == TEMPLATE_ERROR) {
        if ((wEvents & TEMPLATE_RESET) != 0U) {
            return template_class_Reset(ptThis);
        }
        return ptThis->nFault;
    }
    const int32_t nRx = template_class_Receive(ptThis);
    if (nRx < 0) {
        const modus_result_t nStop = template_class_Stop(ptThis);
        ptThis->nFault = nStop < 0 ? nStop : nRx;
        ptThis->tState = TEMPLATE_ERROR;
        return ptThis->nFault;
    }
    if ((wEvents & TEMPLATE_STOP) != 0U) {
        return template_class_Stop(ptThis);
    }
    if (ptThis->tState == TEMPLATE_RUNNING) {
        return template_class_Step(ptThis, MPT_ACTION_RUN);
    }
    if ((wEvents & TEMPLATE_START) != 0U) {
        return template_class_Start(ptThis);
    }
    return MODUS_SUCCESS;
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
    if (ptThis == NULL || ptCfg == NULL ||
        ptCfg->hwRingSize > TEMPLATE_RING_BYTES) {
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
        .pchRingBuffer = ptCfg->pchRingBuffer,
        .hwRingSize = ptCfg->hwRingSize,
        .ptInterface = &s_tInterface,
    };
    return mbase_Init(&ptThis->tBase, &tCfg);
}
