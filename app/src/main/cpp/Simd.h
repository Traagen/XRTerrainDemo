#pragma once
#include <cmath>
#if defined(__aarch64__) || defined(_M_ARM64)
#include <arm_neon.h>
#else
#include <xmmintrin.h>
#endif

// Four numbers that are worked on at once. Compilers can do this by themselves, but not reliably in loops over many arrays.
struct Float4 {
#if defined(__aarch64__) || defined(_M_ARM64)
    float32x4_t v;
    Float4(float32x4_t all) : v(all) {}
    Float4(float same) : v(vdupq_n_f32(same)) {}
    friend Float4 operator+(Float4 a, Float4 b) { return vaddq_f32(a.v, b.v); }
    friend Float4 operator-(Float4 a, Float4 b) { return vsubq_f32(a.v, b.v); }
    friend Float4 operator*(Float4 a, Float4 b) { return vmulq_f32(a.v, b.v); }
    friend Float4 operator/(Float4 a, Float4 b) { return vdivq_f32(a.v, b.v); }
    friend Float4 larger(Float4 a, Float4 b) { return vmaxq_f32(a.v, b.v); }
    friend Float4 smaller(Float4 a, Float4 b) { return vminq_f32(a.v, b.v); }
    friend Float4 root(Float4 a) { return vsqrtq_f32(a.v); }
    friend Float4 isAbove(Float4 a, Float4 b) { return vreinterpretq_f32_u32(vandq_u32(vcgtq_f32(a.v, b.v), vreinterpretq_u32_f32(vdupq_n_f32(1)))); }
    static Float4 load(const float* from) { return vld1q_f32(from); }
    friend void store(float* to, Float4 a) { vst1q_f32(to, a.v); }
#else
    __m128 v;
    Float4(__m128 all) : v(all) {}
    Float4(float same) : v(_mm_set1_ps(same)) {}
    friend Float4 operator+(Float4 a, Float4 b) { return _mm_add_ps(a.v, b.v); }
    friend Float4 operator-(Float4 a, Float4 b) { return _mm_sub_ps(a.v, b.v); }
    friend Float4 operator*(Float4 a, Float4 b) { return _mm_mul_ps(a.v, b.v); }
    friend Float4 operator/(Float4 a, Float4 b) { return _mm_div_ps(a.v, b.v); }
    friend Float4 larger(Float4 a, Float4 b) { return _mm_max_ps(a.v, b.v); }
    friend Float4 smaller(Float4 a, Float4 b) { return _mm_min_ps(a.v, b.v); }
    friend Float4 root(Float4 a) { return _mm_sqrt_ps(a.v); }
    friend Float4 isAbove(Float4 a, Float4 b) { return _mm_and_ps(_mm_cmpgt_ps(a.v, b.v), _mm_set1_ps(1)); }
    static Float4 load(const float* from) { return _mm_loadu_ps(from); }
    friend void store(float* to, Float4 a) { _mm_storeu_ps(to, a.v); }
#endif
    friend Float4 operator-(Float4 a) { return Float4(0.0f) - a; }
};

// The same for a single number, for what is left at the end of an array.
inline float larger(float a, float b) { return a > b ? a : b; }
inline float smaller(float a, float b) { return a < b ? a : b; }
inline float root(float a) { return std::sqrt(a); }
inline float isAbove(float a, float b) { return a > b ? 1.0f : 0.0f; }  // 1 or 0
inline void store(float* to, float a) { *to = a; }

// Calls body(in, i) for every i, or for every fourth one with in(array) giving four numbers from there.
template <class Body>
void forEach(int begin, int end, Body body) {
    int i = begin;
    for (; i + 4 <= end; i += 4) body([i](const float* array) { return Float4::load(array + i); }, i);
    for (; i < end; ++i) body([i](const float* array) { return array[i]; }, i);
}
