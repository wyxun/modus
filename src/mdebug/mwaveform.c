/**
 * @file    mwaveform.c
 * @brief   Single-producer waveform capture and foreground RTT output.
 * @author  MODUS contributors
 * @date    2026-12-31
 */
#include "mwaveform.h"
#include "mtime.h"
#include "segger_rtt/SEGGER_RTT.h"
#include <string.h>

#if MWAVEFORM_ENABLE

/* Optional compile-time binding; prepare bound values only on accepted samples.
 * The function runs synchronously in Step and must not block or call Step. */
#ifdef MWAVEFORM_PREPARE_SAMPLE
extern void MWAVEFORM_PREPARE_SAMPLE(void);
#endif

#define MASK_BYTES MWAVEFORM_MASK_BYTES
#define DESC_SIZE(n) (5U + 12U * (n))

_Static_assert(MWAVEFORM_MAX_CHANNELS > 0 &&
               MWAVEFORM_MAX_CHANNELS <= MWAVEFORM_PROTOCOL_MAX_CHANNELS,
               "MWAVEFORM_MAX_CHANNELS exceeds the protocol layout");
_Static_assert(MWAVEFORM_DECIMATION > 0 && MWAVEFORM_DECIMATION <= UINT8_MAX,
               "MWAVEFORM_DECIMATION must fit a nonzero byte");
_Static_assert(MWAVEFORM_RTT_CHANNEL > 0, "RTT channel 0 is the console");
_Static_assert(MWAVEFORM_RTT_BUFFER_SIZE > DESC_SIZE(1U),
               "Waveform RTT must fit a descriptor and one spare byte");
_Static_assert(MWAVEFORM_BATCH_DEPTH > 0 &&
               MWAVEFORM_BATCH_DEPTH <= UINT16_MAX,
               "MWAVEFORM_BATCH_DEPTH must fit the metadata field");

#if MWAVEFORM_BATCH_ENABLE
#   define QUEUE_DEPTH MWAVEFORM_BATCH_DEPTH
#   define BATCH_OVERHEAD 17U
_Static_assert(MWAVEFORM_BATCH_SIZE > 0 &&
               MWAVEFORM_BATCH_SIZE <= (UINT16_MAX - BATCH_OVERHEAD) /
               (MASK_BYTES + 2U * MWAVEFORM_MAX_CHANNELS),
               "Batch size exceeds the 16-bit frame length");
_Static_assert(MWAVEFORM_RTT_BUFFER_SIZE > BATCH_OVERHEAD + 3U,
               "Waveform RTT must fit a sample and one spare byte");
#else
#   define QUEUE_DEPTH MWAVEFORM_FIFO_DEPTH
_Static_assert(MWAVEFORM_FIFO_DEPTH > 0 &&
               MWAVEFORM_FIFO_DEPTH <= UINT16_MAX,
               "MWAVEFORM_FIFO_DEPTH must fit a queue index");
#endif

/*============================ TYPES =========================================*/

typedef struct {
#if MWAVEFORM_BATCH_ENABLE
    mwaveform_batch_sample_t atBatchSamples[MWAVEFORM_BATCH_DEPTH];
    uint8_t                 achBatchFrame[MWAVEFORM_BATCH_MAX_FRAME_SIZE];

    uint32_t                wSampleIndex;
    uint32_t                wLastBatchFlushMs;
#else
    uint8_t                 achBuf[MWAVEFORM_FIFO_DEPTH][MWAVEFORM_FRAME_SIZE];
    uint16_t                ahwBufLen[MWAVEFORM_FIFO_DEPTH];
#endif
    volatile uint32_t       wWCount;
    volatile uint32_t       wRCount;
    uint16_t                hwWriteSlot;
    uint16_t                hwReadSlot;
    volatile uint32_t       wDropCount;
    uint32_t                wDropBase;
    uint32_t                wLastDropCount;
    uint32_t                wLastIntervalDrops;
    uint32_t                wLastDescTick;
    uint32_t                wLastMetaTick;
    uint32_t                wLastDropTick;

    uint8_t                 achRTTBuffer[MWAVEFORM_RTT_BUFFER_SIZE]
                                __attribute__((aligned(4)));
    volatile uint32_t       wRTTFullCount;
    volatile uint32_t       wDefaultStepCount;

    mwaveform_ch_desc_t     atChannels[MWAVEFORM_MAX_CHANNELS];
    uint32_t                awChannelRateHz[MWAVEFORM_MAX_CHANNELS];
    uint8_t                 achChannelDiv[MWAVEFORM_MAX_CHANNELS];
    uint8_t                 achChannelCounters[MWAVEFORM_MAX_CHANNELS];
    void                    *apvVariables[MWAVEFORM_MAX_CHANNELS];
    uint8_t                 achVariableTypes[MWAVEFORM_MAX_CHANNELS];
    int16_t                 ahwSamples[MWAVEFORM_MAX_CHANNELS];
    uint8_t                 abMask[MASK_BYTES];
    uint8_t                 abEverMask[MASK_BYTES];

    const mwaveform_protocol_t *ptProtocol;

    uint8_t                 chCount;
    uint8_t                 chSeq;
    uint8_t                 chDecimCounter;
    uint8_t                 chDecimation;
    uint32_t                wSamplePeriodNs;
    uint32_t                wIsrPeriodNs;
    volatile bool           bIsRunning;
    bool                    bRequestDesc;
    bool                    bRequestMeta;
    volatile bool           bExternalDrive;
} mwaveform_cb_t;

/*============================ PRIVATE DATA ==================================*/
static mwaveform_cb_t s_tWave;

/*============================ PRIVATE HELPERS ===============================*/

static uint16_t mwaveform_pack_meta(uint8_t *pchBuffer, uint8_t chCount,
                                    uint32_t periodNs, uint16_t batchDepth)
{
    if (s_tWave.ptProtocol != NULL && s_tWave.ptProtocol->pack_meta != NULL) {
        return s_tWave.ptProtocol->pack_meta(pchBuffer, chCount,
                                             periodNs, batchDepth);
    }
    return default_waveform_protocol.pack_meta(pchBuffer, chCount,
                                               periodNs, batchDepth);
}

#if MWAVEFORM_BATCH_ENABLE
static uint16_t mwaveform_pack_batch(
    uint8_t *pchBuffer, const mwaveform_batch_sample_t *atSamples,
    uint8_t chCount, uint16_t ringDepth, uint16_t startOffset,
    uint16_t sampleCount, uint32_t startSampleIndex, uint32_t periodNs)
{
    if (s_tWave.ptProtocol != NULL && s_tWave.ptProtocol->pack_batch != NULL) {
        return s_tWave.ptProtocol->pack_batch(
            pchBuffer, atSamples, chCount, ringDepth, startOffset,
            sampleCount, startSampleIndex, periodNs);
    }
    return default_waveform_protocol.pack_batch(
        pchBuffer, atSamples, chCount, ringDepth, startOffset,
        sampleCount, startSampleIndex, periodNs);
}
#endif

/*============================ PUBLIC API ====================================*/

/**
 * @brief Configure a stopped transport before enabling the producer ISR.
 * @param ptProtocol Static callbacks or NULL to use the default protocol.
 * @return MODUS_EINVAL for missing methods, MODUS_EIO for an unavailable
 *         RTT channel, or MODUS_SUCCESS.
 */
static int mwaveform_Init(const mwaveform_protocol_t *ptProtocol)
{
    (void)memset(&s_tWave, 0, sizeof(s_tWave));
    if (ptProtocol == NULL) {
        ptProtocol = &default_waveform_protocol;
    }
    if (ptProtocol->pack_desc == NULL) {
        return MODUS_EINVAL;
    }
#if !MWAVEFORM_BATCH_ENABLE
    if (ptProtocol->pack_data == NULL) {
        return MODUS_EINVAL;
    }
#endif
    const int rc = SEGGER_RTT_ConfigUpBuffer(
        MWAVEFORM_RTT_CHANNEL, "Waveform", s_tWave.achRTTBuffer,
        MWAVEFORM_RTT_BUFFER_SIZE, SEGGER_RTT_MODE_NO_BLOCK_SKIP);
    if (rc != 0) {
        return MODUS_EIO;
    }

    s_tWave.chDecimation = MWAVEFORM_DECIMATION;
    s_tWave.wSamplePeriodNs = MWAVEFORM_DEFAULT_SAMPLE_PERIOD_NS;
    s_tWave.ptProtocol = ptProtocol;
    return MODUS_SUCCESS;
}

static uint8_t mwaveform_AddChannel(const char *pchName, float fScale)
{
    if ((s_tWave.ptProtocol == NULL) || (pchName == NULL) ||
        (s_tWave.chCount >= MWAVEFORM_MAX_CHANNELS) ||
        (DESC_SIZE(s_tWave.chCount + 1U) >= MWAVEFORM_RTT_BUFFER_SIZE)) {
        return 0xFFU;
    }

    uint8_t chID = s_tWave.chCount++;
    strncpy(s_tWave.atChannels[chID].achName, pchName, 7);
    s_tWave.atChannels[chID].achName[7] = '\0';
    s_tWave.atChannels[chID].fScale = fScale;

    return chID;
}

static uint8_t mwaveform_AddVariable(const char *pchName, float fScale,
                                     void *pvValue, uint8_t chType)
{
    if (pvValue == NULL ||
        (chType != MWAVEFORM_VAR_FLOAT && chType != MWAVEFORM_VAR_RAW)) {
        return 0xFF;
    }

    uint8_t chID = mwaveform_AddChannel(pchName, fScale);
    if (chID == 0xFF) return 0xFF;

    s_tWave.apvVariables[chID]   = pvValue;
    s_tWave.achVariableTypes[chID] = chType;
    s_tWave.abEverMask[chID / 8] |= (uint8_t)(1u << (chID % 8));
    return chID;
}

/**
 * @brief Begin or resume acquisition without discarding queued records.
 */
static void mwaveform_Start(void)
{
    if (s_tWave.ptProtocol == NULL) {
        return;
    }
    if (!s_tWave.bIsRunning) {
        const uint32_t now = mtime_NowMs();
        s_tWave.wLastDropTick = now;
#if MWAVEFORM_BATCH_ENABLE
        if (s_tWave.wWCount == s_tWave.wRCount) {
            s_tWave.wLastBatchFlushMs = now;
        }
#endif
        s_tWave.chDecimCounter = 0U;
        (void)memset(s_tWave.achChannelCounters, 0,
                     sizeof(s_tWave.achChannelCounters));
    }
    s_tWave.bRequestDesc = true;
    s_tWave.bRequestMeta = true;
    __atomic_signal_fence(__ATOMIC_RELEASE);
    s_tWave.bIsRunning = true;
}

/** @brief Stop the producer. Poll may still drain the queue. */
static void mwaveform_Stop(void)
{
    s_tWave.bIsRunning = false;
    __atomic_signal_fence(__ATOMIC_ACQUIRE);
    (void)memset(s_tWave.abMask, 0, MASK_BYTES);
}

static void mwaveform_Push(uint8_t chID, float fValue)
{
    if (chID >= s_tWave.chCount) return;
    s_tWave.ahwSamples[chID] = (int16_t)(fValue * s_tWave.atChannels[chID].fScale);
    s_tWave.abMask[chID / 8] |= (1u << (chID % 8));
    s_tWave.abEverMask[chID / 8] |= (uint8_t)(1u << (chID % 8));
}

static void mwaveform_PushRaw(uint8_t chID, int16_t hwValue)
{
    if (chID >= s_tWave.chCount) return;
    s_tWave.ahwSamples[chID] = hwValue;
    s_tWave.abMask[chID / 8] |= (1u << (chID % 8));
    s_tWave.abEverMask[chID / 8] |= (uint8_t)(1u << (chID % 8));
}

static uint32_t mwaveform_GetStreamRateHz(void)
{
    if (s_tWave.wSamplePeriodNs == 0u) return 0u;
    return 1000000000u / s_tWave.wSamplePeriodNs;
}

static void mwaveform_RecomputeChannelDividers(void)
{
    uint32_t wStreamRateHz = mwaveform_GetStreamRateHz();

    for (uint8_t i = 0; i < s_tWave.chCount; i++) {
        uint32_t wTargetHz = s_tWave.awChannelRateHz[i];
        if (wTargetHz == 0u || wStreamRateHz == 0u ||
            wTargetHz >= wStreamRateHz) {
            s_tWave.achChannelDiv[i]     = 1u;
            s_tWave.achChannelCounters[i] = 0u;
            continue;
        }

        uint32_t wDiv = (wStreamRateHz + wTargetHz / 2u) / wTargetHz;
        if (wDiv < 1u) wDiv = 1u;
        if (wDiv > 255u) wDiv = 255u;
        s_tWave.achChannelDiv[i]     = (uint8_t)wDiv;
        s_tWave.achChannelCounters[i] = 0u;
    }
}

static void mwaveform_BuildSampleMask(uint8_t *pchSampleMask)
{
    for (uint8_t i = 0; i < s_tWave.chCount; i++) {
        uint8_t chMask = s_tWave.abMask[i / 8];
        if ((chMask & (1u << (i % 8))) == 0u &&
            s_tWave.apvVariables[i] == NULL) {
            continue;
        }

        uint8_t chDiv = s_tWave.achChannelDiv[i];
        if (chDiv <= 1u) {
            pchSampleMask[i / 8] |= (1u << (i % 8));
            continue;
        }

        s_tWave.achChannelCounters[i]++;
        if (s_tWave.achChannelCounters[i] >= chDiv) {
            s_tWave.achChannelCounters[i] = 0u;
            pchSampleMask[i / 8] |= (1u << (i % 8));
        }
    }
}

static void mwaveform_UpdateBoundSamples(const uint8_t *pchSampleMask)
{
    for (uint8_t i = 0; i < s_tWave.chCount; i++) {
        if ((pchSampleMask[i / 8] & (1u << (i % 8))) == 0u) continue;
        if (s_tWave.abMask[i / 8] & (1u << (i % 8))) continue;
        if (s_tWave.apvVariables[i] == NULL) continue;

        if (s_tWave.achVariableTypes[i] == MWAVEFORM_VAR_FLOAT) {
            float fValue = *(volatile float *)s_tWave.apvVariables[i];
            s_tWave.ahwSamples[i] =
                (int16_t)(fValue * s_tWave.atChannels[i].fScale);
        } else if (s_tWave.achVariableTypes[i] == MWAVEFORM_VAR_RAW) {
            s_tWave.ahwSamples[i] =
                *(volatile int16_t *)s_tWave.apvVariables[i];
        }
    }
}

/**
 * @brief Advance a physical slot independently of 32-bit count rollover.
 * @param slot Queue position before advancing.
 * @param count Number of samples, at most one full ring.
 * @return Wrapped slot, including for non-power-of-two queue depths.
 */
static inline uint16_t mwaveform_Advance(uint16_t slot, uint16_t count)
{
    const uint32_t next = (uint32_t)slot + count;
    return (uint16_t)(next < QUEUE_DEPTH ? next : next - QUEUE_DEPTH);
}

/**
 * @brief Publish one accepted sample from the single producer ISR.
 * @note The ISR and Poll run on one core. Compiler fences order the
 *       slot contents around naturally aligned volatile counter accesses.
 */
static void mwaveform_Step(void)
{
    if (!s_tWave.bIsRunning) {
        (void)memset(s_tWave.abMask, 0, MASK_BYTES);
        return;
    }
    __atomic_signal_fence(__ATOMIC_ACQUIRE);
    if (s_tWave.chCount == 0U) {
        return;
    }
    if (s_tWave.chDecimation > 1U) {
        s_tWave.chDecimCounter++;
        if (s_tWave.chDecimCounter < s_tWave.chDecimation) {
            return;
        }
        s_tWave.chDecimCounter = 0U;
    }

    uint8_t abSampleMask[MASK_BYTES] = {0};
    mwaveform_BuildSampleMask(abSampleMask);
    const uint32_t written = s_tWave.wWCount;
    if (written - s_tWave.wRCount >= QUEUE_DEPTH) {
        s_tWave.wDropCount++;
#if MWAVEFORM_BATCH_ENABLE
        s_tWave.wSampleIndex++;
#endif
        return;
    }
    __atomic_signal_fence(__ATOMIC_ACQUIRE);
#ifdef MWAVEFORM_PREPARE_SAMPLE
    MWAVEFORM_PREPARE_SAMPLE();
#endif
    mwaveform_UpdateBoundSamples(abSampleMask);

    const uint16_t slot = s_tWave.hwWriteSlot;
#if MWAVEFORM_BATCH_ENABLE
    mwaveform_batch_sample_t *sample = &s_tWave.atBatchSamples[slot];
    sample->wSampleIndex = s_tWave.wSampleIndex;
    s_tWave.wSampleIndex++;
    (void)memcpy(sample->abMask, abSampleMask, MASK_BYTES);
    (void)memcpy(sample->ahwSamples, s_tWave.ahwSamples,
                 sizeof(s_tWave.ahwSamples[0]) * s_tWave.chCount);
#else
    /* The consecutive IDs FC..FF are all reserved. */
    s_tWave.ahwBufLen[slot] = s_tWave.ptProtocol->pack_data(
        s_tWave.achBuf[slot], s_tWave.ahwSamples, abSampleMask,
        s_tWave.chCount, s_tWave.chSeq);
    s_tWave.chSeq++;
    if (s_tWave.chSeq >= MWAVEFORM_FRAME_TYPE_BATCH) {
        s_tWave.chSeq = 0U;
    }
#endif
    s_tWave.hwWriteSlot = mwaveform_Advance(slot, 1U);
    __atomic_signal_fence(__ATOMIC_RELEASE);
    s_tWave.wWCount = written + 1U;
    for (uint8_t i = 0U; i < MASK_BYTES; i++) {
        s_tWave.abMask[i] &= (uint8_t)~abSampleMask[i];
    }
}

/**
 * @brief Write one complete frame without advancing a congested queue.
 * @param data Encoded frame.
 * @param size Length reported by the packer.
 * @param capacity Size of the supplied packing buffer.
 * @return True for a complete write or an intentionally empty frame.
 */
static bool mwaveform_Send(const uint8_t *data, uint16_t size,
                           size_t capacity)
{
    if (size == 0U) {
        return true;
    }
    if ((size > capacity) ||
        (SEGGER_RTT_Write(MWAVEFORM_RTT_CHANNEL, data, size) != size)) {
        s_tWave.wRTTFullCount++;
        return false;
    }
    return true;
}

/** @brief Send the current channel descriptor. @return True on success. */
static bool send_descriptor_frame(void)
{
    uint8_t data[DESC_SIZE(MWAVEFORM_MAX_CHANNELS)] = {0};
    const uint16_t size = s_tWave.ptProtocol->pack_desc(
        data, s_tWave.atChannels, s_tWave.chCount);
    return mwaveform_Send(data, size, sizeof(data));
}

/** @brief Send the stream timing information. @return True on success. */
static bool send_metadata_frame(void)
{
    uint8_t data[32] = {0};
    const uint16_t size = mwaveform_pack_meta(
        data, s_tWave.chCount, s_tWave.wSamplePeriodNs,
        (uint16_t)MWAVEFORM_BATCH_DEPTH);
    return mwaveform_Send(data, size, sizeof(data));
}

/**
 * @brief Send at most the samples already published when Poll began.
 * @note Only the foreground consumer may call this function.
 */
static void mwaveform_Poll(void)
{
    if (s_tWave.ptProtocol == NULL) {
        return;
    }
    const uint32_t now = mtime_NowMs();
    if (now - s_tWave.wLastDropTick >= 1000U) {
        const uint32_t drops = s_tWave.wDropCount;
        s_tWave.wLastDropTick = now;
        s_tWave.wLastIntervalDrops = drops - s_tWave.wLastDropCount;
        s_tWave.wLastDropCount = drops;
    }

    uint32_t readCount = s_tWave.wRCount;
    uint32_t pending = s_tWave.wWCount - readCount;
    __atomic_signal_fence(__ATOMIC_ACQUIRE);
    const bool running = s_tWave.bIsRunning;
    if (!running && (pending == 0U)) {
        return;
    }

    /* Keep headers ahead of data. Retry on the next Poll after a miss. */
    if (s_tWave.bRequestDesc ||
        (running && (now - s_tWave.wLastDescTick >= 1000U))) {
        s_tWave.bRequestDesc = !send_descriptor_frame();
        if (s_tWave.bRequestDesc) {
            return;
        }
        s_tWave.wLastDescTick = now;
    }
    if (s_tWave.bRequestMeta ||
        (running && (now - s_tWave.wLastMetaTick >= 1000U))) {
        s_tWave.bRequestMeta = !send_metadata_frame();
        if (s_tWave.bRequestMeta) {
            return;
        }
        s_tWave.wLastMetaTick = now;
    }

    if ((pending == 0U) || (s_tWave.chCount == 0U)) {
        return;
    }
#if MWAVEFORM_BATCH_ENABLE
    /* RTT keeps one byte empty. Bound the batch by the dense sample size,
     * even if the actual samples are sparse. */
    const uint32_t stride = (s_tWave.chCount + 7U) / 8U +
                            2U * s_tWave.chCount;
    uint32_t limit = (MWAVEFORM_RTT_BUFFER_SIZE - 1U - BATCH_OVERHEAD) /
                     stride;
    if (limit > MWAVEFORM_BATCH_SIZE) {
        limit = MWAVEFORM_BATCH_SIZE;
    }
    if (limit > QUEUE_DEPTH) {
        limit = QUEUE_DEPTH;
    }
    if (limit == 0U) {
        return;
    }
#endif
    while (pending != 0U) {
        const uint16_t slot = s_tWave.hwReadSlot;
#if MWAVEFORM_BATCH_ENABLE
#   if MWAVEFORM_BATCH_FLUSH_MS > 0
        if (running && (pending < limit) &&
            (now - s_tWave.wLastBatchFlushMs < MWAVEFORM_BATCH_FLUSH_MS)) {
            break;
        }
#   endif
        const uint16_t count = (uint16_t)(pending < limit ? pending : limit);
        const uint16_t size = mwaveform_pack_batch(
            s_tWave.achBatchFrame, s_tWave.atBatchSamples, s_tWave.chCount,
            QUEUE_DEPTH, slot, count,
            s_tWave.atBatchSamples[slot].wSampleIndex, s_tWave.wSamplePeriodNs);
        if (!mwaveform_Send(s_tWave.achBatchFrame, size,
                            sizeof(s_tWave.achBatchFrame))) {
            break;
        }
        s_tWave.wLastBatchFlushMs = now;
#else
        const uint16_t count = 1U;
        if (!mwaveform_Send(s_tWave.achBuf[slot], s_tWave.ahwBufLen[slot],
                            sizeof(s_tWave.achBuf[slot]))) {
            break;
        }
#endif
        pending -= count;
        readCount += count;
        s_tWave.hwReadSlot = mwaveform_Advance(slot, count);
        __atomic_signal_fence(__ATOMIC_RELEASE);
        s_tWave.wRCount = readCount;
    }
}

static void mwaveform_SetRate(uint32_t wDecimation)
{
    if (wDecimation == 0) {
        s_tWave.bExternalDrive = true;
    } else {
        s_tWave.bExternalDrive = false;
        s_tWave.chDecimation   = (wDecimation > 255u) ? 255u :
                                 (uint8_t)wDecimation;
        s_tWave.chDecimCounter = 0;
    }
}

static void mwaveform_SetDecimation(uint8_t decimation)
{
    if (decimation == 0u) decimation = 1u;
    s_tWave.chDecimation    = decimation;
    s_tWave.chDecimCounter  = 0u;
}

static uint32_t mwaveform_SetStreamRate(uint32_t isrPeriodNs,
                                        uint32_t targetHz)
{
    if (isrPeriodNs == 0u) return 0u;

    uint32_t wIsrHz = 1000000000u / isrPeriodNs;
    uint32_t wDecimation = 1u;

    if (targetHz > 0u && targetHz < wIsrHz) {
        wDecimation = (wIsrHz + targetHz / 2u) / targetHz;
        if (wDecimation < 1u) wDecimation = 1u;
        if (wDecimation > 255u) wDecimation = 255u;
    }

    s_tWave.chDecimation   = (uint8_t)wDecimation;
    s_tWave.chDecimCounter = 0u;
    s_tWave.wIsrPeriodNs   = isrPeriodNs;
    s_tWave.wSamplePeriodNs = isrPeriodNs * wDecimation;
    s_tWave.bRequestMeta    = true;
    mwaveform_RecomputeChannelDividers();

    return mwaveform_GetStreamRateHz();
}

static uint32_t mwaveform_SetChannelRate(uint8_t chID, uint32_t hz)
{
    if (chID >= s_tWave.chCount) return 0u;

    s_tWave.awChannelRateHz[chID] = hz;
    mwaveform_RecomputeChannelDividers();

    uint32_t wStreamRateHz = mwaveform_GetStreamRateHz();
    if (hz == 0u) return wStreamRateHz;
    if (wStreamRateHz == 0u) return hz;
    return wStreamRateHz / s_tWave.achChannelDiv[chID];
}

static void mwaveform_SetSamplePeriodNs(uint32_t periodNs)
{
    if (periodNs == 0u) return;
    if (s_tWave.wSamplePeriodNs != periodNs) {
        s_tWave.wSamplePeriodNs = periodNs;
        s_tWave.bRequestMeta     = true;
        mwaveform_RecomputeChannelDividers();
    }
}

static uint32_t mwaveform_GetDropCount(void)
{
    return s_tWave.wDropCount - s_tWave.wDropBase;
}

static uint32_t mwaveform_GetLastIntervalDrops(void)
{
    return s_tWave.wLastIntervalDrops;
}

static void mwaveform_ClearDropCount(void)
{
    /* Only the producer updates wDropCount, even during a reset. */
    const uint32_t drops = s_tWave.wDropCount;
    s_tWave.wDropBase = drops;
    s_tWave.wLastDropCount = drops;
    s_tWave.wLastDropTick = mtime_NowMs();
    s_tWave.wLastIntervalDrops = 0U;
    s_tWave.wRTTFullCount = 0U;
}

uint32_t mwaveform_GetRTTFullCount(void)
{
    return s_tWave.wRTTFullCount;
}

const mwaveform_api_t mwaveform = {
    .Init           = mwaveform_Init,
    .AddChannel     = mwaveform_AddChannel,
    .AddVariable    = mwaveform_AddVariable,
    .Start          = mwaveform_Start,
    .Stop           = mwaveform_Stop,
    .Push           = mwaveform_Push,
    .PushRaw        = mwaveform_PushRaw,
    .Step           = mwaveform_Step,
    .Poll           = mwaveform_Poll,
    .SetRate        = mwaveform_SetRate,
    .SetDecimation  = mwaveform_SetDecimation,
    .SetStreamRate  = mwaveform_SetStreamRate,
    .SetChannelRate = mwaveform_SetChannelRate,
    .SetSamplePeriodNs = mwaveform_SetSamplePeriodNs,
    .GetDropCount   = mwaveform_GetDropCount,
    .GetLastIntervalDrops = mwaveform_GetLastIntervalDrops,
    .GetRTTFullCount = mwaveform_GetRTTFullCount,
    .ClearDropCount = mwaveform_ClearDropCount,
};

/* PE needs a strong definition for calls from the dispatcher. */
#if !defined(_WIN32)
__attribute__((weak))
#endif
void mwaveform_Default_Step_Callback(void) {
    s_tWave.wDefaultStepCount++;
    if (!s_tWave.bExternalDrive) {
        mwaveform.Step();
    }
}

#else /* MWAVEFORM_ENABLE == 0 */

static int      dummy_Init(const mwaveform_protocol_t *ptProtocol)
{ (void)ptProtocol; return 0; }
static uint8_t  dummy_AddChannel(const char *pchName, float fScale)
{ (void)pchName; (void)fScale; return 0; }
static uint8_t  dummy_AddVariable(const char *pchName, float fScale,
                                  void *pvValue, uint8_t chType)
{ (void)pchName; (void)fScale; (void)pvValue; (void)chType; return 0xFF; }
static void     dummy_void(void) {}
static void     dummy_Push(uint8_t chID, float fValue)
{ (void)chID; (void)fValue; }
static void     dummy_PushRaw(uint8_t chID, int16_t hwValue)
{ (void)chID; (void)hwValue; }
static void     dummy_SetRate(uint32_t wDecimation)
{ (void)wDecimation; }
static void     dummy_SetDecimation(uint8_t decimation)
{ (void)decimation; }
static uint32_t dummy_SetStreamRate(uint32_t isrPeriodNs, uint32_t targetHz)
{ (void)isrPeriodNs; (void)targetHz; return 0; }
static uint32_t dummy_SetChannelRate(uint8_t chID, uint32_t hz)
{ (void)chID; (void)hz; return 0; }
static void     dummy_SetSamplePeriodNs(uint32_t periodNs)
{ (void)periodNs; }
static uint32_t dummy_GetDropCount(void) { return 0; }
static uint32_t dummy_GetLastIntervalDrops(void) { return 0; }
static uint32_t dummy_GetRTTFullCount(void) { return 0; }

const mwaveform_api_t mwaveform = {
    .Init           = dummy_Init,
    .AddChannel     = dummy_AddChannel,
    .AddVariable    = dummy_AddVariable,
    .Start          = dummy_void,
    .Stop           = dummy_void,
    .Push           = dummy_Push,
    .PushRaw        = dummy_PushRaw,
    .Step           = dummy_void,
    .Poll           = dummy_void,
    .SetRate        = dummy_SetRate,
    .SetDecimation  = dummy_SetDecimation,
    .SetStreamRate  = dummy_SetStreamRate,
    .SetChannelRate = dummy_SetChannelRate,
    .SetSamplePeriodNs = dummy_SetSamplePeriodNs,
    .GetDropCount   = dummy_GetDropCount,
    .GetLastIntervalDrops = dummy_GetLastIntervalDrops,
    .GetRTTFullCount = dummy_GetRTTFullCount,
    .ClearDropCount = dummy_void,
};

#if !defined(_WIN32)
__attribute__((weak))
#endif
void mwaveform_Default_Step_Callback(void) {}

#endif /* MWAVEFORM_ENABLE */
