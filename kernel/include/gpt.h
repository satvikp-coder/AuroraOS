/*
 * kernel/include/gpt.h - Freestanding GPT partition parser & safety guard.
 *
 * Designed for bounded, read-only partition discovery on block devices
 * (e.g. eMMC mmcblk0 on SM-E045F or partitioned QEMU images).
 * Never touches protected device/modem/boot partitions (efs, nvram, lk, etc.).
 */
#ifndef AURORA_GPT_H
#define AURORA_GPT_H

#include <stddef.h>
#include <stdint.h>

#define GPT_SECTOR_SIZE   512u
#define GPT_MAX_ENTRIES   128u
#define GPT_MIN_ENTRY_SZ  128u
#define GPT_NAME_MAX      36u

enum gpt_err {
    GPT_OK           = 0,
    GPT_E_ARG        = -1,
    GPT_E_IO         = -2,
    GPT_E_SIG        = -3,
    GPT_E_CRC        = -4,
    GPT_E_BOUNDS     = -5,
    GPT_E_NOTFOUND   = -6,
    GPT_E_PROTECTED  = -7,
    GPT_E_OVERLAP    = -8
};

struct gpt_part {
    uint64_t first_lba;
    uint64_t last_lba;
    uint64_t sector_count;
    uint64_t attributes;
    char     name[GPT_NAME_MAX + 1u];
};

typedef int (*gpt_read_sector_fn)(void *ctx, uint64_t lba, uint8_t *buf512);

static inline uint16_t gpt_le16(const uint8_t *p)
{
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static inline uint32_t gpt_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline uint64_t gpt_le64(const uint8_t *p)
{
    return (uint64_t)gpt_le32(p) | ((uint64_t)gpt_le32(p + 4) << 32);
}

static inline uint32_t gpt_crc32_update(uint32_t crc, const uint8_t *data, size_t len)
{
    crc = ~crc;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b)
            crc = (crc >> 1) ^ (0xEDB88320u & (uint32_t)(-(int32_t)(crc & 1u)));
    }
    return ~crc;
}

static inline int gpt_streq_ci(const char *a, const char *b)
{
    if (!a || !b) return 0;
    while (*a && *b) {
        char ca = *a >= 'A' && *a <= 'Z' ? (char)(*a + 32) : *a;
        char cb = *b >= 'A' && *b <= 'Z' ? (char)(*b + 32) : *b;
        if (ca != cb) return 0;
        ++a; ++b;
    }
    return *a == *b;
}

static inline int gpt_is_protected_name(const char *name)
{
    static const char *const PROTECTED[] = {
        "efs", "sec_efs", "nvram", "nvcfg", "nvdata", "proinfo",
        "persist", "persistent", "lk", "boot", "recovery", "dtbo",
        "vbmeta", "vbmeta_system", "vbmeta_vendor", "seccfg", "efuse",
        "tee1", "tzar", "super", "userdata", "metadata", "keydata",
        "keyrefuge", "frp", "steady", "protect1", "protect2", "preloader",
        "md1img", "gz1", "spmfw", "scp1", "sspm_1", "sec1", "spu", "up_param",
        "misc", "para", "param",
        0
    };
    if (!name || !name[0]) return 1;
    for (size_t i = 0; PROTECTED[i]; ++i) {
        if (gpt_streq_ci(name, PROTECTED[i])) return 1;
    }
    return 0;
}

static inline int gpt_find_partition(gpt_read_sector_fn read_fn,
                                     void *ctx,
                                     uint64_t total_sectors,
                                     const char *target_name,
                                     int writable_access,
                                     struct gpt_part *out)
{
    if (!read_fn || !target_name || !target_name[0] || !out || total_sectors < 34u)
        return GPT_E_ARG;

    uint8_t hdr[GPT_SECTOR_SIZE];
    if (read_fn(ctx, 1u, hdr) != 0) return GPT_E_IO;

    static const uint8_t SIG[8] = { 'E','F','I',' ','P','A','R','T' };
    for (size_t i = 0; i < 8u; ++i) {
        if (hdr[i] != SIG[i]) return GPT_E_SIG;
    }
    uint32_t rev = gpt_le32(hdr + 8u);
    uint32_t hdr_sz = gpt_le32(hdr + 12u);
    uint32_t hdr_crc = gpt_le32(hdr + 16u);
    if (rev < 0x00010000u || hdr_sz < 92u || hdr_sz > GPT_SECTOR_SIZE) return GPT_E_BOUNDS;

    uint8_t hdr_copy[GPT_SECTOR_SIZE];
    for (size_t i = 0; i < hdr_sz; ++i) hdr_copy[i] = hdr[i];
    hdr_copy[16] = hdr_copy[17] = hdr_copy[18] = hdr_copy[19] = 0u;
    if (gpt_crc32_update(0u, hdr_copy, hdr_sz) != hdr_crc) return GPT_E_CRC;

    uint64_t my_lba = gpt_le64(hdr + 24u);
    uint64_t first_usable = gpt_le64(hdr + 40u);
    uint64_t last_usable = gpt_le64(hdr + 48u);
    uint64_t part_lba = gpt_le64(hdr + 72u);
    uint32_t num_entries = gpt_le32(hdr + 80u);
    uint32_t entry_sz = gpt_le32(hdr + 84u);
    uint32_t entries_crc = gpt_le32(hdr + 88u);

    if (my_lba != 1u || first_usable < 2u || last_usable < first_usable ||
        last_usable >= total_sectors || num_entries == 0u || num_entries > GPT_MAX_ENTRIES ||
        entry_sz < GPT_MIN_ENTRY_SZ || entry_sz > GPT_SECTOR_SIZE || (GPT_SECTOR_SIZE % entry_sz) != 0u) {
        return GPT_E_BOUNDS;
    }

    uint32_t per_sec = GPT_SECTOR_SIZE / entry_sz;
    uint32_t sec_count = (num_entries + per_sec - 1u) / per_sec;
    if (part_lba < 2u || part_lba + sec_count > total_sectors) return GPT_E_BOUNDS;

    uint32_t crc = 0u;
    uint32_t remaining = num_entries * entry_sz;
    int found = 0;
    uint64_t prev_first[GPT_MAX_ENTRIES];
    uint64_t prev_last[GPT_MAX_ENTRIES];
    uint32_t valid_n = 0u;

    for (uint32_t s = 0u; s < sec_count; ++s) {
        uint8_t sec[GPT_SECTOR_SIZE];
        if (read_fn(ctx, part_lba + s, sec) != 0) return GPT_E_IO;
        uint32_t take = remaining < GPT_SECTOR_SIZE ? remaining : GPT_SECTOR_SIZE;
        crc = gpt_crc32_update(crc, sec, take);
        remaining -= take;

        for (uint32_t k = 0u; k < per_sec && (s * per_sec + k) < num_entries; ++k) {
            const uint8_t *e = sec + k * entry_sz;
            int empty_guid = 1;
            for (size_t g = 0; g < 16u; ++g) {
                if (e[g] != 0u) { empty_guid = 0; break; }
            }
            if (empty_guid) continue;

            uint64_t flba = gpt_le64(e + 32u);
            uint64_t llba = gpt_le64(e + 40u);
            if (flba < first_usable || llba > last_usable || flba > llba)
                return GPT_E_BOUNDS;

            for (uint32_t p = 0u; p < valid_n; ++p) {
                if (!(llba < prev_first[p] || flba > prev_last[p]))
                    return GPT_E_OVERLAP;
            }
            prev_first[valid_n] = flba;
            prev_last[valid_n] = llba;
            valid_n++;

            char ascii[GPT_NAME_MAX + 1u];
            size_t ni = 0u;
            for (; ni < GPT_NAME_MAX; ++ni) {
                uint16_t ch = gpt_le16(e + 56u + ni * 2u);
                if (ch == 0u) break;
                ascii[ni] = (ch >= 0x20u && ch <= 0x7Eu) ? (char)ch : '?';
            }
            ascii[ni] = '\0';

            if (gpt_streq_ci(ascii, target_name)) {
                if (writable_access && gpt_is_protected_name(ascii))
                    return GPT_E_PROTECTED;
                out->first_lba = flba;
                out->last_lba = llba;
                out->sector_count = llba - flba + 1u;
                out->attributes = gpt_le64(e + 48u);
                for (size_t i = 0; i <= ni; ++i) out->name[i] = ascii[i];
                found = 1;
            }
        }
    }

    if (crc != entries_crc) return GPT_E_CRC;
    return found ? GPT_OK : GPT_E_NOTFOUND;
}

#endif /* AURORA_GPT_H */
