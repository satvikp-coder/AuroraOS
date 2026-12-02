/*
 * kernel/include/mt6765_hw.h - MediaTek MT6765V/CB (Galaxy F04 SM-E045F)
 * hardware constants, ARM64 Image header validation, PSCI IDs, and MTK UART
 * high-speed baud calculation.
 *
 * Pure freestanding C, no MMIO side effects. Register/base constants are
 * source/DT-verified from MT6765 Linux 4.19/mainline bindings and SM-E045F
 * read-only reconnaissance; physical on-device MMIO remains unverified.
 */
#ifndef AURORA_MT6765_HW_H
#define AURORA_MT6765_HW_H

#include <stddef.h>
#include <stdint.h>

/* ---- SoC peripheral physical base addresses (source/DT-verified) ---- */
#define MT6765_GICD_BASE       0x0C000000ULL
#define MT6765_GICD_SIZE       0x00040000ULL
#define MT6765_GICR_BASE       0x0C100000ULL
#define MT6765_GICR_SIZE       0x00200000ULL

#define MT6765_TOPCKGEN_BASE   0x10000000ULL
#define MT6765_INFRACFG_BASE   0x10001000ULL
#define MT6765_GPIO_BASE       0x10005000ULL
#define MT6765_APMIXED_BASE    0x1000C000ULL
#define MT6765_PMIC_WRAP_BASE  0x1000D000ULL

#define MT6765_UART0_BASE      0x11002000ULL
#define MT6765_UART0_SIZE      0x00000400ULL
#define MT6765_UART0_SPI       91u
#define MT6765_UART0_INTID     (32u + MT6765_UART0_SPI) /* 123 */

#define MT6765_MSDC0_BASE      0x11230000ULL
#define MT6765_MSDC0_SIZE      0x00010000ULL
#define MT6765_MSDC0_SPI       79u
#define MT6765_MSDC0_INTID     (32u + MT6765_MSDC0_SPI) /* 111 */

#define MT6765_MIPI_TX0_BASE   0x11E50000ULL
#define MT6765_DSI0_BASE       0x14014000ULL

/* ---- MTK 8250-compatible UART high-speed registers (reg-shift = 2 -> *4) ---- */
#define MTK_UART_HIGHS_REG     0x24u /* index 0x09 * 4 */
#define MTK_UART_SAMPLE_CNT    0x28u /* index 0x0A * 4 */
#define MTK_UART_SAMPLE_PT     0x2Cu /* index 0x0B * 4 */

/* ---- PSCI v0.2+ 64-bit function IDs (SMC/HVC) ---- */
#define PSCI_0_2_FN_VERSION    0x84000000U
#define PSCI_0_2_FN64_CPU_ON   0xC4000003U
#define PSCI_0_2_FN_SYS_OFF    0x84000008U
#define PSCI_0_2_FN_SYS_RESET  0x84000009U

/* ---- ARM64 Linux kernel Image header (Documentation/arm64/booting.rst) ---- */
#define ARM64_IMAGE_MAGIC      0x644D5241U /* "ARM\x64" little-endian at offset 0x38 */

struct arm64_image_hdr {
    uint32_t code0;
    uint32_t code1;
    uint64_t text_offset;
    uint64_t image_size;
    uint64_t flags;
    uint64_t res2;
    uint64_t res3;
    uint64_t res4;
    uint32_t magic;
    uint32_t res5;
};

static inline int arm64_image_hdr_valid(const void *buf, size_t len)
{
    if (!buf || len < sizeof(struct arm64_image_hdr)) return 0;
    const uint8_t *b = (const uint8_t *)buf;
    uint32_t magic = (uint32_t)b[0x38] |
                     ((uint32_t)b[0x39] << 8) |
                     ((uint32_t)b[0x3A] << 16) |
                     ((uint32_t)b[0x3B] << 24);
    uint64_t image_size = 0;
    for (int i = 0; i < 8; i++) image_size |= ((uint64_t)b[0x10 + i]) << (i * 8);
    return magic == ARM64_IMAGE_MAGIC && image_size != 0;
}

/* ---- MTK UART high-speed baud calculation ---- */
struct mtk_uart_baud {
    uint8_t  highspeed;    /* 0 = standard 16x, 3 = high-speed programmable sample */
    uint16_t divisor;      /* DLL/DLH divisor */
    uint8_t  sample_count; /* written to MTK_UART_SAMPLE_CNT (actual count - 1) */
    uint8_t  sample_point; /* written to MTK_UART_SAMPLE_PT */
};

/*
 * Compute MediaTek UART divisor + high-speed sampling parameters.
 * Returns 0 on success, -1 on invalid inputs (clk_hz == 0, baud == 0, out == NULL).
 */
static inline int mtk_uart_calc_baud(uint32_t clk_hz, uint32_t baud,
                                     struct mtk_uart_baud *out)
{
    if (!out || clk_hz == 0 || baud == 0 || baud > clk_hz) return -1;
    if (baud <= 115200u) {
        uint32_t div = (clk_hz + (8u * baud)) / (16u * baud);
        if (div == 0) div = 1u;
        if (div > 0xFFFFu) return -1;
        out->highspeed = 0u;
        out->divisor = (uint16_t)div;
        out->sample_count = 0u;
        out->sample_point = 0u;
        return 0;
    }
    /* High-speed mode (HIGHS = 3): baud = clk_hz / (divisor * (sample_count + 1)) */
    uint32_t total_div = (clk_hz + (baud / 2u)) / baud;
    if (total_div < 4u) total_div = 4u;
    uint32_t sample = 256u;
    if (total_div <= 256u) {
        sample = total_div;
    } else {
        uint32_t d = (total_div + 255u) / 256u;
        sample = total_div / d;
    }
    uint32_t div = total_div / sample;
    if (div == 0) div = 1u;
    if (div > 0xFFFFu || sample < 4u || sample > 256u) return -1;
    out->highspeed = 3u;
    out->divisor = (uint16_t)div;
    out->sample_count = (uint8_t)(sample - 1u);
    out->sample_point = (uint8_t)(sample / 2u);
    return 0;
}

#endif /* AURORA_MT6765_HW_H */
