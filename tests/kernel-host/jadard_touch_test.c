/*
 * tests/kernel-host/jadard_touch_test.c - host tests for kernel/input/jadard_touch.c.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <jadard_touch.h>

static int passed, failed;
#define CHECK(name, cond) do { \
    if (cond) { passed++; printf("  PASS: %s\n", name); } \
    else { failed++; printf("  FAIL: %s (line %d)\n", name, __LINE__); } \
} while (0)

struct test_finger {
    uint8_t down;
    uint16_t x;
    uint16_t y;
};

static void build_pkt(uint8_t pkt[JADARD_PKT_LEN], uint8_t seq,
                      const struct test_finger fingers[JADARD_MAX_FINGERS])
{
    memset(pkt, 0, JADARD_PKT_LEN);
    pkt[0] = JADARD_PKT_MAGIC;
    pkt[1] = JADARD_PKT_VERSION;
    pkt[2] = JADARD_MAX_FINGERS;
    pkt[3] = seq;

    for (uint32_t i = 0; i < JADARD_MAX_FINGERS; i++) {
        uint8_t *s = pkt + JADARD_HDR_LEN + i * JADARD_SLOT_LEN;
        s[0] = (uint8_t)((fingers[i].down ? 0x80u : 0x00u) | (i & 0x0Fu));
        s[1] = (uint8_t)(fingers[i].x & 0xFFu);
        s[2] = (uint8_t)((fingers[i].x >> 8) & 0xFFu);
        s[3] = (uint8_t)(fingers[i].y & 0xFFu);
        s[4] = (uint8_t)((fingers[i].y >> 8) & 0xFFu);
    }

    uint8_t csum = 0;
    for (size_t i = 0; i < JADARD_PKT_LEN - 1u; i++) {
        csum ^= pkt[i];
    }
    pkt[JADARD_PKT_LEN - 1u] = csum;
}

static struct input_event pop1(struct input_state *in)
{
    struct input_event e;
    memset(&e, 0xEE, sizeof e);
    if (!input_pop(in, &e)) e.kind = IN_NONE;
    return e;
}

int main(void)
{
    printf("jadard_touch host tests\n");

    struct input_state in;
    struct jadard_touch_dev dev;

    /* --- 1. Init validation --- */
    input_init(&in, JADARD_DEFAULT_WIDTH, JADARD_DEFAULT_HEIGHT);
    CHECK("init rejects NULL dev", jadard_touch_init(NULL, &in, 720, 1600) == -1);
    CHECK("init rejects NULL input", jadard_touch_init(&dev, NULL, 720, 1600) == -1);
    CHECK("init rejects zero width", jadard_touch_init(&dev, &in, 0, 1600) == -1);
    CHECK("init rejects zero height", jadard_touch_init(&dev, &in, 720, 0) == -1);
    CHECK("init succeeds for 720x1600",
          jadard_touch_init(&dev, &in, JADARD_DEFAULT_WIDTH, JADARD_DEFAULT_HEIGHT) == 0 &&
          dev.width == 720 && dev.height == 1600 && dev.max_fingers == 5 &&
          dev.active_slots == 0 && in.ax[ABS_X].valid && in.ax[ABS_Y].valid);

    /* --- 2. Single-finger tap & drag across 720x1600 --- */
    uint8_t pkt[JADARD_PKT_LEN];
    struct test_finger f[JADARD_MAX_FINGERS] = {0};

    /* Tap down at (100, 200) -> scaled (99, 199) */
    f[0] = (struct test_finger){ .down = 1, .x = 100, .y = 200 };
    build_pkt(pkt, 1, f);
    CHECK("single-finger down accepted", jadard_touch_feed_report(&dev, pkt, sizeof pkt) == 0);
    struct input_event e1 = pop1(&in);
    struct input_event e2 = pop1(&in);
    CHECK("single-finger down emits IN_PTR_MOVE then IN_PTR_DOWN",
          e1.kind == IN_PTR_MOVE && e1.x == 99 && e1.y == 199 &&
          e2.kind == IN_PTR_DOWN && e2.key == BTN_TOUCH && e2.x == 99 && e2.y == 199 &&
          pop1(&in).kind == IN_NONE);

    /* Drag to (600, 1400) -> scaled (599, 1399) */
    f[0] = (struct test_finger){ .down = 1, .x = 600, .y = 1400 };
    build_pkt(pkt, 2, f);
    CHECK("single-finger drag accepted", jadard_touch_feed_report(&dev, pkt, sizeof pkt) == 0);
    e1 = pop1(&in);
    CHECK("single-finger drag emits IN_PTR_MOVE without duplicate DOWN",
          e1.kind == IN_PTR_MOVE && e1.x == 599 && e1.y == 1399 &&
          in.button == 1 && pop1(&in).kind == IN_NONE);

    /* Lift finger 0 */
    f[0] = (struct test_finger){ .down = 0, .x = 0, .y = 0 };
    build_pkt(pkt, 3, f);
    CHECK("single-finger up accepted", jadard_touch_feed_report(&dev, pkt, sizeof pkt) == 0);
    e1 = pop1(&in);
    CHECK("single-finger up emits IN_PTR_UP",
          e1.kind == IN_PTR_UP && e1.key == BTN_TOUCH && in.button == 0 &&
          dev.active_slots == 0 && pop1(&in).kind == IN_NONE);

    /* --- 3. Multi-finger touch (finger 0 + finger 1) --- */
    f[0] = (struct test_finger){ .down = 1, .x = 180, .y = 400 };
    f[1] = (struct test_finger){ .down = 1, .x = 540, .y = 1200 };
    build_pkt(pkt, 4, f);
    CHECK("two-finger down accepted", jadard_touch_feed_report(&dev, pkt, sizeof pkt) == 0);
    e1 = pop1(&in);
    e2 = pop1(&in);
    CHECK("two-finger down emits MOVE + DOWN and tracks both slots",
          e1.kind == IN_PTR_MOVE && e1.x == 179 && e1.y == 399 &&
          e2.kind == IN_PTR_DOWN && e2.key == BTN_TOUCH &&
          dev.active_slots == 0x03u && pop1(&in).kind == IN_NONE);

    /* Lift finger 1 while finger 0 remains down */
    f[1] = (struct test_finger){ .down = 0, .x = 0, .y = 0 };
    build_pkt(pkt, 5, f);
    CHECK("finger 1 lift accepted", jadard_touch_feed_report(&dev, pkt, sizeof pkt) == 0);
    CHECK("BTN_TOUCH stays held when finger 1 lifts while finger 0 remains down",
          in.button == 1 && dev.active_slots == 0x01u && pop1(&in).kind == IN_NONE);

    /* Lift finger 0 (both lifted now) */
    f[0] = (struct test_finger){ .down = 0, .x = 0, .y = 0 };
    build_pkt(pkt, 6, f);
    CHECK("finger 0 lift accepted", jadard_touch_feed_report(&dev, pkt, sizeof pkt) == 0);
    e1 = pop1(&in);
    CHECK("BTN_TOUCH releases only when both fingers lift",
          e1.kind == IN_PTR_UP && e1.key == BTN_TOUCH &&
          in.button == 0 && dev.active_slots == 0 && pop1(&in).kind == IN_NONE);

    /* --- 4. Malformed, bad checksum, truncated, out-of-range rejected safely --- */
    struct input_state snap;
    memcpy(&snap, &in, sizeof snap);
    uint64_t ok_before = dev.packets_ok;

    /* Bad checksum */
    f[0] = (struct test_finger){ .down = 1, .x = 50, .y = 50 };
    build_pkt(pkt, 7, f);
    pkt[JADARD_PKT_LEN - 1u] ^= 0x01u;
    CHECK("bad checksum rejected without mutating input_state",
          jadard_touch_feed_report(&dev, pkt, sizeof pkt) == -1 &&
          dev.packets_bad_csum == 1 && dev.packets_ok == ok_before &&
          memcmp(&snap, &in, sizeof snap) == 0);

    /* Truncated packet */
    build_pkt(pkt, 8, f);
    CHECK("truncated packet rejected without mutating input_state",
          jadard_touch_feed_report(&dev, pkt, JADARD_PKT_LEN - 1u) == -1 &&
          dev.packets_ignored == 1 && dev.packets_ok == ok_before &&
          memcmp(&snap, &in, sizeof snap) == 0);

    /* Bad magic */
    build_pkt(pkt, 9, f);
    pkt[0] = 0x00u;
    pkt[JADARD_PKT_LEN - 1u] ^= 0x5Au;
    CHECK("bad magic rejected without mutating input_state",
          jadard_touch_feed_report(&dev, pkt, sizeof pkt) == -1 &&
          dev.packets_ignored == 2 && dev.packets_ok == ok_before &&
          memcmp(&snap, &in, sizeof snap) == 0);

    /* Out-of-range X (>= 720) */
    f[0] = (struct test_finger){ .down = 1, .x = 720, .y = 100 };
    build_pkt(pkt, 10, f);
    CHECK("out-of-range X (>= 720) rejected without mutating input_state",
          jadard_touch_feed_report(&dev, pkt, sizeof pkt) == -1 &&
          dev.packets_ignored == 3 && dev.packets_ok == ok_before &&
          memcmp(&snap, &in, sizeof snap) == 0);

    /* Out-of-range Y (>= 1600) */
    f[0] = (struct test_finger){ .down = 1, .x = 100, .y = 1600 };
    build_pkt(pkt, 11, f);
    CHECK("out-of-range Y (>= 1600) rejected without mutating input_state",
          jadard_touch_feed_report(&dev, pkt, sizeof pkt) == -1 &&
          dev.packets_ignored == 4 && dev.packets_ok == ok_before &&
          memcmp(&snap, &in, sizeof snap) == 0);

    printf("jadard_touch: %d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
