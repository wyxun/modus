/**
 * @file malformed.c
 * @brief Reject a broken startup descriptor and process the next one.
 * @author Codex
 * @date 2026-12-31
 */
#include <assert.h>
#include "modus.h"

static unsigned s_wCalls;

/** @brief Only the final record may run.
 * @param addr Counter address. @param cfg Expected zero config.
 * @return MODUS_SUCCESS. */
static int test_Init(uintptr_t addr, uintptr_t cfg)
{
    assert(addr == (uintptr_t)&s_wCalls && cfg == 0U);
    ++s_wCalls;
    return MODUS_SUCCESS;
}

/* Use one array so link order cannot move the valid record to the front. */
INIT_SECTION const modus_init_info_t records[] = {
#if defined(MDI_NULL_OBJECT)
    { .pfcnInitFunc = test_Init, .wObjectAddr = 0U },
#else
    { .pfcnInitFunc = NULL, .wObjectAddr = (uintptr_t)&s_wCalls },
#endif
    { .pfcnInitFunc = test_Init, .wObjectAddr = (uintptr_t)&s_wCalls },
};

/** @brief Check validation with default board hooks. @return Zero. */
int main(void)
{
    modus_t hw = {0};
    assert(modus_Init(&hw) == MODUS_EINVAL);
    assert(s_wCalls == 1U);
    modus_Run();
    modus_Clock();
    return 0;
}
