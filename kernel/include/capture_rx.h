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
    *rx = (struct capture_rx){sessions, handle, queue, page};
    return CAP_OK;
}

/* Poll at most one completion. Missing authorization never consumes a queue
 * entry or writes samples. VQ_EEMPTY is returned via ready=0 and CAP_OK. */
static inline int capture_rx_poll(struct capture_rx *rx, struct cap_owner owner,
                                  struct cap_handle handle, int16_t *samples, size_t count,
                                  uint16_t *head, int *ready)
{
    if (!ready) return CAP_E_ARG;
    *ready = 0;
    if (!rx || !rx->queue || !samples || !head || count < RX_PERIOD / 2u) return CAP_E_ARG;
    if (rx->handle.slot != handle.slot || rx->handle.serial != handle.serial) return CAP_E_OWNER;
    struct cap_session *session = cap_table_session(rx->sessions, handle);
    if (!session || !cap_owner_matches(session, owner)) return CAP_E_OWNER;
    if (session->state != CAP_RUNNING || !(session->caps & AUDIO_CAP_RECORD)) return CAP_E_CAP;
    uint16_t id;
    uint32_t used;
    int rc = vq_complete(rx->queue, &id, &used);
    if (rc == VQ_EEMPTY) return CAP_OK;
    if (rc != VQ_OK || (id & 1u) || id / 2u >= RX_SLOTS) return CAP_E_STATE;
    const uint8_t *src = rx->page + (id / 2u) * RX_SLOT_BYTES + RX_DATA_OFF;
    if (vsnd_copy_rx_s16_period(src, RX_PERIOD + VSND_PSTATUS_SIZE, used, samples, count) != VSND_OK)
        return CAP_E_STATE;
    *head = id;
    *ready = 1;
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
