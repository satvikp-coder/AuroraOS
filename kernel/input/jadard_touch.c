/*
 * kernel/input/jadard_touch.c - Jadard MT touch controller report parser and input_core feeder.
 */
#include <jadard_touch.h>

struct jadard_slot {
    uint8_t id;
    uint8_t down;
    uint16_t x;
    uint16_t y;
};

int jadard_touch_init(struct jadard_touch_dev *dev, struct input_state *in,
                      uint32_t width, uint32_t height)
{
    if (!dev || !in || width == 0 || height == 0 ||
        width > 0x7fffffffu || height > 0x7fffffffu) {
        return -1;
    }

    dev->width = width;
    dev->height = height;
    dev->max_fingers = JADARD_MAX_FINGERS;
    dev->active_slots = 0;
    dev->input = in;
    dev->bus_ops = NULL;
    dev->bus_ctx = NULL;
    dev->packets_ok = 0;
    dev->packets_bad_csum = 0;
    dev->packets_ignored = 0;
    dev->bus_errors = 0;

    if (input_set_axis(in, ABS_X, 0, (int32_t)width) != 0) return -1;
    if (input_set_axis(in, ABS_Y, 0, (int32_t)height) != 0) return -1;
    return 0;
}

int jadard_touch_bind_bus(struct jadard_touch_dev *dev,
                          const struct jadard_bus_ops *ops, void *ctx)
{
    if (!dev || !ops || !ops->read_packet) {
        return -1;
    }
    dev->bus_ops = ops;
    dev->bus_ctx = ctx;
    return 0;
}

int jadard_touch_reset(struct jadard_touch_dev *dev)
{
    if (!dev || !dev->bus_ops || !dev->bus_ops->reset_gpio) {
        if (dev) dev->bus_errors++;
        return -1;
    }
    if (dev->bus_ops->reset_gpio(dev->bus_ctx) != 0) {
        dev->bus_errors++;
        return -1;
    }
    return 0;
}

int jadard_touch_poll_bus(struct jadard_touch_dev *dev)
{
    if (!dev || !dev->input) {
        if (dev) dev->bus_errors++;
        return -1;
    }
    if (!dev->bus_ops || !dev->bus_ops->read_packet) {
        dev->bus_errors++;
        return -1;
    }

    uint8_t pkt[JADARD_PKT_LEN];
    size_t out_len = 0;
    if (dev->bus_ops->read_packet(dev->bus_ctx, pkt, sizeof pkt, &out_len) != 0) {
        dev->bus_errors++;
        return -1;
    }
    if (dev->bus_ops->irq_ack) {
        if (dev->bus_ops->irq_ack(dev->bus_ctx) != 0) {
            dev->bus_errors++;
            return -1;
        }
    }
    return jadard_touch_feed_report(dev, pkt, out_len);
}

int jadard_touch_feed_report(struct jadard_touch_dev *dev, const uint8_t *pkt, size_t len)
{
    if (!dev || !dev->input || !pkt) {
        if (dev) dev->packets_ignored++;
        return -1;
    }

    if (len != JADARD_PKT_LEN) {
        dev->packets_ignored++;
        return -1;
    }

    if (pkt[0] != JADARD_PKT_MAGIC ||
        pkt[1] != JADARD_PKT_VERSION ||
        pkt[2] != (uint8_t)dev->max_fingers) {
        dev->packets_ignored++;
        return -1;
    }

    uint8_t csum = 0;
    for (size_t i = 0; i < JADARD_PKT_LEN - 1u; i++) {
        csum ^= pkt[i];
    }
    if (csum != pkt[JADARD_PKT_LEN - 1u]) {
        dev->packets_bad_csum++;
        return -1;
    }

    struct jadard_slot slots[JADARD_MAX_FINGERS];
    uint32_t seen_mask = 0;

    for (uint32_t i = 0; i < JADARD_MAX_FINGERS; i++) {
        const uint8_t *s = pkt + JADARD_HDR_LEN + i * JADARD_SLOT_LEN;
        uint8_t flags = s[0];
        if ((flags & 0x70u) != 0) {
            dev->packets_ignored++;
            return -1;
        }
        uint8_t id = flags & 0x0Fu;
        if (id >= dev->max_fingers || (seen_mask & (1u << id)) != 0) {
            dev->packets_ignored++;
            return -1;
        }
        seen_mask |= (1u << id);

        uint8_t down = (flags & 0x80u) ? 1u : 0u;
        uint16_t x = (uint16_t)s[1] | ((uint16_t)s[2] << 8);
        uint16_t y = (uint16_t)s[3] | ((uint16_t)s[4] << 8);

        if (down && ((uint32_t)x >= dev->width || (uint32_t)y >= dev->height)) {
            dev->packets_ignored++;
            return -1;
        }

        slots[i].id = id;
        slots[i].down = down;
        slots[i].x = x;
        slots[i].y = y;
    }

    for (uint32_t i = 0; i < JADARD_MAX_FINGERS; i++) {
        uint32_t bit = 1u << slots[i].id;
        int was_down = (dev->active_slots & bit) != 0;

        if (slots[i].down) {
            dev->active_slots |= bit;
            input_feed(dev->input, EV_ABS, ABS_MT_SLOT, (int32_t)slots[i].id);
            input_feed(dev->input, EV_ABS, ABS_MT_TRACKING_ID, (int32_t)slots[i].id);
            input_feed(dev->input, EV_ABS, ABS_MT_POSITION_X, (int32_t)slots[i].x);
            input_feed(dev->input, EV_ABS, ABS_MT_POSITION_Y, (int32_t)slots[i].y);
        } else if (was_down) {
            dev->active_slots &= ~bit;
            input_feed(dev->input, EV_ABS, ABS_MT_SLOT, (int32_t)slots[i].id);
            input_feed(dev->input, EV_ABS, ABS_MT_TRACKING_ID, -1);
        }
    }

    input_feed(dev->input, EV_KEY, BTN_TOUCH, dev->active_slots ? 1 : 0);
    input_feed(dev->input, EV_SYN, SYN_REPORT, 0);
    dev->packets_ok++;
    return 0;
}
