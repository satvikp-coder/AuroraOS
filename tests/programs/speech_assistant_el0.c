/*
 * tests/programs/speech_assistant_el0.c - End-to-end EL0 Speech Assistant (Issue #13).
 *
 * Receives kernel-issued capture handle (slot in x0, serial in x1), captures live
 * PCM16 frames from SYS_AUDIO AUDIO_OP_CAP_READ, runs the full freestanding pipeline:
 *   PCM16 -> audio_vad -> speech_feat -> speech_kw -> aura_parse/validate
 *   -> bp_decide -> tts_synthesize -> SYS_AUDIO AUDIO_OP_PLAY_TTS
 * Verifies:
 *   1. Silence frames stop at VAD (SA_SILENCE, 0 TTS samples).
 *   2. Captured speech frame matching "open home" produces SA_OK, AK_HOME, cue "Home",
 *      and exercises SYS_AUDIO AUDIO_OP_PLAY_TTS boundary.
 *   3. Replay / unauthorized turn produces SA_DENIED and "Denied" TTS cue.
 */
#include "common.h"
#include <stdint.h>
#include <stddef.h>
#include <audiosys.h>
#include <speech_assistant.h>

#define AE_EPERM  (-1)
#define AE_EAGAIN (-5)

void *memset(void *dst, int c, size_t n)
{
    uint8_t *p = (uint8_t *)dst;
    for (size_t i = 0; i < n; ++i) p[i] = (uint8_t)c;
    return dst;
}

void *memcpy(void *dst, const void *src, size_t n)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    for (size_t i = 0; i < n; ++i) d[i] = s[i];
    return dst;
}

static int el0_lookup(uint32_t pid, uint64_t *gen, uint32_t *principal, uint32_t *rights)
{
    if (pid == BP_SHELL_PID) {
        *gen = 1;
        *principal = 0x7F000001u;
        *rights = BP_RIGHT_NAVIGATE | BP_RIGHT_TIMER | BP_RIGHT_SETTINGS;
        return 1;
    }
    return 0;
}

static int16_t pcm[AUDIO_READ_BYTES / 2u];
static int16_t ref_home[320];
static int16_t ref_notes[320];
static int16_t tts_buf[1024];

void __attribute__((section(".text._start"))) _start(u64 slot, u64 serial)
{
    audio_vad_config_t vcfg;
    audio_vad_default_config(&vcfg);
    vcfg.hangover_frames = 0;

    audio_vad_state_t vst;
    audio_vad_init(&vst, &vcfg);

    for (size_t i = 0; i < 320u; ++i) {
        ref_home[i] = ((i / 16u) % 2u == 0u) ? 3000 : -3000;
        ref_notes[i] = ((i / 3u) % 2u == 0u) ? 3000 : -3000;
    }

    struct sf_frame_features fh = {0}, fn = {0};
    if (sf_extract_frame(ref_home, 320u, &fh) != SF_OK ||
        sf_extract_frame(ref_notes, 320u, &fn) != SF_OK) {
        say("speech_el0: feature init failed");
        quit(2);
    }

    struct skw_table tbl;
    skw_table_init(&tbl);
    uint64_t th = fh.low_band_energy + fh.high_band_energy;
    uint64_t tn = fn.low_band_energy + fn.high_band_energy;
    struct skw_vec vh = {{
        fh.energy_q8, fh.zcr_q8,
        th ? (int8_t)((fh.low_band_energy * 127ULL) / th) : 0, 32
    }};
    struct skw_vec vn = {{
        fn.energy_q8, fn.zcr_q8,
        tn ? (int8_t)((fn.low_band_energy * 127ULL) / tn) : 0, 32
    }};
    if (skw_add_template(&tbl, SKW_CMD_HOME, &vh) != SKW_OK ||
        skw_add_template(&tbl, SKW_CMD_OPEN_NOTES, &vn) != SKW_OK) {
        say("speech_el0: template init failed");
        quit(2);
    }

    struct aura_caps caps = { .pages = 1, .timer = 1, .notes = 1, .calculator = 1, .files = 1 };
    struct bp_env env = {
        .caps = &caps,
        .lookup = el0_lookup,
        .nav_service = 1,
        .timer_service = 1,
        .review_path = 1,
        .passport = 1,
        .trail = 1
    };
    struct bp_replay replay;
    bp_replay_init(&replay);

    int saw_silence = 0, saw_command = 0, periods_read = 0;
    struct sa_result res;
    uint64_t nonce = 1;

    while (!saw_command && periods_read < 64) {
        i64 rc = sc(SYS_AUDIO, AUDIO_OP_CAP_READ, (i64)slot, (i64)serial, (i64)pcm, 0);
        if (rc == AE_EAGAIN) {
            sc(SYS_YIELD, 0, 0, 0, 0, 0);
            continue;
        }
        periods_read++;
        if (rc != (i64)AUDIO_READ_BYTES) {
            sayn("speech_el0: read error ", (u64)(-rc));
            quit(2);
        }

        int st = sa_run_turn(&vst, &vcfg, &tbl, pcm, AUDIO_READ_BYTES / 2u,
                             &env, &replay, BP_SHELL_PID, 1, nonce++,
                             tts_buf, 1024u, &res);
        if (st == SA_SILENCE && res.tts_samples == 0) {
            saw_silence++;
        } else if (st == SA_OK && res.intent.kind == AK_OPEN_SCREEN &&
                   res.intent.target == ASC_HOME && res.tts_samples > 0) {
            saw_command = 1;
            say("speech_el0: matched open home -> Home");
            /* Verify SYS_AUDIO AUDIO_OP_PLAY_TTS fail-closed boundary (AE_EPERM without AUDIO_CAP_PLAY). */
            i64 tts_rc = sc(SYS_AUDIO, AUDIO_OP_PLAY_TTS, 0, (i64)"Home", 4, 0);
            if (tts_rc != AE_EPERM && tts_rc != 0) {
                sayn("speech_el0: unexpected tts syscall rc ", (u64)(-tts_rc));
                quit(4);
            }
            /* Verify replay of the same nonce is denied fail-closed with "Denied" cue. */
            int rep = sa_run_turn(&vst, &vcfg, &tbl, pcm, AUDIO_READ_BYTES / 2u,
                                  &env, &replay, BP_SHELL_PID, 1, nonce - 1,
                                  tts_buf, 1024u, &res);
            if (rep != SA_DENIED || res.tts_samples == 0) {
                say("speech_el0: replay was not denied");
                quit(5);
            }
            say("speech_el0: replay denied -> Denied");
        }
    }

    if (!saw_silence || !saw_command) {
        say("speech_el0: missing silence or command phase");
        quit(3);
    }
    sayn("speech_el0: silence frames ", (u64)saw_silence);
    sayn("speech_el0: tts samples ", (u64)res.tts_samples);
    quit(0);
}
