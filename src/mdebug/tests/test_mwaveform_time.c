/**
 * @file    test_mwaveform_time.c
 * @brief   Verify polling periods across the millisecond counter wrap.
 * @author  MODUS contributors
 * @date    2026-12-31
 */
#include "mdebug/mwaveform.h"
#include "mdebug/segger_rtt/SEGGER_RTT.h"
#include "mtime.h"
#include <assert.h>
#include <stddef.h>

static uint32_t s_wNow;
static unsigned s_awFrames[256];

/** @brief Supply controlled time. @return Milliseconds modulo 2^32. */
uint32_t mtime_NowMs(void)
{
    return s_wNow;
}

/**
 * @brief Check the RTT channel requested by the waveform driver.
 * @param channel Channel number.
 * @param name Channel name.
 * @param buffer RTT buffer.
 * @param size Buffer size.
 * @param flags Transport mode.
 * @return Success.
 */
int SEGGER_RTT_ConfigUpBuffer(unsigned channel, const char *name,
                              void *buffer, unsigned size, unsigned flags)
{
    assert(channel == MWAVEFORM_RTT_CHANNEL);
    assert(name != NULL && buffer != NULL);
    assert(size == MWAVEFORM_RTT_BUFFER_SIZE);
    assert(flags == SEGGER_RTT_MODE_NO_BLOCK_SKIP);
    return 0;
}

/**
 * @brief Count complete frames by protocol type.
 * @param channel Channel number.
 * @param buffer Frame bytes.
 * @param size Frame size.
 * @return Number of bytes accepted.
 */
unsigned SEGGER_RTT_Write(unsigned channel, const void *buffer,
                          unsigned size)
{
    const uint8_t *frame = buffer;
    assert(channel == MWAVEFORM_RTT_CHANNEL);
    assert(size >= 3U && frame[0] == 0xAAU && frame[1] == 0x55U);
    s_awFrames[frame[2]]++;
    return size;
}

/**
 * @brief Check the batch interval and the one-second reporting period.
 * @return Zero on success.
 */
int main(void)
{
    const uint32_t start = UINT32_MAX - 4U;
    s_wNow = start;
    assert(mwaveform.Init(NULL) == MODUS_SUCCESS);
    assert(mwaveform.AddChannel("sample", 1.0f) == 0U);
    mwaveform.Start();
    mwaveform.PushRaw(0U, 1);
    mwaveform.Step();
    mwaveform.Poll();
    assert(s_awFrames[MWAVEFORM_FRAME_TYPE_DESC] == 1U);
    assert(s_awFrames[MWAVEFORM_FRAME_TYPE_META] == 1U);
#if MWAVEFORM_BATCH_ENABLE
    const unsigned capacity = MWAVEFORM_BATCH_DEPTH;
    assert(s_awFrames[MWAVEFORM_FRAME_TYPE_BATCH] == 1U);

    mwaveform.PushRaw(0U, 2);
    mwaveform.Step();
    s_wNow = start + MWAVEFORM_BATCH_FLUSH_MS - 1U;
    mwaveform.Poll();
    assert(s_awFrames[MWAVEFORM_FRAME_TYPE_BATCH] == 1U);
    s_wNow++;
    mwaveform.Poll();
    assert(s_awFrames[MWAVEFORM_FRAME_TYPE_BATCH] == 2U);
#else
    const unsigned capacity = MWAVEFORM_FIFO_DEPTH;
    assert(s_awFrames[0U] == 1U);
    s_wNow = start + 5U;
    mwaveform.PushRaw(0U, 2);
    mwaveform.Step();
    mwaveform.Poll();
    assert(s_awFrames[1U] == 1U);
#endif

    for (unsigned i = 0U; i <= capacity; i++) {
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
    return 0;
}
