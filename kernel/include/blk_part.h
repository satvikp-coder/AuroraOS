/*
 * kernel/include/blk_part.h - Bounded GPT partition block-slice wrapper.
 *
 * Translates partition-relative LBAs to physical device LBAs within a
 * validated struct gpt_part slice, enforcing overflow-safe bounds,
 * read-only mode, and fail-closed protection for protected partitions.
 */
#ifndef AURORA_BLK_PART_H
#define AURORA_BLK_PART_H

#include <stddef.h>
#include <stdint.h>
#include <gpt.h>

typedef int (*blk_part_read_sector_fn)(void *ctx, uint64_t lba, void *buf);
typedef int (*blk_part_write_sector_fn)(void *ctx, uint64_t lba, const void *buf);

struct blk_part {
    struct gpt_part          part;
    blk_part_read_sector_fn  read_sector;
    blk_part_write_sector_fn write_sector;
    void                    *ctx;
    int                      writable;
};

static inline int blk_part_init(struct blk_part *bp,
                                const struct gpt_part *part,
                                blk_part_read_sector_fn read_sector,
                                blk_part_write_sector_fn write_sector,
                                void *ctx,
                                int writable)
{
    if (!bp) return GPT_E_ARG;

    /* Fail closed before validating inputs. */
    bp->part.first_lba = 0u;
    bp->part.last_lba = 0u;
    bp->part.sector_count = 0u;
    bp->part.attributes = 0u;
    bp->part.name[0] = '\0';
    bp->read_sector = 0;
    bp->write_sector = 0;
    bp->ctx = 0;
    bp->writable = 0;

    if (!part || !read_sector) return GPT_E_ARG;
    if (part->sector_count == 0u || part->first_lba > UINT64_MAX - part->sector_count)
        return GPT_E_BOUNDS;

    if (writable) {
        if (gpt_is_protected_name(part->name)) return GPT_E_PROTECTED;
        if (!write_sector) return GPT_E_ARG;
    }

    bp->part = *part;
    bp->part.name[GPT_NAME_MAX] = '\0';
    bp->read_sector = read_sector;
    bp->write_sector = writable ? write_sector : 0;
    bp->ctx = ctx;
    bp->writable = writable ? 1 : 0;
    return GPT_OK;
}

static inline int blk_part_read(struct blk_part *bp,
                                uint64_t rel_lba,
                                uint64_t count,
                                void *buf)
{
    if (!bp || !bp->read_sector || !buf) return GPT_E_ARG;
    if (bp->part.sector_count == 0u ||
        rel_lba >= bp->part.sector_count ||
        count > bp->part.sector_count - rel_lba ||
        bp->part.first_lba > UINT64_MAX - bp->part.sector_count) {
        return GPT_E_BOUNDS;
    }

    for (uint64_t i = 0u; i < count; ++i) {
        if (bp->read_sector(bp->ctx,
                            bp->part.first_lba + rel_lba + i,
                            (uint8_t *)buf + i * GPT_SECTOR_SIZE) != 0) {
            return GPT_E_IO;
        }
    }
    return GPT_OK;
}

static inline int blk_part_write(struct blk_part *bp,
                                 uint64_t rel_lba,
                                 uint64_t count,
                                 const void *buf)
{
    if (!bp || !buf) return GPT_E_ARG;
    if (!bp->writable) return GPT_E_PROTECTED;
    if (gpt_is_protected_name(bp->part.name)) return GPT_E_PROTECTED;
    if (!bp->write_sector) return GPT_E_ARG;
    if (bp->part.sector_count == 0u ||
        rel_lba >= bp->part.sector_count ||
        count > bp->part.sector_count - rel_lba ||
        bp->part.first_lba > UINT64_MAX - bp->part.sector_count) {
        return GPT_E_BOUNDS;
    }

    for (uint64_t i = 0u; i < count; ++i) {
        if (bp->write_sector(bp->ctx,
                             bp->part.first_lba + rel_lba + i,
                             (const uint8_t *)buf + i * GPT_SECTOR_SIZE) != 0) {
            return GPT_E_IO;
        }
    }
    return GPT_OK;
}

#endif /* AURORA_BLK_PART_H */
