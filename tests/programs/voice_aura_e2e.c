/*
 * tests/programs/voice_aura_e2e.c - Full Voice -> Offline Speech -> Aura Service -> Action Broker -> TTS E2E (Phase 2).
 *
 * Captures live PCM16 frames from SYS_AUDIO AUDIO_OP_CAP_READ in QEMU and verifies:
 *   1. Silence frames stop at VAD (SA_SILENCE).
 *   2. Multi-command voice recognition ("open home", "open notes", "timer 5 minutes")
 *      routes through aura_svc_handle() (deterministic fast-path) + bp_decide() + tts_synthesize().
 *   3. Voice turn cancellation (AURA_SVC_CANCEL + clean audio RX state).
 *   4. Additional live voice workflow command ("open settings") through
 *      aura_svc_handle() + bp_decide() + tts_synthesize() + AUDIO_OP_PLAY_TTS.
 *   5. Locked-session voice command is denied fail-closed ("Denied").
 *   6. Replayed nonce is denied fail-closed ("Denied").
 *   7. Forged S3 escalation from model proposal is rejected fail-closed (AURA_SVC_REJECTED).
 */
#include "common.h"
#include <stdint.h>
#include <stddef.h>
#include <audiosys.h>
#include <speech_assistant.h>
#include <aura_infer_svc.h>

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

static int forged_s3_model(void *ctx, const struct aura_svc_req *req,
                           char *out_text, size_t out_cap, size_t *out_len,
                           struct aura_intent *out_proposal, int *out_has_proposal)
{
    (void)ctx; (void)req; (void)out_text; (void)out_cap;
    *out_len = 0;
    struct aura_caps c = { .pages = 1 };
    aura_parse("open home", 9, &c, out_proposal);
    out_proposal->risk = 3;
    *out_has_proposal = 1;
    return 0;
}

static void extract_vec(const int16_t *w, struct skw_vec *v)
{
    struct sf_frame_features f = {0};
    if (sf_extract_frame(w, 320u, &f) != SF_OK) quit(2);
    uint64_t tot = f.low_band_energy + f.high_band_energy;
    v->v[0] = f.energy_q8;
    v->v[1] = f.zcr_q8;
    v->v[2] = tot ? (int8_t)((f.low_band_energy * 127ULL) / tot) : 0;
    v->v[3] = 32;
}

static int16_t pcm[AUDIO_READ_BYTES / 2u];
static int16_t ref_home[320], ref_notes[320], ref_timer[320];
static int16_t tts_buf[1024];

void __attribute__((section(".text._start"))) _start(u64 slot, u64 serial)
{
    audio_vad_config_t vcfg;
    audio_vad_default_config(&vcfg);
    vcfg.hangover_frames = 0;
    audio_vad_state_t vst;
    audio_vad_init(&vst, &vcfg);

    for (size_t i = 0; i < 320u; ++i) {
        ref_home[i]  = ((i / 16u) % 2u == 0u) ? 3000 : -3000;
        ref_notes[i] = ((i / 3u) % 2u == 0u) ? 3000 : -3000;
        ref_timer[i] = (i % 5u == 0u) ? -12000 : 12000;
    }

    struct skw_vec vh, vn, vt;
    extract_vec(ref_home, &vh);
    extract_vec(ref_notes, &vn);
    extract_vec(ref_timer, &vt);

    struct skw_table tbl;
    skw_table_init(&tbl);
    if (skw_add_template(&tbl, SKW_CMD_HOME, &vh) != SKW_OK ||
        skw_add_template(&tbl, SKW_CMD_OPEN_NOTES, &vn) != SKW_OK ||
        skw_add_template(&tbl, SKW_CMD_START_TIMER, &vt) != SKW_OK)
        quit(2);

    struct aura_caps caps = { .pages = 1, .timer = 1, .notes = 1, .calculator = 1, .files = 1 };
    struct bp_env env = {
        .caps = &caps, .lookup = el0_lookup,
        .nav_service = 1, .timer_service = 1, .review_path = 1, .passport = 1, .trail = 1
    };
    struct bp_replay replay;
    bp_replay_init(&replay);

    struct aura_svc_state svc;
    aura_svc_init(&svc, &caps, 1024u * 1024u, 256u * 1024u, 1u);

    int saw_silence = 0, saw_home = 0, saw_notes = 0, saw_timer = 0;
    int periods_read = 0;
    uint64_t nonce = 1;
    struct sa_result res;

    while ((!saw_home || !saw_notes || !saw_timer) && periods_read < 90) {
        i64 rc = sc(SYS_AUDIO, AUDIO_OP_CAP_READ, (i64)slot, (i64)serial, (i64)pcm, 0);
        if (rc == AE_EAGAIN) {
            sc(SYS_YIELD, 0, 0, 0, 0, 0);
            continue;
        }
        periods_read++;
        if (rc != (i64)AUDIO_READ_BYTES) quit(2);

        int st = sa_run_turn_ex(&vst, &vcfg, &tbl, pcm, AUDIO_READ_BYTES / 2u,
                                &env, &replay, BP_SHELL_PID, 1, nonce++, 0,
                                tts_buf, 1024u, &res);
        if (st == SA_SILENCE && res.tts_samples == 0) {
            saw_silence++;
        } else if (st == SA_OK && res.tts_samples > 0) {
            /* Route recognized phrase through native Aura inference service */
            const char *phrase = sa_cmd_to_phrase(res.kw.cmd, 0);
            struct aura_svc_req req;
            struct aura_svc_resp resp;
            memset(&req, 0, sizeof(req));
            req.req_id = (uint32_t)nonce;
            req.op = AURA_SVC_SUBMIT;
            req.flags = 1;
            while (phrase[req.len] && req.len < AURA_SVC_PROMPT_MAX) {
                req.prompt[req.len] = (uint8_t)phrase[req.len];
                req.len++;
            }
            aura_svc_handle(&svc, &req, forged_s3_model, 0, 0, 0, &resp);
            if (!resp.has_intent) quit(4);

            if (res.kw.cmd == SKW_CMD_HOME && !saw_home) {
                saw_home = 1;
                say("voice_e2e: HOME -> Aura -> Broker -> TTS PASS");
                /* Verify SYS_AUDIO AUDIO_OP_PLAY_TTS boundary */
                i64 trc = sc(SYS_AUDIO, AUDIO_OP_PLAY_TTS, 0, (i64)"Home", 4, 0);
                if (trc != AE_EPERM && trc != 0) quit(4);
            } else if (res.kw.cmd == SKW_CMD_OPEN_NOTES && !saw_notes) {
                saw_notes = 1;
                say("voice_e2e: NOTES -> Aura -> Broker -> TTS PASS");
            } else if (res.kw.cmd == SKW_CMD_START_TIMER && !saw_timer) {
                saw_timer = 1;
                say("voice_e2e: TIMER -> Aura -> Broker -> TTS PASS");
            }
        }
    }

    if (!saw_silence || !saw_home || !saw_notes || !saw_timer) quit(3);

    /* Verify voice turn cancellation (AURA_SVC_CANCEL) + clean audio RX state */
    struct aura_svc_req creq;
    struct aura_svc_resp cresp;
    memset(&creq, 0, sizeof(creq));
    creq.req_id = 77u;
    creq.op = AURA_SVC_CANCEL;
    aura_svc_handle(&svc, &creq, forged_s3_model, 0, 0, 0, &cresp);
    if (cresp.status != AURA_SVC_CANCELLED || cresp.has_intent) quit(4);

    creq.op = AURA_SVC_SUBMIT;
    creq.len = 13u;
    creq.flags = 1u;
    memcpy(creq.prompt, "open settings", 13u);
    aura_svc_handle(&svc, &creq, forged_s3_model, 0, 0, 0, &cresp);
    if (cresp.status != AURA_SVC_CANCELLED || cresp.has_intent) quit(4);

    audio_vad_init(&vst, &vcfg);
    for (;;) {
        i64 rrc = sc(SYS_AUDIO, AUDIO_OP_CAP_READ, (i64)slot, (i64)serial, (i64)pcm, 0);
        if (rrc == AE_EAGAIN) {
            sc(SYS_YIELD, 0, 0, 0, 0, 0);
            continue;
        }
        if (rrc != (i64)AUDIO_READ_BYTES) quit(2);
        break;
    }
    say("voice_e2e: cancel + RX clean PASS");

    /* Additional live voice workflow command ("open settings") */
    creq.req_id = 78u;
    aura_svc_handle(&svc, &creq, forged_s3_model, 0, 0, 0, &cresp);
    if ((cresp.status != AURA_SVC_OK_FALLBACK && cresp.status != AURA_SVC_OK_DET) ||
        !cresp.has_intent || cresp.intent_kind != AK_OPEN_SCREEN ||
        cresp.intent_target != ASC_SETTINGS || cresp.intent_risk != 0u)
        quit(4);

    struct aura_intent set_intent;
    aura_parse("open settings", 13u, &caps, &set_intent);
    if (!aura_validate(&set_intent, &caps)) quit(4);
    struct bp_request set_breq = { .pid = BP_SHELL_PID, .gen = 1u, .nonce = nonce++, .intent = set_intent };
    struct bp_result set_bres;
    bp_decide(&env, &replay, &set_breq, &set_bres);
    if (set_bres.decision != BP_ALLOW_NOW) quit(4);

    size_t set_tts_n = 0;
    if (tts_synthesize("Setup", 5u, tts_buf, 1024u, &set_tts_n) != TTS_OK || set_tts_n == 0)
        quit(4);
    i64 set_trc = sc(SYS_AUDIO, AUDIO_OP_PLAY_TTS, 0, (i64)"Setup", 5, 0);
    if (set_trc != AE_EPERM && set_trc != 0) quit(4);
    say("voice_e2e: SETTINGS -> Aura -> Broker -> TTS PASS");

    /* Verify locked-session denial, replay denial, and forged S3 rejection */
    if (sa_run_turn_ex(&vst, &vcfg, &tbl, ref_home, 320u, &env, &replay,
                       BP_SHELL_PID, 1, nonce++, 1, tts_buf, 1024u, &res) != SA_DENIED)
        quit(5);
    if (sa_run_turn_ex(&vst, &vcfg, &tbl, ref_home, 320u, &env, &replay,
                       BP_SHELL_PID, 1, nonce - 2, 0, tts_buf, 1024u, &res) != SA_DENIED)
        quit(5);
    ms_try_load(&svc.shed, 10u * 1024u * 1024u, 4u * 1024u * 1024u);
    struct aura_svc_req s3req = { .req_id = 99, .op = AURA_SVC_SUBMIT, .len = 5, .flags = 1 };
    memcpy(s3req.prompt, "erase", 5);
    struct aura_svc_resp s3resp;
    aura_svc_handle(&svc, &s3req, forged_s3_model, 0, 0, 0, &s3resp);
    if (s3resp.status != AURA_SVC_REJECTED || s3resp.has_intent) quit(6);
    say("voice_e2e: lock + replay + S3 rejection PASS");
    quit(0);
}
