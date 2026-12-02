/*
 * kernel/ui/notif.c - Pure-logic Notification / Held-items Queue.
 */
#include <notif.h>

static void copy_ascii(char *dst, size_t cap, const char *src)
{
    if (!dst || cap == 0) return;
    size_t n = 0;
    if (src) {
        for (size_t i = 0; src[i] != '\0' && n + 1 < cap; i++) {
            uint8_t ch = (uint8_t)src[i];
            if (ch >= 0x20u && ch <= 0x7Eu) {
                dst[n++] = (char)ch;
            }
        }
    }
    dst[n] = '\0';
}

void notif_queue_init(struct notif_queue *q)
{
    if (!q) return;
    uint8_t *p = (uint8_t *)q;
    for (size_t i = 0; i < sizeof(*q); i++) p[i] = 0;
    q->next_id = 1u;
}

int32_t notif_post(struct notif_queue *q, uint32_t principal_id,
                   enum notif_priority prio, uint64_t ts_ms,
                   const char *source, const char *title, const char *body)
{
    if (!q || !title || !title[0]) return -1;
    if (prio > NOTIF_PRIO_URGENT) prio = NOTIF_PRIO_NORMAL;

    if (q->count >= NOTIF_MAX_ITEMS) {
        /* Evict oldest non-urgent item first; if all urgent, evict index 0 (oldest). */
        uint32_t evict_idx = 0u;
        for (uint32_t i = 0; i < q->count; i++) {
            if (q->items[i].priority < NOTIF_PRIO_URGENT) {
                evict_idx = i;
                break;
            }
        }
        for (uint32_t i = evict_idx; i + 1u < q->count; i++) {
            q->items[i] = q->items[i + 1u];
        }
        q->count--;
        q->evicted_count++;
    }

    uint32_t id = q->next_id++;
    if (q->next_id == 0u) q->next_id = 1u;

    struct notif_item *it = &q->items[q->count++];
    it->id = id;
    it->principal_id = principal_id;
    it->ts_ms = ts_ms;
    it->priority = (uint8_t)prio;
    it->active = 1u;
    copy_ascii(it->source, sizeof(it->source), source ? source : "System");
    copy_ascii(it->title, sizeof(it->title), title);
    copy_ascii(it->body, sizeof(it->body), body ? body : "");
    if (!it->title[0]) {
        /* Title contained only non-ASCII/control characters: refuse empty title. */
        q->count--;
        return -1;
    }
    return (int32_t)id;
}

int notif_dismiss(struct notif_queue *q, uint32_t id)
{
    if (!q || id == 0u) return -1;
    for (uint32_t i = 0; i < q->count; i++) {
        if (q->items[i].id == id) {
            for (uint32_t j = i; j + 1u < q->count; j++) {
                q->items[j] = q->items[j + 1u];
            }
            q->count--;
            q->items[q->count].active = 0u;
            return 0;
        }
    }
    return -1;
}

void notif_clear_all(struct notif_queue *q)
{
    if (!q) return;
    for (uint32_t i = 0; i < NOTIF_MAX_ITEMS; i++) {
        q->items[i].active = 0u;
    }
    q->count = 0u;
}

uint32_t notif_count(const struct notif_queue *q)
{
    return q ? q->count : 0u;
}

int notif_get(const struct notif_queue *q, uint32_t idx_newest_first,
              struct notif_item *out)
{
    if (!q || !out || idx_newest_first >= q->count) return -1;
    uint32_t pos = q->count - 1u - idx_newest_first;
    *out = q->items[pos];
    return 0;
}
