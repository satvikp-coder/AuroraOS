#include <audiosys.h>
#include <proc.h>
#include <vsnd.h>
#include <stdio.h>
#include <string.h>
#include <capture_rx.h>

static struct capture_rx read_rx;
static uint8_t received[AUDIO_READ_BYTES + 1];
static int read_granted;

static int open_calls, prepare_calls, write_ok, copy_ok, release_calls;
static int open_result, record_right, approval, requests, starts;
int vsnd_can_record(uint32_t principal) { return principal == 602 && record_right; }
int audio_mic_request(struct proc *p) { requests++; return p->pid == 3 && p->gen == 1 ? AE_OK : AE_EPERM; }
int audio_mic_consume(struct proc *p) { (void)p; int rc = approval; approval = AE_EPERM; return rc; }

int user_writable(uint64_t va, size_t n) { return va == 8 && n == sizeof(struct cap_handle) && write_ok; }
int copy_to_user(uint64_t va, const void *src, size_t n)
{
    if (va == 16 && n == AUDIO_READ_BYTES && copy_ok) {
        memcpy(received, src, n);
        return AE_OK;
    }
    (void)src;
    return user_writable(va, n) && copy_ok ? AE_OK : AE_EFAULT;
}
int copy_from_user(void *dst, uint64_t va, size_t n) { (void)dst; (void)va; (void)n; return AE_EFAULT; }
int vsnd_present(void) { return 1; }
int vsnd_play_tts(uint32_t stream, const char *text, size_t n) { (void)stream; (void)text; (void)n; return SND_OK; }
int vsnd_revoke_audio(uint32_t principal) { (void)principal; return 0; }
int vsnd_capture_open(struct cap_owner owner, uint32_t stream, struct cap_handle *handle)
{
    (void)owner; (void)stream; (void)handle;
    open_calls++;
    return open_result;
}
int vsnd_capture_prepare(struct cap_handle h, struct cap_owner owner, uint32_t count)
{
    (void)h; (void)owner; (void)count;
    prepare_calls++;
    return CAP_OK;
}
int vsnd_capture_start(struct cap_handle h, struct cap_owner owner) { (void)h; (void)owner; starts++; return CAP_OK; }
int vsnd_capture_stop(struct cap_handle h, struct cap_owner owner) { (void)h; (void)owner; return CAP_E_STATE; }
int vsnd_capture_read(struct cap_handle h, struct cap_owner owner, uint64_t dst)
{
    if (!read_granted) return CAP_E_CAP;
    return capture_rx_copyout(&read_rx, owner, h, dst, copy_to_user);
}
int vsnd_capture_release(struct cap_handle h, struct cap_owner owner)
{
    (void)h; (void)owner;
    release_calls++;
    return CAP_OK;
}

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "failed at line %d\n", __LINE__); return 1; } } while (0)

int main(void)
{
    static struct proc p;
    p.principal = 602;
    p.gen = 1;
    CHECK(audio_syscall(&p, AUDIO_OP_CAP_OPEN, 0, 8, 0) == AE_EFAULT && open_calls == 0);
    write_ok = 1;
    CHECK(audio_syscall(&p, AUDIO_OP_CAP_OPEN, UINT64_C(1) << 32, 8, 0) == AE_EINVAL && open_calls == 0);
    CHECK(audio_syscall(&p, AUDIO_OP_CAP_OPEN, 0, 8, 0) == AE_EFAULT && release_calls == 1);
    copy_ok = 1;
    CHECK(audio_syscall(&p, AUDIO_OP_CAP_OPEN, 0, 8, 0) == AE_OK);
    open_result = CAP_E_CAP;
    CHECK(audio_syscall(&p, AUDIO_OP_CAP_OPEN, 0, 8, 0) == AE_EPERM);
    open_result = CAP_E_FULL;
    CHECK(audio_syscall(&p, AUDIO_OP_CAP_OPEN, 0, 8, 0) == AE_EAGAIN);
    CHECK(audio_syscall(&p, AUDIO_OP_CAP_PREPARE, 0, 1, UINT64_C(1) << 32) == AE_EINVAL && prepare_calls == 0);
    CHECK(audio_syscall(&p, AUDIO_OP_CAP_START, 0, 1, 0) == AE_EPERM);
    CHECK(audio_syscall(&p, AUDIO_OP_CAP_STOP, 0, 1, 0) == AE_EINVAL);
    CHECK(audio_syscall(&p, AUDIO_OP_PLAY_TTS, UINT64_C(1) << 32, 8, 1) == AE_EINVAL);
    p.pid = 3;
    CHECK(audio_syscall(&p, AUDIO_OP_MIC_REQUEST, 0, 0, 0) == AE_EPERM && requests == 0);
    record_right = 1;
    CHECK(audio_syscall(&p, AUDIO_OP_MIC_REQUEST, 0, 0, 0) == AE_OK && requests == 1);
    approval = AE_EAGAIN;
    CHECK(audio_syscall(&p, AUDIO_OP_CAP_START, 0, 1, 0) == AE_EAGAIN && !starts);
    CHECK(audio_syscall(&p, AUDIO_OP_CAP_START, 0, 1, 0) == AE_EPERM && !starts);
    approval = AE_OK;
    CHECK(audio_syscall(&p, AUDIO_OP_CAP_START, 0, 1, 0) == AE_OK && starts == 1);
    CHECK(audio_syscall(&p, AUDIO_OP_CAP_START, 0, 1, 0) == AE_EPERM && starts == 1);
    /* Exercise the real queue -> staged period -> syscall copy boundary. */
    p.pid = 5;
    struct cap_owner owner = {p.principal, p.gen};
    struct cap_handle h;
    struct cap_table sessions = {0};
    struct vq queue;
    uint16_t avail[10] = {0};
    _Alignas(uint32_t) uint16_t used[34] = {0};
    uint8_t dma[RX_SLOT_BYTES * RX_SLOTS] = {0};
    CHECK(audio_syscall(&p, AUDIO_OP_CAP_READ, 0, 1, 16) == AE_EPERM);
    read_granted = 1;
    CHECK(audio_syscall(&p, AUDIO_OP_CAP_READ, 0, 1, 16) == AE_ENOSYS);
    CHECK(vq_init(&queue, 8, avail, used, NULL) == VQ_OK);
    CHECK(cap_table_open(&sessions, owner, AUDIO_CAP_RECORD, 0, &h) == CAP_OK);
    struct cap_session *session = cap_table_session(&sessions, h);
    CHECK(cap_prepare(session, owner, RX_SLOTS) == CAP_OK);
    CHECK(capture_rx_claim(&read_rx, &sessions, owner, h, &queue, dma, sizeof(dma)) == CAP_OK);
    CHECK(cap_start(session, owner) == CAP_OK);
    CHECK(audio_syscall(&p, AUDIO_OP_CAP_READ, h.slot, h.serial, 16) == AE_EAGAIN);
    uint8_t *period = dma + RX_DATA_OFF;
    for (unsigned i = 0; i < RX_PERIOD; i++) period[i] = (uint8_t)i;
    vsnd_put_le32(period + RX_PERIOD, VIRTIO_SND_S_OK);
    CHECK(vq_submit(&queue, 0, RX_PERIOD + VSND_PSTATUS_SIZE) == VQ_OK);
    used[4] = RX_PERIOD + VSND_PSTATUS_SIZE;
    used[1] = 1;
    CHECK(capture_rx_stage(&read_rx, owner, h) == CAP_OK);
    p.gen++;
    CHECK(audio_syscall(&p, AUDIO_OP_CAP_READ, h.slot, h.serial, 16) == AE_EPERM);
    p.gen--;
    CHECK(audio_syscall(&p, AUDIO_OP_CAP_READ, h.slot, h.serial + 1, 16) == AE_EPERM);
    CHECK(audio_syscall(&p, AUDIO_OP_CAP_READ, h.slot, h.serial, UINT64_MAX) == AE_EFAULT);
    copy_ok = 0;
    CHECK(audio_syscall(&p, AUDIO_OP_CAP_READ, h.slot, h.serial, 16) == AE_EFAULT);
    CHECK(read_rx.staged_ready && !received[1]);
    copy_ok = 1;
    received[AUDIO_READ_BYTES] = 0x77;
    CHECK(audio_syscall(&p, AUDIO_OP_CAP_READ, h.slot, h.serial, 16) == AUDIO_READ_BYTES);
    CHECK(!memcmp(received, period, RX_PERIOD) && received[AUDIO_READ_BYTES] == 0x77);
    CHECK(!read_rx.staged_ready && session->bytes_captured == RX_PERIOD);
    CHECK(audio_syscall(&p, AUDIO_OP_CAP_READ, h.slot, h.serial, 16) == AE_EAGAIN);
    CHECK(vq_submit(&queue, 0, RX_PERIOD + VSND_PSTATUS_SIZE) == VQ_OK);
    used[8] = RX_PERIOD + VSND_PSTATUS_SIZE;
    used[1] = 2;
    CHECK(capture_rx_stage(&read_rx, owner, h) == CAP_OK);
    CHECK(cap_revoke(session) == CAP_OK);
    received[0] = 0xaa;
    CHECK(audio_syscall(&p, AUDIO_OP_CAP_READ, h.slot, h.serial, 16) == AE_EPERM);
    CHECK(received[0] == 0xaa && read_rx.staged_ready);
    CHECK(capture_rx_discard(&read_rx) == CAP_OK && !read_rx.staged_ready);
    puts("audio_syscall: passed");
    return 0;
}
