/*
 * kernel/include/notif.h - Pure-logic Notification / Held-items Queue for
 * Aurora Glass (Section 9 OS roadmap).
 *
 * Pure freestanding C, no libc, no heap allocation.
 * All text fields are sanitized to printable ASCII (0x20..0x7E) to uphold
 * AuroraOS's ASCII-only compositor policy.
 */
#ifndef AURORA_NOTIF_H
#define AURORA_NOTIF_H

#include <stddef.h>
#include <stdint.h>

#define NOTIF_MAX_ITEMS  16u
#define NOTIF_SRC_LEN    24u
#define NOTIF_TITLE_LEN  48u
#define NOTIF_BODY_LEN   96u

enum notif_priority {
    NOTIF_PRIO_LOW    = 0,
    NOTIF_PRIO_NORMAL = 1,
    NOTIF_PRIO_URGENT = 2
};

struct notif_item {
    uint32_t id;
    uint32_t principal_id;
    uint64_t ts_ms;
    uint8_t  priority;
    uint8_t  active;
    char     source[NOTIF_SRC_LEN];
    char     title[NOTIF_TITLE_LEN];
    char     body[NOTIF_BODY_LEN];
};

struct notif_queue {
    struct notif_item items[NOTIF_MAX_ITEMS];
    uint32_t count;
    uint32_t next_id;
    uint32_t evicted_count;
};

void notif_queue_init(struct notif_queue *q);
int32_t notif_post(struct notif_queue *q, uint32_t principal_id,
                   enum notif_priority prio, uint64_t ts_ms,
                   const char *source, const char *title, const char *body);
int notif_dismiss(struct notif_queue *q, uint32_t id);
void notif_clear_all(struct notif_queue *q);
uint32_t notif_count(const struct notif_queue *q);
int notif_get(const struct notif_queue *q, uint32_t idx_newest_first,
              struct notif_item *out);

#endif /* AURORA_NOTIF_H */
