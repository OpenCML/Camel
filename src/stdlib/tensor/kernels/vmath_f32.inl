// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Shared f32 arithmetic. The caller supplies function qualifiers and floatFromBits, then
// either compiles this body or embeds it in the generated CUDA source.
CAMEL_VMATH_SOURCE(
CAMEL_VMATH_FUNCTION float exp(float x) {
    constexpr float kMax = 88.72283905206835f; // ln(FLT_MAX)
    // Half of the smallest subnormal is 2^-150. Inputs below this threshold answer +0.
    constexpr float kMin   = -103.972076416015625f;
    constexpr float kLog2e = 1.44269504088896341f;
    constexpr float kC1    = 0.693359375f;
    constexpr float kC2    = -2.12194440e-4f;

    // Skip the float-to-int conversion of a NaN while keeping the loop vectorizable.
    const bool isNan = x != x;
    const float c    = isNan ? 0.0f : (x > kMax ? kMax : (x < kMin ? kMin : x));

    // Floor(c * log2e + 0.5) without a libm call, then split ln 2 for range reduction.
    const float fx = c * kLog2e + 0.5f;
    float n        = static_cast<float>(static_cast<int32_t>(fx));
    n              = n > fx ? n - 1.0f : n;
    const float r  = c - n * kC1 - n * kC2;
    const float r2 = r * r;
    float p        = 1.9875691500e-4f;
    p              = p * r + 1.3981999507e-3f;
    p              = p * r + 8.3334519073e-3f;
    p              = p * r + 4.1665795894e-2f;
    p              = p * r + 1.6666665459e-1f;
    p              = p * r + 5.0000001201e-1f;
    const float er = p * r2 + r + 1.0f;

    // Both factors are normal. Only the last multiplication can round into the subnormal range.
    const auto ni   = static_cast<int32_t>(n);
    const int32_t h = ni >> 1;
    const float s1  = floatFromBits(static_cast<uint32_t>(h + 127) << 23);
    const float s2  = floatFromBits(static_cast<uint32_t>(ni - h + 127) << 23);
    const float y   = er * s1 * s2;
    return isNan ? x + x : (x > kMax ? floatFromBits(0x7f800000u) : (x < kMin ? 0.0f : y));
}

CAMEL_VMATH_FUNCTION float tanh(float x) {
    const float a = x < 0.0f ? -x : x;
    const float t = 1.0f - 2.0f / (exp(2.0f * a) + 1.0f);
    return x < 0.0f ? -t : t;
}

CAMEL_VMATH_FUNCTION float sigmoid(float x) { return 1.0f / (1.0f + exp(-x)); }

constexpr float kGeluScale = 0.7978845608028654f; // sqrt(2 / pi)
constexpr float kGeluCubic = 0.044715f;

CAMEL_VMATH_FUNCTION float geluPolynomial(float x) {
    return kGeluScale * (x + kGeluCubic * x * x * x);
}

CAMEL_VMATH_FUNCTION float gelu(float x) {
    return 0.5f * x * (1.0f + tanh(geluPolynomial(x)));
}

CAMEL_VMATH_FUNCTION float geluGrad(float x, float dy) {
    const float t     = tanh(geluPolynomial(x));
    const float slope = 0.5f * (1.0f + t) +
                        0.5f * x * (1.0f - t * t) * kGeluScale *
                            (1.0f + 3.0f * kGeluCubic * x * x);
    return dy * slope;
}
)
