/**
 * @file    calibration.c
 * @brief   Start a sensor with a saved zero or a cancellable calibration.
 * @author  MODUS contributors
 * @date    2026-12-31
 */
#include "mpt.h"
#include <stdio.h>
#include <stdlib.h>

typedef struct {
    bool bPower;
    bool bReference;
    bool bRequest;
    bool bBusy;                 /**< Hardware clears this on completion. */
    bool bFault;
    uint16_t hwReading;
} calibration_driver_t;

typedef struct {
    mpt_t tStartPt;
    calibration_driver_t tDriver;
    enum { MEASURE_ZERO, RESTORE_ZERO } tMode;
    uint16_t hwSavedZero;
    uint16_t hwZero;
} sensor_class_t;

/** @brief Switch the simulated sensor supply.
 *  @param d Sensor port. @param bOn Requested supply state. */
static void calibration_Power(calibration_driver_t *d, bool bOn)
{
    d->bPower = bOn;
}

/** @brief Switch the temporary zero reference.
 *  @param d Sensor port. @param bOn Requested reference state. */
static void calibration_Reference(calibration_driver_t *d, bool bOn)
{
    d->bReference = bOn;
}

/** @brief Start one conversion or withdraw its request and wait for idle.
 *  @param d Sensor port. @param action Action forwarded by the parent.
 *  @return Pending until hardware acknowledges, then success or EIO. */
static mpt_result_t calibration_Run(calibration_driver_t *d,
                                    mpt_action_t action)
{
    if (action == MPT_ACTION_CANCEL) {
        d->bRequest = false;
    }
    if (action == MPT_ACTION_RUN && !d->bRequest) {
        d->bRequest = true;
        d->bBusy = true;
    }
    if (d->bBusy) {
        return MPT_PENDING;
    }
    d->bRequest = false;
    return d->bFault ? MODUS_EIO : MPT_COMPLETE;
}

/** @brief Power up once and commit the zero only after success.
 *  @param s Stopped sensor with a fixed startup mode.
 *  @param action RUN to poll, CANCEL to stop the in-flight operation.
 *  @return Pending, complete (including cancellation), or a Modus error. */
static MPT_TASK mpt_result_t sensor_Start(sensor_class_t *s,
                                           mpt_action_t action)
{
    /* Recompute this pointer before each resume. */
    calibration_driver_t *const d = &s->tDriver;
    MPT(&s->tStartPt, action) {
        calibration_Power(d, true);
        MPT_ERRDEFER(calibration_Power(d, false));
        switch (s->tMode) {
        case MEASURE_ZERO: {
            calibration_Reference(d, true);
            MPT_DEFER(calibration_Reference(d, false));
            MPT_AWAIT_OP_TIMEOUT(MTIME_MS(5U), calibration_Run, d);
            s->hwZero = d->hwReading;
            MPT_FINISH();
            break;
        }
        case RESTORE_ZERO:
            s->hwZero = s->hwSavedZero;
            MPT_FINISH();
            break;
        default:
            MPT_FAIL(MODUS_EINVAL);
            break;
        }
    }
}

static mtime_raw_t s_lNowUs;
mtime_raw_t template_ClockRaw(void);

/** @brief Supply the host clock. @return Simulated microseconds. */
mtime_raw_t template_ClockRaw(void)
{
    return s_lNowUs;
}

#define CHECK(expr) do {                                                  \
    if (!(expr)) {                                                        \
        (void)fprintf(stderr, "calibration.c:%d: %s\n", __LINE__, #expr); \
        return EXIT_FAILURE;                                              \
    }                                                                     \
} while (0)

/** @brief Drive the operation one foreground pass at a time.
 *  @return EXIT_SUCCESS if all exit paths leave the expected outputs. */
int main(void)
{
    sensor_class_t saved = {.tMode = RESTORE_ZERO, .hwSavedZero = 8U};
    sensor_class_t fresh = {.tMode = MEASURE_ZERO};
    sensor_class_t slow = {.tMode = MEASURE_ZERO, .hwZero = 9U};
    sensor_class_t failed = {.tMode = MEASURE_ZERO, .hwZero = 17U};
    CHECK(mtime_Init(1000000U));

    CHECK(sensor_Start(&saved, MPT_ACTION_RUN) == MPT_COMPLETE);
    CHECK(saved.hwZero == 8U && saved.tDriver.bPower);
    CHECK(sensor_Start(&fresh, MPT_ACTION_RUN) == MPT_PENDING);
    CHECK(fresh.tDriver.bReference && fresh.tDriver.bRequest);
    fresh.tDriver.hwReading = 13U;
    fresh.tDriver.bBusy = false;
    CHECK(sensor_Start(&fresh, MPT_ACTION_RUN) == MPT_COMPLETE);
    CHECK(fresh.hwZero == 13U && fresh.tDriver.bPower);
    CHECK(!fresh.tDriver.bReference);

    /* One cancel request stays in force until the device is idle. */
    CHECK(sensor_Start(&slow, MPT_ACTION_RUN) == MPT_PENDING);
    CHECK(sensor_Start(&slow, MPT_ACTION_CANCEL) == MPT_PENDING);
    CHECK(sensor_Start(&slow, MPT_ACTION_RUN) == MPT_PENDING);
    CHECK(!slow.tDriver.bRequest && slow.tDriver.bReference);
    slow.tDriver.bBusy = false;
    CHECK(sensor_Start(&slow, MPT_ACTION_RUN) == MPT_COMPLETE);
    CHECK(!slow.tDriver.bPower && !slow.tDriver.bReference);
    CHECK(slow.hwZero == 9U);

    /* A timeout initiates the same handshake before reporting failure. */
    CHECK(sensor_Start(&slow, MPT_ACTION_RUN) == MPT_PENDING);
    s_lNowUs += MTIME_MS(4U);
    CHECK(sensor_Start(&slow, MPT_ACTION_RUN) == MPT_PENDING);
    CHECK(slow.tDriver.bRequest);
    s_lNowUs += MTIME_MS(1U);
    CHECK(sensor_Start(&slow, MPT_ACTION_RUN) == MPT_PENDING);
    CHECK(!slow.tDriver.bRequest && slow.tDriver.bPower);
    slow.tDriver.bBusy = false;
    CHECK(sensor_Start(&slow, MPT_ACTION_RUN) == MODUS_ETIMEDOUT);
    CHECK(!slow.tDriver.bPower && !slow.tDriver.bReference);
    CHECK(slow.hwZero == 9U);

    CHECK(sensor_Start(&failed, MPT_ACTION_RUN) == MPT_PENDING);
    failed.tDriver.bFault = true;
    failed.tDriver.bBusy = false;
    CHECK(sensor_Start(&failed, MPT_ACTION_RUN) == MODUS_EIO);
    CHECK(!failed.tDriver.bPower && !failed.tDriver.bReference);
    CHECK(failed.hwZero == 17U);
    (void)puts("PASS calibration: start, cancel, timeout, driver fault");
    return EXIT_SUCCESS;
}
