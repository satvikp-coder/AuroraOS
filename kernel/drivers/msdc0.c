/*
 * kernel/drivers/msdc0.c - MediaTek MT6765 MSDC0 eMMC Host Controller Driver
 *
 * Freestanding implementation using struct msdc0_bus_ops for all register I/O.
 * Supports controller reset/initialization, eMMC command issue with timeout and
 * CRC error detection, and PIO FIFO 512-byte sector read/write transfers with
 * read-only guard.
 */
#include <msdc0.h>

static uint32_t msdc0_mmio_read32(void *ctx, uint32_t offset)
{
    const volatile uint8_t *base = (const volatile uint8_t *)ctx;
    return *(const volatile uint32_t *)(const volatile void *)(base + offset);
}

static void msdc0_mmio_write32(void *ctx, uint32_t offset, uint32_t val)
{
    volatile uint8_t *base = (volatile uint8_t *)ctx;
    *(volatile uint32_t *)(volatile void *)(base + offset) = val;
}

static const struct msdc0_bus_ops g_msdc0_mmio_ops = {
    .read32  = msdc0_mmio_read32,
    .write32 = msdc0_mmio_write32
};

const struct msdc0_bus_ops *msdc0_mmio_ops(void)
{
    return &g_msdc0_mmio_ops;
}

static inline uint32_t reg_read(const struct msdc0_dev *dev, uint32_t off)
{
    return dev->ops->read32(dev->ctx, off);
}

static inline void reg_write(const struct msdc0_dev *dev, uint32_t off, uint32_t val)
{
    dev->ops->write32(dev->ctx, off, val);
}

static inline uint32_t effective_poll_limit(const struct msdc0_dev *dev)
{
    return dev->poll_limit ? dev->poll_limit : MSDC0_DEFAULT_POLL_MAX;
}

static inline uint32_t get_le32(const uint8_t *p)
{
    return (uint32_t)p[0] |
           ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static inline void put_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static int msdc0_clear_fifo(struct msdc0_dev *dev)
{
    uint32_t limit = effective_poll_limit(dev);
    reg_write(dev, MSDC_FIFOCS, MSDC_FIFOCS_CLR);
    for (uint32_t i = 0; i < limit; i++) {
        if ((reg_read(dev, MSDC_FIFOCS) & MSDC_FIFOCS_CLR) == 0u) {
            return MSDC0_OK;
        }
    }
    return MSDC0_E_TIMEOUT;
}

static int msdc0_wait_not_busy(struct msdc0_dev *dev, uint32_t busy_mask)
{
    uint32_t limit = effective_poll_limit(dev);
    for (uint32_t i = 0; i < limit; i++) {
        if ((reg_read(dev, SDC_STS) & busy_mask) == 0u) {
            return MSDC0_OK;
        }
    }
    return MSDC0_E_TIMEOUT;
}

static int msdc0_check_bounds(const struct msdc0_dev *dev, uint64_t lba, uint32_t nblocks)
{
    if (lba > 0xFFFFFFFFULL) {
        return MSDC0_E_RANGE;
    }
    if (dev->total_sectors > 0u) {
        if (lba >= dev->total_sectors || (uint64_t)nblocks > dev->total_sectors - lba) {
            return MSDC0_E_RANGE;
        }
    }
    return MSDC0_OK;
}

static int msdc0_wait_xfer_complete(struct msdc0_dev *dev)
{
    uint32_t limit = effective_poll_limit(dev);
    const uint32_t mask = MSDC_INT_XFER_COMPL | MSDC_INT_DAT_ERR_MASK;

    for (uint32_t i = 0; i < limit; i++) {
        uint32_t st = reg_read(dev, MSDC_INT);
        if (st & mask) {
            dev->last_int = st;
            reg_write(dev, MSDC_INT, st & mask);
            if (st & MSDC_INT_DATTMO) {
                return MSDC0_E_DATTMO;
            }
            if (st & MSDC_INT_DATCRCERR) {
                return MSDC0_E_DATCRC;
            }
            return MSDC0_OK;
        }
    }
    return MSDC0_E_TIMEOUT;
}

int msdc0_init(struct msdc0_dev *dev,
               const struct msdc0_bus_ops *ops,
               void *ctx,
               int readonly)
{
    if (!dev || !ops || !ops->read32 || !ops->write32) {
        return MSDC0_E_ARG;
    }

    dev->ops = ops;
    dev->ctx = ctx;
    dev->mmio_base = MSDC0_DEFAULT_BASE;
    dev->irq = MSDC0_IRQ;
    dev->poll_limit = MSDC0_DEFAULT_POLL_MAX;
    dev->total_sectors = 0u;
    dev->readonly = readonly ? 1 : 0;
    dev->initialized = 0;
    dev->last_int = 0u;
    dev->last_cmd = 0u;

    /* Reset controller into SD/eMMC PIO mode */
    reg_write(dev, MSDC_CFG, MSDC_CFG_MODE | MSDC_CFG_PIO | MSDC_CFG_RST);
    uint32_t limit = effective_poll_limit(dev);
    int reset_done = 0;
    for (uint32_t i = 0; i < limit; i++) {
        if ((reg_read(dev, MSDC_CFG) & MSDC_CFG_RST) == 0u) {
            reset_done = 1;
            break;
        }
    }
    if (!reset_done) {
        return MSDC0_E_TIMEOUT;
    }

    if (msdc0_clear_fifo(dev) != MSDC0_OK) {
        return MSDC0_E_TIMEOUT;
    }

    /* Mask and clear all pending interrupts (polling driver) */
    reg_write(dev, MSDC_INTEN, 0u);
    reg_write(dev, MSDC_INT, MSDC_INT_ALL_MASK);

    /* Default 1-bit bus width and conservative data timeout counter */
    reg_write(dev, SDC_CFG, SDC_CFG_BUSWIDTH_1 | (0x50u << SDC_CFG_DTOC_SHIFT));

    dev->initialized = 1;
    return MSDC0_OK;
}

int msdc0_send_cmd(struct msdc0_dev *dev,
                   uint8_t opcode,
                   uint32_t arg,
                   uint32_t cmd_flags,
                   uint32_t resp[4])
{
    if (!dev || !dev->ops || !dev->ops->read32 || !dev->ops->write32) {
        return MSDC0_E_ARG;
    }
    if (!dev->initialized) {
        return MSDC0_E_STATE;
    }
    if (opcode > 63u) {
        return MSDC0_E_ARG;
    }

    uint32_t busy_mask = (opcode == MMC_CMD_STOP_TRANSMISSION)
                             ? SDC_STS_CMDBUSY
                             : (SDC_STS_SDCBUSY | SDC_STS_CMDBUSY);
    if (msdc0_wait_not_busy(dev, busy_mask) != MSDC0_OK) {
        return MSDC0_E_TIMEOUT;
    }

    /* Clear stale command/data status bits before issuing command */
    const uint32_t cmd_mask = MSDC_INT_CMDRDY | MSDC_INT_CMD_ERR_MASK;
    uint32_t clear_mask = cmd_mask;
    if ((cmd_flags & SDC_CMD_DTYPE_MASK) != SDC_CMD_DTYPE_NONE) {
        clear_mask |= MSDC_INT_XFER_COMPL | MSDC_INT_DAT_ERR_MASK;
    }
    reg_write(dev, MSDC_INT, clear_mask);

    uint32_t cmd = ((uint32_t)opcode & SDC_CMD_OPC_MASK) |
                   (cmd_flags & ~SDC_CMD_OPC_MASK);
    dev->last_cmd = cmd;
    reg_write(dev, SDC_ARG, arg);
    reg_write(dev, SDC_CMD, cmd);

    uint32_t limit = effective_poll_limit(dev);
    for (uint32_t i = 0; i < limit; i++) {
        uint32_t st = reg_read(dev, MSDC_INT);
        if (st & cmd_mask) {
            dev->last_int = st;
            reg_write(dev, MSDC_INT, st & cmd_mask);
            if (st & MSDC_INT_CMDTMO) {
                return MSDC0_E_CMDTMO;
            }
            if (st & MSDC_INT_RSPCRCERR) {
                return MSDC0_E_RSPCRC;
            }
            if (resp) {
                resp[0] = reg_read(dev, SDC_RESP0);
                resp[1] = reg_read(dev, SDC_RESP1);
                resp[2] = reg_read(dev, SDC_RESP2);
                resp[3] = reg_read(dev, SDC_RESP3);
            }
            return MSDC0_OK;
        }
    }

    return MSDC0_E_TIMEOUT;
}

int msdc0_read_blocks(struct msdc0_dev *dev,
                      uint64_t lba,
                      void *buf,
                      uint32_t nblocks)
{
    if (!dev || !dev->ops || !dev->ops->read32 || !dev->ops->write32 || !buf || nblocks == 0u) {
        return MSDC0_E_ARG;
    }
    if (!dev->initialized) {
        return MSDC0_E_STATE;
    }
    if (msdc0_check_bounds(dev, lba, nblocks) != MSDC0_OK) {
        return MSDC0_E_RANGE;
    }
    if (nblocks > (0xFFFFFFFFu / (MSDC0_SECTOR_SIZE / 4u))) {
        return MSDC0_E_ARG;
    }

    if (msdc0_clear_fifo(dev) != MSDC0_OK) {
        return MSDC0_E_TIMEOUT;
    }

    reg_write(dev, SDC_BLK_NUM, nblocks);

    uint8_t opcode = (nblocks == 1u) ? MMC_CMD_READ_SINGLE_BLOCK : MMC_CMD_READ_MULTIPLE_BLOCK;
    uint32_t dtype = (nblocks == 1u) ? SDC_CMD_DTYPE_SINGLE : SDC_CMD_DTYPE_MULTI;
    uint32_t flags = SDC_CMD_RSPTYP_R1 | dtype | (MSDC0_SECTOR_SIZE << SDC_CMD_BLKLEN_SHIFT);

    int rc = msdc0_send_cmd(dev, opcode, (uint32_t)lba, flags, NULL);
    if (rc != MSDC0_OK) {
        return rc;
    }

    uint8_t *dst = (uint8_t *)buf;
    uint32_t words_left = nblocks * (MSDC0_SECTOR_SIZE / 4u);
    uint32_t limit = effective_poll_limit(dev);
    uint32_t idle_polls = 0u;

    while (words_left > 0u) {
        uint32_t st = reg_read(dev, MSDC_INT);
        if (st & MSDC_INT_DAT_ERR_MASK) {
            dev->last_int = st;
            reg_write(dev, MSDC_INT, st & MSDC_INT_DAT_ERR_MASK);
            return (st & MSDC_INT_DATTMO) ? MSDC0_E_DATTMO : MSDC0_E_DATCRC;
        }

        uint32_t rxcnt = reg_read(dev, MSDC_FIFOCS) & MSDC_FIFOCS_RXCNT_MASK;
        if (rxcnt >= 4u) {
            idle_polls = 0u;
            while (rxcnt >= 4u && words_left > 0u) {
                uint32_t w = reg_read(dev, MSDC_RXDATA);
                put_le32(dst, w);
                dst += 4u;
                words_left--;
                rxcnt -= 4u;
            }
        } else {
            if (++idle_polls >= limit) {
                return MSDC0_E_TIMEOUT;
            }
        }
    }

    rc = msdc0_wait_xfer_complete(dev);
    if (rc != MSDC0_OK) {
        return rc;
    }

    if (nblocks > 1u) {
        rc = msdc0_send_cmd(dev,
                            MMC_CMD_STOP_TRANSMISSION,
                            0u,
                            SDC_CMD_RSPTYP_R1B | SDC_CMD_STOP,
                            NULL);
        if (rc != MSDC0_OK) {
            return rc;
        }
    }

    return MSDC0_OK;
}

int msdc0_write_blocks(struct msdc0_dev *dev,
                       uint64_t lba,
                       const void *buf,
                       uint32_t nblocks)
{
    if (!dev || !dev->ops || !dev->ops->read32 || !dev->ops->write32 || !buf || nblocks == 0u) {
        return MSDC0_E_ARG;
    }
    if (!dev->initialized) {
        return MSDC0_E_STATE;
    }
    if (dev->readonly) {
        return MSDC0_E_RO;
    }
    if (msdc0_check_bounds(dev, lba, nblocks) != MSDC0_OK) {
        return MSDC0_E_RANGE;
    }
    if (nblocks > (0xFFFFFFFFu / (MSDC0_SECTOR_SIZE / 4u))) {
        return MSDC0_E_ARG;
    }

    if (msdc0_clear_fifo(dev) != MSDC0_OK) {
        return MSDC0_E_TIMEOUT;
    }

    reg_write(dev, SDC_BLK_NUM, nblocks);

    uint8_t opcode = (nblocks == 1u) ? MMC_CMD_WRITE_BLOCK : MMC_CMD_WRITE_MULTIPLE_BLOCK;
    uint32_t dtype = (nblocks == 1u) ? SDC_CMD_DTYPE_SINGLE : SDC_CMD_DTYPE_MULTI;
    uint32_t flags = SDC_CMD_RSPTYP_R1 | dtype | SDC_CMD_RW |
                     (MSDC0_SECTOR_SIZE << SDC_CMD_BLKLEN_SHIFT);

    int rc = msdc0_send_cmd(dev, opcode, (uint32_t)lba, flags, NULL);
    if (rc != MSDC0_OK) {
        return rc;
    }

    const uint8_t *src = (const uint8_t *)buf;
    uint32_t words_left = nblocks * (MSDC0_SECTOR_SIZE / 4u);
    uint32_t limit = effective_poll_limit(dev);
    uint32_t idle_polls = 0u;

    while (words_left > 0u) {
        uint32_t st = reg_read(dev, MSDC_INT);
        if (st & MSDC_INT_DAT_ERR_MASK) {
            dev->last_int = st;
            reg_write(dev, MSDC_INT, st & MSDC_INT_DAT_ERR_MASK);
            return (st & MSDC_INT_DATTMO) ? MSDC0_E_DATTMO : MSDC0_E_DATCRC;
        }

        uint32_t txcnt = (reg_read(dev, MSDC_FIFOCS) & MSDC_FIFOCS_TXCNT_MASK) >>
                         MSDC_FIFOCS_TXCNT_SHIFT;
        if (txcnt <= MSDC0_FIFO_BYTES - 4u) {
            idle_polls = 0u;
            while (txcnt <= MSDC0_FIFO_BYTES - 4u && words_left > 0u) {
                reg_write(dev, MSDC_TXDATA, get_le32(src));
                src += 4u;
                words_left--;
                txcnt += 4u;
            }
        } else {
            if (++idle_polls >= limit) {
                return MSDC0_E_TIMEOUT;
            }
        }
    }

    rc = msdc0_wait_xfer_complete(dev);
    if (rc != MSDC0_OK) {
        return rc;
    }

    if (nblocks > 1u) {
        rc = msdc0_send_cmd(dev,
                            MMC_CMD_STOP_TRANSMISSION,
                            0u,
                            SDC_CMD_RSPTYP_R1B | SDC_CMD_STOP,
                            NULL);
        if (rc != MSDC0_OK) {
            return rc;
        }
    }

    return MSDC0_OK;
}

const char *msdc0_strerror(int err)
{
    switch (err) {
    case MSDC0_OK:        return "ok";
    case MSDC0_E_ARG:     return "invalid argument";
    case MSDC0_E_STATE:   return "msdc0 not initialized";
    case MSDC0_E_TIMEOUT: return "controller poll timeout";
    case MSDC0_E_CMDTMO:  return "command timeout (CMDTMO)";
    case MSDC0_E_RSPCRC:  return "response CRC error (RSPCRCERR)";
    case MSDC0_E_DATTMO:  return "data timeout (DATTMO)";
    case MSDC0_E_DATCRC:  return "data CRC error (DATCRCERR)";
    case MSDC0_E_RO:      return "device is read-only";
    case MSDC0_E_RANGE:   return "sector out of range";
    case MSDC0_E_IO:      return "I/O error";
    default:              return "unknown msdc0 error";
    }
}
