/**
 * @file    mdi_hw.h
 * @brief   Static MDI stream binding for the Ymodem transport.
 * @author  Codex
 * @date    2026-12-31
 */
#ifndef BLM_MDI_HW_H
#define BLM_MDI_HW_H

#include "blm_port.h"

MDI_STREAM_BIND(blm_uart, blm_port_UartSend, blm_port_UartRecv,
                blm_port_UartAvailable, blm_port_UartBusy)

#endif
