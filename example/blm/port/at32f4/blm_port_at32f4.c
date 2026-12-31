/**
 * @file blm_port_at32f4.c
 * @brief BLM Port Implementation for AT32F407 Series (HEXT 8MHz version)
 */

#include "../blm_port.h"
#include "../../cmsis/at32f407xx.h"
#include "mtime.h"
#include "utilities/mringbuf.h"

/* USART selection - default USART1 (PA9-TX, PA10-RX) */
#ifndef BLM_USART
#define BLM_USART           USART1
#define BLM_USART_GPIO      GPIOA
#define BLM_USART_TX_PIN    9
#define BLM_USART_RX_PIN    10
#define BLM_USART_RCC_EN()  CRM->APB2EN |= CRM_APB2EN_USART1EN
#endif

/* LED pin - default PD13 */
#ifndef BLM_LED_GPIO
#define BLM_LED_GPIO        GPIOD
#define BLM_LED_PIN         13
#endif

/* Upgrade button - default PA0 */
#ifndef BLM_BTN_GPIO
#define BLM_BTN_GPIO        GPIOA
#define BLM_BTN_PIN         0
#endif

#define BLM_RX_BUF_SIZE 512U

#define CRM_CFG_PLLMULT_H   (1UL << 29)
#define CRM_CFG_AHBPSC_Pos  4
#define CRM_CFG_AHBPSC_Msk  (0x0FUL << CRM_CFG_AHBPSC_Pos)
#define CRM_CFG_APB1PSC_Pos 8
#define CRM_CFG_APB1PSC_Msk (0x07UL << CRM_CFG_APB1PSC_Pos)
#define CRM_CFG_APB2PSC_Pos 11
#define CRM_CFG_APB2PSC_Msk (0x07UL << CRM_CFG_APB2PSC_Pos)

_Static_assert(BLM_APP_END <= 0x08080000UL, "bank 2 needs another port");

uint32_t SystemCoreClock = BLM_SYSCLK;
static mringbuf_t s_tRxQueue;
static uint8_t s_achRxBuf[BLM_RX_BUF_SIZE];
static volatile bool s_rxError;

static void gpio_set_mode_cnf(GPIO_TypeDef *pGPIO, uint8_t chPin,
                              uint8_t chModeCnf)
{
    if (chPin < 8) {
        uint32_t wPos = chPin * 4;
        pGPIO->CFGLR &= ~(0x0FUL << wPos);
        pGPIO->CFGLR |= ((uint32_t)(chModeCnf & 0x0F) << wPos);
    } else {
        uint32_t wPos = (chPin - 8) * 4;
        pGPIO->CFGHR &= ~(0x0FUL << wPos);
        pGPIO->CFGHR |= ((uint32_t)(chModeCnf & 0x0F) << wPos);
    }
}

/** @brief Bound oscillator startup before a time source is available. */
static bool clock_ready(const volatile uint32_t *reg,
                        uint32_t mask, uint32_t expected)
{
    for (uint32_t i = 0U; i < 1000000U; ++i) {
        if ((*reg & mask) == expected) {
            return true;
        }
    }
    return false;
}

/** @brief Board profile assumes an 8 MHz external crystal. */
int blm_port_SystemClockConfig(void)
{
    CRM->CTRL |= CRM_CTRL_HICKEN;
    if (!clock_ready(&CRM->CTRL, CRM_CTRL_HICKSTBL, CRM_CTRL_HICKSTBL)) {
        return -1;
    }
    CRM->CFG &= ~0x03UL;
    if (!clock_ready(&CRM->CFG, 0x0CUL, 0U)) {
        return -1;
    }
    CRM->CTRL &= ~(CRM_CTRL_PLLEN | CRM_CTRL_HEXTEN);
    if (!clock_ready(&CRM->CTRL, CRM_CTRL_PLLSTBL, 0U)) {
        return -1;
    }
    CRM->CTRL |= CRM_CTRL_HEXTEN;
    if (!clock_ready(&CRM->CTRL, CRM_CTRL_HEXTSTBL, CRM_CTRL_HEXTSTBL)) {
        return -1;
    }

    FLASH_REG->PSR = (FLASH_REG->PSR & ~0x07UL) | 0x03UL;
    CRM->CFG &= ~((0x0FUL << 18) | (1UL << 17) | (1UL << 16) |
                  CRM_CFG_PLLMULT_H | CRM_CFG_AHBPSC_Msk |
                  CRM_CFG_APB1PSC_Msk | CRM_CFG_APB2PSC_Msk);
    CRM->CFG |= (1UL << 16) | (0x0DUL << 18) |
                (0x04UL << CRM_CFG_APB1PSC_Pos);
    CRM->CTRL |= CRM_CTRL_PLLEN;
    if (!clock_ready(&CRM->CTRL, CRM_CTRL_PLLSTBL, CRM_CTRL_PLLSTBL)) {
        return -1;
    }
    CRM->CFG = (CRM->CFG & ~0x03UL) | 0x02UL;
    return clock_ready(&CRM->CFG, 0x0CUL, 0x08UL) ? 0 : -1;
}

/** @brief Prepare the receive queue before enabling its only producer. */
int blm_port_UartInit(uint32_t wBaudrate)
{
    if (wBaudrate == 0U || wBaudrate > BLM_SYSCLK) {
        return -1;
    }
    if (mringbuf_Init(&s_tRxQueue, s_achRxBuf, sizeof(s_achRxBuf)) != 0) {
        return -1;
    }

    CRM->APB2EN |= CRM_APB2EN_GPIOAEN | CRM_APB2EN_IOMUXEN;
    BLM_USART_RCC_EN();

    /* TX: AF push-pull, 10MHz */
    gpio_set_mode_cnf(BLM_USART_GPIO, BLM_USART_TX_PIN,
                      GPIO_MODE_OUT_10M | GPIO_CNF_AF_PP);

    /* RX: input with pull-up */
    gpio_set_mode_cnf(BLM_USART_GPIO, BLM_USART_RX_PIN,
                      GPIO_MODE_INPUT | GPIO_CNF_PULL);
    BLM_USART_GPIO->ODT |= (1UL << BLM_USART_RX_PIN);

    BLM_USART->CTRL1 = 0;
    BLM_USART->BAUDR = SystemCoreClock / wBaudrate;
    BLM_USART->CTRL2 = USART_CTRL2_STOPBN_1; /* 1 Stop Bit */
    BLM_USART->CTRL3 = 0;

    BLM_USART->CTRL1 = USART_CTRL1_UEN | USART_CTRL1_TEN |
                       USART_CTRL1_REN | USART_CTRL1_RDBFIEN;

    NVIC_SetPriority(USART1_IRQn, 1U);
    NVIC_EnableIRQ(USART1_IRQn);
    return 0;
}

/** @brief Read the UART register only in this ISR. */
void USART1_IRQHandler(void)
{
    uint32_t status = BLM_USART->STS;
    uint32_t errors = USART_STS_ROERR | USART_STS_FERR | USART_STS_NERR;
    if ((status & errors) != 0U) {
        (void)BLM_USART->DT;
        s_rxError = true;
    } else if ((status & USART_STS_RDBF) != 0U) {
        uint8_t byte = (uint8_t)BLM_USART->DT;
        if (mringbuf_Write(&s_tRxQueue, byte) == 0U) {
            s_rxError = true;
        }
    } else {
        /* No receive event. */
    }
}

/** @brief One-shot failure on overrun preserves the stream boundary. */
mdi_status_t blm_port_UartRecv(uint8_t *data, uint32_t len, uint32_t *count)
{
    if (count == NULL || (len > 0U && data == NULL)) {
        return MDI_INVALID;
    }
    *count = 0U;
    if (len == 0U) {
        return MDI_OK;
    }
    uint16_t used = mringbuf_GetUsed(&s_tRxQueue);
    uint16_t n = (len < used) ? (uint16_t)len : used;
    *count = mringbuf_ReadBulk(&s_tRxQueue, data, n);
    return s_rxError ? MDI_OVERRUN : MDI_OK;
}

uint32_t blm_port_UartAvailable(void)
{
    return mringbuf_GetUsed(&s_tRxQueue);
}

bool blm_port_UartBusy(void)
{
    return (BLM_USART->STS & USART_STS_TDC) == 0U;
}

/** @brief Transmit short Ymodem controls with a bounded hardware wait. */
mdi_status_t blm_port_UartSend(const uint8_t *data, uint32_t len,
                               uint32_t *count)
{
    if (count == NULL || (len > 0U && data == NULL)) {
        return MDI_INVALID;
    }
    *count = 0U;
    uint32_t start = mtime_Now();
    while (*count < len) {
        if (mtime_IsExpired(start, MTIME_MS(10U))) {
            return MDI_TIMEOUT;
        }
        if ((BLM_USART->STS & USART_STS_TDBE) != 0U) {
            BLM_USART->DT = data[*count];
            ++*count;
        }
    }
    while (len > 0U && blm_port_UartBusy()) {
        if (mtime_IsExpired(start, MTIME_MS(10U))) {
            return MDI_TIMEOUT;
        }
    }
    return MDI_OK;
}

int blm_port_IsUpgradeButtonPressed(void)
{
    CRM->APB2EN |= CRM_APB2EN_GPIOAEN;
    gpio_set_mode_cnf(BLM_BTN_GPIO, BLM_BTN_PIN,
                      GPIO_MODE_INPUT | GPIO_CNF_PULL);
    BLM_BTN_GPIO->ODT |= (1UL << BLM_BTN_PIN);
    return (BLM_BTN_GPIO->IDT & (1UL << BLM_BTN_PIN)) == 0;
}

#define FLASH_ERRORS (FLASH_STS_PRGMERR | FLASH_STS_EPPERR)

/** @brief Poll only bank 1. Bank 2 has separate control registers. */
static bool flash_ready(void)
{
    uint32_t start = mtime_Now();
    while ((FLASH_REG->STS & FLASH_STS_OBF) != 0U) {
        if (mtime_IsExpired(start, MTIME_MS(1000U))) {
            return false;
        }
    }
    return true;
}

int blm_port_FlashUnlock(void)
{
    if (!BLM_ENABLE_BOARD_UPDATE || !flash_ready()) {
        return -1;
    }
    if ((FLASH_REG->CTRL & FLASH_CTRL_OPLK) != 0U) {
        FLASH_REG->UNLOCK = FLASH_KEY1;
        FLASH_REG->UNLOCK = FLASH_KEY2;
    }
    return (FLASH_REG->CTRL & FLASH_CTRL_OPLK) != 0U ? -1 : 0;
}

int blm_port_FlashLock(void)
{
    if (!BLM_ENABLE_BOARD_UPDATE) {
        return -1;
    }
    FLASH_REG->CTRL |= FLASH_CTRL_OPLK;
    return (FLASH_REG->CTRL & FLASH_CTRL_OPLK) != 0U ? 0 : -1;
}

/** @brief Erase complete pages only within the first bank's app area. */
int blm_port_FlashErase(uint32_t addr, uint32_t len)
{
    if (!BLM_ENABLE_BOARD_UPDATE || !blm_port_InApp(addr, len) ||
        addr % FLASH_PAGE_SIZE != 0U) {
        return -1;
    }
    uint32_t end = addr + len;
    for (uint32_t page = addr; page < end; page += FLASH_PAGE_SIZE) {
        if (!flash_ready()) {
            return -1;
        }
        FLASH_REG->STS = FLASH_ERRORS | FLASH_STS_ODF;
        FLASH_REG->CTRL |= FLASH_CTRL_SECERS;
        FLASH_REG->ADDR = page;
        FLASH_REG->CTRL |= FLASH_CTRL_ERSTR;
        bool ready = flash_ready();
        FLASH_REG->CTRL &= ~FLASH_CTRL_SECERS;
        if (!ready ||
            (FLASH_REG->STS & (FLASH_ERRORS | FLASH_STS_ODF)) !=
                FLASH_STS_ODF) {
            return -1;
        }
    }
    return 0;
}

/** @brief Pad an odd final byte with erased bits. */
int blm_port_FlashWrite(uint32_t addr, const uint8_t *data, uint32_t len)
{
    if (!BLM_ENABLE_BOARD_UPDATE || data == NULL ||
        !blm_port_InApp(addr, len) || (addr & 1U) != 0U) {
        return -1;
    }
    for (uint32_t i = 0U; i < len; i += 2U) {
        if (!flash_ready()) {
            return -1;
        }
        uint32_t high = (i + 1U < len) ? data[i + 1U] : 0xFFU;
        uint16_t half = (uint16_t)((high << 8) | data[i]);
        FLASH_REG->STS = FLASH_ERRORS | FLASH_STS_ODF;
        FLASH_REG->CTRL |= FLASH_CTRL_FPRGM;
        *(volatile uint16_t *)(addr + i) = half;
        bool ready = flash_ready();
        FLASH_REG->CTRL &= ~FLASH_CTRL_FPRGM;
        if (!ready ||
            (FLASH_REG->STS & (FLASH_ERRORS | FLASH_STS_ODF)) !=
                FLASH_STS_ODF) {
            return -1;
        }
    }
    return (int)len;
}

void blm_port_LedSet(int state)
{
    CRM->APB2EN |= CRM_APB2EN_GPIODEN;
    gpio_set_mode_cnf(BLM_LED_GPIO, BLM_LED_PIN,
                      GPIO_MODE_OUT_2M | GPIO_CNF_GP_PP);
    if (state != 0) {
        BLM_LED_GPIO->SCR = 1UL << BLM_LED_PIN;
    } else {
        BLM_LED_GPIO->CLR = 1UL << BLM_LED_PIN;
    }
}
