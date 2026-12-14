// SPDX-License-Identifier: MIT
#include "Interface/Core/Interpreter/Fallbacks/AVX512Fallbacks.h"

#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>

namespace FEXCore::CPU {

namespace {

constexpr uint32_t F32_QNAN_INDEF = 0xFFC00000U;
constexpr uint64_t F64_QNAN_INDEF = 0xFFF8000000000000ULL;

static inline uint32_t X86RModeToARM64(uint32_t rm) {
  // x86:   0=RN, 1=RD(-Inf), 2=RU(+Inf), 3=RZ
  // ARM64: 0=RN, 1=RP(+Inf), 2=RM(-Inf), 3=RZ
  constexpr uint32_t Map[4] = {0, 2, 1, 3};
  return Map[rm & 3];
}

static inline uint32_t ARM64RModeToX86(uint32_t arm) {
  constexpr uint32_t Map[4] = {0, 2, 1, 3};
  return Map[arm & 3];
}

static inline uint64_t ReadFPCR() {
#if defined(__aarch64__)
  uint64_t fpcr;
  asm volatile("mrs %0, fpcr" : "=r"(fpcr));
  return fpcr;
#else
  return 0;
#endif
}

static inline void WriteFPCR(uint64_t fpcr) {
#if defined(__aarch64__)
  asm volatile("msr fpcr, %0" : : "r"(fpcr) : "memory");
#else
  (void)fpcr;
#endif
}

struct ScopedRMode {
  uint64_t SavedFPCR;
  bool Active;

  explicit ScopedRMode(bool Enable, uint32_t X86RM)
    : SavedFPCR(ReadFPCR())
    , Active(Enable) {
    if (Active) {
      uint64_t NewFPCR = (SavedFPCR & ~(3ULL << 22)) | (static_cast<uint64_t>(X86RModeToARM64(X86RM)) << 22);
      WriteFPCR(NewFPCR);
    }
  }
  ~ScopedRMode() {
    if (Active) {
      WriteFPCR(SavedFPCR);
    }
  }

  uint32_t ActiveX86RMode(bool HasOverride, uint32_t OverrideRM) const {
    if (HasOverride) {
      return OverrideRM & 3;
    }
    return ARM64RModeToX86(static_cast<uint32_t>((SavedFPCR >> 22) & 3));
  }
};

// Hardware FP helpers that Clang cannot fold or reorder across FPCR changes.
static inline float HWAdd(float a, float b) {
#if defined(__aarch64__)
  float r;
  asm volatile("fadd %s0, %s1, %s2" : "=w"(r) : "w"(a), "w"(b));
  return r;
#else
  return a + b;
#endif
}
static inline double HWAdd(double a, double b) {
#if defined(__aarch64__)
  double r;
  asm volatile("fadd %d0, %d1, %d2" : "=w"(r) : "w"(a), "w"(b));
  return r;
#else
  return a + b;
#endif
}
static inline float HWSub(float a, float b) {
#if defined(__aarch64__)
  float r;
  asm volatile("fsub %s0, %s1, %s2" : "=w"(r) : "w"(a), "w"(b));
  return r;
#else
  return a - b;
#endif
}
static inline double HWSub(double a, double b) {
#if defined(__aarch64__)
  double r;
  asm volatile("fsub %d0, %d1, %d2" : "=w"(r) : "w"(a), "w"(b));
  return r;
#else
  return a - b;
#endif
}
static inline float HWMul(float a, float b) {
#if defined(__aarch64__)
  float r;
  asm volatile("fmul %s0, %s1, %s2" : "=w"(r) : "w"(a), "w"(b));
  return r;
#else
  return a * b;
#endif
}
static inline double HWMul(double a, double b) {
#if defined(__aarch64__)
  double r;
  asm volatile("fmul %d0, %d1, %d2" : "=w"(r) : "w"(a), "w"(b));
  return r;
#else
  return a * b;
#endif
}
static inline float HWDiv(float a, float b) {
#if defined(__aarch64__)
  float r;
  asm volatile("fdiv %s0, %s1, %s2" : "=w"(r) : "w"(a), "w"(b));
  return r;
#else
  return a / b;
#endif
}
static inline double HWDiv(double a, double b) {
#if defined(__aarch64__)
  double r;
  asm volatile("fdiv %d0, %d1, %d2" : "=w"(r) : "w"(a), "w"(b));
  return r;
#else
  return a / b;
#endif
}
static inline float HWSqrt(float a) {
#if defined(__aarch64__)
  float r;
  asm volatile("fsqrt %s0, %s1" : "=w"(r) : "w"(a));
  return r;
#else
  return std::sqrt(a);
#endif
}
static inline double HWSqrt(double a) {
#if defined(__aarch64__)
  double r;
  asm volatile("fsqrt %d0, %d1" : "=w"(r) : "w"(a));
  return r;
#else
  return std::sqrt(a);
#endif
}
static inline float HWFma(float a, float b, float c) {
#if defined(__aarch64__)
  float r;
  asm volatile("fmadd %s0, %s1, %s2, %s3" : "=w"(r) : "w"(a), "w"(b), "w"(c));
  return r;
#else
  return std::fma(a, b, c);
#endif
}
static inline double HWFma(double a, double b, double c) {
#if defined(__aarch64__)
  double r;
  asm volatile("fmadd %d0, %d1, %d2, %d3" : "=w"(r) : "w"(a), "w"(b), "w"(c));
  return r;
#else
  return std::fma(a, b, c);
#endif
}
static inline double HWRint(double a, uint32_t x86_rm) {
#if defined(__aarch64__)
  double r;
  switch (x86_rm & 3) {
  case 0: asm volatile("frintn %d0, %d1" : "=w"(r) : "w"(a)); break;
  case 1: asm volatile("frintm %d0, %d1" : "=w"(r) : "w"(a)); break;
  case 2: asm volatile("frintp %d0, %d1" : "=w"(r) : "w"(a)); break;
  default: asm volatile("frintz %d0, %d1" : "=w"(r) : "w"(a)); break;
  }
  return r;
#else
  switch (x86_rm & 3) {
  case 0: return std::nearbyint(a);
  case 1: return std::floor(a);
  case 2: return std::ceil(a);
  default: return std::trunc(a);
  }
#endif
}
static inline float HWCvtD2F(double a) {
#if defined(__aarch64__)
  float r;
  asm volatile("fcvt %s0, %d1" : "=w"(r) : "w"(a));
  return r;
#else
  return static_cast<float>(a);
#endif
}
static inline float HWCvtI32ToF(int32_t a) {
#if defined(__aarch64__)
  float r;
  asm volatile("scvtf %s0, %w1" : "=w"(r) : "r"(a));
  return r;
#else
  return static_cast<float>(a);
#endif
}
static inline float HWCvtU32ToF(uint32_t a) {
#if defined(__aarch64__)
  float r;
  asm volatile("ucvtf %s0, %w1" : "=w"(r) : "r"(a));
  return r;
#else
  return static_cast<float>(a);
#endif
}
static inline float HWCvtI64ToF(int64_t a) {
#if defined(__aarch64__)
  float r;
  asm volatile("scvtf %s0, %x1" : "=w"(r) : "r"(a));
  return r;
#else
  return static_cast<float>(a);
#endif
}
static inline float HWCvtU64ToF(uint64_t a) {
#if defined(__aarch64__)
  float r;
  asm volatile("ucvtf %s0, %x1" : "=w"(r) : "r"(a));
  return r;
#else
  return static_cast<float>(a);
#endif
}
static inline double HWCvtI64ToD(int64_t a) {
#if defined(__aarch64__)
  double r;
  asm volatile("scvtf %d0, %x1" : "=w"(r) : "r"(a));
  return r;
#else
  return static_cast<double>(a);
#endif
}
static inline double HWCvtU64ToD(uint64_t a) {
#if defined(__aarch64__)
  double r;
  asm volatile("ucvtf %d0, %x1" : "=w"(r) : "r"(a));
  return r;
#else
  return static_cast<double>(a);
#endif
}

static inline bool IsNaNF(float x) {
  return (std::bit_cast<uint32_t>(x) & 0x7FFFFFFFU) > 0x7F800000U;
}
static inline bool IsNaND(double x) {
  return (std::bit_cast<uint64_t>(x) & 0x7FFFFFFFFFFFFFFFULL) > 0x7FF0000000000000ULL;
}
static inline float QuietizeF(float x) {
  return std::bit_cast<float>(std::bit_cast<uint32_t>(x) | 0x00400000U);
}
static inline double QuietizeD(double x) {
  return std::bit_cast<double>(std::bit_cast<uint64_t>(x) | 0x0008000000000000ULL);
}
static inline float IndefF() {
  return std::bit_cast<float>(F32_QNAN_INDEF);
}
static inline double IndefD() {
  return std::bit_cast<double>(F64_QNAN_INDEF);
}

// X86 32-predicate FP comparison (returns 0 or 1).
template<typename T>
static inline bool EvalFPCmp(T a, T b, uint8_t pred) {
  const bool unord = std::isnan(a) || std::isnan(b);
  const bool eq = !unord && (a == b);
  const bool lt = !unord && (a < b);
  const bool gt = !unord && (a > b);

  switch (pred & 0x1F) {
  case 0x00: return eq;                  // EQ_OQ
  case 0x01: return lt;                  // LT_OS
  case 0x02: return lt || eq;            // LE_OS
  case 0x03: return unord;               // UNORD_Q
  case 0x04: return !eq;                 // NEQ_UQ
  case 0x05: return !lt;                 // NLT_US
  case 0x06: return !(lt || eq);         // NLE_US
  case 0x07: return !unord;              // ORD_Q
  case 0x08: return eq || unord;         // EQ_UQ
  case 0x09: return !(gt || eq);         // NGE_US (lt || unord)
  case 0x0A: return !gt;                 // NGT_US (lt || eq || unord)
  case 0x0B: return false;               // FALSE_OQ
  case 0x0C: return !unord && !eq;       // NEQ_OQ
  case 0x0D: return gt || eq;            // GE_OS
  case 0x0E: return gt;                  // GT_OS
  case 0x0F: return true;                // TRUE_UQ
  case 0x10: return eq;                  // EQ_OS
  case 0x11: return lt;                  // LT_OQ
  case 0x12: return lt || eq;            // LE_OQ
  case 0x13: return unord;               // UNORD_S
  case 0x14: return !eq;                 // NEQ_US
  case 0x15: return !lt;                 // NLT_UQ
  case 0x16: return !(lt || eq);         // NLE_UQ
  case 0x17: return !unord;              // ORD_S
  case 0x18: return eq || unord;         // EQ_US
  case 0x19: return !(gt || eq);         // NGE_UQ
  case 0x1A: return !gt;                 // NGT_UQ
  case 0x1B: return false;               // FALSE_OS
  case 0x1C: return !unord && !eq;       // NEQ_OS
  case 0x1D: return gt || eq;            // GE_OQ
  case 0x1E: return gt;                  // GT_OQ
  case 0x1F: return true;                // TRUE_US
  default: return false;
  }
}

static inline bool EvalFPClassF(float x, uint8_t imm8) {
  uint32_t u = std::bit_cast<uint32_t>(x);
  bool sign = (u >> 31) != 0;
  uint32_t exp = (u >> 23) & 0xFF;
  uint32_t frac = u & 0x7FFFFFU;

  if (exp == 0xFF) {
    if (frac == 0) {
      return (imm8 & (sign ? (1u << 4) : (1u << 3))) != 0; // -Inf / +Inf
    }
    bool is_qnan = (frac & 0x400000U) != 0;
    return (imm8 & (is_qnan ? (1u << 0) : (1u << 7))) != 0; // QNaN / SNaN
  }
  if (exp == 0 && frac == 0) {
    return (imm8 & (sign ? (1u << 2) : (1u << 1))) != 0; // -0.0 / +0.0
  }
  bool res = false;
  if (exp == 0 && frac != 0 && (imm8 & (1u << 5))) {
    res = true; // Denormal
  }
  if (sign && (imm8 & (1u << 6))) {
    res = true; // Finite negative
  }
  return res;
}

static inline bool EvalFPClassD(double x, uint8_t imm8) {
  uint64_t u = std::bit_cast<uint64_t>(x);
  bool sign = (u >> 63) != 0;
  uint64_t exp = (u >> 52) & 0x7FF;
  uint64_t frac = u & 0x000FFFFFFFFFFFFFULL;

  if (exp == 0x7FF) {
    if (frac == 0) {
      return (imm8 & (sign ? (1u << 4) : (1u << 3))) != 0;
    }
    bool is_qnan = (frac & 0x0008000000000000ULL) != 0;
    return (imm8 & (is_qnan ? (1u << 0) : (1u << 7))) != 0;
  }
  if (exp == 0 && frac == 0) {
    return (imm8 & (sign ? (1u << 2) : (1u << 1))) != 0;
  }
  bool res = false;
  if (exp == 0 && frac != 0 && (imm8 & (1u << 5))) {
    res = true;
  }
  if (sign && (imm8 & (1u << 6))) {
    res = true;
  }
  return res;
}

static inline float EvalRcp14F(float x) {
  if (IsNaNF(x)) {
    return QuietizeF(x);
  }
  uint32_t u = std::bit_cast<uint32_t>(x);
  uint32_t sign = u & 0x80000000U;
  uint32_t abs_u = u & 0x7FFFFFFFU;
  if (abs_u == 0) {
    return std::bit_cast<float>(sign | 0x7F800000U); // ±Inf
  }
  if (abs_u == 0x7F800000U) {
    return std::bit_cast<float>(sign); // ±0.0
  }
  double d = 1.0 / static_cast<double>(x);
  float r = static_cast<float>(d);
  // Ensure sign matches x on overflow/underflow
  return std::bit_cast<float>((std::bit_cast<uint32_t>(r) & 0x7FFFFFFFU) | sign);
}

static inline double EvalRcp14D(double x) {
  if (IsNaND(x)) {
    return QuietizeD(x);
  }
  uint64_t u = std::bit_cast<uint64_t>(x);
  uint64_t sign = u & 0x8000000000000000ULL;
  uint64_t abs_u = u & 0x7FFFFFFFFFFFFFFFULL;
  if (abs_u == 0) {
    return std::bit_cast<double>(sign | 0x7FF0000000000000ULL);
  }
  if (abs_u == 0x7FF0000000000000ULL) {
    return std::bit_cast<double>(sign);
  }
  double r = 1.0 / x;
  return std::bit_cast<double>((std::bit_cast<uint64_t>(r) & 0x7FFFFFFFFFFFFFFFULL) | sign);
}

static inline float EvalRsqrt14F(float x) {
  if (IsNaNF(x)) {
    return QuietizeF(x);
  }
  uint32_t u = std::bit_cast<uint32_t>(x);
  uint32_t sign = u & 0x80000000U;
  uint32_t abs_u = u & 0x7FFFFFFFU;
  if (abs_u == 0) {
    return std::bit_cast<float>(sign | 0x7F800000U); // ±0 -> ±Inf
  }
  if (sign != 0) {
    return IndefF(); // negative non-zero or -Inf -> -QNaN
  }
  if (abs_u == 0x7F800000U) {
    return 0.0f; // +Inf -> +0
  }
  return static_cast<float>(1.0 / std::sqrt(static_cast<double>(x)));
}

static inline double EvalRsqrt14D(double x) {
  if (IsNaND(x)) {
    return QuietizeD(x);
  }
  uint64_t u = std::bit_cast<uint64_t>(x);
  uint64_t sign = u & 0x8000000000000000ULL;
  uint64_t abs_u = u & 0x7FFFFFFFFFFFFFFFULL;
  if (abs_u == 0) {
    return std::bit_cast<double>(sign | 0x7FF0000000000000ULL);
  }
  if (sign != 0) {
    return IndefD();
  }
  if (abs_u == 0x7FF0000000000000ULL) {
    return 0.0;
  }
  return 1.0 / std::sqrt(x);
}

static inline float EvalGetExpF(float x) {
  if (IsNaNF(x)) {
    return QuietizeF(x);
  }
  uint32_t abs_u = std::bit_cast<uint32_t>(x) & 0x7FFFFFFFU;
  if (abs_u == 0) {
    return -std::numeric_limits<float>::infinity();
  }
  if (abs_u == 0x7F800000U) {
    return std::numeric_limits<float>::infinity();
  }
  int exp = static_cast<int>(abs_u >> 23) - 127;
  if (abs_u < 0x00800000U) {
    // Subnormal
    int lz = std::countl_zero(abs_u) - 8; // leading zeros in 24-bit significand
    exp = -126 - lz;
  }
  return static_cast<float>(exp);
}

static inline double EvalGetExpD(double x) {
  if (IsNaND(x)) {
    return QuietizeD(x);
  }
  uint64_t abs_u = std::bit_cast<uint64_t>(x) & 0x7FFFFFFFFFFFFFFFULL;
  if (abs_u == 0) {
    return -std::numeric_limits<double>::infinity();
  }
  if (abs_u == 0x7FF0000000000000ULL) {
    return std::numeric_limits<double>::infinity();
  }
  int exp = static_cast<int>(abs_u >> 52) - 1023;
  if (abs_u < 0x0010000000000000ULL) {
    int lz = std::countl_zero(abs_u) - 11;
    exp = -1022 - lz;
  }
  return static_cast<double>(exp);
}

static inline float EvalGetMantF(float x, uint8_t imm8) {
  if (IsNaNF(x)) {
    return QuietizeF(x);
  }
  uint32_t u = std::bit_cast<uint32_t>(x);
  bool sign = (u >> 31) != 0;
  uint32_t abs_u = u & 0x7FFFFFFFU;
  uint8_t interv = imm8 & 0x3;
  uint8_t sc = (imm8 >> 2) & 0x3;

  if (abs_u == 0) {
    uint32_t out_sign = (sc & 1) ? 0U : (u & 0x80000000U);
    return std::bit_cast<float>(out_sign | 0x3F800000U);
  }
  if (sign && (sc & 2)) {
    return IndefF();
  }
  uint32_t out_sign = (sc & 1) ? 0U : (u & 0x80000000U);
  if (abs_u == 0x7F800000U) {
    return std::bit_cast<float>(out_sign | 0x3F800000U);
  }

  int exp = static_cast<int>(abs_u >> 23) - 127;
  uint32_t frac = abs_u & 0x7FFFFFU;
  if (abs_u < 0x00800000U) {
    int lz = std::countl_zero(abs_u) - 8;
    exp = -126 - lz;
    frac = (abs_u << lz) & 0x7FFFFFU;
  }

  uint32_t mant_exp = 127; // [1, 2)
  switch (interv) {
  case 0: break; // [1, 2)
  case 1:
    if (exp & 1) {
      mant_exp = 126; // [0.5, 1)
    }
    break;
  case 2: mant_exp = 126; break; // [0.5, 1)
  case 3:
    if (frac >= 0x400000U) { // >= 1.5
      mant_exp = 126;
    }
    break;
  }
  return std::bit_cast<float>(out_sign | (mant_exp << 23) | frac);
}

static inline double EvalGetMantD(double x, uint8_t imm8) {
  if (IsNaND(x)) {
    return QuietizeD(x);
  }
  uint64_t u = std::bit_cast<uint64_t>(x);
  bool sign = (u >> 63) != 0;
  uint64_t abs_u = u & 0x7FFFFFFFFFFFFFFFULL;
  uint8_t interv = imm8 & 0x3;
  uint8_t sc = (imm8 >> 2) & 0x3;

  if (abs_u == 0) {
    uint64_t out_sign = (sc & 1) ? 0ULL : (u & 0x8000000000000000ULL);
    return std::bit_cast<double>(out_sign | 0x3FF0000000000000ULL);
  }
  if (sign && (sc & 2)) {
    return IndefD();
  }
  uint64_t out_sign = (sc & 1) ? 0ULL : (u & 0x8000000000000000ULL);
  if (abs_u == 0x7FF0000000000000ULL) {
    return std::bit_cast<double>(out_sign | 0x3FF0000000000000ULL);
  }

  int exp = static_cast<int>(abs_u >> 52) - 1023;
  uint64_t frac = abs_u & 0x000FFFFFFFFFFFFFULL;
  if (abs_u < 0x0010000000000000ULL) {
    int lz = std::countl_zero(abs_u) - 11;
    exp = -1022 - lz;
    frac = (abs_u << lz) & 0x000FFFFFFFFFFFFFULL;
  }

  uint64_t mant_exp = 1023;
  switch (interv) {
  case 0: break;
  case 1:
    if (exp & 1) {
      mant_exp = 1022;
    }
    break;
  case 2: mant_exp = 1022; break;
  case 3:
    if (frac >= 0x0008000000000000ULL) {
      mant_exp = 1022;
    }
    break;
  }
  return std::bit_cast<double>(out_sign | (mant_exp << 52) | frac);
}

static inline double EvalRndScaleD(double x, uint8_t imm8, uint32_t mxcsr_rm) {
  if (IsNaND(x)) {
    return QuietizeD(x);
  }
  uint64_t u = std::bit_cast<uint64_t>(x);
  uint64_t sign = u & 0x8000000000000000ULL;
  uint64_t abs_u = u & 0x7FFFFFFFFFFFFFFFULL;
  if (abs_u == 0 || abs_u == 0x7FF0000000000000ULL) {
    return x;
  }

  const int M = (imm8 >> 4) & 0xF;
  const uint32_t rm = (imm8 & 4) ? mxcsr_rm : (imm8 & 3);

  int exp = static_cast<int>(abs_u >> 52) - 1023;
  if (abs_u < 0x0010000000000000ULL) {
    exp = -1022 - (std::countl_zero(abs_u) - 11);
  }

  if (exp >= 52 - M) {
    return x;
  }
  if (exp < -M - 1) {
    // 0 < |x| < 0.5 * 2^-M
    if ((rm == 1 && sign != 0) || (rm == 2 && sign == 0)) {
      uint64_t step_exp = static_cast<uint64_t>(1023 - M);
      return std::bit_cast<double>(sign | (step_exp << 52));
    }
    return std::bit_cast<double>(sign); // ±0.0
  }

  // -M - 1 <= exp < 52 - M: exact scaling by 2^M has no overflow or underflow
  const double scale_up = std::bit_cast<double>(static_cast<uint64_t>(1023 + M) << 52);
  const double scale_dn = std::bit_cast<double>(static_cast<uint64_t>(1023 - M) << 52);
  double r = HWRint(x * scale_up, rm) * scale_dn;
  if (r == 0.0) {
    return std::bit_cast<double>(sign);
  }
  return r;
}

static inline float EvalRndScaleF(float x, uint8_t imm8, uint32_t mxcsr_rm) {
  if (IsNaNF(x)) {
    return QuietizeF(x);
  }
  uint32_t u = std::bit_cast<uint32_t>(x);
  uint32_t sign = u & 0x80000000U;
  uint32_t abs_u = u & 0x7FFFFFFFU;
  if (abs_u == 0 || abs_u == 0x7F800000U) {
    return x;
  }

  const int M = (imm8 >> 4) & 0xF;
  const uint32_t rm = (imm8 & 4) ? mxcsr_rm : (imm8 & 3);

  int exp = static_cast<int>(abs_u >> 23) - 127;
  if (abs_u < 0x00800000U) {
    exp = -126 - (std::countl_zero(abs_u) - 8);
  }
  if (exp >= 23 - M) {
    return x;
  }

  const double scale_up = std::bit_cast<double>(static_cast<uint64_t>(1023 + M) << 52);
  const double scale_dn = std::bit_cast<double>(static_cast<uint64_t>(1023 - M) << 52);
  double r = HWRint(static_cast<double>(x) * scale_up, rm) * scale_dn;
  if (r == 0.0) {
    return std::bit_cast<float>(sign);
  }
  // Convert back to float under active rounding mode
  ScopedRMode srm(true, rm);
  return HWCvtD2F(r);
}

static inline float EvalScaleFF(float a, float b) {
  if (IsNaNF(a)) {
    return QuietizeF(a);
  }
  if (IsNaNF(b)) {
    return QuietizeF(b);
  }
  uint32_t ua = std::bit_cast<uint32_t>(a);
  uint32_t ub = std::bit_cast<uint32_t>(b);
  uint32_t sign_a = ua & 0x80000000U;
  uint32_t abs_a = ua & 0x7FFFFFFFU;
  uint32_t abs_b = ub & 0x7FFFFFFFU;
  bool sign_b = (ub >> 31) != 0;

  if (abs_a == 0) {
    if (abs_b == 0x7F800000U && !sign_b) {
      return IndefF(); // ±0 * 2^(+Inf) = QNaN
    }
    return a;
  }
  if (abs_a == 0x7F800000U) {
    if (abs_b == 0x7F800000U && sign_b) {
      return IndefF(); // ±Inf * 2^(-Inf) = QNaN
    }
    return a;
  }
  if (abs_b == 0x7F800000U) {
    return sign_b ? std::bit_cast<float>(sign_a) : std::bit_cast<float>(sign_a | 0x7F800000U);
  }
  if (abs_b == 0) {
    return a;
  }

  double bf = std::floor(static_cast<double>(b));
  int64_t k = (bf > 4096.0) ? 4096 : (bf < -4096.0 ? -4096 : static_cast<int64_t>(bf));

  int exp_a = static_cast<int>(abs_a >> 23) - 127;
  uint32_t frac = abs_a & 0x7FFFFFU;
  if (abs_a < 0x00800000U) {
    int lz = std::countl_zero(abs_a) - 8;
    exp_a = -126 - lz;
    frac = (abs_a << lz) & 0x7FFFFFU;
  }

  int64_t E = static_cast<int64_t>(exp_a) + k;
  if (E >= -126 && E <= 127) {
    return std::bit_cast<float>(sign_a | (static_cast<uint32_t>(E + 127) << 23) | frac);
  }
  if (E > 127) {
    float f1 = std::bit_cast<float>(sign_a | (static_cast<uint32_t>(120 + 127) << 23) | frac);
    int e2 = static_cast<int>(E - 120 > 127 ? 127 : E - 120);
    float f2 = std::bit_cast<float>(static_cast<uint32_t>(e2 + 127) << 23);
    return HWMul(f1, f2);
  }
  // Underflow: E < -126
  if (E < -160) {
    float f1 = std::bit_cast<float>(sign_a | (1U << 23)); // ±2^-126
    float f2 = std::bit_cast<float>(1U << 23);           // 2^-126
    return HWMul(f1, f2);
  }
  // -160 <= E < -126: split into two normal factors whose single product has exact exponent E
  int e1 = -100;
  int e2 = static_cast<int>(E - e1); // in [-60, -27]
  float f1 = std::bit_cast<float>(sign_a | (static_cast<uint32_t>(e1 + 127) << 23) | frac);
  float f2 = std::bit_cast<float>(static_cast<uint32_t>(e2 + 127) << 23);
  return HWMul(f1, f2);
}

static inline double EvalScaleFD(double a, double b) {
  if (IsNaND(a)) {
    return QuietizeD(a);
  }
  if (IsNaND(b)) {
    return QuietizeD(b);
  }
  uint64_t ua = std::bit_cast<uint64_t>(a);
  uint64_t ub = std::bit_cast<uint64_t>(b);
  uint64_t sign_a = ua & 0x8000000000000000ULL;
  uint64_t abs_a = ua & 0x7FFFFFFFFFFFFFFFULL;
  uint64_t abs_b = ub & 0x7FFFFFFFFFFFFFFFULL;
  bool sign_b = (ub >> 63) != 0;

  if (abs_a == 0) {
    if (abs_b == 0x7FF0000000000000ULL && !sign_b) {
      return IndefD();
    }
    return a;
  }
  if (abs_a == 0x7FF0000000000000ULL) {
    if (abs_b == 0x7FF0000000000000ULL && sign_b) {
      return IndefD();
    }
    return a;
  }
  if (abs_b == 0x7FF0000000000000ULL) {
    return sign_b ? std::bit_cast<double>(sign_a) : std::bit_cast<double>(sign_a | 0x7FF0000000000000ULL);
  }
  if (abs_b == 0) {
    return a;
  }

  double bf = std::floor(b);
  int64_t k = (bf > 16384.0) ? 16384 : (bf < -16384.0 ? -16384 : static_cast<int64_t>(bf));

  int exp_a = static_cast<int>(abs_a >> 52) - 1023;
  uint64_t frac = abs_a & 0x000FFFFFFFFFFFFFULL;
  if (abs_a < 0x0010000000000000ULL) {
    int lz = std::countl_zero(abs_a) - 11;
    exp_a = -1022 - lz;
    frac = (abs_a << lz) & 0x000FFFFFFFFFFFFFULL;
  }

  int64_t E = static_cast<int64_t>(exp_a) + k;
  if (E >= -1022 && E <= 1023) {
    return std::bit_cast<double>(sign_a | (static_cast<uint64_t>(E + 1023) << 52) | frac);
  }
  if (E > 1023) {
    double f1 = std::bit_cast<double>(sign_a | (static_cast<uint64_t>(1000 + 1023) << 52) | frac);
    int e2 = static_cast<int>(E - 1000 > 1023 ? 1023 : E - 1000);
    double f2 = std::bit_cast<double>(static_cast<uint64_t>(e2 + 1023) << 52);
    return HWMul(f1, f2);
  }
  if (E < -1100) {
    double f1 = std::bit_cast<double>(sign_a | (1ULL << 52));
    double f2 = std::bit_cast<double>(1ULL << 52);
    return HWMul(f1, f2);
  }
  int e1 = -1000;
  int e2 = static_cast<int>(E - e1);
  double f1 = std::bit_cast<double>(sign_a | (static_cast<uint64_t>(e1 + 1023) << 52) | frac);
  double f2 = std::bit_cast<double>(static_cast<uint64_t>(e2 + 1023) << 52);
  return HWMul(f1, f2);
}

static inline float EvalRangeF(float a, float b, uint8_t imm8) {
  const bool nan_a = IsNaNF(a);
  const bool nan_b = IsNaNF(b);
  if (nan_a && nan_b) {
    return QuietizeF(a);
  }
  float sel;
  if (nan_a) {
    sel = b;
  } else if (nan_b) {
    sel = a;
  } else {
    switch (imm8 & 3) {
    case 0: // min
      if (a == 0.0f && b == 0.0f) {
        sel = (std::bit_cast<uint32_t>(a) & 0x80000000U) ? a : b;
      } else {
        sel = (a <= b) ? a : b;
      }
      break;
    case 1: // max
      if (a == 0.0f && b == 0.0f) {
        sel = (std::bit_cast<uint32_t>(a) & 0x80000000U) ? b : a;
      } else {
        sel = (a >= b) ? a : b;
      }
      break;
    case 2: // min abs
      sel = (std::fabs(a) <= std::fabs(b)) ? a : b;
      break;
    default: // max abs
      sel = (std::fabs(a) >= std::fabs(b)) ? a : b;
      break;
    }
  }
  uint32_t us = std::bit_cast<uint32_t>(sel) & 0x7FFFFFFFU;
  uint32_t out_sign = 0;
  switch ((imm8 >> 2) & 3) {
  case 0: out_sign = std::bit_cast<uint32_t>(a) & 0x80000000U; break;
  case 1: out_sign = std::bit_cast<uint32_t>(sel) & 0x80000000U; break;
  case 2: out_sign = 0; break;
  default: out_sign = 0x80000000U; break;
  }
  return std::bit_cast<float>(out_sign | us);
}

static inline double EvalRangeD(double a, double b, uint8_t imm8) {
  const bool nan_a = IsNaND(a);
  const bool nan_b = IsNaND(b);
  if (nan_a && nan_b) {
    return QuietizeD(a);
  }
  double sel;
  if (nan_a) {
    sel = b;
  } else if (nan_b) {
    sel = a;
  } else {
    switch (imm8 & 3) {
    case 0:
      if (a == 0.0 && b == 0.0) {
        sel = (std::bit_cast<uint64_t>(a) & 0x8000000000000000ULL) ? a : b;
      } else {
        sel = (a <= b) ? a : b;
      }
      break;
    case 1:
      if (a == 0.0 && b == 0.0) {
        sel = (std::bit_cast<uint64_t>(a) & 0x8000000000000000ULL) ? b : a;
      } else {
        sel = (a >= b) ? a : b;
      }
      break;
    case 2: sel = (std::fabs(a) <= std::fabs(b)) ? a : b; break;
    default: sel = (std::fabs(a) >= std::fabs(b)) ? a : b; break;
    }
  }
  uint64_t us = std::bit_cast<uint64_t>(sel) & 0x7FFFFFFFFFFFFFFFULL;
  uint64_t out_sign = 0;
  switch ((imm8 >> 2) & 3) {
  case 0: out_sign = std::bit_cast<uint64_t>(a) & 0x8000000000000000ULL; break;
  case 1: out_sign = std::bit_cast<uint64_t>(sel) & 0x8000000000000000ULL; break;
  case 2: out_sign = 0; break;
  default: out_sign = 0x8000000000000000ULL; break;
  }
  return std::bit_cast<double>(out_sign | us);
}

static inline float EvalReduceF(float x, uint8_t imm8, uint32_t mxcsr_rm) {
  if (IsNaNF(x)) {
    return QuietizeF(x);
  }
  uint32_t u = std::bit_cast<uint32_t>(x);
  uint32_t sign = u & 0x80000000U;
  uint32_t abs_u = u & 0x7FFFFFFFU;
  if (abs_u == 0 || abs_u == 0x7F800000U) {
    return std::bit_cast<float>(sign); // ±0 or ±Inf -> ±0.0
  }
  double tmp = EvalRndScaleD(static_cast<double>(x), imm8, mxcsr_rm);
  double diff = static_cast<double>(x) - tmp;
  if (diff == 0.0) {
    return std::bit_cast<float>(sign);
  }
  return static_cast<float>(diff);
}

static inline double EvalReduceD(double x, uint8_t imm8, uint32_t mxcsr_rm) {
  if (IsNaND(x)) {
    return QuietizeD(x);
  }
  uint64_t u = std::bit_cast<uint64_t>(x);
  uint64_t sign = u & 0x8000000000000000ULL;
  uint64_t abs_u = u & 0x7FFFFFFFFFFFFFFFULL;
  if (abs_u == 0 || abs_u == 0x7FF0000000000000ULL) {
    return std::bit_cast<double>(sign);
  }
  double tmp = EvalRndScaleD(x, imm8, mxcsr_rm);
  double diff = x - tmp;
  if (diff == 0.0) {
    return std::bit_cast<double>(sign);
  }
  return diff;
}

static inline float EvalFixupImmF(float dst, float src, uint32_t tbl) {
  uint32_t u = std::bit_cast<uint32_t>(src);
  bool sign = (u >> 31) != 0;
  uint32_t abs_u = u & 0x7FFFFFFFU;
  uint32_t token;
  if (abs_u > 0x7F800000U) {
    token = (abs_u & 0x00400000U) ? 0 : 1; // QNaN : SNaN
  } else if (abs_u == 0) {
    token = 2; // ±0.0
  } else if (u == 0x3F800000U) {
    token = 3; // +1.0
  } else if (abs_u == 0x7F800000U) {
    token = sign ? 4 : 5; // -Inf : +Inf
  } else {
    token = sign ? 6 : 7; // neg finite : pos finite
  }

  switch ((tbl >> (token * 4)) & 0xF) {
  case 0: return dst;
  case 1: return src;
  case 2: return QuietizeF(src);
  case 3: return IndefF();
  case 4: return -std::numeric_limits<float>::infinity();
  case 5: return std::numeric_limits<float>::infinity();
  case 6: return sign ? -std::numeric_limits<float>::infinity() : std::numeric_limits<float>::infinity();
  case 7: return -0.0f;
  case 8: return +0.0f;
  case 9: return -1.0f;
  case 10: return +1.0f;
  case 11: return 0.5f;
  case 12: return 90.0f;
  case 13: return std::bit_cast<float>(0x3FC90FDBU); // PI/2
  case 14: return std::numeric_limits<float>::max();
  case 15: return -std::numeric_limits<float>::max();
  default: return dst;
  }
}

static inline double EvalFixupImmD(double dst, double src, uint64_t tbl) {
  uint64_t u = std::bit_cast<uint64_t>(src);
  bool sign = (u >> 63) != 0;
  uint64_t abs_u = u & 0x7FFFFFFFFFFFFFFFULL;
  uint32_t token;
  if (abs_u > 0x7FF0000000000000ULL) {
    token = (abs_u & 0x0008000000000000ULL) ? 0 : 1;
  } else if (abs_u == 0) {
    token = 2;
  } else if (u == 0x3FF0000000000000ULL) {
    token = 3;
  } else if (abs_u == 0x7FF0000000000000ULL) {
    token = sign ? 4 : 5;
  } else {
    token = sign ? 6 : 7;
  }

  switch ((tbl >> (token * 4)) & 0xF) {
  case 0: return dst;
  case 1: return src;
  case 2: return QuietizeD(src);
  case 3: return IndefD();
  case 4: return -std::numeric_limits<double>::infinity();
  case 5: return std::numeric_limits<double>::infinity();
  case 6: return sign ? -std::numeric_limits<double>::infinity() : std::numeric_limits<double>::infinity();
  case 7: return -0.0;
  case 8: return +0.0;
  case 9: return -1.0;
  case 10: return +1.0;
  case 11: return 0.5;
  case 12: return 90.0;
  case 13: return std::bit_cast<double>(0x3FF921FB54442D18ULL); // PI/2
  case 14: return std::numeric_limits<double>::max();
  case 15: return -std::numeric_limits<double>::max();
  default: return dst;
  }
}

static inline float F16ToF32(uint16_t h) {
  uint32_t sign = static_cast<uint32_t>(h & 0x8000U) << 16;
  uint32_t exp = (h >> 10) & 0x1FU;
  uint32_t frac = h & 0x3FFU;
  if (exp == 0x1F) {
    if (frac == 0) {
      return std::bit_cast<float>(sign | 0x7F800000U); // ±Inf
    }
    return std::bit_cast<float>(sign | 0x7FC00000U | (frac << 13)); // QNaN
  }
  if (exp == 0) {
    if (frac == 0) {
      return std::bit_cast<float>(sign); // ±0.0
    }
    // Subnormal f16 -> normal f32
    int lz = std::countl_zero(frac) - 21; // 1..10
    uint32_t f32_exp = static_cast<uint32_t>(127 - 14 - lz);
    uint32_t f32_frac = (frac << (lz + 13)) & 0x7FFFFFU;
    return std::bit_cast<float>(sign | (f32_exp << 23) | f32_frac);
  }
  return std::bit_cast<float>(sign | ((exp + (127 - 15)) << 23) | (frac << 13));
}

static inline uint16_t F32ToF16(float x, uint32_t rm) {
  uint32_t u = std::bit_cast<uint32_t>(x);
  uint16_t sign = static_cast<uint16_t>((u >> 16) & 0x8000U);
  uint32_t abs_u = u & 0x7FFFFFFFU;
  if (abs_u > 0x7F800000U) {
    // NaN -> quietize
    return static_cast<uint16_t>(sign | 0x7E00U | ((abs_u >> 13) & 0x3FFU));
  }
  if (abs_u == 0x7F800000U) {
    return static_cast<uint16_t>(sign | 0x7C00U);
  }
  if (abs_u == 0) {
    return sign;
  }

  int exp = static_cast<int>(abs_u >> 23) - 127;
  uint32_t sig = (abs_u & 0x7FFFFFU) | 0x800000U;
  if (abs_u < 0x00800000U) {
    // f32 subnormal -> tiny non-zero in f16
    bool round_up = (rm == 1 && sign != 0) || (rm == 2 && sign == 0);
    return static_cast<uint16_t>(sign | (round_up ? 1U : 0U));
  }

  int h_exp = exp + 15;
  auto RoundBits = [&](uint32_t mant, uint32_t rem, uint32_t half) -> uint32_t {
    switch (rm & 3) {
    case 0: // RN tie to even
      if (rem > half || (rem == half && (mant & 1))) {
        return mant + 1;
      }
      return mant;
    case 1: // RD (-Inf)
      return (sign != 0 && rem != 0) ? (mant + 1) : mant;
    case 2: // RU (+Inf)
      return (sign == 0 && rem != 0) ? (mant + 1) : mant;
    default: // RZ
      return mant;
    }
  };

  if (h_exp >= 31) {
    // Overflow
    bool to_max = (rm == 3) || (rm == 1 && sign == 0) || (rm == 2 && sign != 0);
    return static_cast<uint16_t>(sign | (to_max ? 0x7BFFU : 0x7C00U));
  }
  if (h_exp <= 0) {
    // Subnormal or underflow in f16
    int shift = 14 - h_exp; // >= 14
    if (shift > 24) {
      bool round_up = (rm == 1 && sign != 0) || (rm == 2 && sign == 0);
      return static_cast<uint16_t>(sign | (round_up ? 1U : 0U));
    }
    uint32_t mant = sig >> shift;
    uint32_t mask = (1U << shift) - 1U;
    uint32_t rem = sig & mask;
    uint32_t half = 1U << (shift - 1);
    uint32_t rounded = RoundBits(mant, rem, half);
    return static_cast<uint16_t>(sign | rounded);
  }

  uint32_t mant = (sig >> 13) & 0x3FFU;
  uint32_t rem = sig & 0x1FFFU;
  uint32_t rounded = RoundBits(mant, rem, 0x1000U);
  if (rounded == 0x400U) {
    rounded = 0;
    ++h_exp;
    if (h_exp >= 31) {
      bool to_max = (rm == 3) || (rm == 1 && sign == 0) || (rm == 2 && sign != 0);
      return static_cast<uint16_t>(sign | (to_max ? 0x7BFFU : 0x7C00U));
    }
  }
  return static_cast<uint16_t>(sign | (static_cast<uint16_t>(h_exp) << 10) | rounded);
}

static inline int32_t CvtDToI32(double x, uint32_t rm) {
  if (!std::isfinite(x)) {
    return static_cast<int32_t>(0x80000000U);
  }
  double r = HWRint(x, rm);
  if (r < -2147483648.0 || r >= 2147483648.0) {
    return static_cast<int32_t>(0x80000000U);
  }
  return static_cast<int32_t>(r);
}

static inline uint32_t CvtDToU32(double x, uint32_t rm) {
  if (!std::isfinite(x)) {
    return 0xFFFFFFFFU;
  }
  double r = HWRint(x, rm);
  if (r < 0.0 || r >= 4294967296.0) {
    return 0xFFFFFFFFU;
  }
  return static_cast<uint32_t>(r);
}

static inline int64_t CvtDToI64(double x, uint32_t rm) {
  if (!std::isfinite(x)) {
    return static_cast<int64_t>(0x8000000000000000ULL);
  }
  double r = HWRint(x, rm);
  if (r < -9223372036854775808.0 || r >= 9223372036854775808.0) {
    return static_cast<int64_t>(0x8000000000000000ULL);
  }
  return static_cast<int64_t>(r);
}

static inline uint64_t CvtDToU64(double x, uint32_t rm) {
  if (!std::isfinite(x)) {
    return 0xFFFFFFFFFFFFFFFFULL;
  }
  double r = HWRint(x, rm);
  if (r < 0.0 || r >= 18446744073709551616.0) {
    return 0xFFFFFFFFFFFFFFFFULL;
  }
  return static_cast<uint64_t>(r);
}

} // namespace

FEXCORE_PRESERVE_ALL_ATTR VectorRegType OpHandlers<IR::OP_AVX512FALLBACKV128>::handle(VectorRegType V0, VectorRegType V1, VectorRegType V2,
                                                                                      uint32_t Control) {
  const auto Op = static_cast<AVX512FallbackOp>(Control & 0xFF);
  const uint8_t Imm8 = static_cast<uint8_t>((Control >> 8) & 0xFF);
  const uint8_t ElemShift = static_cast<uint8_t>((Control >> 16) & 0x7);
  const bool HasER = ((Control >> 19) & 1) != 0;
  const uint32_t RMode = (Control >> 20) & 0x3;
  const bool IsScalar = ((Control >> 23) & 1) != 0;
  const uint8_t SubOp = static_cast<uint8_t>((Control >> 24) & 0x1F);
  const bool IsF64 = (ElemShift == 3);

  alignas(16) uint8_t b0[16], b1[16], b2[16], res[16] {};
  std::memcpy(b0, &V0, 16);
  std::memcpy(b1, &V1, 16);
  std::memcpy(b2, &V2, 16);

  const auto CopyUpperIfScalar = [&]() {
    if (IsScalar) {
      // Preserve upper lanes of V0 (src1) for scalar ops
      if (IsF64) {
        std::memcpy(res + 8, b0 + 8, 8);
      } else {
        std::memcpy(res + 4, b0 + 4, 12);
      }
    }
  };

  ScopedRMode srm(HasER, RMode);
  const uint32_t ActiveRM = srm.ActiveX86RMode(HasER, RMode);

  switch (Op) {
  case AVX512FallbackOp::FP_ALU: {
    const auto alu = static_cast<AVX512FPALUOp>(SubOp);
    if (!IsF64) {
      float a[4], b[4], r[4];
      std::memcpy(a, b0, 16);
      std::memcpy(b, b1, 16);
      const int n = IsScalar ? 1 : 4;
      for (int i = 0; i < n; ++i) {
        switch (alu) {
        case AVX512FPALUOp::ADD: r[i] = HWAdd(a[i], b[i]); break;
        case AVX512FPALUOp::SUB: r[i] = HWSub(a[i], b[i]); break;
        case AVX512FPALUOp::MUL: r[i] = HWMul(a[i], b[i]); break;
        case AVX512FPALUOp::DIV: r[i] = HWDiv(a[i], b[i]); break;
        case AVX512FPALUOp::MIN: r[i] = (a[i] < b[i]) ? a[i] : b[i]; break;
        case AVX512FPALUOp::MAX: r[i] = (a[i] > b[i]) ? a[i] : b[i]; break;
        case AVX512FPALUOp::SQRT: r[i] = HWSqrt(b[i]); break;
        }
      }
      std::memcpy(res, r, n * 4);
      CopyUpperIfScalar();
    } else {
      double a[2], b[2], r[2];
      std::memcpy(a, b0, 16);
      std::memcpy(b, b1, 16);
      const int n = IsScalar ? 1 : 2;
      for (int i = 0; i < n; ++i) {
        switch (alu) {
        case AVX512FPALUOp::ADD: r[i] = HWAdd(a[i], b[i]); break;
        case AVX512FPALUOp::SUB: r[i] = HWSub(a[i], b[i]); break;
        case AVX512FPALUOp::MUL: r[i] = HWMul(a[i], b[i]); break;
        case AVX512FPALUOp::DIV: r[i] = HWDiv(a[i], b[i]); break;
        case AVX512FPALUOp::MIN: r[i] = (a[i] < b[i]) ? a[i] : b[i]; break;
        case AVX512FPALUOp::MAX: r[i] = (a[i] > b[i]) ? a[i] : b[i]; break;
        case AVX512FPALUOp::SQRT: r[i] = HWSqrt(b[i]); break;
        }
      }
      std::memcpy(res, r, n * 8);
      CopyUpperIfScalar();
    }
    break;
  }

  case AVX512FallbackOp::FP_FMA: {
    const auto fma = static_cast<AVX512FMAOp>(SubOp);
    if (!IsF64) {
      float a[4], b[4], c[4], r[4];
      std::memcpy(a, b0, 16);
      std::memcpy(b, b1, 16);
      std::memcpy(c, b2, 16);
      const int n = IsScalar ? 1 : 4;
      for (int i = 0; i < n; ++i) {
        switch (fma) {
        case AVX512FMAOp::FMADD: r[i] = HWFma(a[i], b[i], c[i]); break;
        case AVX512FMAOp::FMSUB: r[i] = HWFma(a[i], b[i], -c[i]); break;
        case AVX512FMAOp::FNMADD: r[i] = HWFma(-a[i], b[i], c[i]); break;
        case AVX512FMAOp::FNMSUB: r[i] = HWFma(-a[i], b[i], -c[i]); break;
        case AVX512FMAOp::FMADDSUB: r[i] = (i & 1) ? HWFma(a[i], b[i], c[i]) : HWFma(a[i], b[i], -c[i]); break;
        case AVX512FMAOp::FMSUBADD: r[i] = (i & 1) ? HWFma(a[i], b[i], -c[i]) : HWFma(a[i], b[i], c[i]); break;
        }
      }
      std::memcpy(res, r, n * 4);
    } else {
      double a[2], b[2], c[2], r[2];
      std::memcpy(a, b0, 16);
      std::memcpy(b, b1, 16);
      std::memcpy(c, b2, 16);
      const int n = IsScalar ? 1 : 2;
      for (int i = 0; i < n; ++i) {
        switch (fma) {
        case AVX512FMAOp::FMADD: r[i] = HWFma(a[i], b[i], c[i]); break;
        case AVX512FMAOp::FMSUB: r[i] = HWFma(a[i], b[i], -c[i]); break;
        case AVX512FMAOp::FNMADD: r[i] = HWFma(-a[i], b[i], c[i]); break;
        case AVX512FMAOp::FNMSUB: r[i] = HWFma(-a[i], b[i], -c[i]); break;
        case AVX512FMAOp::FMADDSUB: r[i] = (i & 1) ? HWFma(a[i], b[i], c[i]) : HWFma(a[i], b[i], -c[i]); break;
        case AVX512FMAOp::FMSUBADD: r[i] = (i & 1) ? HWFma(a[i], b[i], -c[i]) : HWFma(a[i], b[i], c[i]); break;
        }
      }
      std::memcpy(res, r, n * 8);
    }
    break;
  }

  case AVX512FallbackOp::FP_CMP: {
    uint64_t mask = 0;
    if (!IsF64) {
      float a[4], b[4];
      std::memcpy(a, b0, 16);
      std::memcpy(b, b1, 16);
      const int n = IsScalar ? 1 : 4;
      for (int i = 0; i < n; ++i) {
        if (EvalFPCmp(a[i], b[i], Imm8)) {
          mask |= (1ULL << i);
        }
      }
    } else {
      double a[2], b[2];
      std::memcpy(a, b0, 16);
      std::memcpy(b, b1, 16);
      const int n = IsScalar ? 1 : 2;
      for (int i = 0; i < n; ++i) {
        if (EvalFPCmp(a[i], b[i], Imm8)) {
          mask |= (1ULL << i);
        }
      }
    }
    std::memcpy(res, &mask, 8);
    break;
  }

  case AVX512FallbackOp::FP_CLASS: {
    uint64_t mask = 0;
    if (!IsF64) {
      float a[4];
      std::memcpy(a, b0, 16);
      const int n = IsScalar ? 1 : 4;
      for (int i = 0; i < n; ++i) {
        if (EvalFPClassF(a[i], Imm8)) {
          mask |= (1ULL << i);
        }
      }
    } else {
      double a[2];
      std::memcpy(a, b0, 16);
      const int n = IsScalar ? 1 : 2;
      for (int i = 0; i < n; ++i) {
        if (EvalFPClassD(a[i], Imm8)) {
          mask |= (1ULL << i);
        }
      }
    }
    std::memcpy(res, &mask, 8);
    break;
  }

  case AVX512FallbackOp::FP_RCP14: {
    if (!IsF64) {
      float b[4], r[4];
      std::memcpy(b, b1, 16);
      const int n = IsScalar ? 1 : 4;
      for (int i = 0; i < n; ++i) {
        r[i] = EvalRcp14F(b[i]);
      }
      std::memcpy(res, r, n * 4);
      CopyUpperIfScalar();
    } else {
      double b[2], r[2];
      std::memcpy(b, b1, 16);
      const int n = IsScalar ? 1 : 2;
      for (int i = 0; i < n; ++i) {
        r[i] = EvalRcp14D(b[i]);
      }
      std::memcpy(res, r, n * 8);
      CopyUpperIfScalar();
    }
    break;
  }

  case AVX512FallbackOp::FP_RSQRT14: {
    if (!IsF64) {
      float b[4], r[4];
      std::memcpy(b, b1, 16);
      const int n = IsScalar ? 1 : 4;
      for (int i = 0; i < n; ++i) {
        r[i] = EvalRsqrt14F(b[i]);
      }
      std::memcpy(res, r, n * 4);
      CopyUpperIfScalar();
    } else {
      double b[2], r[2];
      std::memcpy(b, b1, 16);
      const int n = IsScalar ? 1 : 2;
      for (int i = 0; i < n; ++i) {
        r[i] = EvalRsqrt14D(b[i]);
      }
      std::memcpy(res, r, n * 8);
      CopyUpperIfScalar();
    }
    break;
  }

  case AVX512FallbackOp::FP_GETEXP: {
    if (!IsF64) {
      float b[4], r[4];
      std::memcpy(b, b1, 16);
      const int n = IsScalar ? 1 : 4;
      for (int i = 0; i < n; ++i) {
        r[i] = EvalGetExpF(b[i]);
      }
      std::memcpy(res, r, n * 4);
      CopyUpperIfScalar();
    } else {
      double b[2], r[2];
      std::memcpy(b, b1, 16);
      const int n = IsScalar ? 1 : 2;
      for (int i = 0; i < n; ++i) {
        r[i] = EvalGetExpD(b[i]);
      }
      std::memcpy(res, r, n * 8);
      CopyUpperIfScalar();
    }
    break;
  }

  case AVX512FallbackOp::FP_GETMANT: {
    if (!IsF64) {
      float b[4], r[4];
      std::memcpy(b, b1, 16);
      const int n = IsScalar ? 1 : 4;
      for (int i = 0; i < n; ++i) {
        r[i] = EvalGetMantF(b[i], Imm8);
      }
      std::memcpy(res, r, n * 4);
      CopyUpperIfScalar();
    } else {
      double b[2], r[2];
      std::memcpy(b, b1, 16);
      const int n = IsScalar ? 1 : 2;
      for (int i = 0; i < n; ++i) {
        r[i] = EvalGetMantD(b[i], Imm8);
      }
      std::memcpy(res, r, n * 8);
      CopyUpperIfScalar();
    }
    break;
  }

  case AVX512FallbackOp::FP_RNDSCALE: {
    if (!IsF64) {
      float b[4], r[4];
      std::memcpy(b, b1, 16);
      const int n = IsScalar ? 1 : 4;
      for (int i = 0; i < n; ++i) {
        r[i] = EvalRndScaleF(b[i], Imm8, ActiveRM);
      }
      std::memcpy(res, r, n * 4);
      CopyUpperIfScalar();
    } else {
      double b[2], r[2];
      std::memcpy(b, b1, 16);
      const int n = IsScalar ? 1 : 2;
      for (int i = 0; i < n; ++i) {
        r[i] = EvalRndScaleD(b[i], Imm8, ActiveRM);
      }
      std::memcpy(res, r, n * 8);
      CopyUpperIfScalar();
    }
    break;
  }

  case AVX512FallbackOp::FP_SCALEF: {
    if (!IsF64) {
      float a[4], b[4], r[4];
      std::memcpy(a, b0, 16);
      std::memcpy(b, b1, 16);
      const int n = IsScalar ? 1 : 4;
      for (int i = 0; i < n; ++i) {
        r[i] = EvalScaleFF(a[i], b[i]);
      }
      std::memcpy(res, r, n * 4);
      CopyUpperIfScalar();
    } else {
      double a[2], b[2], r[2];
      std::memcpy(a, b0, 16);
      std::memcpy(b, b1, 16);
      const int n = IsScalar ? 1 : 2;
      for (int i = 0; i < n; ++i) {
        r[i] = EvalScaleFD(a[i], b[i]);
      }
      std::memcpy(res, r, n * 8);
      CopyUpperIfScalar();
    }
    break;
  }

  case AVX512FallbackOp::FP_RANGE: {
    if (!IsF64) {
      float a[4], b[4], r[4];
      std::memcpy(a, b0, 16);
      std::memcpy(b, b1, 16);
      const int n = IsScalar ? 1 : 4;
      for (int i = 0; i < n; ++i) {
        r[i] = EvalRangeF(a[i], b[i], Imm8);
      }
      std::memcpy(res, r, n * 4);
      CopyUpperIfScalar();
    } else {
      double a[2], b[2], r[2];
      std::memcpy(a, b0, 16);
      std::memcpy(b, b1, 16);
      const int n = IsScalar ? 1 : 2;
      for (int i = 0; i < n; ++i) {
        r[i] = EvalRangeD(a[i], b[i], Imm8);
      }
      std::memcpy(res, r, n * 8);
      CopyUpperIfScalar();
    }
    break;
  }

  case AVX512FallbackOp::FP_REDUCE: {
    if (!IsF64) {
      float b[4], r[4];
      std::memcpy(b, b1, 16);
      const int n = IsScalar ? 1 : 4;
      for (int i = 0; i < n; ++i) {
        r[i] = EvalReduceF(b[i], Imm8, ActiveRM);
      }
      std::memcpy(res, r, n * 4);
      CopyUpperIfScalar();
    } else {
      double b[2], r[2];
      std::memcpy(b, b1, 16);
      const int n = IsScalar ? 1 : 2;
      for (int i = 0; i < n; ++i) {
        r[i] = EvalReduceD(b[i], Imm8, ActiveRM);
      }
      std::memcpy(res, r, n * 8);
      CopyUpperIfScalar();
    }
    break;
  }

  case AVX512FallbackOp::FP_FIXUPIMM: {
    if (!IsF64) {
      float dst[4], src[4], r[4];
      uint32_t tbl[4];
      std::memcpy(dst, b0, 16);
      std::memcpy(src, b1, 16);
      std::memcpy(tbl, b2, 16);
      const int n = IsScalar ? 1 : 4;
      for (int i = 0; i < n; ++i) {
        r[i] = EvalFixupImmF(dst[i], src[i], tbl[i]);
      }
      std::memcpy(res, r, n * 4);
      CopyUpperIfScalar();
    } else {
      double dst[2], src[2], r[2];
      uint64_t tbl[2];
      std::memcpy(dst, b0, 16);
      std::memcpy(src, b1, 16);
      std::memcpy(tbl, b2, 16);
      const int n = IsScalar ? 1 : 2;
      for (int i = 0; i < n; ++i) {
        r[i] = EvalFixupImmD(dst[i], src[i], tbl[i]);
      }
      std::memcpy(res, r, n * 8);
      CopyUpperIfScalar();
    }
    break;
  }

  case AVX512FallbackOp::FP_CVT: {
    const auto cvt = static_cast<AVX512CvtOp>(SubOp);
    const bool Trunc = (Imm8 & 1) != 0;
    const uint32_t rm = Trunc ? 3U : ActiveRM;

    switch (cvt) {
    case AVX512CvtOp::F32_TO_I32: {
      float s[4];
      int32_t d[4];
      std::memcpy(s, b0, 16);
      for (int i = 0; i < 4; ++i) d[i] = CvtDToI32(static_cast<double>(s[i]), rm);
      std::memcpy(res, d, 16);
      break;
    }
    case AVX512CvtOp::F32_TO_U32: {
      float s[4];
      uint32_t d[4];
      std::memcpy(s, b0, 16);
      for (int i = 0; i < 4; ++i) d[i] = CvtDToU32(static_cast<double>(s[i]), rm);
      std::memcpy(res, d, 16);
      break;
    }
    case AVX512CvtOp::F32_TO_I64: {
      float s[2];
      int64_t d[2];
      std::memcpy(s, b0, 8);
      for (int i = 0; i < 2; ++i) d[i] = CvtDToI64(static_cast<double>(s[i]), rm);
      std::memcpy(res, d, 16);
      break;
    }
    case AVX512CvtOp::F32_TO_U64: {
      float s[2];
      uint64_t d[2];
      std::memcpy(s, b0, 8);
      for (int i = 0; i < 2; ++i) d[i] = CvtDToU64(static_cast<double>(s[i]), rm);
      std::memcpy(res, d, 16);
      break;
    }
    case AVX512CvtOp::F64_TO_I32: {
      double s[2];
      int32_t d[4] {};
      std::memcpy(s, b0, 16);
      for (int i = 0; i < 2; ++i) d[i] = CvtDToI32(s[i], rm);
      std::memcpy(res, d, 16);
      break;
    }
    case AVX512CvtOp::F64_TO_U32: {
      double s[2];
      uint32_t d[4] {};
      std::memcpy(s, b0, 16);
      for (int i = 0; i < 2; ++i) d[i] = CvtDToU32(s[i], rm);
      std::memcpy(res, d, 16);
      break;
    }
    case AVX512CvtOp::F64_TO_I64: {
      double s[2];
      int64_t d[2];
      std::memcpy(s, b0, 16);
      for (int i = 0; i < 2; ++i) d[i] = CvtDToI64(s[i], rm);
      std::memcpy(res, d, 16);
      break;
    }
    case AVX512CvtOp::F64_TO_U64: {
      double s[2];
      uint64_t d[2];
      std::memcpy(s, b0, 16);
      for (int i = 0; i < 2; ++i) d[i] = CvtDToU64(s[i], rm);
      std::memcpy(res, d, 16);
      break;
    }
    case AVX512CvtOp::I32_TO_F32: {
      int32_t s[4];
      float d[4];
      std::memcpy(s, b0, 16);
      for (int i = 0; i < 4; ++i) d[i] = HWCvtI32ToF(s[i]);
      std::memcpy(res, d, 16);
      break;
    }
    case AVX512CvtOp::U32_TO_F32: {
      uint32_t s[4];
      float d[4];
      std::memcpy(s, b0, 16);
      for (int i = 0; i < 4; ++i) d[i] = HWCvtU32ToF(s[i]);
      std::memcpy(res, d, 16);
      break;
    }
    case AVX512CvtOp::I64_TO_F32: {
      int64_t s[2];
      float d[4] {};
      std::memcpy(s, b0, 16);
      for (int i = 0; i < 2; ++i) d[i] = HWCvtI64ToF(s[i]);
      std::memcpy(res, d, 16);
      break;
    }
    case AVX512CvtOp::U64_TO_F32: {
      uint64_t s[2];
      float d[4] {};
      std::memcpy(s, b0, 16);
      for (int i = 0; i < 2; ++i) d[i] = HWCvtU64ToF(s[i]);
      std::memcpy(res, d, 16);
      break;
    }
    case AVX512CvtOp::I32_TO_F64: {
      int32_t s[2];
      double d[2];
      std::memcpy(s, b0, 8);
      for (int i = 0; i < 2; ++i) d[i] = static_cast<double>(s[i]);
      std::memcpy(res, d, 16);
      break;
    }
    case AVX512CvtOp::U32_TO_F64: {
      uint32_t s[2];
      double d[2];
      std::memcpy(s, b0, 8);
      for (int i = 0; i < 2; ++i) d[i] = static_cast<double>(s[i]);
      std::memcpy(res, d, 16);
      break;
    }
    case AVX512CvtOp::I64_TO_F64: {
      int64_t s[2];
      double d[2];
      std::memcpy(s, b0, 16);
      for (int i = 0; i < 2; ++i) d[i] = HWCvtI64ToD(s[i]);
      std::memcpy(res, d, 16);
      break;
    }
    case AVX512CvtOp::U64_TO_F64: {
      uint64_t s[2];
      double d[2];
      std::memcpy(s, b0, 16);
      for (int i = 0; i < 2; ++i) d[i] = HWCvtU64ToD(s[i]);
      std::memcpy(res, d, 16);
      break;
    }
    case AVX512CvtOp::F32_TO_F64: {
      float s[2];
      double d[2];
      std::memcpy(s, b0, 8);
      for (int i = 0; i < 2; ++i) d[i] = static_cast<double>(s[i]);
      std::memcpy(res, d, 16);
      break;
    }
    case AVX512CvtOp::F64_TO_F32: {
      double s[2];
      float d[4] {};
      std::memcpy(s, b0, 16);
      for (int i = 0; i < 2; ++i) d[i] = HWCvtD2F(s[i]);
      std::memcpy(res, d, 16);
      break;
    }
    case AVX512CvtOp::F16_TO_F32: {
      uint16_t s[4];
      float d[4];
      std::memcpy(s, b0, 8);
      for (int i = 0; i < 4; ++i) d[i] = F16ToF32(s[i]);
      std::memcpy(res, d, 16);
      break;
    }
    case AVX512CvtOp::F32_TO_F16: {
      float s[4];
      uint16_t d[8] {};
      std::memcpy(s, b0, 16);
      const uint32_t f16_rm = (Imm8 & 4) ? ActiveRM : (Imm8 & 3);
      for (int i = 0; i < 4; ++i) d[i] = F32ToF16(s[i], f16_rm);
      std::memcpy(res, d, 16);
      break;
    }
    }
    break;
  }
  }

  VectorRegType Ret;
  std::memcpy(&Ret, res, 16);
  return Ret;
}

} // namespace FEXCore::CPU
