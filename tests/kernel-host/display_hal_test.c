/*
 * tests/kernel-host/display_hal_test.c - host tests for display_hal and jadard_touch bus transport.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <display_hal.h>
#include <jadard_touch.h>

static int passed, failed;
#define CHECK(name, cond) do { \
    if (cond) { passed++; printf("  PASS: %s\n", name); } \
    else { failed++; printf("  FAIL: %s (line %d)\n", name, __LINE__); } \
} while (0)

struct mock_display_ctx {
    int init_calls;
    int present_calls;
    int backlight_calls;
    uint32_t last_backlight;
    uint32_t last_width;
    uint32_t last_height;
    int fail_present;
};

static int mock_disp_init(void *ctx, const struct display_panel_info *panel)
{
    struct mock_display_ctx *m = (struct mock_display_ctx *)ctx;
    m->init_calls++;
    m->last_width = panel->width;
    m->last_height = panel->height;
    return GFX_OK;
}

static int mock_disp_present(void *ctx, const struct gfx_surface *surface)
{
    struct mock_display_ctx *m = (struct mock_display_ctx *)ctx;
    m->present_calls++;
    if (m->fail_present) return GFX_ENODEV;
    m->last_width = surface->width;
    m->last_height = surface->height;
    return GFX_OK;
}

static int mock_disp_backlight(void *ctx, uint32_t level)
{
    struct mock_display_ctx *m = (struct mock_display_ctx *)ctx;
    m->backlight_calls++;
    m->last_backlight = level;
    return GFX_OK;
}

struct mock_bus_ctx {
    uint8_t next_pkt[JADARD_PKT_LEN];
    size_t next_len;
    int fail_read;
    int fail_reset;
    int fail_irq_ack;
    int reset_calls;
    int irq_ack_calls;
};

static int mock_bus_read(void *ctx, uint8_t *buf, size_t max_len, size_t *out_len)
{
    struct mock_bus_ctx *b = (struct mock_bus_ctx *)ctx;
    if (b->fail_read) return -1;
    if (b->next_len > max_len) return -1;
    memcpy(buf, b->next_pkt, b->next_len);
    *out_len = b->next_len;
    return 0;
}

static int mock_bus_reset(void *ctx)
{
    struct mock_bus_ctx *b = (struct mock_bus_ctx *)ctx;
    b->reset_calls++;
    return b->fail_reset ? -1 : 0;
}

static int mock_bus_irq_ack(void *ctx)
{
    struct mock_bus_ctx *b = (struct mock_bus_ctx *)ctx;
    b->irq_ack_calls++;
    return b->fail_irq_ack ? -1 : 0;
}

static void build_touch_pkt(uint8_t pkt[JADARD_PKT_LEN], uint8_t seq,
                            uint8_t down, uint16_t x, uint16_t y)
{
    memset(pkt, 0, JADARD_PKT_LEN);
    pkt[0] = JADARD_PKT_MAGIC;
    pkt[1] = JADARD_PKT_VERSION;
    pkt[2] = JADARD_MAX_FINGERS;
    pkt[3] = seq;

    for (uint32_t i = 0; i < JADARD_MAX_FINGERS; i++) {
        uint8_t *s = pkt + JADARD_HDR_LEN + i * JADARD_SLOT_LEN;
        if (i == 0 && down) {
            s[0] = 0x80u;
            s[1] = (uint8_t)(x & 0xFFu);
            s[2] = (uint8_t)((x >> 8) & 0xFFu);
            s[3] = (uint8_t)(y & 0xFFu);
            s[4] = (uint8_t)((y >> 8) & 0xFFu);
        } else {
            s[0] = (uint8_t)(i & 0x0Fu);
        }
    }

    uint8_t csum = 0;
    for (size_t i = 0; i < JADARD_PKT_LEN - 1u; i++) {
        csum ^= pkt[i];
    }
    pkt[JADARD_PKT_LEN - 1u] = csum;
}

int main(void)
{
    printf("display_hal & jadard_touch bus host tests\n");

    /* --- 1. Preset panel descriptors --- */
    struct display_panel_info f04 = display_panel_galaxy_f04();
    CHECK("galaxy_f04 geometry 720x1600 @ 300 dpi",
          f04.width == 720u && f04.height == 1600u && f04.dpi == 300u);
    CHECK("galaxy_f04 XRGB8888 stride=2880 buf_bytes=4608000 MTK_DSI",
          f04.format == GFX_FMT_XRGB8888 && f04.stride_bytes == 2880u &&
          f04.buf_bytes == (uint64_t)720u * 1600u * 4u &&
          f04.transport == DISPLAY_TRANSPORT_MTK_DSI);

    struct display_panel_info ramfb = display_panel_qemu_ramfb();
    CHECK("qemu_ramfb geometry 1024x768 stride=4096 XRGB8888 RAMFB",
          ramfb.width == 1024u && ramfb.height == 768u &&
          ramfb.format == GFX_FMT_XRGB8888 && ramfb.stride_bytes == 4096u &&
          ramfb.transport == DISPLAY_TRANSPORT_RAMFB);

    /* --- 2. Unbound transport refusal & validation --- */
    uint8_t *fb = (uint8_t *)calloc(1, (size_t)f04.buf_bytes);
    struct gfx_surface surf = {
        .pixels = fb,
        .size_bytes = f04.buf_bytes,
        .width = f04.width,
        .height = f04.height,
        .stride_bytes = f04.stride_bytes,
        .format = f04.format
    };

    struct display_hal unbound;
    memset(&unbound, 0, sizeof unbound);
    CHECK("unbound present safely fails with GFX_ENODEV",
          display_hal_present(&unbound, &surf) == GFX_ENODEV);
    CHECK("unbound backlight safely fails with GFX_ENODEV",
          display_hal_set_backlight(&unbound, 128u) == GFX_ENODEV);
    CHECK("init with NULL ops refuses with GFX_ENODEV",
          display_hal_init(&unbound, &f04, NULL, NULL) == GFX_ENODEV);
    CHECK("init with NULL hal refuses with GFX_EARG",
          display_hal_init(NULL, &f04, NULL, NULL) == GFX_EARG);

    struct display_panel_info bad_panel = f04;
    bad_panel.stride_bytes = 100u;
    struct mock_display_ctx mdisp = {0};
    struct display_hal_ops disp_ops = {
        .init = mock_disp_init,
        .present = mock_disp_present,
        .set_backlight = mock_disp_backlight
    };
    struct display_hal hal;
    CHECK("init rejects undersized stride",
          display_hal_init(&hal, &bad_panel, &disp_ops, &mdisp) == GFX_ESIZE);

    /* --- 3. Bound display HAL present & backlight --- */
    CHECK("init succeeds for galaxy_f04 with mock ops",
          display_hal_init(&hal, &f04, &disp_ops, &mdisp) == GFX_OK &&
          mdisp.init_calls == 1 && hal.initialized == 1u);
    CHECK("present succeeds for valid 720x1600 surface",
          display_hal_present(&hal, &surf) == GFX_OK &&
          mdisp.present_calls == 1 && hal.presents_ok == 1u);

    struct gfx_surface wrong_dim = surf;
    wrong_dim.width = 1024u;
    CHECK("present rejects mismatched surface dimensions",
          display_hal_present(&hal, &wrong_dim) == GFX_ESIZE &&
          hal.presents_failed == 1u);

    CHECK("set_backlight succeeds for 180",
          display_hal_set_backlight(&hal, 180u) == GFX_OK &&
          hal.backlight == 180u && mdisp.last_backlight == 180u);
    CHECK("set_backlight rejects > DISPLAY_BACKLIGHT_MAX",
          display_hal_set_backlight(&hal, DISPLAY_BACKLIGHT_MAX + 1u) == GFX_EARG &&
          hal.backlight == 180u);

    /* --- 4. Jadard touch bus transport --- */
    struct input_state in;
    struct jadard_touch_dev tdev;
    input_init(&in, JADARD_DEFAULT_WIDTH, JADARD_DEFAULT_HEIGHT);
    CHECK("jadard_touch_init 720x1600 succeeds",
          jadard_touch_init(&tdev, &in, JADARD_DEFAULT_WIDTH, JADARD_DEFAULT_HEIGHT) == 0);

    CHECK("poll_bus refuses when no bus is bound",
          jadard_touch_poll_bus(&tdev) == -1 && tdev.bus_errors == 1u);
    CHECK("reset refuses when no bus is bound",
          jadard_touch_reset(&tdev) == -1 && tdev.bus_errors == 2u);

    struct mock_bus_ctx mbus = {0};
    struct jadard_bus_ops bus_ops = {
        .read_packet = mock_bus_read,
        .reset_gpio = mock_bus_reset,
        .irq_ack = mock_bus_irq_ack
    };
    CHECK("bind_bus rejects NULL ops",
          jadard_touch_bind_bus(&tdev, NULL, &mbus) == -1);
    CHECK("bind_bus succeeds with mock bus_ops",
          jadard_touch_bind_bus(&tdev, &bus_ops, &mbus) == 0);
    CHECK("jadard_touch_reset invokes reset_gpio",
          jadard_touch_reset(&tdev) == 0 && mbus.reset_calls == 1);

    build_touch_pkt(mbus.next_pkt, 1, 1, 360u, 800u);
    mbus.next_len = JADARD_PKT_LEN;
    CHECK("poll_bus delivers valid 720x1600 touch packet",
          jadard_touch_poll_bus(&tdev) == 0 &&
          tdev.packets_ok == 1u && mbus.irq_ack_calls == 1);

    struct input_event e1, e2;
    CHECK("poll_bus produced IN_PTR_MOVE + IN_PTR_DOWN",
          input_pop(&in, &e1) == 1 && e1.kind == IN_PTR_MOVE &&
          e1.x == 359 && e1.y == 799 &&
          input_pop(&in, &e2) == 1 && e2.kind == IN_PTR_DOWN &&
          e2.key == BTN_TOUCH);

    mbus.fail_read = 1;
    uint64_t prev_ok = tdev.packets_ok;
    CHECK("poll_bus refuses on bus read error without feeding input",
          jadard_touch_poll_bus(&tdev) == -1 &&
          tdev.bus_errors == 3u && tdev.packets_ok == prev_ok &&
          input_pop(&in, &e1) == 0);

    free(fb);
    printf("Results: %d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
