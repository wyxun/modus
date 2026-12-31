/**
 * @file    blm_board.c
 * @brief   Shared Cortex-M startup and application handoff.
 * @author  Codex
 * @date    2026-12-31
 */
#include "blm_port.h"
#include "mtime.h"
#if defined(AT32F407xx)
#include "cmsis/at32f407xx.h"
#else
#include "cmsis/stm32g431xx.h"
#endif

_Static_assert(BLM_APP_ADDR == 0x08010800UL, "unexpected application slot");
_Static_assert(BLM_APP_ADDR % FLASH_PAGE_SIZE == 0U, "unaligned start");
_Static_assert(BLM_APP_END % FLASH_PAGE_SIZE == 0U, "unaligned end");
_Static_assert(BLM_SYSCLK % 1000U == 0U, "inexact SysTick");
_Static_assert(BLM_SYSCLK / 1000U - 1U <= SysTick_LOAD_RELOAD_Msk,
               "SysTick reload overflow");

/** @brief Configure HCLK and SysTick before mtime takes ownership. */
int blm_port_Init(void)
{
    __disable_irq();
    SCB->VTOR = BLM_BOOTLOADER_ADDR;
    if (blm_port_SystemClockConfig() != 0) {
        return -1;
    }
    SysTick->LOAD = BLM_SYSCLK / 1000U - 1U;
    SysTick->VAL = 0U;
    NVIC_SetPriority(SysTick_IRQn, 0U);
    SysTick->CTRL = SysTick_CTRL_ENABLE | SysTick_CTRL_CLKSOURCE |
                    SysTick_CTRL_TICKINT;
    if (!mtime_Init(BLM_SYSCLK)) {
        return -1;
    }
    __enable_irq();
    return blm_port_UartInit(BLM_UART_BAUDRATE);
}

/** @brief Read a bounded span through volatile accesses for verification. */
int blm_port_FlashRead(uint32_t addr, uint8_t *data, uint32_t len)
{
    if (data == NULL || !blm_port_InApp(addr, len)) {
        return -1;
    }
    const volatile uint8_t *src = (const volatile uint8_t *)(uintptr_t)addr;
    for (uint32_t i = 0U; i < len; ++i) {
        data[i] = src[i];
    }
    return (int)len;
}

/**
 * @brief Transfer to the validated image with interrupts masked.
 * @param addr Only the fixed application slot is permitted.
 * @return Failure when disabled. A successful transfer never returns.
 * @note The application must configure peripherals and enable interrupts.
 */
int blm_port_JumpToApp(uint32_t addr)
{
    if (!BLM_ENABLE_BOARD_UPDATE || addr != BLM_APP_ADDR) {
        return -1;
    }
    const volatile uint32_t *vectors = (const volatile uint32_t *)addr;
    uint32_t sp = vectors[0];
    uint32_t pc = vectors[1];
    if (sp <= BLM_RAM_START || sp > BLM_RAM_END || (sp & 7U) != 0U ||
        pc < BLM_APP_ADDR + 9U || pc >= BLM_APP_END || (pc & 1U) == 0U) {
        return -1;
    }

    __disable_irq();
    /* The bootloader timebase ends here. */
    SysTick->CTRL = 0U;
    SCB->ICSR = SCB_ICSR_PENDSTCLR;
#if defined(AT32F407xx)
    USART1->CTRL1 = 0U;
    NVIC->ICER[1] = 1UL << (USART1_IRQn - 32U);
    NVIC->ICPR[1] = 1UL << (USART1_IRQn - 32U);
#else
    USART2->CR1 = 0U;
#endif
    SCB->VTOR = addr;
    __DSB();
    __ISB();
    /* There must be no C stack accesses after changing MSP. */
    __asm volatile("msr msp, %0\n\tbx %1" : : "r"(sp), "r"(pc) : "memory");
    __builtin_unreachable();
}
