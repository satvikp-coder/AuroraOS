/*
 * tests/kernel-host/platform_test.c — host-side tests for kernel/platform/platform.c
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <platform.h>

static int passed, failed;
#define CHECK(name, cond) do { \
    if (cond) { passed++; } \
    else { failed++; printf("  FAIL: %s (line %d)\n", name, __LINE__); } \
} while (0)

struct fb {
    _Alignas(8) uint8_t out[16384];
    uint8_t st[8192];
    uint32_t sl;
    char str[2048];
    uint32_t strl;
    uint32_t total;
};

static void p32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static void p64(uint8_t *p, uint64_t v)
{
    p32(p, (uint32_t)(v >> 32));
    p32(p + 4, (uint32_t)v);
}

static void fb_init(struct fb *b)
{
    memset(b, 0, sizeof(*b));
}

static void tok(struct fb *b, uint32_t t)
{
    p32(b->st + b->sl, t);
    b->sl += 4;
}

static void fb_begin(struct fb *b, const char *name)
{
    tok(b, 1);
    size_t n = strlen(name) + 1;
    memcpy(b->st + b->sl, name, n);
    b->sl += (uint32_t)((n + 3u) & ~3u);
}

static void fb_end(struct fb *b)
{
    tok(b, 2);
}

static uint32_t stroff(struct fb *b, const char *n)
{
    uint32_t o = b->strl;
    size_t l = strlen(n) + 1;
    memcpy(b->str + b->strl, n, l);
    b->strl += (uint32_t)l;
    return o;
}

static void fb_prop(struct fb *b, const char *name, const void *d, uint32_t len)
{
    tok(b, 3);
    p32(b->st + b->sl, len);
    b->sl += 4;
    p32(b->st + b->sl, stroff(b, name));
    b->sl += 4;
    memcpy(b->st + b->sl, d, len);
    b->sl += (len + 3u) & ~3u;
}

static void fb_u32(struct fb *b, const char *name, uint32_t v)
{
    uint8_t t[4];
    p32(t, v);
    fb_prop(b, name, t, 4);
}

static void fb_reg(struct fb *b, const char *name, int ac, int sc, const uint64_t *vals, int ntuples)
{
    uint8_t t[256];
    uint32_t n = 0;
    for (int i = 0; i < ntuples; i++) {
        uint64_t a = vals[2 * i];
        uint64_t s = vals[2 * i + 1];
        if (ac == 2) { p64(t + n, a); n += 8; } else { p32(t + n, (uint32_t)a); n += 4; }
        if (sc == 2) { p64(t + n, s); n += 8; } else { p32(t + n, (uint32_t)s); n += 4; }
    }
    fb_prop(b, name, t, n);
}

static void fb_timer_irqs(struct fb *b)
{
    uint32_t cells[12] = {
        1, 13, 0xf08,
        1, 14, 0xf08,
        1, 11, 0xf08,
        1, 10, 0xf08,
    };
    uint8_t raw[48];
    for (int i = 0; i < 12; i++) {
        p32(raw + 4 * i, cells[i]);
    }
    fb_prop(b, "interrupts", raw, sizeof(raw));
}

static void fb_finish(struct fb *b)
{
    tok(b, 9);
    uint32_t off_rsv = 40;
    uint32_t off_struct = off_rsv + 16;
    uint32_t off_str = off_struct + b->sl;
    b->total = off_str + b->strl;
    memset(b->out, 0, sizeof(b->out));
    p32(b->out, 0xd00dfeedU);
    p32(b->out + 4, b->total);
    p32(b->out + 8, off_struct);
    p32(b->out + 12, off_str);
    p32(b->out + 16, off_rsv);
    p32(b->out + 20, 17);
    p32(b->out + 24, 16);
    p32(b->out + 28, 0);
    p32(b->out + 32, b->strl);
    p32(b->out + 36, b->sl);
    memcpy(b->out + off_struct, b->st, b->sl);
    memcpy(b->out + off_str, b->str, b->strl);
}

static void add_memory(struct fb *b, uint64_t base, uint64_t size)
{
    uint64_t r[2] = { base, size };
    fb_begin(b, "memory@40000000");
    fb_prop(b, "device_type", "memory", 7);
    fb_reg(b, "reg", 2, 2, r, 1);
    fb_end(b);
}

static void add_timer(struct fb *b)
{
    fb_begin(b, "timer");
    fb_prop(b, "compatible", "arm,armv8-timer", 16);
    fb_timer_irqs(b);
    fb_end(b);
}

int main(void)
{
    struct fb b;
    struct aurora_platform_info info;
    int rc;

    /* 1. QEMU virt DTB (linux,dummy-virt, GICv2, PL011 0x09000000) */
    fb_init(&b);
    fb_begin(&b, "");
    fb_u32(&b, "#address-cells", 2);
    fb_u32(&b, "#size-cells", 2);
    fb_prop(&b, "compatible", "linux,dummy-virt", 17);
    add_memory(&b, 0x40000000ULL, 0x10000000ULL);
    {
        uint64_t gic_reg[4] = { 0x08000000ULL, 0x10000ULL, 0x08010000ULL, 0x10000ULL };
        fb_begin(&b, "intc@8000000");
        fb_prop(&b, "compatible", "arm,cortex-a15-gic", 19);
        fb_reg(&b, "reg", 2, 2, gic_reg, 2);
        fb_end(&b);
    }
    add_timer(&b);
    {
        uint64_t uart_reg[2] = { 0x09000000ULL, 0x1000ULL };
        fb_begin(&b, "pl011@9000000");
        fb_prop(&b, "compatible", "arm,pl011", 10);
        fb_reg(&b, "reg", 2, 2, uart_reg, 1);
        fb_end(&b);
    }
    fb_end(&b);
    fb_finish(&b);

    rc = platform_detect_from_fdt(b.out, &info);
    CHECK("qemu virt rc == FDT_OK", rc == FDT_OK);
    CHECK("qemu virt id == PLAT_QEMU_VIRT", info.id == PLAT_QEMU_VIRT);
    CHECK("qemu virt name", strcmp(info.name, "qemu-virt") == 0);
    CHECK("qemu virt gic_version == 2", info.fdt_plat.gic_version == 2);
    CHECK("qemu virt console PL011 0x09000000", info.have_console == 1 && info.fdt_con.kind == CONSOLE_PL011 && info.fdt_con.reg_base == 0x09000000ULL && info.fdt_con.is_mtk == 0);
    CHECK("qemu virt display 1024x768", info.display.width == 1024 && info.display.height == 768 && info.display.portrait == 0 && info.display.stride_bytes == 4096);
    CHECK("qemu virt has_virtio_blk=1", info.has_virtio_blk == 1 && info.has_fwcfg == 1);
    CHECK("qemu virt msdc0 == 0", info.msdc0_base == 0 && info.msdc0_irq == 0);

    /* 2. MT6765 + Galaxy F04 DTB (samsung,m04 + mediatek,mt6765, GICv3, uart0@11002000) */
    fb_init(&b);
    fb_begin(&b, "");
    fb_u32(&b, "#address-cells", 2);
    fb_u32(&b, "#size-cells", 2);
    {
        const char compat[] = "samsung,m04\0mediatek,mt6765";
        fb_prop(&b, "compatible", compat, sizeof(compat));
    }
    add_memory(&b, 0x40000000ULL, 0x40000000ULL);
    {
        uint64_t gic_reg[4] = { 0x0c000000ULL, 0x40000ULL, 0x0c100000ULL, 0x100000ULL };
        fb_begin(&b, "interrupt-controller@c000000");
        fb_prop(&b, "compatible", "arm,gic-v3", 11);
        fb_reg(&b, "reg", 2, 2, gic_reg, 2);
        fb_end(&b);
    }
    add_timer(&b);
    {
        uint64_t uart_reg[2] = { 0x11002000ULL, 0x1000ULL };
        fb_begin(&b, "uart0@11002000");
        fb_prop(&b, "compatible", "mediatek,mt6765-uart", 21);
        fb_reg(&b, "reg", 2, 2, uart_reg, 1);
        fb_end(&b);
    }
    fb_end(&b);
    fb_finish(&b);

    rc = platform_detect_from_fdt(b.out, &info);
    CHECK("galaxy f04 rc == FDT_OK", rc == FDT_OK);
    CHECK("galaxy f04 id == PLAT_GALAXY_F04", info.id == PLAT_GALAXY_F04);
    CHECK("galaxy f04 name", strcmp(info.name, "samsung-galaxy-f04") == 0);
    CHECK("galaxy f04 gic_version == 3", info.fdt_plat.gic_version == 3 && info.fdt_plat.gicv3_gicd_base == 0x0c000000ULL && info.fdt_plat.gicr_base == 0x0c100000ULL);
    CHECK("galaxy f04 console mtk", info.have_console == 1 && info.fdt_con.kind == CONSOLE_8250_32 && info.fdt_con.reg_base == 0x11002000ULL && info.fdt_con.is_mtk == 1);
    CHECK("galaxy f04 display 720x1600 portrait", info.display.width == 720 && info.display.height == 1600 && info.display.dpi == 300 && info.display.portrait == 1 && info.display.stride_bytes == 2880);
    CHECK("galaxy f04 msdc0", info.msdc0_base == 0x11230000ULL && info.msdc0_irq == 111u);
    CHECK("galaxy f04 no virtio/fwcfg", info.has_virtio_blk == 0 && info.has_fwcfg == 0);

    /* 2b. samsung,a04e variant also maps to PLAT_GALAXY_F04 */
    fb_init(&b);
    fb_begin(&b, "");
    fb_u32(&b, "#address-cells", 2);
    fb_u32(&b, "#size-cells", 2);
    {
        const char compat[] = "samsung,a04e\0mediatek,mt6765";
        fb_prop(&b, "compatible", compat, sizeof(compat));
    }
    add_memory(&b, 0x40000000ULL, 0x40000000ULL);
    fb_end(&b);
    fb_finish(&b);

    rc = platform_detect_from_fdt(b.out, &info);
    CHECK("galaxy a04e -> PLAT_GALAXY_F04", rc == FDT_OK && info.id == PLAT_GALAXY_F04);

    /* 3. Generic MT6765 DTB (mediatek,mt6765 only) */
    fb_init(&b);
    fb_begin(&b, "");
    fb_u32(&b, "#address-cells", 2);
    fb_u32(&b, "#size-cells", 2);
    fb_prop(&b, "compatible", "mediatek,mt6765", 16);
    add_memory(&b, 0x40000000ULL, 0x40000000ULL);
    fb_end(&b);
    fb_finish(&b);

    rc = platform_detect_from_fdt(b.out, &info);
    CHECK("generic mt6765 rc == FDT_OK", rc == FDT_OK);
    CHECK("generic mt6765 id == PLAT_MT6765", info.id == PLAT_MT6765);
    CHECK("generic mt6765 name", strcmp(info.name, "mt6765") == 0);
    CHECK("generic mt6765 msdc0", info.msdc0_base == 0x11230000ULL && info.msdc0_irq == 111u);
    CHECK("generic mt6765 no console", info.have_console == 0);

    /* 4. Unknown compatible DTB -> PLAT_UNKNOWN, safe defaults */
    fb_init(&b);
    fb_begin(&b, "");
    fb_u32(&b, "#address-cells", 2);
    fb_u32(&b, "#size-cells", 2);
    fb_prop(&b, "compatible", "vendor,mystery-board", 21);
    add_memory(&b, 0x40000000ULL, 0x10000000ULL);
    fb_end(&b);
    fb_finish(&b);

    rc = platform_detect_from_fdt(b.out, &info);
    CHECK("unknown compat rc == FDT_OK", rc == FDT_OK);
    CHECK("unknown compat id == PLAT_UNKNOWN", info.id == PLAT_UNKNOWN);
    CHECK("unknown compat name", strcmp(info.name, "unknown") == 0);
    CHECK("unknown compat safe defaults", info.display.width == 0 && info.msdc0_base == 0 && info.has_virtio_blk == 0 && info.has_fwcfg == 0);

    /* 5. NULL / malformed FDT rejected */
    CHECK("NULL fdt rejected", platform_detect_from_fdt(NULL, &info) == FDT_ERR_NULL);
    CHECK("NULL out rejected", platform_detect_from_fdt(b.out, NULL) == FDT_ERR_NULL);
    {
        _Alignas(8) uint8_t bad[64];
        memset(bad, 0, sizeof(bad));
        CHECK("bad magic rejected", platform_detect_from_fdt(bad, &info) == FDT_ERR_MAGIC);
    }

    printf("platform_test: %d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
