/**
 * @file    test_rtt.c
 * @brief   Check the real RTT rings with a simulated host.
 * @author  MODUS contributors
 * @date    2026-12-31
 */
#include "mdebug/segger_rtt/SEGGER_RTT.h"
#include <assert.h>
#include <string.h>

#ifdef NDEBUG
#error "RTT tests require active assertions."
#endif

/** @brief Exercise terminal writes ending exactly at the ring boundary. */
static void test_Terminal(void)
{
    SEGGER_RTT_BUFFER_UP *up = &_SEGGER_RTT.aUp[0];
    const unsigned end = up->SizeOfBuffer - 2U;
    up->RdOff = end;
    up->WrOff = end;
    assert(SEGGER_RTT_WriteString(0U, "AB") == 2U);
    assert(up->WrOff == 0U);
    assert(memcmp(&up->pBuffer[end], "AB", 2U) == 0);
    assert(SEGGER_RTT_PutChar(0U, 'C') == 1U);
    assert(up->WrOff == 1U && up->pBuffer[0] == 'C');
    assert(up->RdOff == end);
    assert(SEGGER_RTT_Write(0U, NULL, 1U) == 0U);
    assert(SEGGER_RTT_WriteString(0U, NULL) == 0U);
    assert(up->WrOff == 1U);
}

/** @brief Verify frame integrity and mode handling on a waveform ring. */
static void test_Waveform(void)
{
    static char ring[8];
    SEGGER_RTT_BUFFER_UP *up = &_SEGGER_RTT.aUp[1];
    assert(SEGGER_RTT_PutChar(1U, 'X') == 0U);
    assert(SEGGER_RTT_ConfigUpBuffer(1U, "Waveform", ring, sizeof(ring),
                                    SEGGER_RTT_MODE_NO_BLOCK_SKIP) == 0);
    assert(SEGGER_RTT_WriteString(1U, "abcdefgh") == 0U);
    assert(up->WrOff == 0U);
    assert(SEGGER_RTT_WriteString(1U, "abcdef") == 6U);
    up->RdOff = 4U;
    assert(SEGGER_RTT_Write(1U, "g\0ij", 4U) == 4U);
    assert(up->WrOff == 2U);
    assert(memcmp(ring, "ijcdefg\0", sizeof(ring)) == 0);
    assert(SEGGER_RTT_WriteString(1U, "kl") == 0U);
    assert(up->WrOff == 2U);
    assert(memcmp(ring, "ijcdefg\0", sizeof(ring)) == 0);

    up->Flags = SEGGER_RTT_MODE_NO_BLOCK_TRIM | 0x10U;
    assert(SEGGER_RTT_WriteString(1U, "kl") == 1U);
    assert(SEGGER_RTT_PutChar(1U, 'l') == 0U);
    assert(up->WrOff == 3U && up->RdOff == 4U);
    up->Flags = SEGGER_RTT_MODE_BLOCK_IF_FIFO_FULL;
    assert(SEGGER_RTT_WriteString(1U, "lm") == 0U);
    assert(memcmp(ring, "ijkdefg\0", sizeof(ring)) == 0);
    up->RdOff = up->SizeOfBuffer;
    assert(SEGGER_RTT_PutChar(1U, 'm') == 0U);
    assert(up->WrOff == 3U);
}

/** @brief Read a host command in parts and across the wrap point. */
static void test_Shell(void)
{
    SEGGER_RTT_BUFFER_DOWN *down = &_SEGGER_RTT.aDown[0];
    const unsigned end = down->SizeOfBuffer - 2U;
    char out[5] = {0};
    _SEGGER_RTT.aDown[1].WrOff = 1U;
    assert(SEGGER_RTT_Read(1U, out, sizeof(out)) == 0U);
    memcpy(&down->pBuffer[end], "he", 2U);
    memcpy(down->pBuffer, "lp", 2U);
    down->RdOff = end;
    down->WrOff = 2U;
    assert(SEGGER_RTT_Read(0U, NULL, 1U) == 0U);
    assert(SEGGER_RTT_Read(0U, out, 0U) == 0U);
    assert(down->RdOff == end);
    assert(SEGGER_RTT_Read(0U, out, 2U) == 2U);
    assert(down->RdOff == 0U);
    assert(SEGGER_RTT_Read(0U, &out[2], 3U) == 2U);
    assert(strcmp(out, "help") == 0);
    assert(SEGGER_RTT_Read(0U, out, sizeof(out)) == 0U);
    down->RdOff = end;
    memset(out, 0, sizeof(out));
    assert(SEGGER_RTT_Read(0U, out, sizeof(out)) == 4U);
    assert(strcmp(out, "help") == 0 && down->RdOff == 2U);
    down->WrOff = down->SizeOfBuffer;
    assert(SEGGER_RTT_Read(0U, out, sizeof(out)) == 0U);
    assert(down->RdOff == 2U);
}

/** @brief Run all host cases. @return Zero on success. */
int main(void)
{
    SEGGER_RTT_Init();
    test_Terminal();
    test_Waveform();
    test_Shell();
    return 0;
}
