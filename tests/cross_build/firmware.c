/**
 * @file firmware.c
 * @brief Link-only Cortex-M4 and RV32 consumer of the public Modus headers.
 */
#include "modus.h"
#if MSHELL_ENABLE
#include "mdebug/mshell.h"
MODUS_SHELL_CMD(echo, mshell_Write, "Echo arguments");
#endif
#if MWAVEFORM_ENABLE
#include "mdebug/mwaveform.h"
#endif
#if MSTORAGE_ENABLE
#include "mstorage.h"

static uint8_t mirror[6];
static const mstorage_data_t record = {
    .pchStorageStartAddr = mirror, .hwStorageLength = sizeof(mirror) - 2U
};
MODUS_DECLARE_OBJECT(mstorage, Settings, .ptStorageObject = &record)
#endif

_Static_assert(sizeof(modus_init_info_t) == 12, "unexpected startup ABI");
_Static_assert(sizeof(mpt_t) == 8, "unexpected task ABI");
_Static_assert(sizeof(modus_base_t) == 32, "unexpected base ABI");

typedef struct {
    modus_base_t base;
    mpt_t task;
    uint8_t buffer[8];
} probe_t;
typedef struct { uint32_t id; } probe_cfg_t;

static MPT_TASK int probe_Run(uintptr_t addr)
{
    probe_t *self = (probe_t *)addr;
    MPT(&self->task) {
        MPT_DELAY(MTIME_MS(1));
        if (mbase_EventPend(&self->base) & Modus_Event_Transition) {
            uint8_t value;
            (void)mbase_MessagePendFromRing(&self->base, &value, 1U);
        }
        MPT_FINISH();
    }
}

static int probe_Init(uintptr_t addr, uintptr_t config)
{
    static const modus_interface_t api = {.Run = probe_Run};
    probe_t *self = (probe_t *)addr;
    const modus_base_cfg_t cfg = {
        .wId = ((const probe_cfg_t *)config)->id, .wParent = addr,
        .pchRingBuffer = self->buffer, .hwRingSize = sizeof(self->buffer),
        .ptInterface = &api
    };
    return mbase_Init(&self->base, &cfg);
}

/* Only reachable through init_infos, even under LTO. */
MODUS_DECLARE_OBJECT(probe, First, .id = 1U)
MODUS_DECLARE_OBJECT(probe, Second, .id = 2U)

void SysTick_Handler(void)
{
    mtime_OnSysTick();
    modus_Clock();
    (void)mbase_EventPost(2U, Modus_Event00);
}

/* No vector table or reset handler. Never flash this link probe. */
int firmware(void *flash)
{
    modus_t board = {.ptAppFlash = flash};
#if defined(__riscv)
    const uint32_t hz = 60000000U;
#else
    const uint32_t hz = 170000000U;
#endif
    if (!mtime_Init(hz) || modus_Init(&board) != MODUS_SUCCESS) {
        return MODUS_EFAIL;
    }
#if MWAVEFORM_ENABLE
    mwaveform.Init(NULL);
    mwaveform.AddChannel("sample", 1.0f);
    mwaveform.Start();
#endif
    MODUS_ASSERT(mbase_First() != NULL);
    for (;;) {
        uint8_t value = (uint8_t)mtime_RawNow();
        (void)mbase_MessagePostToRing(1U, &value, 1U);
        modus_Run();
    }
}
