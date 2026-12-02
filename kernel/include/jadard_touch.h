/*
 * kernel/include/jadard_touch.h - Jadard JD9365DA / MT touch controller interface.
 *
 * Pure protocol parser and input_core feeder (no hardware/I2C MMIO dependencies,
 * host-tested under ASan/UBSan).
 *
 * Fixed-format I2C/SPI touch frame (JADARD_PKT_LEN = 30 bytes):
 *   Header (4 bytes):
 *     [0] = JADARD_PKT_MAGIC (0x5A)
 *     [1] = JADARD_PKT_VERSION (0x01)
 *     [2] = JADARD_MAX_FINGERS (5)
 *     [3] = sequence counter (any byte)
 *   Slots (JADARD_MAX_FINGERS * 5 bytes = 25 bytes):
 *     [0] = flags: bit 7 (0x80) = touch_down, bits 6:4 = 0, bits 3:0 = slot id (0..4)
 *     [1..2] = x coordinate (little-endian uint16, 0..width-1)
 *     [3..4] = y coordinate (little-endian uint16, 0..height-1)
 *   Checksum (1 byte):
 *     [29] = XOR of bytes [0..28]
 */
#ifndef AURORA_JADARD_TOUCH_H
#define AURORA_JADARD_TOUCH_H

#include <stddef.h>
#include <stdint.h>
#include <input.h>

#define JADARD_DEFAULT_WIDTH  720u
#define JADARD_DEFAULT_HEIGHT 1600u
#define JADARD_MAX_FINGERS    5u

#define JADARD_PKT_MAGIC      0x5Au
#define JADARD_PKT_VERSION    0x01u
#define JADARD_HDR_LEN        4u
#define JADARD_SLOT_LEN       5u
#define JADARD_CSUM_LEN       1u
#define JADARD_PKT_LEN        (JADARD_HDR_LEN + JADARD_MAX_FINGERS * JADARD_SLOT_LEN + JADARD_CSUM_LEN)

struct jadard_touch_dev {
    uint32_t width;
    uint32_t height;
    uint32_t max_fingers;
    uint32_t active_slots;
    struct input_state *input;
    uint64_t packets_ok;
    uint64_t packets_bad_csum;
    uint64_t packets_ignored;
};

/* Initialize touch device state and register ABS_X/ABS_Y axis ranges on `in`.
 * Returns 0 on success, -1 on invalid arguments. */
int jadard_touch_init(struct jadard_touch_dev *dev, struct input_state *in,
                      uint32_t width, uint32_t height);

/* Validate and parse one fixed-format Jadard touch report and feed EV_ABS/EV_KEY/EV_SYN
 * events into `dev->input`. Rejects malformed, truncated, out-of-range, or bad-checksum
 * packets without mutating `dev->input`. Returns 0 on success, -1 if rejected. */
int jadard_touch_feed_report(struct jadard_touch_dev *dev, const uint8_t *pkt, size_t len);

#endif
