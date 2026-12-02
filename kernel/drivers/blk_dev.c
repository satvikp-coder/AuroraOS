/*
 * kernel/drivers/blk_dev.c - Unified block-device interface implementation.
 */
#include <blk_dev.h>

static void blk_dev_reset(struct blk_dev *dev)
{
    dev->kind = BLK_DEV_NONE;
    dev->ops = 0;
    dev->ctx = 0;
    dev->sector_count = 0u;
    dev->writable = 0;
    dev->msdc = 0;
    dev->part.part.first_lba = 0u;
    dev->part.part.last_lba = 0u;
    dev->part.part.sector_count = 0u;
    dev->part.part.attributes = 0u;
    dev->part.part.name[0] = '\0';
    dev->part.read_sector = 0;
    dev->part.write_sector = 0;
    dev->part.ctx = 0;
    dev->part.writable = 0;
}

static int msdc0_gpt_read_adapter(void *ctx, uint64_t lba, uint8_t *buf512)
{
    return msdc0_read_blocks((struct msdc0_dev *)ctx, lba, buf512, 1u);
}

static int msdc0_part_read_sector(void *ctx, uint64_t lba, void *buf)
{
    return msdc0_read_blocks((struct msdc0_dev *)ctx, lba, buf, 1u);
}

static int msdc0_part_write_sector(void *ctx, uint64_t lba, const void *buf)
{
    return msdc0_write_blocks((struct msdc0_dev *)ctx, lba, buf, 1u);
}

static int msdc0_part_ops_read(void *ctx, uint64_t lba, uint64_t count, void *buf)
{
    return blk_part_read((struct blk_part *)ctx, lba, count, buf);
}

static int msdc0_part_ops_write(void *ctx, uint64_t lba, uint64_t count, const void *buf)
{
    return blk_part_write((struct blk_part *)ctx, lba, count, buf);
}

static const struct blk_dev_ops g_msdc0_part_ops = {
    .read_sectors = msdc0_part_ops_read,
    .write_sectors = msdc0_part_ops_write
};

int blk_dev_init_ops(struct blk_dev *dev,
                     enum blk_dev_kind kind,
                     const struct blk_dev_ops *ops,
                     void *ctx,
                     uint64_t sector_count,
                     int writable)
{
    if (!dev) return GPT_E_ARG;
    blk_dev_reset(dev);

    if (kind == BLK_DEV_NONE || !ops || !ops->read_sectors)
        return GPT_E_ARG;
    if (sector_count == 0u)
        return GPT_E_BOUNDS;
    if (writable && !ops->write_sectors)
        return GPT_E_ARG;

    dev->kind = kind;
    dev->ops = ops;
    dev->ctx = ctx;
    dev->sector_count = sector_count;
    dev->writable = writable ? 1 : 0;
    return GPT_OK;
}

int blk_dev_init_msdc0_gpt(struct blk_dev *dev,
                           struct msdc0_dev *msdc,
                           uint64_t total_sectors,
                           const char *part_name,
                           int writable)
{
    struct gpt_part part;
    int rc;

    if (!dev) return GPT_E_ARG;
    blk_dev_reset(dev);

    if (!msdc || !msdc->initialized || !part_name || !part_name[0] || total_sectors < 34u)
        return GPT_E_ARG;

    if (writable && gpt_is_protected_name(part_name))
        return GPT_E_PROTECTED;
    if (writable && msdc->readonly)
        return GPT_E_PROTECTED;

    rc = gpt_find_partition(msdc0_gpt_read_adapter,
                            msdc,
                            total_sectors,
                            part_name,
                            writable ? 1 : 0,
                            &part);
    if (rc != GPT_OK)
        return rc;

    rc = blk_part_init(&dev->part,
                       &part,
                       msdc0_part_read_sector,
                       writable ? msdc0_part_write_sector : 0,
                       msdc,
                       writable ? 1 : 0);
    if (rc != GPT_OK) {
        blk_dev_reset(dev);
        return rc;
    }

    dev->kind = BLK_DEV_MSDC0_PART;
    dev->ops = &g_msdc0_part_ops;
    dev->ctx = &dev->part;
    dev->sector_count = dev->part.part.sector_count;
    dev->writable = dev->part.writable;
    dev->msdc = msdc;
    return GPT_OK;
}

int blk_dev_read(struct blk_dev *dev,
                 uint64_t rel_lba,
                 uint64_t count,
                 void *buf)
{
    if (!dev || dev->kind == BLK_DEV_NONE || !dev->ops || !dev->ops->read_sectors || !buf)
        return GPT_E_ARG;
    if (dev->sector_count == 0u ||
        rel_lba >= dev->sector_count ||
        count > dev->sector_count - rel_lba) {
        return GPT_E_BOUNDS;
    }
    return dev->ops->read_sectors(dev->ctx, rel_lba, count, buf);
}

int blk_dev_write(struct blk_dev *dev,
                  uint64_t rel_lba,
                  uint64_t count,
                  const void *buf)
{
    if (!dev || dev->kind == BLK_DEV_NONE || !dev->ops || !buf)
        return GPT_E_ARG;
    if (!dev->writable)
        return GPT_E_PROTECTED;
    if (dev->kind == BLK_DEV_MSDC0_PART && gpt_is_protected_name(dev->part.part.name))
        return GPT_E_PROTECTED;
    if (!dev->ops->write_sectors)
        return GPT_E_ARG;
    if (dev->sector_count == 0u ||
        rel_lba >= dev->sector_count ||
        count > dev->sector_count - rel_lba) {
        return GPT_E_BOUNDS;
    }
    return dev->ops->write_sectors(dev->ctx, rel_lba, count, buf);
}
