/*
 * kernel/platform/platform.c — FDT-driven board and SoC platform detection.
 */
#include <platform.h>

#define FDT_BEGIN_NODE 1u
#define FDT_END_NODE   2u
#define FDT_PROP       3u
#define FDT_END        9u

static uint32_t plat_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  | (uint32_t)p[3];
}

static int plat_streq(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

static int plat_has_string(const uint8_t *val, uint32_t len, const char *needle)
{
    uint32_t i = 0;
    while (i < len) {
        const char *s = (const char *)(val + i);
        uint32_t rem = len - i;
        uint32_t j = 0;
        while (j < rem && s[j]) {
            j++;
        }
        if (j < rem && plat_streq(s, needle)) {
            return 1;
        }
        i += j + 1u;
    }
    return 0;
}

static void plat_zero(void *dst, size_t n)
{
    uint8_t *p = (uint8_t *)dst;
    for (size_t i = 0; i < n; i++) {
        p[i] = 0;
    }
}

static enum aurora_platform_id detect_root_compatible(const void *fdt)
{
    const uint8_t *b = (const uint8_t *)fdt;
    uint32_t off_struct = plat_be32(b + 8);
    uint32_t off_str = plat_be32(b + 12);
    uint32_t size_str = plat_be32(b + 32);
    uint32_t size_struct = plat_be32(b + 36);
    uint32_t o = off_struct;
    uint32_t end = off_struct + size_struct;
    int depth = 0;

    while ((uint64_t)o + 4u <= end) {
        uint32_t tok = plat_be32(b + o);
        o += 4u;
        if (tok == FDT_BEGIN_NODE) {
            const char *name = (const char *)(b + o);
            uint32_t len = 0;
            while ((uint64_t)o + len < end && name[len]) {
                len++;
            }
            depth++;
            o += (len + 1u + 3u) & ~3u;
        } else if (tok == FDT_END_NODE) {
            depth--;
            if (depth <= 0) {
                break;
            }
        } else if (tok == FDT_PROP) {
            uint32_t len = plat_be32(b + o);
            uint32_t noff = plat_be32(b + o + 4);
            o += 8u;
            if (depth == 1 && noff < size_str) {
                const char *pname = (const char *)(b + off_str + noff);
                const uint8_t *val = b + o;
                if (plat_streq(pname, "compatible")) {
                    if (plat_has_string(val, len, "samsung,m04") ||
                        plat_has_string(val, len, "samsung,a04e")) {
                        return PLAT_GALAXY_F04;
                    }
                    if (plat_has_string(val, len, "mediatek,mt6765")) {
                        return PLAT_MT6765;
                    }
                    if (plat_has_string(val, len, "linux,dummy-virt")) {
                        return PLAT_QEMU_VIRT;
                    }
                }
            }
            o += (len + 3u) & ~3u;
        } else if (tok == FDT_END) {
            break;
        }
    }
    return PLAT_UNKNOWN;
}

int platform_detect_from_fdt(const void *fdt, struct aurora_platform_info *out)
{
    if (!out) {
        return FDT_ERR_NULL;
    }

    plat_zero(out, sizeof(*out));
    out->id = PLAT_UNKNOWN;
    out->name = "unknown";

    int rc = fdt_platform_parse(fdt, &out->fdt_plat);
    if (rc != FDT_OK) {
        return rc;
    }

    rc = fdt_console_parse(fdt, &out->fdt_con);
    if (rc != FDT_OK) {
        return rc;
    }
    if (out->fdt_con.reg_base != 0) {
        out->have_console = 1;
    }

    out->id = detect_root_compatible(fdt);
    switch (out->id) {
    case PLAT_QEMU_VIRT:
        out->name = "qemu-virt";
        out->display.width = 1024u;
        out->display.height = 768u;
        out->display.dpi = 96u;
        out->display.stride_bytes = 1024u * 4u;
        out->display.portrait = 0;
        out->msdc0_base = 0;
        out->msdc0_irq = 0;
        out->has_virtio_blk = 1;
        out->has_fwcfg = 1;
        break;
    case PLAT_GALAXY_F04:
        out->name = "samsung-galaxy-f04";
        out->display.width = 720u;
        out->display.height = 1600u;
        out->display.dpi = 300u;
        out->display.stride_bytes = 720u * 4u;
        out->display.portrait = 1;
        out->msdc0_base = 0x11230000ULL;
        out->msdc0_irq = 111u;
        out->has_virtio_blk = 0;
        out->has_fwcfg = 0;
        break;
    case PLAT_MT6765:
        out->name = "mt6765";
        out->msdc0_base = 0x11230000ULL;
        out->msdc0_irq = 111u;
        out->has_virtio_blk = 0;
        out->has_fwcfg = 0;
        break;
    case PLAT_UNKNOWN:
    default:
        out->id = PLAT_UNKNOWN;
        out->name = "unknown";
        break;
    }

    return FDT_OK;
}
