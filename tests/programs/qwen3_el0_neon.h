/* Optional AArch64 userspace experiment. Normal kernel builds use
 * -mgeneral-regs-only and never include this test-program header. */
#ifndef AURORA_TEST_EL0_ROW_DOT_NEON_H
#define AURORA_TEST_EL0_ROW_DOT_NEON_H

#if !defined(__aarch64__) || !defined(__ARM_NEON)
#error "EL0 row dot requires AArch64 Advanced SIMD"
#endif
#include <arm_neon.h>
#include <qwen3_model.h>

#define Q3F_HAVE_EL0_NEON_DOT 1

/* Fold 8 input products into two independent four-lane FP32 accumulators.
 * Reassociation may change low bits versus scalar reduction. The caller
 * retains its per-row scale and final nonfinite-result check. */
static inline int q3f_el0_neon_dot(const uint8_t *data, const float *x, uint32_t n, float *score)
{
    float32x4_t low = vdupq_n_f32(0), high = vdupq_n_f32(0);
    int8x8_t lowest = vdup_n_s8(127);
    uint32_t i = 0;
    for (; n - i >= 8; i += 8) {
        int8x8_t bytes = vld1_s8((const int8_t *)(data + i));
        lowest = vmin_s8(lowest, bytes);
        int16x8_t shorts = vmovl_s8(bytes);
        float32x4_t a = vcvtq_f32_s32(vmovl_s16(vget_low_s16(shorts)));
        float32x4_t b = vcvtq_f32_s32(vmovl_s16(vget_high_s16(shorts)));
        low = vfmaq_f32(low, a, vld1q_f32(x + i));
        high = vfmaq_f32(high, b, vld1q_f32(x + i + 4));
    }
    if (vminv_s8(lowest) == -128) return Q3M_E_FORMAT;
    float sum = *score + vaddvq_f32(vaddq_f32(low, high));
    for (; i < n; ++i) {
        if (data[i] == 128) return Q3M_E_FORMAT;
        sum += (float)(int8_t)data[i] * x[i];
    }
    *score = sum;
    return Q3M_OK;
}

static inline int q3f_el0_neon_smoke(void)
{
    uint8_t weights[33];
    float x[32];
    for (unsigned i = 0; i < 32; ++i) {
        weights[i + 1] = (uint8_t)((int)i * 7 - 116);
        x[i] = (float)((int)(i % 5) - 2) * 0.125f;
    }
    /* Dyadic inputs make every exact partial sum representable. */
    for (unsigned n = 0; n <= 32; ++n) {
        float expected = 3.0f, actual = 3.0f;
        for (unsigned i = 0; i < n; ++i) expected += (int8_t)weights[i+1] * x[i];
        if (q3f_el0_neon_dot(weights + 1, x, n, &actual) || actual != expected) return -1;
    }
    for (unsigned i = 0; i < 17; ++i) {
        uint8_t saved = weights[i+1];
        weights[i+1] = 128;
        float score = 3.0f;
        if (q3f_el0_neon_dot(weights + 1, x, 17, &score) != Q3M_E_FORMAT || score != 3.0f)
            return -1;
        weights[i+1] = saved;
    }
    return 0;
}
#endif
