/* tests/kernel-host/blk_part_test.c - host tests for kernel/include/blk_part.h */
#include <stdio.h>
#include <string.h>
#include <blk_part.h>

static int passed, failed;
#define CHECK(name, cond) do { if (cond) passed++; else { failed++; printf("  FAIL: %s (line %d)\n", name, __LINE__); } } while (0)

#define TEST_SECTORS 4096u
static uint8_t disk[TEST_SECTORS * GPT_SECTOR_SIZE];
static uint64_t last_read_lba;
static uint64_t last_write_lba;
static uint64_t write_calls;

static int mem_read_sector(void *ctx, uint64_t lba, void *buf)
{
    (void)ctx;
    last_read_lba = lba;
    if (lba >= TEST_SECTORS) return -1;
    memcpy(buf, disk + lba * GPT_SECTOR_SIZE, GPT_SECTOR_SIZE);
    return 0;
}

static int mem_write_sector(void *ctx, uint64_t lba, const void *buf)
{
    (void)ctx;
    last_write_lba = lba;
    write_calls++;
    if (lba >= TEST_SECTORS) return -1;
    memcpy(disk + lba * GPT_SECTOR_SIZE, buf, GPT_SECTOR_SIZE);
    return 0;
}

static int gpt_read_adapter(void *ctx, uint64_t lba, uint8_t *buf512)
{
    return mem_read_sector(ctx, lba, buf512);
}

static void put_le16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put_le32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static void put_le64(uint8_t *p, uint64_t v) { put_le32(p, (uint32_t)v); put_le32(p + 4, (uint32_t)(v >> 32)); }

static void write_entry(uint32_t idx, uint64_t flba, uint64_t llba, const char *name)
{
    uint8_t *e = disk + 2u * GPT_SECTOR_SIZE + idx * 128u;
    memset(e, 0, 128u);
    e[0] = 0xAA;
    e[16] = 0xBB;
    put_le64(e + 32, flba);
    put_le64(e + 40, llba);
    for (size_t i = 0; name[i] && i < GPT_NAME_MAX; ++i)
        put_le16(e + 56 + i * 2u, (uint16_t)(uint8_t)name[i]);
}

static void build_valid_gpt(void)
{
    memset(disk, 0, sizeof(disk));
    write_entry(0, 34u, 233u, "efs");
    write_entry(1, 234u, 433u, "nvram");
    write_entry(2, 434u, 633u, "vbmeta");
    write_entry(3, 634u, 1633u, "aurora_fs");
    write_entry(4, 1634u, 2633u, "aurora_model");
    write_entry(5, 2634u, 3633u, "userdata");

    uint8_t *hdr = disk + GPT_SECTOR_SIZE;
    memcpy(hdr, "EFI PART", 8);
    put_le32(hdr + 8, 0x00010000u);
    put_le32(hdr + 12, 92u);
    put_le64(hdr + 24, 1u);
    put_le64(hdr + 40, 34u);
    put_le64(hdr + 48, TEST_SECTORS - 34u);
    put_le64(hdr + 72, 2u);
    put_le32(hdr + 80, 128u);
    put_le32(hdr + 84, 128u);
    uint32_t ecrc = gpt_crc32_update(0u, disk + 2u * GPT_SECTOR_SIZE, 128u * 128u);
    put_le32(hdr + 88, ecrc);
    put_le32(hdr + 16, 0u);
    uint32_t hcrc = gpt_crc32_update(0u, hdr, 92u);
    put_le32(hdr + 16, hcrc);
}

int main(void)
{
    struct gpt_part p;
    struct blk_part bp;
    uint8_t wbuf[2u * GPT_SECTOR_SIZE];
    uint8_t rbuf[2u * GPT_SECTOR_SIZE];

    build_valid_gpt();
    write_calls = 0u;

    /* 1. Valid bounded read/write on aurora_fs + physical LBA translation */
    CHECK("find aurora_fs writable",
          gpt_find_partition(gpt_read_adapter, 0, TEST_SECTORS, "aurora_fs", 1, &p) == GPT_OK &&
          p.first_lba == 634u && p.sector_count == 1000u);
    CHECK("init aurora_fs writable",
          blk_part_init(&bp, &p, mem_read_sector, mem_write_sector, 0, 1) == GPT_OK);

    memset(wbuf, 0x5Au, GPT_SECTOR_SIZE);
    memset(wbuf + GPT_SECTOR_SIZE, 0xA5u, GPT_SECTOR_SIZE);
    CHECK("write 2 sectors at rel_lba 10",
          blk_part_write(&bp, 10u, 2u, wbuf) == GPT_OK);
    CHECK("physical LBA translated for write",
          last_write_lba == 634u + 10u + 1u);
    CHECK("disk bytes at physical LBA 644 match",
          memcmp(disk + 644u * GPT_SECTOR_SIZE, wbuf, 2u * GPT_SECTOR_SIZE) == 0);

    memset(rbuf, 0, sizeof(rbuf));
    CHECK("read 2 sectors at rel_lba 10",
          blk_part_read(&bp, 10u, 2u, rbuf) == GPT_OK);
    CHECK("physical LBA translated for read",
          last_read_lba == 634u + 10u + 1u);
    CHECK("readback matches written data",
          memcmp(rbuf, wbuf, 2u * GPT_SECTOR_SIZE) == 0);

    /* Boundary read/write at last sector */
    memset(wbuf, 0x3Cu, GPT_SECTOR_SIZE);
    CHECK("write at last valid rel_lba",
          blk_part_write(&bp, 999u, 1u, wbuf) == GPT_OK && last_write_lba == 1633u);
    memset(rbuf, 0, GPT_SECTOR_SIZE);
    CHECK("read at last valid rel_lba",
          blk_part_read(&bp, 999u, 1u, rbuf) == GPT_OK &&
          last_read_lba == 1633u &&
          memcmp(rbuf, wbuf, GPT_SECTOR_SIZE) == 0);

    /* 2. Read-only refusal on aurora_model */
    CHECK("find aurora_model read-only",
          gpt_find_partition(gpt_read_adapter, 0, TEST_SECTORS, "aurora_model", 0, &p) == GPT_OK &&
          p.first_lba == 1634u && p.sector_count == 1000u);
    disk[1634u * GPT_SECTOR_SIZE] = 0x77u;
    CHECK("init aurora_model read-only",
          blk_part_init(&bp, &p, mem_read_sector, mem_write_sector, 0, 0) == GPT_OK);
    memset(rbuf, 0, GPT_SECTOR_SIZE);
    CHECK("read aurora_model succeeds",
          blk_part_read(&bp, 0u, 1u, rbuf) == GPT_OK && rbuf[0] == 0x77u);
    uint64_t prev_writes = write_calls;
    CHECK("write aurora_model refused",
          blk_part_write(&bp, 0u, 1u, wbuf) == GPT_E_PROTECTED &&
          write_calls == prev_writes &&
          disk[1634u * GPT_SECTOR_SIZE] == 0x77u);

    /* 3. Out-of-bounds LBA & overflow rel_lba + count refusal */
    CHECK("init aurora_fs writable for bounds checks",
          gpt_find_partition(gpt_read_adapter, 0, TEST_SECTORS, "aurora_fs", 1, &p) == GPT_OK &&
          blk_part_init(&bp, &p, mem_read_sector, mem_write_sector, 0, 1) == GPT_OK);
    prev_writes = write_calls;
    CHECK("read rel_lba == sector_count rejected",
          blk_part_read(&bp, 1000u, 1u, rbuf) == GPT_E_BOUNDS);
    CHECK("write rel_lba == sector_count rejected",
          blk_part_write(&bp, 1000u, 1u, wbuf) == GPT_E_BOUNDS && write_calls == prev_writes);
    CHECK("read rel_lba + count > sector_count rejected",
          blk_part_read(&bp, 999u, 2u, rbuf) == GPT_E_BOUNDS);
    CHECK("write rel_lba + count > sector_count rejected",
          blk_part_write(&bp, 999u, 2u, wbuf) == GPT_E_BOUNDS && write_calls == prev_writes);
    CHECK("read overflow rel_lba + count rejected",
          blk_part_read(&bp, 1u, UINT64_MAX, rbuf) == GPT_E_BOUNDS);
    CHECK("write overflow rel_lba + count rejected",
          blk_part_write(&bp, 1u, UINT64_MAX, wbuf) == GPT_E_BOUNDS && write_calls == prev_writes);
    CHECK("read UINT64_MAX rel_lba rejected",
          blk_part_read(&bp, UINT64_MAX, 1u, rbuf) == GPT_E_BOUNDS);
    CHECK("write UINT64_MAX rel_lba rejected",
          blk_part_write(&bp, UINT64_MAX, 1u, wbuf) == GPT_E_BOUNDS && write_calls == prev_writes);

    /* 4. Protected partition refusal (efs, nvram, userdata, vbmeta) */
    static const char *const prot_names[] = { "efs", "nvram", "userdata", "vbmeta" };
    for (size_t i = 0; i < 4u; ++i) {
        CHECK("find protected partition read-only",
              gpt_find_partition(gpt_read_adapter, 0, TEST_SECTORS, prot_names[i], 0, &p) == GPT_OK);
        CHECK("init protected partition writable refused",
              blk_part_init(&bp, &p, mem_read_sector, mem_write_sector, 0, 1) == GPT_E_PROTECTED &&
              bp.writable == 0);
        CHECK("init protected partition read-only succeeds",
              blk_part_init(&bp, &p, mem_read_sector, mem_write_sector, 0, 0) == GPT_OK);
        prev_writes = write_calls;
        CHECK("write to read-only protected partition refused",
              blk_part_write(&bp, 0u, 1u, wbuf) == GPT_E_PROTECTED && write_calls == prev_writes);

        /* Defense-in-depth: even if writable & write_sector are forced, write must still refuse */
        bp.writable = 1;
        bp.write_sector = mem_write_sector;
        CHECK("defense-in-depth write to protected partition refused",
              blk_part_write(&bp, 0u, 1u, wbuf) == GPT_E_PROTECTED && write_calls == prev_writes);
    }

    printf("blk_part_test: %d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
