/**
 * @file    test_mwaveform_time.c
 * @brief   Verify the waveform queue, RTT failures and millisecond wrap.
 * @author  MODUS contributors
 * @date    2026-12-31
 */
#include "mdebug/mwaveform.h"
#include "mdebug/segger_rtt/SEGGER_RTT.h"
#include "mtime.h"
#include <assert.h>
#include <stddef.h>
#include <string.h>

#define TIMED_PARTIAL (MWAVEFORM_BATCH_ENABLE && \
    MWAVEFORM_BATCH_FLUSH_MS > 0 && MWAVEFORM_BATCH_SIZE > 1 && \
    MWAVEFORM_BATCH_DEPTH > 1 && MWAVEFORM_RTT_BUFFER_SIZE >= 24U)

#if MWAVEFORM_BATCH_ENABLE
#   define QUEUE_DEPTH MWAVEFORM_BATCH_DEPTH
#else
#   define QUEUE_DEPTH MWAVEFORM_FIFO_DEPTH
#endif

static uint32_t s_wNow;
static unsigned s_awFrames[256];
static unsigned s_wSamples;
static uint16_t s_hwFirstValue;
static int s_nFailType = -1;
static int s_nConfigResult;
static bool s_bStepDuringWrite;

/** @brief Supply controlled time. @return Milliseconds modulo 2^32. */
uint32_t mtime_NowMs(void)
{
    return s_wNow;
}

/**
 * @brief Check the channel and reset the capture for each configuration.
 * @param channel Channel number.
 * @param name Channel name.
 * @param buffer RTT buffer.
 * @param size Buffer size.
 * @param flags Transport mode.
 * @return The injected configuration status.
 */
int SEGGER_RTT_ConfigUpBuffer(unsigned channel, const char *name,
                              void *buffer, unsigned size, unsigned flags)
{
    assert(channel == MWAVEFORM_RTT_CHANNEL);
    assert(name != NULL && buffer != NULL);
    assert(size == MWAVEFORM_RTT_BUFFER_SIZE);
    assert(flags == SEGGER_RTT_MODE_NO_BLOCK_SKIP);
    (void)memset(s_awFrames, 0, sizeof(s_awFrames));
    s_wSamples = 0U;
    s_hwFirstValue = 0U;
    s_nFailType = -1;
    s_bStepDuringWrite = false;
    return s_nConfigResult;
}

/** @brief Read a protocol field. @param p Field. @return Unsigned value. */
static uint16_t read_u16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8U));
}

/**
 * @brief Capture successful writes, rejecting one chosen frame on demand.
 * @param channel Channel number.
 * @param buffer Frame bytes.
 * @param size Frame size.
 * @return Accepted bytes or zero on congestion.
 */
unsigned SEGGER_RTT_Write(unsigned channel, const void *buffer,
                          unsigned size)
{
    const uint8_t *frame = buffer;
    assert(channel == MWAVEFORM_RTT_CHANNEL);
    assert(size >= 3U && frame[0] == 0xAAU && frame[1] == 0x55U);
    assert(size < MWAVEFORM_RTT_BUFFER_SIZE);
    const unsigned type = frame[2];
    if ((int)type == s_nFailType) {
        s_nFailType = -1;
        return 0U;
    }
    s_awFrames[type]++;
    if (type == MWAVEFORM_FRAME_TYPE_DESC) {
        assert(size == 5U + 12U * frame[3]);
    } else if (type == MWAVEFORM_FRAME_TYPE_META) {
        assert(s_awFrames[MWAVEFORM_FRAME_TYPE_DESC] != 0U);
        assert(size == 13U);
    } else {
        assert(s_awFrames[MWAVEFORM_FRAME_TYPE_META] != 0U);
        if (s_bStepDuringWrite) {
            s_bStepDuringWrite = false;
            mwaveform.Step();
        }
#if MWAVEFORM_BATCH_ENABLE
        assert(type == MWAVEFORM_FRAME_TYPE_BATCH && size >= 18U);
        s_wSamples += read_u16(&frame[9]);
        if ((frame[15] & 1U) != 0U) {
            const unsigned mask = (frame[4] + 7U) / 8U;
            s_hwFirstValue = read_u16(&frame[15U + mask]);
        }
#else
        assert(type == s_wSamples % MWAVEFORM_FRAME_TYPE_BATCH);
        s_wSamples++;
        if ((frame[3] & 1U) != 0U) {
            s_hwFirstValue = read_u16(&frame[4]);
        }
#endif
    }
    return size;
}

/** @brief Start a freshly configured one-channel stream. */
static void start_stream(void)
{
    assert(mwaveform.Init(NULL) == MODUS_SUCCESS);
    assert(mwaveform.AddChannel(NULL, 1.0f) == 0xFFU);
    assert(mwaveform.AddChannel("sample", 1.0f) == 0U);
    mwaveform.Start();
}

/** @brief Failed initialization must leave no usable or stale stream. */
static void test_init(void)
{
    const mwaveform_protocol_t invalid = {0};
    assert(mwaveform.Init(&invalid) == MODUS_EINVAL);
    assert(mwaveform.Init(NULL) == MODUS_SUCCESS);
    s_nConfigResult = -1;
    assert(mwaveform.Init(NULL) == MODUS_EIO);
    assert(mwaveform.AddChannel("sample", 1.0f) == 0xFFU);
    mwaveform.Start();
    mwaveform.Step();
    mwaveform.Poll();
    assert(s_awFrames[MWAVEFORM_FRAME_TYPE_DESC] == 0U);
    assert(s_wSamples == 0U);
    s_nConfigResult = 0;
}

/** @brief Preserve sample order through descriptor, metadata and data loss. */
static void test_backpressure(void)
{
    start_stream();
    mwaveform.PushRaw(0U, 123);
    mwaveform.Step();
    s_wNow += MWAVEFORM_BATCH_FLUSH_MS;
    s_nFailType = MWAVEFORM_FRAME_TYPE_DESC;
    mwaveform.Poll();
    assert(mwaveform.GetRTTFullCount() == 1U);
    assert(s_awFrames[MWAVEFORM_FRAME_TYPE_META] == 0U && s_wSamples == 0U);

    s_nFailType = MWAVEFORM_FRAME_TYPE_META;
    mwaveform.Poll();
    assert(mwaveform.GetRTTFullCount() == 2U);
    assert(s_awFrames[MWAVEFORM_FRAME_TYPE_DESC] == 1U && s_wSamples == 0U);

#if MWAVEFORM_BATCH_ENABLE
    s_nFailType = MWAVEFORM_FRAME_TYPE_BATCH;
#else
    s_nFailType = 0;
#endif
    mwaveform.Poll();
    assert(mwaveform.GetRTTFullCount() == 3U);
    assert(s_awFrames[MWAVEFORM_FRAME_TYPE_META] == 1U && s_wSamples == 0U);
    mwaveform.Poll();
    assert(s_wSamples == 1U && s_hwFirstValue == 123U);
    assert(mwaveform.GetDropCount() == 0U);
}

/** @brief Check periodic reports and first partial flush across wrap. */
static void test_wrap(void)
{
    const uint32_t start = UINT32_MAX - 4U;
    s_wNow = start;
    start_stream();
    mwaveform.PushRaw(0U, 1);
    mwaveform.Step();
    mwaveform.Poll();
    assert(s_awFrames[MWAVEFORM_FRAME_TYPE_DESC] == 1U);
    assert(s_awFrames[MWAVEFORM_FRAME_TYPE_META] == 1U);
#if TIMED_PARTIAL
    assert(s_wSamples == 0U);
    s_wNow = start + MWAVEFORM_BATCH_FLUSH_MS - 1U;
    mwaveform.Poll();
    assert(s_wSamples == 0U);
    s_wNow++;
    mwaveform.Poll();
#endif
    assert(s_wSamples == 1U && s_hwFirstValue == 1U);
    for (unsigned i = 0U; i <= QUEUE_DEPTH; i++) {
        mwaveform.Step();
    }
    assert(mwaveform.GetDropCount() == 1U);
    s_wNow = start + 999U;
    mwaveform.Poll();
    assert(s_awFrames[MWAVEFORM_FRAME_TYPE_DESC] == 1U);
    assert(s_awFrames[MWAVEFORM_FRAME_TYPE_META] == 1U);
    assert(mwaveform.GetLastIntervalDrops() == 0U);
    s_wNow++;
    mwaveform.Poll();
    assert(s_awFrames[MWAVEFORM_FRAME_TYPE_DESC] == 2U);
    assert(s_awFrames[MWAVEFORM_FRAME_TYPE_META] == 2U);
    assert(mwaveform.GetLastIntervalDrops() == 1U);
    mwaveform.ClearDropCount();
    assert(mwaveform.GetLastIntervalDrops() == 0U);
    assert(mwaveform.GetDropCount() == 0U);
}

/** @brief A stop can drain the tail and restart resets divider phase. */
static void test_restart(void)
{
    start_stream();
    mwaveform.PushRaw(0U, 12);
    mwaveform.Step();
    mwaveform.Stop();
    mwaveform.Poll();
    assert(s_wSamples == 1U && s_hwFirstValue == 12U);
    mwaveform.SetDecimation(2U);
    mwaveform.Start();
    mwaveform.PushRaw(0U, 99);
    mwaveform.Step();
    mwaveform.Stop();
    s_wNow += 2000U;
    mwaveform.Start();
    mwaveform.PushRaw(0U, 22);
    mwaveform.Step();
    mwaveform.Poll();
    assert(s_wSamples == 1U);
    mwaveform.Step();
    mwaveform.Poll();
#if TIMED_PARTIAL
    assert(s_wSamples == 1U);
    s_wNow += MWAVEFORM_BATCH_FLUSH_MS;
    mwaveform.Poll();
#endif
    assert(s_wSamples == 2U && s_hwFirstValue == 22U);

    mwaveform.SetDecimation(1U);
    mwaveform.PushRaw(0U, 33);
    mwaveform.Step();
    mwaveform.Stop();
    mwaveform.Start();
    s_wNow += MWAVEFORM_BATCH_FLUSH_MS;
    mwaveform.Poll();
    assert(s_wSamples == 3U && s_hwFirstValue == 33U);
}

/** @brief A preempting ISR must see a busy slot until Send completes. */
static void test_drop_snapshot(void)
{
    start_stream();
    for (unsigned i = 0U; i < QUEUE_DEPTH; i++) {
        mwaveform.Step();
    }
    s_bStepDuringWrite = true;
    s_wNow += 1000U;
    mwaveform.Poll();
    assert(!s_bStepDuringWrite);
    assert(mwaveform.GetDropCount() == 1U);
    assert(mwaveform.GetLastIntervalDrops() == 0U);
    s_wNow += 1000U;
    mwaveform.Poll();
    assert(mwaveform.GetLastIntervalDrops() == 1U);
    s_wNow += 1000U;
    mwaveform.Poll();
    assert(mwaveform.GetLastIntervalDrops() == 0U);
    assert(mwaveform.GetDropCount() == 1U);
}

/** @brief Stress queue wrap, full frames and reserved FIFO sequence IDs. */
static void test_capacity(void)
{
    assert(mwaveform.Init(NULL) == MODUS_SUCCESS);
    uint8_t channels = 0U;
    while ((channels < MWAVEFORM_MAX_CHANNELS) &&
           (5U + 12U * (channels + 1U) < MWAVEFORM_RTT_BUFFER_SIZE)) {
        assert(mwaveform.AddChannel("test", 1.0f) == channels);
        channels++;
    }
    assert(mwaveform.AddChannel("overflow", 1.0f) == 0xFFU);
    mwaveform.Start();
    for (unsigned i = 0U; i < 2U * QUEUE_DEPTH + 260U; i++) {
        for (uint8_t ch = 0U; ch < channels; ch++) {
            mwaveform.PushRaw(ch, (int16_t)ch);
        }
        mwaveform.Step();
        mwaveform.Poll();
    }
    mwaveform.Stop();
    mwaveform.Poll();
    assert(s_wSamples == 2U * QUEUE_DEPTH + 260U);
    assert(mwaveform.GetDropCount() == 0U);
}

/** @brief Run both transport modes via the runner. @return Zero. */
int main(void)
{
    test_init();
    test_backpressure();
    test_wrap();
    test_restart();
    test_drop_snapshot();
    test_capacity();
    return 0;
}
