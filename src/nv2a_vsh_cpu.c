#include "nv2a_vsh_cpu.h"

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#define _X 0
#define _Y 1
#define _Z 2
#define _W 3
#define COMP(array, index, component) (array[(index) * 4 + component])

#define SIGN_MASK 0x80000000u
#define MAGNITUDE_MASK 0x7FFFFFFFu
#define EXPONENT_MASK 0x7F800000u

// NaN results produced by the hardware's arithmetic units.
static const uint32_t kCanonicalNaN = 0x7FFFFFFF;

static inline uint32_t to_bits(float value) {
  uint32_t ret;
  memcpy(&ret, &value, sizeof(ret));
  return ret;
}

static inline float from_bits(uint32_t bits) {
  float ret;
  memcpy(&ret, &bits, sizeof(ret));
  return ret;
}

static inline bool is_nan_bits(uint32_t bits) {
  return (bits & MAGNITUDE_MASK) > EXPONENT_MASK;
}

static inline bool has_sign(float value) { return to_bits(value) & SIGN_MASK; }

static inline void broadcast(float* out, float value) {
  out[0] = value;
  out[1] = value;
  out[2] = value;
  out[3] = value;
}

// nv2a arithmetic treats denormal inputs and results as zero with the same
// sign. Comparisons and MIN/MAX/MOV preserve denormals.
static inline float flush_denormal(float value) {
  uint32_t bits = to_bits(value);
  if (!(bits & EXPONENT_MASK)) {
    return from_bits(bits & SIGN_MASK);
  }
  return value;
}

// nv2a compares values as sign-magnitude integers, so -0 < +0 and positive
// NaNs sort above +inf. Negative NaNs sorting below -inf follows from this
// model but has not been measured on hardware.
static inline int64_t sort_key(float value) {
  uint32_t bits = to_bits(value);
  if (bits & SIGN_MASK) {
    return -(int64_t)(bits & MAGNITUDE_MASK) - 1;
  }
  return bits;
}

// Overflow from finite operands saturates to the largest finite value.
static inline float clamp_finite_overflow(float result, float a, float b) {
  if (isinf(result) && !isinf(a) && !isinf(b)) {
    return from_bits((to_bits(result) & SIGN_MASK) | 0x7F7FFFFF);
  }
  return result;
}

// Zero times anything (including inf and NaN) is +0 on nv2a.
static inline float nv2a_mul(float a, float b) {
  a = flush_denormal(a);
  b = flush_denormal(b);
  if (a == 0.0f || b == 0.0f) {
    return 0.0f;
  }
  if (isnan(a) || isnan(b)) {
    return from_bits(kCanonicalNaN);
  }
  return flush_denormal(clamp_finite_overflow(a * b, a, b));
}

static inline float nv2a_add(float a, float b) {
  a = flush_denormal(a);
  b = flush_denormal(b);
  float result = a + b;
  if (isnan(result)) {
    return from_bits(kCanonicalNaN);
  }
  result = flush_denormal(clamp_finite_overflow(result, a, b));
  if (result == 0.0f) {
    return 0.0f;
  }
  return result;
}

static inline float nv2a_dot3(const float* inputs) {
  float result = nv2a_mul(COMP(inputs, 0, _X), COMP(inputs, 1, _X));
  result = nv2a_add(result, nv2a_mul(COMP(inputs, 0, _Y), COMP(inputs, 1, _Y)));
  return nv2a_add(result, nv2a_mul(COMP(inputs, 0, _Z), COMP(inputs, 1, _Z)));
}

void nv2a_vsh_cpu_mov(float* out, const float* inputs) {
  memcpy(out, inputs, sizeof(float) * 4);
}

void nv2a_vsh_cpu_arl(float* out, const float* inputs) {
  broadcast(out, floorf(COMP(inputs, 0, _X) + 0.001f));
}

void nv2a_vsh_cpu_mul(float* out, const float* inputs) {
  for (uint32_t i = 0; i < 4; ++i) {
    out[i] = nv2a_mul(COMP(inputs, 0, i), COMP(inputs, 1, i));
  }
}

void nv2a_vsh_cpu_add(float* out, const float* inputs) {
  for (uint32_t i = 0; i < 4; ++i) {
    out[i] = nv2a_add(COMP(inputs, 0, i), COMP(inputs, 1, i));
  }
}

void nv2a_vsh_cpu_mad(float* out, const float* inputs) {
  for (uint32_t i = 0; i < 4; ++i) {
    out[i] = nv2a_add(nv2a_mul(COMP(inputs, 0, i), COMP(inputs, 1, i)),
                      COMP(inputs, 2, i));
  }
}

void nv2a_vsh_cpu_dp3(float* out, const float* inputs) {
  broadcast(out, nv2a_dot3(inputs));
}

void nv2a_vsh_cpu_dph(float* out, const float* inputs) {
  broadcast(out, nv2a_add(nv2a_dot3(inputs), COMP(inputs, 1, _W)));
}

void nv2a_vsh_cpu_dp4(float* out, const float* inputs) {
  broadcast(out, nv2a_add(nv2a_dot3(inputs),
                          nv2a_mul(COMP(inputs, 0, _W), COMP(inputs, 1, _W))));
}

void nv2a_vsh_cpu_dst(float* out, const float* inputs) {
  out[0] = 1.0f;
  out[1] = nv2a_mul(COMP(inputs, 0, _Y), COMP(inputs, 1, _Y));
  out[2] = COMP(inputs, 0, _Z);
  out[3] = COMP(inputs, 1, _W);
}

void nv2a_vsh_cpu_min(float* out, const float* inputs) {
  for (uint32_t i = 0; i < 4; ++i) {
    float a = COMP(inputs, 0, i);
    float b = COMP(inputs, 1, i);
    out[i] = sort_key(a) < sort_key(b) ? a : b;
  }
}

void nv2a_vsh_cpu_max(float* out, const float* inputs) {
  for (uint32_t i = 0; i < 4; ++i) {
    float a = COMP(inputs, 0, i);
    float b = COMP(inputs, 1, i);
    out[i] = sort_key(a) > sort_key(b) ? a : b;
  }
}

void nv2a_vsh_cpu_slt(float* out, const float* inputs) {
  for (uint32_t i = 0; i < 4; ++i) {
    bool less = sort_key(COMP(inputs, 0, i)) < sort_key(COMP(inputs, 1, i));
    out[i] = less ? 1.0f : 0.0f;
  }
}

void nv2a_vsh_cpu_sge(float* out, const float* inputs) {
  for (uint32_t i = 0; i < 4; ++i) {
    bool less = sort_key(COMP(inputs, 0, i)) < sort_key(COMP(inputs, 1, i));
    out[i] = less ? 0.0f : 1.0f;
  }
}

// Computes 1/in with nv2a handling of NaN, signed zero and denormals.
static inline float nv2a_reciprocal(float in) {
  in = flush_denormal(in);
  if (isnan(in)) {
    return from_bits(kCanonicalNaN);
  }
  if (in == 1.0f) {
    return 1.0f;
  }
  if (in == 0.0f) {
    return has_sign(in) ? -INFINITY : INFINITY;
  }
  return flush_denormal(1.0f / in);
}

void nv2a_vsh_cpu_rcp(float* out, const float* inputs) {
  broadcast(out, nv2a_reciprocal(COMP(inputs, 0, _X)));
}

static const uint32_t kRCCMin = 0x1F800000;  // 2^-64
static const uint32_t kRCCMax = 0x5F800000;  // 2^64

void nv2a_vsh_cpu_rcc(float* out, const float* inputs) {
  float result = nv2a_reciprocal(COMP(inputs, 0, _X));
  if (!isnan(result)) {
    uint32_t bits = to_bits(result);
    uint32_t magnitude = bits & MAGNITUDE_MASK;
    if (magnitude < kRCCMin) {
      magnitude = kRCCMin;
    } else if (magnitude > kRCCMax) {
      magnitude = kRCCMax;
    }
    result = from_bits((bits & SIGN_MASK) | magnitude);
  }
  broadcast(out, result);
}

void nv2a_vsh_cpu_rsq(float* out, const float* inputs) {
  float in = fabsf(flush_denormal(COMP(inputs, 0, _X)));
  float result;
  if (isnan(in)) {
    result = from_bits(kCanonicalNaN);
  } else if (in == 1.0f) {
    result = 1.0f;
  } else if (in == 0.0f) {
    result = INFINITY;
  } else {
    result = flush_denormal(1.0f / sqrtf(in));
  }
  broadcast(out, result);
}

// The ILU's z results for EXP (2^p), LOG (log2 of the mantissa) and LIT (the
// power) use 33-entry tables, interpolated linearly. The tables are the
// hardware values measured by nxdk_pgraph_tests' vertex_shader_ilu_precision
// tests (EXPP_Z and LOGP_Z; golden results in nxdk_pgraph_tests_golden_results).

// 2^(j / 32)'s 23-bit mantissa fraction, j = 0..32.
static const uint32_t kExp2FracTable[33] = {
    0x000000, 0x02CE00, 0x05AA00, 0x089800, 0x0B9600, 0x0EA400, 0x11C400,
    0x14F600, 0x183800, 0x1B8E00, 0x1EF600, 0x227000, 0x25FE00, 0x29A200,
    0x2D5800, 0x312400, 0x350600, 0x38FC00, 0x3D0800, 0x412C00, 0x456800,
    0x49BA00, 0x4E2400, 0x52A800, 0x574600, 0x5BFC00, 0x60CE00, 0x65B800,
    0x6AC200, 0x6FE400, 0x752600, 0x7A8800, 0x7FFE00,
};

// log2(1 + j / 32) * 2^18, j = 0..32.
static const uint32_t kLog2MantissaTable[33] = {
    0x00000, 0x02DB6, 0x059BD, 0x08493, 0x0AE2D, 0x0D6A6, 0x0FE20, 0x12468,
    0x149CE, 0x16E47, 0x191DF, 0x1B4A1, 0x1D696, 0x1F7C9, 0x2183F, 0x23804,
    0x2571E, 0x27592, 0x2936B, 0x2B0AB, 0x2CD5A, 0x2E97C, 0x3051A, 0x32035,
    0x33AD3, 0x354F7, 0x36EA9, 0x387E9, 0x3A0BD, 0x3B928, 0x3D12B, 0x3E8D5,
    0x3FFFF,
};

// The 23-bit mantissa fraction of 2^f for f in [0, 1): f truncated to 13 bits,
// then the table interpolated between its entries.
static uint32_t exp2_fraction_bits(float f) {
  uint32_t F = (uint32_t)(f * 8192.0f);
  if (F > 8191) {
    F = 8191;
  }
  uint32_t j = F >> 8;
  uint32_t r = F & 255;
  uint32_t a = kExp2FracTable[j];
  uint32_t b = kExp2FracTable[j + 1];
  return a + (((b - a) * r) >> 8);
}

// 2^p for finite p: 2^floor(p) times the table's 2^frac. Results below 2^-126
// are zero; results with an exponent of 128 or more are +inf.
static float exp2_table_z(float p) {
  float fl = floorf(p);
  if (fl < -126.0f) {
    return 0.0f;
  }
  if (fl > 127.0f) {
    return from_bits(EXPONENT_MASK);
  }
  uint32_t exponent = (uint32_t)((int32_t)fl + 127);
  return from_bits((exponent << 23) | exp2_fraction_bits(p - fl));
}

// log2 of a positive normal float (bits), from the table. The exponent plus
// the table's log2 of the mantissa is computed exactly in units of 2^-26 and
// truncated toward zero to a float.
static float log2_table_z(uint32_t bits) {
  int32_t e = (int32_t)(bits >> 23) - 127;
  uint32_t F = (bits & 0x7FFFFF) >> 10;
  uint32_t j = F >> 8;
  uint32_t r = F & 255;
  uint32_t la = kLog2MantissaTable[j];
  uint32_t lb = kLog2MantissaTable[j + 1];
  uint32_t n = la * 256 + (lb - la) * r;  // log2(mantissa) * 2^26
  int64_t sum = ((int64_t)e << 26) + n;
  uint64_t magnitude = sum < 0 ? (uint64_t)-sum : (uint64_t)sum;
  if (magnitude == 0) {
    return 0.0f;
  }
  int m = 0;
  while ((magnitude >> (m + 1)) != 0) {
    ++m;
  }
  uint64_t top = m >= 23 ? magnitude >> (m - 23) : magnitude << (23 - m);
  uint32_t sign = sum < 0 ? SIGN_MASK : 0;
  return from_bits(sign | ((uint32_t)(m - 26 + 127) << 23) |
                   ((uint32_t)top & 0x7FFFFF));
}

// LIT's z: n_dot_h^power, where n_dot_h is non-negative (or NaN) and power
// is not NaN.
static float lit_power_z(float n_dot_h, float power) {
  // The power is clamped to [-128, 128 - 2^-17] (0x42FFFFFF).
  const float kPowerMax = from_bits(0x42FFFFFF);
  if (power == 0.0f) {
    return 1.0f;
  }
  if (isnan(n_dot_h)) {
    return from_bits(kCanonicalNaN);
  }
  if (n_dot_h == 0.0f) {
    return power < 0.0f ? INFINITY : 0.0f;
  }
  if (isinf(n_dot_h)) {
    return power < 0.0f ? 0.0f : INFINITY;
  }
  power = power < -128.0f ? -128.0f : (power > kPowerMax ? kPowerMax : power);
  float p = log2_table_z(to_bits(n_dot_h));
  p = p * power;
  return p >= 128.0f ? INFINITY : exp2_table_z(p);
}

void nv2a_vsh_cpu_exp(float* out, const float* inputs) {
  float in = COMP(inputs, 0, _X);
  out[3] = 1.0f;
  if (isnan(in)) {
    out[0] = INFINITY;
    out[1] = in;
    out[2] = from_bits(kCanonicalNaN);
    return;
  }

  in = flush_denormal(in);
  if (isinf(in)) {
    out[0] = in > 0.0f ? INFINITY : 0.0f;
    out[1] = 0.0f;
    out[2] = out[0];
    return;
  }

  // A negative input is rounded toward -inf to a multiple of 2^-23 before the
  // fraction is taken, except that one smaller in magnitude than 2^-23 gives
  // (1, 1, 1, 1). Positive inputs are not rounded.
  static const float kFractionScale = 8388608.0f;  // 2^23
  if (in < 0.0f && in > -kFractionScale) {
    if (in > -1.0f / kFractionScale) {
      broadcast(out, 1.0f);
      return;
    }
    in = floorf(in * kFractionScale) / kFractionScale;
  }

  float tmp = floorf(in);
  out[0] = flush_denormal(powf(2.0f, tmp));
  out[1] = in - tmp;
  out[2] = exp2_table_z(in);
}

void nv2a_vsh_cpu_log(float* out, const float* inputs) {
  float tmp = fabsf(flush_denormal(COMP(inputs, 0, _X)));
  out[3] = 1.0f;
  if (isnan(tmp)) {
    out[0] = tmp;
    out[1] = tmp;
    out[2] = tmp;
  } else if (tmp == 0.0f) {
    out[0] = -INFINITY;
    out[1] = 1.0f;
    out[2] = -INFINITY;
  } else if (isinf(tmp)) {
    out[0] = INFINITY;
    out[1] = 1.0f;
    out[2] = INFINITY;
  } else {
    // frexpf returns values that do not match nv2a, so the exponent is
    // extracted manually.
    uint32_t tmp_int = to_bits(tmp);
    int32_t exponent = (int32_t)((tmp_int >> 23) & 0xFF) - 127;
    uint32_t mantissa = (tmp_int & 0x7FFFFF) | 0x3F800000;

    out[0] = (float)exponent;
    out[1] = from_bits(mantissa);
    out[2] = log2_table_z(tmp_int);
  }
}

void nv2a_vsh_cpu_lit(float* out, const float* inputs) {
  out[0] = 1.0f;
  out[1] = 0.0f;
  out[2] = 0.0f;
  out[3] = 1.0f;

  float n_dot_l = inputs[0];
  if (sort_key(n_dot_l) <= sort_key(0.0f)) {
    return;
  }
  // Y passes N.L through unflushed, but a denormal N.L does not enable Z.
  out[1] = n_dot_l;
  if (sort_key(flush_denormal(n_dot_l)) <= sort_key(0.0f)) {
    return;
  }

  // Negative N.H (including -0) is treated as +0, but NaN N.H propagates
  // regardless of sign.
  float n_dot_h = flush_denormal(inputs[1]);
  if (!isnan(n_dot_h) && has_sign(n_dot_h)) {
    n_dot_h = 0.0f;
  }
  float power = flush_denormal(inputs[3]);
  if (isnan(power)) {
    out[2] = from_bits(kCanonicalNaN);
    return;
  }
  out[2] = lit_power_z(n_dot_h, power);
}
