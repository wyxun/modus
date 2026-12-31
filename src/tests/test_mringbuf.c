/**
 * @file    test_mringbuf.c
 * @brief   Check byte-ring behavior at every small-ring wrap point.
 * @author  Modus contributors
 * @date    2026-12-31
 */
#include "utilities/mringbuf.h"
#include "global_define.h"
#include <assert.h>
#include <string.h>

/** @brief Mix scalar and bulk operations at every starting position.
 * @return None. */
static void check_positions(void)
{
    const uint8_t data[] = {1U, 9U, 3U, 7U, 5U, 0U, 2U, 8U};
    uint8_t store[8] = {0};
    uint8_t out[8] = {0};
    mringbuf_t ring = {0};
    assert(mringbuf_Init(NULL, store, 8U) == MODUS_EINVAL);
    assert(mringbuf_Init(&ring, NULL, 8U) == MODUS_EINVAL);
    assert(mringbuf_Init(&ring, store, 0U) == MODUS_EINVAL);
    assert(mringbuf_Init(&ring, store, 7U) == MODUS_EINVAL);

    for (unsigned first = 0U; first < 8U; first++) {
        for (uint16_t n = 0U; n < 8U; n++) {
            assert(mringbuf_Init(&ring, store, 8U) == MODUS_SUCCESS);
            for (unsigned i = 0U; i < first; i++) {
                assert(mringbuf_Write(&ring, 42U) == 1U);
                assert(mringbuf_Read(&ring, NULL) == 1U);
            }
            assert(mringbuf_WriteBulk(&ring, NULL, 8U) == 0U);
            for (unsigned i = 0U; i < n; i++) {
                assert(mringbuf_Write(&ring, data[i]) == 1U);
            }
            assert(mringbuf_GetUsed(&ring) == n);
            assert(mringbuf_GetFree(&ring) == 7U - n);
            assert(mringbuf_WriteBulk(&ring, &data[n], 8U - n) == 7U - n);
            assert(mringbuf_Write(&ring, 0U) == 0U);
            assert(mringbuf_WriteBulk(&ring, data, 8U) == 0U);
            assert(mringbuf_PeekBulk(&ring, NULL, UINT16_MAX) == 7U);
            out[7] = 55U;
            assert(mringbuf_PeekBulk(&ring, out, UINT16_MAX) == 7U);
            assert(out[7] == 55U && memcmp(out, data, 7U) == 0);
            assert(mringbuf_GetUsed(&ring) == 7U);
            assert(mringbuf_ReadBulk(&ring, NULL, n) == n);
            for (unsigned i = n; i < 7U; i++) {
                uint8_t value = 0U;
                assert(mringbuf_Read(&ring, &value) == 1U);
                assert(value == data[i]);
            }
            assert(mringbuf_Read(&ring, &out[7]) == 0U && out[7] == 55U);
            assert(mringbuf_GetUsed(&ring) == 0U);
            assert(mringbuf_WriteBulk(&ring, data, 7U) == 7U);
            (void)memset(out, 0xFF, sizeof(out));
            assert(mringbuf_ReadBulk(&ring, out, n) == n);
            assert(out[n] == 0xFFU);
            assert(mringbuf_GetUsed(&ring) == 7U - n);
            assert(mringbuf_PeekBulk(&ring, &out[n], 7U) == 7U - n);
            assert(memcmp(out, data, 7U) == 0);
            assert(mringbuf_GetUsed(&ring) == 7U - n);
        }
    }
}

/** @brief Cross the wrap of the largest representable queue twice.
 * @return None. */
static void check_maximum(void)
{
    static uint8_t store[32768];
    static uint8_t data[32768];
    static uint8_t out[32768];
    mringbuf_t ring = {0};
    assert(mringbuf_Init(&ring, store, sizeof(store)) == MODUS_SUCCESS);
    for (unsigned i = 0U; i < sizeof(data); i++) {
        data[i] = (uint8_t)i;
    }
    for (unsigned pass = 0U; pass < 3U; pass++) {
        assert(mringbuf_WriteBulk(&ring, data, UINT16_MAX) == 32767U);
        assert(mringbuf_ReadBulk(&ring, out, UINT16_MAX) == 32767U);
        assert(memcmp(data, out, 32767U) == 0);
        assert(mringbuf_GetFree(&ring) == 32767U);
    }
}

/** @brief Exercise all public operations. @return Zero on success. */
int main(void)
{
    check_positions();
    check_maximum();
    return 0;
}
