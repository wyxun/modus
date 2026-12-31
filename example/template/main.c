/**
 * @file    main.c
 * @brief   Run two sensors on a deterministic clock and check their output.
 * @author  MODUS contributors
 * @date    2026-12-31
 */
#include "template_class.h"
#include <stdio.h>
#include <stdlib.h>

#define SENSOR_A_ID (((uint32_t)MODUS_ID_SENSOR << MODUS_ID_BASEOFFSET) | 1U)
#define SENSOR_B_ID (((uint32_t)MODUS_ID_SENSOR << MODUS_ID_BASEOFFSET) | 2U)

static template_port_t s_tPortA = {.hwInput = 7U};
static template_port_t s_tPortB = {.hwInput = 5U};
static uint8_t s_chRingA[TEMPLATE_RING_BYTES];
static uint8_t s_chRingB[TEMPLATE_RING_BYTES];
static mtime_raw_t s_lNowUs;

mtime_raw_t template_ClockRaw(void);

MODUS_DECLARE_OBJECT(template_class, SensorA,
    .wId = SENSOR_A_ID,
    .pchRingBuffer = s_chRingA,
    .hwRingSize = sizeof(s_chRingA),
    .tDriverCfg = {.ptPort = &s_tPortA, .wPeriodUs = MTIME_US(10U)},
)
MODUS_DECLARE_OBJECT(template_class, SensorB,
    .wId = SENSOR_B_ID,
    .pchRingBuffer = s_chRingB,
    .hwRingSize = sizeof(s_chRingB),
    .tDriverCfg = {.ptPort = &s_tPortB, .wPeriodUs = MTIME_US(6U)},
)

/** @brief Supply the selected 1 MHz test clock.
 *  @return Elapsed microseconds. */
mtime_raw_t template_ClockRaw(void)
{
    return s_lNowUs;
}

/** @brief Execute one foreground pass.
 *  @param lNowUs New test time in microseconds. */
static void template_PollAt(mtime_raw_t lNowUs)
{
    s_lNowUs = lNowUs;
    modus_Run();
}

#define CHECK(expr) do {                                                  \
    if (!(expr)) {                                                        \
        (void)fprintf(stderr, "main.c:%d: %s\n", __LINE__, #expr);        \
        return EXIT_FAILURE;                                              \
    }                                                                     \
} while (0)

/** @brief Exercise the public event and message paths.
 *  @return EXIT_SUCCESS on success, EXIT_FAILURE on the first mismatch. */
int main(void)
{
    modus_t tModus = {0};
    template_class_status_t tStatus = {0};
    uint8_t chGain = 2U;
    CHECK(mtime_Init(1000000U));
    CHECK(modus_Init(&tModus) == MODUS_SUCCESS);

    /* Two messages can share one notification. Each Run takes one. */
    CHECK(mbase_MessagePostToRing(SENSOR_A_ID, &chGain, 1U) == 0);
    chGain = 3U;
    CHECK(mbase_MessagePostToRing(SENSOR_A_ID, &chGain, 1U) == 0);
    chGain = 4U;
    CHECK(mbase_MessagePostToRing(SENSOR_B_ID, &chGain, 1U) == 0);
    CHECK(mbase_EventPost(SENSOR_A_ID, TEMPLATE_START) == 0);
    template_PollAt(0U);
    CHECK(template_class_GetStatus(&tSensorA, &tStatus) == 0);
    CHECK(tStatus.chGain == 2U && tStatus.tState == TEMPLATE_RUNNING);
    CHECK(template_class_GetStatus(&tSensorB, &tStatus) == 0);
    CHECK(tStatus.chGain == 4U && tStatus.tState == TEMPLATE_IDLE);
    CHECK(mbase_EventPost(SENSOR_B_ID, TEMPLATE_START) == 0);
    template_PollAt(1U);
    CHECK(template_class_GetStatus(&tSensorA, &tStatus) == 0);
    CHECK(tStatus.chGain == 3U);
    template_PollAt(7U);
    CHECK(s_tPortA.wSamples == 0U && s_tPortB.wOutput == 20U);

    /* Cancel A's wait before 10 us. Restart at 11 us, due at 21 us. */
    CHECK(mbase_EventPost(SENSOR_A_ID, TEMPLATE_STOP) == 0);
    template_PollAt(8U);
    CHECK(template_class_Stop(&tSensorA) == 0);
    template_PollAt(10U);
    CHECK(s_tPortA.wSamples == 0U && s_tPortA.wStops == 1U);
    template_PollAt(11U);
    CHECK(template_class_Start(&tSensorA) == 0);
    CHECK(template_class_Reset(&tSensorA) == MODUS_EBUSY);
    template_PollAt(13U);
    CHECK(mbase_EventPost(SENSOR_A_ID, TEMPLATE_START) == 0);
    template_PollAt(19U);
    CHECK(s_tPortB.wSamples == 3U && s_tPortB.wStops == 0U);
    template_PollAt(20U);
    CHECK(s_tPortA.wSamples == 0U);
    template_PollAt(21U);
    CHECK(s_tPortA.wSamples == 1U && s_tPortA.wOutput == 21U);
    template_PollAt(25U);
    s_tPortA.hwInput = 8U;
    template_PollAt(31U);
    CHECK(s_tPortA.wSamples == 2U && s_tPortA.wOutput == 24U);
    CHECK(s_tPortB.wSamples == 5U && s_tPortB.wOutput == 20U);

    /* A fault stops the output and requires an explicit reset. */
    s_tPortB.bFault = true;
    template_PollAt(37U);
    CHECK(template_class_GetStatus(&tSensorB, &tStatus) == 0);
    CHECK(tStatus.nFault == MODUS_EIO && s_tPortB.wOutput == 0U);
    CHECK(template_class_Reset(&tSensorB) == MODUS_EBUSY);
    CHECK(template_class_Start(&tSensorB) == MODUS_EIO);
    s_tPortB.bFault = false;
    CHECK(mbase_EventPost(SENSOR_B_ID, TEMPLATE_START) == 0);
    template_PollAt(38U);
    CHECK(template_class_GetStatus(&tSensorB, &tStatus) == 0);
    CHECK(tStatus.tState == TEMPLATE_ERROR && s_tPortB.wStops == 1U);
    CHECK(mbase_EventPost(SENSOR_B_ID, TEMPLATE_RESET) == 0);
    template_PollAt(39U);
    CHECK(template_class_GetStatus(&tSensorB, &tStatus) == 0);
    CHECK(tStatus.tState == TEMPLATE_IDLE && tStatus.nFault == 0);
    CHECK(mbase_EventPost(SENSOR_B_ID, TEMPLATE_START) == 0);
    template_PollAt(40U);
    CHECK(mbase_EventPost(SENSOR_A_ID, TEMPLATE_START | TEMPLATE_STOP) == 0);
    template_PollAt(41U);
    CHECK(s_tPortA.wSamples == 2U && s_tPortA.wOutput == 0U);
    template_PollAt(46U);
    CHECK(s_tPortB.wSamples == 6U && s_tPortB.wOutput == 20U);
    template_PollAt(47U);
    CHECK(template_class_Stop(&tSensorB) == 0);
    CHECK(s_tPortB.wOutput == 0U && s_tPortB.wStops == 2U);
    CHECK(s_tPortA.wStops == 2U);

    /* Reject a two-byte gain once. Keep the next message across reset. */
    const uint8_t chBadGain[] = {8U, 9U};
    chGain = 5U;
    CHECK(template_class_Start(&tSensorA) == 0);
    CHECK(mbase_MessagePostToRing(SENSOR_A_ID, chBadGain, 2U) == 0);
    CHECK(mbase_MessagePostToRing(SENSOR_A_ID, &chGain, 1U) == 0);
    template_PollAt(48U);
    CHECK(template_class_GetStatus(&tSensorA, &tStatus) == 0);
    CHECK(tStatus.nFault == MODUS_EINVAL && tStatus.chGain == 3U);
    CHECK(template_class_Reset(&tSensorA) == 0);
    template_PollAt(49U);
    CHECK(template_class_GetStatus(&tSensorA, &tStatus) == 0);
    CHECK(tStatus.tState == TEMPLATE_IDLE && tStatus.chGain == 5U);
    (void)puts("PASS SensorA + SensorB: ring, sampling, restart, reset");
    return EXIT_SUCCESS;
}
