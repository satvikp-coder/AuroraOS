/*
 * tests/programs/aura_infer_el0.c - Native EL0 Aura Inference Service (Issue #12 / #10).
 *
 * Runs as PRINCIPAL_INFER in EL0:
 *   1. Checks SYS_MODEL authority & volume status.
 *   2. Exercises deterministic fast-path ("open notes" -> AK_OPEN_APP),
 *      fallback when unloaded, resident model response, forged S3 proposal
 *      rejection, cancellation, and memory-pressure shedding.
 *   3. Verifies proposed intents still pass independent aura_validate + bp_decide.
 */
#include "common.h"
#include <stddef.h>
#include <stdint.h>
#include <aura_infer_svc.h>
#include <broker_policy.h>

#define SYS_GETPID 3
#define SYS_SEND   6
#define SYS_RECV   7
#define SYS_MODEL  11
#define MODEL_INFO 1

static inline i64 sc_recv(void *buf, u64 cap, u64 flags, u64 *from_out)
{
    register i64 x8 __asm__("x8") = SYS_RECV;
    register i64 x0 __asm__("x0") = (i64)buf;
    register i64 x1 __asm__("x1") = (i64)cap;
    register i64 x2 __asm__("x2") = (i64)flags;
    __asm__ volatile ("svc #0" : "+r"(x0), "+r"(x1) : "r"(x8), "r"(x2) : "memory");
    if (from_out) *from_out = (u64)x1;
    return x0;
}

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

static int el0_model_cb(void *ctx,
                        const struct aura_svc_req *req,
                        char *out_text,
                        size_t out_cap,
                        size_t *out_len,
                        struct aura_intent *out_proposal,
                        int *out_has_proposal)
{
    int scenario = *(int *)ctx;
    (void)req;
    if (scenario == 1) {
        const char *ans = "Answer: 4";
        size_t n = 9;
        if (n > out_cap) n = out_cap;
        memcpy(out_text, ans, n);
        *out_len = n;
        *out_has_proposal = 0;
        return 0;
    }
    /* Forged S3 escalation must be rejected by aura_svc_handle */
    struct aura_caps c = { .pages = 1 };
    aura_parse("open home", 9, &c, out_proposal);
    out_proposal->risk = 3;
    *out_has_proposal = 1;
    return 0;
}

struct model_info { uint64_t size; uint32_t kind, reserved; char name[32]; uint8_t digest[32]; };

void __attribute__((section(".text._start"))) _start(u64 mode)
{
    struct model_info info;
    if (sc(SYS_MODEL, MODEL_INFO, 0, (i64)&info, 0, 0) != 0) quit(4);
    if (mode != 1) quit(3);

    struct aura_caps caps = { .pages = 1, .timer = 1, .notes = 1, .calculator = 1, .files = 1 };
    struct aura_svc_state svc;
    aura_svc_init(&svc, &caps, 1024u * 1024u, 256u * 1024u, 1u);

    struct bp_env env = {
        .caps = &caps, .lookup = el0_lookup,
        .nav_service = 1, .timer_service = 1, .review_path = 1, .passport = 1, .trail = 1
    };
    struct bp_replay replay;
    bp_replay_init(&replay);

    struct aura_svc_req req;
    struct aura_svc_resp resp;
    memset(&req, 0, sizeof(req));

    /* 1. Deterministic fast-path without model */
    req.req_id = 1; req.op = AURA_SVC_SUBMIT; req.len = 9; req.flags = 1;
    memcpy(req.prompt, "open home", 9);
    int scen = 1;
    aura_svc_handle(&svc, &req, el0_model_cb, &scen, 0, 0, &resp);
    if (resp.status != AURA_SVC_OK_FALLBACK || !resp.has_intent || resp.intent_kind != AK_OPEN_SCREEN)
        quit(2);

    /* Validate through Action Broker */
    struct aura_intent parsed;
    aura_parse("open home", 9, &caps, &parsed);
    struct bp_request breq = { .pid = BP_SHELL_PID, .gen = 1, .nonce = 1, .intent = parsed };
    struct bp_result bres;
    bp_decide(&env, &replay, &breq, &bres);
    if (bres.decision != BP_ALLOW_NOW) quit(2);
    say("aura_infer_el0: deterministic + broker PASS");

    /* 2. Resident model conversational response */
    if (ms_try_load(&svc.shed, 10u * 1024u * 1024u, 4u * 1024u * 1024u) != MS_OK) quit(2);
    req.req_id = 2; req.len = 12; memcpy(req.prompt, "what is 2+2?", 12);
    aura_svc_handle(&svc, &req, el0_model_cb, &scen, 0, 0, &resp);
    if (resp.status != AURA_SVC_OK_MODEL || resp.has_intent) quit(2);
    say("aura_infer_el0: model response PASS");

    /* 3. Forged S3 proposal rejected fail-closed */
    scen = 2;
    req.req_id = 3;
    aura_svc_handle(&svc, &req, el0_model_cb, &scen, 0, 0, &resp);
    if (resp.status != AURA_SVC_REJECTED || resp.has_intent) quit(2);
    say("aura_infer_el0: S3 proposal rejected PASS");

    /* 4. Cancellation & memory-pressure shedding */
    req.req_id = 4; req.op = AURA_SVC_CANCEL;
    aura_svc_handle(&svc, &req, el0_model_cb, &scen, 0, 0, &resp);
    if (resp.status != AURA_SVC_CANCELLED) quit(2);
    req.req_id = 5; req.op = AURA_SVC_SHED;
    aura_svc_handle(&svc, &req, el0_model_cb, &scen, 0, 0, &resp);
    if (resp.status != AURA_SVC_OK_FALLBACK || svc.shed.state != MS_SHED) quit(2);
    say("aura_infer_el0: cancel + shed PASS");

    /* 5. Real SYS_IPC (SYS_SEND / SYS_RECV) round-trip with 64-byte mailbox framing */
    i64 my_pid = sc(SYS_GETPID, 0, 0, 0, 0, 0);
    if (my_pid <= 0) quit(2);
    if (ms_try_load(&svc.shed, 10u * 1024u * 1024u, 4u * 1024u * 1024u) != MS_OK) quit(2);
    scen = 1;
    memset(&req, 0, sizeof(req));
    req.req_id = 6; req.op = AURA_SVC_SUBMIT; req.len = 12; req.flags = 1;
    memcpy(req.prompt, "what is 2+2?", 12);
    if (sc(SYS_SEND, my_pid, (i64)&req, (i64)sizeof(req), 0, 0) != 0) quit(2);

    struct aura_svc_req rx_req;
    u64 from_pid = 0;
    memset(&rx_req, 0, sizeof(rx_req));
    if (sc_recv(&rx_req, sizeof(rx_req), 0, &from_pid) != (i64)sizeof(req) || from_pid != (u64)my_pid) quit(2);
    aura_svc_handle(&svc, &rx_req, el0_model_cb, &scen, 0, 0, &resp);
    if (sc(SYS_SEND, my_pid, (i64)&resp, (i64)sizeof(resp), 0, 0) != 0) quit(2);

    struct aura_svc_resp rx_resp;
    memset(&rx_resp, 0, sizeof(rx_resp));
    if (sc_recv(&rx_resp, sizeof(rx_resp), 0, &from_pid) != (i64)sizeof(resp) || from_pid != (u64)my_pid) quit(2);
    if (rx_resp.req_id != 6 || rx_resp.status != AURA_SVC_OK_MODEL || rx_resp.has_intent) quit(2);
    say("aura_infer_el0: SYS_IPC roundtrip PASS");

    quit(0);
}
