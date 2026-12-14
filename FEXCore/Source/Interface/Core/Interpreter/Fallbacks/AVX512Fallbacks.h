// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>

#include "Common/VectorRegType.h"
#include "Interface/Core/Interpreter/Fallbacks/FallbackOpHandler.h"
#include "Interface/IR/IR.h"

namespace FEXCore::CPU {

enum class AVX512FallbackOp : uint8_t {
  FP_ALU = 0,       // SubOp: 0=ADD, 1=SUB, 2=MUL, 3=DIV, 4=MIN, 5=MAX, 6=SQRT
  FP_FMA = 1,       // SubOp: 0=FMADD, 1=FMSUB, 2=FNMADD, 3=FNMSUB, 4=FMADDSUB, 5=FMSUBADD
  FP_CMP = 2,       // Imm8 = 5-bit AVX-512 compare predicate -> bitmask in lane 0 (u64)
  FP_CLASS = 3,     // Imm8 = 8-bit class mask -> bitmask in lane 0 (u64)
  FP_RCP14 = 4,     // VRCP14PS/PD/SS/SD
  FP_RSQRT14 = 5,   // VRSQRT14PS/PD/SS/SD
  FP_GETEXP = 6,    // VGETEXPPS/PD/SS/SD
  FP_GETMANT = 7,   // VGETMANTPS/PD/SS/SD (Imm8 = [3:2] sc, [1:0] interv)
  FP_RNDSCALE = 8,  // VRNDSCALEPS/PD/SS/SD (Imm8 = [7:4] M, [2] RModeSrc, [1:0] RMode)
  FP_SCALEF = 9,    // VSCALEFPS/PD/SS/SD
  FP_RANGE = 10,    // VRANGEPS/PD/SS/SD (Imm8 = [3:2] sc, [1:0] comp)
  FP_REDUCE = 11,   // VREDUCEPS/PD/SS/SD (Imm8 = [7:4] M, [2] RModeSrc, [1:0] RMode)
  FP_FIXUPIMM = 12, // VFIXUPIMMPS/PD/SS/SD (V0=dst, V1=src1, V2=tbl)
  FP_CVT = 13,      // Conversions (SubOp = AVX512CvtOp)
};

enum class AVX512FPALUOp : uint8_t {
  ADD = 0,
  SUB = 1,
  MUL = 2,
  DIV = 3,
  MIN = 4,
  MAX = 5,
  SQRT = 6,
};

enum class AVX512FMAOp : uint8_t {
  FMADD = 0,
  FMSUB = 1,
  FNMADD = 2,
  FNMSUB = 3,
  FMADDSUB = 4,
  FMSUBADD = 5,
};

enum class AVX512CvtOp : uint8_t {
  F32_TO_I32 = 0,
  F32_TO_U32 = 1,
  F32_TO_I64 = 2,
  F32_TO_U64 = 3,
  F64_TO_I32 = 4,
  F64_TO_U32 = 5,
  F64_TO_I64 = 6,
  F64_TO_U64 = 7,
  I32_TO_F32 = 8,
  U32_TO_F32 = 9,
  I64_TO_F32 = 10,
  U64_TO_F32 = 11,
  I32_TO_F64 = 12,
  U32_TO_F64 = 13,
  I64_TO_F64 = 14,
  U64_TO_F64 = 15,
  F32_TO_F64 = 16,
  F64_TO_F32 = 17,
  F16_TO_F32 = 18,
  F32_TO_F16 = 19,
};

constexpr uint32_t PackAVX512FallbackControl(AVX512FallbackOp Op, uint8_t Imm8 = 0, uint8_t ElemBytes = 4, bool HasER = false,
                                             uint8_t RMode = 0, bool IsSAE = false, bool IsScalar = false, uint8_t SubOp = 0) {
  uint8_t ElemShift = (ElemBytes == 8) ? 3 : (ElemBytes == 4 ? 2 : 1);
  return static_cast<uint32_t>(Op) | (static_cast<uint32_t>(Imm8) << 8) | (static_cast<uint32_t>(ElemShift & 0x7) << 16) |
         (static_cast<uint32_t>(HasER ? 1 : 0) << 19) | (static_cast<uint32_t>(RMode & 0x3) << 20) |
         (static_cast<uint32_t>(IsSAE ? 1 : 0) << 22) | (static_cast<uint32_t>(IsScalar ? 1 : 0) << 23) |
         (static_cast<uint32_t>(SubOp & 0x1F) << 24);
}

template<>
struct OpHandlers<IR::OP_AVX512FALLBACKV128> {
  FEXCORE_PRESERVE_ALL_ATTR static VectorRegType handle(VectorRegType V0, VectorRegType V1, VectorRegType V2, uint32_t Control);
};

} // namespace FEXCore::CPU
