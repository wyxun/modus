/**
 * @file    sim.c
 * @brief   In-memory Modus bootloader checks. No serial or device access.
 * @author  Codex
 * @date    2026-12-31
 */
#include "core/blm.h"
#include "port/blm_port.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#if BLM_ENABLE_BOARD_UPDATE || defined(NDEBUG)
#error "Run this simulation with hardware updates off and assertions on"
#endif

MODUS_DECLARE_OBJECT(blm, Blm, .wId = BLM_OBJECT_ID);

static uint8_t s_flash[BLM_APP_MAX_SIZE];
static uint8_t s_frame[YMODEM_FRAME_SIZE];
static const uint8_t *s_rx;
static uint32_t s_left;
static uint8_t s_tx[8];
static size_t s_sent;
static uint64_t s_now = UINT32_MAX - 500000ULL;
static bool s_locked = true;
static unsigned s_erase;
static unsigned s_write;
static unsigned s_jump;
static const char *s_case;

/** @brief Deterministic 1 MHz raw clock starting close to wraparound. */
uint64_t blm_sim_ticks(void)
{
    return s_now;
}

/** @brief Select one scenario per process so startup is tested each time. */
static bool scenario(const char *name)
{
    return strcmp(s_case, name) == 0;
}

int blm_port_IsUpgradeButtonPressed(void)
{
    return scenario("button") ? 1 : 0;
}

mdi_status_t blm_port_UartSend(const uint8_t *data, uint32_t len,
                               uint32_t *count)
{
    assert(s_locked);
    assert(len <= sizeof(s_tx) - s_sent);
    *count = scenario("tx") ? 0U : len;
    memcpy(&s_tx[s_sent], data, *count);
    s_sent += *count;
    return MDI_OK;
}

mdi_status_t blm_port_UartRecv(uint8_t *data, uint32_t len, uint32_t *count)
{
    assert(s_locked);
    *count = 0U;
    if (s_left > 0U && len > 0U) {
        /* Exercise both bulk reads and one-byte fragments. */
        uint32_t available = (s_left < len) ? s_left : len;
        *count = scenario("button") ? available : 1U;
        memcpy(data, s_rx, *count);
        s_rx += *count;
        s_left -= *count;
    }
    return MDI_OK;
}

uint32_t blm_port_UartAvailable(void)
{
    return s_left;
}

bool blm_port_UartBusy(void)
{
    return false;
}

int blm_port_FlashUnlock(void)
{
    assert(s_locked);
    s_locked = false;
    return scenario("unlock") ? -1 : 0;
}

int blm_port_FlashLock(void)
{
    s_locked = true;
    return scenario("lock") ? -1 : 0;
}

int blm_port_FlashErase(uint32_t addr, uint32_t len)
{
    assert(!s_locked && addr == BLM_APP_ADDR && blm_port_InApp(addr, len));
    ++s_erase;
    memset(s_flash, 0xFF, len);
    return scenario("erase") ? -1 : 0;
}

int blm_port_FlashWrite(uint32_t addr, const uint8_t *data, uint32_t len)
{
    assert(!s_locked && blm_port_InApp(addr, len) && (addr % 8U == 0U));
    uint8_t *dst = &s_flash[addr - BLM_APP_ADDR];
    if (addr == BLM_APP_ADDR) {
        assert(tBlm.tState == BLM_TRAILER);
    }
    ++s_write;
    memcpy(dst, data, len);
    if (scenario("corrupt")) {
        dst[0] ^= 1U;
    }
    return scenario("short") ? (int)len - 1 : (int)len;
}

int blm_port_FlashRead(uint32_t addr, uint8_t *data, uint32_t len)
{
    assert(s_locked && blm_port_InApp(addr, len));
    memcpy(data, &s_flash[addr - BLM_APP_ADDR], len);
    return (int)len;
}

int blm_port_JumpToApp(uint32_t addr)
{
    assert(s_locked && addr == BLM_APP_ADDR);
    ++s_jump;
    return 0;
}

/** @brief Feed a fragment and check all responses in order. */
static void feed(const uint8_t *buf, uint32_t len, const char *reply)
{
    s_rx = buf;
    s_left = len;
    s_sent = 0U;
    for (uint32_t i = 0U; i <= len; ++i) {
        modus_Run();
        assert(s_locked);
    }
    assert(s_left == 0U);
    assert(s_sent == strlen(reply));
    assert(memcmp(s_tx, reply, s_sent) == 0);
}

/** @brief Construct the fixed-length frame including both CRC bytes. */
static void packet(uint8_t seq, const uint8_t *payload)
{
    s_frame[0] = YMODEM_SOH;
    s_frame[1] = seq;
    s_frame[2] = (uint8_t)~seq;
    memcpy(&s_frame[3], payload, YMODEM_DATA_SIZE);
    uint16_t crc = blm_protocol_Crc16(payload, YMODEM_DATA_SIZE);
    s_frame[131] = (uint8_t)(crc >> 8);
    s_frame[132] = (uint8_t)crc;
}

/** @brief Populate an unaligned little-endian image vector table. */
static void store32(uint8_t *data, uint32_t word)
{
    for (uint32_t i = 0U; i < 4U; ++i) {
        data[i] = (uint8_t)(word >> (8U * i));
    }
}

#define ACK "\x06"
#define NAK "\x15"
#define CANCEL "\x18\x18"

/** @brief Exercise bounds independent of the backing byte array. */
static void check_limits(void)
{
    assert(!blm_port_InApp(BLM_APP_ADDR - 1U, 1U));
    assert(!blm_port_InApp(BLM_APP_ADDR, 0U));
    assert(!blm_port_InApp(BLM_APP_END - 1U, 2U));
    assert(!blm_port_InApp(BLM_APP_END, 1U));
    assert(!blm_port_InApp(BLM_APP_ADDR, UINT32_MAX));
    assert(!blm_port_InApp(UINT32_MAX, 2U));
    assert(blm_port_InApp(BLM_APP_ADDR, BLM_APP_MAX_SIZE));
    assert(blm_protocol_Crc16((const uint8_t *)"123456789", 9U)
           == 0x31C3U);
    uint8_t meta[128] = "app\0004294967436";
    assert(blm_protocol_FileSize(meta) == 0U);
    memcpy(meta, "app\000140x", 9U);
    assert(blm_protocol_FileSize(meta) == 0U);
    memset(meta, '9', sizeof(meta));
    assert(blm_protocol_FileSize(meta) == 0U);
    meta[126] = 0U;
    assert(blm_protocol_FileSize(meta) == 0U);
}

/** @brief Inject transfer, control and storage faults at the active stage. */
static void transfer(void)
{
    uint8_t meta[128] = "app.bin";
    uint8_t data[128] = {0U};
    uint8_t empty[128] = {0U};
    const uint8_t eot = YMODEM_EOT;
    const uint8_t cancel[2] = {YMODEM_CAN, YMODEM_CAN};
    uint32_t size = scenario("full") ? BLM_APP_MAX_SIZE : 141U;
    if (scenario("large")) {
        size = BLM_APP_MAX_SIZE + 1U;
    }
    int digits = snprintf((char *)&meta[8], 120U, "%lu 0",
                          (unsigned long)size);
    assert(digits > 0 && digits < 120);
    packet(0U, meta);

    if (scenario("large")) {
        feed(s_frame, sizeof(s_frame), CANCEL);
        assert(s_erase == 0U);
        return;
    }
    if (scenario("retry")) {
        feed(s_frame, 132U, "");
        s_now += MTIME_MS(BLM_PACKET_TIMEOUT_MS);
        feed(NULL, 0U, "C");
        s_frame[132] ^= 1U;
        /* Even a valid one-byte checksum must not bypass the CRC. */
        s_frame[131] = 0U;
        for (uint32_t i = 0U; i < YMODEM_DATA_SIZE; ++i) {
            s_frame[131] = (uint8_t)(s_frame[131] + meta[i]);
        }
        feed(s_frame, sizeof(s_frame), NAK);
        packet(1U, meta);
        feed(s_frame, sizeof(s_frame), NAK);
        packet(0U, meta);
        s_frame[2] ^= 1U;
        feed(s_frame, sizeof(s_frame), NAK);
        packet(0U, meta);
        assert(s_erase == 0U);

        s_now += MTIME_MS(BLM_PACKET_TIMEOUT_MS - 1U);
        feed(s_frame, 1U, "");
        s_now += MTIME_MS(15U);
        feed(&s_frame[1], sizeof(s_frame) - 1U, ACK "C");
        s_now += MTIME_MS(BLM_PACKET_TIMEOUT_MS);
        feed(NULL, 0U, "C");
    } else {
        feed(s_frame, sizeof(s_frame), ACK "C");
    }
    assert(tBlm.tState == BLM_DATA && s_erase == 0U);
    if (scenario("retry")) {
        feed(s_frame, sizeof(s_frame), ACK "C");
        ++meta[0];
        packet(0U, meta);
        feed(s_frame, sizeof(s_frame), NAK);
        assert(s_erase == 0U && s_write == 0U);
    }
    if (scenario("timeout")) {
        feed(cancel, 1U, "");
        for (unsigned i = 1U; i <= BLM_MAX_RETRY; ++i) {
            s_now += MTIME_MS(BLM_PACKET_TIMEOUT_MS);
            const char *retry = (i == 1U) ? NAK : "C";
            feed(NULL, 0U, (i == BLM_MAX_RETRY) ? CANCEL : retry);
        }
        return;
    }
    store32(data, scenario("stack") ? BLM_RAM_END + 8U : BLM_RAM_END);
    store32(&data[4], BLM_APP_ADDR + (scenario("thumb") ? 8U : 9U));
    if (scenario("range")) {
        store32(&data[4], BLM_APP_ADDR + 141U);
    }
    packet(1U, data);
    if (scenario("stack") || scenario("thumb") || scenario("range") ||
        scenario("erase") || scenario("short") || scenario("corrupt") ||
        scenario("unlock") || scenario("lock")) {
        feed(s_frame, sizeof(s_frame), CANCEL);
        assert(s_flash[0] == 0xFFU);
        if (scenario("stack") || scenario("thumb") || scenario("range")) {
            assert(s_erase == 0U && s_write == 0U);
        }
        return;
    }
    feed(s_frame, sizeof(s_frame), ACK);
    assert(s_erase == 1U && s_flash[0] == 0xFFU);
    assert(memcmp(&s_flash[8], &data[8], 120U) == 0);
    if (scenario("retry")) {
        feed(s_frame, sizeof(s_frame), ACK);
        data[20] ^= 1U;
        packet(1U, data);
        feed(s_frame, sizeof(s_frame), NAK);
        packet(0U, meta);
        feed(s_frame, sizeof(s_frame), NAK);
        assert(s_write == 1U && s_erase == 1U && tBlm.wReceived == 128U);
    }
    if (scenario("cancel")) {
        feed(cancel, sizeof(cancel), "");
        return;
    }
    if (scenario("early")) {
        feed(&eot, 1U, CANCEL);
        return;
    }
    for (uint32_t i = 1U; i * 128U < size; ++i) {
        memset(data, (int)(i & 0xFFU), sizeof(data));
        packet((uint8_t)(i + 1U), data);
        feed(s_frame, sizeof(s_frame), ACK);
        uint32_t remaining = size - i * 128U;
        uint32_t bytes = (remaining < 128U) ? remaining : 128U;
        assert(memcmp(&s_flash[i * 128U], data, bytes) == 0);
        if (i >= 254U && i <= 256U) {
            /* Data sequence 0 after 255 must not be taken for a header. */
            feed(s_frame, sizeof(s_frame), ACK);
            assert(s_write == i + 1U && s_erase == 1U);
        }
    }
    assert(tBlm.wReceived == size && s_flash[0] == 0xFFU);
    if (size < sizeof(s_flash)) {
        assert(s_flash[size] == 0xFFU);
    }
    if (scenario("retry")) {
        /* A burst of control bytes must not monopolize the scheduler. */
        const uint8_t burst[2] = {YMODEM_EOT, YMODEM_EOT};
        s_rx = burst;
        s_left = 2U;
        s_sent = 0U;
        modus_Run();
        assert(s_left == 1U && s_sent == 1U && s_tx[0] == YMODEM_NAK);
        modus_Run();
        assert(s_left == 0U && s_sent == 3U);
        assert(memcmp(s_tx, NAK ACK "C", 3U) == 0);
    } else {
        feed(&eot, 1U, NAK);
        feed(&eot, 1U, ACK "C");
    }
    assert(s_flash[0] == 0xFFU);
    if (scenario("retry")) {
        s_now += MTIME_MS(BLM_PACKET_TIMEOUT_MS);
        feed(NULL, 0U, "C");
        feed(&eot, 1U, ACK "C");
    }
    if (scenario("trailer")) {
        packet(0U, meta);
        feed(s_frame, sizeof(s_frame), CANCEL);
        return;
    }
    packet(0U, empty);
    feed(s_frame, sizeof(s_frame), ACK);
    assert(s_jump == 0U && s_flash[0] == (uint8_t)BLM_RAM_END);
    if (scenario("tamper")) {
        store32(&s_flash[4], BLM_APP_ADDR + 13U);
        s_now += MTIME_MS(100U);
        feed(NULL, 0U, "");
        assert(tBlm.tState == BLM_ERROR && s_jump == 0U);
        return;
    }
    s_now += MTIME_MS(100U);
    feed(NULL, 0U, "");
    assert(tBlm.tState == BLM_COMPLETE && s_jump == 1U);
}

/** @brief Run the same receiver through the real Modus scheduler. */
int main(int argc, char **argv)
{
    assert(argc == 2);
    s_case = argv[1];
    check_limits();
    memset(s_flash, 0xFF, sizeof(s_flash));
    if (scenario("boot") || scenario("button")) {
        store32(s_flash, BLM_RAM_END);
        store32(&s_flash[4], BLM_APP_ADDR + 9U);
    }

    modus_t app = {0};
    assert(mtime_Init(1000000U));
    assert(modus_Init(&app) == MODUS_SUCCESS);
    assert(blm_Init((uintptr_t)&tBlm, (uintptr_t)&tBlmCfg) != 0);
    modus_Run();
    assert(tBlm.tState == BLM_IDLE && s_sent == 0U);
    assert(blm_Start(&tBlm) == MODUS_SUCCESS);
    assert(blm_Start(&tBlm) == MODUS_EBUSY);
    if (scenario("boot")) {
        feed(NULL, 0U, "");
        assert(s_jump == 1U && s_erase == 0U);
    } else if (scenario("tx")) {
        feed(NULL, 0U, "");
        assert(tBlm.tState == BLM_ERROR && s_jump == 0U);
    } else {
        feed(NULL, 0U, "C");
        transfer();
        if (!scenario("full") && !scenario("retry") &&
            !scenario("button") && !scenario("tamper")) {
            assert(tBlm.tState == BLM_ERROR && s_jump == 0U);
            assert(s_flash[0] == 0xFFU);
        }
    }
    unsigned jumps = s_jump;
    s_now += MTIME_MS(2000U);
    feed(NULL, 0U, "");
    assert(jumps == s_jump);
    printf("BLM %s OK\n", s_case);
    return 0;
}
