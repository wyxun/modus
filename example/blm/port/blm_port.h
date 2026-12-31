/**
 * @file    blm_port.h
 * @brief   Board operations shared by the receiver and the host simulation.
 * @author  Codex
 * @date    2026-12-31
 */
#ifndef BLM_PORT_H
#define BLM_PORT_H

#include "userconfig.h"
#include "mdi/core/stream.h"

/** @brief Test an entire nonempty span without overflowing addr + len. */
static inline bool blm_port_InApp(uint32_t addr, uint32_t len)
{
    return (addr >= BLM_APP_ADDR) && (addr < BLM_APP_END) &&
           (len > 0U) && (len <= (BLM_APP_END - addr));
}

int blm_port_Init(void);
int blm_port_SystemClockConfig(void);
int blm_port_UartInit(uint32_t baud);
int blm_port_IsUpgradeButtonPressed(void);
void blm_port_LedSet(int state);

/* Reads never block. UART errors invalidate the current transfer. */
mdi_status_t blm_port_UartSend(const uint8_t *data, uint32_t len,
                               uint32_t *count);
mdi_status_t blm_port_UartRecv(uint8_t *data, uint32_t len, uint32_t *count);
uint32_t blm_port_UartAvailable(void);
bool blm_port_UartBusy(void);

/* Control operations return zero on success. Read/write return byte
 * counts. Only aligned writes within the app partition are permitted. */
int blm_port_FlashUnlock(void);
int blm_port_FlashLock(void);
int blm_port_FlashErase(uint32_t addr, uint32_t len);
int blm_port_FlashWrite(uint32_t addr, const uint8_t *data, uint32_t len);
int blm_port_FlashRead(uint32_t addr, uint8_t *data, uint32_t len);

/* On hardware only failure can return. A simulator may record success. */
int blm_port_JumpToApp(uint32_t addr);

#endif
