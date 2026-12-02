/*
 * kernel/gfx/display_hal.c - generic display HAL and preset panel descriptors.
 */
#include <display_hal.h>

struct display_panel_info display_panel_galaxy_f04(void)
{
    struct display_panel_info info = {
        .width = 720u,
        .height = 1600u,
        .dpi = 300u,
        .format = GFX_FMT_XRGB8888,
        .stride_bytes = 2880u,
        .buf_bytes = (uint64_t)720u * 1600u * GFX_BPP_BYTES,
        .transport = DISPLAY_TRANSPORT_MTK_DSI
    };
    return info;
}

struct display_panel_info display_panel_qemu_ramfb(void)
{
    struct display_panel_info info = {
        .width = 1024u,
        .height = 768u,
        .dpi = 96u,
        .format = GFX_FMT_XRGB8888,
        .stride_bytes = 4096u,
        .buf_bytes = (uint64_t)1024u * 768u * GFX_BPP_BYTES,
        .transport = DISPLAY_TRANSPORT_RAMFB
    };
    return info;
}

static int validate_panel(const struct display_panel_info *panel)
{
    if (!panel) return GFX_EARG;
    if (panel->width == 0u || panel->height == 0u ||
        panel->width > GFX_MAX_DIM || panel->height > GFX_MAX_DIM) {
        return GFX_ESIZE;
    }
    if (panel->format != GFX_FMT_XRGB8888) {
        return GFX_EFORMAT;
    }
    uint64_t row_bytes = (uint64_t)panel->width * GFX_BPP_BYTES;
    if ((uint64_t)panel->stride_bytes < row_bytes ||
        (panel->stride_bytes % GFX_BPP_BYTES) != 0u) {
        return GFX_ESIZE;
    }
    uint64_t min_bytes = (uint64_t)(panel->height - 1u) * panel->stride_bytes + row_bytes;
    if (panel->buf_bytes < min_bytes) {
        return GFX_ESIZE;
    }
    if (panel->transport != DISPLAY_TRANSPORT_RAMFB &&
        panel->transport != DISPLAY_TRANSPORT_MTK_DSI) {
        return GFX_EARG;
    }
    return GFX_OK;
}

int display_hal_init(struct display_hal *hal,
                     const struct display_panel_info *panel,
                     const struct display_hal_ops *ops,
                     void *ctx)
{
    if (!hal || !panel) return GFX_EARG;

    hal->initialized = 0u;
    hal->ops = NULL;
    hal->ctx = NULL;
    hal->backlight = 0u;
    hal->presents_ok = 0u;
    hal->presents_failed = 0u;

    int rc = validate_panel(panel);
    if (rc != GFX_OK) return rc;

    if (!ops || !ops->present) return GFX_ENODEV;

    hal->panel = *panel;
    hal->ops = ops;
    hal->ctx = ctx;

    if (ops->init) {
        rc = ops->init(ctx, &hal->panel);
        if (rc != GFX_OK) {
            hal->ops = NULL;
            hal->ctx = NULL;
            return rc;
        }
    }

    hal->initialized = 1u;
    return GFX_OK;
}

int display_hal_present(struct display_hal *hal,
                        const struct gfx_surface *surface)
{
    if (!hal || !surface) {
        if (hal) hal->presents_failed++;
        return GFX_EARG;
    }
    if (!hal->ops || !hal->ops->present) {
        hal->presents_failed++;
        return GFX_ENODEV;
    }
    if (!hal->initialized) {
        hal->presents_failed++;
        return GFX_ESTATE;
    }

    int rc = gfx_surface_check(surface);
    if (rc != GFX_OK) {
        hal->presents_failed++;
        return rc;
    }
    if (surface->width != hal->panel.width || surface->height != hal->panel.height) {
        hal->presents_failed++;
        return GFX_ESIZE;
    }
    if (surface->format != hal->panel.format) {
        hal->presents_failed++;
        return GFX_EFORMAT;
    }

    rc = hal->ops->present(hal->ctx, surface);
    if (rc != GFX_OK) {
        hal->presents_failed++;
        return rc;
    }

    hal->presents_ok++;
    return GFX_OK;
}

int display_hal_set_backlight(struct display_hal *hal, uint32_t level)
{
    if (!hal) return GFX_EARG;
    if (level > DISPLAY_BACKLIGHT_MAX) return GFX_EARG;
    if (!hal->ops || !hal->ops->set_backlight) return GFX_ENODEV;
    if (!hal->initialized) return GFX_ESTATE;

    int rc = hal->ops->set_backlight(hal->ctx, level);
    if (rc != GFX_OK) return rc;

    hal->backlight = level;
    return GFX_OK;
}
