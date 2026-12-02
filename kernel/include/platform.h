/*
 * kernel/include/platform.h — Board & SoC platform abstraction layer.
 *
 * Detects the running hardware platform from the flattened device tree (FDT)
 * and provides board-level capabilities (display geometry, storage controller,
 * console, interrupt controller, and QEMU-only paravirtualized peripherals).
 */
#ifndef AURORA_PLATFORM_H
#define AURORA_PLATFORM_H

#include <stdint.h>
#include <mm.h>

enum aurora_platform_id {
    PLAT_UNKNOWN = 0,
    PLAT_QEMU_VIRT = 1,
    PLAT_MT6765 = 2,
    PLAT_GALAXY_F04 = 3,
};

struct aurora_board_display {
    uint32_t width;
    uint32_t height;
    uint32_t dpi;
    uint32_t stride_bytes;
    int portrait;
};

struct aurora_platform_info {
    enum aurora_platform_id id;
    const char *name;
    struct fdt_platform fdt_plat;
    struct fdt_console fdt_con;
    int have_console;
    struct aurora_board_display display;
    uint64_t msdc0_base;
    uint32_t msdc0_irq;
    int has_virtio_blk;
    int has_fwcfg;
};

/*
 * Populate *out by parsing the device tree at fdt.
 * Returns FDT_OK (0) on success, or a negative FDT_ERR_* code if fdt is NULL
 * or malformed. Unknown compatible strings succeed with id == PLAT_UNKNOWN.
 */
int platform_detect_from_fdt(const void *fdt, struct aurora_platform_info *out);

#endif
