/**
 * @file    userconfig.h
 * @brief   BLM memory profiles and transfer limits.
 * @author  Codex
 * @date    2026-12-31
 */
#ifndef BLM_USERCONFIG_H
#define BLM_USERCONFIG_H

#if (defined(AT32F407xx) + defined(STM32G431xx)) != 1
#error "Select exactly one BLM target profile"
#endif

/* Board projects must opt in after validating the memory map and port. */
#ifndef BLM_ENABLE_BOARD_UPDATE
#define BLM_ENABLE_BOARD_UPDATE 0
#endif
#if BLM_ENABLE_BOARD_UPDATE != 0 && BLM_ENABLE_BOARD_UPDATE != 1
#error "BLM_ENABLE_BOARD_UPDATE must be 0 or 1"
#endif

#define BLM_BOOTLOADER_ADDR  0x08000000UL
#define BLM_BOOTLOADER_SIZE  0x00010000UL
#define BLM_RESERVED_SIZE    0x00000800UL
#define BLM_APP_ADDR         (BLM_BOOTLOADER_ADDR + BLM_BOOTLOADER_SIZE + \
                              BLM_RESERVED_SIZE)
#define BLM_RAM_START        0x20000000UL

#if defined(AT32F407xx)
/* AT32F407VGT7. Only bank 1 is handled by this port. */
#define BLM_SYSCLK           120000000UL
#define BLM_APP_END          0x08080000UL
#define BLM_RAM_END          0x20018000UL
#else
/* STM32G431xB. Use the first 16 KiB of SRAM only. */
#define BLM_SYSCLK           16000000UL
#define BLM_APP_END          0x08020000UL
#define BLM_RAM_END          0x20004000UL
#endif

#define BLM_APP_MAX_SIZE     (BLM_APP_END - BLM_APP_ADDR)
#define BLM_UART_BAUDRATE    115200UL
#define BLM_PACKET_TIMEOUT_MS 1000U
#define BLM_MAX_RETRY        10U

#endif
