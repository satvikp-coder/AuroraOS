/*
 * kernel/include/blk_dev.h - Unified kernel block-device interface.
 *
 * Abstracts block storage backends (virtio-blk, MSDC0 GPT partition slices)
 * behind a single bounded sector read/write interface. MSDC0 partitions are
 * always bound through gpt_find_partition() and blk_part_init() so protected
 * device/boot/modem partitions remain fail-closed.
 */
#ifndef AURORA_BLK_DEV_H
#define AURORA_BLK_DEV_H

#include <stddef.h>
#include <stdint.h>
#include <blk_part.h>
#include <msdc0.h>

enum blk_dev_kind {
    BLK_DEV_NONE       = 0,
    BLK_DEV_VIRTIO     = 1,
    BLK_DEV_MSDC0_PART = 2
};

struct blk_dev_ops {
    int (*read_sectors)(void *ctx, uint64_t lba, uint64_t count, void *buf);
    int (*write_sectors)(void *ctx, uint64_t lba, uint64_t count, const void *buf);
};

struct blk_dev {
    enum blk_dev_kind         kind;
    const struct blk_dev_ops *ops;
    void                     *ctx;
    uint64_t                  sector_count;
    int                       writable;
    struct msdc0_dev         *msdc;
    struct blk_part           part;
};

/* Initialize a generic block device with explicit ops (e.g., BLK_DEV_VIRTIO). */
int blk_dev_init_ops(struct blk_dev *dev,
                     enum blk_dev_kind kind,
                     const struct blk_dev_ops *ops,
                     void *ctx,
                     uint64_t sector_count,
                     int writable);

/* Initialize a block device backed by a GPT partition on an MSDC0 eMMC device.
 * Enforces gpt_find_partition() + blk_part_init() so protected partitions
 * (efs, sec_efs, nvram, proinfo, lk, vbmeta*, userdata, etc.) are fail-closed. */
int blk_dev_init_msdc0_gpt(struct blk_dev *dev,
                           struct msdc0_dev *msdc,
                           uint64_t total_sectors,
                           const char *part_name,
                           int writable);

/* Read count 512-byte sectors starting at partition-relative rel_lba. */
int blk_dev_read(struct blk_dev *dev,
                 uint64_t rel_lba,
                 uint64_t count,
                 void *buf);

/* Write count 512-byte sectors starting at partition-relative rel_lba. */
int blk_dev_write(struct blk_dev *dev,
                  uint64_t rel_lba,
                  uint64_t count,
                  const void *buf);

#endif /* AURORA_BLK_DEV_H */
