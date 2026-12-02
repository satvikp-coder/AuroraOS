/* tests/kernel-host/aura_infer_svc_test.c - host tests for kernel/include/aura_infer_svc.h */
#include <stdio.h>
#include <string.h>
#include <aura_infer_svc.h>

static int passed, failed;
#define CHECK(name, cond) do { if (cond) passed++; else { failed++; printf("  FAIL: %s (line %d)\n", name, __LINE__); } } while (0)

static int unload_calls;
static void test_unload(void *ctx) { (void)ctx; unload_calls++; }

static int fake_model(void *ctx,
                      const struct aura_svc_req *req,
                      char *out_text,
                      size_t out_cap,
                      size_t *out_len,
                      struct aura_intent *out_proposal,
                      int *out_has_proposal)
{
    int mode = *(int *)ctx;
    (void)req;
    if (mode == 1) {
        const char *s = "Answer: 4";
        size_t n = strlen(s);
        if (n > out_cap) n = out_cap;
        memcpy(out_text, s, n);
        *out_len = n;
        *out_has_proposal = 0;
        return 0;
    }
    if (mode == 2) {
        /* Malicious/forged S3 proposal must be rejected fail-closed. */
        aura_parse("open home", 9, &(struct aura_caps){ .pages = 1 }, out_proposal);
        out_proposal->risk = 3; /* forged S3 */
        *out_has_proposal = 1;
        return 0;
    }
    if (mode == 3) {
        /* Malformed proposal (wrong version) must be rejected. */
        out_proposal->version = 99;
        out_proposal->status = AS_ACTIONABLE;
        *out_has_proposal = 1;
        return 0;
    }
    return AURA_SVC_TIMEOUT;
}

int main(void)
{
    _Static_assert(sizeof(struct aura_svc_req) <= 64u, "req fits IPC_MSG_MAX");
    _Static_assert(sizeof(struct aura_svc_resp) <= 64u, "resp fits IPC_MSG_MAX");

    struct aura_caps caps = { .pages = 1, .timer = 1, .notes = 1, .calculator = 1, .files = 1 };
    struct aura_svc_state svc;
    aura_svc_init(&svc, &caps, 1024u * 1024u, 256u * 1024u, 1u);

    struct aura_svc_req req = {0};
    struct aura_svc_resp resp = {0};

    /* 1. Deterministic fast-path works without model loaded */
    req.req_id = 1; req.op = AURA_SVC_SUBMIT; req.len = 10; req.flags = 1;
    memcpy(req.prompt, "open notes", 10);
    aura_svc_handle(&svc, &req, fake_model, &(int){1}, test_unload, 0, &resp);
    CHECK("deterministic works unloaded", resp.status == AURA_SVC_OK_FALLBACK && resp.has_intent == 1 && resp.intent_kind == AK_OPEN_APP);

    /* 2. Conversational query falls back cleanly when model is unloaded */
    req.req_id = 2; req.len = 12; memcpy(req.prompt, "what is 2+2?", 12);
    aura_svc_handle(&svc, &req, fake_model, &(int){1}, test_unload, 0, &resp);
    CHECK("unloaded query falls back", resp.status == AURA_SVC_OK_FALLBACK && resp.has_intent == 0);

    /* 3. Load model -> conversational query routes to model */
    CHECK("model load succeeds", ms_try_load(&svc.shed, 10u * 1024u * 1024u, 4u * 1024u * 1024u) == MS_OK);
    req.req_id = 3;
    aura_svc_handle(&svc, &req, fake_model, &(int){1}, test_unload, 0, &resp);
    CHECK("resident model answers", resp.status == AURA_SVC_OK_MODEL && resp.has_intent == 0 && memcmp(resp.text, "Answer: 4", 9) == 0);

    /* 4. Deterministic command still takes fast path even when model is resident */
    req.req_id = 4; req.len = 9; memcpy(req.prompt, "open home", 9);
    aura_svc_handle(&svc, &req, fake_model, &(int){1}, test_unload, 0, &resp);
    CHECK("deterministic fast path with resident model", resp.status == AURA_SVC_OK_DET && resp.has_intent == 1 && resp.intent_kind == AK_OPEN_SCREEN);

    /* 5. Forged S3 proposal from model is rejected fail-closed */
    req.req_id = 5; req.len = 12; memcpy(req.prompt, "erase device", 12);
    aura_svc_handle(&svc, &req, fake_model, &(int){2}, test_unload, 0, &resp);
    CHECK("forged S3 rejected", resp.status == AURA_SVC_REJECTED && resp.has_intent == 0 && svc.rejected_proposals == 1);

    /* 6. Malformed proposal from model is rejected fail-closed */
    req.req_id = 6;
    aura_svc_handle(&svc, &req, fake_model, &(int){3}, test_unload, 0, &resp);
    CHECK("malformed proposal rejected", resp.status == AURA_SVC_REJECTED && resp.has_intent == 0 && svc.rejected_proposals == 2);

    /* 7. Cancellation prevents execution */
    req.req_id = 7; req.op = AURA_SVC_CANCEL;
    aura_svc_handle(&svc, &req, fake_model, &(int){1}, test_unload, 0, &resp);
    CHECK("cancel recorded", resp.status == AURA_SVC_CANCELLED);
    req.op = AURA_SVC_SUBMIT; req.len = 9; memcpy(req.prompt, "open home", 9);
    aura_svc_handle(&svc, &req, fake_model, &(int){1}, test_unload, 0, &resp);
    CHECK("cancelled req_id refused", resp.status == AURA_SVC_CANCELLED && resp.has_intent == 0);

    /* 8. Timeout reporting */
    req.req_id = 8; req.flags = 2;
    aura_svc_handle(&svc, &req, fake_model, &(int){1}, test_unload, 0, &resp);
    CHECK("timeout reported", resp.status == AURA_SVC_TIMEOUT && resp.has_intent == 0);

    /* 9. Memory-pressure shed unloads model and keeps deterministic commands working */
    req.req_id = 9; req.op = AURA_SVC_SHED; req.flags = 0;
    aura_svc_handle(&svc, &req, fake_model, &(int){1}, test_unload, 0, &resp);
    CHECK("shed unloads model", resp.status == AURA_SVC_OK_FALLBACK && svc.shed.state == MS_SHED && unload_calls == 1);

    /* 10. Unauthenticated model is refused for model inference */
    aura_svc_init(&svc, &caps, 1024u * 1024u, 256u * 1024u, 0u);
    ms_try_load(&svc.shed, 10u * 1024u * 1024u, 4u * 1024u * 1024u);
    req.req_id = 10; req.op = AURA_SVC_SUBMIT; req.len = 12; req.flags = 1; memcpy(req.prompt, "what is 2+2?", 12);
    aura_svc_handle(&svc, &req, fake_model, &(int){1}, test_unload, 0, &resp);
    CHECK("unauthenticated model falls back", resp.status == AURA_SVC_OK_FALLBACK && resp.has_intent == 0);

    /* 11. Status, allow_model=0, and invalid request bounds */
    req.req_id = 11; req.op = AURA_SVC_STATUS;
    aura_svc_handle(&svc, &req, fake_model, &(int){1}, test_unload, 0, &resp);
    CHECK("status reports resident", resp.status == AURA_SVC_OK_MODEL && resp.progress_pct == 100u);

    aura_svc_init(&svc, &caps, 1024u * 1024u, 256u * 1024u, 1u);
    ms_try_load(&svc.shed, 10u * 1024u * 1024u, 4u * 1024u * 1024u);
    req.req_id = 12; req.op = AURA_SVC_SUBMIT; req.flags = 0; req.len = 12;
    aura_svc_handle(&svc, &req, fake_model, &(int){1}, test_unload, 0, &resp);
    CHECK("allow_model=0 falls back even when resident", resp.status == AURA_SVC_OK_FALLBACK && resp.has_intent == 0);

    req.req_id = 0;
    aura_svc_handle(&svc, &req, fake_model, &(int){1}, test_unload, 0, &resp);
    CHECK("req_id=0 rejected", resp.status == AURA_SVC_E_BAD_REQ);

    req.req_id = 13; req.op = AURA_SVC_SUBMIT; req.len = AURA_SVC_PROMPT_MAX + 1u;
    aura_svc_handle(&svc, &req, fake_model, &(int){1}, test_unload, 0, &resp);
    CHECK("oversize prompt rejected", resp.status == AURA_SVC_E_BAD_REQ);

    req.req_id = 14; req.op = 99; req.len = 4;
    aura_svc_handle(&svc, &req, fake_model, &(int){1}, test_unload, 0, &resp);
    CHECK("unknown op rejected", resp.status == AURA_SVC_E_BAD_REQ);

    printf("aura_infer_svc: %d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
