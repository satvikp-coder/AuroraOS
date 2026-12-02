#include "common.h"
#include <uvlayout.h>
#ifdef Q3F_EL0_NEON
#include "qwen3_el0_neon.h"
#endif
#include <qwen3_full.h>
#include <qwen3_pieces.h>
#ifdef Q3F_CHECK_PROMPT
#include <qwen3_ascii_prompt.h>
#endif
#ifdef AURORA_QWEN_SVC_BRIDGE
#include <aura_infer_svc.h>
#include <broker_policy.h>
#endif

#define SYS_GETPID 3
#define SYS_TICKS 5
#define SYS_SEND 6
#define SYS_RECV 7
#define SYS_MEM 10
#define SYS_MODEL 11
#define MEM_GROW 1
#define MEM_SHRINK 2
#define MODEL_INFO 1
#define MODEL_READ 2
#define MODEL_READ_BATCH 3

struct model_info { uint64_t size; uint32_t kind, reserved; char name[32]; uint8_t digest[32]; };

#ifdef Q3F_CANCEL_TEST
static uint64_t cancellation_offset, vocabulary_end;
static int cancelled;
#endif
static uint64_t io_ticks, io_calls, io_bytes;
static uint8_t *io_cache;
static uint64_t io_cache_obj = UINT64_MAX, io_cache_off, io_cache_len;
#define IO_CACHE_BYTES 49152u
_Static_assert(((sizeof(struct q3f_arena) + USER_PAGE_BYTES - 1u) / USER_PAGE_BYTES) +
               (IO_CACHE_BYTES / USER_PAGE_BYTES) <= USER_HEAP_MAX_PAGES,
               "arena plus 48 KiB io_cache fits the ordinary EL0 heap");

static void copy_bytes(uint8_t *dst, const uint8_t *src, uint64_t n)
{
    while (n && (((uintptr_t)dst | (uintptr_t)src) & 7u) == 0 && n >= 8u) {
        *(uint64_t *)dst = *(const uint64_t *)src;
        dst += 8u; src += 8u; n -= 8u;
    }
    for (uint64_t i = 0; i < n; ++i) dst[i] = src[i];
}

static int64_t model_read(void *ctx, uint64_t off, uint8_t *buf, uint64_t len)
{
#ifdef Q3F_CANCEL_TEST
    if (cancellation_offset && off >= cancellation_offset && off < vocabulary_end) {
        cancelled = 1;
        return -1;
    }
#endif

    uint64_t obj = *(uint64_t *)ctx;
    if (len == 0) return -1;
    if (!io_cache) {
        u64 t0 = (u64)sc(SYS_TICKS, 0, 0, 0, 0, 0);
        int64_t r = sc(SYS_MODEL, MODEL_READ, (i64)obj, (i64)off, (i64)buf, (i64)len);
        io_ticks += (u64)sc(SYS_TICKS, 0, 0, 0, 0, 0) - t0;
        io_calls++;
        if (r > 0) io_bytes += (uint64_t)r;
        return r;
    }
    if (obj == io_cache_obj && off >= io_cache_off &&
        off - io_cache_off < io_cache_len) {
        uint64_t avail = io_cache_len - (off - io_cache_off);
        if (avail >= len) {
            copy_bytes(buf, io_cache + (off - io_cache_off), len);
            return (int64_t)len;
        }
        copy_bytes(buf, io_cache + (off - io_cache_off), avail);
        uint64_t next_off = off + avail;
        uint64_t rem = len - avail;
        u64 t0 = (u64)sc(SYS_TICKS, 0, 0, 0, 0, 0);
        int64_t got = sc(SYS_MODEL, MODEL_READ_BATCH, (i64)obj, (i64)next_off, (i64)io_cache, (i64)IO_CACHE_BYTES);
        io_ticks += (u64)sc(SYS_TICKS, 0, 0, 0, 0, 0) - t0;
        io_calls++;
        if (got <= 0) return got == 0 ? (int64_t)avail : got;
        io_bytes += (uint64_t)got;
        io_cache_off = next_off;
        io_cache_len = (uint64_t)got;
        uint64_t take = (uint64_t)got < rem ? (uint64_t)got : rem;
        copy_bytes(buf + avail, io_cache, take);
        return (int64_t)(avail + take);
    }
    u64 t0 = (u64)sc(SYS_TICKS, 0, 0, 0, 0, 0);
    int64_t got = sc(SYS_MODEL, MODEL_READ_BATCH, (i64)obj, (i64)off, (i64)io_cache, (i64)IO_CACHE_BYTES);
    io_ticks += (u64)sc(SYS_TICKS, 0, 0, 0, 0, 0) - t0;
    io_calls++;
    if (got <= 0) return got;
    io_bytes += (uint64_t)got;
    io_cache_obj = obj;
    io_cache_off = off;
    io_cache_len = (uint64_t)got;
    uint64_t take = (uint64_t)got < len ? (uint64_t)got : len;
    copy_bytes(buf, io_cache, take);
    return (int64_t)take;

}

_Static_assert(sizeof(struct q3f_arena) <= USER_HEAP_MAX_PAGES * USER_PAGE_BYTES,
               "compact arena fits the ordinary EL0 heap");

#ifdef Q3F_CHECK_PIECES
#ifdef AURORA_QWEN_SVC_BRIDGE
static char qwen_decoded[AURA_SVC_TEXT_MAX];
static size_t qwen_decoded_len;
#endif

static int verify_piece(uint32_t token, uint8_t *piece, size_t capacity)
{
    uint64_t object = 1;
    struct model_info info;
    if (sc(SYS_MODEL, MODEL_INFO, (i64)object, (i64)&info, 0, 0) != 0)
        return Q3M_E_NOENT;
    int special = 0;
    int count = q3p_read_piece(model_read, &object, info.size, token, piece, capacity, &special);
    if (count < 0) return count;
#ifdef AURORA_QWEN_SVC_BRIDGE
    for (int i = 0; i < count && qwen_decoded_len < sizeof(qwen_decoded); ++i)
        qwen_decoded[qwen_decoded_len++] = (char)piece[i];
#endif
    uint32_t hash = UINT32_C(2166136261);
    for (int i = 0; i < count; ++i) hash = (hash ^ piece[i]) * UINT32_C(16777619);
    sayn("qwen-real: piece token ", token);
    sayn("qwen-real: piece bytes ", (uint64_t)count);
    sayn("qwen-real: piece special ", (uint64_t)special);
    sayn("qwen-real: piece hash ", hash);
    return Q3M_OK;
}
#endif

#ifdef Q3F_CHECK_PROMPT
static int load_prompt(uint32_t tokens[2])
{
    const uint64_t prompt = 3;
    uint64_t merges = 2;
    struct model_info text_info, merge_info;
    if (sc(SYS_MODEL, MODEL_INFO, (i64)prompt, (i64)&text_info, 0, 0) != 0 ||
        sc(SYS_MODEL, MODEL_INFO, (i64)merges, (i64)&merge_info, 0, 0) != 0)
        return Q3M_E_NOENT;
    uint8_t text[64];
    if (!text_info.size || text_info.size > sizeof(text)) return Q3M_E_BOUNDS;
    if (sc(SYS_MODEL, MODEL_READ, (i64)prompt, 0, (i64)text, (i64)text_info.size) != (i64)text_info.size)
        return Q3M_E_READ;
    int count = q3p_encode_ascii(model_read, &merges, merge_info.size, text, (size_t)text_info.size, tokens, 2);
    if (count < 0) return count;
    if (count != 2) return Q3M_E_DIMS;
    for (int i = 0; i < count; ++i) sayn("qwen-real: prompt token ", tokens[i]);
    return Q3M_OK;
}
#endif

#ifdef AURORA_QWEN_SVC_BRIDGE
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

struct qwen_svc_ctx {
    const char *decoded;
    size_t decoded_len;
    int forge_s3;
};

static int qwen_svc_model_cb(void *ctx,
                             const struct aura_svc_req *req,
                             char *out_text,
                             size_t out_cap,
                             size_t *out_len,
                             struct aura_intent *out_proposal,
                             int *out_has_proposal)
{
    const struct qwen_svc_ctx *q = (const struct qwen_svc_ctx *)ctx;
    (void)req;
    if (q->forge_s3) {
        struct aura_caps c = { .pages = 1 };
        aura_parse("open home", 9, &c, out_proposal);
        out_proposal->risk = 3;
        *out_has_proposal = 1;
        return 0;
    }
    size_t n = q->decoded_len;
    if (n > out_cap) n = out_cap;
    copy_bytes((uint8_t *)out_text, (const uint8_t *)q->decoded, n);
    *out_len = n;
    *out_has_proposal = 0;
    return 0;
}

static void svc_ipc_roundtrip(i64 my_pid,
                              struct aura_svc_state *svc,
                              struct qwen_svc_ctx *ctx,
                              const struct aura_svc_req *req,
                              struct aura_svc_resp *out_resp)
{
    if (sc(SYS_SEND, my_pid, (i64)req, (i64)sizeof(*req), 0, 0) != 0) quit(2);
    struct aura_svc_req rx_req;
    u64 from_pid = 0;
    memset(&rx_req, 0, sizeof(rx_req));
    if (sc_recv(&rx_req, sizeof(rx_req), 0, &from_pid) != (i64)sizeof(rx_req) || from_pid != (u64)my_pid)
        quit(2);
    struct aura_svc_resp resp;
    aura_svc_handle(svc, &rx_req, qwen_svc_model_cb, ctx, 0, 0, &resp);
    if (sc(SYS_SEND, my_pid, (i64)&resp, (i64)sizeof(resp), 0, 0) != 0) quit(2);
    memset(out_resp, 0, sizeof(*out_resp));
    if (sc_recv(out_resp, sizeof(*out_resp), 0, &from_pid) != (i64)sizeof(*out_resp) || from_pid != (u64)my_pid)
        quit(2);
}

static void run_qwen_svc_bridge(void)
{
#ifndef Q3F_CHECK_PIECES
    quit(2);
#else
    if (qwen_decoded_len == 0) quit(2);
    i64 my_pid = sc(SYS_GETPID, 0, 0, 0, 0, 0);
    if (my_pid <= 0) quit(2);

    struct aura_caps caps = { .pages = 1, .timer = 1, .notes = 1, .calculator = 1, .files = 1 };
    struct aura_svc_state svc;
    aura_svc_init(&svc, &caps, 1024u * 1024u, 256u * 1024u, 1u);
    if (ms_try_load(&svc.shed, 10u * 1024u * 1024u, 4u * 1024u * 1024u) != MS_OK) quit(2);

    struct bp_env env = {
        .caps = &caps, .lookup = el0_lookup,
        .nav_service = 1, .timer_service = 1, .review_path = 1, .passport = 1, .trail = 1
    };
    struct bp_replay replay;
    bp_replay_init(&replay);

    struct qwen_svc_ctx ctx = { .decoded = qwen_decoded, .decoded_len = qwen_decoded_len, .forge_s3 = 0 };
    struct aura_svc_req req;
    struct aura_svc_resp resp;

    /* (a) Deterministic command over SYS_IPC -> AURA_SVC_OK_DET + BP_ALLOW_NOW */
    memset(&req, 0, sizeof(req));
    req.req_id = 1; req.op = AURA_SVC_SUBMIT; req.len = 9; req.flags = 1;
    copy_bytes(req.prompt, (const uint8_t *)"open home", 9);
    svc_ipc_roundtrip(my_pid, &svc, &ctx, &req, &resp);
    if (resp.req_id != 1 || resp.status != AURA_SVC_OK_DET || !resp.has_intent || resp.intent_kind != AK_OPEN_SCREEN)
        quit(2);
    struct aura_intent parsed;
    aura_parse("open home", 9, &caps, &parsed);
    struct bp_request breq = { .pid = BP_SHELL_PID, .gen = 1, .nonce = 1, .intent = parsed };
    struct bp_result bres;
    bp_decide(&env, &replay, &breq, &bres);
    if (bres.decision != BP_ALLOW_NOW) quit(2);
    say("qwen-real: svc-bridge deterministic + broker PASS");

    /* (b) Real Qwen3-0.6B decoded text over SYS_IPC -> AURA_SVC_OK_MODEL, has_intent == 0 */
    memset(&req, 0, sizeof(req));
    req.req_id = 2; req.op = AURA_SVC_SUBMIT; req.len = (uint8_t)qwen_decoded_len; req.flags = 1;
    copy_bytes(req.prompt, (const uint8_t *)qwen_decoded, qwen_decoded_len);
    svc_ipc_roundtrip(my_pid, &svc, &ctx, &req, &resp);
    if (resp.req_id != 2 || resp.status != AURA_SVC_OK_MODEL || resp.has_intent ||
        resp.text_len != qwen_decoded_len)
        quit(2);
    for (size_t i = 0; i < qwen_decoded_len; ++i)
        if (resp.text[i] != qwen_decoded[i]) quit(2);
    say("qwen-real: svc-bridge model text PASS");

    /* (c) Forged S3 proposal rejection over SYS_IPC -> AURA_SVC_REJECTED, has_intent == 0 */
    ctx.forge_s3 = 1;
    req.req_id = 3;
    svc_ipc_roundtrip(my_pid, &svc, &ctx, &req, &resp);
    if (resp.req_id != 3 || resp.status != AURA_SVC_REJECTED || resp.has_intent)
        quit(2);
    say("qwen-real: svc-bridge S3 rejected PASS");

    /* (d) Memory-pressure shedding over SYS_IPC -> AURA_SVC_SHED -> MS_SHED fallback */
    memset(&req, 0, sizeof(req));
    req.req_id = 4; req.op = AURA_SVC_SHED;
    svc_ipc_roundtrip(my_pid, &svc, &ctx, &req, &resp);
    if (resp.req_id != 4 || resp.status != AURA_SVC_OK_FALLBACK ||
        resp.shed_state != MS_SHED || svc.shed.state != MS_SHED)
        quit(2);
    say("qwen-real: svc-bridge shed PASS");
#endif
}
#endif

void __attribute__((section(".text._start"))) _start(u64 mode)
{
    if (mode != 1) quit(3);
#ifdef Q3F_EL0_NEON
    if (q3f_el0_neon_smoke()) quit(3);
    say("qwen-real: NEON row-dot smoke passed");
#endif
    uint64_t object = 0;
    struct model_info info;
    i64 rc = sc(SYS_MODEL, MODEL_INFO, 0, (i64)&info, 0, 0);
    if (rc != 0) quit(4);
    const uint64_t arena_pages = (sizeof(struct q3f_arena) + USER_PAGE_BYTES - 1u) / USER_PAGE_BYTES;
    const uint64_t pages = arena_pages + (IO_CACHE_BYTES / USER_PAGE_BYTES);
    if (sc(SYS_MEM, MEM_GROW, (i64)pages, 0, 0, 0) != (i64)pages) {
        say("qwen-real: no memory for model arena");
        quit(3);
    }
    struct q3f_arena *arena = (void *)USER_HEAP_VA;
    io_cache = (uint8_t *)(USER_HEAP_VA + arena_pages * USER_PAGE_BYTES);
    sayn("qwen-real: arena bytes ", sizeof(*arena));
    uint32_t next = 0;
    int result = q3f_load_index(arena, model_read, &object, info.size);
    if (result == Q3M_OK && (arena->hdr.num_layers != 28 || arena->hdr.hidden_dim != 1024 ||
                            arena->hdr.intermediate_dim != 3072 || arena->hdr.vocab_size != 151936 ||
                            arena->hdr.num_heads != 16 ||
                            arena->hdr.num_kv_heads != 8 || arena->hdr.head_dim != 128))
        result = Q3M_E_DIMS;
#ifdef Q3F_COMPACT_HISTORY
    unsigned allocated = 0;
    while (result == Q3M_OK && allocated < 4) {
        /* BOUNDED_ALLOC encodes VMM_ATTR_NORMAL_RW (1) above the byte count. */
        i64 va = sc(SYS_MEM, 10, (1ULL << 48) | Q3F_HISTORY_SLAB_BYTES, 0, 0, 0);
        if (va <= 0) result = Q3M_E_BOUNDS;
        else arena->history[allocated++] = (void *)(uintptr_t)va;
    }
#endif
    if (result == Q3M_OK) {
        say("qwen-real: verified 28-layer model index");
        u64 start = (u64)sc(SYS_TICKS, 0, 0, 0, 0, 0);
#ifdef Q3F_CHECK_PROMPT
        uint32_t tokens[2];
        result = load_prompt(tokens);
        if (result == Q3M_OK)
            result = q3f_forward_token(arena, model_read, &object, tokens[0], 0, 0);
        if (result == Q3M_OK)
            result = q3f_forward_token(arena, model_read, &object, tokens[1], 1, &next);
#elif defined(Q3F_CANCEL_TEST)
        if (arena->lm_head.storage == Q3M_STORAGE_ROW_I8_F32) {
            const struct q3m_tensor_desc *head = &arena->lm_head;
            /* The fixture allows the first weight batch, then cancels.
             * Token zero's embedding uses the start of the same tensor. */
            cancellation_offset = head->offset + (uint64_t)4 * head->rows
                                + (Q3M_CHUNK / head->cols) * head->cols;
            vocabulary_end = head->offset + head->bytes;
            next = UINT32_MAX;
            arena->last_logit = -99.0f;
            result = q3f_forward_token(arena, model_read, &object, 0, 0, &next);
        } else {
            result = Q3M_E_FORMAT;
        }
#else
        result = q3f_forward_token(arena, model_read, &object, 151643, 0, &next);
#endif
        sayn("qwen-real: first elapsed ticks ", (u64)sc(SYS_TICKS, 0, 0, 0, 0, 0) - start);
        sayn("qwen-real: io ticks ", io_ticks);
        sayn("qwen-real: io calls ", io_calls);
        sayn("qwen-real: io kib ", io_bytes / 1024u);
    }
#ifdef Q3F_CHECK_PIECES
    if (result == Q3M_OK)
        result = verify_piece(next, arena->read_buf, sizeof(arena->read_buf));
#endif
    union { float value; uint32_t bits; } logit = { .value = arena->last_logit };
#ifdef Q3F_GEN5
    if (result == Q3M_OK) {
        uint32_t cur = next;
        for (uint32_t step = 1; step < Q3F_MAX_CTX; ++step) {
            if (cur == 151643u || cur == 151645u) break;
            uint32_t out_tok = 0;
            u64 s0 = (u64)sc(SYS_TICKS, 0, 0, 0, 0, 0);
            result = q3f_forward_token(arena, model_read, &object, cur, step, &out_tok);
            sayn("qwen-real: step elapsed ticks ", (u64)sc(SYS_TICKS, 0, 0, 0, 0, 0) - s0);
            if (result != Q3M_OK) break;
            union { float value; uint32_t bits; } score = { .value = arena->last_logit };
            if (step == 1u) {
                sayn("qwen-real: second token ", out_tok);
                sayn("qwen-real: second logit bits ", score.bits);
            } else if (step == 2u) {
                sayn("qwen-real: third token ", out_tok);
                sayn("qwen-real: third logit bits ", score.bits);
            }
            sayn("qwen-real: gen step ", step);
            sayn("qwen-real: gen token ", out_tok);
            sayn("qwen-real: gen logit bits ", score.bits);
#ifdef Q3F_CHECK_PIECES
            result = verify_piece(out_tok, arena->read_buf, sizeof(arena->read_buf));
            if (result != Q3M_OK) break;
#endif
            cur = out_tok;
        }
    }
    while (allocated) {
        if (sc(SYS_MEM, 11, (i64)arena->history[--allocated], 0, 0, 0) != 0) quit(3);
    }
#elif defined(Q3F_TWO_POSITION) || defined(Q3F_THREE_POSITION)
#ifndef Q3F_CHECK_PROMPT
    uint32_t second = 0;
    if (result == Q3M_OK) {
        u64 start = (u64)sc(SYS_TICKS, 0, 0, 0, 0, 0);
        result = q3f_forward_token(arena, model_read, &object, next, 1, &second);
        sayn("qwen-real: second elapsed ticks ", (u64)sc(SYS_TICKS, 0, 0, 0, 0, 0) - start);
#ifdef Q3F_CHECK_PIECES
        if (result == Q3M_OK)
            result = verify_piece(second, arena->read_buf, sizeof(arena->read_buf));
#endif
        if (result == Q3M_OK) {
            union { float value; uint32_t bits; } score = { .value = arena->last_logit };
            sayn("qwen-real: second token ", second);
            sayn("qwen-real: second logit bits ", score.bits);
        }
    }
#ifdef Q3F_THREE_POSITION
    if (result == Q3M_OK) {
        uint32_t third = 0;
        result = q3f_forward_token(arena, model_read, &object, second, 2, &third);
        if (result == Q3M_OK) {
            union { float value; uint32_t bits; } score = { .value = arena->last_logit };
            sayn("qwen-real: third token ", third);
            sayn("qwen-real: third logit bits ", score.bits);
#ifdef Q3F_CHECK_PIECES
            result = verify_piece(third, arena->read_buf, sizeof(arena->read_buf));
#endif
        }
    }
#endif
#endif
    while (allocated) {
        if (sc(SYS_MEM, 11, (i64)arena->history[--allocated], 0, 0, 0) != 0) quit(3);
    }
#endif
    if (sc(SYS_MEM, MEM_SHRINK, (i64)pages, 0, 0, 0) != 0) quit(3);
#ifdef Q3F_CANCEL_TEST
    if (cancelled && result == Q3M_E_READ && next == UINT32_MAX && logit.value == -99.0f) {
        say("qwen-real: cancelled vocabulary scan published no result");
        quit(0);
    }
#endif
    if (result != Q3M_OK) {
        sayn("qwen-real: forward rejected code ", (u64)(-result));
        quit(3);
    }
    sayn("qwen-real: next token ", next);
    sayn("qwen-real: logit bits ", logit.bits);
#ifdef AURORA_QWEN_SVC_BRIDGE
    run_qwen_svc_bridge();
#endif
    quit(0);
}
