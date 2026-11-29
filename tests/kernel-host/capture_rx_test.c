/* Host-only RX queue and DMA page. Completion data is supplied by this test. */
#include <stdio.h>
#include <capture_rx.h>

#define CHECK(test) do { if (!(test)) { fprintf(stderr, "failed at line %d\n", __LINE__); return 1; } } while (0)

int main(void)
{
    struct cap_table sessions = {0};
    struct cap_owner owner = {501, 8}, other = {501, 9};
    struct cap_handle handle, second;
    struct capture_rx rx = {0};
    struct vq queue;
    uint16_t avail[10] = {0};
    _Alignas(uint32_t) uint16_t used[34] = {0};
    uint8_t page[RX_SLOT_BYTES * RX_SLOTS] = {0};
    CHECK(vq_init(&queue, 8, avail, used, NULL) == VQ_OK);
    CHECK(cap_table_open(&sessions, owner, AUDIO_CAP_RECORD, 0, &handle) == CAP_OK);
    CHECK(cap_table_open(&sessions, other, AUDIO_CAP_RECORD, 0, &second) == CAP_OK);
    struct cap_session *session = cap_table_session(&sessions, handle);
    CHECK(cap_prepare(session, owner, RX_SLOTS) == CAP_OK);
    CHECK(cap_prepare(cap_table_session(&sessions, second), other, RX_SLOTS) == CAP_OK);
    CHECK(capture_rx_claim(&rx, &sessions, other, handle, &queue, page, sizeof(page)) == CAP_E_OWNER);
    CHECK(capture_rx_claim(&rx, &sessions, owner, handle, &queue, page, sizeof(page)-1) == CAP_E_STATE);
    CHECK(capture_rx_claim(&rx, &sessions, owner, handle, &queue, page, sizeof(page)) == CAP_OK);
    CHECK(capture_rx_claim(&rx, &sessions, other, second, &queue, page, sizeof(page)) == CAP_E_FULL);

    int16_t samples[RX_PERIOD / 2] = {123};
    uint16_t head = 99;
    CHECK(capture_rx_stage(&rx, owner, handle) == CAP_E_CAP);
    CHECK(cap_start(session, owner) == CAP_OK);
    CHECK(capture_rx_stage(&rx, owner, handle) == CAP_OK && !rx.staged_ready);
    CHECK(vq_submit(&queue, 2, RX_PERIOD + VSND_PSTATUS_SIZE) == VQ_OK);
    uint8_t *period = page + RX_SLOT_BYTES + RX_DATA_OFF;
    period[0] = 0x34;
    period[1] = 0x12;
    vsnd_put_le32(period + RX_PERIOD, VIRTIO_SND_S_OK);
    used[2] = 2;
    used[4] = RX_PERIOD + VSND_PSTATUS_SIZE;
    used[1] = 1;
    CHECK(capture_rx_stage(&rx, other, handle) == CAP_E_OWNER);
    CHECK(capture_rx_stage(&rx, other, second) == CAP_E_OWNER);
    CHECK(queue.outstanding == 1 && head == 99 && samples[0] == 123);
    CHECK(capture_rx_stage(&rx, owner, handle) == CAP_OK && rx.staged_ready);
    period[0] = 0x55; /* DMA changes after staging cannot alter the saved period. */
    CHECK(capture_rx_take(&rx, other, handle, samples, RX_PERIOD / 2, &head) == CAP_E_OWNER);
    CHECK(capture_rx_take(&rx, owner, handle, samples, 1, &head) == CAP_E_ARG);
    CHECK(head == 99 && samples[0] == 123 && rx.staged_ready);
    CHECK(vq_submit(&queue, 2, RX_PERIOD + VSND_PSTATUS_SIZE) == VQ_OK);
    used[6] = 2;
    used[8] = RX_PERIOD + VSND_PSTATUS_SIZE;
    used[1] = 2;
    CHECK(capture_rx_stage(&rx, owner, handle) == CAP_OK && queue.outstanding == 1 &&
          session->bytes_captured == RX_PERIOD);
    CHECK(capture_rx_take(&rx, owner, handle, samples, RX_PERIOD / 2, &head) == CAP_OK);
    CHECK(!rx.staged_ready && rx.staged[0] == 0 && head == 2 && samples[0] == 0x1234);
    CHECK(capture_rx_take(&rx, owner, handle, samples, RX_PERIOD / 2, &head) == CAP_E_STATE);
    CHECK(capture_rx_stage(&rx, owner, handle) == CAP_OK && rx.staged_ready);
    CHECK(vq_submit(&queue, 2, RX_PERIOD + VSND_PSTATUS_SIZE) == VQ_OK);
    CHECK(capture_rx_discard(&rx) == CAP_E_STATE && queue.outstanding == 1);
    CHECK(cap_revoke(session) == CAP_OK);
    samples[0] = 456;
    CHECK(capture_rx_take(&rx, owner, handle, samples, RX_PERIOD / 2, &head) == CAP_E_CAP);
    CHECK(cap_release(session, owner) == CAP_OK);
    struct cap_handle reopened;
    CHECK(cap_table_open(&sessions, owner, AUDIO_CAP_RECORD, 0, &reopened) == CAP_OK);
    CHECK(reopened.serial != handle.serial && reopened.slot == handle.slot);
    CHECK(capture_rx_take(&rx, owner, reopened, samples, RX_PERIOD / 2, &head) == CAP_E_OWNER);
    CHECK(capture_rx_take(&rx, owner, handle, samples, RX_PERIOD / 2, &head) == CAP_E_OWNER);
    CHECK(samples[0] == 456 && queue.outstanding == 1);
    CHECK(capture_rx_discard(&rx) == CAP_OK && queue.outstanding == 1);
    CHECK(!rx.staged_ready && rx.staged[0] == 0);
    used[10] = 2;
    used[12] = RX_PERIOD + VSND_PSTATUS_SIZE;
    used[1] = 3;
    CHECK(capture_rx_discard(&rx) == CAP_OK && !queue.outstanding && !queue.broken);
    CHECK(vq_submit(&queue, 2, RX_PERIOD + VSND_PSTATUS_SIZE) == VQ_OK);
    used[14] = 2;
    used[16] = RX_PERIOD; /* short completion */
    used[1] = 4;
    CHECK(capture_rx_discard(&rx) == CAP_E_STATE && queue.broken);
    CHECK(capture_rx_discard(&rx) == CAP_E_STATE && samples[0] == 456);
    puts("capture_rx_test: passed");
    return 0;
}
