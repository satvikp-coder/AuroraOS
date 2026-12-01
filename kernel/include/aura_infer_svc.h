/*
 * kernel/include/aura_infer_svc.h - Native Aura Inference Service (Issue #12 / #10).
 *
 * Pure freestanding C, no libc, no heap allocation.
 * Fits inside SYS_IPC (IPC_MSG_MAX = 64 bytes) for EL0 client <-> service IPC:
 *   - Routes deterministic Quick Commands through aura_parse() + aura_validate()
 *     without requiring Qwen3 to be loaded.
 *   - Connects to model_shed.h for low-memory unloading and fallback.
 *   - Supports request-ID cancellation, timeout reporting, and progress.
 *   - Treats all model-proposed intents as untrusted data: rejects malformed,
 *     unvalidated, or S3 destructive proposals fail-closed (has_intent = 0).
 */
#ifndef AURORA_AURA_INFER_SVC_H
#define AURORA_AURA_INFER_SVC_H

#include <aura_cmd.h>
#include <model_shed.h>
#include <stddef.h>
#include <stdint.h>

#define AURA_SVC_PROMPT_MAX 48u
#define AURA_SVC_TEXT_MAX   44u

enum aura_svc_op {
    AURA_SVC_STATUS = 1,
    AURA_SVC_SUBMIT = 2,
    AURA_SVC_CANCEL = 3,
    AURA_SVC_SHED   = 4
};

enum aura_svc_status {
    AURA_SVC_OK_DET      = 0,
    AURA_SVC_OK_MODEL    = 1,
    AURA_SVC_OK_FALLBACK = 2,
    AURA_SVC_PROGRESS    = 3,
    AURA_SVC_CANCELLED   = 4,
    AURA_SVC_TIMEOUT     = 5,
    AURA_SVC_REJECTED    = 6,
    AURA_SVC_E_BAD_REQ   = -1
};

struct aura_svc_req {
    uint32_t req_id;
    uint8_t  op;
    uint8_t  len;
    uint16_t flags;     /* bit 0: allow_model; bit 1: force_timeout */
    uint8_t  prompt[AURA_SVC_PROMPT_MAX];
};

struct aura_svc_resp {
    uint32_t req_id;
    int32_t  status;
    uint8_t  shed_state;
    uint8_t  has_intent;
    uint8_t  intent_kind;
    uint8_t  intent_target;
    uint8_t  intent_risk;
    uint8_t  text_len;
    uint16_t progress_pct;
    char     text[AURA_SVC_TEXT_MAX];
};

typedef int (*aura_svc_model_fn)(void *ctx,
                                 const struct aura_svc_req *req,
                                 char *out_text,
                                 size_t out_cap,
                                 size_t *out_len,
                                 struct aura_intent *out_proposal,
                                 int *out_has_proposal);

struct aura_svc_state {
    struct ms_tracker shed;
    const struct aura_caps *caps;
    uint32_t cancelled_req_id;
    uint32_t completed_reqs;
    uint32_t rejected_proposals;
    uint8_t  model_authenticated;
};

static inline void aura_svc_copy_text(struct aura_svc_resp *r, const char *s, size_t n)
{
    if (!r || !s) return;
    if (n > AURA_SVC_TEXT_MAX) n = AURA_SVC_TEXT_MAX;
    for (size_t i = 0; i < n; ++i) r->text[i] = s[i];
    for (size_t i = n; i < AURA_SVC_TEXT_MAX; ++i) r->text[i] = 0;
    r->text_len = (uint8_t)n;
}

static inline void aura_svc_init(struct aura_svc_state *svc,
                                 const struct aura_caps *caps,
                                 uint64_t low_watermark,
                                 uint64_t headroom,
                                 uint8_t model_authenticated)
{
    if (!svc) return;
    for (size_t i = 0; i < sizeof(*svc); ++i) ((uint8_t *)svc)[i] = 0;
    ms_init(&svc->shed, low_watermark, headroom);
    svc->caps = caps;
    svc->model_authenticated = model_authenticated ? 1u : 0u;
}

static inline void aura_svc_handle(struct aura_svc_state *svc,
                                   const struct aura_svc_req *req,
                                   aura_svc_model_fn model_fn,
                                   void *model_ctx,
                                   ms_unload_fn unload_cb,
                                   void *unload_ctx,
                                   struct aura_svc_resp *resp)
{
    if (!resp) return;
    for (size_t i = 0; i < sizeof(*resp); ++i) ((uint8_t *)resp)[i] = 0;
    if (!svc || !svc->caps || !req || req->req_id == 0) {
        resp->status = AURA_SVC_E_BAD_REQ;
        return;
    }
    resp->req_id = req->req_id;
    resp->shed_state = svc->shed.state;

    switch (req->op) {
    case AURA_SVC_STATUS:
        resp->status = svc->shed.state == MS_RESIDENT ? AURA_SVC_OK_MODEL : AURA_SVC_OK_FALLBACK;
        resp->progress_pct = 100u;
        aura_svc_copy_text(resp, svc->shed.state == MS_RESIDENT ? "Qwen3 ready" : "Deterministic ready",
                           svc->shed.state == MS_RESIDENT ? 11u : 19u);
        return;

    case AURA_SVC_SHED:
        (void)ms_unload(&svc->shed, unload_cb, unload_ctx, 1);
        resp->shed_state = svc->shed.state;
        resp->status = AURA_SVC_OK_FALLBACK;
        resp->progress_pct = 100u;
        aura_svc_copy_text(resp, "Model shed", 10u);
        return;

    case AURA_SVC_CANCEL:
        svc->cancelled_req_id = req->req_id;
        resp->status = AURA_SVC_CANCELLED;
        aura_svc_copy_text(resp, "Cancelled", 9u);
        return;

    case AURA_SVC_SUBMIT: {
        if (req->len == 0 || req->len > AURA_SVC_PROMPT_MAX) {
            resp->status = AURA_SVC_E_BAD_REQ;
            return;
        }
        if (svc->cancelled_req_id == req->req_id) {
            resp->status = AURA_SVC_CANCELLED;
            aura_svc_copy_text(resp, "Cancelled", 9u);
            return;
        }
        if (req->flags & 2u) {
            resp->status = AURA_SVC_TIMEOUT;
            aura_svc_copy_text(resp, "Timed out", 9u);
            return;
        }

        /* Step 1: Deterministic fast-path (works even when Qwen3 is shed/unloaded). */
        struct aura_intent det;
        (void)aura_parse((const char *)req->prompt, req->len, svc->caps, &det);
        if (det.status == AS_ACTIONABLE && aura_validate(&det, svc->caps) && det.risk <= 2u) {
            resp->has_intent = 1u;
            resp->intent_kind = det.kind;
            resp->intent_target = det.target;
            resp->intent_risk = det.risk;
            resp->progress_pct = 100u;
            resp->status = svc->shed.state == MS_RESIDENT ? AURA_SVC_OK_DET : AURA_SVC_OK_FALLBACK;
            aura_svc_copy_text(resp, det.preview, 24u);
            svc->completed_reqs++;
            return;
        }

        /* Step 2: Model path requires resident + authenticated model and allow_model flag. */
        if (!(req->flags & 1u) || svc->shed.state != MS_RESIDENT || !svc->model_authenticated || !model_fn) {
            resp->status = AURA_SVC_OK_FALLBACK;
            resp->progress_pct = 100u;
            aura_svc_copy_text(resp, "Deterministic fallback", 22u);
            svc->completed_reqs++;
            return;
        }

        char mtext[AURA_SVC_TEXT_MAX] = {0};
        size_t mlen = 0;
        struct aura_intent prop;
        for (size_t i = 0; i < sizeof(prop); ++i) ((uint8_t *)&prop)[i] = 0;
        int has_prop = 0;
        int mrc = model_fn(model_ctx, req, mtext, sizeof(mtext), &mlen, &prop, &has_prop);
        if (mrc == AURA_SVC_CANCELLED || svc->cancelled_req_id == req->req_id) {
            resp->status = AURA_SVC_CANCELLED;
            aura_svc_copy_text(resp, "Cancelled", 9u);
            return;
        }
        if (mrc == AURA_SVC_TIMEOUT) {
            resp->status = AURA_SVC_TIMEOUT;
            aura_svc_copy_text(resp, "Timed out", 9u);
            return;
        }
        if (mrc != 0) {
            resp->status = AURA_SVC_OK_FALLBACK;
            aura_svc_copy_text(resp, "Model error fallback", 20u);
            return;
        }

        /* Step 3: Untrusted model proposal must independently pass aura_validate and risk <= S2. */
        if (has_prop) {
            if (!aura_validate(&prop, svc->caps) || prop.status != AS_ACTIONABLE || prop.risk > 2u) {
                svc->rejected_proposals++;
                resp->has_intent = 0u;
                resp->status = AURA_SVC_REJECTED;
                aura_svc_copy_text(resp, "Rejected unsafe proposal", 24u);
                return;
            }
            resp->has_intent = 1u;
            resp->intent_kind = prop.kind;
            resp->intent_target = prop.target;
            resp->intent_risk = prop.risk;
        }
        resp->status = AURA_SVC_OK_MODEL;
        resp->progress_pct = 100u;
        aura_svc_copy_text(resp, mtext, mlen);
        svc->completed_reqs++;
        return;
    }

    default:
        resp->status = AURA_SVC_E_BAD_REQ;
        return;
    }
}

#endif /* AURORA_AURA_INFER_SVC_H */
