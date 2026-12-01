/*
 * kernel/include/qwen3_full.h - Full-scale streamed Qwen3-0.6B inference runtime.
 *
 * Pure C11, no heap allocation, caller-supplied bounded arena (`struct q3f_arena`).
 * Streams every int8 weight tensor row-by-row from an AURQ3V2 image via `q3m_read_fn`
 * in <= Q3M_CHUNK (4096-byte) reads, supporting:
 *   - Qwen3-0.6B geometry: hidden=1024, inter=3072, layers=28, heads=16, kv_heads=8, head_dim=128, vocab=151936
 *   - Tied or untied LM head (Q3M_TIED_EMBED)
 *   - Per-tensor signed power-of-2 scale `shift` in [-15, 31] (`q * 2^(-shift)`)
 *   - RMSNorm (input_layernorm, post_attention_layernorm, q_norm, k_norm, final_norm)
 *   - RoPE (theta = 1,000,000) + GQA (num_heads / num_kv_heads) + KV-cache
 *   - SwiGLU MLP (silu(gate) * up -> down)
 *   - Streamed greedy argmax over full vocabulary
 */
#ifndef AURORA_QWEN3_FULL_H
#define AURORA_QWEN3_FULL_H

#include <qwen3_model.h>
#if defined(Q3F_SINGLE_POSITION) + defined(Q3F_TWO_POSITION) + defined(Q3F_THREE_POSITION) + defined(Q3F_GEN5) > 1
#error "choose one compact Qwen3 profile"
#endif
#if defined(Q3F_TWO_POSITION) || defined(Q3F_THREE_POSITION) || defined(Q3F_GEN5)
#define Q3F_COMPACT_HISTORY
#endif
#if defined(Q3F_SINGLE_POSITION) || defined(Q3F_COMPACT_HISTORY)
#define Q3F_COMPACT
#else
#include <math.h>
#endif
#include <stddef.h>
#include <stdint.h>

#ifdef Q3F_COMPACT
#ifdef Q3F_GEN5
#define Q3F_MAX_CTX    5u
#elif defined(Q3F_THREE_POSITION)
#define Q3F_MAX_CTX    3u
#elif defined(Q3F_COMPACT_HISTORY)
#define Q3F_MAX_CTX    2u
#else
#define Q3F_MAX_CTX    1u
#endif
#define Q3F_HIDDEN     1024u
#define Q3F_INTER      3072u
#else
#define Q3F_MAX_CTX    32u
#define Q3F_HIDDEN     Q3M_MAX_HIDDEN
#define Q3F_INTER      Q3M_MAX_INTER
#endif
#define Q3F_MAX_Q_DIM  2048u  /* 16 * 128 */
#define Q3F_MAX_KV_DIM 1024u  /* 8 * 128 */

struct q3f_layer_descs {
    struct q3m_tensor_desc in_norm;
    struct q3m_tensor_desc q_proj;
    struct q3m_tensor_desc k_proj;
    struct q3m_tensor_desc v_proj;
    struct q3m_tensor_desc q_norm;
    struct q3m_tensor_desc k_norm;
    struct q3m_tensor_desc o_proj;
    struct q3m_tensor_desc post_norm;
    struct q3m_tensor_desc gate_proj;
    struct q3m_tensor_desc up_proj;
    struct q3m_tensor_desc down_proj;
};

struct q3f_arena {
    struct q3m_header hdr;
    struct q3m_tensor_desc embed;
    struct q3m_tensor_desc final_norm;
    struct q3m_tensor_desc lm_head;
    struct q3f_layer_descs layers[Q3M_MAX_LAYERS];

    float x[Q3F_HIDDEN];
    float xb[Q3M_MAX_HIDDEN];
    float xb2[Q3F_HIDDEN];
#ifndef Q3F_SINGLE_POSITION
    float q[Q3F_MAX_Q_DIM];
    float k[Q3F_MAX_KV_DIM];
#endif
    float v[Q3F_MAX_KV_DIM];
#ifndef Q3F_SINGLE_POSITION
    float att[Q3F_MAX_CTX];
#endif
    float hb[Q3F_INTER];
    float hb2[Q3F_INTER];
    float norm_w[Q3F_HIDDEN];
#ifndef Q3F_SINGLE_POSITION
    float q_norm_w[Q3M_MAX_HEAD_DIM];
    float k_norm_w[Q3M_MAX_HEAD_DIM];

#ifdef Q3F_COMPACT_HISTORY
    /* Four independent slabs, each holding seven layers. */
#ifdef Q3F_THREE_POSITION
    uint16_t *history[4];
#elif defined(Q3F_GEN5)
    uint8_t *history[4];
#else
    float *history[4];
#endif
    int history_ready;
#else
    /* KV cache: [layer][pos][kv_dim] */
    float k_cache[Q3M_MAX_LAYERS][Q3F_MAX_CTX][Q3F_MAX_KV_DIM];
    float v_cache[Q3M_MAX_LAYERS][Q3F_MAX_CTX][Q3F_MAX_KV_DIM];
#endif

#endif

    float last_logit;
    uint8_t read_buf[Q3M_CHUNK];
};

static inline float q3f_scale_for_shift(uint32_t raw_shift)
{
    int32_t s = (int32_t)raw_shift;
#ifdef Q3F_COMPACT
    return s < 0 ? (float)(UINT32_C(1) << (unsigned)-s) :
                   1.0f / (float)(UINT32_C(1) << (unsigned)s);
#else
    return ldexpf(1.0f, -s);
#endif
}

static inline int q3f_load_index(struct q3f_arena *a, q3m_read_fn rd, void *ctx, uint64_t total_bytes)
{
    if (!a || !rd) return Q3M_E_ARG;
#ifdef Q3F_COMPACT_HISTORY
    a->history_ready = 0;
#endif
    uint8_t hbuf[Q3M_V2_HDR_SIZE];
    int rc = q3m_read_exact(rd, ctx, 0, hbuf, Q3M_V2_HDR_SIZE);
    if (rc != Q3M_OK) return rc;
    rc = q3m_parse_header(hbuf, Q3M_V2_HDR_SIZE, total_bytes, &a->hdr);
    if (rc != Q3M_OK) return rc;
    if (a->hdr.version != 2u && a->hdr.version != 3u) return Q3M_E_VERSION;
    if (a->hdr.hidden_dim > Q3F_HIDDEN || a->hdr.intermediate_dim > Q3F_INTER)
        return Q3M_E_DIMS;
    if (a->hdr.num_heads * a->hdr.head_dim > Q3F_MAX_Q_DIM ||
        a->hdr.num_kv_heads * a->hdr.head_dim > Q3F_MAX_KV_DIM ||
        a->hdr.num_kv_heads == 0 ||
        (a->hdr.num_heads % a->hdr.num_kv_heads) != 0)
        return Q3M_E_DIMS;

#ifdef Q3F_COMPACT_HISTORY
    if (a->hdr.num_layers > 28 || 128u % a->hdr.head_dim) return Q3M_E_DIMS;
#endif
    rc = q3m_validate_packed_directory(&a->hdr, rd, ctx);
    if (rc != Q3M_OK) return rc;

    uint8_t *lp = (uint8_t *)a->layers;
    for (size_t i = 0; i < sizeof(a->layers); ++i) lp[i] = 0;

    int have_embed = 0, have_fnorm = 0, have_lm = 0;
    for (uint32_t i = 0; i < a->hdr.num_tensors; ++i) {
        struct q3m_tensor_desc d;
        rc = q3m_read_tensor_desc(&a->hdr, i, rd, ctx, &d);
        if (rc != Q3M_OK) return rc;
        if (d.layer == Q3M_GLOBAL_LAYER) {
            if (d.role == Q3M_T_EMBED) { a->embed = d; have_embed = 1; }
            else if (d.role == Q3M_T_FINAL_NORM) { a->final_norm = d; have_fnorm = 1; }
            else if (d.role == Q3M_T_LM_HEAD) { a->lm_head = d; have_lm = 1; }
        } else if (d.layer < a->hdr.num_layers) {
            struct q3f_layer_descs *L = &a->layers[d.layer];
            switch (d.role) {
            case Q3M_T_INPUT_NORM:     L->in_norm = d; break;
            case Q3M_T_WQ:             L->q_proj = d; break;
            case Q3M_T_WK:             L->k_proj = d; break;
            case Q3M_T_WV:             L->v_proj = d; break;
            case Q3M_T_Q_NORM:         L->q_norm = d; break;
            case Q3M_T_K_NORM:         L->k_norm = d; break;
            case Q3M_T_WO:             L->o_proj = d; break;
            case Q3M_T_POST_ATTN_NORM: L->post_norm = d; break;
            case Q3M_T_WGATE:          L->gate_proj = d; break;
            case Q3M_T_WUP:            L->up_proj = d; break;
            case Q3M_T_WDOWN:          L->down_proj = d; break;
            default: return Q3M_E_FORMAT;
            }
        }
    }
    if (!have_embed || !have_fnorm) return Q3M_E_FORMAT;
    if (a->hdr.flags & Q3M_TIED_EMBED) {
        a->lm_head = a->embed;
        a->lm_head.role = Q3M_T_LM_HEAD;
    } else if (!have_lm) {
        return Q3M_E_FORMAT;
    }
    return Q3M_OK;
}

static inline float q3f_float_bits(uint32_t bits)
{
    union { uint32_t bits; float value; } x = { .bits = bits };
    return x.value;
}

static inline int q3f_read_row(const struct q3m_tensor_desc *d, q3m_read_fn rd, void *ctx,
                              uint8_t *scratch, uint32_t row, float *out)
{
    uint32_t cols = d->cols;
    int bf16 = d->storage == Q3M_STORAGE_BF16;
    uint32_t bytes = cols * (bf16 ? 2u : 1u);
    if (row >= d->rows || !cols || bytes > Q3M_CHUNK) return Q3M_E_DIMS;
    uint64_t offset = d->offset + (uint64_t)row * bytes;
    float scale = 1.0f;
    if (d->storage == Q3M_STORAGE_ROW_I8_F32) {
        int rc = q3m_read_exact(rd, ctx, d->offset + (uint64_t)row * 4u, scratch, 4);
        if (rc != Q3M_OK) return rc;
        scale = q3f_float_bits(q3m_le32(scratch));
        if (!__builtin_isfinite(scale) || scale <= 0.0f) return Q3M_E_FORMAT;
        offset += (uint64_t)d->rows * 4u;
    } else if (!bf16) {
        scale = q3f_scale_for_shift(d->shift);
    }
    int rc = q3m_read_exact(rd, ctx, offset, scratch, bytes);
    if (rc != Q3M_OK) return rc;
    for (uint32_t i = 0; i < cols; ++i) {
        float value = bf16 ? q3f_float_bits((uint32_t)q3m_le16(scratch + 2u * i) << 16) :
                             (float)(int8_t)scratch[i] * scale;
        if (!__builtin_isfinite(value) || (d->storage == Q3M_STORAGE_ROW_I8_F32 && scratch[i] == 128))
            return Q3M_E_FORMAT;
        out[i] = value;
    }
    return Q3M_OK;
}

static inline int q3f_read_vec(const struct q3m_tensor_desc *d, q3m_read_fn rd, void *ctx,
                               uint8_t *scratch, float *out, uint32_t len)
{
    if (d->rows != 1u || d->cols != len) return Q3M_E_DIMS;
    return q3f_read_row(d, rd, ctx, scratch, 0, out);
}

static inline void q3f_rmsnorm(float *out, const float *x, const float *w, uint32_t n)
{
    float ss = 0.0f;
    for (uint32_t i = 0; i < n; ++i) ss += x[i] * x[i];
    ss = 1.0f / __builtin_sqrtf(ss / (float)n + 1e-6f);
    for (uint32_t i = 0; i < n; ++i) out[i] = x[i] * ss * w[i];
}

/* Scores are streamed through the same bounded row traversal for projections
 * and final vocabulary selection. A wide row is accumulated over column tiles. */
static inline int q3f_v3_scores(const struct q3m_tensor_desc *d, q3m_read_fn rd, void *ctx,
                                uint8_t *scratch, const float *x, float *out,
                                uint32_t *best_id, float *best_logit)
{
    int bf16 = d->storage == Q3M_STORAGE_BF16;
    uint32_t width = bf16 ? 2u : 1u, cols = d->cols;
    if (!d->rows || !cols || cols > Q3M_MAX_INTER) return Q3M_E_DIMS;
    if (!out && (!best_id || !best_logit)) return Q3M_E_ARG;
    uint32_t winning_id = 0;
    float winning_logit = 0.0f;
    uint32_t row_bytes = cols * width;
    uint64_t codes = d->offset + (bf16 ? 0 : (uint64_t)d->rows * 4u);
    enum { SCALE_ROWS = 64 };
    uint8_t scales[SCALE_ROWS * 4];
    uint32_t scale_base = 0, scale_count = 0;
    uint32_t batch = Q3M_CHUNK / row_bytes;
    if (!batch) batch = 1;
    for (uint32_t row = 0; row < d->rows;) {
        uint32_t count = d->rows - row;
        if (count > batch) count = batch;
        int rc;
        if (!bf16) {
            if (row == scale_base + scale_count) {
                scale_base = row;
                scale_count = d->rows - row;
                if (scale_count > SCALE_ROWS) scale_count = SCALE_ROWS;
                rc = q3m_read_exact(rd, ctx, d->offset + (uint64_t)row * 4u, scales, scale_count * 4u);
                if (rc != Q3M_OK) return rc;
            }
            uint32_t available = scale_base + scale_count - row;
            if (count > available) count = available;
        }
        if (row_bytes <= Q3M_CHUNK) {
            rc = q3m_read_exact(rd, ctx, codes + (uint64_t)row * row_bytes, scratch, count * row_bytes);
            if (rc != Q3M_OK) return rc;
        }
        for (uint32_t b = 0; b < count; ++b) {
            float scale = bf16 ? 1.0f : q3f_float_bits(q3m_le32(scales + 4u * (row - scale_base + b)));
            if (!__builtin_isfinite(scale) || scale <= 0.0f) return Q3M_E_FORMAT;
            float score = 0.0f;
            for (uint32_t col = 0; col < cols;) {
                const uint8_t *data = scratch;
                uint32_t n = cols - col;
                if (row_bytes > Q3M_CHUNK) {
                    if (n > Q3M_CHUNK / width) n = Q3M_CHUNK / width;
                    rc = q3m_read_exact(rd, ctx, codes + (uint64_t)(row + b) * row_bytes + col * width,
                                        scratch, n * width);
                    if (rc != Q3M_OK) return rc;
                } else {
                    data += b * row_bytes;
                }
#ifdef Q3F_HAVE_EL0_NEON_DOT
                if (!bf16) {
                    rc = q3f_el0_neon_dot(data, x + col, n, &score);
                    if (rc != Q3M_OK) return rc;
                    col += n;
                    continue;
                }
#endif
                for (uint32_t i = 0; i < n; ++i) {
                    float w = bf16 ? q3f_float_bits((uint32_t)q3m_le16(data + 2u * i) << 16) :
                                     (float)(int8_t)data[i];
                    if (bf16 ? !__builtin_isfinite(w) : data[i] == 128) return Q3M_E_FORMAT;
                    score += w * x[col + i];
                }
                col += n;
            }
            score *= scale;
            if (!__builtin_isfinite(score)) return Q3M_E_FORMAT;
            if (out) {
                out[row + b] = score;
            } else if (row + b == 0 || score > winning_logit) {
                winning_logit = score;
                winning_id = row + b;
            }
        }
        row += count;
    }
    if (!out) {
        *best_id = winning_id;
        *best_logit = winning_logit;
    }
    return Q3M_OK;
}

static inline int q3f_matvec(const struct q3m_tensor_desc *d, q3m_read_fn rd, void *ctx,
                             uint8_t *scratch, const float *x, float *out)
{
    if (d->storage != Q3M_STORAGE_SHIFT_I8)
        return q3f_v3_scores(d, rd, ctx, scratch, x, out, 0, 0);
    uint32_t rows = d->rows, cols = d->cols;
    if (!rows || !cols || cols > Q3M_CHUNK) return Q3M_E_DIMS;
    float s = q3f_scale_for_shift(d->shift);
    uint32_t batch = Q3M_CHUNK / cols;
    if (batch == 0) batch = 1;
    for (uint32_t r = 0; r < rows;) {
        uint32_t cnt = rows - r;
        if (cnt > batch) cnt = batch;
        int rc = q3m_read_exact(rd, ctx, d->offset + (uint64_t)r * cols, scratch, (uint64_t)cnt * cols);
        if (rc != Q3M_OK) return rc;
        for (uint32_t b = 0; b < cnt; ++b) {
            const int8_t *wrow = (const int8_t *)(scratch + (size_t)b * cols);
            float sum = 0.0f;
            for (uint32_t c = 0; c < cols; ++c)
                sum += (float)wrow[c] * x[c];
            out[r + b] = sum * s;
        }
        r += cnt;
    }
    return Q3M_OK;
}

#ifndef Q3F_SINGLE_POSITION
static inline void q3f_rope_head(float *vec, uint32_t head_dim, uint32_t pos, float theta)
{
#ifdef Q3F_COMPACT_HISTORY
    (void)theta;
    if (!pos) return;
    /* Position-one RoPE, round-to-float cos/sin(1e6^(-2*i/128)). */
    static const float cosine[64] = {
        5.4030230587e-01f, 6.9250391454e-01f, 7.9645787449e-01f, 8.6617519536e-01f,
        9.1239585965e-01f, 9.4281440031e-01f, 9.6273901351e-01f, 9.7575027073e-01f,
        9.8423023447e-01f, 9.8974993353e-01f, 9.9333979904e-01f, 9.9567330204e-01f,
        9.9718961074e-01f, 9.9817468493e-01f, 9.9881454744e-01f, 9.9923013554e-01f,
        9.9950004167e-01f, 9.9967532675e-01f, 9.9978915916e-01f, 9.9986308214e-01f,
        9.9991108735e-01f, 9.9994226146e-01f, 9.9996250552e-01f, 9.9997565172e-01f,
        9.9998418865e-01f, 9.9998973239e-01f, 9.9999333240e-01f, 9.9999567018e-01f,
        9.9999718829e-01f, 9.9999817413e-01f, 9.9999881431e-01f, 9.9999923004e-01f,
        9.9999950000e-01f, 9.9999967531e-01f, 9.9999978915e-01f, 9.9999986308e-01f,
        9.9999991109e-01f, 9.9999994226e-01f, 9.9999996251e-01f, 9.9999997565e-01f,
        9.9999998419e-01f, 9.9999998973e-01f, 9.9999999333e-01f, 9.9999999567e-01f,
        9.9999999719e-01f, 9.9999999817e-01f, 9.9999999881e-01f, 9.9999999923e-01f,
        9.9999999950e-01f, 9.9999999968e-01f, 9.9999999979e-01f, 9.9999999986e-01f,
        9.9999999991e-01f, 9.9999999994e-01f, 9.9999999996e-01f, 9.9999999998e-01f,
        9.9999999998e-01f, 9.9999999999e-01f, 9.9999999999e-01f, 1.0000000000e+00f,
        1.0000000000e+00f, 1.0000000000e+00f, 1.0000000000e+00f, 1.0000000000e+00f,
    };
    static const float sine[64] = {
        8.4147098481e-01f, 7.2141411709e-01f, 6.0469401698e-01f, 4.9974046359e-01f,
        4.0930892404e-01f, 3.3331817616e-01f, 2.7043223155e-01f, 2.1888674963e-01f,
        1.7689218625e-01f, 1.4281130583e-01f, 1.1522171512e-01f, 9.2922955202e-02f,
        7.4919157941e-02f, 6.0392866837e-02f, 4.8677508432e-02f, 3.9231826754e-02f,
        3.1617506402e-02f, 2.5480209541e-02f, 2.0533807021e-02f, 1.6547415746e-02f,
        1.3334819096e-02f, 1.0745871461e-02f, 8.6595350037e-03f, 6.9782492119e-03f,
        5.6233836140e-03f, 4.5315681281e-03f, 3.6517331564e-03f, 2.9427229290e-03f,
        2.3713714831e-03f, 1.9109518119e-03f, 1.5399259174e-03f, 1.2409374423e-03f,
        9.9999983333e-04f, 8.0584210054e-04f, 6.4938158594e-04f, 5.2329909080e-04f,
        4.2169649093e-04f, 3.3982082635e-04f, 2.7384196000e-04f, 2.2067340512e-04f,
        1.7782794007e-04f, 1.4330125653e-04f, 1.1547819821e-04f, 9.3057203959e-05f,
        7.4989420863e-05f, 6.0429638987e-05f, 4.8696752497e-05f, 3.9241897575e-05f,
        3.1622776596e-05f, 2.5482967477e-05f, 2.0535250263e-05f, 1.6548170999e-05f,
        1.3335214321e-05f, 1.0746078283e-05f, 8.6596432335e-06f, 6.9783058485e-06f,
        5.6234132519e-06f, 4.5315836376e-06f, 3.6517412725e-06f, 2.9427271762e-06f,
        2.3713737057e-06f, 1.9109529750e-06f, 1.5399265261e-06f, 1.2409377608e-06f,
    };
#endif
    uint32_t half = head_dim / 2u;
    for (uint32_t i = 0; i < half; ++i) {
#ifdef Q3F_COMPACT_HISTORY
        uint32_t j = i * (128u / head_dim);
        float c1 = cosine[j], s1 = sine[j];
        float c = c1, s = s1;
        for (uint32_t step = 1; step < pos; ++step) {
            float nc = c * c1 - s * s1;
            s = s * c1 + c * s1;
            c = nc;
        }
#else
        float freq = 1.0f / powf(theta, (float)(2u * i) / (float)head_dim);
        float angle = (float)pos * freq;
        float c = cosf(angle), s = sinf(angle);
#endif
        float v0 = vec[i], v1 = vec[i + half];
        vec[i]        = v0 * c - v1 * s;
        vec[i + half] = v0 * s + v1 * c;
    }
}

#endif

static inline float q3f_silu(float x)
{
#ifndef Q3F_COMPACT
    return x / (1.0f + expf(-x));
#else
    if (x != x || x >= 20.0f) return x;
    if (x <= -20.0f) return 0.0f;
    float abs_x = x < 0.0f ? -x : x;
    const float ln2 = 0.6931471805599453f;
    unsigned power = (unsigned)(abs_x / ln2);
    float remainder = abs_x - (float)power * ln2;
    float exp_r = 1.0f, term = 1.0f;
    for (unsigned n = 1; n <= 8; ++n) {
        term *= remainder / (float)n;
        exp_r += term;
    }
    float e = exp_r * (float)(UINT32_C(1) << power);
    return x < 0.0f ? x / (1.0f + e) : (x * e) / (1.0f + e);
#endif
}

#ifdef Q3F_COMPACT_HISTORY
#define Q3F_INT8_VEC_BYTES (Q3F_MAX_KV_DIM + (Q3F_MAX_KV_DIM / 128u) * (uint32_t)sizeof(float))
#ifdef Q3F_GEN5
#define Q3F_HISTORY_SLAB_BYTES (7u * 4u * 2u * Q3F_INT8_VEC_BYTES)
#else
#define Q3F_HISTORY_SLAB_BYTES (7u * 2u * Q3F_MAX_KV_DIM * sizeof(float))
#endif

#ifdef Q3F_THREE_POSITION
/* Round to nearest, ties to even. Reject nonfinite or BF16 overflow. */
static inline int q3f_pack_history(float value, uint16_t *out)
{
    union { float f; uint32_t u; } bits = { .f = value };
    if (!__builtin_isfinite(value)) return Q3M_E_FORMAT;
    uint16_t packed = (uint16_t)((bits.u + 0x7fffu + ((bits.u >> 16) & 1u)) >> 16);
    if ((packed & 0x7f80u) == 0x7f80u) return Q3M_E_FORMAT;
    *out = packed;
    return Q3M_OK;
}

static inline const float *q3f_history_head(const uint16_t *layer, unsigned t, unsigned pos,
                                             unsigned plane, unsigned offset, unsigned width,
                                             const float *live, float *tmp)
{
    if (t == pos) return live + offset;
    const uint16_t *src = layer + (2u * t + plane) * Q3F_MAX_KV_DIM + offset;
    for (unsigned d = 0; d < width; ++d) tmp[d] = q3f_float_bits((uint32_t)src[d] << 16);
    return tmp;
}
#elif defined(Q3F_GEN5)
static inline int q3f_pack_int8_vec(const float *src, uint32_t dim, uint8_t *dst)
{
    uint32_t heads = dim / 128u;
    int8_t *q = (int8_t *)dst;
    float *scales = (float *)(dst + Q3F_MAX_KV_DIM);
    for (uint32_t h = 0; h < heads; ++h) {
        float max_abs = 0.0f;
        for (uint32_t d = 0; d < 128u; ++d) {
            float v = src[h * 128u + d];
            if (!__builtin_isfinite(v)) return Q3M_E_FORMAT;
            float av = v < 0.0f ? -v : v;
            if (av > max_abs) max_abs = av;
        }
        float s = max_abs > 0.0f ? max_abs / 127.0f : 0.0f;
        float inv = s > 0.0f ? 127.0f / max_abs : 0.0f;
        scales[h] = s;
        for (uint32_t d = 0; d < 128u; ++d) {
            float scaled = src[h * 128u + d] * inv;
            int32_t iv = (int32_t)(scaled >= 0.0f ? scaled + 0.5f : scaled - 0.5f);
            if (iv > 127) iv = 127;
            if (iv < -127) iv = -127;
            q[h * 128u + d] = (int8_t)iv;
        }
    }
    return Q3M_OK;
}

static inline const float *q3f_history_head_i8(const uint8_t *layer, unsigned t, unsigned pos,
                                                unsigned plane, unsigned kvh, unsigned width,
                                                const float *live, float *tmp)
{
    if (t == pos) return live + kvh * width;
    const uint8_t *vec = layer + (2u * t + plane) * Q3F_INT8_VEC_BYTES;
    const int8_t *q = (const int8_t *)vec + kvh * width;
    const float *scales = (const float *)(vec + Q3F_MAX_KV_DIM);
    float s = scales[kvh];
    for (unsigned d = 0; d < width; ++d) tmp[d] = (float)q[d] * s;
    return tmp;
}
#endif

/* Softmax uses exp of a nonpositive finite difference. Reduce by ln(2)
 * before the degree-eight Taylor series; preserve subnormal FP32 weights. */
static inline float q3f_softmax_exp(float x)
{
    if (x <= -104.0f) return 0.0f;
    const float ln2 = 0.6931471805599453f;
    unsigned n = (unsigned)(-x / ln2);
    float r = x + (float)n * ln2;
    float term = 1.0f, poly = 1.0f;
    for (unsigned k = 1; k <= 8; ++k) {
        term *= r / (float)k;
        poly += term;
    }
    if (n > 126) return (poly * q3f_float_bits((253u - n) << 23)) * 0x1p-126f;
    return poly * q3f_float_bits((127u - n) << 23);
}
#endif

#if defined(Q3F_SINGLE_POSITION) || defined(Q3F_COMPACT_HISTORY)
static inline void q3f_repeat_value_heads(float *output, const float *value,
                                           uint32_t heads, uint32_t width, uint32_t group)
{
    for (uint32_t head = 0; head < heads; ++head)
        for (uint32_t i = 0; i < width; ++i)
            output[head * width + i] = value[(head / group) * width + i];
}
#endif

static inline int q3f_forward_token_impl(struct q3f_arena *a, q3m_read_fn rd, void *ctx,
                                    uint32_t token, uint32_t pos, uint32_t *out_next_token)
{
    if (!a || !rd || pos >= Q3F_MAX_CTX) return Q3M_E_BOUNDS;
    uint32_t H = a->hdr.hidden_dim;
    uint32_t I = a->hdr.intermediate_dim;
    uint32_t NH = a->hdr.num_heads;
    uint32_t NKV = a->hdr.num_kv_heads;
    uint32_t HD = a->hdr.head_dim;
    uint32_t KV_MUL = NH / NKV;

    /* 1. Embedding lookup */
    if (token >= a->embed.rows) return Q3M_E_NOENT;
    int rc = q3f_read_row(&a->embed, rd, ctx, a->read_buf, token, a->x);
    if (rc != Q3M_OK) return rc;

    /* 2. Transformer layers */
    for (uint32_t l = 0; l < a->hdr.num_layers; ++l) {
        const struct q3f_layer_descs *L = &a->layers[l];
        if ((rc = q3f_read_vec(&L->in_norm, rd, ctx, a->read_buf, a->norm_w, H)) != Q3M_OK) return rc;
        q3f_rmsnorm(a->xb, a->x, a->norm_w, H);

#ifdef Q3F_SINGLE_POSITION
        /* At position zero each causal head has exactly one value.
         * Its softmax weight is one, independent of Q/K or their rotation. */
        if ((rc = q3f_matvec(&L->v_proj, rd, ctx, a->read_buf, a->xb, a->v)) != Q3M_OK) return rc;
        q3f_repeat_value_heads(a->xb, a->v, NH, HD, KV_MUL);
#else
#ifdef Q3F_COMPACT_HISTORY
        /* The first position stores K/V for the later token. One valid
         * attention value makes the first position independent of Q. */
        if (pos) {
#endif
            if ((rc = q3f_matvec(&L->q_proj, rd, ctx, a->read_buf, a->xb, a->q)) != Q3M_OK) return rc;
            if ((rc = q3f_read_vec(&L->q_norm, rd, ctx, a->read_buf, a->q_norm_w, HD)) != Q3M_OK) return rc;
            for (uint32_t h = 0; h < NH; ++h) {
                q3f_rmsnorm(a->q + h * HD, a->q + h * HD, a->q_norm_w, HD);
                q3f_rope_head(a->q + h * HD, HD, pos, 1000000.0f);
            }
#ifdef Q3F_COMPACT_HISTORY
        }
#endif
        if ((rc = q3f_matvec(&L->k_proj, rd, ctx, a->read_buf, a->xb, a->k)) != Q3M_OK) return rc;
        if ((rc = q3f_matvec(&L->v_proj, rd, ctx, a->read_buf, a->xb, a->v)) != Q3M_OK) return rc;
        if ((rc = q3f_read_vec(&L->k_norm, rd, ctx, a->read_buf, a->k_norm_w, HD)) != Q3M_OK) return rc;

        for (uint32_t h = 0; h < NKV; ++h) {
            q3f_rmsnorm(a->k + h * HD, a->k + h * HD, a->k_norm_w, HD);
            q3f_rope_head(a->k + h * HD, HD, pos, 1000000.0f);
        }

        uint32_t kv_dim = NKV * HD;
#ifdef Q3F_THREE_POSITION
        uint16_t *layer = a->history[l / 7u] + (l % 7u) * 4u * Q3F_MAX_KV_DIM;
        if (pos < 2) {
            uint16_t *keys = layer + 2u * pos * Q3F_MAX_KV_DIM;
            for (uint32_t i = 0; i < kv_dim; ++i) {
                if ((rc = q3f_pack_history(a->k[i], keys + i)) != Q3M_OK ||
                    (rc = q3f_pack_history(a->v[i], keys + Q3F_MAX_KV_DIM + i)) != Q3M_OK)
                    return rc;
            }
        }
        float head[Q3M_MAX_HEAD_DIM];
#elif defined(Q3F_GEN5)
        uint8_t *layer = a->history[l / 7u] + (l % 7u) * 8u * Q3F_INT8_VEC_BYTES;
        if (pos < Q3F_MAX_CTX - 1u) {
            uint8_t *keys = layer + 2u * pos * Q3F_INT8_VEC_BYTES;
            if ((rc = q3f_pack_int8_vec(a->k, kv_dim, keys)) != Q3M_OK ||
                (rc = q3f_pack_int8_vec(a->v, kv_dim, keys + Q3F_INT8_VEC_BYTES)) != Q3M_OK)
                return rc;
        }
        float head[Q3M_MAX_HEAD_DIM];
#elif defined(Q3F_COMPACT_HISTORY)
        float *past_k = a->history[l / 7u] + (l % 7u) * (2u * Q3F_MAX_KV_DIM);
        float *past_v = past_k + Q3F_MAX_KV_DIM;
        if (!pos) {
            for (uint32_t i = 0; i < kv_dim; ++i) {
                past_k[i] = a->k[i];
                past_v[i] = a->v[i];
            }
        }
        const float *keys[2] = {past_k, a->k};
        const float *values[2] = {past_v, a->v};
#else
        for (uint32_t i = 0; i < kv_dim; ++i) {
            a->k_cache[l][pos][i] = a->k[i];
            a->v_cache[l][pos][i] = a->v[i];
        }

        const float (*keys)[Q3F_MAX_KV_DIM] = a->k_cache[l];
        const float (*values)[Q3F_MAX_KV_DIM] = a->v_cache[l];
#endif
#ifdef Q3F_COMPACT_HISTORY
        if (!pos) {
            q3f_repeat_value_heads(a->xb, a->v, NH, HD, KV_MUL);
        } else
#endif
        {
            float inv_sqrt_hd = 1.0f / __builtin_sqrtf((float)HD);
            for (uint32_t h = 0; h < NH; ++h) {
                const float *qh = a->q + h * HD;
                uint32_t kvh = h / KV_MUL;
                float max_att = 0.0f;
                for (uint32_t t = 0; t <= pos; ++t) {
#ifdef Q3F_THREE_POSITION
                    const float *kh = q3f_history_head(layer, t, pos, 0, kvh * HD, HD, a->k, head);
#elif defined(Q3F_GEN5)
                    const float *kh = q3f_history_head_i8(layer, t, pos, 0, kvh, HD, a->k, head);
#else
                    const float *kh = keys[t] + kvh * HD;
#endif
                    float score = 0.0f;
                    for (uint32_t d = 0; d < HD; ++d) score += qh[d] * kh[d];
                    score *= inv_sqrt_hd;
                    if (!__builtin_isfinite(score)) return Q3M_E_FORMAT;
                    a->att[t] = score;
                    if (t == 0 || score > max_att) max_att = score;
                }
                float sum_exp = 0.0f;
                for (uint32_t t = 0; t <= pos; ++t) {
#ifdef Q3F_COMPACT_HISTORY
                    a->att[t] = q3f_softmax_exp(a->att[t] - max_att);
#else
                    a->att[t] = expf(a->att[t] - max_att);
#endif
                    sum_exp += a->att[t];
                }
                float inv_sum = 1.0f / sum_exp;
                for (uint32_t t = 0; t <= pos; ++t) a->att[t] *= inv_sum;

                float *out_h = a->xb + h * HD;
                for (uint32_t d = 0; d < HD; ++d) out_h[d] = 0.0f;
                for (uint32_t t = 0; t <= pos; ++t) {
#ifdef Q3F_THREE_POSITION
                    const float *vh = q3f_history_head(layer, t, pos, 1, kvh * HD, HD, a->v, head);
#elif defined(Q3F_GEN5)
                    const float *vh = q3f_history_head_i8(layer, t, pos, 1, kvh, HD, a->v, head);
#else
                    const float *vh = values[t] + kvh * HD;
#endif
                    float p = a->att[t];
                    for (uint32_t d = 0; d < HD; ++d) out_h[d] += p * vh[d];
                }
            }
        }
#endif

        if ((rc = q3f_matvec(&L->o_proj, rd, ctx, a->read_buf, a->xb, a->xb2)) != Q3M_OK) return rc;
        for (uint32_t i = 0; i < H; ++i) a->x[i] += a->xb2[i];

        if ((rc = q3f_read_vec(&L->post_norm, rd, ctx, a->read_buf, a->norm_w, H)) != Q3M_OK) return rc;
        q3f_rmsnorm(a->xb, a->x, a->norm_w, H);

        if ((rc = q3f_matvec(&L->gate_proj, rd, ctx, a->read_buf, a->xb, a->hb)) != Q3M_OK) return rc;
        if ((rc = q3f_matvec(&L->up_proj, rd, ctx, a->read_buf, a->xb, a->hb2)) != Q3M_OK) return rc;
        for (uint32_t i = 0; i < I; ++i) {
            float g = a->hb[i];
            a->hb[i] = q3f_silu(g) * a->hb2[i];
        }
        if ((rc = q3f_matvec(&L->down_proj, rd, ctx, a->read_buf, a->hb, a->xb)) != Q3M_OK) return rc;
        for (uint32_t i = 0; i < H; ++i) a->x[i] += a->xb[i];
    }

    if (!out_next_token) return Q3M_OK;

    /* 3. Final RMSNorm + streamed greedy argmax over LM head */
    if ((rc = q3f_read_vec(&a->final_norm, rd, ctx, a->read_buf, a->norm_w, H)) != Q3M_OK) return rc;
    q3f_rmsnorm(a->x, a->x, a->norm_w, H);

    uint32_t V = a->lm_head.rows;
    uint32_t batch = Q3M_CHUNK / H;
    if (batch == 0) batch = 1;
    uint32_t best_id = 0;
    if (a->lm_head.storage != Q3M_STORAGE_SHIFT_I8)
        return q3f_v3_scores(&a->lm_head, rd, ctx, a->read_buf, a->x, 0, out_next_token, &a->last_logit);
    float best_logit = 0.0f;
    for (uint32_t r = 0; r < V;) {
        uint32_t cnt = V - r;
        if (cnt > batch) cnt = batch;
        rc = q3m_read_exact(rd, ctx, a->lm_head.offset + (uint64_t)r * H, a->read_buf, (uint64_t)cnt * H);
        if (rc != Q3M_OK) return rc;
        for (uint32_t b = 0; b < cnt; ++b) {
            const int8_t *wrow = (const int8_t *)(a->read_buf + (size_t)b * H);
            float sum = 0.0f;
            for (uint32_t c = 0; c < H; ++c) sum += (float)wrow[c] * a->x[c];
            if (!__builtin_isfinite(sum)) return Q3M_E_FORMAT;
            if (r + b == 0 || sum > best_logit) {
                best_logit = sum;
                best_id = r + b;
            }
        }
        r += cnt;
    }
    a->last_logit = best_logit * q3f_scale_for_shift(a->lm_head.shift);
    *out_next_token = best_id;
    return Q3M_OK;
}

static inline int q3f_forward_token(struct q3f_arena *a, q3m_read_fn rd, void *ctx,
                                    uint32_t token, uint32_t pos, uint32_t *out_next_token)
{
#ifdef Q3F_COMPACT_HISTORY
    if (!a) return Q3M_E_ARG;
    if (pos == 0) a->history_ready = 0;
    if (pos >= Q3F_MAX_CTX || pos > (unsigned)a->history_ready) return Q3M_E_BOUNDS;
    /* A failed replay may overwrite part of this position's history. */
    a->history_ready = (int)pos;
    for (uint32_t l = 0; l < a->hdr.num_layers; l += 7)
        if (!a->history[l / 7]) return Q3M_E_ARG;
#endif
    int rc = q3f_forward_token_impl(a, rd, ctx, token, pos, out_next_token);
#ifdef Q3F_COMPACT_HISTORY
    if (rc == Q3M_OK) a->history_ready = (int)pos + 1;
#endif
    return rc;
}

#endif /* AURORA_QWEN3_FULL_H */
