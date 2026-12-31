/**
 * @file blm_port_stm32g4.c
 * @brief BLM Port Implementation for STM32G4 Series
 *
 * Uses direct register access for UART, Flash, and GPIO operations.
 * Based on STM32G431 reference manual (RM0440).
 */

#include "../blm_port.h"
#include "../../cmsis/stm32g431xx.h"
#include "mtime.h"
#include <string.h>

/* USART selection - default USART2 (PA2/PA3) */
#ifndef BLM_USART
#define BLM_USART           USART2
#define BLM_USART_GPIO      GPIOA
#define BLM_USART_TX_PIN    2
#define BLM_USART_RX_PIN    3
#define BLM_USART_AF        GPIO_AF7_USART2
#define BLM_USART_RCC_EN()  RCC->APB1ENR1 |= RCC_APB1ENR1_USART2EN
#endif

/* LED pin (optional) - default PC13 */
#ifndef BLM_LED_GPIO
#define BLM_LED_GPIO        GPIOC
#define BLM_LED_PIN         13
#endif

/* Upgrade button - default user button PA0 */
#ifndef BLM_BTN_GPIO
#define BLM_BTN_GPIO        GPIOA
#define BLM_BTN_PIN         0
#endif

_Static_assert(BLM_APP_END == FLASH_BASE + FLASH_PAGE_NB * FLASH_PAGE_SIZE,
               "STM32G431xB slot exceeds the configured flash profile");

uint32_t SystemCoreClock = BLM_SYSCLK;

/**
 * @brief Configure GPIO pin mode
 */
static void gpio_set_mode(GPIO_TypeDef *pGPIO, uint8_t chPin, uint8_t chMode)
{
    uint32_t wPos = chPin * 2;
    pGPIO->MODER &= ~(3UL << wPos);
    pGPIO->MODER |= ((uint32_t)chMode << wPos);
}

/**
 * @brief Configure GPIO alternate function
 */
static void gpio_set_af(GPIO_TypeDef *pGPIO, uint8_t chPin, uint8_t chAF)
{
    uint8_t chIdx = chPin / 8;
    uint8_t chPos = (chPin % 8) * 4;
    pGPIO->AFR[chIdx] &= ~(0x0FUL << chPos);
    pGPIO->AFR[chIdx] |= ((uint32_t)chAF << chPos);
}

/**
 * @brief Configure GPIO speed
 */
static void gpio_set_speed(GPIO_TypeDef *pGPIO, uint8_t chPin,
                           uint8_t chSpeed)
{
    uint32_t wPos = chPin * 2;
    pGPIO->OSPEEDR &= ~(3UL << wPos);
    pGPIO->OSPEEDR |= ((uint32_t)chSpeed << wPos);
}

/**
 * @brief Configure GPIO pull-up/down
 */
static void gpio_set_pull(GPIO_TypeDef *pGPIO, uint8_t chPin, uint8_t chPull)
{
    uint32_t wPos = chPin * 2;
    pGPIO->PUPDR &= ~(3UL << wPos);
    pGPIO->PUPDR |= ((uint32_t)chPull << wPos);
}

/** @brief This profile starts from reset using unscaled HSI16. */
int blm_port_SystemClockConfig(void)
{
    return (RCC->CR & RCC_CR_HSIRDY) != 0U ? 0 : -1;
}

/**
 * @brief Check if upgrade button pressed
 */
int blm_port_IsUpgradeButtonPressed(void)
{
    /* Enable GPIOA clock */
    RCC->AHB2ENR |= RCC_AHB2ENR_GPIOAEN;

    /* Configure button pin as input with pull-up */
    gpio_set_mode(BLM_BTN_GPIO, BLM_BTN_PIN, GPIO_MODE_INPUT);
    gpio_set_pull(BLM_BTN_GPIO, BLM_BTN_PIN, GPIO_PULL_UP);

    /* Button pressed when low (active low) */
    return (BLM_BTN_GPIO->IDR & (1UL << BLM_BTN_PIN)) == 0;
}

/**
 * @brief Initialize UART
 */
int blm_port_UartInit(uint32_t wBaudrate)
{
    if (wBaudrate == 0U || wBaudrate > BLM_SYSCLK) {
        return -1;
    }
    /* Enable GPIO clock */
    RCC->AHB2ENR |= RCC_AHB2ENR_GPIOAEN;

    /* Enable USART clock */
    BLM_USART_RCC_EN();

    /* Configure TX pin: AF, push-pull, high speed */
    gpio_set_mode(BLM_USART_GPIO, BLM_USART_TX_PIN, GPIO_MODE_AF);
    gpio_set_af(BLM_USART_GPIO, BLM_USART_TX_PIN, BLM_USART_AF);
    gpio_set_speed(BLM_USART_GPIO, BLM_USART_TX_PIN, GPIO_SPEED_HIGH);

    /* Configure RX pin: AF, pull-up */
    gpio_set_mode(BLM_USART_GPIO, BLM_USART_RX_PIN, GPIO_MODE_AF);
    gpio_set_af(BLM_USART_GPIO, BLM_USART_RX_PIN, BLM_USART_AF);
    gpio_set_pull(BLM_USART_GPIO, BLM_USART_RX_PIN, GPIO_PULL_UP);

    /* Disable USART before configuration */
    BLM_USART->CR1 = 0;

    /* Set baud rate: BRR = fCK / USARTDIV */
    BLM_USART->BRR = BLM_SYSCLK / wBaudrate;

    /* Configure: 8N1, no parity */
    BLM_USART->CR2 = USART_CR2_STOP_1;  /* 1 stop bit */
    BLM_USART->CR3 = 0;

    /* Enable USART, TX, RX */
    BLM_USART->CR1 = USART_CR1_UE | USART_CR1_TE | USART_CR1_RE;

    uint32_t start = mtime_Now();
    uint32_t mask = USART_ISR_TEACK | USART_ISR_REACK;
    while ((BLM_USART->ISR & mask) != mask) {
        if (mtime_IsExpired(start, MTIME_MS(10U))) {
            return -1;
        }
    }
    return 0;
}

bool blm_port_UartBusy(void)
{
    return (BLM_USART->ISR & USART_ISR_TC) == 0U;
}

uint32_t blm_port_UartAvailable(void)
{
    return (BLM_USART->ISR & USART_ISR_RXNE) != 0U ? 1U : 0U;
}

/** @brief Transmit only short controls, bounding a failed peripheral. */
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
        if ((BLM_USART->ISR & USART_ISR_TXE) != 0U) {
            BLM_USART->TDR = data[*count];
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

/** @brief Drain already received bytes, reporting any lost frame data. */
mdi_status_t blm_port_UartRecv(uint8_t *data, uint32_t len, uint32_t *count)
{
    if (count == NULL || (len > 0U && data == NULL)) {
        return MDI_INVALID;
    }
    *count = 0U;
    while (*count < len) {
        uint32_t status = BLM_USART->ISR;
        if ((status & (USART_ISR_ORE | USART_ISR_FE | USART_ISR_NE)) != 0U) {
            BLM_USART->ICR = USART_ICR_ORECF | USART_ICR_FECF |
                             USART_ICR_NCF;
            return MDI_IO_ERROR;
        }
        if ((status & USART_ISR_RXNE) == 0U) {
            break;
        }
        data[*count] = (uint8_t)BLM_USART->RDR;
        ++*count;
    }
    return MDI_OK;
}

#define FLASH_ERRORS (FLASH_SR_OPERR | FLASH_SR_PROGERR | FLASH_SR_WRPERR | \
                      FLASH_SR_PGAERR | FLASH_SR_SIZERR | FLASH_SR_PGSERR | \
                      FLASH_SR_MISERR | FLASH_SR_FASTERR)

/** @brief Check for completion while the SysTick timebase is active. */
static bool flash_ready(uint32_t timeout)
{
    uint32_t start = mtime_Now();
    while ((FLASH_REG->SR & FLASH_SR_BSY) != 0U) {
        if (mtime_IsExpired(start, timeout)) {
            return false;
        }
    }
    return true;
}

int blm_port_FlashUnlock(void)
{
    if (!BLM_ENABLE_BOARD_UPDATE || !flash_ready(MTIME_MS(1000U))) {
        return -1;
    }
    if ((FLASH_REG->CR & FLASH_CR_LOCK) != 0U) {
        FLASH_REG->KEYR = FLASH_KEY1;
        FLASH_REG->KEYR = FLASH_KEY2;
    }
    return (FLASH_REG->CR & FLASH_CR_LOCK) != 0U ? -1 : 0;
}

int blm_port_FlashLock(void)
{
    if (!BLM_ENABLE_BOARD_UPDATE) {
        return -1;
    }
    FLASH_REG->CR |= FLASH_CR_LOCK;
    return (FLASH_REG->CR & FLASH_CR_LOCK) != 0U ? 0 : -1;
}

/** @brief Erase complete pages bounded by the application slot. */
int blm_port_FlashErase(uint32_t addr, uint32_t len)
{
    if (!BLM_ENABLE_BOARD_UPDATE || !blm_port_InApp(addr, len) ||
        addr % FLASH_PAGE_SIZE != 0U) {
        return -1;
    }
    uint32_t end = addr + len;
    for (uint32_t pos = addr; pos < end; pos += FLASH_PAGE_SIZE) {
        if (!flash_ready(MTIME_MS(1000U))) {
            return -1;
        }
        uint32_t page = (pos - FLASH_BASE) / FLASH_PAGE_SIZE;
        FLASH_REG->SR = FLASH_ERRORS | FLASH_SR_EOP;
        FLASH_REG->CR = FLASH_CR_PER | (page << FLASH_CR_PNB_Pos);
        FLASH_REG->CR |= FLASH_CR_STRT;
        bool ready = flash_ready(MTIME_MS(1000U));
        FLASH_REG->CR &= ~FLASH_CR_PER;
        if (!ready || (FLASH_REG->SR & FLASH_ERRORS) != 0U) {
            return -1;
        }
    }
    return 0;
}

/** @brief Program double words, padding only the last with erased bytes. */
int blm_port_FlashWrite(uint32_t addr, const uint8_t *data, uint32_t len)
{
    if (!BLM_ENABLE_BOARD_UPDATE || data == NULL ||
        !blm_port_InApp(addr, len) || (addr & 7U) != 0U) {
        return -1;
    }
    for (uint32_t i = 0U; i < len; i += 8U) {
        if (!flash_ready(MTIME_MS(100U))) {
            return -1;
        }
        uint32_t words[2] = {UINT32_MAX, UINT32_MAX};
        uint32_t n = len - i;
        memcpy(words, &data[i], (n > 8U) ? 8U : n);
        FLASH_REG->SR = FLASH_ERRORS | FLASH_SR_EOP;
        FLASH_REG->CR = FLASH_CR_PG;
        *(volatile uint32_t *)(addr + i) = words[0];
        __ISB();
        *(volatile uint32_t *)(addr + i + 4U) = words[1];
        bool ready = flash_ready(MTIME_MS(100U));
        FLASH_REG->CR &= ~FLASH_CR_PG;
        if (!ready || (FLASH_REG->SR & FLASH_ERRORS) != 0U) {
            return -1;
        }
    }
    return (int)len;
}

/**
 * @brief Set LED state
 */
void blm_port_LedSet(int nState)
{
    /* Enable GPIOC clock */
    RCC->AHB2ENR |= RCC_AHB2ENR_GPIOCEN;

    /* Configure LED pin as output */
    gpio_set_mode(BLM_LED_GPIO, BLM_LED_PIN, GPIO_MODE_OUTPUT);

    if (nState) {
        BLM_LED_GPIO->BSRR = (1UL << BLM_LED_PIN);  /* Set */
    } else {
        BLM_LED_GPIO->BRR = (1UL << BLM_LED_PIN);   /* Reset */
    }
}
