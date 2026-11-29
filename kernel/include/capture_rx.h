#ifndef AURORA_CAPTURE_RX_H
#define AURORA_CAPTURE_RX_H

#include <capture_lifecycle.h>
#include <virtqueue.h>

#define RX_PERIOD 640u
#define RX_DATA_OFF 16u
#define RX_SLOTS 4u
#define RX_SLOT_BYTES (RX_DATA_OFF + RX_PERIOD + VSND_PSTATUS_SIZE)

/* A single hardware RX queue and kernel DMA page are reserved for one opening.
 * Callers serialize access. Only the driver releases this binding after device
 * stop/release and drainage, or after a confirmed reset. */
struct capture_rx {
    struct cap_table *sessions;
    struct cap_handle handle;
    struct vq *queue;
    uint8_t *page;
    int16_t staged[RX_PERIOD / 2u];
    uint16_t staged_head;
    uint8_t staged_ready;
};

static inline int capture_rx_claim(struct capture_rx *rx, struct cap_table *sessions,
                                   struct cap_owner owner, struct cap_handle handle,
                                   struct vq *queue, uint8_t *page, size_t page_bytes)
{
    if (!rx || !queue || !page || page_bytes < RX_SLOTS * RX_SLOT_BYTES ||
        queue->qn < 2u * RX_SLOTS || queue->broken || queue->outstanding) return CAP_E_STATE;
    if (rx->queue) return CAP_E_FULL;
    struct cap_session *session = cap_table_session(sessions, handle);
    if (!session || !cap_owner_matches(session, owner)) return CAP_E_OWNER;
    if (session->state != CAP_PREPARED || session->buffer_count != RX_SLOTS) return CAP_E_STATE;
    *rx = (struct capture_rx){.sessions = sessions, .handle = handle, .queue = queue, .page = page};
    return CAP_OK;
}

static inline int capture_rx_authorized(struct capture_rx *rx, struct cap_owner owner,
                                         struct cap_handle handle)
{
    if (!rx || !rx->queue) return CAP_E_ARG;
    if (rx->handle.slot != handle.slot || rx->handle.serial != handle.serial) return CAP_E_OWNER;
    struct cap_session *session = cap_table_session(rx->sessions, handle);
    if (!session || !cap_owner_matches(session, owner)) return CAP_E_OWNER;
    if (session->state != CAP_RUNNING || !(session->caps & AUDIO_CAP_RECORD)) return CAP_E_CAP;
    return CAP_OK;
}

static inline void capture_rx_clear_staged(struct capture_rx *rx)
{
    for (unsigned i = 0; i < RX_PERIOD / 2u; i++) rx->staged[i] = 0;
    rx->staged_ready = 0;
}

/* Keep one completed period in kernel memory until its owner consumes it.
 * A second poll with data pending never advances the device ring. */
static inline int capture_rx_stage(struct capture_rx *rx, struct cap_owner owner, struct cap_handle handle)
{
    int access = capture_rx_authorized(rx, owner, handle);
    if (access != CAP_OK || rx->staged_ready) return access;
    uint16_t id;
    uint32_t used;
    int rc = vq_complete(rx->queue, &id, &used);
    if (rc == VQ_EEMPTY) return CAP_OK;
    if (rc != VQ_OK || (id & 1u) || id / 2u >= RX_SLOTS) return CAP_E_STATE;
    const uint8_t *src = rx->page + (id / 2u) * RX_SLOT_BYTES + RX_DATA_OFF;
    if (vsnd_copy_rx_s16_period(src, RX_PERIOD + VSND_PSTATUS_SIZE, used, rx->staged, RX_PERIOD / 2u) != VSND_OK)
        return CAP_E_STATE;
    struct cap_session *session = cap_table_session(rx->sessions, handle);
    rc = cap_record_bytes(session, owner, RX_PERIOD);
    if (rc != CAP_OK) {
        capture_rx_clear_staged(rx);
        return rc;
    }
    rx->staged_head = id;
    rx->staged_ready = 1;
    return CAP_OK;
}

static inline int capture_rx_take(struct capture_rx *rx, struct cap_owner owner,
                                  struct cap_handle handle, int16_t *samples, size_t count,
                                  uint16_t *head)
{
    int access = capture_rx_authorized(rx, owner, handle);
    if (access != CAP_OK) return access;
    if (!samples || !head || count < RX_PERIOD / 2u) return CAP_E_ARG;
    if (!rx->staged_ready) return CAP_E_STATE;
    for (unsigned i = 0; i < RX_PERIOD / 2u; i++) samples[i] = rx->staged[i];
    *head = rx->staged_head;
    capture_rx_clear_staged(rx);
    return CAP_OK;
}

/* Called on the serialized kernel path. Clear the period only after the full
 * fixed-size copy succeeds; DMA addresses never enter the caller's mapping. */
static inline int capture_rx_copyout(struct capture_rx *rx, struct cap_owner owner,
                                     struct cap_handle handle, uint64_t dst,
                                     int (*copy)(uint64_t, const void *, size_t))
{
    if (!copy) return CAP_E_ARG;
    if (!rx || !rx->queue) return CAP_E_UNAVAILABLE;
    int access = capture_rx_authorized(rx, owner, handle);
    if (access != CAP_OK) return access;
    if (!rx->staged_ready) return CAP_E_EMPTY;
    if (copy(dst, rx->staged, sizeof(rx->staged)) != 0) return CAP_E_COPY;
    capture_rx_clear_staged(rx);
    return CAP_OK;
}

/* Driver-only cleanup for a revoked or retired handle. Consume at most one
 * returned descriptor. No PCM is read or copied. The binding remains owned by
 * the driver until STOP/RELEASE or a confirmed reset. */
static inline int capture_rx_discard(struct capture_rx *rx)
{
    if (!rx || !rx->queue || !rx->page) return CAP_E_ARG;
    struct cap_session *session = cap_table_session(rx->sessions, rx->handle);
    if (session && session->state != CAP_REVOKED) return CAP_E_STATE;
    if (rx->staged_ready) capture_rx_clear_staged(rx);
    struct vq *queue = rx->queue;
    if (queue->broken) return CAP_E_STATE;
    uint16_t id;
    uint32_t used;
    int rc = vq_complete(queue, &id, &used);
    if (rc == VQ_EEMPTY) return CAP_OK;
    if (rc != VQ_OK || (id & 1u) || id / 2u >= RX_SLOTS ||
        used != RX_PERIOD + VSND_PSTATUS_SIZE) {
        queue->broken = 1;
        return CAP_E_STATE;
    }
    const uint8_t *status = rx->page + (id / 2u) * RX_SLOT_BYTES + RX_DATA_OFF + RX_PERIOD;
    if (vsnd_dec_pcm_status(status, VSND_PSTATUS_SIZE, NULL) != VSND_OK) {
        queue->broken = 1;
        return CAP_E_STATE;
    }
    return CAP_OK;
}
#endif
