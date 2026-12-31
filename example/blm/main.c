/**
 * @file    main.c
 * @brief   Cortex-M bootloader example. See tests/sim.c for the host entry.
 * @author  Codex
 * @date    2026-12-31
 */
#include "core/blm.h"
#include "port/blm_port.h"

MODUS_DECLARE_OBJECT(blm, Blm, .wId = BLM_OBJECT_ID);

/** @brief Only the clock provider needs interrupt-time work here. */
void SysTick_Handler(void)
{
    mtime_OnSysTick();
}

/** @brief Start a single receive operation and blink the status LED. */
int main(void)
{
    static modus_t app;
    if (blm_port_Init() != 0 || modus_Init(&app) != MODUS_SUCCESS ||
        blm_Start(&tBlm) != MODUS_SUCCESS) {
        return 1;
    }

    uint32_t last = mtime_Now();
    int on = 0;
    for (;;) {
        modus_Run();
        if (mtime_IsExpired(last, MTIME_MS(500U))) {
            last = mtime_Now();
            on = !on;
            blm_port_LedSet(on);
        }
    }
}
