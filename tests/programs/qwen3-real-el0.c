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

#define SYS_TICKS 5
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
static int verify_piece(uint32_t token, uint8_t *piece, size_t capacity)
{
    uint64_t object = 1;
    struct model_info info;
    if (sc(SYS_MODEL, MODEL_INFO, (i64)object, (i64)&info, 0, 0) != 0)
        return Q3M_E_NOENT;
    int special = 0;
    int count = q3p_read_piece(model_read, &object, info.size, token, piece, capacity, &special);
    if (count < 0) return count;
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
    quit(0);
}
