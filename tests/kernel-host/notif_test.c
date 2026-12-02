/*
 * tests/kernel-host/notif_test.c - Host tests for Notification / Held-items Queue.
 */
#include <notif.h>
#include <stdio.h>
#include <string.h>

static int passed, failed;
#define CHECK(name, cond) do { \
    if (cond) { passed++; } \
    else { failed++; printf("  FAIL: %s (line %d)\n", name, __LINE__); } \
} while (0)

int main(void)
{
    struct notif_queue q;
    notif_queue_init(&q);
    CHECK("init starts empty", notif_count(&q) == 0u);
    CHECK("NULL/empty title rejected",
          notif_post(NULL, 1, NOTIF_PRIO_NORMAL, 100, "S", "T", "B") < 0 &&
          notif_post(&q, 1, NOTIF_PRIO_NORMAL, 100, "S", "", "B") < 0 &&
          notif_post(&q, 1, NOTIF_PRIO_NORMAL, 100, "S", "\x01\x7f", "B") < 0);

    int32_t id1 = notif_post(&q, 601, NOTIF_PRIO_URGENT, 1000, "Timer", "Timer done\n", "5 min finished");
    int32_t id2 = notif_post(&q, 602, NOTIF_PRIO_NORMAL, 2000, "Notes", "Saved note", "Shopping list");
    CHECK("two notifications posted with monotonic IDs", id1 > 0 && id2 > id1 && notif_count(&q) == 2u);

    struct notif_item it;
    CHECK("newest-first order returns id2 first",
          notif_get(&q, 0, &it) == 0 && it.id == (uint32_t)id2 &&
          strcmp(it.source, "Notes") == 0 && strcmp(it.title, "Saved note") == 0);
    CHECK("ASCII sanitization strips control newline from title",
          notif_get(&q, 1, &it) == 0 && it.id == (uint32_t)id1 &&
          strcmp(it.title, "Timer done") == 0 && it.priority == NOTIF_PRIO_URGENT);

    /* Fill to capacity and verify urgent item survives eviction of older normal item */
    for (uint32_t i = 0; i < NOTIF_MAX_ITEMS; i++) {
        (void)notif_post(&q, 603, NOTIF_PRIO_NORMAL, 3000 + i, "Files", "Sync", "OK");
    }
    CHECK("queue caps at NOTIF_MAX_ITEMS and records evictions",
          notif_count(&q) == NOTIF_MAX_ITEMS && q.evicted_count == 2u);
    int urgent_kept = 0;
    for (uint32_t i = 0; i < notif_count(&q); i++) {
        if (notif_get(&q, i, &it) == 0 && it.id == (uint32_t)id1) urgent_kept = 1;
    }
    CHECK("urgent item preserved over older normal items during eviction", urgent_kept);

    CHECK("dismiss removes urgent item",
          notif_dismiss(&q, (uint32_t)id1) == 0 && notif_count(&q) == NOTIF_MAX_ITEMS - 1u);
    CHECK("dismiss unknown id fails cleanly", notif_dismiss(&q, 999999u) < 0);

    notif_clear_all(&q);
    CHECK("clear_all empties queue", notif_count(&q) == 0u && notif_get(&q, 0, &it) < 0);

    printf("notif_test: %d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
