/* tests/kernel-host/gpt_test.c - host tests for kernel/include/gpt.h */
#include <stdio.h>
#include <string.h>
#include <gpt.h>

static int passed, failed;
#define CHECK(name, cond) do { if (cond) passed++; else { failed++; printf("  FAIL: %s (line %d)\n", name, __LINE__); } } while (0)

#define TEST_SECTORS 4096u
static uint8_t disk[TEST_SECTORS * GPT_SECTOR_SIZE];

static int mem_read_sector(void *ctx, uint64_t lba, uint8_t *buf512)
{
    (void)ctx;
    if (lba >= TEST_SECTORS) return -1;
    memcpy(buf512, disk + lba * GPT_SECTOR_SIZE, GPT_SECTOR_SIZE);
    return 0;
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
    e[0] = 0xAA; /* non-zero type GUID */
    e[16] = 0xBB;
    put_le64(e + 32, flba);
    put_le64(e + 40, llba);
    for (size_t i = 0; name[i] && i < GPT_NAME_MAX; ++i)
        put_le16(e + 56 + i * 2u, (uint16_t)(uint8_t)name[i]);
}

static void build_valid_gpt(void)
{
    memset(disk, 0, sizeof(disk));
    write_entry(0, 34u, 1033u, "efs");
    write_entry(1, 1034u, 2033u, "aurora_fs");
    write_entry(2, 2034u, 3033u, "aurora_model");
    write_entry(3, 3034u, 4000u, "userdata");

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

    build_valid_gpt();
    CHECK("find aurora_fs writable succeeds",
          gpt_find_partition(mem_read_sector, 0, TEST_SECTORS, "aurora_fs", 1, &p) == GPT_OK &&
          p.first_lba == 1034u && p.sector_count == 1000u);
    CHECK("find aurora_model read-only succeeds",
          gpt_find_partition(mem_read_sector, 0, TEST_SECTORS, "aurora_model", 0, &p) == GPT_OK &&
          p.first_lba == 2034u && p.sector_count == 1000u);
    CHECK("protected efs refused for writable access",
          gpt_find_partition(mem_read_sector, 0, TEST_SECTORS, "efs", 1, &p) == GPT_E_PROTECTED);
    CHECK("protected userdata refused for writable access",
          gpt_find_partition(mem_read_sector, 0, TEST_SECTORS, "userdata", 1, &p) == GPT_E_PROTECTED);
    CHECK("missing partition returns GPT_E_NOTFOUND",
          gpt_find_partition(mem_read_sector, 0, TEST_SECTORS, "nonexistent", 0, &p) == GPT_E_NOTFOUND);

    /* Corrupt entry array -> CRC mismatch */
    disk[2u * GPT_SECTOR_SIZE + 50u] ^= 0x01u;
    CHECK("corrupt entry array rejected",
          gpt_find_partition(mem_read_sector, 0, TEST_SECTORS, "aurora_fs", 0, &p) == GPT_E_CRC);

    /* Corrupt header -> CRC mismatch */
    build_valid_gpt();
    disk[GPT_SECTOR_SIZE + 40u] ^= 0x01u;
    CHECK("corrupt header rejected",
          gpt_find_partition(mem_read_sector, 0, TEST_SECTORS, "aurora_fs", 0, &p) == GPT_E_CRC);

    /* Corrupt signature */
    build_valid_gpt();
    disk[GPT_SECTOR_SIZE] = 'X';
    CHECK("bad signature rejected",
          gpt_find_partition(mem_read_sector, 0, TEST_SECTORS, "aurora_fs", 0, &p) == GPT_E_SIG);

    /* Overlapping partitions rejected */
    build_valid_gpt();
    write_entry(2, 2000u, 3000u, "aurora_model");
    put_le32(disk + GPT_SECTOR_SIZE + 88u, gpt_crc32_update(0u, disk + 2u * GPT_SECTOR_SIZE, 128u * 128u));
    put_le32(disk + GPT_SECTOR_SIZE + 16u, 0u);
    put_le32(disk + GPT_SECTOR_SIZE + 16u, gpt_crc32_update(0u, disk + GPT_SECTOR_SIZE, 92u));
    CHECK("overlapping partitions rejected",
          gpt_find_partition(mem_read_sector, 0, TEST_SECTORS, "aurora_fs", 0, &p) == GPT_E_OVERLAP);

    printf("gpt_test: %d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
