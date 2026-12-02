/*
 * kernel/include/msdc0.h - MediaTek MT6765 MSDC0 eMMC Host Controller Driver
 *
 * Pure-logic + MMIO-abstracted host controller driver targeting the MT6765
 * (Helio P35 / SM-E045F) MSDC0 eMMC controller at 0x11230000 (GIC_SPI 79,
 * GIC INTID 111). All register accesses go through struct msdc0_bus_ops so the
 * driver is 100% host-testable against a simulated register bank while binding
 * cleanly to real volatile MMIO on hardware.
 *
 * Note: Clock/reset/pinmux sequencing on physical SM-E045F remains unverified;
 * hardware bring-up is out of scope until explicitly authorized.
 */
#ifndef AURORA_MSDC0_H
#define AURORA_MSDC0_H

#include <stddef.h>
#include <stdint.h>

/* Hardware identity (MT6765 / SM-E045F soc/11230000.mmc) */
#define MSDC0_DEFAULT_BASE      0x11230000ULL
#define MSDC0_GIC_SPI           79u
#define MSDC0_IRQ               (MSDC0_GIC_SPI + 32u) /* 111 */
#define MSDC0_SECTOR_SIZE       512u
#define MSDC0_FIFO_BYTES        128u
#define MSDC0_DEFAULT_POLL_MAX  100000u

/* MSDC0 register offsets */
#define MSDC_CFG                0x00u
#define MSDC_IOCON              0x04u
#define MSDC_PS                 0x08u
#define MSDC_INT                0x0cu
#define MSDC_INTEN              0x10u
#define MSDC_FIFOCS             0x14u
#define MSDC_TXDATA             0x18u
#define MSDC_RXDATA             0x1cu
#define SDC_CFG                 0x30u
#define SDC_CMD                 0x34u
#define SDC_ARG                 0x38u
#define SDC_STS                 0x3cu
#define SDC_RESP0               0x40u
#define SDC_RESP1               0x44u
#define SDC_RESP2               0x48u
#define SDC_RESP3               0x4cu
#define SDC_BLK_NUM             0x50u
#define MSDC_DMA_SA             0x90u
#define MSDC_DMA_CTRL           0x98u
#define MSDC_DMA_CFG            0x9cu

/* MSDC_CFG bits */
#define MSDC_CFG_MODE           (1u << 0)   /* 1 = SD/eMMC mode */
#define MSDC_CFG_CKPDN          (1u << 1)   /* Clock power down */
#define MSDC_CFG_RST            (1u << 2)   /* Controller reset */
#define MSDC_CFG_PIO            (1u << 3)   /* 1 = PIO mode, 0 = DMA mode */
#define MSDC_CFG_CKDRVEN        (1u << 4)
#define MSDC_CFG_BV18SDT        (1u << 5)
#define MSDC_CFG_BV18PSS        (1u << 6)
#define MSDC_CFG_CKSTB          (1u << 7)   /* Clock stable */
#define MSDC_CFG_CKDIV_SHIFT    8u
#define MSDC_CFG_CKDIV_MASK     (0xFFFu << 8)
#define MSDC_CFG_CKMOD_SHIFT    20u
#define MSDC_CFG_CKMOD_MASK     (0x3u << 20)

/* MSDC_PS bits */
#define MSDC_PS_CDSTS           (1u << 0)
#define MSDC_PS_DAT0            (1u << 16)

/* MSDC_INT / MSDC_INTEN bits */
#define MSDC_INT_MMCIRQ         (1u << 0)
#define MSDC_INT_CDSC           (1u << 1)
#define MSDC_INT_ACMDRDY        (1u << 3)
#define MSDC_INT_ACMDTMO        (1u << 4)
#define MSDC_INT_ACMDCRCERR     (1u << 5)
#define MSDC_INT_DMAQ_EMPTY     (1u << 6)
#define MSDC_INT_SDIOIRQ        (1u << 7)
#define MSDC_INT_CMDRDY         (1u << 8)
#define MSDC_INT_CMDTMO         (1u << 9)
#define MSDC_INT_RSPCRCERR      (1u << 10)
#define MSDC_INT_CSTA           (1u << 11)
#define MSDC_INT_XFER_COMPL     (1u << 12)
#define MSDC_INT_DXFER_DONE     (1u << 13)
#define MSDC_INT_DATTMO         (1u << 14)
#define MSDC_INT_DATCRCERR      (1u << 15)

#define MSDC_INT_CMD_ERR_MASK   (MSDC_INT_CMDTMO | MSDC_INT_RSPCRCERR)
#define MSDC_INT_DAT_ERR_MASK   (MSDC_INT_DATTMO | MSDC_INT_DATCRCERR)
#define MSDC_INT_ALL_MASK       0xFFFFFFFFu

/* MSDC_FIFOCS bits */
#define MSDC_FIFOCS_RXCNT_MASK  0x000000FFu
#define MSDC_FIFOCS_TXCNT_SHIFT 16u
#define MSDC_FIFOCS_TXCNT_MASK  (0xFFu << 16)
#define MSDC_FIFOCS_CLR         (1u << 31)

/* SDC_CFG bits */
#define SDC_CFG_BUSWIDTH_SHIFT  16u
#define SDC_CFG_BUSWIDTH_MASK   (0x3u << 16)
#define SDC_CFG_BUSWIDTH_1      (0u << 16)
#define SDC_CFG_BUSWIDTH_4      (1u << 16)
#define SDC_CFG_BUSWIDTH_8      (2u << 16)
#define SDC_CFG_DTOC_SHIFT      24u
#define SDC_CFG_DTOC_MASK       (0xFFu << 24)

/* SDC_CMD bits */
#define SDC_CMD_OPC_MASK        0x3Fu
#define SDC_CMD_RSPTYP_SHIFT    7u
#define SDC_CMD_RSPTYP_MASK     (0x7u << 7)
#define SDC_CMD_RSPTYP_NONE     (0u << 7)
#define SDC_CMD_RSPTYP_R1       (1u << 7)
#define SDC_CMD_RSPTYP_R2       (2u << 7)
#define SDC_CMD_RSPTYP_R3       (3u << 7)
#define SDC_CMD_RSPTYP_R1B      (4u << 7)
#define SDC_CMD_DTYPE_SHIFT     11u
#define SDC_CMD_DTYPE_MASK      (0x3u << 11)
#define SDC_CMD_DTYPE_NONE      (0u << 11)
#define SDC_CMD_DTYPE_SINGLE    (1u << 11)
#define SDC_CMD_DTYPE_MULTI     (2u << 11)
#define SDC_CMD_RW              (1u << 13)   /* 0 = read, 1 = write */
#define SDC_CMD_STOP            (1u << 14)
#define SDC_CMD_BLKLEN_SHIFT    16u
#define SDC_CMD_BLKLEN_MASK     (0xFFFu << 16)

/* SDC_STS bits */
#define SDC_STS_SDCBUSY         (1u << 0)
#define SDC_STS_CMDBUSY         (1u << 1)

/* Standard eMMC / MMC commands used by MSDC0 */
#define MMC_CMD_GO_IDLE_STATE       0u
#define MMC_CMD_SEND_OP_COND        1u
#define MMC_CMD_STOP_TRANSMISSION   12u
#define MMC_CMD_SEND_STATUS         13u
#define MMC_CMD_READ_SINGLE_BLOCK   17u
#define MMC_CMD_READ_MULTIPLE_BLOCK 18u
#define MMC_CMD_SET_BLOCK_COUNT     23u
#define MMC_CMD_WRITE_BLOCK         24u
#define MMC_CMD_WRITE_MULTIPLE_BLOCK 25u

enum msdc0_err {
    MSDC0_OK        = 0,
    MSDC0_E_ARG     = -1,
    MSDC0_E_STATE   = -2,
    MSDC0_E_TIMEOUT = -3,
    MSDC0_E_CMDTMO  = -4,
    MSDC0_E_RSPCRC  = -5,
    MSDC0_E_DATTMO  = -6,
    MSDC0_E_DATCRC  = -7,
    MSDC0_E_RO      = -8,
    MSDC0_E_RANGE   = -9,
    MSDC0_E_IO      = -10
};

struct msdc0_bus_ops {
    uint32_t (*read32)(void *ctx, uint32_t offset);
    void     (*write32)(void *ctx, uint32_t offset, uint32_t val);
};

struct msdc0_dev {
    const struct msdc0_bus_ops *ops;
    void     *ctx;
    uint64_t  mmio_base;
    uint32_t  irq;
    uint32_t  poll_limit;
    uint64_t  total_sectors; /* 0 = unbounded / unknown */
    int       readonly;      /* non-zero enforces read-only guard on writes */
    int       initialized;
    uint32_t  last_int;
    uint32_t  last_cmd;
};

/* Return default volatile MMIO bus ops (ctx must be (void *)(uintptr_t)mmio_base). */
const struct msdc0_bus_ops *msdc0_mmio_ops(void);

/* Reset and initialize the MSDC0 host controller in PIO mode. */
int msdc0_init(struct msdc0_dev *dev,
               const struct msdc0_bus_ops *ops,
               void *ctx,
               int readonly);

/* Issue an eMMC command with optional SDC_CMD flags (RSPTYP/DTYPE/RW/BLKLEN) and collect up to 4 response words. */
int msdc0_send_cmd(struct msdc0_dev *dev,
                   uint8_t opcode,
                   uint32_t arg,
                   uint32_t cmd_flags,
                   uint32_t resp[4]);

/* Read nblocks 512-byte sectors starting at lba using PIO FIFO transfers (CMD17 / CMD18 + CMD12). */
int msdc0_read_blocks(struct msdc0_dev *dev,
                      uint64_t lba,
                      void *buf,
                      uint32_t nblocks);

/* Write nblocks 512-byte sectors starting at lba using PIO FIFO transfers (CMD24 / CMD25 + CMD12).
 * Refused with MSDC0_E_RO when dev->readonly is non-zero. */
int msdc0_write_blocks(struct msdc0_dev *dev,
                       uint64_t lba,
                       const void *buf,
                       uint32_t nblocks);

/* Human-readable error description. */
const char *msdc0_strerror(int err);

#endif /* AURORA_MSDC0_H */
