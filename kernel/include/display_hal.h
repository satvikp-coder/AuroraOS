/*
 * kernel/include/display_hal.h - generic display hardware abstraction layer.
 *
 * Separates display transport (QEMU ramfb, MediaTek MIPI DSI) from the
 * backend-independent struct gfx_surface. Host-tested under ASan/UBSan.
 *
 * Note: Physical MTK MIPI DSI PHY/controller register programming and panel
 * power-on sequences for Samsung Galaxy F04 (SM-E045F) are unverified on
 * real hardware.
 */
#ifndef AURORA_DISPLAY_HAL_H
#define AURORA_DISPLAY_HAL_H

#include <stddef.h>
#include <stdint.h>
#include <gfx.h>

#define DISPLAY_BACKLIGHT_MAX 255u

enum display_transport {
    DISPLAY_TRANSPORT_NONE = 0,
    DISPLAY_TRANSPORT_RAMFB = 1,
    DISPLAY_TRANSPORT_MTK_DSI = 2
};

struct display_panel_info {
    uint32_t width;
    uint32_t height;
    uint32_t dpi;
    uint32_t format;                   /* GFX_FMT_* */
    uint32_t stride_bytes;
    uint64_t buf_bytes;
    enum display_transport transport;
};

struct display_hal_ops {
    int (*init)(void *ctx, const struct display_panel_info *panel);
    int (*present)(void *ctx, const struct gfx_surface *surface);
    int (*set_backlight)(void *ctx, uint32_t level);
};

struct display_hal {
    struct display_panel_info panel;
    const struct display_hal_ops *ops;
    void *ctx;
    uint32_t backlight;
    uint8_t initialized;
    uint64_t presents_ok;
    uint64_t presents_failed;
};

/* Preset panel descriptors. */
struct display_panel_info display_panel_galaxy_f04(void);
struct display_panel_info display_panel_qemu_ramfb(void);

/* Bind a panel descriptor and transport ops to `hal` and invoke ops->init if
 * provided. Returns GFX_OK (0) on success, GFX_ENODEV when no transport ops
 * are bound, or negative GFX_E* on invalid panel geometry/format. */
int display_hal_init(struct display_hal *hal,
                     const struct display_panel_info *panel,
                     const struct display_hal_ops *ops,
                     void *ctx);

/* Validate `surface` against `hal->panel` and present it via the bound
 * transport. Safely fails with GFX_ENODEV when no transport is bound. */
int display_hal_present(struct display_hal *hal,
                        const struct gfx_surface *surface);

/* Set panel backlight in [0, DISPLAY_BACKLIGHT_MAX]. Safely fails with
 * GFX_ENODEV when no transport or backlight op is bound. */
int display_hal_set_backlight(struct display_hal *hal, uint32_t level);

#endif
