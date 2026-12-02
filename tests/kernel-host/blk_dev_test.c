/* tests/kernel-host/blk_dev_test.c - Host tests for kernel/include/blk_dev.h & kernel/drivers/blk_dev.c */
#include <stdio.h>
#include <string.h>
#include <blk_dev.h>

static int passed, failed;
#define CHECK(name, cond) do { \
    if (cond) { passed++; } \
    else { failed++; printf("  FAIL: %s (line %d)\n", name, __LINE__); } \
} while (0)

#define SIM_SECTORS 4096u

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

    uint8_t  disk[SIM_SECTORS * MSDC0_SECTOR_SIZE];
    uint32_t xfer_lba;
    uint32_t xfer_words_left;
    uint32_t xfer_word_idx;
    int      xfer_is_write;
    int      xfer_active;
    uint32_t resp_ocr;
    uint64_t write_tx_count;
};

static struct sim_msdc0 g_sim;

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
        s->cfg &= ~MSDC_CFG_RST;
        return s->cfg;
    case MSDC_IOCON:   return s->iocon;
    case MSDC_PS:      return s->ps;
    case MSDC_INT:     return s->intr;
    case MSDC_INTEN:   return s->inten;
    case MSDC_FIFOCS:
        s->fifocs &= ~MSDC_FIFOCS_CLR;
        if (s->xfer_active && !s->xfer_is_write) {
            uint32_t avail = s->xfer_words_left * 4u;
            if (avail > MSDC0_FIFO_BYTES) avail = MSDC0_FIFO_BYTES;
            s->fifocs = (s->fifocs & ~MSDC_FIFOCS_RXCNT_MASK) | avail;
        } else if (s->xfer_active && s->xfer_is_write) {
            s->fifocs &= ~MSDC_FIFOCS_TXCNT_MASK;
        }
        return s->fifocs;
    case MSDC_RXDATA: {
        if (!s->xfer_active || s->xfer_is_write || s->xfer_words_left == 0u) {
            return 0u;
        }
        uint64_t byte_off = (uint64_t)s->xfer_lba * MSDC0_SECTOR_SIZE + (uint64_t)s->xfer_word_idx * 4u;
        uint32_t val = 0u;
        if (byte_off + 4u <= sizeof(s->disk)) {
            val = sim_get_le32(&s->disk[byte_off]);
        }
        s->xfer_word_idx++;
        s->xfer_words_left--;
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
        s->cfg = val & ~MSDC_CFG_RST;
        break;
    case MSDC_IOCON:   s->iocon = val; break;
    case MSDC_INT:     s->intr &= ~val; break;
    case MSDC_INTEN:   s->inten = val; break;
    case MSDC_FIFOCS:
        if (val & MSDC_FIFOCS_CLR) s->fifocs = 0u;
        break;
    case MSDC_TXDATA:
        if (s->xfer_active && s->xfer_is_write && s->xfer_words_left > 0u) {
            uint64_t byte_off = (uint64_t)s->xfer_lba * MSDC0_SECTOR_SIZE + (uint64_t)s->xfer_word_idx * 4u;
            if (byte_off + 4u <= sizeof(s->disk)) {
                sim_put_le32(&s->disk[byte_off], val);
            }
            s->xfer_word_idx++;
            s->xfer_words_left--;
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
        s->intr |= MSDC_INT_CMDRDY;
        if (opc == MMC_CMD_SEND_OP_COND) {
            s->resp[0] = s->resp_ocr;
        } else {
            s->resp[0] = 0x00000900u;
        }
        if (opc == MMC_CMD_READ_SINGLE_BLOCK || opc == MMC_CMD_READ_MULTIPLE_BLOCK) {
            uint32_t blocks = (opc == MMC_CMD_READ_SINGLE_BLOCK) ? 1u : s->blk_num;
            s->xfer_lba = s->sdc_arg;
            s->xfer_words_left = blocks * (MSDC0_SECTOR_SIZE / 4u);
            s->xfer_word_idx = 0u;
            s->xfer_is_write = 0;
            s->xfer_active = 1;
        } else if (opc == MMC_CMD_WRITE_BLOCK || opc == MMC_CMD_WRITE_MULTIPLE_BLOCK) {
            uint32_t blocks = (opc == MMC_CMD_WRITE_BLOCK) ? 1u : s->blk_num;
            s->xfer_lba = s->sdc_arg;
            s->xfer_words_left = blocks * (MSDC0_SECTOR_SIZE / 4u);
            s->xfer_word_idx = 0u;
            s->xfer_is_write = 1;
            s->xfer_active = 1;
            s->write_tx_count++;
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

static void put_le16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put_le32(uint8_t *p, uint32_t v) { sim_put_le32(p, v); }
static void put_le64(uint8_t *p, uint64_t v) { put_le32(p, (uint32_t)v); put_le32(p + 4, (uint32_t)(v >> 32)); }

static void write_gpt_entry(uint32_t idx, uint64_t flba, uint64_t llba, const char *name)
{
    uint8_t *e = g_sim.disk + 2u * GPT_SECTOR_SIZE + idx * 128u;
    memset(e, 0, 128u);
    e[0] = 0xAAu;
    e[16] = 0xBBu;
    put_le64(e + 32, flba);
    put_le64(e + 40, llba);
    for (size_t i = 0; name[i] && i < GPT_NAME_MAX; ++i) {
        put_le16(e + 56 + i * 2u, (uint16_t)(uint8_t)name[i]);
    }
}

static void build_sim_gpt_image(void)
{
    memset(&g_sim, 0, sizeof(g_sim));
    g_sim.resp_ocr = 0xC0FF8080u;
    g_sim.ps = MSDC_PS_CDSTS | MSDC_PS_DAT0;

    write_gpt_entry(0,   34u,  233u, "efs");
    write_gpt_entry(1,  234u,  433u, "nvram");
    write_gpt_entry(2,  434u,  633u, "vbmeta");
    write_gpt_entry(3,  634u, 1633u, "aurora_fs");
    write_gpt_entry(4, 1634u, 2633u, "aurora_model");
    write_gpt_entry(5, 2634u, 3633u, "userdata");

    uint8_t *hdr = g_sim.disk + GPT_SECTOR_SIZE;
    memcpy(hdr, "EFI PART", 8);
    put_le32(hdr + 8, 0x00010000u);
    put_le32(hdr + 12, 92u);
    put_le64(hdr + 24, 1u);
    put_le64(hdr + 40, 34u);
    put_le64(hdr + 48, SIM_SECTORS - 34u);
    put_le64(hdr + 72, 2u);
    put_le32(hdr + 80, 128u);
    put_le32(hdr + 84, 128u);
    uint32_t ecrc = gpt_crc32_update(0u, g_sim.disk + 2u * GPT_SECTOR_SIZE, 128u * 128u);
    put_le32(hdr + 88, ecrc);
    put_le32(hdr + 16, 0u);
    uint32_t hcrc = gpt_crc32_update(0u, hdr, 92u);
    put_le32(hdr + 16, hcrc);
}

static int mock_virtio_read(void *ctx, uint64_t lba, uint64_t count, void *buf)
{
    (void)ctx;
    memset(buf, (int)(lba & 0xFFu), (size_t)(count * GPT_SECTOR_SIZE));
    return GPT_OK;
}

static int mock_virtio_write(void *ctx, uint64_t lba, uint64_t count, const void *buf)
{
    (void)ctx; (void)lba; (void)count; (void)buf;
    return GPT_OK;
}

static const struct blk_dev_ops g_mock_virtio_ops = {
    .read_sectors = mock_virtio_read,
    .write_sectors = mock_virtio_write
};

int main(void)
{
    struct msdc0_dev msdc;
    struct blk_dev dev;
    uint8_t wbuf[2u * GPT_SECTOR_SIZE];
    uint8_t rbuf[2u * GPT_SECTOR_SIZE];

    build_sim_gpt_image();
    CHECK("msdc0_init succeeds", msdc0_init(&msdc, &sim_ops, &g_sim, 0) == MSDC0_OK);
    msdc.total_sectors = SIM_SECTORS;

    /* 1. aurora_fs: writable init, bounded read/write, physical LBA offset verified */
    CHECK("init aurora_fs writable",
          blk_dev_init_msdc0_gpt(&dev, &msdc, SIM_SECTORS, "aurora_fs", 1) == GPT_OK);
    CHECK("aurora_fs kind is MSDC0_PART", dev.kind == BLK_DEV_MSDC0_PART);
    CHECK("aurora_fs sector_count is 1000", dev.sector_count == 1000u);
    CHECK("aurora_fs writable is 1", dev.writable == 1);
    CHECK("aurora_fs first_lba is 634", dev.part.part.first_lba == 634u);

    memset(wbuf, 0x5Au, GPT_SECTOR_SIZE);
    memset(wbuf + GPT_SECTOR_SIZE, 0xA5u, GPT_SECTOR_SIZE);
    CHECK("write 2 sectors to aurora_fs at rel_lba 10",
          blk_dev_write(&dev, 10u, 2u, wbuf) == GPT_OK);
    CHECK("backing image at physical LBA 644..645 matches wbuf",
          memcmp(g_sim.disk + 644u * GPT_SECTOR_SIZE, wbuf, 2u * GPT_SECTOR_SIZE) == 0);

    memset(rbuf, 0, sizeof(rbuf));
    CHECK("read 2 sectors from aurora_fs at rel_lba 10",
          blk_dev_read(&dev, 10u, 2u, rbuf) == GPT_OK);
    CHECK("readback matches written data",
          memcmp(rbuf, wbuf, 2u * GPT_SECTOR_SIZE) == 0);

    /* Last valid sector in aurora_fs (rel_lba 999 -> physical LBA 1633) */
    memset(wbuf, 0x3Cu, GPT_SECTOR_SIZE);
    CHECK("write last valid sector rel_lba 999",
          blk_dev_write(&dev, 999u, 1u, wbuf) == GPT_OK);
    CHECK("backing image at physical LBA 1633 matches",
          memcmp(g_sim.disk + 1633u * GPT_SECTOR_SIZE, wbuf, GPT_SECTOR_SIZE) == 0);

    /* 2. Out-of-bounds LBA reads/writes fail closed */
    uint64_t prev_writes = g_sim.write_tx_count;
    CHECK("read rel_lba == sector_count rejected",
          blk_dev_read(&dev, 1000u, 1u, rbuf) == GPT_E_BOUNDS);
    CHECK("write rel_lba == sector_count rejected",
          blk_dev_write(&dev, 1000u, 1u, wbuf) == GPT_E_BOUNDS &&
          g_sim.write_tx_count == prev_writes);
    CHECK("read rel_lba + count > sector_count rejected",
          blk_dev_read(&dev, 999u, 2u, rbuf) == GPT_E_BOUNDS);
    CHECK("write rel_lba + count > sector_count rejected",
          blk_dev_write(&dev, 999u, 2u, wbuf) == GPT_E_BOUNDS &&
          g_sim.write_tx_count == prev_writes);
    CHECK("read overflow rel_lba + count rejected",
          blk_dev_read(&dev, 1u, UINT64_MAX, rbuf) == GPT_E_BOUNDS);
    CHECK("write overflow rel_lba + count rejected",
          blk_dev_write(&dev, 1u, UINT64_MAX, wbuf) == GPT_E_BOUNDS &&
          g_sim.write_tx_count == prev_writes);
    CHECK("read UINT64_MAX rel_lba rejected",
          blk_dev_read(&dev, UINT64_MAX, 1u, rbuf) == GPT_E_BOUNDS);
    CHECK("write UINT64_MAX rel_lba rejected",
          blk_dev_write(&dev, UINT64_MAX, 1u, wbuf) == GPT_E_BOUNDS &&
          g_sim.write_tx_count == prev_writes);

    /* 3. aurora_model is read-only (writes refused) */
    g_sim.disk[1634u * GPT_SECTOR_SIZE] = 0x77u;
    CHECK("init aurora_model read-only",
          blk_dev_init_msdc0_gpt(&dev, &msdc, SIM_SECTORS, "aurora_model", 0) == GPT_OK);
    CHECK("aurora_model writable is 0", dev.writable == 0);
    memset(rbuf, 0, GPT_SECTOR_SIZE);
    CHECK("read aurora_model succeeds",
          blk_dev_read(&dev, 0u, 1u, rbuf) == GPT_OK && rbuf[0] == 0x77u);
    prev_writes = g_sim.write_tx_count;
    CHECK("write aurora_model refused",
          blk_dev_write(&dev, 0u, 1u, wbuf) == GPT_E_PROTECTED &&
          g_sim.write_tx_count == prev_writes &&
          g_sim.disk[1634u * GPT_SECTOR_SIZE] == 0x77u);

    /* 4. Protected partitions (efs, userdata, vbmeta) fail-closed */
    static const char *const prot_names[] = { "efs", "userdata", "vbmeta" };
    for (size_t i = 0; i < 3u; ++i) {
        CHECK("writable open on protected partition refused",
              blk_dev_init_msdc0_gpt(&dev, &msdc, SIM_SECTORS, prot_names[i], 1) == GPT_E_PROTECTED &&
              dev.kind == BLK_DEV_NONE &&
              dev.writable == 0 &&
              dev.sector_count == 0u);
        CHECK("read-only open on protected partition succeeds",
              blk_dev_init_msdc0_gpt(&dev, &msdc, SIM_SECTORS, prot_names[i], 0) == GPT_OK);
        prev_writes = g_sim.write_tx_count;
        CHECK("write to protected partition refused",
              blk_dev_write(&dev, 0u, 1u, wbuf) == GPT_E_PROTECTED &&
              g_sim.write_tx_count == prev_writes);

        /* Defense-in-depth: even if writable flag is tampered, blk_dev_write still refuses */
        dev.writable = 1;
        CHECK("defense-in-depth write to protected partition refused",
              blk_dev_write(&dev, 0u, 1u, wbuf) == GPT_E_PROTECTED &&
              g_sim.write_tx_count == prev_writes);
    }

    /* 5. Generic BLK_DEV_VIRTIO ops initialization */
    CHECK("init generic BLK_DEV_VIRTIO",
          blk_dev_init_ops(&dev, BLK_DEV_VIRTIO, &g_mock_virtio_ops, 0, 16u, 1) == GPT_OK &&
          dev.kind == BLK_DEV_VIRTIO);
    CHECK("generic read succeeds", blk_dev_read(&dev, 3u, 1u, rbuf) == GPT_OK && rbuf[0] == 3u);
    CHECK("generic OOB rejected", blk_dev_read(&dev, 16u, 1u, rbuf) == GPT_E_BOUNDS);

    printf("blk_dev_test: %d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
