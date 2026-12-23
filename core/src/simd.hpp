// Hot kernels: NEON / dotprod on ARM64, portable loops (auto-vectorised) elsewhere.
// SPDX-License-Identifier: MIT
#pragma once
#include <bit>
#include <cstddef>
#include <cstdint>
#if defined(__ARM_NEON) && defined(__aarch64__)
#include <arm_neon.h>
#define TT_NEON 1
#endif

namespace tt {

// Bit errors and number of frames where both fingerprints are non-silent.
inline void hamming(const uint32_t* a, const uint32_t* b, size_t n, uint32_t& errors, uint32_t& valid) {
    size_t i = 0;
    uint32_t e = 0, v = 0;
#ifdef TT_NEON
    uint32x4_t es = vdupq_n_u32(0), vs = vdupq_n_u32(0);
    for (; i + 4 <= n; i += 4) {
        uint32x4_t x = vld1q_u32(a + i), y = vld1q_u32(b + i);
        uint32x4_t ok = vandq_u32(vtstq_u32(x, x), vtstq_u32(y, y));
        uint8x16_t c = vcntq_u8(vreinterpretq_u8_u32(vandq_u32(veorq_u32(x, y), ok)));
        es = vpadalq_u16(es, vpaddlq_u8(c));
        vs = vsubq_u32(vs, ok);
    }
    e = vaddvq_u32(es); v = vaddvq_u32(vs);
#endif
    for (; i < n; i++) if (a[i] && b[i]) { e += (uint32_t)std::popcount(a[i] ^ b[i]); v++; }
    errors = e; valid = v;
}

// n must be a multiple of 16.
inline int32_t dotI8(const int8_t* a, const int8_t* b, size_t n) {
#if defined(TT_NEON) && defined(__ARM_FEATURE_DOTPROD)
    int32x4_t s0 = vdupq_n_s32(0), s1 = s0, s2 = s0, s3 = s0;
    size_t i = 0;
    for (; i + 64 <= n; i += 64) {
        s0 = vdotq_s32(s0, vld1q_s8(a + i), vld1q_s8(b + i));
        s1 = vdotq_s32(s1, vld1q_s8(a + i + 16), vld1q_s8(b + i + 16));
        s2 = vdotq_s32(s2, vld1q_s8(a + i + 32), vld1q_s8(b + i + 32));
        s3 = vdotq_s32(s3, vld1q_s8(a + i + 48), vld1q_s8(b + i + 48));
    }
    for (; i < n; i += 16) s0 = vdotq_s32(s0, vld1q_s8(a + i), vld1q_s8(b + i));
    return vaddvq_s32(vaddq_s32(vaddq_s32(s0, s1), vaddq_s32(s2, s3)));
#else
    int32_t s = 0;
    for (size_t i = 0; i < n; i++) s += (int32_t)a[i] * b[i];
    return s;
#endif
}

inline float dotF32(const float* a, const float* b, size_t n) {
    size_t i = 0;
    float s = 0;
#ifdef TT_NEON
    float32x4_t s0 = vdupq_n_f32(0), s1 = s0, s2 = s0, s3 = s0;
    for (; i + 16 <= n; i += 16) {
        s0 = vfmaq_f32(s0, vld1q_f32(a + i), vld1q_f32(b + i));
        s1 = vfmaq_f32(s1, vld1q_f32(a + i + 4), vld1q_f32(b + i + 4));
        s2 = vfmaq_f32(s2, vld1q_f32(a + i + 8), vld1q_f32(b + i + 8));
        s3 = vfmaq_f32(s3, vld1q_f32(a + i + 12), vld1q_f32(b + i + 12));
    }
    s = vaddvq_f32(vaddq_f32(vaddq_f32(s0, s1), vaddq_f32(s2, s3)));
#endif
    for (; i < n; i++) s += a[i] * b[i];
    return s;
}

// Sum and maximum of |x|, and the OR of the samples as 24 bit integers.
inline void blockStats(const float* x, size_t n, float& sum, float& peak, int32_t& bits) {
    size_t i = 0;
    float s = 0, m = 0;
    int32_t o = 0;
#ifdef TT_NEON
    float32x4_t vs = vdupq_n_f32(0), vm = vs;
    int32x4_t vo = vdupq_n_s32(0);
    for (; i + 4 <= n; i += 4) {
        float32x4_t v = vld1q_f32(x + i), a = vabsq_f32(v);
        vs = vaddq_f32(vs, a); vm = vmaxnmq_f32(vm, a);
        vo = vorrq_s32(vo, vcvtnq_s32_f32(vmulq_n_f32(v, 8388608.f)));
    }
    s = vaddvq_f32(vs); m = vmaxnmvq_f32(vm);
    int32_t t[4]; vst1q_s32(t, vo); o = t[0] | t[1] | t[2] | t[3];
#endif
    for (; i < n; i++) { float a = x[i] < 0 ? -x[i] : x[i]; s += a; if (a > m) m = a; o |= (int32_t)(x[i] * 8388608.f); }
    sum = s; peak = m; bits = o;
}

}  // namespace tt
