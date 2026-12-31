/**
 * @file uart_stream.c
 * @brief Exercise RX arrivals between status reads during a TX interrupt.
 */
#include "mdi/feature/uart_stream.h"
#include <assert.h>

enum { RX_BYTE = 1U, RX_ERROR = 2U, RX_CORRUPT = 4U };

typedef struct {
    unsigned wStatus;
    unsigned wArrival;
    unsigned wStatusReads;
    unsigned wDataReads;
    uint8_t chData;
    bool bTxPending;
} test_uart_t;

static test_uart_t s_tUart;
static mdi_uart_stream_state_t s_tStream;

static unsigned test_Status(test_uart_t *ptUart)
{
    if (++ptUart->wStatusReads == 2U) {
        ptUart->wStatus |= ptUart->wArrival;
    }
    return ptUart->wStatus;
}

static bool test_RxReady(test_uart_t *ptUart)
{
    return (test_Status(ptUart) & (RX_BYTE | RX_CORRUPT)) == RX_BYTE;
}

static uint8_t test_RxRead(test_uart_t *ptUart)
{
    /* AT32 acknowledges the RX error when DT follows STS. */
    ptUart->wStatus = 0U;
    ++ptUart->wDataReads;
    return ptUart->chData;
}

static bool test_RxLost(test_uart_t *ptUart)
{
    const unsigned wStatus = test_Status(ptUart);
    if (wStatus == RX_ERROR || (wStatus & RX_CORRUPT) != 0U) {
        (void)test_RxRead(ptUart);
    }
    return (wStatus & (RX_ERROR | RX_CORRUPT)) != 0U;
}

#define TEST_TX_COMPLETE(UART) ((UART)->bTxPending)
#define TEST_TX_WRITE(UART, BYTE) ((void)(BYTE))
#define TEST_TX_CLEAR(UART) ((void)(UART))
#define TEST_TX_ENABLE(UART) ((UART)->bTxPending = true)
#define TEST_TX_DISABLE(UART) ((UART)->bTxPending = false)
MDI_UART_STREAM_BIND(test_uart, s_tStream, &s_tUart,
    test_RxReady, test_RxRead, test_RxLost, TEST_TX_COMPLETE, TEST_TX_WRITE,
    TEST_TX_CLEAR, TEST_TX_ENABLE, TEST_TX_DISABLE)

static void test_Receive(unsigned wInitial, unsigned wArrival,
                         mdi_status_t eExpected, uint32_t wExpected)
{
    uint32_t wCount = 0U;
    uint8_t chByte = 0U;
    s_tUart = (test_uart_t){.wStatus = wInitial, .wArrival = wArrival,
                            .chData = '-'};
    assert(MDI_STREAM_Write(test_uart, &chByte, 1U, &wCount) == MDI_OK);
    assert(wCount == 1U && s_tUart.bTxPending);
    MDI_UART_STREAM_IRQ(test_uart);
    assert(!MDI_STREAM_IsBusy(test_uart));
    assert(MDI_STREAM_Available(test_uart) == wExpected);
    assert(MDI_STREAM_Read(test_uart, &chByte, 1U, &wCount) == eExpected);
    assert(wCount == wExpected);
    assert(MDI_STREAM_Available(test_uart) == 0U);
    if (wExpected != 0U) {
        assert(chByte == '-');
    }
    if (eExpected == MDI_OK) {
        assert(s_tUart.wStatusReads == 2U);
    }
    assert(s_tUart.wDataReads == ((wInitial | wArrival) != 0U));
    assert(MDI_STREAM_Read(test_uart, &chByte, 1U, &wCount) == MDI_OK);
    assert(wCount == 0U);
}

static void test_LateValidByte(void)
{
    /* A clean byte arriving during TX acknowledgement remains pending
     * until the RX interrupt. The first IRQ must not acknowledge it. */
    uint32_t wCount = 0U;
    uint8_t chByte = 0U;
    s_tUart = (test_uart_t){.wArrival = RX_BYTE, .chData = 'A'};
    assert(MDI_STREAM_Write(test_uart, &chByte, 1U, &wCount) == MDI_OK);
    MDI_UART_STREAM_IRQ(test_uart);
    assert(s_tUart.wDataReads == 0U && !MDI_STREAM_IsBusy(test_uart));
    assert(MDI_STREAM_Read(test_uart, &chByte, 1U, &wCount) == MDI_OK);
    assert(wCount == 0U);
    MDI_UART_STREAM_IRQ(test_uart);
    assert(s_tUart.wDataReads == 1U);
    assert(MDI_STREAM_Read(test_uart, &chByte, 1U, &wCount) == MDI_OK);
    assert(wCount == 1U && chByte == 'A');
}

int main(void)
{
    uint8_t achTx[4];
    uint8_t achRx[4];
    assert(MDI_UART_STREAM_INIT(s_tStream, achTx, sizeof(achTx),
                                achRx, sizeof(achRx)) == MDI_OK);
    test_LateValidByte();
    test_Receive(0U, 0U, MDI_OK, 0U);
    test_Receive(RX_BYTE, 0U, MDI_OK, 1U);
    test_Receive(RX_BYTE | RX_ERROR, 0U, MDI_OVERRUN, 1U);
    test_Receive(RX_ERROR, 0U, MDI_OVERRUN, 0U);
    test_Receive(0U, RX_BYTE | RX_ERROR, MDI_OVERRUN, 1U);
    test_Receive(RX_BYTE, RX_ERROR, MDI_OVERRUN, 1U);
    test_Receive(0U, RX_ERROR, MDI_OVERRUN, 0U);
    test_Receive(RX_BYTE | RX_CORRUPT, 0U, MDI_OVERRUN, 0U);
    test_Receive(0U, RX_BYTE | RX_CORRUPT, MDI_OVERRUN, 0U);
    test_Receive(RX_BYTE, RX_CORRUPT, MDI_OVERRUN, 0U);
    test_Receive(RX_BYTE, 0U, MDI_OK, 1U);
    return 0;
}
