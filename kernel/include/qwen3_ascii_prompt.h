/* Bounded Qwen3-0.6B ordinary-text BPE for a printable ASCII shell prompt.
 * Upstream tokenizer.json uses NFC (identity here), isolated regex splitting,
 * and ByteLevel without a prefix space. '<' is excluded so added tokens cannot
 * begin. Unicode, controls, added-token matching and chat templates are outside
 * this API. No BOS/EOS is inserted. Input and output may be unterminated. */
#ifndef AURORA_QWEN3_ASCII_PROMPT_H
#define AURORA_QWEN3_ASCII_PROMPT_H

#include <qwen3_merges.h>

#define Q3P_ASCII_MAX 64u

static inline int q3p_letter(uint8_t c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

static inline int q3p_digit(uint8_t c) { return c >= '0' && c <= '9'; }

static inline int q3p_punctuation(uint8_t c)
{
    return c != ' ' && !q3p_letter(c) && !q3p_digit(c);
}

/* Match the first alternative in the published pretokenizer's order. */
static inline size_t q3p_ascii_span(const uint8_t *s, size_t n)
{
    if (s[0] == '\'' && n >= 2) {
        uint8_t c = s[1] | 32u;
        if (c == 's' || c == 't' || c == 'm' || c == 'd') return 2;
        if (n >= 3) {
            uint8_t d = s[2] | 32u;
            if ((c == 'r' && d == 'e') || (c == 'v' && d == 'e') ||
                (c == 'l' && d == 'l')) return 3;
        }
    }
    size_t i = 0;
    if (q3p_letter(s[0]) || (!q3p_digit(s[0]) && n >= 2 && q3p_letter(s[1]))) {
        i = 1;
        while (i < n && q3p_letter(s[i])) ++i;
        return i;
    }
    if (q3p_digit(s[0])) return 1;
    if (q3p_punctuation(s[0]) || (n >= 2 && s[0] == ' ' && q3p_punctuation(s[1]))) {
        i = 1;
        while (i < n && q3p_punctuation(s[i])) ++i;
        return i;
    }
    while (i < n && s[i] == ' ') ++i;
    /* The regex's whitespace lookahead preserves one space before a nonspace. */
    return i > 1 && i < n ? i - 1 : i;
}

struct q3p_pair { uint32_t rank, result; };

static inline int q3p_lookup_pair(q3m_read_fn rd, void *ctx, uint64_t size,
                                  const uint32_t *ids, struct q3p_pair *pair)
{
    int rc = q3m_find_merge(rd, ctx, size, ids[0], ids[1], &pair->result, &pair->rank);
    if (rc == Q3M_E_NOENT) {
        pair->rank = UINT32_MAX;
        pair->result = 0;
        return Q3M_OK;
    }
    return rc;
}

/* Returns ID count, Q3M_E_FORMAT for unsupported input, or a negative reader/
 * capacity error. No output is published on failure. With N <= 64 input bytes,
 * at most 3*(N-1) disk pair lookups and O(N^2) in-memory operations are needed.
 * rd must read the matching verified, sorted Qwen3-0.6B AURQTM1 table. */
static inline int q3p_encode_ascii(q3m_read_fn rd, void *ctx, uint64_t size,
                                   const uint8_t *input, size_t len,
                                   uint32_t *out, size_t cap)
{
    if (!rd || (!input && len) || (!out && cap)) return Q3M_E_ARG;
    if (len > Q3P_ASCII_MAX) return Q3M_E_BOUNDS;
    for (size_t i = 0; i < len; ++i)
        if (input[i] < 32 || input[i] > 126 || input[i] == '<') return Q3M_E_FORMAT;
    uint32_t ids[Q3P_ASCII_MAX];
    struct q3p_pair pairs[Q3P_ASCII_MAX];
    size_t written = 0;
    while (len) {
        size_t span = q3p_ascii_span(input, len);
        size_t count = span;
        uint32_t *current = ids + written;
        for (size_t i = 0; i < count; ++i)
            current[i] = input[i] == ' ' ? 220u : (uint32_t)input[i] - 33u;
        for (size_t i = 0; i + 1 < count; ++i) {
            int rc = q3p_lookup_pair(rd, ctx, size, current + i, pairs + i);
            if (rc) return rc;
        }
        while (count > 1) {
            size_t best = 0;
            for (size_t i = 1; i + 1 < count; ++i)
                if (pairs[i].rank < pairs[best].rank) best = i;
            if (pairs[best].rank == UINT32_MAX) break;
            current[best] = pairs[best].result;
            --count;
            for (size_t i = best + 1; i < count; ++i) current[i] = current[i+1];
            for (size_t i = best + 1; i + 1 < count; ++i) pairs[i] = pairs[i+1];
            for (size_t i = best ? best-1 : 0; i <= best && i + 1 < count; ++i) {
                int rc = q3p_lookup_pair(rd, ctx, size, current + i, pairs + i);
                if (rc) return rc;
            }
        }
        written += count;
        input += span;
        len -= span;
    }
    if (written > cap) return Q3M_E_BOUNDS;
    for (size_t i = 0; i < written; ++i) out[i] = ids[i];
    return (int)written;
}
#endif
