/* tests/kernel-host/msdc0_test.c - Host-side tests for MediaTek MT6765 MSDC0 driver */
#include <stdio.h>
#include <string.h>
#include <msdc0.h>

static int passed, failed;
#define CHECK(name, cond) do { \
    if (cond) { passed++; } \
    else { failed++; printf("  FAIL: %s (line %d)\n", name, __LINE__); } \
} while (0)

#define SIM_SECTORS 16u

struct sim_msdc0 {
    uint32_t cfg;
    uint32_t iocon;
    uint32_t ps;
    uint32_t intr;
    uint32_t inten;
    uint32_t fifocs;
    uint32_t sdc_cfg;
    uint32_t sdc_cmd;
    uint32_t sdc_arg;
    uint32_t sdc_sts;
    uint32_t resp[4];
    uint32_t blk_num;

    /* Simulation controls & disk backing */
    uint8_t  disk[SIM_SECTORS * MSDC0_SECTOR_SIZE];
    uint32_t xfer_lba;
    uint32_t xfer_words_left;
    uint32_t xfer_word_idx;
    int      xfer_is_write;
    int      xfer_active;

    /* Fault injection */
    int      stick_rst;
    int      stall_cmd_int;
    int      stall_rx_fifo;
    uint32_t inject_cmd_err;
    uint32_t inject_dat_err;
    uint32_t inject_dat_err_at_word;

    /* Call log */
    uint32_t cmd_count;
    uint8_t  cmd_log[16];
    uint32_t resp_ocr;
};

static uint32_t sim_get_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void sim_put_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static uint32_t sim_read32(void *ctx, uint32_t offset)
{
    struct sim_msdc0 *s = (struct sim_msdc0 *)ctx;
    switch (offset) {
    case MSDC_CFG:
        if (!s->stick_rst) {
            s->cfg &= ~MSDC_CFG_RST;
        }
        return s->cfg;
    case MSDC_IOCON:   return s->iocon;
    case MSDC_PS:      return s->ps;
    case MSDC_INT:     return s->intr;
    case MSDC_INTEN:   return s->inten;
    case MSDC_FIFOCS: {
        s->fifocs &= ~MSDC_FIFOCS_CLR;
        if (s->xfer_active && !s->xfer_is_write && !s->stall_rx_fifo) {
            uint32_t avail = s->xfer_words_left * 4u;
            if (avail > MSDC0_FIFO_BYTES) avail = MSDC0_FIFO_BYTES;
            s->fifocs = (s->fifocs & ~MSDC_FIFOCS_RXCNT_MASK) | avail;
        } else if (s->xfer_active && s->xfer_is_write) {
            /* Simulated TX FIFO drains immediately */
            s->fifocs &= ~MSDC_FIFOCS_TXCNT_MASK;
        }
        return s->fifocs;
    }
    case MSDC_RXDATA: {
        if (!s->xfer_active || s->xfer_is_write || s->xfer_words_left == 0u) {
            return 0u;
        }
        uint32_t byte_off = s->xfer_lba * MSDC0_SECTOR_SIZE + s->xfer_word_idx * 4u;
        uint32_t val = sim_get_le32(&s->disk[byte_off]);
        s->xfer_word_idx++;
        s->xfer_words_left--;
        if (s->inject_dat_err && s->xfer_word_idx == s->inject_dat_err_at_word) {
            s->intr |= s->inject_dat_err;
            s->inject_dat_err = 0u;
        }
        if (s->xfer_words_left == 0u) {
            s->xfer_active = 0;
            s->intr |= MSDC_INT_XFER_COMPL;
        }
        return val;
    }
    case SDC_CFG:      return s->sdc_cfg;
    case SDC_CMD:      return s->sdc_cmd;
    case SDC_ARG:      return s->sdc_arg;
    case SDC_STS:      return s->sdc_sts;
    case SDC_RESP0:    return s->resp[0];
    case SDC_RESP1:    return s->resp[1];
    case SDC_RESP2:    return s->resp[2];
    case SDC_RESP3:    return s->resp[3];
    case SDC_BLK_NUM:  return s->blk_num;
    default:           return 0u;
    }
}

static void sim_write32(void *ctx, uint32_t offset, uint32_t val)
{
    struct sim_msdc0 *s = (struct sim_msdc0 *)ctx;
    switch (offset) {
    case MSDC_CFG:
        s->cfg = val;
        if (!s->stick_rst) {
            s->cfg &= ~MSDC_CFG_RST;
        }
        break;
    case MSDC_IOCON:   s->iocon = val; break;
    case MSDC_INT:     s->intr &= ~val; break; /* W1C */
    case MSDC_INTEN:   s->inten = val; break;
    case MSDC_FIFOCS:
        if (val & MSDC_FIFOCS_CLR) {
            s->fifocs = 0u;
        }
        break;
    case MSDC_TXDATA:
        if (s->xfer_active && s->xfer_is_write && s->xfer_words_left > 0u) {
            uint32_t byte_off = s->xfer_lba * MSDC0_SECTOR_SIZE + s->xfer_word_idx * 4u;
            sim_put_le32(&s->disk[byte_off], val);
            s->xfer_word_idx++;
            s->xfer_words_left--;
            if (s->inject_dat_err && s->xfer_word_idx == s->inject_dat_err_at_word) {
                s->intr |= s->inject_dat_err;
                s->inject_dat_err = 0u;
            }
            if (s->xfer_words_left == 0u) {
                s->xfer_active = 0;
                s->intr |= MSDC_INT_XFER_COMPL;
            }
        }
        break;
    case SDC_CFG:      s->sdc_cfg = val; break;
    case SDC_ARG:      s->sdc_arg = val; break;
    case SDC_BLK_NUM:  s->blk_num = val; break;
    case SDC_CMD: {
        s->sdc_cmd = val;
        uint8_t opc = (uint8_t)(val & SDC_CMD_OPC_MASK);
        if (s->cmd_count < 16u) {
            s->cmd_log[s->cmd_count++] = opc;
        }
        if (s->stall_cmd_int) {
            break;
        }
        if (s->inject_cmd_err) {
            s->intr |= s->inject_cmd_err;
            s->inject_cmd_err = 0u;
            break;
        }
        s->intr |= MSDC_INT_CMDRDY;
        if (opc == MMC_CMD_SEND_OP_COND) {
            s->resp[0] = s->resp_ocr;
        } else {
            s->resp[0] = 0x00000900u; /* R1 READY_FOR_DATA | TRAN */
        }
        if (opc == MMC_CMD_READ_SINGLE_BLOCK || opc == MMC_CMD_READ_MULTIPLE_BLOCK) {
            uint32_t blocks = (opc == MMC_CMD_READ_SINGLE_BLOCK) ? 1u : s->blk_num;
            s->xfer_lba = s->sdc_arg;
            s->xfer_words_left = blocks * (MSDC0_SECTOR_SIZE / 4u);
            s->xfer_word_idx = 0u;
            s->xfer_is_write = 0;
            s->xfer_active = 1;
            if (s->inject_dat_err && s->inject_dat_err_at_word == 0u) {
                s->intr |= s->inject_dat_err;
                s->inject_dat_err = 0u;
            }
        } else if (opc == MMC_CMD_WRITE_BLOCK || opc == MMC_CMD_WRITE_MULTIPLE_BLOCK) {
            uint32_t blocks = (opc == MMC_CMD_WRITE_BLOCK) ? 1u : s->blk_num;
            s->xfer_lba = s->sdc_arg;
            s->xfer_words_left = blocks * (MSDC0_SECTOR_SIZE / 4u);
            s->xfer_word_idx = 0u;
            s->xfer_is_write = 1;
            s->xfer_active = 1;
        }
        break;
    }
    default:
        break;
    }
}

static const struct msdc0_bus_ops sim_ops = {
    .read32  = sim_read32,
    .write32 = sim_write32
};

static void sim_init_disk(struct sim_msdc0 *s)
{
    memset(s, 0, sizeof(*s));
    s->resp_ocr = 0xC0FF8080u;
    for (uint32_t sec = 0; sec < SIM_SECTORS; sec++) {
        for (uint32_t b = 0; b < MSDC0_SECTOR_SIZE; b++) {
            s->disk[sec * MSDC0_SECTOR_SIZE + b] = (uint8_t)((sec * 37u + b) & 0xFFu);
        }
    }
}

static void test_init_and_cmds(void)
{
    struct sim_msdc0 sim;
    struct msdc0_dev dev;
    sim_init_disk(&sim);

    int rc = msdc0_init(&dev, &sim_ops, &sim, 0);
    CHECK("init returns OK", rc == MSDC0_OK);
    CHECK("dev initialized", dev.initialized == 1);
    CHECK("default mmio_base", dev.mmio_base == MSDC0_DEFAULT_BASE);
    CHECK("default irq 111", dev.irq == 111u);
    CHECK("MSDC_INTEN masked", sim.inten == 0u);
    CHECK("MSDC_CFG in PIO mode", (sim.cfg & (MSDC_CFG_MODE | MSDC_CFG_PIO)) == (MSDC_CFG_MODE | MSDC_CFG_PIO));

    /* CMD0: GO_IDLE_STATE */
    rc = msdc0_send_cmd(&dev, MMC_CMD_GO_IDLE_STATE, 0u, SDC_CMD_RSPTYP_NONE, NULL);
    CHECK("CMD0 returns OK", rc == MSDC0_OK);
    CHECK("CMD0 recorded", sim.cmd_log[0] == MMC_CMD_GO_IDLE_STATE);

    /* CMD1: SEND_OP_COND */
    uint32_t resp[4] = { 0 };
    rc = msdc0_send_cmd(&dev, MMC_CMD_SEND_OP_COND, 0x40FF8080u, SDC_CMD_RSPTYP_R3, resp);
    CHECK("CMD1 returns OK", rc == MSDC0_OK);
    CHECK("CMD1 arg passed", sim.sdc_arg == 0x40FF8080u);
    CHECK("CMD1 OCR resp0", resp[0] == 0xC0FF8080u);

    /* Stuck reset timeout */
    sim_init_disk(&sim);
    sim.stick_rst = 1;
    rc = msdc0_init(&dev, &sim_ops, &sim, 0);
    CHECK("stuck reset times out", rc == MSDC0_E_TIMEOUT);
    CHECK("failed init leaves initialized=0", dev.initialized == 0);
}

static void test_pio_read_write_and_multiblock(void)
{
    struct sim_msdc0 sim;
    struct msdc0_dev dev;
    sim_init_disk(&sim);

    CHECK("init rw OK", msdc0_init(&dev, &sim_ops, &sim, 0) == MSDC0_OK);
    dev.total_sectors = SIM_SECTORS;

    /* CMD17 single-block read */
    uint8_t sec_buf[MSDC0_SECTOR_SIZE];
    memset(sec_buf, 0, sizeof(sec_buf));
    int rc = msdc0_read_blocks(&dev, 2u, sec_buf, 1u);
    CHECK("CMD17 read OK", rc == MSDC0_OK);
    CHECK("CMD17 opcode used", sim.cmd_log[0] == MMC_CMD_READ_SINGLE_BLOCK);
    CHECK("CMD17 data matches disk sector 2",
          memcmp(sec_buf, &sim.disk[2u * MSDC0_SECTOR_SIZE], MSDC0_SECTOR_SIZE) == 0);

    /* CMD24 single-block write + readback */
    uint8_t wbuf[MSDC0_SECTOR_SIZE];
    for (uint32_t i = 0; i < MSDC0_SECTOR_SIZE; i++) {
        wbuf[i] = (uint8_t)(0xA5u ^ (i & 0xFFu));
    }
    sim.cmd_count = 0u;
    rc = msdc0_write_blocks(&dev, 5u, wbuf, 1u);
    CHECK("CMD24 write OK", rc == MSDC0_OK);
    CHECK("CMD24 opcode used", sim.cmd_log[0] == MMC_CMD_WRITE_BLOCK);
    CHECK("CMD24 updated disk sector 5",
          memcmp(wbuf, &sim.disk[5u * MSDC0_SECTOR_SIZE], MSDC0_SECTOR_SIZE) == 0);

    memset(sec_buf, 0, sizeof(sec_buf));
    rc = msdc0_read_blocks(&dev, 5u, sec_buf, 1u);
    CHECK("CMD17 readback OK", rc == MSDC0_OK);
    CHECK("CMD17 readback matches written data", memcmp(sec_buf, wbuf, MSDC0_SECTOR_SIZE) == 0);

    /* CMD18 multi-block read (3 sectors) + CMD12 stop */
    uint8_t mbuf[3u * MSDC0_SECTOR_SIZE];
    memset(mbuf, 0, sizeof(mbuf));
    sim.cmd_count = 0u;
    rc = msdc0_read_blocks(&dev, 4u, mbuf, 3u);
    CHECK("CMD18 multi-block read OK", rc == MSDC0_OK);
    CHECK("CMD18 issued", sim.cmd_count == 2u && sim.cmd_log[0] == MMC_CMD_READ_MULTIPLE_BLOCK);
    CHECK("CMD12 stop issued", sim.cmd_log[1] == MMC_CMD_STOP_TRANSMISSION);
    CHECK("CMD18 blk_num == 3", sim.blk_num == 3u);
    CHECK("CMD18 3 sectors match disk",
          memcmp(mbuf, &sim.disk[4u * MSDC0_SECTOR_SIZE], 3u * MSDC0_SECTOR_SIZE) == 0);
}

static void test_errors_and_guards(void)
{
    struct sim_msdc0 sim;
    struct msdc0_dev dev;
    uint8_t buf[MSDC0_SECTOR_SIZE];
    sim_init_disk(&sim);

    /* Read-only guard */
    CHECK("init readonly OK", msdc0_init(&dev, &sim_ops, &sim, 1) == MSDC0_OK);
    dev.total_sectors = SIM_SECTORS;
    sim.cmd_count = 0u;
    CHECK("readonly write refused", msdc0_write_blocks(&dev, 0u, buf, 1u) == MSDC0_E_RO);
    CHECK("readonly issued no command", sim.cmd_count == 0u);
    CHECK("readonly still allows read", msdc0_read_blocks(&dev, 0u, buf, 1u) == MSDC0_OK);

    /* Re-init RW with tight poll limit for timeout tests */
    CHECK("re-init rw OK", msdc0_init(&dev, &sim_ops, &sim, 0) == MSDC0_OK);
    dev.total_sectors = SIM_SECTORS;
    dev.poll_limit = 64u;

    /* CMDTMO */
    sim.inject_cmd_err = MSDC_INT_CMDTMO;
    CHECK("CMDTMO mapped", msdc0_send_cmd(&dev, 13u, 0u, SDC_CMD_RSPTYP_R1, NULL) == MSDC0_E_CMDTMO);

    /* RSPCRCERR */
    sim.inject_cmd_err = MSDC_INT_RSPCRCERR;
    CHECK("RSPCRCERR mapped", msdc0_send_cmd(&dev, 13u, 0u, SDC_CMD_RSPTYP_R1, NULL) == MSDC0_E_RSPCRC);

    /* DATTMO during read */
    sim.inject_dat_err = MSDC_INT_DATTMO;
    sim.inject_dat_err_at_word = 16u;
    CHECK("DATTMO mapped", msdc0_read_blocks(&dev, 1u, buf, 1u) == MSDC0_E_DATTMO);

    /* DATCRCERR during write */
    sim.inject_dat_err = MSDC_INT_DATCRCERR;
    sim.inject_dat_err_at_word = 32u;
    CHECK("DATCRCERR mapped", msdc0_write_blocks(&dev, 1u, buf, 1u) == MSDC0_E_DATCRC);

    /* Poll timeout on stalled command */
    sim.stall_cmd_int = 1;
    CHECK("stalled command times out", msdc0_send_cmd(&dev, 0u, 0u, SDC_CMD_RSPTYP_NONE, NULL) == MSDC0_E_TIMEOUT);
    sim.stall_cmd_int = 0;

    /* Poll timeout on stalled RX FIFO */
    sim.stall_rx_fifo = 1;
    CHECK("stalled RX FIFO times out", msdc0_read_blocks(&dev, 0u, buf, 1u) == MSDC0_E_TIMEOUT);
    sim.stall_rx_fifo = 0;

    /* Bounds & NULL argument checks */
    CHECK("null dev init", msdc0_init(NULL, &sim_ops, &sim, 0) == MSDC0_E_ARG);
    CHECK("null ops init", msdc0_init(&dev, NULL, &sim, 0) == MSDC0_E_ARG);
    CHECK("null buf read", msdc0_read_blocks(&dev, 0u, NULL, 1u) == MSDC0_E_ARG);
    CHECK("zero nblocks read", msdc0_read_blocks(&dev, 0u, buf, 0u) == MSDC0_E_ARG);
    CHECK("opcode > 63", msdc0_send_cmd(&dev, 64u, 0u, 0u, NULL) == MSDC0_E_ARG);
    CHECK("lba == total_sectors", msdc0_read_blocks(&dev, SIM_SECTORS, buf, 1u) == MSDC0_E_RANGE);
    CHECK("lba + nblocks > total_sectors", msdc0_read_blocks(&dev, SIM_SECTORS - 1u, buf, 2u) == MSDC0_E_RANGE);
    CHECK("lba > 32-bit", msdc0_read_blocks(&dev, 0x100000000ULL, buf, 1u) == MSDC0_E_RANGE);

    struct msdc0_dev uninit;
    memset(&uninit, 0, sizeof(uninit));
    uninit.ops = &sim_ops;
    CHECK("uninitialized dev rejected", msdc0_send_cmd(&uninit, 0u, 0u, 0u, NULL) == MSDC0_E_STATE);
    CHECK("strerror non-empty", msdc0_strerror(MSDC0_E_DATCRC) != NULL);
    CHECK("mmio ops non-null", msdc0_mmio_ops() != NULL && msdc0_mmio_ops()->read32 != NULL);
}

int main(void)
{
    test_init_and_cmds();
    test_pio_read_write_and_multiblock();
    test_errors_and_guards();
    printf("msdc0_test: %d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
