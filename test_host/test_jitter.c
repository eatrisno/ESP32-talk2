#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "jitter.h"

static void test_in_order(void)
{
    jitter_t jb;
    jb_reset(&jb, 1);

    uint8_t d0[] = {0x10, 0x20};
    uint8_t d1[] = {0x30, 0x40};
    uint8_t d2[] = {0x50, 0x60};

    assert(jb_put(&jb, 0, d0, sizeof(d0), 0) == JB_PUT_OK);
    const uint8_t *out = NULL;
    size_t len = 0;

    // Only 1 frame put, preroll needs 2 -> NOT_READY
    assert(jb_get(&jb, 10, &out, &len) == JB_NOT_READY);

    assert(jb_put(&jb, 1, d1, sizeof(d1), 20) == JB_PUT_OK);
    // Now 2 frames buffered -> should play frame 0
    assert(jb_get(&jb, 40, &out, &len) == JB_FRAME);
    assert(len == sizeof(d0) && out[0] == 0x10 && out[1] == 0x20);

    // Frame 1
    assert(jb_get(&jb, 80, &out, &len) == JB_FRAME);
    assert(len == sizeof(d1) && out[0] == 0x30 && out[1] == 0x40);

    // Empty now -> MISSING
    assert(jb_get(&jb, 120, &out, &len) == JB_MISSING);

    assert(jb_put(&jb, 2, d2, sizeof(d2), 140) == JB_LATE);
    assert(jb.stats.late == 1);
}

static void test_reorder_and_dup(void)
{
    jitter_t jb;
    jb_reset(&jb, 2);

    uint8_t d0[] = {1};
    uint8_t d1[] = {2};

    // Frame 0 arrives
    assert(jb_put(&jb, 0, d0, sizeof(d0), 0) == JB_PUT_OK);
    // Duplicate frame 0
    assert(jb_put(&jb, 0, d0, sizeof(d0), 5) == JB_DUP);
    assert(jb.stats.dup == 1);

    // Frame 1 arrives
    assert(jb_put(&jb, 1, d1, sizeof(d1), 10) == JB_PUT_OK);

    const uint8_t *out = NULL;
    size_t len = 0;
    assert(jb_get(&jb, 20, &out, &len) == JB_FRAME);
    assert(out[0] == 1);
    assert(jb_get(&jb, 60, &out, &len) == JB_FRAME);
    assert(out[0] == 2);
}

static void test_trimming(void)
{
    jitter_t jb;
    jb_reset(&jb, 3);

    uint8_t d[] = {99};
    // Put 8 frames (0..7) -> exceeds TRIM_HIGH (6)
    for (int i = 0; i < 8; i++) {
        assert(jb_put(&jb, (uint16_t)i, d, sizeof(d), 0) == JB_PUT_OK);
    }

    const uint8_t *out = NULL;
    size_t len = 0;
    // Getting a frame triggers trimming from 8 down to 3 remaining
    assert(jb_get(&jb, 40, &out, &len) == JB_FRAME);
    assert(jb.stats.trim > 0);
}

static void test_end_marker(void)
{
    jitter_t jb;
    jb_reset(&jb, 4);

    uint8_t d0[] = {1};
    uint8_t d1[] = {2};
    assert(jb_put(&jb, 0, d0, sizeof(d0), 0) == JB_PUT_OK);
    assert(jb_put(&jb, 1, d1, sizeof(d1), 10) == JB_PUT_OK);
    jb_mark_end(&jb);

    const uint8_t *out = NULL;
    size_t len = 0;
    assert(jb_get(&jb, 40, &out, &len) == JB_FRAME);
    assert(jb_get(&jb, 80, &out, &len) == JB_FRAME);
    // End marked and no frames ahead -> JB_ENDED
    assert(jb_get(&jb, 120, &out, &len) == JB_ENDED);
}

int main(void)
{
    test_in_order();
    test_reorder_and_dup();
    test_trimming();
    test_end_marker();
    puts("test_jitter OK");
    return 0;
}
