/* tests/kernel-host/qwen3_full_test.c - host & real-weight test for kernel/include/qwen3_full.h */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <time.h>
#include <math.h>
#include <qwen3_full.h>

static int passed, failed;
#define CHECK(name, cond) do { if (cond) passed++; else { failed++; printf("  FAIL: %s (line %d)\n", name, __LINE__); } } while (0)

struct file_ctx {
    FILE *fp;
    uint64_t size;
};

static int64_t file_rd(void *ctx, uint64_t off, uint8_t *buf, uint64_t len)
{
    struct file_ctx *fc = (struct file_ctx *)ctx;
    if (!fc || !fc->fp || len == 0 || len > Q3M_CHUNK || off > fc->size || len > fc->size - off)
        return -1;
    if (fseeko(fc->fp, (off_t)off, SEEK_SET) != 0) return -1;
    size_t n = fread(buf, 1, (size_t)len, fc->fp);
    return n == (size_t)len ? (int64_t)n : -1;
}

static uint64_t now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static void put_le16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put_le32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static void put_le64(uint8_t *p, uint64_t v) { put_le32(p, (uint32_t)v); put_le32(p + 4, (uint32_t)(v >> 32)); }

struct mem_ctx {
    uint8_t *buf;
    uint64_t size;
};

static int64_t mem_rd(void *ctx, uint64_t off, uint8_t *dst, uint64_t len)
{
    struct mem_ctx *mc = (struct mem_ctx *)ctx;
    if (!mc || len == 0 || len > Q3M_CHUNK || off > mc->size || len > mc->size - off) return -1;
    memcpy(dst, mc->buf + off, (size_t)len);
    return (int64_t)len;
}

static void test_synthetic(struct q3f_arena *a, uint32_t version)
{
    /* 1-layer tied model: vocab=4, hidden=4, inter=4, heads=2, kv_heads=1, head_dim=2, 13 tensors */
    static uint8_t img[4096];
    memset(img, 0, sizeof(img));
    const uint32_t nt = 13;
    uint64_t cursor = Q3M_V2_HDR_SIZE + (uint64_t)nt * Q3M_ENTRY_SIZE;
    static const struct { uint16_t layer, role; uint32_t rows, cols; int32_t shift; int8_t fill; } specs[13] = {
        { Q3M_GLOBAL_LAYER, Q3M_T_EMBED, 4, 4, 0, 1 },
        { Q3M_GLOBAL_LAYER, Q3M_T_FINAL_NORM, 1, 4, 0, 1 },
        { 0, Q3M_T_INPUT_NORM, 1, 4, 0, 1 },
        { 0, Q3M_T_WQ, 4, 4, 2, 1 },
        { 0, Q3M_T_WK, 2, 4, 2, 1 },
        { 0, Q3M_T_WV, 2, 4, 2, 1 },
        { 0, Q3M_T_Q_NORM, 1, 2, 0, 1 },
        { 0, Q3M_T_K_NORM, 1, 2, 0, 1 },
        { 0, Q3M_T_WO, 4, 4, 2, 1 },
        { 0, Q3M_T_POST_ATTN_NORM, 1, 4, -1, 1 }, /* negative shift = 2.0 */
        { 0, Q3M_T_WGATE, 4, 4, 2, 1 },
        { 0, Q3M_T_WUP, 4, 4, 2, 1 },
        { 0, Q3M_T_WDOWN, 4, 4, 2, 1 },
    };
    for (uint32_t i = 0; i < nt; ++i) {
        uint8_t *e = img + Q3M_V2_HDR_SIZE + i * Q3M_ENTRY_SIZE;
        uint64_t sz = (uint64_t)specs[i].rows * specs[i].cols;
        put_le16(e + 0, specs[i].layer);
        put_le16(e + 2, specs[i].role);
        put_le32(e + 4, specs[i].rows);
        put_le32(e + 8, specs[i].cols);
        uint32_t param = (uint32_t)specs[i].shift;
        if (version == 3) {
            int bf16 = specs[i].role != Q3M_T_EMBED;
            param = bf16 ? Q3M_STORAGE_BF16 : Q3M_STORAGE_ROW_I8_F32;
            sz = bf16 ? sz * 2u : sz + specs[i].rows * 4u;
        }
        put_le32(e + 12, param);
        put_le64(e + 16, cursor);
        put_le64(e + 24, sz);
        if (version == 3 && param == Q3M_STORAGE_BF16) {
            for (uint64_t j = 0; j < sz; j += 2)
                put_le16(img + cursor + j, 0x3f80);
            cursor += sz;
            continue;
        }
        if (version == 3) {
            for (uint32_t row = 0; row < specs[i].rows; ++row)
                put_le32(img + cursor + row * 4u, row == 2 ? 0x40800000 : 0x3e800000);
            memset(img + cursor + 16, 2, 16);
            memset(img + cursor + 24, 1, 4);
            cursor += sz;
            continue;
        }
        memset(img + cursor, (uint8_t)specs[i].fill, (size_t)sz);
        if (specs[i].role == Q3M_T_EMBED) {
            /* Make token 2 embedding highest so greedy argmax picks 2 */
            memset(img + cursor + 8, 4, 4);
        }
        cursor += sz;
    }
    memcpy(img, version == 3 ? "AURQ3V3" : "AURQ3V2", 8);
    put_le32(img + 8, version);
    put_le32(img + 12, 4);
    put_le32(img + 16, 4);
    put_le32(img + 20, 4);
    put_le32(img + 24, 1);
    put_le32(img + 28, 2);
    put_le32(img + 32, 2);
    put_le32(img + 36, nt);
    put_le64(img + 40, cursor);
    put_le32(img + 48, 1);
    put_le32(img + 52, Q3M_TIED_EMBED);

    struct mem_ctx mc = { img, cursor };
    CHECK("load synthetic packed model index", q3f_load_index(a, mem_rd, &mc, cursor) == Q3M_OK);
    uint32_t next = 99;
#ifdef Q3F_TWO_POSITION
    CHECK("position one requires a completed position zero",
          q3f_forward_token(a, mem_rd, &mc, 0, 1, &next) == Q3M_E_BOUNDS);
#endif
    CHECK("forward pos 0 succeeds", q3f_forward_token(a, mem_rd, &mc, 0, 0, &next) == Q3M_OK && next == 2);
#ifndef Q3F_SINGLE_POSITION
    CHECK("forward pos 1 succeeds", q3f_forward_token(a, mem_rd, &mc, next, 1, &next) == Q3M_OK && next == 2);
#else
    int silu_close = 1;
    for (int i = -2000; i <= 2000; ++i) {
        float x = (float)i / 100.0f;
        if (fabsf(q3f_silu(x) - x / (1.0f + expf(-x))) > 0.000004f) silu_close = 0;
    }
    CHECK("freestanding SiLU matches the libm reference within 4e-6", silu_close);
#endif
#ifdef Q3F_TWO_POSITION
    /* Both cached and live V must contribute. Start with the same token, then
     * perturb only the cached token's V along one channel; observe the residual. */
    float unchanged[4];
    CHECK("reference pos-one state", q3f_forward_token(a, mem_rd, &mc, 2, 1, NULL) == Q3M_OK);
    memcpy(unchanged, a->x, sizeof(unchanged));
    a->history[0][Q3F_MAX_KV_DIM] += 1.0f;
    CHECK("prior token influences second residual", q3f_forward_token(a, mem_rd, &mc, 2, 1, NULL) == Q3M_OK &&
          fabsf(a->x[0] - unchanged[0]) > 1e-4f);
    CHECK("bad restart invalidates prior history",
          q3f_forward_token(a, mem_rd, &mc, 999, 0, NULL) == Q3M_E_NOENT &&
          q3f_forward_token(a, mem_rd, &mc, 2, 1, NULL) == Q3M_E_BOUNDS);
#endif
#ifdef Q3F_THREE_POSITION
    CHECK("position two accepts completed prefix", q3f_forward_token(a, mem_rd, &mc, 2, 2, NULL) == Q3M_OK);
    float third = a->x[0];
    for (unsigned t = 0; t < 2; ++t) {
        uint16_t *value = &a->history[0][(2 * t + 1) * Q3F_MAX_KV_DIM];
        uint16_t saved = *value;
        *value = 0x4120;
        CHECK("each historical V contributes to third residual", q3f_forward_token(a, mem_rd, &mc, 2, 2, NULL) == Q3M_OK &&
              fabsf(a->x[0] - third) > 1e-4f);
        *value = saved;
    }
    CHECK("failed position-one replay invalidates position two",
          q3f_forward_token(a, mem_rd, &mc, 999, 1, NULL) == Q3M_E_NOENT &&
          q3f_forward_token(a, mem_rd, &mc, 2, 2, NULL) == Q3M_E_BOUNDS);
#endif
    CHECK("out-of-bounds pos rejected", q3f_forward_token(a, mem_rd, &mc, 0, Q3F_MAX_CTX, &next) == Q3M_E_BOUNDS);

    if (version == 3) {
        put_le32(img + a->embed.offset, 0x7f800000);
        CHECK("nonfinite row scale rejected", q3f_forward_token(a, mem_rd, &mc, 0, 0, &next) == Q3M_E_FORMAT);
        put_le32(img + Q3M_V2_HDR_SIZE + Q3M_ENTRY_SIZE + 12, Q3M_STORAGE_ROW_I8_F32);
        CHECK("normalization gain requires BF16 storage", q3f_load_index(a, mem_rd, &mc, cursor) == Q3M_E_FORMAT);
    }
}

static void test_v3_atomic_selection(void)
{
    enum { COLS = 3072 };
    uint8_t data[8 + 2 * COLS], scratch[Q3M_CHUNK];
    float x[COLS];
    for (unsigned i = 0; i < COLS; ++i) x[i] = 1.0f;
    put_le32(data, 0x3f800000);
    put_le32(data + 4, 0x3f800000);
    memset(data + 8, 1, COLS);
    memset(data + 8 + COLS, 2, COLS);
    struct q3m_tensor_desc d = { .rows = 2, .cols = COLS, .bytes = sizeof data,
                                 .storage = Q3M_STORAGE_ROW_I8_F32 };
    struct mem_ctx mc = { data, 8 + COLS };
    uint32_t id = 99;
    float score = -99.0f;
    CHECK("failed vocabulary read after one score publishes neither result",
          q3f_v3_scores(&d, mem_rd, &mc, scratch, x, NULL, &id, &score) == Q3M_E_READ &&
          id == 99 && score == -99.0f);

    mc.size = sizeof data;
    data[sizeof data - 1] = 128;
    id = 99;
    score = -99.0f;
    CHECK("invalid final vocabulary row publishes neither result",
          q3f_v3_scores(&d, mem_rd, &mc, scratch, x, NULL, &id, &score) == Q3M_E_FORMAT &&
          id == 99 && score == -99.0f);

    data[sizeof data - 1] = 2;
    CHECK("complete vocabulary scan publishes the winning ID and score",
          q3f_v3_scores(&d, mem_rd, &mc, scratch, x, NULL, &id, &score) == Q3M_OK &&
          id == 1 && score == 2 * COLS);
}

static void test_bf16_wide_row(void)
{
    enum { WIDTH = 3072 };
    uint8_t data[WIDTH * 2], scratch[Q3M_CHUNK];
    float x[WIDTH], result = 0.0f;
    for (unsigned i = 0; i < WIDTH; ++i) {
        put_le16(data + i * 2u, 0x3f80);
        x[i] = 1.0f;
    }
    struct mem_ctx mc = { data, sizeof data };
    struct q3m_tensor_desc d = { .rows = 1, .cols = WIDTH, .bytes = sizeof data,
                                 .storage = Q3M_STORAGE_BF16 };
    CHECK("BF16 down projection streams a 6144-byte row across reads",
          q3f_matvec(&d, mem_rd, &mc, scratch, x, &result) == Q3M_OK && result == WIDTH);
    put_le16(data + WIDTH * 2u - 2u, 0x7f80);
    CHECK("malformed BF16 value after the first read rejected",
          q3f_matvec(&d, mem_rd, &mc, scratch, x, &result) == Q3M_E_FORMAT);
}

int main(int argc, char **argv)
{
    struct q3f_arena *a = (struct q3f_arena *)calloc(1, sizeof(*a));
    if (!a) return 2;

#ifdef Q3F_COMPACT_HISTORY
#ifdef Q3F_THREE_POSITION
    static uint16_t slabs[4][Q3F_HISTORY_SLAB_BYTES / sizeof(uint16_t)];
#elif defined(Q3F_GEN5)
    static uint8_t slabs[4][Q3F_HISTORY_SLAB_BYTES];
#else
    static float slabs[4][Q3F_HISTORY_SLAB_BYTES / sizeof(float)];
#endif
    for (unsigned i = 0; i < 4; ++i) a->history[i] = slabs[i];
    int accurate = 1;
    for (int i = 0; i < 10400; ++i) {
        float x = -(float)i / 100.0f;
        if (fabsf(q3f_softmax_exp(x) - expf(x)) > 2e-7f) accurate = 0;
    }
    CHECK("compact softmax exponential agrees with libm", accurate);
    float vector[128];
    for (unsigned i = 0; i < 128; ++i) vector[i] = i < 64 ? 1.0f : 0.0f;
    q3f_rope_head(vector, 128, 1, 1000000.0f);
    accurate = 1;
    for (unsigned i = 0; i < 64; ++i) {
        float angle = 1.0f / powf(1000000.0f, (float)i / 64.0f);
        if (fabsf(vector[i] - cosf(angle)) > 2e-7f ||
            fabsf(vector[i+64] - sinf(angle)) > 2e-7f) accurate = 0;
    }
    CHECK("position-one RoPE matches libm across 64 frequencies", accurate);
#endif
#ifdef Q3F_THREE_POSITION
    _Static_assert(sizeof(slabs) == 4u * 56u * 1024u, "four 56 KiB slabs");
    uint16_t packed = 0;
    CHECK("BF16 tie rounds to even", !q3f_pack_history(q3f_float_bits(0x3f808000), &packed) && packed == 0x3f80 &&
          !q3f_pack_history(q3f_float_bits(0x3f818000), &packed) && packed == 0x3f82);
    CHECK("BF16 cache overflow rejected", q3f_pack_history(q3f_float_bits(0x7f7fffff), &packed) == Q3M_E_FORMAT);
    for (unsigned i = 0; i < 128; ++i) vector[i] = i < 64 ? 1.0f : 0.0f;
    q3f_rope_head(vector, 128, 2, 1000000.0f);
    accurate = 1;
    for (unsigned i = 0; i < 64; ++i) {
        float angle = 2.0f / powf(1000000.0f, (float)i / 64.0f);
        if (fabsf(vector[i] - cosf(angle)) > 2e-7f ||
            fabsf(vector[i+64] - sinf(angle)) > 2e-7f) accurate = 0;
    }
    CHECK("position-two RoPE matches libm across 64 frequencies", accurate);
#endif
#ifdef Q3F_GEN5
    _Static_assert(sizeof(slabs) == 4u * Q3F_HISTORY_SLAB_BYTES && Q3F_HISTORY_SLAB_BYTES <= 65536u, "four <=64 KiB int8 slabs");
    float kv_src[Q3F_MAX_KV_DIM];
    uint8_t kv_dst[Q3F_INT8_VEC_BYTES];
    for (unsigned i = 0; i < Q3F_MAX_KV_DIM; ++i) kv_src[i] = ((int)(i % 17) - 8) * 0.25f;
    CHECK("int8 per-head KV pack succeeds", q3f_pack_int8_vec(kv_src, Q3F_MAX_KV_DIM, kv_dst) == Q3M_OK);
    float tmp_h[128];
    const float *got_h = q3f_history_head_i8(kv_dst, 0, 1, 0, 2, 128, kv_src, tmp_h);
    float max_kv_err = 0.0f;
    for (unsigned d = 0; d < 128; ++d) {
        float e = fabsf(got_h[d] - kv_src[2u * 128u + d]);
        if (e > max_kv_err) max_kv_err = e;
    }
    CHECK("int8 per-head KV dequant error < 0.03", max_kv_err < 0.03f);
    kv_src[5] = NAN;
    CHECK("int8 KV pack rejects NaN", q3f_pack_int8_vec(kv_src, Q3F_MAX_KV_DIM, kv_dst) == Q3M_E_FORMAT);
    for (uint32_t p = 3; p <= 4; ++p) {
        for (unsigned i = 0; i < 128; ++i) vector[i] = i < 64 ? 1.0f : 0.0f;
        q3f_rope_head(vector, 128, p, 1000000.0f);
        accurate = 1;
        for (unsigned i = 0; i < 64; ++i) {
            float angle = (float)p / powf(1000000.0f, (float)i / 64.0f);
            if (fabsf(vector[i] - cosf(angle)) > 5e-7f ||
                fabsf(vector[i+64] - sinf(angle)) > 5e-7f) accurate = 0;
        }
        CHECK("position-3/4 RoPE matches libm across 64 frequencies", accurate);
    }
#endif
    test_synthetic(a, 2);
    test_synthetic(a, 3);
    test_bf16_wide_row();
    test_v3_atomic_selection();

    if (argc > 1) {
        FILE *fp = fopen(argv[1], "rb");
        CHECK("open real packed Qwen3 model", fp != NULL);
        if (fp) {
            fseeko(fp, 0, SEEK_END);
            uint64_t fsize = (uint64_t)ftello(fp);
            struct file_ctx fc = { fp, fsize };
            uint64_t t0 = now_ns();
            int rc = q3f_load_index(a, file_rd, &fc, fsize);
            uint64_t t1 = now_ns();
            CHECK("real Qwen3-0.6B index loaded", rc == Q3M_OK);
            CHECK("real Qwen3-0.6B dims match", a->hdr.hidden_dim == 1024 && a->hdr.num_layers == 28 && a->hdr.vocab_size == 151936);
            printf("qwen3_full: arena=%.2f MiB index_load_ms=%.2f layers=%u hidden=%u inter=%u vocab=%u\n",
                   (double)sizeof(*a) / (1024.0 * 1024.0), (double)(t1 - t0) / 1e6,
                   a->hdr.num_layers, a->hdr.hidden_dim, a->hdr.intermediate_dim, a->hdr.vocab_size);

            /* Prompt tokens passed after argv[1], or default BOS/sample */
            uint32_t prompt[16];
            int plen = 0;
            for (int i = 2; i < argc && plen < 16; ++i) prompt[plen++] = (uint32_t)strtoul(argv[i], NULL, 10);
            if (plen == 0) { prompt[0] = 785; prompt[1] = 6722; prompt[2] = 315; prompt[3] = 9625; prompt[4] = 374; plen = 5; }

            uint32_t next = 0;
            uint64_t tp0 = now_ns();
            for (int p = 0; p < plen; ++p) {
                rc = q3f_forward_token(a, file_rd, &fc, prompt[p], (uint32_t)p, (p + 1 == plen) ? &next : NULL);
                CHECK("prefill token ok", rc == Q3M_OK);
            }
            uint64_t tp1 = now_ns();
            printf("qwen3_full: prefill %d tokens in %.1f ms -> first generated token=%u\n",
                   plen, (double)(tp1 - tp0) / 1e6, next);
            printf("qwen3_full: first logit=%.9g\n", (double)a->last_logit);

            uint32_t gen[8];
            gen[0] = next;
            uint64_t td0 = now_ns();
            int gcount = 1;
            for (int step = 1; step < 5 && (unsigned)(plen + step - 1) < Q3F_MAX_CTX; ++step) {
                rc = q3f_forward_token(a, file_rd, &fc, gen[step - 1], (uint32_t)(plen + step - 1), &next);
                CHECK("decode token ok", rc == Q3M_OK);
                if (step == 1) printf("qwen3_full: second token=%u logit=%.9g\n", next, (double)a->last_logit);
                if (step == 2) printf("qwen3_full: third token=%u logit=%.9g\n", next, (double)a->last_logit);
                printf("qwen3_full: step=%d token=%u logit=%.9g\n", step, next, (double)a->last_logit);
                gen[gcount++] = next;
            }
            uint64_t td1 = now_ns();
            double decode_s = (double)(td1 - td0) / 1e9;
            printf("qwen3_full: decode %d tokens in %.2f s (%.2f tok/s):", gcount - 1, decode_s, (gcount - 1) / decode_s);
            for (int i = 0; i < gcount; ++i) printf(" %u", gen[i]);
            printf("\n");
            fclose(fp);
        }
    }

    free(a);
    printf("qwen3_full: %d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
