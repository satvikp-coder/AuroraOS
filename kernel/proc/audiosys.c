/*
 * kernel/proc/audiosys.c - SYS_AUDIO (43): bounded EL0 audio capture & offline TTS playback.
 * Enforces kernel-attested principal + process generation on every handle operation,
 * validates user pointers via copy_from_user/copy_to_user, and cleans up on process exit/fault.
 */
#include <audiosys.h>
#include <proc.h>
#include <vsnd.h>

static int64_t map_snd_err(int rc)
{
    if (rc == SND_OK) return AE_OK;
    if (rc == SND_EPERM) return AE_EPERM;
    if (rc == SND_ENODEV || rc == SND_ELEGACY) return AE_ENOSYS;
    if (rc == SND_ENOMEM) return AE_ENOMEM;
    return AE_EINVAL;
}

/* Capture lifecycle errors are a separate namespace from SND_* errors. */
static int64_t map_cap_err(int rc)
{
    switch (rc) {
    case CAP_OK: return AE_OK;
    case CAP_E_OWNER:
    case CAP_E_CAP: return AE_EPERM;
    case CAP_E_FULL:
    case CAP_E_EMPTY: return AE_EAGAIN;
    case CAP_E_UNAVAILABLE: return AE_ENOSYS;
    case CAP_E_COPY: return AE_EFAULT;
    default: return AE_EINVAL;
    }
}

int64_t audio_syscall(struct proc *p, uint64_t op, uint64_t a1, uint64_t a2, uint64_t a3)
{
    if (!p) return AE_EINVAL;
    struct cap_owner owner = { p->principal, p->gen };

    switch (op) {
    case AUDIO_OP_PRESENT:
        return vsnd_present() ? 1 : 0;

    case AUDIO_OP_CAP_OPEN: {
        if (p->principal == PRINCIPAL_NONE) return AE_EPERM;
        if (a1 > UINT32_MAX) return AE_EINVAL;
        if (!user_writable(a2, sizeof(struct cap_handle))) return AE_EFAULT;
        struct cap_handle h = { 0, 0 };
        int rc = vsnd_capture_open(owner, (uint32_t)a1, &h);
        if (rc != CAP_OK) return map_cap_err(rc);
        int urc = copy_to_user(a2, &h, sizeof(h));
        if (urc != AE_OK) {
            (void)vsnd_capture_release(h, owner);
            return urc;
        }
        return AE_OK;
    }

    case AUDIO_OP_CAP_PREPARE: {
        if (p->principal == PRINCIPAL_NONE) return AE_EPERM;
        struct cap_handle h = { (size_t)a1, a2 };
        if (a3 > UINT32_MAX) return AE_EINVAL;
        return map_cap_err(vsnd_capture_prepare(h, owner, (uint32_t)a3));
    }

    case AUDIO_OP_MIC_REQUEST:
        if (!principal_assignable(p->principal) || p->pid <= 0 || !p->gen ||
            !vsnd_can_record(p->principal)) return AE_EPERM;
        return audio_mic_request(p);

    case AUDIO_OP_CAP_START: {
        if (p->principal == PRINCIPAL_NONE) return AE_EPERM;
        struct cap_handle h = { (size_t)a1, a2 };
        if (!principal_assignable(p->principal) || !vsnd_can_record(p->principal)) return AE_EPERM;
        int permission = audio_mic_consume(p);
        if (permission != AE_OK) return permission;
        return map_cap_err(vsnd_capture_start(h, owner));
    }

    case AUDIO_OP_CAP_READ: {
        if (!principal_assignable(p->principal) || p->pid <= 0 || !p->gen) return AE_EPERM;
        struct cap_handle h = { (size_t)a1, a2 };
        int rc = vsnd_capture_read(h, owner, a3);
        return rc == CAP_OK ? (int64_t)AUDIO_READ_BYTES : map_cap_err(rc);
    }

    case AUDIO_OP_CAP_STOP: {
        if (p->principal == PRINCIPAL_NONE) return AE_EPERM;
        struct cap_handle h = { (size_t)a1, a2 };
        return map_cap_err(vsnd_capture_stop(h, owner));
    }

    case AUDIO_OP_CAP_RELEASE: {
        if (p->principal == PRINCIPAL_NONE) return AE_EPERM;
        struct cap_handle h = { (size_t)a1, a2 };
        return map_cap_err(vsnd_capture_release(h, owner));
    }

    case AUDIO_OP_PLAY_TTS: {
        if (p->principal == PRINCIPAL_NONE) return AE_EPERM;
        if (a1 > UINT32_MAX || a3 == 0 || a3 > 6u) return AE_EINVAL;
        char text[8];
        for (size_t i = 0; i < sizeof(text); ++i) text[i] = 0;
        int urc = copy_from_user(text, a2, (size_t)a3);
        if (urc != AE_OK) return urc;
        return map_snd_err(vsnd_play_tts((uint32_t)a1, text, (size_t)a3));
    }

    default:
        return AE_ENOSYS;
    }
}

void audio_proc_cleanup(struct proc *p)
{
    if (!p || p->principal == PRINCIPAL_NONE) return;
    (void)vsnd_revoke_audio(p->principal);
}
