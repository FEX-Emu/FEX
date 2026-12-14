// SPDX-License-Identifier: MIT
/*
$info$
tags: frontend|x86-to-ir, opcodes|dispatcher-implementations
desc: Handles x86-64-v4 AVX-512 (F, CD, DQ, BW, VL) and VEX opmask instructions
$end_info$
*/

#include "Interface/Core/OpcodeDispatcher.h"
#include "Interface/Core/X86Tables/X86Tables.h"

#include <FEXCore/Core/CoreState.h>
#include <FEXCore/Core/X86Enums.h>
#include <FEXCore/Utils/LogManager.h>

#include <algorithm>
#include <array>
#include <cstdint>

namespace FEXCore::IR {

#define OpcodeArgs [[maybe_unused]] FEXCore::X86Tables::DecodedOp Op

namespace {

constexpr uint64_t MakeLowBitsMask(uint32_t Bits) {
  return Bits >= 64 ? ~0ULL : ((1ULL << Bits) - 1ULL);
}

constexpr uint32_t ElemsPer128(OpSize ElemSize) {
  return 16U / IR::OpSizeToSize(ElemSize);
}

constexpr uint8_t KOpWidthBits(bool IsByteOrDword, bool HasW) {
  if (IsByteOrDword) {
    return HasW ? 32 : 8;
  }
  return HasW ? 64 : 16;
}

} // namespace

// ============================================================================
// Core AVX-512 Register, Memory, Broadcast, and Masking Helpers
// ============================================================================

uint8_t OpDispatchBuilder::AVX512_GetVectorBytes(X86Tables::DecodedOp Op) const {
  if (Op->TableInfo->Flags & X86Tables::InstFlags::FLAGS_EVEX_SCALAR) {
    return 16;
  }
  const bool IsRegMod = ((Op->ModRM >> 6) & 0b11) == 0b11;
  if (Op->EVEX.b && IsRegMod &&
      (Op->TableInfo->Flags & (X86Tables::InstFlags::FLAGS_EVEX_ALLOW_ER | X86Tables::InstFlags::FLAGS_EVEX_ALLOW_SAE))) {
    return 64;
  }
  switch (Op->EVEX.LL) {
  case 0: return 16;
  case 1: return 32;
  case 2: return 64;
  default: return 16;
  }
}

uint8_t OpDispatchBuilder::AVX512_GetNumLanes(X86Tables::DecodedOp Op) const {
  return AVX512_GetVectorBytes(Op) / 16;
}

Ref OpDispatchBuilder::AVX512_LoadKReg(uint32_t Reg) {
  LOGMAN_THROW_A_FMT(X86State::IsKReg(Reg), "Expected k-register");
  const uint32_t Idx = X86State::KRegToIndex(Reg);
  return _LoadContextGPR(OpSize::i64Bit, offsetof(Core::CPUState, kregs[0]) + Idx * sizeof(uint64_t));
}

void OpDispatchBuilder::AVX512_StoreKReg(uint32_t Reg, Ref Val) {
  LOGMAN_THROW_A_FMT(X86State::IsKReg(Reg), "Expected k-register");
  const uint32_t Idx = X86State::KRegToIndex(Reg);
  _StoreContextGPR(OpSize::i64Bit, Val, offsetof(Core::CPUState, kregs[0]) + Idx * sizeof(uint64_t));
}

OpDispatchBuilder::ZMMQuad OpDispatchBuilder::AVX512_LoadZMMReg(uint32_t Reg, uint8_t NumLanes) {
  LOGMAN_THROW_A_FMT(X86State::IsXMMReg(Reg), "Expected XMM/YMM/ZMM register");
  const uint32_t Idx = X86State::XMMRegToIndex(Reg);
  ZMMQuad Res {};

  if (Idx < 16) {
    if (CTX->HostFeatures.SupportsSVE256()) {
      Ref Reg256 = LoadXMMRegister(Idx);
      Res.Lanes[0] = _VMov(OpSize::i128Bit, Reg256);
      if (NumLanes > 1) {
        // Store 256-bit via temp/extract upper 128-bit lane
        Res.Lanes[1] = _VExtr(OpSize::i256Bit, OpSize::i8Bit, Reg256, Reg256, 16);
        Res.Lanes[1] = _VMov(OpSize::i128Bit, Res.Lanes[1]);
      }
    } else {
      Res.Lanes[0] = AVX128_LoadXMMRegister(Idx, false);
      if (NumLanes > 1) {
        Res.Lanes[1] = AVX128_LoadXMMRegister(Idx, true);
      }
    }
    if (NumLanes > 2) {
      const uint32_t BaseOff = offsetof(Core::CPUState, zmm_hi256[0][0]) + Idx * 32;
      Res.Lanes[2] = _LoadContextFPR(OpSize::i128Bit, BaseOff);
      if (NumLanes > 3) {
        Res.Lanes[3] = _LoadContextFPR(OpSize::i128Bit, BaseOff + 16);
      }
    }
  } else {
    const uint32_t BaseOff = offsetof(Core::CPUState, zmm_hi16[0][0]) + (Idx - 16) * 64;
    for (uint8_t i = 0; i < NumLanes; ++i) {
      Res.Lanes[i] = _LoadContextFPR(OpSize::i128Bit, BaseOff + i * 16);
    }
  }
  return Res;
}

void OpDispatchBuilder::AVX512_StoreZMMReg(uint32_t Reg, const ZMMQuad& Val, uint8_t NumLanes) {
  LOGMAN_THROW_A_FMT(X86State::IsXMMReg(Reg), "Expected XMM/YMM/ZMM register");
  const uint32_t Idx = X86State::XMMRegToIndex(Reg);
  Ref Zero = (NumLanes < 4) ? LoadZeroVector(OpSize::i128Bit) : nullptr;

  if (Idx < 16) {
    Ref L0 = Val.Lanes[0];
    Ref L1 = NumLanes > 1 ? Val.Lanes[1] : Zero;
    if (CTX->HostFeatures.SupportsSVE256()) {
      Ref Combined = _VInsElement(OpSize::i256Bit, OpSize::i128Bit, 1, 0, _VMov(OpSize::i256Bit, L0), L1);
      StoreXMMRegister(Idx, Combined);
    } else {
      AVX128_StoreXMMRegister(Idx, L0, false);
      AVX128_StoreXMMRegister(Idx, L1, true);
    }
    const uint32_t BaseOff = offsetof(Core::CPUState, zmm_hi256[0][0]) + Idx * 32;
    _StoreContextFPR(OpSize::i128Bit, NumLanes > 2 ? Val.Lanes[2] : Zero, BaseOff);
    _StoreContextFPR(OpSize::i128Bit, NumLanes > 3 ? Val.Lanes[3] : Zero, BaseOff + 16);
  } else {
    const uint32_t BaseOff = offsetof(Core::CPUState, zmm_hi16[0][0]) + (Idx - 16) * 64;
    for (uint8_t i = 0; i < 4; ++i) {
      _StoreContextFPR(OpSize::i128Bit, i < NumLanes ? Val.Lanes[i] : Zero, BaseOff + i * 16);
    }
  }
}

Ref OpDispatchBuilder::AVX512_ExpandLaneMask(Ref KMask, uint8_t LaneIdx, OpSize ElemSize) {
  const uint32_t Elems = ElemsPer128(ElemSize);
  const uint32_t Shift = LaneIdx * Elems;
  Ref LaneBits = Shift ? _Lshr(OpSize::i64Bit, KMask, Constant(Shift)) : KMask;

  switch (ElemSize) {
  case OpSize::i64Bit: {
    Ref Dup = _VDupFromGPR(OpSize::i128Bit, OpSize::i64Bit, LaneBits);
    Ref Pos = _VInsGPR(OpSize::i128Bit, OpSize::i64Bit, 1, _VDupFromGPR(OpSize::i128Bit, OpSize::i64Bit, Constant(1)), Constant(2));
    return _VCMPEQ(OpSize::i128Bit, OpSize::i64Bit, _VAnd(OpSize::i128Bit, Dup, Pos), Pos);
  }
  case OpSize::i32Bit: {
    Ref Dup = _VDupFromGPR(OpSize::i128Bit, OpSize::i32Bit, LaneBits);
    Ref Lo64 = Constant((2ULL << 32) | 1ULL);
    Ref Hi64 = Constant((8ULL << 32) | 4ULL);
    Ref Pos = _VInsGPR(OpSize::i128Bit, OpSize::i64Bit, 1, _VDupFromGPR(OpSize::i128Bit, OpSize::i64Bit, Lo64), Hi64);
    return _VCMPEQ(OpSize::i128Bit, OpSize::i32Bit, _VAnd(OpSize::i128Bit, Dup, Pos), Pos);
  }
  case OpSize::i16Bit: {
    Ref Dup = _VDupFromGPR(OpSize::i128Bit, OpSize::i16Bit, LaneBits);
    Ref Lo64 = Constant(0x0008000400020001ULL);
    Ref Hi64 = Constant(0x0080004000200010ULL);
    Ref Pos = _VInsGPR(OpSize::i128Bit, OpSize::i64Bit, 1, _VDupFromGPR(OpSize::i128Bit, OpSize::i64Bit, Lo64), Hi64);
    return _VCMPEQ(OpSize::i128Bit, OpSize::i16Bit, _VAnd(OpSize::i128Bit, Dup, Pos), Pos);
  }
  case OpSize::i8Bit: {
    Ref DupLo = _VDupFromGPR(OpSize::i128Bit, OpSize::i8Bit, LaneBits);
    Ref DupHi = _VDupFromGPR(OpSize::i128Bit, OpSize::i8Bit, _Lshr(OpSize::i64Bit, LaneBits, Constant(8)));
    Ref Dup = _VInsElement(OpSize::i128Bit, OpSize::i64Bit, 1, 0, DupLo, DupHi);
    Ref Pos = _VDupFromGPR(OpSize::i128Bit, OpSize::i64Bit, Constant(0x8040201008040201ULL));
    return _VCMPEQ(OpSize::i128Bit, OpSize::i8Bit, _VAnd(OpSize::i128Bit, Dup, Pos), Pos);
  }
  default: FEX_UNREACHABLE;
  }
}

Ref OpDispatchBuilder::AVX512_ExtractLaneCmpBits(Ref CmpVec, OpSize ElemSize) {
  const uint32_t ElemBits = IR::OpSizeAsBits(ElemSize);
  Ref SignFill = _VSShrI(OpSize::i128Bit, ElemSize, CmpVec, ElemBits - 1);

  switch (ElemSize) {
  case OpSize::i64Bit: {
    Ref Pos = _VInsGPR(OpSize::i128Bit, OpSize::i64Bit, 1, _VDupFromGPR(OpSize::i128Bit, OpSize::i64Bit, Constant(1)), Constant(2));
    Ref Masked = _VAnd(OpSize::i128Bit, SignFill, Pos);
    Ref Sum = _VAddP(OpSize::i128Bit, OpSize::i64Bit, Masked, Masked);
    return _VExtractToGPR(OpSize::i128Bit, OpSize::i64Bit, Sum, 0);
  }
  case OpSize::i32Bit: {
    Ref Lo64 = Constant((2ULL << 32) | 1ULL);
    Ref Hi64 = Constant((8ULL << 32) | 4ULL);
    Ref Pos = _VInsGPR(OpSize::i128Bit, OpSize::i64Bit, 1, _VDupFromGPR(OpSize::i128Bit, OpSize::i64Bit, Lo64), Hi64);
    Ref Masked = _VAnd(OpSize::i128Bit, SignFill, Pos);
    Ref S1 = _VAddP(OpSize::i128Bit, OpSize::i32Bit, Masked, Masked);
    Ref S2 = _VAddP(OpSize::i128Bit, OpSize::i32Bit, S1, S1);
    return _VExtractToGPR(OpSize::i128Bit, OpSize::i32Bit, S2, 0);
  }
  case OpSize::i16Bit: {
    Ref Lo64 = Constant(0x0008000400020001ULL);
    Ref Hi64 = Constant(0x0080004000200010ULL);
    Ref Pos = _VInsGPR(OpSize::i128Bit, OpSize::i64Bit, 1, _VDupFromGPR(OpSize::i128Bit, OpSize::i64Bit, Lo64), Hi64);
    Ref Masked = _VAnd(OpSize::i128Bit, SignFill, Pos);
    Ref S1 = _VAddP(OpSize::i128Bit, OpSize::i16Bit, Masked, Masked);
    Ref S2 = _VAddP(OpSize::i128Bit, OpSize::i16Bit, S1, S1);
    Ref S3 = _VAddP(OpSize::i128Bit, OpSize::i16Bit, S2, S2);
    return _VExtractToGPR(OpSize::i128Bit, OpSize::i16Bit, S3, 0);
  }
  case OpSize::i8Bit: {
    Ref Pos = _VDupFromGPR(OpSize::i128Bit, OpSize::i64Bit, Constant(0x8040201008040201ULL));
    Ref Masked = _VAnd(OpSize::i128Bit, SignFill, Pos);
    Ref S1 = _VAddP(OpSize::i128Bit, OpSize::i8Bit, Masked, Masked);
    Ref S2 = _VAddP(OpSize::i128Bit, OpSize::i8Bit, S1, S1);
    Ref S3 = _VAddP(OpSize::i128Bit, OpSize::i8Bit, S2, S2);
    return _VExtractToGPR(OpSize::i128Bit, OpSize::i16Bit, S3, 0);
  }
  default: FEX_UNREACHABLE;
  }
}

Ref OpDispatchBuilder::AVX512_MaskLane(Ref NewVal, Ref OldVal, Ref KMask, uint8_t LaneIdx, OpSize ElemSize, bool Zeroing) {
  if (!KMask) {
    return NewVal;
  }
  Ref MaskVec = AVX512_ExpandLaneMask(KMask, LaneIdx, ElemSize);
  if (Zeroing) {
    return _VAnd(OpSize::i128Bit, NewVal, MaskVec);
  }
  return _VBSL(OpSize::i128Bit, MaskVec, NewVal, OldVal);
}

OpDispatchBuilder::ZMMQuad OpDispatchBuilder::AVX512_ApplyWriteMask(X86Tables::DecodedOp Op, const ZMMQuad& Computed, uint8_t NumLanes,
                                                                    OpSize ElemSize, Ref KMask) {
  if (!KMask) {
    return Computed;
  }
  ZMMQuad Old {};
  const bool Zeroing = Op->EVEX.z != 0;
  if (!Zeroing) {
    Old = AVX512_LoadZMMReg(Op->Dest.Data.GPR.GPR, NumLanes);
  }
  ZMMQuad Res {};
  for (uint8_t i = 0; i < NumLanes; ++i) {
    Res.Lanes[i] = AVX512_MaskLane(Computed.Lanes[i], Old.Lanes[i], KMask, i, ElemSize, Zeroing);
  }
  return Res;
}

OpDispatchBuilder::ZMMQuad OpDispatchBuilder::AVX512_LoadZMMMem(X86Tables::DecodedOp Op, const X86Tables::DecodedOperand& Operand, uint8_t NumLanes,
                                                                uint8_t TotalBytes, OpSize ElemSize, bool MaskedLoad, Ref KMask,
                                                                bool AllOrNothingMask) {
  ZMMQuad Res {};
  Ref BaseAddr = MakeSegmentAddress(Op, Operand);

  // EVEX memory broadcast {1toN}
  if (Op->EVEX.b) {
    const uint32_t TotalElems = (NumLanes * 16U) / IR::OpSizeToSize(ElemSize);
    Ref ScalarVec;
    if (MaskedLoad && KMask) {
      Ref ActiveBits = (TotalElems < 64) ? _Bfe(OpSize::i64Bit, TotalElems, 0, KMask) : KMask;
      Ref AnyActive = _Select(OpSize::i64Bit, OpSize::i64Bit, CondClass::NEQ, ActiveBits, Constant(0), Constant(~0ULL), Constant(0));
      Ref Mask1 = _VInsGPR(OpSize::i128Bit, ElemSize, 0, LoadZeroVector(OpSize::i128Bit), AnyActive);
      ScalarVec = _VLoadVectorMasked(OpSize::i128Bit, ElemSize, Mask1, BaseAddr, Invalid(), MemOffsetType::SXTX, 1);
    } else {
      Ref Val = _LoadMemGPR(ElemSize, BaseAddr, OpSize::i8Bit);
      ScalarVec = _VDupFromGPR(OpSize::i128Bit, ElemSize, Val);
    }
    Ref Bcast = (MaskedLoad && KMask) ? _VDupElement(OpSize::i128Bit, ElemSize, ScalarVec, 0) : ScalarVec;
    for (uint8_t i = 0; i < NumLanes; ++i) {
      Res.Lanes[i] = Bcast;
    }
    return Res;
  }

  // Regular / sub-vector / masked memory load
  const uint32_t ElemBytes = IR::OpSizeToSize(ElemSize);
  const uint32_t TotalElems = TotalBytes / ElemBytes;

  if (MaskedLoad && KMask) {
    // Clamp mask to TotalElems so we never read past TotalBytes
    Ref EffectiveK = (TotalElems < 64) ? _Bfe(OpSize::i64Bit, TotalElems, 0, KMask) : KMask;
    Ref AllLaneMask = nullptr;
    if (AllOrNothingMask) {
      Ref AnyActive = _Select(OpSize::i64Bit, OpSize::i64Bit, CondClass::NEQ, EffectiveK, Constant(0), Constant(~0ULL), Constant(0));
      AllLaneMask = _VDupFromGPR(OpSize::i128Bit, OpSize::i64Bit, AnyActive);
    }
    for (uint8_t i = 0; i < NumLanes; ++i) {
      if (i * 16U >= TotalBytes) {
        Res.Lanes[i] = LoadZeroVector(OpSize::i128Bit);
        continue;
      }
      Ref LaneAddr = (i == 0) ? BaseAddr : _Add(OpSize::i64Bit, BaseAddr, Constant(i * 16U));
      if (AllOrNothingMask) {
        Res.Lanes[i] = _VLoadVectorMasked(OpSize::i128Bit, OpSize::i64Bit, AllLaneMask, LaneAddr, Invalid(), MemOffsetType::SXTX, 1);
      } else {
        Ref LaneMask = AVX512_ExpandLaneMask(EffectiveK, i, ElemSize);
        Res.Lanes[i] = _VLoadVectorMasked(OpSize::i128Bit, ElemSize, LaneMask, LaneAddr, Invalid(), MemOffsetType::SXTX, 1);
      }
    }
    return Res;
  }

  // Unmasked load
  if (TotalBytes < 16) {
    OpSize LoadSz = IR::SizeToOpSize(TotalBytes);
    Ref Scalar = _LoadMemGPR(LoadSz, BaseAddr, OpSize::i8Bit);
    Res.Lanes[0] = _VInsGPR(OpSize::i128Bit, LoadSz, 0, LoadZeroVector(OpSize::i128Bit), Scalar);
    for (uint8_t i = 1; i < NumLanes; ++i) {
      Res.Lanes[i] = LoadZeroVector(OpSize::i128Bit);
    }
    return Res;
  }

  for (uint8_t i = 0; i < NumLanes; ++i) {
    if (i * 16U >= TotalBytes) {
      Res.Lanes[i] = LoadZeroVector(OpSize::i128Bit);
      continue;
    }
    if (i == 0) {
      Res.Lanes[0] = _LoadMemFPR(OpSize::i128Bit, BaseAddr, OpSize::i8Bit);
    } else {
      Res.Lanes[i] = _LoadMemFPR(OpSize::i128Bit, BaseAddr, Constant(i * 16U), OpSize::i8Bit, MemOffsetType::SXTX, 1);
    }
  }
  return Res;
}

OpDispatchBuilder::ZMMQuad OpDispatchBuilder::AVX512_LoadZMMOperand(X86Tables::DecodedOp Op, const X86Tables::DecodedOperand& Operand,
                                                                    uint8_t NumLanes, OpSize ElemSize, bool MaskedLoad, Ref KMask,
                                                                    bool AllOrNothingMask) {
  if (Operand.IsGPR()) {
    return AVX512_LoadZMMReg(Operand.Data.GPR.GPR, NumLanes);
  }
  return AVX512_LoadZMMMem(Op, Operand, NumLanes, NumLanes * 16U, ElemSize, MaskedLoad, KMask, AllOrNothingMask);
}

void OpDispatchBuilder::AVX512_StoreZMMMem(X86Tables::DecodedOp Op, const X86Tables::DecodedOperand& Operand, const ZMMQuad& Val,
                                           uint8_t NumLanes, uint8_t TotalBytes, OpSize ElemSize, Ref KMask) {
  Ref BaseAddr = MakeSegmentAddress(Op, Operand);
  const uint32_t ElemBytes = IR::OpSizeToSize(ElemSize);
  const uint32_t TotalElems = TotalBytes / ElemBytes;

  if (KMask) {
    Ref EffectiveK = (TotalElems < 64) ? _Bfe(OpSize::i64Bit, TotalElems, 0, KMask) : KMask;
    for (uint8_t i = 0; i < NumLanes; ++i) {
      if (i * 16U >= TotalBytes) {
        break;
      }
      Ref LaneMask = AVX512_ExpandLaneMask(EffectiveK, i, ElemSize);
      Ref LaneAddr = (i == 0) ? BaseAddr : _Add(OpSize::i64Bit, BaseAddr, Constant(i * 16U));
      _VStoreVectorMasked(OpSize::i128Bit, ElemSize, LaneMask, Val.Lanes[i], LaneAddr, Invalid(), MemOffsetType::SXTX, 1);
    }
    return;
  }

  if (TotalBytes < 16) {
    OpSize StoreSz = IR::SizeToOpSize(TotalBytes);
    Ref Scalar = _VExtractToGPR(OpSize::i128Bit, StoreSz, Val.Lanes[0], 0);
    _StoreMemGPR(StoreSz, BaseAddr, Scalar, OpSize::i8Bit);
    return;
  }

  for (uint8_t i = 0; i < NumLanes; ++i) {
    if (i * 16U >= TotalBytes) {
      break;
    }
    if (i == 0) {
      _StoreMemFPR(OpSize::i128Bit, BaseAddr, Val.Lanes[0], OpSize::i8Bit);
    } else {
      _StoreMemFPR(OpSize::i128Bit, Val.Lanes[i], BaseAddr, Constant(i * 16U), OpSize::i8Bit, MemOffsetType::SXTX, 1);
    }
  }
}

// ============================================================================
// A. Opmask (VEX-encoded K*) Instructions
// ============================================================================

void OpDispatchBuilder::AVX512_KBinary(OpcodeArgs, uint8_t OpKind, bool IsByteOrDword) {
  const bool HasW = (Op->Flags & X86Tables::DecodeFlags::FLAG_OPTION_AVX_W) != 0;
  const uint8_t Width = KOpWidthBits(IsByteOrDword, HasW);

  Ref Src1 = AVX512_LoadKReg(Op->Src[0].Data.GPR.GPR);
  Ref Src2 = AVX512_LoadKReg(Op->Src[1].Data.GPR.GPR);
  Ref Res {};

  switch (OpKind) {
  case 0: Res = _And(OpSize::i64Bit, Src1, Src2); break;                    // KAND
  case 1: Res = _Andn(OpSize::i64Bit, Src2, Src1); break;                   // KANDN (~Src1 & Src2)
  case 2: Res = _Or(OpSize::i64Bit, Src1, Src2); break;                     // KOR
  case 3: Res = _Xor(OpSize::i64Bit, Src1, Src2); break;                    // KXOR
  case 4: Res = _Not(OpSize::i64Bit, _Xor(OpSize::i64Bit, Src1, Src2)); break; // KXNOR
  case 5: Res = _Add(OpSize::i64Bit, Src1, Src2); break;                    // KADD
  default: FEX_UNREACHABLE;
  }

  if (Width < 64) {
    Res = _Bfe(OpSize::i64Bit, Width, 0, Res);
  }
  AVX512_StoreKReg(Op->Dest.Data.GPR.GPR, Res);
}

void OpDispatchBuilder::AVX512_KNOT(OpcodeArgs, bool IsByteOrDword) {
  const bool HasW = (Op->Flags & X86Tables::DecodeFlags::FLAG_OPTION_AVX_W) != 0;
  const uint8_t Width = KOpWidthBits(IsByteOrDword, HasW);
  Ref Src = AVX512_LoadKReg(Op->Src[0].Data.GPR.GPR);
  Ref Res = _Not(OpSize::i64Bit, Src);
  if (Width < 64) {
    Res = _Bfe(OpSize::i64Bit, Width, 0, Res);
  }
  AVX512_StoreKReg(Op->Dest.Data.GPR.GPR, Res);
}

void OpDispatchBuilder::AVX512_KUNPCK(OpcodeArgs, bool IsBW) {
  const bool HasW = (Op->Flags & X86Tables::DecodeFlags::FLAG_OPTION_AVX_W) != 0;
  const uint8_t HalfBits = IsBW ? 8 : (HasW ? 32 : 16);

  // Per Intel SDM: DEST[HalfBits-1:0] = SRC2[HalfBits-1:0], DEST[2*HalfBits-1:HalfBits] = SRC1[HalfBits-1:0]
  Ref Src1 = _Bfe(OpSize::i64Bit, HalfBits, 0, AVX512_LoadKReg(Op->Src[0].Data.GPR.GPR));
  Ref Src2 = _Bfe(OpSize::i64Bit, HalfBits, 0, AVX512_LoadKReg(Op->Src[1].Data.GPR.GPR));
  Ref Res = _Or(OpSize::i64Bit, Src2, _Lshl(OpSize::i64Bit, Src1, Constant(HalfBits)));
  AVX512_StoreKReg(Op->Dest.Data.GPR.GPR, Res);
}

void OpDispatchBuilder::AVX512_KSHIFT(OpcodeArgs, bool IsLeft, bool IsDwordOrQword) {
  const bool HasW = (Op->Flags & X86Tables::DecodeFlags::FLAG_OPTION_AVX_W) != 0;
  const uint8_t Width = IsDwordOrQword ? (HasW ? 64 : 32) : (HasW ? 16 : 8);
  const uint8_t Count = static_cast<uint8_t>(Op->Src[1].Literal());

  Ref Res;
  if (Count >= Width) {
    Res = Constant(0);
  } else {
    Ref Src = AVX512_LoadKReg(Op->Src[0].Data.GPR.GPR);
    if (Width < 64) {
      Src = _Bfe(OpSize::i64Bit, Width, 0, Src);
    }
    if (Count == 0) {
      Res = Src;
    } else if (IsLeft) {
      Res = _Lshl(OpSize::i64Bit, Src, Constant(Count));
      if (Width < 64) {
        Res = _Bfe(OpSize::i64Bit, Width, 0, Res);
      }
    } else {
      Res = _Lshr(OpSize::i64Bit, Src, Constant(Count));
    }
  }
  AVX512_StoreKReg(Op->Dest.Data.GPR.GPR, Res);
}

void OpDispatchBuilder::AVX512_KTest(OpcodeArgs, bool IsKTEST, bool IsByteOrDword) {
  const bool HasW = (Op->Flags & X86Tables::DecodeFlags::FLAG_OPTION_AVX_W) != 0;
  const uint8_t Width = KOpWidthBits(IsByteOrDword, HasW);
  const uint64_t Mask = MakeLowBitsMask(Width);

  Ref Src1 = AVX512_LoadKReg(Op->Dest.Data.GPR.GPR);
  Ref Src2 = AVX512_LoadKReg(Op->Src[0].Data.GPR.GPR);
  if (Width < 64) {
    Src1 = _Bfe(OpSize::i64Bit, Width, 0, Src1);
    Src2 = _Bfe(OpSize::i64Bit, Width, 0, Src2);
  }

  Ref ZFTest;
  Ref CFZeroWhenTrue;
  if (IsKTEST) {
    // KTEST: ZF = ((Src1 & Src2) == 0), CF = ((~Src1 & Src2) == 0)
    ZFTest = _And(OpSize::i64Bit, Src1, Src2);
    CFZeroWhenTrue = _Andn(OpSize::i64Bit, Src2, Src1);
  } else {
    // KORTEST: ZF = ((Src1 | Src2) == 0), CF = ((Src1 | Src2) == Mask)
    Ref OrVal = _Or(OpSize::i64Bit, Src1, Src2);
    ZFTest = OrVal;
    CFZeroWhenTrue = _Xor(OpSize::i64Bit, OrVal, Constant(Mask));
  }

  Ref ZFNonZero = To01(OpSize::i64Bit, ZFTest);
  Ref CFInvertedBit = To01(OpSize::i64Bit, CFZeroWhenTrue);
  SetNZ_ZeroCV(OpSize::i32Bit, ZFNonZero);
  SetCFInverted(CFInvertedBit);
  ZeroPF_AF();
}

void OpDispatchBuilder::AVX512_KMOV(OpcodeArgs, uint8_t Mode, bool IsByteOrDword) {
  const bool HasW = (Op->Flags & X86Tables::DecodeFlags::FLAG_OPTION_AVX_W) != 0;
  uint8_t Width;
  if (Mode == 4 || Mode == 5) {
    Width = HasW ? 64 : 32; // pp=F2: KMOVD/Q
  } else if (Mode == 2 || Mode == 3) {
    Width = IsByteOrDword ? 8 : 16; // pp=66/NP: KMOVB/W with r32
  } else {
    Width = KOpWidthBits(IsByteOrDword, HasW);
  }
  const OpSize MemOpSize = IR::SizeToOpSize(Width / 8);

  switch (Mode) {
  case 0: { // k1, k2/m
    Ref Val;
    if (Op->Src[0].IsGPR()) {
      Val = AVX512_LoadKReg(Op->Src[0].Data.GPR.GPR);
    } else {
      Val = LoadSourceGPR_WithOpSize(Op, Op->Src[0], MemOpSize, Op->Flags);
    }
    if (Width < 64) {
      Val = _Bfe(OpSize::i64Bit, Width, 0, Val);
    }
    AVX512_StoreKReg(Op->Dest.Data.GPR.GPR, Val);
    break;
  }
  case 1: { // m, k1
    Ref Val = AVX512_LoadKReg(Op->Src[0].Data.GPR.GPR);
    StoreResultGPR_WithOpSize(Op, Op->Dest, Val, MemOpSize);
    break;
  }
  case 2:
  case 4: { // k1, r32/r64
    const OpSize GPRLoadSize = (Width == 64 && Is64BitMode) ? OpSize::i64Bit : OpSize::i32Bit;
    Ref Val = LoadSourceGPR_WithOpSize(Op, Op->Src[0], GPRLoadSize, Op->Flags);
    if (Width < 64) {
      Val = _Bfe(OpSize::i64Bit, Width, 0, Val);
    }
    AVX512_StoreKReg(Op->Dest.Data.GPR.GPR, Val);
    break;
  }
  case 3:
  case 5: { // r32/r64, k1
    const OpSize GPRStoreSize = (Width == 64 && Is64BitMode) ? OpSize::i64Bit : OpSize::i32Bit;
    Ref Val = AVX512_LoadKReg(Op->Src[0].Data.GPR.GPR);
    if (Width < 64) {
      Val = _Bfe(OpSize::i64Bit, Width, 0, Val);
    }
    StoreResultGPR_WithOpSize(Op, Op->Dest, Val, GPRStoreSize);
    break;
  }
  default: FEX_UNREACHABLE;
  }
}

// ============================================================================
// B. EVEX Moves & Subvector Moves
// ============================================================================

void OpDispatchBuilder::AVX512_VMOV(OpcodeArgs, OpSize ElemSize, bool IsStoreForm, bool /*NonTemporal*/) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;

  if (IsStoreForm && !Op->Dest.IsGPR()) {
    // Store to memory (merging mask with fault suppression)
    ZMMQuad Src = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, NumLanes);
    AVX512_StoreZMMMem(Op, Op->Dest, Src, NumLanes, NumLanes * 16U, ElemSize, KMask);
    return;
  }

  ZMMQuad Src = AVX512_LoadZMMOperand(Op, Op->Src[0], NumLanes, ElemSize, true, KMask);
  ZMMQuad Res = AVX512_ApplyWriteMask(Op, Src, NumLanes, ElemSize, KMask);
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
}

void OpDispatchBuilder::AVX512_VMOVScalar(OpcodeArgs, OpSize ElemSize, bool IsStoreForm) {
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;
  Ref Zero = LoadZeroVector(OpSize::i128Bit);
  const uint8_t ElemBytes = IR::OpSizeToSize(ElemSize);

  if (IsStoreForm && !Op->Dest.IsGPR()) {
    // VMOVSS/SD m32/64 {k1}, xmm
    ZMMQuad Src = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, 1);
    AVX512_StoreZMMMem(Op, Op->Dest, Src, 1, ElemBytes, ElemSize, KMask);
    return;
  }

  if (!Op->Src[0].IsGPR()) {
    // VMOVSS/SD xmm1 {k1}{z}, m32/64 (Src[0] is memory; vvvv unused; bits [127:32/64] = 0!)
    ZMMQuad Loaded = AVX512_LoadZMMMem(Op, Op->Src[0], 1, ElemBytes, ElemSize, true, KMask);
    Ref Lane0 = Loaded.Lanes[0];
    if (KMask) {
      Ref Bit0 = _And(OpSize::i64Bit, KMask, Constant(1));
      Ref ElemMask = _Select(OpSize::i64Bit, OpSize::i64Bit, CondClass::NEQ, Bit0, Constant(0), Constant(~0ULL), Constant(0));
      Ref MaskVec = _VInsGPR(OpSize::i128Bit, ElemSize, 0, Zero, ElemMask);
      if (Op->EVEX.z) {
        Lane0 = _VAnd(OpSize::i128Bit, Lane0, MaskVec);
      } else {
        ZMMQuad Old = AVX512_LoadZMMReg(Op->Dest.Data.GPR.GPR, 1);
        // Only element 0 comes from Old when k[0]==0; bits [127:32/64] are STILL zeroed!
        Ref OldElem0 = _VInsElement(OpSize::i128Bit, ElemSize, 0, 0, Zero, Old.Lanes[0]);
        Lane0 = _VBSL(OpSize::i128Bit, MaskVec, Lane0, OldElem0);
      }
    }
    ZMMQuad Out {};
    Out.Lanes[0] = Lane0;
    AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Out, 1);
    return;
  }

  // Register-register 3-operand form: Dest = merge(Src1_vvvv[127:32/64], masked(Src2_reg_or_rm[31/63:0]))
  ZMMQuad Src1 = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, 1);
  ZMMQuad Src2 = AVX512_LoadZMMReg(Op->Src[1].Data.GPR.GPR, 1);
  Ref Merged = _VInsElement(OpSize::i128Bit, ElemSize, 0, 0, Src1.Lanes[0], Src2.Lanes[0]);

  if (KMask) {
    Ref Bit0 = _And(OpSize::i64Bit, KMask, Constant(1));
    Ref ElemMask = _Select(OpSize::i64Bit, OpSize::i64Bit, CondClass::NEQ, Bit0, Constant(0), Constant(~0ULL), Constant(0));
    Ref MaskVec = _VInsGPR(OpSize::i128Bit, ElemSize, 0, Zero, ElemMask);
    if (Op->EVEX.z) {
      // Zero element 0 if k[0]==0, preserve Src1[127:32/64]
      Ref ZeroElem0 = _VInsElement(OpSize::i128Bit, ElemSize, 0, 0, Src1.Lanes[0], Zero);
      Merged = _VBSL(OpSize::i128Bit, MaskVec, Merged, ZeroElem0);
    } else {
      ZMMQuad Old = AVX512_LoadZMMReg(Op->Dest.Data.GPR.GPR, 1);
      Ref OldElem0 = _VInsElement(OpSize::i128Bit, ElemSize, 0, 0, Src1.Lanes[0], Old.Lanes[0]);
      Merged = _VBSL(OpSize::i128Bit, MaskVec, Merged, OldElem0);
    }
  }
  ZMMQuad Out {};
  Out.Lanes[0] = Merged;
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Out, 1);
}

void OpDispatchBuilder::AVX512_VMOVDQ(OpcodeArgs, OpSize ElemSize, uint8_t Form) {
  Ref Zero = LoadZeroVector(OpSize::i128Bit);
  switch (Form) {
  case 0: { // 0x6E: VMOVD/Q xmm, r/m32/64
    Ref Val = LoadSourceGPR_WithOpSize(Op, Op->Src[0], ElemSize, Op->Flags);
    ZMMQuad Out {};
    Out.Lanes[0] = _VInsGPR(OpSize::i128Bit, ElemSize, 0, Zero, Val);
    AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Out, 1);
    break;
  }
  case 1: { // 0x7E (66): VMOVD/Q r/m32/64, xmm
    ZMMQuad Src = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, 1);
    Ref Val = _VExtractToGPR(OpSize::i128Bit, ElemSize, Src.Lanes[0], 0);
    StoreResultGPR_WithOpSize(Op, Op->Dest, Val, ElemSize);
    break;
  }
  case 2: { // 0x7E (F3): VMOVQ xmm, xmm/m64
    ZMMQuad Out {};
    if (Op->Src[0].IsGPR()) {
      ZMMQuad Src = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, 1);
      Out.Lanes[0] = _VInsElement(OpSize::i128Bit, OpSize::i64Bit, 0, 0, Zero, Src.Lanes[0]);
    } else {
      Out = AVX512_LoadZMMMem(Op, Op->Src[0], 1, 8, OpSize::i64Bit, false, nullptr);
    }
    AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Out, 1);
    break;
  }
  case 3: { // 0xD6 (66): VMOVQ xmm/m64, xmm
    ZMMQuad Src = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, 1);
    if (Op->Dest.IsGPR()) {
      ZMMQuad Out {};
      Out.Lanes[0] = _VInsElement(OpSize::i128Bit, OpSize::i64Bit, 0, 0, Zero, Src.Lanes[0]);
      AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Out, 1);
    } else {
      AVX512_StoreZMMMem(Op, Op->Dest, Src, 1, 8, OpSize::i64Bit, nullptr);
    }
    break;
  }
  default: FEX_UNREACHABLE;
  }
}

void OpDispatchBuilder::AVX512_VMOVLP_HP(OpcodeArgs, bool IsHigh, bool IsStore) {
  if (IsStore) {
    ZMMQuad Src = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, 1);
    Ref Addr = MakeSegmentAddress(Op, Op->Dest);
    _VStoreVectorElement(OpSize::i128Bit, OpSize::i64Bit, Src.Lanes[0], IsHigh ? 1 : 0, Addr);
    return;
  }

  ZMMQuad Src1 = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, 1);
  ZMMQuad Out {};
  if (Op->Src[1].IsGPR()) {
    // Reg-reg: IsHigh=false -> VMOVHLPS (dest[63:0] = src2[127:64], dest[127:64] = src1[127:64])
    //          IsHigh=true  -> VMOVLHPS (dest[63:0] = src1[63:0],   dest[127:64] = src2[63:0])
    ZMMQuad Src2 = AVX512_LoadZMMReg(Op->Src[1].Data.GPR.GPR, 1);
    if (!IsHigh) {
      Out.Lanes[0] = _VInsElement(OpSize::i128Bit, OpSize::i64Bit, 0, 1, Src1.Lanes[0], Src2.Lanes[0]);
    } else {
      Out.Lanes[0] = _VInsElement(OpSize::i128Bit, OpSize::i64Bit, 1, 0, Src1.Lanes[0], Src2.Lanes[0]);
    }
  } else {
    Ref Addr = MakeSegmentAddress(Op, Op->Src[1]);
    Out.Lanes[0] = _VLoadVectorElement(OpSize::i128Bit, OpSize::i64Bit, Src1.Lanes[0], IsHigh ? 1 : 0, Addr);
  }
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Out, 1);
}

void OpDispatchBuilder::AVX512_VMOVDUP(OpcodeArgs, uint8_t Mode) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  const OpSize ElemSize = (Mode == 2) ? OpSize::i64Bit : OpSize::i32Bit;
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;

  ZMMQuad Src {};
  Ref SrcMask = nullptr;
  if (KMask && !Op->Src[0].IsGPR()) {
    // Map destination mask bits to the exact source elements actually read by each DUP variant
    if (Mode == 0) {
      // VMOVSLDUP: even dwords [0,2,4,...] feed pairs (2k, 2k+1)
      SrcMask = _And(OpSize::i64Bit, _Or(OpSize::i64Bit, KMask, _Lshr(OpSize::i64Bit, KMask, Constant(1))), Constant(0x5555555555555555ULL));
    } else if (Mode == 1) {
      // VMOVSHDUP: odd dwords [1,3,5,...] feed pairs (2k, 2k+1)
      SrcMask = _And(OpSize::i64Bit, _Or(OpSize::i64Bit, KMask, _Lshl(OpSize::i64Bit, KMask, Constant(1))), Constant(0xAAAAAAAAAAAAAAAAULL));
    } else {
      // VMOVDDUP: even qwords [0,2,4,6] feed pairs (2k, 2k+1)
      SrcMask = _And(OpSize::i64Bit, _Or(OpSize::i64Bit, KMask, _Lshr(OpSize::i64Bit, KMask, Constant(1))), Constant(0x5555555555555555ULL));
    }
  }
  if (Mode == 2 && NumLanes == 1 && !Op->Src[0].IsGPR()) {
    // VMOVDDUP xmm, m64 reads only 8 bytes!
    Src = AVX512_LoadZMMMem(Op, Op->Src[0], 1, 8, OpSize::i64Bit, SrcMask != nullptr, SrcMask);
  } else {
    Src = AVX512_LoadZMMOperand(Op, Op->Src[0], NumLanes, ElemSize, SrcMask != nullptr, SrcMask);
  }

  ZMMQuad Res {};
  for (uint8_t i = 0; i < NumLanes; ++i) {
    if (Mode == 0) {
      // VMOVSLDUP: [0,0,2,2]
      Res.Lanes[i] = _VTrn(OpSize::i128Bit, OpSize::i32Bit, Src.Lanes[i], Src.Lanes[i]);
    } else if (Mode == 1) {
      // VMOVSHDUP: [1,1,3,3]
      Res.Lanes[i] = _VTrn2(OpSize::i128Bit, OpSize::i32Bit, Src.Lanes[i], Src.Lanes[i]);
    } else {
      // VMOVDDUP: [0,0]
      Res.Lanes[i] = _VDupElement(OpSize::i128Bit, OpSize::i64Bit, Src.Lanes[i], 0);
    }
  }
  Res = AVX512_ApplyWriteMask(Op, Res, NumLanes, ElemSize, KMask);
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
}

// ============================================================================
// C. EVEX Broadcasts, Inserts, Extracts
// ============================================================================

void OpDispatchBuilder::AVX512_VPBROADCAST(OpcodeArgs, OpSize ElemSize, bool FromGPR) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;
  const uint32_t TotalElems = (NumLanes * 16U) / IR::OpSizeToSize(ElemSize);
  Ref Bcast;

  if (FromGPR) {
    const OpSize GPRLoadSz = (ElemSize == OpSize::i64Bit && Is64BitMode) ? OpSize::i64Bit : OpSize::i32Bit;
    Ref Val = LoadSourceGPR_WithOpSize(Op, Op->Src[0], GPRLoadSz, Op->Flags);
    Bcast = _VDupFromGPR(OpSize::i128Bit, ElemSize, Val);
  } else if (Op->Src[0].IsGPR()) {
    ZMMQuad Src = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, 1);
    Bcast = _VDupElement(OpSize::i128Bit, ElemSize, Src.Lanes[0], 0);
  } else {
    Ref Addr = MakeSegmentAddress(Op, Op->Src[0]);
    if (KMask) {
      Ref ActiveBits = (TotalElems < 64) ? _Bfe(OpSize::i64Bit, TotalElems, 0, KMask) : KMask;
      Ref AnyActive = _Select(OpSize::i64Bit, OpSize::i64Bit, CondClass::NEQ, ActiveBits, Constant(0), Constant(~0ULL), Constant(0));
      Ref Mask1 = _VInsGPR(OpSize::i128Bit, ElemSize, 0, LoadZeroVector(OpSize::i128Bit), AnyActive);
      Ref Loaded = _VLoadVectorMasked(OpSize::i128Bit, ElemSize, Mask1, Addr, Invalid(), MemOffsetType::SXTX, 1);
      Bcast = _VDupElement(OpSize::i128Bit, ElemSize, Loaded, 0);
    } else {
      Ref Val = _LoadMemGPR(ElemSize, Addr, OpSize::i8Bit);
      Bcast = _VDupFromGPR(OpSize::i128Bit, ElemSize, Val);
    }
  }

  ZMMQuad Res {};
  for (uint8_t i = 0; i < NumLanes; ++i) {
    Res.Lanes[i] = Bcast;
  }
  Res = AVX512_ApplyWriteMask(Op, Res, NumLanes, ElemSize, KMask);
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
}

void OpDispatchBuilder::AVX512_VBROADCASTSubVec(OpcodeArgs, uint8_t SubVecBytes, OpSize ElemSize) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;
  const uint32_t TotalElems = (NumLanes * 16U) / IR::OpSizeToSize(ElemSize);
  const uint32_t SubElems = SubVecBytes / IR::OpSizeToSize(ElemSize);

  ZMMQuad Src {};
  if (Op->Src[0].IsGPR()) {
    Src = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, 1);
  } else {
    // Fault suppression: element j of subvector is needed iff any replicated copy (j, j+SubElems, ...) is unmasked
    Ref SubMask = nullptr;
    if (KMask) {
      Ref Acc = Constant(0);
      const uint32_t Copies = TotalElems / SubElems;
      for (uint32_t c = 0; c < Copies; ++c) {
        Ref Sh = c ? _Lshr(OpSize::i64Bit, KMask, Constant(c * SubElems)) : KMask;
        Acc = _Or(OpSize::i64Bit, Acc, Sh);
      }
      SubMask = _Bfe(OpSize::i64Bit, SubElems, 0, Acc);
    }
    const uint8_t SrcLanes = SubVecBytes <= 16 ? 1 : 2;
    Src = AVX512_LoadZMMMem(Op, Op->Src[0], SrcLanes, SubVecBytes, ElemSize, SubMask != nullptr, SubMask);
  }

  ZMMQuad Res {};
  if (SubVecBytes == 8) {
    Ref L = _VDupElement(OpSize::i128Bit, OpSize::i64Bit, Src.Lanes[0], 0);
    for (uint8_t i = 0; i < NumLanes; ++i) Res.Lanes[i] = L;
  } else if (SubVecBytes == 16) {
    for (uint8_t i = 0; i < NumLanes; ++i) Res.Lanes[i] = Src.Lanes[0];
  } else { // 32 bytes -> ZMM (4 lanes)
    Res.Lanes[0] = Src.Lanes[0];
    Res.Lanes[1] = Src.Lanes[1];
    Res.Lanes[2] = Src.Lanes[0];
    Res.Lanes[3] = Src.Lanes[1];
  }

  Res = AVX512_ApplyWriteMask(Op, Res, NumLanes, ElemSize, KMask);
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
}

void OpDispatchBuilder::AVX512_VINSERTSubVec(OpcodeArgs, uint8_t SubVecBytes, OpSize ElemSize) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;
  const uint8_t SubLanes = SubVecBytes / 16;
  const uint8_t NumSlots = NumLanes / SubLanes;
  const uint8_t Slot = static_cast<uint8_t>(Op->Src[2].Literal()) & (NumSlots - 1);
  const uint8_t StartLane = Slot * SubLanes;

  ZMMQuad Src1 = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, NumLanes);
  ZMMQuad Src2 {};
  if (Op->Src[1].IsGPR()) {
    Src2 = AVX512_LoadZMMReg(Op->Src[1].Data.GPR.GPR, SubLanes);
  } else {
    Ref SubMask = nullptr;
    if (KMask) {
      const uint32_t ElemsPerSub = SubVecBytes / IR::OpSizeToSize(ElemSize);
      const uint32_t Shift = Slot * ElemsPerSub;
      SubMask = Shift ? _Lshr(OpSize::i64Bit, KMask, Constant(Shift)) : KMask;
    }
    Src2 = AVX512_LoadZMMMem(Op, Op->Src[1], SubLanes, SubVecBytes, ElemSize, SubMask != nullptr, SubMask);
  }

  ZMMQuad Res = Src1;
  for (uint8_t i = 0; i < SubLanes; ++i) {
    Res.Lanes[StartLane + i] = Src2.Lanes[i];
  }
  Res = AVX512_ApplyWriteMask(Op, Res, NumLanes, ElemSize, KMask);
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
}

void OpDispatchBuilder::AVX512_VEXTRACTSubVec(OpcodeArgs, uint8_t SubVecBytes, OpSize ElemSize) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;
  const uint8_t SubLanes = SubVecBytes / 16;
  const uint8_t NumSlots = NumLanes / SubLanes;
  const uint8_t Slot = static_cast<uint8_t>(Op->Src[1].Literal()) & (NumSlots - 1);
  const uint8_t StartLane = Slot * SubLanes;

  ZMMQuad Src = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, NumLanes);
  ZMMQuad Extracted {};
  for (uint8_t i = 0; i < SubLanes; ++i) {
    Extracted.Lanes[i] = Src.Lanes[StartLane + i];
  }

  if (Op->Dest.IsGPR()) {
    ZMMQuad Res = AVX512_ApplyWriteMask(Op, Extracted, SubLanes, ElemSize, KMask);
    AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, SubLanes);
  } else {
    AVX512_StoreZMMMem(Op, Op->Dest, Extracted, SubLanes, SubVecBytes, ElemSize, KMask);
  }
}

void OpDispatchBuilder::AVX512_VINSERTPS(OpcodeArgs) {
  const uint8_t Imm = static_cast<uint8_t>(Op->Src[2].Literal());
  const uint8_t DstIdx = (Imm >> 4) & 0b11;
  const uint8_t ZeroMask = Imm & 0xF;

  ZMMQuad Src1 = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, 1);
  Ref Lane0 = Src1.Lanes[0];
  if (Op->Src[1].IsGPR()) {
    const uint8_t SrcIdx = (Imm >> 6) & 0b11;
    ZMMQuad Src2 = AVX512_LoadZMMReg(Op->Src[1].Data.GPR.GPR, 1);
    Lane0 = _VInsElement(OpSize::i128Bit, OpSize::i32Bit, DstIdx, SrcIdx, Lane0, Src2.Lanes[0]);
  } else {
    Ref Addr = MakeSegmentAddress(Op, Op->Src[1]);
    Lane0 = _VLoadVectorElement(OpSize::i128Bit, OpSize::i32Bit, Lane0, DstIdx, Addr);
  }
  if (ZeroMask) {
    Ref Zero = LoadZeroVector(OpSize::i128Bit);
    for (uint8_t i = 0; i < 4; ++i) {
      if (ZeroMask & (1u << i)) {
        Lane0 = _VInsElement(OpSize::i128Bit, OpSize::i32Bit, i, 0, Lane0, Zero);
      }
    }
  }
  ZMMQuad Out {};
  Out.Lanes[0] = Lane0;
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Out, 1);
}

void OpDispatchBuilder::AVX512_VPINSR(OpcodeArgs, OpSize ElemSize) {
  const uint32_t Elems = ElemsPer128(ElemSize);
  const uint8_t Idx = static_cast<uint8_t>(Op->Src[2].Literal()) & (Elems - 1);
  ZMMQuad Src1 = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, 1);
  ZMMQuad Out {};
  if (Op->Src[1].IsGPR()) {
    const OpSize LoadSz = (ElemSize == OpSize::i64Bit && Is64BitMode) ? OpSize::i64Bit : OpSize::i32Bit;
    Ref Val = LoadSourceGPR_WithOpSize(Op, Op->Src[1], LoadSz, Op->Flags);
    Out.Lanes[0] = _VInsGPR(OpSize::i128Bit, ElemSize, Idx, Src1.Lanes[0], Val);
  } else {
    Ref Addr = MakeSegmentAddress(Op, Op->Src[1]);
    Out.Lanes[0] = _VLoadVectorElement(OpSize::i128Bit, ElemSize, Src1.Lanes[0], Idx, Addr);
  }
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Out, 1);
}

void OpDispatchBuilder::AVX512_VPEXTR(OpcodeArgs, OpSize ElemSize) {
  const uint32_t Elems = ElemsPer128(ElemSize);
  const uint8_t Idx = static_cast<uint8_t>(Op->Src[1].Literal()) & (Elems - 1);
  ZMMQuad Src = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, 1);

  if (Op->Dest.IsGPR()) {
    Ref Val = _VExtractToGPR(OpSize::i128Bit, ElemSize, Src.Lanes[0], Idx);
    const OpSize GPRStoreSz = (ElemSize == OpSize::i64Bit && Is64BitMode) ? OpSize::i64Bit : OpSize::i32Bit;
    StoreResultGPR_WithOpSize(Op, Op->Dest, Val, GPRStoreSz);
  } else {
    Ref Addr = MakeSegmentAddress(Op, Op->Dest);
    _VStoreVectorElement(OpSize::i128Bit, ElemSize, Src.Lanes[0], Idx, Addr);
  }
}

// ============================================================================
// D. EVEX Integer ALU, Logic, Ternary, Shifts, Rotates, Compare, Test, Mask
// ============================================================================

void OpDispatchBuilder::AVX512_IntBinaryALU(OpcodeArgs, IROps IROp, OpSize ElemSize) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;

  ZMMQuad Src1 = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, NumLanes);
  ZMMQuad Src2 = AVX512_LoadZMMOperand(Op, Op->Src[1], NumLanes, ElemSize, true, KMask);
  ZMMQuad Res {};

  const bool IsBitwise = (IROp == IROps::OP_VAND || IROp == IROps::OP_VOR || IROp == IROps::OP_VXOR);
  const bool Is64MinMax = (ElemSize == OpSize::i64Bit) &&
                          (IROp == IROps::OP_VSMIN || IROp == IROps::OP_VSMAX || IROp == IROps::OP_VUMIN || IROp == IROps::OP_VUMAX);

  Ref SignMask64 = Is64MinMax && (IROp == IROps::OP_VUMIN || IROp == IROps::OP_VUMAX)
                     ? _VDupFromGPR(OpSize::i128Bit, OpSize::i64Bit, Constant(0x8000000000000000ULL))
                     : nullptr;

  for (uint8_t i = 0; i < NumLanes; ++i) {
    Ref A = Src1.Lanes[i];
    Ref B = Src2.Lanes[i];
    if (IsBitwise) {
      if (IROp == IROps::OP_VAND) Res.Lanes[i] = _VAnd(OpSize::i128Bit, A, B);
      else if (IROp == IROps::OP_VOR) Res.Lanes[i] = _VOr(OpSize::i128Bit, A, B);
      else Res.Lanes[i] = _VXor(OpSize::i128Bit, A, B);
    } else if (Is64MinMax) {
      Ref CmpA = SignMask64 ? _VXor(OpSize::i128Bit, A, SignMask64) : A;
      Ref CmpB = SignMask64 ? _VXor(OpSize::i128Bit, B, SignMask64) : B;
      Ref AGtB = _VCMPGT(OpSize::i128Bit, OpSize::i64Bit, CmpA, CmpB);
      const bool IsMax = (IROp == IROps::OP_VSMAX || IROp == IROps::OP_VUMAX);
      Res.Lanes[i] = _VBSL(OpSize::i128Bit, AGtB, IsMax ? A : B, IsMax ? B : A);
    } else {
      DeriveOp(LaneRes, IROp, _VAdd(OpSize::i128Bit, ElemSize, A, B));
      Res.Lanes[i] = LaneRes;
    }
  }

  Res = AVX512_ApplyWriteMask(Op, Res, NumLanes, ElemSize, KMask);
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
}

void OpDispatchBuilder::AVX512_VPANDN(OpcodeArgs, OpSize ElemSize) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;

  ZMMQuad Src1 = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, NumLanes);
  ZMMQuad Src2 = AVX512_LoadZMMOperand(Op, Op->Src[1], NumLanes, ElemSize, true, KMask);
  ZMMQuad Res {};
  for (uint8_t i = 0; i < NumLanes; ++i) {
    Res.Lanes[i] = _VAndn(OpSize::i128Bit, Src2.Lanes[i], Src1.Lanes[i]);
  }
  Res = AVX512_ApplyWriteMask(Op, Res, NumLanes, ElemSize, KMask);
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
}

void OpDispatchBuilder::AVX512_VPMULLQ(OpcodeArgs) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;

  ZMMQuad Src1 = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, NumLanes);
  ZMMQuad Src2 = AVX512_LoadZMMOperand(Op, Op->Src[1], NumLanes, OpSize::i64Bit, true, KMask);
  ZMMQuad Res {};
  for (uint8_t i = 0; i < NumLanes; ++i) {
    Ref A0 = _VExtractToGPR(OpSize::i128Bit, OpSize::i64Bit, Src1.Lanes[i], 0);
    Ref B0 = _VExtractToGPR(OpSize::i128Bit, OpSize::i64Bit, Src2.Lanes[i], 0);
    Ref P0 = _Mul(OpSize::i64Bit, A0, B0);
    Ref A1 = _VExtractToGPR(OpSize::i128Bit, OpSize::i64Bit, Src1.Lanes[i], 1);
    Ref B1 = _VExtractToGPR(OpSize::i128Bit, OpSize::i64Bit, Src2.Lanes[i], 1);
    Ref P1 = _Mul(OpSize::i64Bit, A1, B1);
    Ref Lane = _VDupFromGPR(OpSize::i128Bit, OpSize::i64Bit, P0);
    Res.Lanes[i] = _VInsGPR(OpSize::i128Bit, OpSize::i64Bit, 1, Lane, P1);
  }
  Res = AVX512_ApplyWriteMask(Op, Res, NumLanes, OpSize::i64Bit, KMask);
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
}

void OpDispatchBuilder::AVX512_VPMULHW(OpcodeArgs, bool Signed) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;
  ZMMQuad Src1 = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, NumLanes);
  ZMMQuad Src2 = AVX512_LoadZMMOperand(Op, Op->Src[1], NumLanes, OpSize::i16Bit, true, KMask, true);
  ZMMQuad Res {};
  for (uint8_t i = 0; i < NumLanes; ++i) {
    Res.Lanes[i] = Signed ? _VSMulH(OpSize::i128Bit, OpSize::i16Bit, Src1.Lanes[i], Src2.Lanes[i])
                          : _VUMulH(OpSize::i128Bit, OpSize::i16Bit, Src1.Lanes[i], Src2.Lanes[i]);
  }
  Res = AVX512_ApplyWriteMask(Op, Res, NumLanes, OpSize::i16Bit, KMask);
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
}

void OpDispatchBuilder::AVX512_VPMULHRSW(OpcodeArgs) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;
  ZMMQuad Src1 = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, NumLanes);
  ZMMQuad Src2 = AVX512_LoadZMMOperand(Op, Op->Src[1], NumLanes, OpSize::i16Bit, true, KMask, true);
  ZMMQuad Res {};
  for (uint8_t i = 0; i < NumLanes; ++i) {
    Res.Lanes[i] = PMULHRSWOpImpl(OpSize::i128Bit, Src1.Lanes[i], Src2.Lanes[i]);
  }
  Res = AVX512_ApplyWriteMask(Op, Res, NumLanes, OpSize::i16Bit, KMask);
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
}

void OpDispatchBuilder::AVX512_VPMULDQ(OpcodeArgs, bool Signed) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;
  ZMMQuad Src1 = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, NumLanes);
  ZMMQuad Src2 = AVX512_LoadZMMOperand(Op, Op->Src[1], NumLanes, OpSize::i64Bit, true, KMask);
  ZMMQuad Res {};
  for (uint8_t i = 0; i < NumLanes; ++i) {
    Res.Lanes[i] = PMULLOpImpl(OpSize::i128Bit, OpSize::i32Bit, Signed, Src1.Lanes[i], Src2.Lanes[i]);
  }
  Res = AVX512_ApplyWriteMask(Op, Res, NumLanes, OpSize::i64Bit, KMask);
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
}

void OpDispatchBuilder::AVX512_VPMADDWD(OpcodeArgs) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;
  ZMMQuad Src1 = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, NumLanes);
  ZMMQuad Src2 = AVX512_LoadZMMOperand(Op, Op->Src[1], NumLanes, OpSize::i32Bit, true, KMask);
  ZMMQuad Res {};
  for (uint8_t i = 0; i < NumLanes; ++i) {
    Res.Lanes[i] = PMADDWDOpImpl(OpSize::i128Bit, Src1.Lanes[i], Src2.Lanes[i]);
  }
  Res = AVX512_ApplyWriteMask(Op, Res, NumLanes, OpSize::i32Bit, KMask);
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
}

void OpDispatchBuilder::AVX512_VPMADDUBSW(OpcodeArgs) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;
  ZMMQuad Src1 = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, NumLanes);
  ZMMQuad Src2 = AVX512_LoadZMMOperand(Op, Op->Src[1], NumLanes, OpSize::i16Bit, true, KMask, true);
  ZMMQuad Res {};
  for (uint8_t i = 0; i < NumLanes; ++i) {
    Res.Lanes[i] = PMADDUBSWOpImpl(OpSize::i128Bit, Src1.Lanes[i], Src2.Lanes[i]);
  }
  Res = AVX512_ApplyWriteMask(Op, Res, NumLanes, OpSize::i16Bit, KMask);
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
}

void OpDispatchBuilder::AVX512_VPSADBW(OpcodeArgs) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  ZMMQuad Src1 = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, NumLanes);
  ZMMQuad Src2 = AVX512_LoadZMMOperand(Op, Op->Src[1], NumLanes, OpSize::i8Bit, false, nullptr);
  ZMMQuad Res {};
  for (uint8_t i = 0; i < NumLanes; ++i) {
    Res.Lanes[i] = PSADBWOpImpl(OpSize::i128Bit, Src1.Lanes[i], Src2.Lanes[i]);
  }
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
}

void OpDispatchBuilder::AVX512_VDBPSADBW(OpcodeArgs) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;
  const uint8_t Imm = static_cast<uint8_t>(Op->Src[2].Literal());

  ZMMQuad Src1 = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, NumLanes);
  ZMMQuad Src2 = AVX512_LoadZMMOperand(Op, Op->Src[1], NumLanes, OpSize::i16Bit, true, KMask, true);
  ZMMQuad Res {};

  // Build byte shuffle indices for Src2 dword selection (imm8[1:0], [3:2], [5:4], [7:6])
  uint64_t IdxLo = 0, IdxHi = 0;
  for (uint32_t d = 0; d < 4; ++d) {
    uint32_t base = ((Imm >> (d * 2)) & 3U) * 4U;
    for (uint32_t b = 0; b < 4; ++b) {
      uint32_t pos = d * 4 + b;
      uint64_t val = base + b;
      if (pos < 8) IdxLo |= (val << (pos * 8));
      else IdxHi |= (val << ((pos - 8) * 8));
    }
  }
  Ref ShufIdx = _VInsGPR(OpSize::i128Bit, OpSize::i64Bit, 1, _VDupFromGPR(OpSize::i128Bit, OpSize::i64Bit, Constant(IdxLo)), Constant(IdxHi));

  // For each 128-bit lane, compute 8 x 16-bit SAD4 outputs using 2 vectorized 16-byte abs-diff passes:
  // Even outputs (w0,w2,w4,w6): a[0..3], a[2..5], a[8..11], a[10..13] vs tmp2[0..3], tmp2[4..7], tmp2[8..11], tmp2[12..15]
  // Odd  outputs (w1,w3,w5,w7): a[1..4], a[3..6], a[9..12], a[11..14] vs tmp2[0..3], tmp2[4..7], tmp2[8..11], tmp2[12..15]
  Ref EvenIdx = _VInsGPR(OpSize::i128Bit, OpSize::i64Bit, 1,
                         _VDupFromGPR(OpSize::i128Bit, OpSize::i64Bit, Constant(0x0504030203020100ULL)),
                         Constant(0x0D0C0B0A0B0A0908ULL));
  Ref OddIdx = _VInsGPR(OpSize::i128Bit, OpSize::i64Bit, 1,
                        _VDupFromGPR(OpSize::i128Bit, OpSize::i64Bit, Constant(0x0605040304030201ULL)),
                        Constant(0x0E0D0C0B0C0B0A09ULL));

  auto Sad4PerDword = [this](Ref A16, Ref B16) -> Ref {
    // Unsigned abs diff: max(a,b) - min(a,b)
    Ref MaxAB = _VUMax(OpSize::i128Bit, OpSize::i8Bit, A16, B16);
    Ref MinAB = _VUMin(OpSize::i128Bit, OpSize::i8Bit, A16, B16);
    Ref Diff = _VSub(OpSize::i128Bit, OpSize::i8Bit, MaxAB, MinAB);
    // Widen 8->16 and pairwise add twice -> 4 x 16-bit sums in low 4 words
    Ref DLo = _VUXTL(OpSize::i128Bit, OpSize::i8Bit, Diff);
    Ref DHi = _VUXTL2(OpSize::i128Bit, OpSize::i8Bit, Diff);
    Ref P1 = _VAddP(OpSize::i128Bit, OpSize::i16Bit, DLo, DHi); // 8 x u16 sums of pairs
    return _VAddP(OpSize::i128Bit, OpSize::i16Bit, P1, P1);     // low 4 x u16 = 4-byte SADs!
  };

  for (uint8_t i = 0; i < NumLanes; ++i) {
    Ref Tmp2 = _VTBL1(OpSize::i128Bit, Src2.Lanes[i], ShufIdx);
    Ref EvenA = _VTBL1(OpSize::i128Bit, Src1.Lanes[i], EvenIdx);
    Ref OddA = _VTBL1(OpSize::i128Bit, Src1.Lanes[i], OddIdx);
    Ref EvenSums = Sad4PerDword(EvenA, Tmp2);
    Ref OddSums = Sad4PerDword(OddA, Tmp2);
    Res.Lanes[i] = _VZip(OpSize::i128Bit, OpSize::i16Bit, EvenSums, OddSums);
  }

  Res = AVX512_ApplyWriteMask(Op, Res, NumLanes, OpSize::i16Bit, KMask);
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
}

void OpDispatchBuilder::AVX512_VPABS(OpcodeArgs, OpSize ElemSize) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;
  ZMMQuad Src = AVX512_LoadZMMOperand(Op, Op->Src[0], NumLanes, ElemSize, true, KMask);
  ZMMQuad Res {};
  for (uint8_t i = 0; i < NumLanes; ++i) {
    Res.Lanes[i] = _VAbs(OpSize::i128Bit, ElemSize, Src.Lanes[i]);
  }
  Res = AVX512_ApplyWriteMask(Op, Res, NumLanes, ElemSize, KMask);
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
}

void OpDispatchBuilder::AVX512_VPLZCNT(OpcodeArgs, OpSize ElemSize) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;
  ZMMQuad Src = AVX512_LoadZMMOperand(Op, Op->Src[0], NumLanes, ElemSize, true, KMask);
  ZMMQuad Res {};
  const uint32_t Elems = ElemsPer128(ElemSize);
  for (uint8_t i = 0; i < NumLanes; ++i) {
    Ref Lane = LoadZeroVector(OpSize::i128Bit);
    for (uint32_t e = 0; e < Elems; ++e) {
      Ref V = _VExtractToGPR(OpSize::i128Bit, ElemSize, Src.Lanes[i], e);
      Ref C = _CountLeadingZeroes(ElemSize, V);
      Lane = _VInsGPR(OpSize::i128Bit, ElemSize, e, Lane, C);
    }
    Res.Lanes[i] = Lane;
  }
  Res = AVX512_ApplyWriteMask(Op, Res, NumLanes, ElemSize, KMask);
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
}

void OpDispatchBuilder::AVX512_VPCONFLICT(OpcodeArgs, OpSize ElemSize) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;
  ZMMQuad Src = AVX512_LoadZMMOperand(Op, Op->Src[0], NumLanes, ElemSize, true, KMask, true);
  const uint32_t Elems = ElemsPer128(ElemSize);
  ZMMQuad Res {};

  for (uint8_t L = 0; L < NumLanes; ++L) {
    Ref Acc = LoadZeroVector(OpSize::i128Bit);
    const uint32_t LaneEnd = (L + 1) * Elems;
    for (uint32_t j = 0; j + 1 < LaneEnd; ++j) {
      Ref BcastJ = _VDupElement(OpSize::i128Bit, ElemSize, Src.Lanes[j / Elems], j % Elems);
      Ref Eq = _VCMPEQ(OpSize::i128Bit, ElemSize, Src.Lanes[L], BcastJ);

      // Build constant vector where element k gets (1ULL << j) iff (L * Elems + k) > j
      uint64_t Lo = 0, Hi = 0;
      if (ElemSize == OpSize::i64Bit) {
        if (L * 2 + 0 > j) Lo = 1ULL << j;
        if (L * 2 + 1 > j) Hi = 1ULL << j;
      } else {
        for (uint32_t k = 0; k < 4; ++k) {
          if (L * 4 + k > j) {
            uint64_t Bit = 1ULL << j;
            if (k == 0) Lo |= Bit;
            else if (k == 1) Lo |= (Bit << 32);
            else if (k == 2) Hi |= Bit;
            else Hi |= (Bit << 32);
          }
        }
      }
      Ref BitVec = _VInsGPR(OpSize::i128Bit, OpSize::i64Bit, 1, _VDupFromGPR(OpSize::i128Bit, OpSize::i64Bit, Constant(Lo)), Constant(Hi));
      Acc = _VOr(OpSize::i128Bit, Acc, _VAnd(OpSize::i128Bit, Eq, BitVec));
    }
    Res.Lanes[L] = Acc;
  }

  Res = AVX512_ApplyWriteMask(Op, Res, NumLanes, ElemSize, KMask);
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
}

void OpDispatchBuilder::AVX512_VPTERNLOG(OpcodeArgs, OpSize ElemSize) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;
  const uint8_t Imm = static_cast<uint8_t>(Op->Src[2].Literal());

  ZMMQuad A = AVX512_LoadZMMReg(Op->Dest.Data.GPR.GPR, NumLanes);
  ZMMQuad B = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, NumLanes);
  ZMMQuad C = AVX512_LoadZMMOperand(Op, Op->Src[1], NumLanes, ElemSize, true, KMask);
  ZMMQuad Res {};

  const bool Invert = std::popcount(Imm) > 4;
  const uint8_t EffImm = Invert ? static_cast<uint8_t>(~Imm) : Imm;

  for (uint8_t i = 0; i < NumLanes; ++i) {
    if (EffImm == 0) {
      Ref Z = LoadZeroVector(OpSize::i128Bit);
      Res.Lanes[i] = Invert ? _VNot(OpSize::i128Bit, Z) : Z;
      continue;
    }
    Ref Av = A.Lanes[i], Bv = B.Lanes[i], Cv = C.Lanes[i];
    Ref nA = nullptr, nB = nullptr, nC = nullptr;
    Ref Acc = nullptr;
    for (uint8_t t = 0; t < 8; ++t) {
      if (!((EffImm >> t) & 1)) continue;
      Ref tA = (t & 4) ? Av : (nA ? nA : (nA = _VNot(OpSize::i128Bit, Av)));
      Ref tB = (t & 2) ? Bv : (nB ? nB : (nB = _VNot(OpSize::i128Bit, Bv)));
      Ref tC = (t & 1) ? Cv : (nC ? nC : (nC = _VNot(OpSize::i128Bit, Cv)));
      Ref Term = _VAnd(OpSize::i128Bit, _VAnd(OpSize::i128Bit, tA, tB), tC);
      Acc = Acc ? _VOr(OpSize::i128Bit, Acc, Term) : Term;
    }
    Res.Lanes[i] = Invert ? _VNot(OpSize::i128Bit, Acc) : Acc;
  }

  Res = AVX512_ApplyWriteMask(Op, Res, NumLanes, ElemSize, KMask);
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
}

void OpDispatchBuilder::AVX512_ShiftImm(OpcodeArgs, IROps ShiftOp, OpSize ElemSize) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;
  const uint8_t Shift = static_cast<uint8_t>(Op->Src[1].Literal());
  const uint32_t ElemBits = IR::OpSizeAsBits(ElemSize);

  ZMMQuad Src = AVX512_LoadZMMOperand(Op, Op->Src[0], NumLanes, ElemSize, true, KMask);
  ZMMQuad Res {};

  for (uint8_t i = 0; i < NumLanes; ++i) {
    if (Shift == 0) {
      Res.Lanes[i] = Src.Lanes[i];
    } else if (Shift >= ElemBits) {
      if (ShiftOp == IROps::OP_VSSHR) {
        Res.Lanes[i] = _VSShrI(OpSize::i128Bit, ElemSize, Src.Lanes[i], ElemBits - 1);
      } else {
        Res.Lanes[i] = LoadZeroVector(OpSize::i128Bit);
      }
    } else {
      if (ShiftOp == IROps::OP_VUSHL) {
        Res.Lanes[i] = _VShlI(OpSize::i128Bit, ElemSize, Src.Lanes[i], Shift);
      } else if (ShiftOp == IROps::OP_VUSHR) {
        Res.Lanes[i] = _VUShrI(OpSize::i128Bit, ElemSize, Src.Lanes[i], Shift);
      } else {
        Res.Lanes[i] = _VSShrI(OpSize::i128Bit, ElemSize, Src.Lanes[i], Shift);
      }
    }
  }

  Res = AVX512_ApplyWriteMask(Op, Res, NumLanes, ElemSize, KMask);
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
}

void OpDispatchBuilder::AVX512_ShiftCount(OpcodeArgs, IROps ShiftOp, OpSize ElemSize) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;

  ZMMQuad Src1 = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, NumLanes);
  ZMMQuad CountVec = AVX512_LoadZMMOperand(Op, Op->Src[1], 1, OpSize::i64Bit, false, nullptr);
  ZMMQuad Res {};

  for (uint8_t i = 0; i < NumLanes; ++i) {
    DeriveOp(Sh, ShiftOp, _VUShrSWide(OpSize::i128Bit, ElemSize, Src1.Lanes[i], CountVec.Lanes[0]));
    Res.Lanes[i] = Sh;
  }

  Res = AVX512_ApplyWriteMask(Op, Res, NumLanes, ElemSize, KMask);
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
}

void OpDispatchBuilder::AVX512_ShiftVar(OpcodeArgs, IROps ShiftOp, OpSize ElemSize) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;

  ZMMQuad Src1 = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, NumLanes);
  ZMMQuad Src2 = AVX512_LoadZMMOperand(Op, Op->Src[1], NumLanes, ElemSize, true, KMask);
  ZMMQuad Res {};

  for (uint8_t i = 0; i < NumLanes; ++i) {
    DeriveOp(Sh, ShiftOp, _VUShr(OpSize::i128Bit, ElemSize, Src1.Lanes[i], Src2.Lanes[i], true));
    Res.Lanes[i] = Sh;
  }

  Res = AVX512_ApplyWriteMask(Op, Res, NumLanes, ElemSize, KMask);
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
}

void OpDispatchBuilder::AVX512_RotateImm(OpcodeArgs, bool IsLeft, OpSize ElemSize) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;
  const uint32_t ElemBits = IR::OpSizeAsBits(ElemSize);
  const uint8_t Shift = static_cast<uint8_t>(Op->Src[1].Literal()) & (ElemBits - 1);

  ZMMQuad Src = AVX512_LoadZMMOperand(Op, Op->Src[0], NumLanes, ElemSize, true, KMask);
  ZMMQuad Res {};
  for (uint8_t i = 0; i < NumLanes; ++i) {
    if (Shift == 0) {
      Res.Lanes[i] = Src.Lanes[i];
    } else {
      const uint8_t LShift = IsLeft ? Shift : static_cast<uint8_t>(ElemBits - Shift);
      const uint8_t RShift = static_cast<uint8_t>(ElemBits - LShift);
      Ref L = _VShlI(OpSize::i128Bit, ElemSize, Src.Lanes[i], LShift);
      Ref R = _VUShrI(OpSize::i128Bit, ElemSize, Src.Lanes[i], RShift);
      Res.Lanes[i] = _VOr(OpSize::i128Bit, L, R);
    }
  }

  Res = AVX512_ApplyWriteMask(Op, Res, NumLanes, ElemSize, KMask);
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
}

void OpDispatchBuilder::AVX512_RotateVar(OpcodeArgs, bool IsLeft, OpSize ElemSize) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;
  const uint32_t ElemBits = IR::OpSizeAsBits(ElemSize);

  ZMMQuad Src1 = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, NumLanes);
  ZMMQuad Src2 = AVX512_LoadZMMOperand(Op, Op->Src[1], NumLanes, ElemSize, true, KMask);
  Ref MaskVec = _VDupFromGPR(OpSize::i128Bit, ElemSize, Constant(ElemBits - 1));
  Ref BitsVec = _VDupFromGPR(OpSize::i128Bit, ElemSize, Constant(ElemBits));
  ZMMQuad Res {};

  for (uint8_t i = 0; i < NumLanes; ++i) {
    Ref Amt = _VAnd(OpSize::i128Bit, Src2.Lanes[i], MaskVec);
    Ref Comp = _VAnd(OpSize::i128Bit, _VSub(OpSize::i128Bit, ElemSize, BitsVec, Amt), MaskVec);
    if (IsLeft) {
      Ref L = _VUShl(OpSize::i128Bit, ElemSize, Src1.Lanes[i], Amt, false);
      Ref R = _VUShr(OpSize::i128Bit, ElemSize, Src1.Lanes[i], Comp, false);
      Res.Lanes[i] = _VOr(OpSize::i128Bit, L, R);
    } else {
      Ref R = _VUShr(OpSize::i128Bit, ElemSize, Src1.Lanes[i], Amt, false);
      Ref L = _VUShl(OpSize::i128Bit, ElemSize, Src1.Lanes[i], Comp, false);
      Res.Lanes[i] = _VOr(OpSize::i128Bit, L, R);
    }
  }

  Res = AVX512_ApplyWriteMask(Op, Res, NumLanes, ElemSize, KMask);
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
}

void OpDispatchBuilder::AVX512_ByteShift(OpcodeArgs, bool IsLeft) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  const uint8_t Shift = static_cast<uint8_t>(Op->Src[1].Literal());
  ZMMQuad Src = AVX512_LoadZMMOperand(Op, Op->Src[0], NumLanes, OpSize::i8Bit, false, nullptr);
  Ref Zero = LoadZeroVector(OpSize::i128Bit);
  ZMMQuad Res {};

  for (uint8_t i = 0; i < NumLanes; ++i) {
    if (Shift >= 16) {
      Res.Lanes[i] = Zero;
    } else if (Shift == 0) {
      Res.Lanes[i] = Src.Lanes[i];
    } else if (IsLeft) {
      Res.Lanes[i] = _VExtr(OpSize::i128Bit, OpSize::i8Bit, Src.Lanes[i], Zero, 16 - Shift);
    } else {
      Res.Lanes[i] = _VExtr(OpSize::i128Bit, OpSize::i8Bit, Zero, Src.Lanes[i], Shift);
    }
  }
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
}

void OpDispatchBuilder::AVX512_IntCmp(OpcodeArgs, OpSize ElemSize, bool IsUnsigned, int8_t FixedPred) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  const uint8_t Pred = FixedPred >= 0 ? static_cast<uint8_t>(FixedPred) : (static_cast<uint8_t>(Op->Src[2].Literal()) & 0x7);
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;

  ZMMQuad Src1 = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, NumLanes);
  ZMMQuad Src2 = AVX512_LoadZMMOperand(Op, Op->Src[1], NumLanes, ElemSize, true, KMask);

  Ref SignBit = nullptr;
  if (IsUnsigned && Pred != 0 && Pred != 4 && Pred != 3 && Pred != 7) {
    SignBit = _VDupFromGPR(OpSize::i128Bit, ElemSize, Constant(1ULL << (IR::OpSizeAsBits(ElemSize) - 1)));
  }

  const uint32_t Elems = ElemsPer128(ElemSize);
  Ref ResultMask = Constant(0);
  for (uint8_t i = 0; i < NumLanes; ++i) {
    Ref A = Src1.Lanes[i];
    Ref B = Src2.Lanes[i];
    Ref Cmp;
    switch (Pred) {
    case 0: Cmp = _VCMPEQ(OpSize::i128Bit, ElemSize, A, B); break; // EQ
    case 1: { // LT: B > A
      Ref SA = SignBit ? _VXor(OpSize::i128Bit, A, SignBit) : A;
      Ref SB = SignBit ? _VXor(OpSize::i128Bit, B, SignBit) : B;
      Cmp = _VCMPGT(OpSize::i128Bit, ElemSize, SB, SA);
      break;
    }
    case 2: { // LE: !(A > B)
      Ref SA = SignBit ? _VXor(OpSize::i128Bit, A, SignBit) : A;
      Ref SB = SignBit ? _VXor(OpSize::i128Bit, B, SignBit) : B;
      Cmp = _VNot(OpSize::i128Bit, _VCMPGT(OpSize::i128Bit, ElemSize, SA, SB));
      break;
    }
    case 3: Cmp = LoadZeroVector(OpSize::i128Bit); break; // FALSE
    case 4: Cmp = _VNot(OpSize::i128Bit, _VCMPEQ(OpSize::i128Bit, ElemSize, A, B)); break; // NEQ
    case 5: { // NLT (GE): !(B > A)
      Ref SA = SignBit ? _VXor(OpSize::i128Bit, A, SignBit) : A;
      Ref SB = SignBit ? _VXor(OpSize::i128Bit, B, SignBit) : B;
      Cmp = _VNot(OpSize::i128Bit, _VCMPGT(OpSize::i128Bit, ElemSize, SB, SA));
      break;
    }
    case 6: { // NLE (GT): A > B
      Ref SA = SignBit ? _VXor(OpSize::i128Bit, A, SignBit) : A;
      Ref SB = SignBit ? _VXor(OpSize::i128Bit, B, SignBit) : B;
      Cmp = _VCMPGT(OpSize::i128Bit, ElemSize, SA, SB);
      break;
    }
    case 7: Cmp = _VNot(OpSize::i128Bit, LoadZeroVector(OpSize::i128Bit)); break; // TRUE
    default: FEX_UNREACHABLE;
    }
    Ref Bits = AVX512_ExtractLaneCmpBits(Cmp, ElemSize);
    if (i > 0) {
      Bits = _Lshl(OpSize::i64Bit, Bits, Constant(i * Elems));
    }
    ResultMask = _Or(OpSize::i64Bit, ResultMask, Bits);
  }

  if (KMask) {
    ResultMask = _And(OpSize::i64Bit, ResultMask, KMask);
  }
  AVX512_StoreKReg(Op->Dest.Data.GPR.GPR, ResultMask);
}

void OpDispatchBuilder::AVX512_IntTest(OpcodeArgs, OpSize ElemSize, bool IsNand) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;
  ZMMQuad Src1 = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, NumLanes);
  ZMMQuad Src2 = AVX512_LoadZMMOperand(Op, Op->Src[1], NumLanes, ElemSize, true, KMask);
  const uint32_t Elems = ElemsPer128(ElemSize);
  Ref ResultMask = Constant(0);

  for (uint8_t i = 0; i < NumLanes; ++i) {
    Ref AndVal = _VAnd(OpSize::i128Bit, Src1.Lanes[i], Src2.Lanes[i]);
    Ref IsZero = _VCMPEQZ(OpSize::i128Bit, ElemSize, AndVal);
    Ref Cmp = IsNand ? IsZero : _VNot(OpSize::i128Bit, IsZero);
    Ref Bits = AVX512_ExtractLaneCmpBits(Cmp, ElemSize);
    if (i > 0) {
      Bits = _Lshl(OpSize::i64Bit, Bits, Constant(i * Elems));
    }
    ResultMask = _Or(OpSize::i64Bit, ResultMask, Bits);
  }

  if (KMask) {
    ResultMask = _And(OpSize::i64Bit, ResultMask, KMask);
  }
  AVX512_StoreKReg(Op->Dest.Data.GPR.GPR, ResultMask);
}

void OpDispatchBuilder::AVX512_VPMOVVec2Mask(OpcodeArgs, OpSize ElemSize) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  ZMMQuad Src = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, NumLanes);
  const uint32_t Elems = ElemsPer128(ElemSize);
  Ref ResultMask = Constant(0);
  for (uint8_t i = 0; i < NumLanes; ++i) {
    Ref Bits = AVX512_ExtractLaneCmpBits(Src.Lanes[i], ElemSize);
    if (i > 0) {
      Bits = _Lshl(OpSize::i64Bit, Bits, Constant(i * Elems));
    }
    ResultMask = _Or(OpSize::i64Bit, ResultMask, Bits);
  }
  AVX512_StoreKReg(Op->Dest.Data.GPR.GPR, ResultMask);
}

void OpDispatchBuilder::AVX512_VPMOVMask2Vec(OpcodeArgs, OpSize ElemSize) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  Ref KVal = AVX512_LoadKReg(Op->Src[0].Data.GPR.GPR);
  ZMMQuad Res {};
  for (uint8_t i = 0; i < NumLanes; ++i) {
    Res.Lanes[i] = AVX512_ExpandLaneMask(KVal, i, ElemSize);
  }
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
}

void OpDispatchBuilder::AVX512_VPBROADCASTMask(OpcodeArgs, OpSize ElemSize) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  Ref KVal = AVX512_LoadKReg(Op->Src[0].Data.GPR.GPR);
  // VPBROADCASTMB2Q: zero-extend low 8 bits of k to 64-bit element
  // VPBROADCASTMW2D: zero-extend low 16 bits of k to 32-bit element
  const uint8_t Bits = (ElemSize == OpSize::i64Bit) ? 8 : 16;
  Ref Val = _Bfe(OpSize::i64Bit, Bits, 0, KVal);
  Ref Dup = _VDupFromGPR(OpSize::i128Bit, ElemSize, Val);
  ZMMQuad Res {};
  for (uint8_t i = 0; i < NumLanes; ++i) {
    Res.Lanes[i] = Dup;
  }
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
}

// ============================================================================
// E. EVEX Extend, Truncate, Pack, Unpack, Shuffle, Permute, Blend,
//    Expand, Compress, Gather, Scatter
// ============================================================================

void OpDispatchBuilder::AVX512_VPMOVExtend(OpcodeArgs, OpSize SrcElemSize, OpSize DstElemSize, bool Signed) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;

  const uint32_t DstElemBytes = IR::OpSizeToSize(DstElemSize);
  const uint32_t SrcElemBytes = IR::OpSizeToSize(SrcElemSize);
  const uint32_t TotalElems = (NumLanes * 16U) / DstElemBytes;
  const uint8_t SrcBytes = static_cast<uint8_t>(TotalElems * SrcElemBytes);
  const uint8_t SrcLanes = std::max<uint8_t>(1, SrcBytes / 16);

  ZMMQuad Src {};
  if (Op->Src[0].IsGPR()) {
    Src = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, SrcLanes);
  } else {
    Src = AVX512_LoadZMMMem(Op, Op->Src[0], SrcLanes, SrcBytes, SrcElemSize, true, KMask);
  }

  auto Widen2x = [this, Signed](OpSize CurSize, const ZMMQuad& In, uint8_t InCount, uint8_t OutCount) -> ZMMQuad {
    ZMMQuad Out {};
    for (uint8_t o = 0; o < OutCount; ++o) {
      Ref InLane = In.Lanes[o / 2];
      bool HighHalf = (o & 1) != 0;
      if (Signed) {
        Out.Lanes[o] = HighHalf ? _VSXTL2(OpSize::i128Bit, CurSize, InLane) : _VSXTL(OpSize::i128Bit, CurSize, InLane);
      } else {
        Out.Lanes[o] = HighHalf ? _VUXTL2(OpSize::i128Bit, CurSize, InLane) : _VUXTL(OpSize::i128Bit, CurSize, InLane);
      }
    }
    return Out;
  };

  ZMMQuad Cur = Src;
  OpSize CurElem = SrcElemSize;
  uint8_t CurBytes = SrcBytes;
  while (CurElem < DstElemSize) {
    uint8_t InLanes = std::max<uint8_t>(1, (CurBytes + 15) / 16);
    CurBytes *= 2;
    uint8_t OutLanes = std::max<uint8_t>(1, (CurBytes + 15) / 16);
    Cur = Widen2x(CurElem, Cur, InLanes, OutLanes);
    CurElem = IR::SizeToOpSize(IR::OpSizeToSize(CurElem) * 2);
  }

  ZMMQuad Res = AVX512_ApplyWriteMask(Op, Cur, NumLanes, DstElemSize, KMask);
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
}

void OpDispatchBuilder::AVX512_VPMOVTrunc(OpcodeArgs, OpSize SrcElemSize, OpSize DstElemSize, uint8_t SatMode) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;

  const uint32_t SrcElemBytes = IR::OpSizeToSize(SrcElemSize);
  const uint32_t DstElemBytes = IR::OpSizeToSize(DstElemSize);
  const uint32_t TotalElems = (NumLanes * 16U) / SrcElemBytes;
  const uint8_t DstBytes = static_cast<uint8_t>(TotalElems * DstElemBytes);
  const uint8_t DstLanes = std::max<uint8_t>(1, DstBytes / 16);

  ZMMQuad Src = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, NumLanes);

  auto Narrow2x = [this, SatMode](OpSize CurSrcElem, const ZMMQuad& In, uint8_t InLanes) -> ZMMQuad {
    const OpSize NextElem = IR::SizeToOpSize(IR::OpSizeToSize(CurSrcElem) / 2);
    Ref Zero = LoadZeroVector(OpSize::i128Bit);
    ZMMQuad Out {};
    const uint8_t OutLanes = std::max<uint8_t>(1, (InLanes + 1) / 2);
    for (uint8_t o = 0; o < OutLanes; ++o) {
      Ref Lo = In.Lanes[o * 2];
      Ref Hi = (o * 2 + 1 < InLanes) ? In.Lanes[o * 2 + 1] : Zero;
      if (SatMode == 0) {
        Out.Lanes[o] = _VUnZip(OpSize::i128Bit, NextElem, Lo, Hi);
      } else if (SatMode == 1) {
        Out.Lanes[o] = _VSQXTNPair(OpSize::i128Bit, CurSrcElem, Lo, Hi);
      } else {
        Out.Lanes[o] = _VUQXTNPair(OpSize::i128Bit, CurSrcElem, Lo, Hi);
      }
    }
    return Out;
  };

  ZMMQuad Cur = Src;
  OpSize CurElem = SrcElemSize;
  uint8_t CurBytes = NumLanes * 16U;
  while (CurElem > DstElemSize) {
    uint8_t InLanes = std::max<uint8_t>(1, (CurBytes + 15) / 16);
    Cur = Narrow2x(CurElem, Cur, InLanes);
    CurElem = IR::SizeToOpSize(IR::OpSizeToSize(CurElem) / 2);
    CurBytes /= 2;
  }

  if (!Op->Dest.IsGPR()) {
    AVX512_StoreZMMMem(Op, Op->Dest, Cur, DstLanes, DstBytes, DstElemSize, KMask);
    return;
  }

  // Register destination: mask active elements [0..TotalElems-1], ALWAYS zero bits >= DstBytes!
  ZMMQuad Res {};
  if (DstBytes < 16) {
    // Only low DstBytes of lane 0 are written/merged; bytes [DstBytes..15] are always 0!
    Ref ValidMask = AVX512_ExpandLaneMask(Constant(MakeLowBitsMask(TotalElems)), 0, DstElemSize);
    Ref Lane0 = _VAnd(OpSize::i128Bit, Cur.Lanes[0], ValidMask);
    if (KMask) {
      Ref OldLane0 = Op->EVEX.z ? LoadZeroVector(OpSize::i128Bit) : AVX512_LoadZMMReg(Op->Dest.Data.GPR.GPR, 1).Lanes[0];
      Lane0 = AVX512_MaskLane(Lane0, OldLane0, KMask, 0, DstElemSize, Op->EVEX.z != 0);
      Lane0 = _VAnd(OpSize::i128Bit, Lane0, ValidMask);
    }
    Res.Lanes[0] = Lane0;
    AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, 1);
  } else {
    Res = AVX512_ApplyWriteMask(Op, Cur, DstLanes, DstElemSize, KMask);
    AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, DstLanes);
  }
}

void OpDispatchBuilder::AVX512_VPACK(OpcodeArgs, OpSize SrcElemSize, bool Signed) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  const OpSize DstElemSize = IR::SizeToOpSize(IR::OpSizeToSize(SrcElemSize) / 2);
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;

  ZMMQuad Src1 = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, NumLanes);
  // Full Mem cross-element pack: load full Src2 unless all destination mask bits are zero
  ZMMQuad Src2 = AVX512_LoadZMMOperand(Op, Op->Src[1], NumLanes, DstElemSize, true, KMask, true);
  ZMMQuad Res {};
  for (uint8_t i = 0; i < NumLanes; ++i) {
    Res.Lanes[i] = Signed ? _VSQXTNPair(OpSize::i128Bit, SrcElemSize, Src1.Lanes[i], Src2.Lanes[i])
                          : _VSQXTUNPair(OpSize::i128Bit, SrcElemSize, Src1.Lanes[i], Src2.Lanes[i]);
  }
  Res = AVX512_ApplyWriteMask(Op, Res, NumLanes, DstElemSize, KMask);
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
}

void OpDispatchBuilder::AVX512_VPUNPCK(OpcodeArgs, OpSize ElemSize, bool IsHigh) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;
  ZMMQuad Src1 = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, NumLanes);
  ZMMQuad Src2 = AVX512_LoadZMMOperand(Op, Op->Src[1], NumLanes, ElemSize, true, KMask, true);
  ZMMQuad Res {};
  for (uint8_t i = 0; i < NumLanes; ++i) {
    Res.Lanes[i] = IsHigh ? _VZip2(OpSize::i128Bit, ElemSize, Src1.Lanes[i], Src2.Lanes[i])
                          : _VZip(OpSize::i128Bit, ElemSize, Src1.Lanes[i], Src2.Lanes[i]);
  }
  Res = AVX512_ApplyWriteMask(Op, Res, NumLanes, ElemSize, KMask);
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
}

void OpDispatchBuilder::AVX512_VPSHUFB(OpcodeArgs) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;
  ZMMQuad Src1 = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, NumLanes);
  ZMMQuad Src2 = AVX512_LoadZMMOperand(Op, Op->Src[1], NumLanes, OpSize::i8Bit, true, KMask);
  Ref MaskVec = GeneratePSHUFBMask(OpSize::i128Bit);
  ZMMQuad Res {};
  for (uint8_t i = 0; i < NumLanes; ++i) {
    Res.Lanes[i] = PSHUFBOpImpl(OpSize::i128Bit, Src1.Lanes[i], Src2.Lanes[i], MaskVec);
  }
  Res = AVX512_ApplyWriteMask(Op, Res, NumLanes, OpSize::i8Bit, KMask);
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
}

void OpDispatchBuilder::AVX512_VPSHUFW(OpcodeArgs, bool IsHigh) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;
  const uint8_t Shuf = static_cast<uint8_t>(Op->Src[1].Literal());
  ZMMQuad Src = AVX512_LoadZMMOperand(Op, Op->Src[0], NumLanes, OpSize::i16Bit, true, KMask, true);
  ZMMQuad Res {};

  uint64_t IdxLo = 0, IdxHi = 0;
  for (uint32_t w = 0; w < 8; ++w) {
    uint32_t src_w;
    if (IsHigh) {
      src_w = (w < 4) ? w : (4 + ((Shuf >> ((w - 4) * 2)) & 3U));
    } else {
      src_w = (w < 4) ? ((Shuf >> (w * 2)) & 3U) : w;
    }
    uint64_t b0 = src_w * 2;
    uint64_t b1 = src_w * 2 + 1;
    if (w < 4) {
      IdxLo |= (b0 << (w * 16)) | (b1 << (w * 16 + 8));
    } else {
      IdxHi |= (b0 << ((w - 4) * 16)) | (b1 << ((w - 4) * 16 + 8));
    }
  }
  Ref IdxVec = _VInsGPR(OpSize::i128Bit, OpSize::i64Bit, 1, _VDupFromGPR(OpSize::i128Bit, OpSize::i64Bit, Constant(IdxLo)), Constant(IdxHi));

  for (uint8_t i = 0; i < NumLanes; ++i) {
    Res.Lanes[i] = _VTBL1(OpSize::i128Bit, Src.Lanes[i], IdxVec);
  }
  Res = AVX512_ApplyWriteMask(Op, Res, NumLanes, OpSize::i16Bit, KMask);
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
}

void OpDispatchBuilder::AVX512_VPERMILImm(OpcodeArgs, OpSize ElemSize) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;
  const uint8_t Shuf = static_cast<uint8_t>(Op->Src[1].Literal());
  ZMMQuad Src = AVX512_LoadZMMOperand(Op, Op->Src[0], NumLanes, ElemSize, true, KMask, true);
  ZMMQuad Res {};

  if (ElemSize == OpSize::i32Bit) {
    uint64_t IdxLo = 0, IdxHi = 0;
    for (uint32_t d = 0; d < 4; ++d) {
      uint32_t base = ((Shuf >> (d * 2)) & 3U) * 4U;
      for (uint32_t b = 0; b < 4; ++b) {
        uint32_t pos = d * 4 + b;
        uint64_t v = base + b;
        if (pos < 8) IdxLo |= (v << (pos * 8));
        else IdxHi |= (v << ((pos - 8) * 8));
      }
    }
    Ref IdxVec = _VInsGPR(OpSize::i128Bit, OpSize::i64Bit, 1, _VDupFromGPR(OpSize::i128Bit, OpSize::i64Bit, Constant(IdxLo)), Constant(IdxHi));
    for (uint8_t i = 0; i < NumLanes; ++i) {
      Res.Lanes[i] = _VTBL1(OpSize::i128Bit, Src.Lanes[i], IdxVec);
    }
  } else {
    // VPERMILPD imm8: per 128-bit lane i, bit (2*i) selects elem 0, bit (2*i+1) selects elem 1
    for (uint8_t i = 0; i < NumLanes; ++i) {
      const uint8_t s0 = (Shuf >> (i * 2)) & 1;
      const uint8_t s1 = (Shuf >> (i * 2 + 1)) & 1;
      Ref E0 = _VDupElement(OpSize::i128Bit, OpSize::i64Bit, Src.Lanes[i], s0);
      Res.Lanes[i] = _VInsElement(OpSize::i128Bit, OpSize::i64Bit, 1, s1, E0, Src.Lanes[i]);
    }
  }

  Res = AVX512_ApplyWriteMask(Op, Res, NumLanes, ElemSize, KMask);
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
}

void OpDispatchBuilder::AVX512_VPERMILReg(OpcodeArgs, OpSize ElemSize) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;
  ZMMQuad Src1 = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, NumLanes);
  ZMMQuad Src2 = AVX512_LoadZMMOperand(Op, Op->Src[1], NumLanes, ElemSize, true, KMask);
  ZMMQuad Res {};
  for (uint8_t i = 0; i < NumLanes; ++i) {
    Res.Lanes[i] = VPERMILRegOpImpl(OpSize::i128Bit, ElemSize, Src1.Lanes[i], Src2.Lanes[i]);
  }
  Res = AVX512_ApplyWriteMask(Op, Res, NumLanes, ElemSize, KMask);
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
}

void OpDispatchBuilder::AVX512_VSHUF(OpcodeArgs, OpSize ElemSize) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;
  const uint8_t Shuf = static_cast<uint8_t>(Op->Src[2].Literal());

  ZMMQuad Src1 = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, NumLanes);
  ZMMQuad Src2 = AVX512_LoadZMMOperand(Op, Op->Src[1], NumLanes, ElemSize, true, KMask, true);
  ZMMQuad Res {};
  for (uint8_t i = 0; i < NumLanes; ++i) {
    const uint8_t LaneShuf = (ElemSize == OpSize::i64Bit) ? ((Shuf >> (i * 2)) & 0x3) : Shuf;
    Res.Lanes[i] = SHUFOpImpl(OpSize::i128Bit, ElemSize, Src1.Lanes[i], Src2.Lanes[i], LaneShuf);
  }
  Res = AVX512_ApplyWriteMask(Op, Res, NumLanes, ElemSize, KMask);
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
}

void OpDispatchBuilder::AVX512_VSHUF128(OpcodeArgs, OpSize ElemSize) {
  // VSHUFF32X4 / VSHUFF64X2 / VSHUFI32X4 / VSHUFI64X2 (VL=256 or 512)
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;
  const uint8_t Imm = static_cast<uint8_t>(Op->Src[2].Literal());

  ZMMQuad Src1 = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, NumLanes);
  ZMMQuad Src2 = AVX512_LoadZMMOperand(Op, Op->Src[1], NumLanes, ElemSize, true, KMask, true);
  ZMMQuad Res {};

  if (NumLanes == 2) {
    // 256-bit: lane 0 from Src1[imm[0]], lane 1 from Src2[imm[1]]
    Res.Lanes[0] = Src1.Lanes[Imm & 1];
    Res.Lanes[1] = Src2.Lanes[(Imm >> 1) & 1];
  } else {
    // 512-bit: lanes 0,1 from Src1, lanes 2,3 from Src2
    Res.Lanes[0] = Src1.Lanes[(Imm >> 0) & 3];
    Res.Lanes[1] = Src1.Lanes[(Imm >> 2) & 3];
    Res.Lanes[2] = Src2.Lanes[(Imm >> 4) & 3];
    Res.Lanes[3] = Src2.Lanes[(Imm >> 6) & 3];
  }

  Res = AVX512_ApplyWriteMask(Op, Res, NumLanes, ElemSize, KMask);
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
}

void OpDispatchBuilder::AVX512_VPALIGNR(OpcodeArgs) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;
  const uint8_t Shift = static_cast<uint8_t>(Op->Src[2].Literal());

  ZMMQuad Src1 = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, NumLanes);
  ZMMQuad Src2 = AVX512_LoadZMMOperand(Op, Op->Src[1], NumLanes, OpSize::i8Bit, true, KMask, true);
  Ref Zero = LoadZeroVector(OpSize::i128Bit);
  ZMMQuad Res {};

  for (uint8_t i = 0; i < NumLanes; ++i) {
    if (Shift >= 32) {
      Res.Lanes[i] = Zero;
    } else if (Shift >= 16) {
      Res.Lanes[i] = _VExtr(OpSize::i128Bit, OpSize::i8Bit, Zero, Src1.Lanes[i], Shift - 16);
    } else if (Shift == 0) {
      Res.Lanes[i] = Src2.Lanes[i];
    } else {
      Res.Lanes[i] = _VExtr(OpSize::i128Bit, OpSize::i8Bit, Src1.Lanes[i], Src2.Lanes[i], Shift);
    }
  }

  Res = AVX512_ApplyWriteMask(Op, Res, NumLanes, OpSize::i8Bit, KMask);
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
}

void OpDispatchBuilder::AVX512_VALIGN(OpcodeArgs, OpSize ElemSize) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;
  const uint32_t ElemsPerLane = ElemsPer128(ElemSize);
  const uint32_t TotalElems = NumLanes * ElemsPerLane;
  const uint32_t Shift = static_cast<uint32_t>(Op->Src[2].Literal()) & (TotalElems - 1);

  ZMMQuad Src1 = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, NumLanes);
  ZMMQuad Src2 = AVX512_LoadZMMOperand(Op, Op->Src[1], NumLanes, ElemSize, true, KMask, true);

  // Concatenated 2*NumLanes lanes: [Src2.Lanes[0..NumLanes-1], Src1.Lanes[0..NumLanes-1]]
  Ref Concat[8];
  for (uint8_t i = 0; i < NumLanes; ++i) {
    Concat[i] = Src2.Lanes[i];
    Concat[NumLanes + i] = Src1.Lanes[i];
  }

  const uint32_t LaneOff = Shift / ElemsPerLane;
  const uint8_t SubOff = static_cast<uint8_t>(Shift % ElemsPerLane);
  ZMMQuad Res {};
  for (uint8_t i = 0; i < NumLanes; ++i) {
    if (SubOff == 0) {
      Res.Lanes[i] = Concat[i + LaneOff];
    } else {
      Res.Lanes[i] = _VExtr(OpSize::i128Bit, ElemSize, Concat[i + LaneOff + 1], Concat[i + LaneOff], SubOff);
    }
  }

  Res = AVX512_ApplyWriteMask(Op, Res, NumLanes, ElemSize, KMask);
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
}

void OpDispatchBuilder::AVX512_VPERM64Imm(OpcodeArgs) {
  // VPERMQ / VPERMPD imm8: permutes each 256-bit lane independently!
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;
  const uint8_t Imm = static_cast<uint8_t>(Op->Src[1].Literal());

  ZMMQuad Src = AVX512_LoadZMMOperand(Op, Op->Src[0], NumLanes, OpSize::i64Bit, true, KMask, true);
  ZMMQuad Res {};

  for (uint8_t block = 0; block < NumLanes; block += 2) {
    Ref L0 = Src.Lanes[block];
    Ref L1 = Src.Lanes[block + 1];
    auto GetQ = [&](uint8_t idx) -> std::pair<Ref, uint8_t> { return {(idx & 2) ? L1 : L0, static_cast<uint8_t>(idx & 1)}; };
    auto [r0, i0] = GetQ((Imm >> 0) & 3);
    auto [r1, i1] = GetQ((Imm >> 2) & 3);
    auto [r2, i2] = GetQ((Imm >> 4) & 3);
    auto [r3, i3] = GetQ((Imm >> 6) & 3);
    Res.Lanes[block] = _VInsElement(OpSize::i128Bit, OpSize::i64Bit, 1, i1, _VDupElement(OpSize::i128Bit, OpSize::i64Bit, r0, i0), r1);
    Res.Lanes[block + 1] = _VInsElement(OpSize::i128Bit, OpSize::i64Bit, 1, i3, _VDupElement(OpSize::i128Bit, OpSize::i64Bit, r2, i2), r3);
  }

  Res = AVX512_ApplyWriteMask(Op, Res, NumLanes, OpSize::i64Bit, KMask);
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
}

namespace {
// Helper: expand an element index vector (128-bit) into byte indices for VTBL2 lookup
static Ref BuildPermByteIndices(OpDispatchBuilder* Self, Ref IdxLane, OpSize ElemSize, uint32_t IdxMask) {
  Ref MaskVec = Self->_VDupFromGPR(OpSize::i128Bit, ElemSize, Self->Constant(IdxMask));
  Ref Masked = Self->_VAnd(OpSize::i128Bit, IdxLane, MaskVec);

  if (ElemSize == OpSize::i16Bit) {
    // Each u16 index i -> bytes [2*i, 2*i+1]
    Ref Sh = Self->_VShlI(OpSize::i128Bit, OpSize::i16Bit, Masked, 1);
    Ref LoBytes = Self->_VZip(OpSize::i128Bit, OpSize::i8Bit, Sh, Sh);
    // Low byte of each u16 is at even positions in Sh -> pack via VTBL1 [0,0,2,2,4,4,6,6,8,8,10,10,12,12,14,14]
    Ref DupIdx = Self->_VInsGPR(OpSize::i128Bit, OpSize::i64Bit, 1,
                                Self->_VDupFromGPR(OpSize::i128Bit, OpSize::i64Bit, Self->Constant(0x0606040402020000ULL)),
                                Self->Constant(0x0E0E0C0C0A0A0808ULL));
    Ref Rep = Self->_VTBL1(OpSize::i128Bit, Sh, DupIdx);
    Ref AddOff = Self->_VDupFromGPR(OpSize::i128Bit, OpSize::i16Bit, Self->Constant(0x0100));
    (void)LoBytes;
    return Self->_VAdd(OpSize::i128Bit, OpSize::i8Bit, Rep, AddOff);
  } else if (ElemSize == OpSize::i32Bit) {
    // Each u32 index i -> bytes [4*i, 4*i+1, 4*i+2, 4*i+3]
    Ref Sh = Self->_VShlI(OpSize::i128Bit, OpSize::i32Bit, Masked, 2);
    Ref DupIdx = Self->_VInsGPR(OpSize::i128Bit, OpSize::i64Bit, 1,
                                Self->_VDupFromGPR(OpSize::i128Bit, OpSize::i64Bit, Self->Constant(0x0404040400000000ULL)),
                                Self->Constant(0x0C0C0C0C08080808ULL));
    Ref Rep = Self->_VTBL1(OpSize::i128Bit, Sh, DupIdx);
    Ref AddOff = Self->_VDupFromGPR(OpSize::i128Bit, OpSize::i32Bit, Self->Constant(0x03020100));
    return Self->_VAdd(OpSize::i128Bit, OpSize::i8Bit, Rep, AddOff);
  } else {
    // Each u64 index i -> bytes [8*i .. 8*i+7]
    Ref Sh = Self->_VShlI(OpSize::i128Bit, OpSize::i64Bit, Masked, 3);
    Ref DupIdx = Self->_VInsGPR(OpSize::i128Bit, OpSize::i64Bit, 1,
                                Self->_VDupFromGPR(OpSize::i128Bit, OpSize::i64Bit, Self->Constant(0x0000000000000000ULL)),
                                Self->Constant(0x0808080808080808ULL));
    Ref Rep = Self->_VTBL1(OpSize::i128Bit, Sh, DupIdx);
    Ref AddOff = Self->_VDupFromGPR(OpSize::i128Bit, OpSize::i64Bit, Self->Constant(0x0706050403020100ULL));
    return Self->_VAdd(OpSize::i128Bit, OpSize::i8Bit, Rep, AddOff);
  }
}
} // namespace

void OpDispatchBuilder::AVX512_VPERMReg(OpcodeArgs, OpSize ElemSize) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;
  const uint32_t TotalElems = (NumLanes * 16U) / IR::OpSizeToSize(ElemSize);

  ZMMQuad Idx = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, NumLanes);
  ZMMQuad Tbl = AVX512_LoadZMMOperand(Op, Op->Src[1], NumLanes, ElemSize, true, KMask, true);

  Ref Sub32 = _VDupFromGPR(OpSize::i128Bit, OpSize::i8Bit, Constant(32));
  ZMMQuad Res {};

  for (uint8_t i = 0; i < NumLanes; ++i) {
    Ref ByteIdx = BuildPermByteIndices(this, Idx.Lanes[i], ElemSize, TotalElems - 1);
    if (NumLanes == 1) {
      Res.Lanes[i] = _VTBL1(OpSize::i128Bit, Tbl.Lanes[0], ByteIdx);
    } else if (NumLanes == 2) {
      Res.Lanes[i] = _VTBL2(OpSize::i128Bit, Tbl.Lanes[0], Tbl.Lanes[1], ByteIdx);
    } else {
      Ref Lo = _VTBL2(OpSize::i128Bit, Tbl.Lanes[0], Tbl.Lanes[1], ByteIdx);
      Ref Hi = _VTBL2(OpSize::i128Bit, Tbl.Lanes[2], Tbl.Lanes[3], _VSub(OpSize::i128Bit, OpSize::i8Bit, ByteIdx, Sub32));
      Res.Lanes[i] = _VOr(OpSize::i128Bit, Lo, Hi);
    }
  }

  Res = AVX512_ApplyWriteMask(Op, Res, NumLanes, ElemSize, KMask);
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
}

void OpDispatchBuilder::AVX512_VPERM2(OpcodeArgs, OpSize ElemSize, bool IsI2) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;
  const uint32_t TotalElems = (NumLanes * 16U) / IR::OpSizeToSize(ElemSize);

  // VPERMT2 (IsI2=false): Dest = Table0, Src[0] = Indices, Src[1] = Table1
  // VPERMI2 (IsI2=true):  Dest = Indices, Src[0] = Table0, Src[1] = Table1
  ZMMQuad DestOld = AVX512_LoadZMMReg(Op->Dest.Data.GPR.GPR, NumLanes);
  ZMMQuad Src0 = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, NumLanes);
  ZMMQuad Tbl1 = AVX512_LoadZMMOperand(Op, Op->Src[1], NumLanes, ElemSize, true, KMask, true);

  const ZMMQuad& Tbl0 = IsI2 ? Src0 : DestOld;
  const ZMMQuad& Idx = IsI2 ? DestOld : Src0;

  // Build flat table of 2*NumLanes 128-bit lanes
  Ref FlatTbl[8];
  for (uint8_t i = 0; i < NumLanes; ++i) {
    FlatTbl[i] = Tbl0.Lanes[i];
    FlatTbl[NumLanes + i] = Tbl1.Lanes[i];
  }

  Ref Step32 = _VDupFromGPR(OpSize::i128Bit, OpSize::i8Bit, Constant(32));
  ZMMQuad Res {};
  const uint8_t NumPairs = NumLanes; // 2*NumLanes lanes = NumLanes pairs of 2 lanes (32 bytes each)

  for (uint8_t i = 0; i < NumLanes; ++i) {
    Ref ByteIdx = BuildPermByteIndices(this, Idx.Lanes[i], ElemSize, 2 * TotalElems - 1);
    Ref CurIdx = ByteIdx;
    Ref Acc = _VTBL2(OpSize::i128Bit, FlatTbl[0], FlatTbl[1], CurIdx);
    for (uint8_t p = 1; p < NumPairs; ++p) {
      CurIdx = _VSub(OpSize::i128Bit, OpSize::i8Bit, CurIdx, Step32);
      Ref Part = _VTBL2(OpSize::i128Bit, FlatTbl[p * 2], FlatTbl[p * 2 + 1], CurIdx);
      Acc = _VOr(OpSize::i128Bit, Acc, Part);
    }
    Res.Lanes[i] = Acc;
  }

  Res = AVX512_ApplyWriteMask(Op, Res, NumLanes, ElemSize, KMask);
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
}

void OpDispatchBuilder::AVX512_VPBLENDM(OpcodeArgs, OpSize ElemSize) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;
  ZMMQuad Src1 = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, NumLanes);
  ZMMQuad Src2 = AVX512_LoadZMMOperand(Op, Op->Src[1], NumLanes, ElemSize, true, KMask);

  // Per Intel SDM:
  // If k[i]==1 -> select Src2[i]
  // If k[i]==0 -> if z: 0, else: Src1[i]! (Note: when aaa==0, k0 is all-1s -> selects Src2? Wait: Intel SDM says:
  // for VPBLENDM/VBLENDM with k0 (no mask): ALL bits of k0 are 1, EXCEPT Intel SDM explicitly says:
  // "If k1[i] == 1: DEST[i] = SRC2[i]; Else: If z: DEST[i] = 0; Else: DEST[i] = SRC1[i]"
  // Wait: if aaa == 0, k0 evaluates to all-1s, so DEST = SRC2! Wait: check Intel SDM!
  // Intel SDM VPBLENDMD: "DEST := SRC1; IF k1[i] THEN DEST[i] := SRC2[i]" - with k0, k0 is all-1s -> DEST := SRC2!
  // Wait - let's double check! YES! For k0 (aaa==0), k0[i]==1 for all i, so VPBLENDM returns SRC2!)
  ZMMQuad Res {};
  if (!KMask) {
    Res = Src2;
  } else {
    const bool Zeroing = Op->EVEX.z != 0;
    for (uint8_t i = 0; i < NumLanes; ++i) {
      Res.Lanes[i] = AVX512_MaskLane(Src2.Lanes[i], Src1.Lanes[i], KMask, i, ElemSize, Zeroing);
    }
  }
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
}

void OpDispatchBuilder::AVX512_VEXPAND(OpcodeArgs, OpSize ElemSize) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;
  const uint32_t ElemBytes = IR::OpSizeToSize(ElemSize);
  const uint32_t ElemsPerLane = ElemsPer128(ElemSize);
  const uint32_t TotalElems = NumLanes * ElemsPerLane;

  // Unmasked (k0): straight copy/load!
  if (!KMask) {
    ZMMQuad Src = AVX512_LoadZMMOperand(Op, Op->Src[0], NumLanes, ElemSize, false, nullptr);
    AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Src, NumLanes);
    return;
  }

  Ref Zero = LoadZeroVector(OpSize::i128Bit);
  ZMMQuad Res {};
  for (uint8_t i = 0; i < NumLanes; ++i) Res.Lanes[i] = Zero;

  if (!Op->Src[0].IsGPR()) {
    // Fault-suppressed contiguous memory expand
    Ref Ptr = MakeSegmentAddress(Op, Op->Src[0]);
    for (uint32_t e = 0; e < TotalElems; ++e) {
      Ref Bit = _And(OpSize::i64Bit, e ? _Lshr(OpSize::i64Bit, KMask, Constant(e)) : KMask, Constant(1));
      Ref ElemMask = _Select(OpSize::i64Bit, OpSize::i64Bit, CondClass::NEQ, Bit, Constant(0), Constant(~0ULL), Constant(0));
      Ref Mask1 = _VInsGPR(OpSize::i128Bit, ElemSize, 0, Zero, ElemMask);
      Ref Loaded = _VLoadVectorMasked(OpSize::i128Bit, ElemSize, Mask1, Ptr, Invalid(), MemOffsetType::SXTX, 1);
      Res.Lanes[e / ElemsPerLane] = _VInsElement(OpSize::i128Bit, ElemSize, e % ElemsPerLane, 0, Res.Lanes[e / ElemsPerLane], Loaded);
      Ptr = _Add(OpSize::i64Bit, Ptr, _Select(OpSize::i64Bit, OpSize::i64Bit, CondClass::NEQ, Bit, Constant(0), Constant(ElemBytes), Constant(0)));
    }
  } else {
    // Register expand: element e takes Src[popcount(KMask & ((1<<e)-1))]
    ZMMQuad Src = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, NumLanes);
    Ref Sub32 = _VDupFromGPR(OpSize::i128Bit, OpSize::i8Bit, Constant(32));
    for (uint8_t L = 0; L < NumLanes; ++L) {
      Ref IdxLane = Zero;
      for (uint32_t k = 0; k < ElemsPerLane; ++k) {
        uint32_t e = L * ElemsPerLane + k;
        Ref SrcIdx = (e == 0) ? Constant(0) : _Popcount(OpSize::i64Bit, _Bfe(OpSize::i64Bit, e, 0, KMask));
        IdxLane = _VInsGPR(OpSize::i128Bit, ElemSize, k, IdxLane, SrcIdx);
      }
      Ref ByteIdx = BuildPermByteIndices(this, IdxLane, ElemSize, TotalElems - 1);
      if (NumLanes == 1) {
        Res.Lanes[L] = _VTBL1(OpSize::i128Bit, Src.Lanes[0], ByteIdx);
      } else if (NumLanes == 2) {
        Res.Lanes[L] = _VTBL2(OpSize::i128Bit, Src.Lanes[0], Src.Lanes[1], ByteIdx);
      } else {
        Ref Lo = _VTBL2(OpSize::i128Bit, Src.Lanes[0], Src.Lanes[1], ByteIdx);
        Ref Hi = _VTBL2(OpSize::i128Bit, Src.Lanes[2], Src.Lanes[3], _VSub(OpSize::i128Bit, OpSize::i8Bit, ByteIdx, Sub32));
        Res.Lanes[L] = _VOr(OpSize::i128Bit, Lo, Hi);
      }
    }
  }

  Res = AVX512_ApplyWriteMask(Op, Res, NumLanes, ElemSize, KMask);
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
}

void OpDispatchBuilder::AVX512_VCOMPRESS(OpcodeArgs, OpSize ElemSize) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;
  const uint32_t ElemBytes = IR::OpSizeToSize(ElemSize);
  const uint32_t ElemsPerLane = ElemsPer128(ElemSize);
  const uint32_t TotalElems = NumLanes * ElemsPerLane;

  ZMMQuad Src = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, NumLanes);

  if (!KMask) {
    if (Op->Dest.IsGPR()) {
      AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Src, NumLanes);
    } else {
      AVX512_StoreZMMMem(Op, Op->Dest, Src, NumLanes, NumLanes * 16U, ElemSize, nullptr);
    }
    return;
  }

  Ref Zero = LoadZeroVector(OpSize::i128Bit);
  if (!Op->Dest.IsGPR()) {
    // Fault-suppressed contiguous memory compress
    Ref Ptr = MakeSegmentAddress(Op, Op->Dest);
    for (uint32_t e = 0; e < TotalElems; ++e) {
      Ref Bit = _And(OpSize::i64Bit, e ? _Lshr(OpSize::i64Bit, KMask, Constant(e)) : KMask, Constant(1));
      Ref ElemMask = _Select(OpSize::i64Bit, OpSize::i64Bit, CondClass::NEQ, Bit, Constant(0), Constant(~0ULL), Constant(0));
      Ref Mask1 = _VInsGPR(OpSize::i128Bit, ElemSize, 0, Zero, ElemMask);
      Ref Val1 = _VDupElement(OpSize::i128Bit, ElemSize, Src.Lanes[e / ElemsPerLane], e % ElemsPerLane);
      _VStoreVectorMasked(OpSize::i128Bit, ElemSize, Mask1, Val1, Ptr, Invalid(), MemOffsetType::SXTX, 1);
      Ptr = _Add(OpSize::i64Bit, Ptr, _Select(OpSize::i64Bit, OpSize::i64Bit, CondClass::NEQ, Bit, Constant(0), Constant(ElemBytes), Constant(0)));
    }
    return;
  }

  // Register compress: active elements packed into Dest[0..popcount-1], remaining elements merge with OldDest (or 0 if z)!
  ZMMQuad Res = Op->EVEX.z ? ZMMQuad {Zero, Zero, Zero, Zero} : AVX512_LoadZMMReg(Op->Dest.Data.GPR.GPR, NumLanes);
  Ref Count = Constant(0);
  for (uint32_t e = 0; e < TotalElems; ++e) {
    Ref Bit = _And(OpSize::i64Bit, e ? _Lshr(OpSize::i64Bit, KMask, Constant(e)) : KMask, Constant(1));
    Ref SrcVal = _VExtractToGPR(OpSize::i128Bit, ElemSize, Src.Lanes[e / ElemsPerLane], e % ElemsPerLane);
    // Write SrcVal into Res slot `Count` if Bit != 0: since Count <= e, only slots 0..e can be written!
    for (uint32_t d = 0; d <= e; ++d) {
      Ref MatchSlot = _Select(OpSize::i64Bit, OpSize::i64Bit, CondClass::EQ, Count, Constant(d), Bit, Constant(0));
      Ref OldD = _VExtractToGPR(OpSize::i128Bit, ElemSize, Res.Lanes[d / ElemsPerLane], d % ElemsPerLane);
      Ref NewD = _Select(ElemSize, OpSize::i64Bit, CondClass::NEQ, MatchSlot, Constant(0), SrcVal, OldD);
      Res.Lanes[d / ElemsPerLane] = _VInsGPR(OpSize::i128Bit, ElemSize, d % ElemsPerLane, Res.Lanes[d / ElemsPerLane], NewD);
    }
    Count = _Add(OpSize::i64Bit, Count, Bit);
  }
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
}

void OpDispatchBuilder::AVX512_VGATHER(OpcodeArgs, OpSize IdxSize, OpSize DataSize) {
  const auto& MemOp = Op->Src[0];
  const uint32_t DestReg = Op->Dest.Data.GPR.GPR;
  const uint32_t IndexReg = MemOp.Data.SIB.Index;
  // Intel SDM: #UD if destination vector == VSIB index vector
  if (DestReg == IndexReg) {
    InvalidOp(Op);
    return;
  }

  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  // Total elements = min(VL / IdxBytes, VL / DataBytes)
  const uint32_t MaxElemBytes = std::max<uint32_t>(IR::OpSizeToSize(IdxSize), IR::OpSizeToSize(DataSize));
  const uint32_t TotalElems = (NumLanes * 16U) / MaxElemBytes;
  const uint32_t IdxPerLane = ElemsPer128(IdxSize);
  const uint32_t DataPerLane = ElemsPer128(DataSize);
  const uint8_t IdxLanes = std::max<uint8_t>(1, (TotalElems + IdxPerLane - 1) / IdxPerLane);
  const uint8_t DataLanes = std::max<uint8_t>(1, (TotalElems + DataPerLane - 1) / DataPerLane);

  Ref KMask = AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa);
  ZMMQuad IdxVec = AVX512_LoadZMMReg(IndexReg, IdxLanes);
  ZMMQuad Res = AVX512_LoadZMMReg(DestReg, DataLanes);
  Ref Zero = LoadZeroVector(OpSize::i128Bit);

  // Compute Base + Displacement + Segment
  const OpSize AddrSize = (Op->Flags & X86Tables::DecodeFlags::FLAG_ADDRESS_SIZE) ? OpSize::i32Bit : GetGPROpSize();
  Ref BaseAddr = Constant(0);
  if (MemOp.Data.SIB.Base != X86State::REG_INVALID) {
    BaseAddr = LoadGPRRegister(MemOp.Data.SIB.Base, AddrSize, 0, false);
  }
  if (MemOp.IsSIBRelocation()) {
    BaseAddr = _Add(OpSize::i64Bit, BaseAddr, _EntrypointOffset(OpSize::i64Bit, MemOp.Data.SIB.Offset));
  } else if (MemOp.Data.SIB.Offset != 0) {
    BaseAddr = _Add(OpSize::i64Bit, BaseAddr, Constant(MemOp.Data.SIB.Offset));
  }
  BaseAddr = AppendSegmentOffset(BaseAddr, Op->Flags);
  const uint8_t ScaleShift = std::countr_zero(MemOp.Data.SIB.Scale);

  for (uint32_t e = 0; e < TotalElems; ++e) {
    Ref Bit = _And(OpSize::i64Bit, e ? _Lshr(OpSize::i64Bit, KMask, Constant(e)) : KMask, Constant(1));
    Ref ElemMask = _Select(OpSize::i64Bit, OpSize::i64Bit, CondClass::NEQ, Bit, Constant(0), Constant(~0ULL), Constant(0));
    Ref Mask1 = _VInsGPR(OpSize::i128Bit, DataSize, 0, Zero, ElemMask);

    Ref IdxVal = _VExtractToGPR(OpSize::i128Bit, IdxSize, IdxVec.Lanes[e / IdxPerLane], e % IdxPerLane);
    if (IdxSize == OpSize::i32Bit) {
      IdxVal = _Sbfe(OpSize::i64Bit, 32, 0, IdxVal);
    }
    if (ScaleShift) {
      IdxVal = _Lshl(OpSize::i64Bit, IdxVal, Constant(ScaleShift));
    }
    Ref EA = _Add(OpSize::i64Bit, BaseAddr, IdxVal);
    if (AddrSize == OpSize::i32Bit) {
      EA = _Bfe(OpSize::i64Bit, 32, 0, EA);
    }

    Ref Loaded = _VLoadVectorMasked(OpSize::i128Bit, DataSize, Mask1, EA, Invalid(), MemOffsetType::SXTX, 1);
    Ref LoadedGPR = _VExtractToGPR(OpSize::i128Bit, DataSize, Loaded, 0);
    Ref OldGPR = _VExtractToGPR(OpSize::i128Bit, DataSize, Res.Lanes[e / DataPerLane], e % DataPerLane);
    Ref Merged = _Select(DataSize, OpSize::i64Bit, CondClass::NEQ, Bit, Constant(0), LoadedGPR, OldGPR);
    Res.Lanes[e / DataPerLane] = _VInsGPR(OpSize::i128Bit, DataSize, e % DataPerLane, Res.Lanes[e / DataPerLane], Merged);
  }

  // For QPS/QD with VL=128 (TotalElems=2, 8 bytes written to XMM): upper 64 bits of XMM are zeroed!
  if (TotalElems * IR::OpSizeToSize(DataSize) < 16) {
    Ref ValidMask = AVX512_ExpandLaneMask(Constant(MakeLowBitsMask(TotalElems)), 0, DataSize);
    Res.Lanes[0] = _VAnd(OpSize::i128Bit, Res.Lanes[0], ValidMask);
  }

  AVX512_StoreZMMReg(DestReg, Res, DataLanes);
  // Intel SDM: EVEX gather clears writemask register k1 to 0 on completion!
  AVX512_StoreKReg(X86State::REG_K_0 + Op->EVEX.aaa, Constant(0));
}

void OpDispatchBuilder::AVX512_VSCATTER(OpcodeArgs, OpSize IdxSize, OpSize DataSize) {
  const auto& MemOp = Op->Dest;
  const uint32_t SrcReg = Op->Src[0].Data.GPR.GPR;
  const uint32_t IndexReg = MemOp.Data.SIB.Index;

  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  const uint32_t MaxElemBytes = std::max<uint32_t>(IR::OpSizeToSize(IdxSize), IR::OpSizeToSize(DataSize));
  const uint32_t TotalElems = (NumLanes * 16U) / MaxElemBytes;
  const uint32_t IdxPerLane = ElemsPer128(IdxSize);
  const uint32_t DataPerLane = ElemsPer128(DataSize);
  const uint8_t IdxLanes = std::max<uint8_t>(1, (TotalElems + IdxPerLane - 1) / IdxPerLane);
  const uint8_t DataLanes = std::max<uint8_t>(1, (TotalElems + DataPerLane - 1) / DataPerLane);

  Ref KMask = AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa);
  ZMMQuad IdxVec = AVX512_LoadZMMReg(IndexReg, IdxLanes);
  ZMMQuad DataVec = AVX512_LoadZMMReg(SrcReg, DataLanes);
  Ref Zero = LoadZeroVector(OpSize::i128Bit);

  const OpSize AddrSize = (Op->Flags & X86Tables::DecodeFlags::FLAG_ADDRESS_SIZE) ? OpSize::i32Bit : GetGPROpSize();
  Ref BaseAddr = Constant(0);
  if (MemOp.Data.SIB.Base != X86State::REG_INVALID) {
    BaseAddr = LoadGPRRegister(MemOp.Data.SIB.Base, AddrSize, 0, false);
  }
  if (MemOp.IsSIBRelocation()) {
    BaseAddr = _Add(OpSize::i64Bit, BaseAddr, _EntrypointOffset(OpSize::i64Bit, MemOp.Data.SIB.Offset));
  } else if (MemOp.Data.SIB.Offset != 0) {
    BaseAddr = _Add(OpSize::i64Bit, BaseAddr, Constant(MemOp.Data.SIB.Offset));
  }
  BaseAddr = AppendSegmentOffset(BaseAddr, Op->Flags);
  const uint8_t ScaleShift = std::countr_zero(MemOp.Data.SIB.Scale);

  for (uint32_t e = 0; e < TotalElems; ++e) {
    Ref Bit = _And(OpSize::i64Bit, e ? _Lshr(OpSize::i64Bit, KMask, Constant(e)) : KMask, Constant(1));
    Ref ElemMask = _Select(OpSize::i64Bit, OpSize::i64Bit, CondClass::NEQ, Bit, Constant(0), Constant(~0ULL), Constant(0));
    Ref Mask1 = _VInsGPR(OpSize::i128Bit, DataSize, 0, Zero, ElemMask);

    Ref IdxVal = _VExtractToGPR(OpSize::i128Bit, IdxSize, IdxVec.Lanes[e / IdxPerLane], e % IdxPerLane);
    if (IdxSize == OpSize::i32Bit) {
      IdxVal = _Sbfe(OpSize::i64Bit, 32, 0, IdxVal);
    }
    if (ScaleShift) {
      IdxVal = _Lshl(OpSize::i64Bit, IdxVal, Constant(ScaleShift));
    }
    Ref EA = _Add(OpSize::i64Bit, BaseAddr, IdxVal);
    if (AddrSize == OpSize::i32Bit) {
      EA = _Bfe(OpSize::i64Bit, 32, 0, EA);
    }

    Ref Val1 = _VDupElement(OpSize::i128Bit, DataSize, DataVec.Lanes[e / DataPerLane], e % DataPerLane);
    _VStoreVectorMasked(OpSize::i128Bit, DataSize, Mask1, Val1, EA, Invalid(), MemOffsetType::SXTX, 1);
  }

  // Intel SDM: EVEX scatter clears writemask register k1 to 0 on completion!
  AVX512_StoreKReg(X86State::REG_K_0 + Op->EVEX.aaa, Constant(0));
}

// ============================================================================
// F. EVEX Floating-Point ALU, FMA, Compare, Class, Convert, Special Math
// ============================================================================

void OpDispatchBuilder::AVX512_FPALU(OpcodeArgs, CPU::AVX512FPALUOp ALUOp, OpSize ElemSize) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;
  const bool IsUnary = (ALUOp == CPU::AVX512FPALUOp::SQRT);
  const bool IsRegMod = ((Op->ModRM >> 6) & 0b11) == 0b11;
  const bool HasER = Op->EVEX.b && IsRegMod && (Op->TableInfo->Flags & X86Tables::InstFlags::FLAGS_EVEX_ALLOW_ER) != 0;

  ZMMQuad Src1 = IsUnary ? ZMMQuad {} : AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, NumLanes);
  ZMMQuad Src2 = AVX512_LoadZMMOperand(Op, IsUnary ? Op->Src[0] : Op->Src[1], NumLanes, ElemSize, true, KMask);
  ZMMQuad Res {};

  if (HasER) {
    Ref Zero = LoadZeroVector(OpSize::i128Bit);
    const uint32_t Ctrl = CPU::PackAVX512FallbackControl(CPU::AVX512FallbackOp::FP_ALU, 0, IR::OpSizeToSize(ElemSize), true, Op->EVEX.LL,
                                                         true, false, static_cast<uint8_t>(ALUOp));
    for (uint8_t i = 0; i < NumLanes; ++i) {
      Res.Lanes[i] = _AVX512FallbackV128(IsUnary ? Zero : Src1.Lanes[i], Src2.Lanes[i], Zero, Ctrl);
    }
  } else {
    for (uint8_t i = 0; i < NumLanes; ++i) {
      switch (ALUOp) {
      case CPU::AVX512FPALUOp::ADD: Res.Lanes[i] = _VFAdd(OpSize::i128Bit, ElemSize, Src1.Lanes[i], Src2.Lanes[i]); break;
      case CPU::AVX512FPALUOp::SUB: Res.Lanes[i] = _VFSub(OpSize::i128Bit, ElemSize, Src1.Lanes[i], Src2.Lanes[i]); break;
      case CPU::AVX512FPALUOp::MUL: Res.Lanes[i] = _VFMul(OpSize::i128Bit, ElemSize, Src1.Lanes[i], Src2.Lanes[i]); break;
      case CPU::AVX512FPALUOp::DIV: Res.Lanes[i] = _VFDiv(OpSize::i128Bit, ElemSize, Src1.Lanes[i], Src2.Lanes[i]); break;
      case CPU::AVX512FPALUOp::MIN: Res.Lanes[i] = _VFMin(OpSize::i128Bit, ElemSize, Src1.Lanes[i], Src2.Lanes[i]); break;
      case CPU::AVX512FPALUOp::MAX: Res.Lanes[i] = _VFMax(OpSize::i128Bit, ElemSize, Src1.Lanes[i], Src2.Lanes[i]); break;
      case CPU::AVX512FPALUOp::SQRT: Res.Lanes[i] = _VFSqrt(OpSize::i128Bit, ElemSize, Src2.Lanes[i]); break;
      }
    }
  }

  Res = AVX512_ApplyWriteMask(Op, Res, NumLanes, ElemSize, KMask);
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
}

void OpDispatchBuilder::AVX512_FPScalarALU(OpcodeArgs, CPU::AVX512FPALUOp ALUOp, OpSize ElemSize) {
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;
  const bool IsRegMod = ((Op->ModRM >> 6) & 0b11) == 0b11;
  const bool HasER = Op->EVEX.b && IsRegMod && (Op->TableInfo->Flags & X86Tables::InstFlags::FLAGS_EVEX_ALLOW_ER) != 0;
  const uint8_t ElemBytes = IR::OpSizeToSize(ElemSize);
  Ref Zero = LoadZeroVector(OpSize::i128Bit);

  ZMMQuad Src1 = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, 1);
  ZMMQuad Src2 = Op->Src[1].IsGPR() ? AVX512_LoadZMMReg(Op->Src[1].Data.GPR.GPR, 1)
                                    : AVX512_LoadZMMMem(Op, Op->Src[1], 1, ElemBytes, ElemSize, true, KMask);

  Ref Computed;
  if (HasER) {
    const uint32_t Ctrl = CPU::PackAVX512FallbackControl(CPU::AVX512FallbackOp::FP_ALU, 0, ElemBytes, true, Op->EVEX.LL, true, true,
                                                         static_cast<uint8_t>(ALUOp));
    Computed = _AVX512FallbackV128(Src1.Lanes[0], Src2.Lanes[0], Zero, Ctrl);
  } else {
    Ref ElemRes;
    switch (ALUOp) {
    case CPU::AVX512FPALUOp::ADD: ElemRes = _VFAdd(OpSize::i128Bit, ElemSize, Src1.Lanes[0], Src2.Lanes[0]); break;
    case CPU::AVX512FPALUOp::SUB: ElemRes = _VFSub(OpSize::i128Bit, ElemSize, Src1.Lanes[0], Src2.Lanes[0]); break;
    case CPU::AVX512FPALUOp::MUL: ElemRes = _VFMul(OpSize::i128Bit, ElemSize, Src1.Lanes[0], Src2.Lanes[0]); break;
    case CPU::AVX512FPALUOp::DIV: ElemRes = _VFDiv(OpSize::i128Bit, ElemSize, Src1.Lanes[0], Src2.Lanes[0]); break;
    case CPU::AVX512FPALUOp::MIN: ElemRes = _VFMin(OpSize::i128Bit, ElemSize, Src1.Lanes[0], Src2.Lanes[0]); break;
    case CPU::AVX512FPALUOp::MAX: ElemRes = _VFMax(OpSize::i128Bit, ElemSize, Src1.Lanes[0], Src2.Lanes[0]); break;
    case CPU::AVX512FPALUOp::SQRT: ElemRes = _VFSqrt(OpSize::i128Bit, ElemSize, Src2.Lanes[0]); break;
    }
    Computed = _VInsElement(OpSize::i128Bit, ElemSize, 0, 0, Src1.Lanes[0], ElemRes);
  }

  // Scalar writemask applies ONLY to element 0; upper elements [127:32/64] always come from Src1!
  if (KMask) {
    Ref Bit0 = _And(OpSize::i64Bit, KMask, Constant(1));
    Ref ElemMask = _Select(OpSize::i64Bit, OpSize::i64Bit, CondClass::NEQ, Bit0, Constant(0), Constant(~0ULL), Constant(0));
    Ref MaskVec = _VInsGPR(OpSize::i128Bit, ElemSize, 0, Zero, ElemMask);
    Ref FallbackElem = Op->EVEX.z ? Zero : AVX512_LoadZMMReg(Op->Dest.Data.GPR.GPR, 1).Lanes[0];
    Ref FallbackFull = _VInsElement(OpSize::i128Bit, ElemSize, 0, 0, Src1.Lanes[0], FallbackElem);
    Computed = _VBSL(OpSize::i128Bit, MaskVec, Computed, FallbackFull);
  }

  ZMMQuad Out {};
  Out.Lanes[0] = Computed;
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Out, 1);
}

void OpDispatchBuilder::AVX512_VFMA(OpcodeArgs, CPU::AVX512FMAOp FMAOp, OpSize ElemSize, uint8_t AIdx, uint8_t BIdx, uint8_t CIdx,
                                    bool IsScalar) {
  const uint8_t NumLanes = IsScalar ? 1 : AVX512_GetNumLanes(Op);
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;
  const bool IsRegMod = ((Op->ModRM >> 6) & 0b11) == 0b11;
  const bool HasER = Op->EVEX.b && IsRegMod;
  const uint8_t ElemBytes = IR::OpSizeToSize(ElemSize);

  ZMMQuad Ops[3];
  Ops[0] = AVX512_LoadZMMReg(Op->Dest.Data.GPR.GPR, NumLanes);
  Ops[1] = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, NumLanes);
  if (IsScalar && !Op->Src[1].IsGPR()) {
    Ops[2] = AVX512_LoadZMMMem(Op, Op->Src[1], 1, ElemBytes, ElemSize, true, KMask);
  } else {
    Ops[2] = AVX512_LoadZMMOperand(Op, Op->Src[1], NumLanes, ElemSize, true, KMask);
  }

  const ZMMQuad& A = Ops[AIdx - 1];
  const ZMMQuad& B = Ops[BIdx - 1];
  const ZMMQuad& C = Ops[CIdx - 1];
  ZMMQuad Res {};

  if (HasER) {
    const uint32_t Ctrl = CPU::PackAVX512FallbackControl(CPU::AVX512FallbackOp::FP_FMA, 0, ElemBytes, true, Op->EVEX.LL, true, IsScalar,
                                                         static_cast<uint8_t>(FMAOp));
    for (uint8_t i = 0; i < NumLanes; ++i) {
      Res.Lanes[i] = _AVX512FallbackV128(A.Lanes[i], B.Lanes[i], C.Lanes[i], Ctrl);
    }
  } else {
    Ref SignFlip = nullptr;
    if (FMAOp == CPU::AVX512FMAOp::FMADDSUB || FMAOp == CPU::AVX512FMAOp::FMSUBADD) {
      const bool SubEven = (FMAOp == CPU::AVX512FMAOp::FMADDSUB);
      if (ElemSize == OpSize::i32Bit) {
        uint64_t Pat = SubEven ? 0x0000000080000000ULL : 0x8000000000000000ULL;
        SignFlip = _VDupFromGPR(OpSize::i128Bit, OpSize::i64Bit, Constant(Pat));
      } else {
        uint64_t Lo = SubEven ? 0x8000000000000000ULL : 0ULL;
        uint64_t Hi = SubEven ? 0ULL : 0x8000000000000000ULL;
        SignFlip = _VInsGPR(OpSize::i128Bit, OpSize::i64Bit, 1, _VDupFromGPR(OpSize::i128Bit, OpSize::i64Bit, Constant(Lo)), Constant(Hi));
      }
    }

    for (uint8_t i = 0; i < NumLanes; ++i) {
      switch (FMAOp) {
      case CPU::AVX512FMAOp::FMADD: Res.Lanes[i] = _VFMLA(OpSize::i128Bit, ElemSize, A.Lanes[i], B.Lanes[i], C.Lanes[i]); break;
      case CPU::AVX512FMAOp::FMSUB: Res.Lanes[i] = _VFMLS(OpSize::i128Bit, ElemSize, A.Lanes[i], B.Lanes[i], C.Lanes[i]); break;
      case CPU::AVX512FMAOp::FNMADD: Res.Lanes[i] = _VFNMLA(OpSize::i128Bit, ElemSize, A.Lanes[i], B.Lanes[i], C.Lanes[i]); break;
      case CPU::AVX512FMAOp::FNMSUB: Res.Lanes[i] = _VFNMLS(OpSize::i128Bit, ElemSize, A.Lanes[i], B.Lanes[i], C.Lanes[i]); break;
      case CPU::AVX512FMAOp::FMADDSUB:
      case CPU::AVX512FMAOp::FMSUBADD: {
        Ref CAdj = _VXor(OpSize::i128Bit, C.Lanes[i], SignFlip);
        Res.Lanes[i] = _VFMLA(OpSize::i128Bit, ElemSize, A.Lanes[i], B.Lanes[i], CAdj);
        break;
      }
      }
    }
  }

  if (IsScalar) {
    Ref Zero = LoadZeroVector(OpSize::i128Bit);
    // Scalar FMA preserves Dest[127:32/64] (i.e. Ops[0]!)
    Ref Merged = _VInsElement(OpSize::i128Bit, ElemSize, 0, 0, Ops[0].Lanes[0], Res.Lanes[0]);
    if (KMask) {
      Ref Bit0 = _And(OpSize::i64Bit, KMask, Constant(1));
      Ref ElemMask = _Select(OpSize::i64Bit, OpSize::i64Bit, CondClass::NEQ, Bit0, Constant(0), Constant(~0ULL), Constant(0));
      Ref MaskVec = _VInsGPR(OpSize::i128Bit, ElemSize, 0, Zero, ElemMask);
      Ref FallbackFull = Op->EVEX.z ? _VInsElement(OpSize::i128Bit, ElemSize, 0, 0, Ops[0].Lanes[0], Zero) : Ops[0].Lanes[0];
      Merged = _VBSL(OpSize::i128Bit, MaskVec, Merged, FallbackFull);
    }
    Res.Lanes[0] = Merged;
    AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, 1);
  } else {
    Res = AVX512_ApplyWriteMask(Op, Res, NumLanes, ElemSize, KMask);
    AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
  }
}

void OpDispatchBuilder::AVX512_VCMP(OpcodeArgs, OpSize ElemSize, bool IsScalar) {
  const uint8_t NumLanes = IsScalar ? 1 : AVX512_GetNumLanes(Op);
  const uint8_t Pred = static_cast<uint8_t>(Op->Src[2].Literal()) & 0x1F;
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;
  const uint8_t ElemBytes = IR::OpSizeToSize(ElemSize);
  const uint32_t Elems = ElemsPer128(ElemSize);
  Ref Zero = LoadZeroVector(OpSize::i128Bit);

  ZMMQuad Src1 = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, NumLanes);
  ZMMQuad Src2 = (IsScalar && !Op->Src[1].IsGPR()) ? AVX512_LoadZMMMem(Op, Op->Src[1], 1, ElemBytes, ElemSize, true, KMask)
                                                   : AVX512_LoadZMMOperand(Op, Op->Src[1], NumLanes, ElemSize, true, KMask);

  const uint32_t Ctrl = CPU::PackAVX512FallbackControl(CPU::AVX512FallbackOp::FP_CMP, Pred, ElemBytes, false, 0, Op->EVEX.b != 0, IsScalar, 0);
  Ref ResultMask = Constant(0);
  for (uint8_t i = 0; i < NumLanes; ++i) {
    Ref BitsVec = _AVX512FallbackV128(Src1.Lanes[i], Src2.Lanes[i], Zero, Ctrl);
    Ref Bits = _VExtractToGPR(OpSize::i128Bit, OpSize::i64Bit, BitsVec, 0);
    if (i > 0) {
      Bits = _Lshl(OpSize::i64Bit, Bits, Constant(i * Elems));
    }
    ResultMask = _Or(OpSize::i64Bit, ResultMask, Bits);
  }
  if (KMask) {
    ResultMask = _And(OpSize::i64Bit, ResultMask, KMask);
  }
  AVX512_StoreKReg(Op->Dest.Data.GPR.GPR, ResultMask);
}

void OpDispatchBuilder::AVX512_VCOMIS(OpcodeArgs, OpSize ElemSize) {
  const uint8_t ElemBytes = IR::OpSizeToSize(ElemSize);
  ZMMQuad Src1 = AVX512_LoadZMMReg(Op->Dest.Data.GPR.GPR, 1);
  ZMMQuad Src2 = Op->Src[0].IsGPR() ? AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, 1)
                                    : AVX512_LoadZMMMem(Op, Op->Src[0], 1, ElemBytes, ElemSize, false, nullptr);
  Comiss(ElemSize, Src1.Lanes[0], Src2.Lanes[0]);
}

void OpDispatchBuilder::AVX512_VFPCLASS(OpcodeArgs, OpSize ElemSize, bool IsScalar) {
  const uint8_t NumLanes = IsScalar ? 1 : AVX512_GetNumLanes(Op);
  const uint8_t Imm = static_cast<uint8_t>(Op->Src[1].Literal());
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;
  const uint8_t ElemBytes = IR::OpSizeToSize(ElemSize);
  const uint32_t Elems = ElemsPer128(ElemSize);
  Ref Zero = LoadZeroVector(OpSize::i128Bit);

  ZMMQuad Src = (IsScalar && !Op->Src[0].IsGPR()) ? AVX512_LoadZMMMem(Op, Op->Src[0], 1, ElemBytes, ElemSize, true, KMask)
                                                  : AVX512_LoadZMMOperand(Op, Op->Src[0], NumLanes, ElemSize, true, KMask);

  const uint32_t Ctrl = CPU::PackAVX512FallbackControl(CPU::AVX512FallbackOp::FP_CLASS, Imm, ElemBytes, false, 0, false, IsScalar, 0);
  Ref ResultMask = Constant(0);
  for (uint8_t i = 0; i < NumLanes; ++i) {
    Ref BitsVec = _AVX512FallbackV128(Src.Lanes[i], Zero, Zero, Ctrl);
    Ref Bits = _VExtractToGPR(OpSize::i128Bit, OpSize::i64Bit, BitsVec, 0);
    if (i > 0) {
      Bits = _Lshl(OpSize::i64Bit, Bits, Constant(i * Elems));
    }
    ResultMask = _Or(OpSize::i64Bit, ResultMask, Bits);
  }
  if (KMask) {
    ResultMask = _And(OpSize::i64Bit, ResultMask, KMask);
  }
  AVX512_StoreKReg(Op->Dest.Data.GPR.GPR, ResultMask);
}

void OpDispatchBuilder::AVX512_SpecialFP(OpcodeArgs, CPU::AVX512FallbackOp FBOp, OpSize ElemSize, bool IsScalar, uint8_t NumSrcs) {
  const uint8_t NumLanes = IsScalar ? 1 : AVX512_GetNumLanes(Op);
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;
  const bool IsRegMod = ((Op->ModRM >> 6) & 0b11) == 0b11;
  const bool HasER = Op->EVEX.b && IsRegMod && (Op->TableInfo->Flags & X86Tables::InstFlags::FLAGS_EVEX_ALLOW_ER) != 0;
  const bool IsSAE = Op->EVEX.b && IsRegMod;
  const uint8_t ElemBytes = IR::OpSizeToSize(ElemSize);
  Ref Zero = LoadZeroVector(OpSize::i128Bit);

  // Determine operand layout:
  // NumSrcs == 1:
  //   Vector: Dest, Src[0]=src, (optional Src[1]=imm8) -> V0=0, V1=src, V2=0
  //   Scalar: Dest, Src[0]=src1(passthrough), Src[1]=src2, (optional Src[2]=imm8) -> V0=src1, V1=src2, V2=0
  // NumSrcs == 2:
  //   Dest, Src[0]=src1, Src[1]=src2, (optional Src[2]=imm8) -> V0=src1, V1=src2, V2=0
  // NumSrcs == 3 (VFIXUPIMM):
  //   Dest(dst), Src[0]=src1, Src[1]=tbl, Src[2]=imm8 -> V0=dst, V1=src1, V2=tbl
  uint8_t Imm8 = 0;
  ZMMQuad V0 {}, V1 {}, V2 {};

  if (NumSrcs == 1 && !IsScalar) {
    V1 = AVX512_LoadZMMOperand(Op, Op->Src[0], NumLanes, ElemSize, true, KMask);
    if (!Op->Src[1].IsNone() && Op->Src[1].IsLiteral()) Imm8 = static_cast<uint8_t>(Op->Src[1].Literal());
    for (uint8_t i = 0; i < NumLanes; ++i) {
      V0.Lanes[i] = Zero;
      V2.Lanes[i] = Zero;
    }
  } else if (NumSrcs == 3) {
    V0 = AVX512_LoadZMMReg(Op->Dest.Data.GPR.GPR, NumLanes);
    V1 = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, NumLanes);
    V2 = (IsScalar && !Op->Src[1].IsGPR()) ? AVX512_LoadZMMMem(Op, Op->Src[1], 1, ElemBytes, ElemSize, true, KMask)
                                           : AVX512_LoadZMMOperand(Op, Op->Src[1], NumLanes, ElemSize, true, KMask);
    if (!Op->Src[2].IsNone() && Op->Src[2].IsLiteral()) Imm8 = static_cast<uint8_t>(Op->Src[2].Literal());
  } else {
    V0 = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, NumLanes);
    V1 = (IsScalar && !Op->Src[1].IsGPR()) ? AVX512_LoadZMMMem(Op, Op->Src[1], 1, ElemBytes, ElemSize, true, KMask)
                                           : AVX512_LoadZMMOperand(Op, Op->Src[1], NumLanes, ElemSize, true, KMask);
    if (!Op->Src[2].IsNone() && Op->Src[2].IsLiteral()) Imm8 = static_cast<uint8_t>(Op->Src[2].Literal());
    for (uint8_t i = 0; i < NumLanes; ++i) V2.Lanes[i] = Zero;
  }

  const uint32_t Ctrl = CPU::PackAVX512FallbackControl(FBOp, Imm8, ElemBytes, HasER, Op->EVEX.LL, IsSAE, IsScalar, 0);
  ZMMQuad Res {};
  for (uint8_t i = 0; i < NumLanes; ++i) {
    Res.Lanes[i] = _AVX512FallbackV128(V0.Lanes[i], V1.Lanes[i], V2.Lanes[i], Ctrl);
  }

  if (IsScalar) {
    // Upper lanes [127:32/64] come from V0 (which is Dest for VFIXUPIMM, Src[0] for all others)
    if (KMask) {
      Ref Bit0 = _And(OpSize::i64Bit, KMask, Constant(1));
      Ref ElemMask = _Select(OpSize::i64Bit, OpSize::i64Bit, CondClass::NEQ, Bit0, Constant(0), Constant(~0ULL), Constant(0));
      Ref MaskVec = _VInsGPR(OpSize::i128Bit, ElemSize, 0, Zero, ElemMask);
      Ref FallbackElem = Op->EVEX.z ? Zero : AVX512_LoadZMMReg(Op->Dest.Data.GPR.GPR, 1).Lanes[0];
      Ref FallbackFull = _VInsElement(OpSize::i128Bit, ElemSize, 0, 0, V0.Lanes[0], FallbackElem);
      Res.Lanes[0] = _VBSL(OpSize::i128Bit, MaskVec, Res.Lanes[0], FallbackFull);
    }
    AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, 1);
  } else {
    Res = AVX512_ApplyWriteMask(Op, Res, NumLanes, ElemSize, KMask);
    AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
  }
}

void OpDispatchBuilder::AVX512_VCVTVector(OpcodeArgs, CPU::AVX512CvtOp CvtOp, bool Trunc) {
  const uint8_t NumLanes = AVX512_GetNumLanes(Op);
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;
  const bool IsRegMod = ((Op->ModRM >> 6) & 0b11) == 0b11;
  const bool HasER = Op->EVEX.b && IsRegMod && (Op->TableInfo->Flags & X86Tables::InstFlags::FLAGS_EVEX_ALLOW_ER) != 0;
  Ref Zero = LoadZeroVector(OpSize::i128Bit);

  // Determine source and destination element sizes
  OpSize SrcElem = OpSize::i32Bit, DstElem = OpSize::i32Bit;
  switch (CvtOp) {
  case CPU::AVX512CvtOp::F32_TO_I32:
  case CPU::AVX512CvtOp::F32_TO_U32:
  case CPU::AVX512CvtOp::I32_TO_F32:
  case CPU::AVX512CvtOp::U32_TO_F32: SrcElem = OpSize::i32Bit; DstElem = OpSize::i32Bit; break;
  case CPU::AVX512CvtOp::F32_TO_I64:
  case CPU::AVX512CvtOp::F32_TO_U64:
  case CPU::AVX512CvtOp::I32_TO_F64:
  case CPU::AVX512CvtOp::U32_TO_F64:
  case CPU::AVX512CvtOp::F32_TO_F64: SrcElem = OpSize::i32Bit; DstElem = OpSize::i64Bit; break;
  case CPU::AVX512CvtOp::F64_TO_I32:
  case CPU::AVX512CvtOp::F64_TO_U32:
  case CPU::AVX512CvtOp::I64_TO_F32:
  case CPU::AVX512CvtOp::U64_TO_F32:
  case CPU::AVX512CvtOp::F64_TO_F32: SrcElem = OpSize::i64Bit; DstElem = OpSize::i32Bit; break;
  case CPU::AVX512CvtOp::F64_TO_I64:
  case CPU::AVX512CvtOp::F64_TO_U64:
  case CPU::AVX512CvtOp::I64_TO_F64:
  case CPU::AVX512CvtOp::U64_TO_F64: SrcElem = OpSize::i64Bit; DstElem = OpSize::i64Bit; break;
  case CPU::AVX512CvtOp::F16_TO_F32: SrcElem = OpSize::i16Bit; DstElem = OpSize::i32Bit; break;
  case CPU::AVX512CvtOp::F32_TO_F16: SrcElem = OpSize::i32Bit; DstElem = OpSize::i16Bit; break;
  }

  uint8_t Imm8 = Trunc ? 1 : 0;
  if (CvtOp == CPU::AVX512CvtOp::F32_TO_F16) {
    Imm8 = static_cast<uint8_t>(Op->Src[1].Literal());
  }
  const uint32_t Ctrl = CPU::PackAVX512FallbackControl(CPU::AVX512FallbackOp::FP_CVT, Imm8, IR::OpSizeToSize(DstElem), HasER, Op->EVEX.LL,
                                                       Op->EVEX.b && IsRegMod, false, static_cast<uint8_t>(CvtOp));

  const uint32_t SrcElemBytes = IR::OpSizeToSize(SrcElem);
  const uint32_t DstElemBytes = IR::OpSizeToSize(DstElem);

  if (SrcElemBytes == DstElemBytes) {
    // 1:1 lane mapping
    ZMMQuad Src = AVX512_LoadZMMOperand(Op, Op->Src[0], NumLanes, SrcElem, true, KMask);
    ZMMQuad Res {};
    for (uint8_t i = 0; i < NumLanes; ++i) {
      Res.Lanes[i] = _AVX512FallbackV128(Src.Lanes[i], Zero, Zero, Ctrl);
    }
    Res = AVX512_ApplyWriteMask(Op, Res, NumLanes, DstElem, KMask);
    AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
  } else if (DstElemBytes == SrcElemBytes * 2) {
    // Widening (half-width source -> full-width dest, e.g. VCVTPS2PD, VCVTPH2PS)
    const uint8_t SrcBytes = static_cast<uint8_t>((NumLanes * 16U) / 2);
    const uint8_t SrcLanes = std::max<uint8_t>(1, SrcBytes / 16);
    ZMMQuad Src {};
    if (Op->Src[0].IsGPR()) {
      Src = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, SrcLanes);
    } else if (Op->EVEX.b) {
      // Broadcast 32-bit element across half-width source; clamp KMask to destination element count!
      const uint32_t DstElems = (NumLanes * 16U) / DstElemBytes;
      Ref ClampedK = (KMask && DstElems < 64) ? _Bfe(OpSize::i64Bit, DstElems, 0, KMask) : KMask;
      Src = AVX512_LoadZMMMem(Op, Op->Src[0], NumLanes, NumLanes * 16U, SrcElem, ClampedK != nullptr, ClampedK);
    } else {
      Src = AVX512_LoadZMMMem(Op, Op->Src[0], SrcLanes, SrcBytes, SrcElem, true, KMask);
    }

    ZMMQuad Res {};
    for (uint8_t i = 0; i < NumLanes; ++i) {
      Ref SrcChunk;
      if (Op->EVEX.b && !Op->Src[0].IsGPR()) {
        SrcChunk = Src.Lanes[0]; // already broadcast 32-bit
      } else {
        Ref InLane = Src.Lanes[i / 2];
        SrcChunk = (i & 1) ? _VDupElement(OpSize::i128Bit, OpSize::i64Bit, InLane, 1) : InLane;
      }
      Res.Lanes[i] = _AVX512FallbackV128(SrcChunk, Zero, Zero, Ctrl);
    }
    Res = AVX512_ApplyWriteMask(Op, Res, NumLanes, DstElem, KMask);
    AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, NumLanes);
  } else {
    // Narrowing (full-width source -> half-width dest, e.g. VCVTPD2PS, VCVTPD2DQ, VCVTPS2PH)
    ZMMQuad Src = AVX512_LoadZMMOperand(Op, Op->Src[0], NumLanes, SrcElem, true, KMask);
    const uint8_t DstBytes = static_cast<uint8_t>((NumLanes * 16U) / 2);
    const uint8_t DstLanes = std::max<uint8_t>(1, DstBytes / 16);
    const uint32_t TotalElems = DstBytes / DstElemBytes;

    ZMMQuad Packed {};
    for (uint8_t o = 0; o < DstLanes; ++o) {
      Ref Lo = _AVX512FallbackV128(Src.Lanes[o * 2], Zero, Zero, Ctrl);
      if (o * 2 + 1 < NumLanes) {
        Ref Hi = _AVX512FallbackV128(Src.Lanes[o * 2 + 1], Zero, Zero, Ctrl);
        Packed.Lanes[o] = _VInsElement(OpSize::i128Bit, OpSize::i64Bit, 1, 0, Lo, Hi);
      } else {
        Packed.Lanes[o] = _VInsElement(OpSize::i128Bit, OpSize::i64Bit, 1, 0, Lo, Zero);
      }
    }

    if (!Op->Dest.IsGPR()) {
      // VCVTPS2PH memory store
      AVX512_StoreZMMMem(Op, Op->Dest, Packed, DstLanes, DstBytes, DstElem, KMask);
      return;
    }

    if (DstBytes < 16) {
      Ref ValidMask = AVX512_ExpandLaneMask(Constant(MakeLowBitsMask(TotalElems)), 0, DstElem);
      Ref Lane0 = _VAnd(OpSize::i128Bit, Packed.Lanes[0], ValidMask);
      if (KMask) {
        Ref OldLane0 = Op->EVEX.z ? Zero : AVX512_LoadZMMReg(Op->Dest.Data.GPR.GPR, 1).Lanes[0];
        Lane0 = AVX512_MaskLane(Lane0, OldLane0, KMask, 0, DstElem, Op->EVEX.z != 0);
        Lane0 = _VAnd(OpSize::i128Bit, Lane0, ValidMask);
      }
      ZMMQuad Out {};
      Out.Lanes[0] = Lane0;
      AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Out, 1);
    } else {
      ZMMQuad Res = AVX512_ApplyWriteMask(Op, Packed, DstLanes, DstElem, KMask);
      AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Res, DstLanes);
    }
  }
}

void OpDispatchBuilder::AVX512_VCVTScalar2GPR(OpcodeArgs, OpSize FPSize, bool IsUnsigned, bool Trunc) {
  const bool Is64Dst = (Op->Flags & X86Tables::DecodeFlags::FLAG_OPTION_AVX_W) != 0 && Is64BitMode;
  const OpSize DstSize = Is64Dst ? OpSize::i64Bit : OpSize::i32Bit;
  const bool IsRegMod = ((Op->ModRM >> 6) & 0b11) == 0b11;
  const bool HasER = Op->EVEX.b && IsRegMod && !Trunc;
  Ref Zero = LoadZeroVector(OpSize::i128Bit);

  ZMMQuad Src = Op->Src[0].IsGPR() ? AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, 1)
                                   : AVX512_LoadZMMMem(Op, Op->Src[0], 1, IR::OpSizeToSize(FPSize), FPSize, false, nullptr);

  CPU::AVX512CvtOp CvtOp;
  if (FPSize == OpSize::i32Bit) {
    CvtOp = Is64Dst ? (IsUnsigned ? CPU::AVX512CvtOp::F32_TO_U64 : CPU::AVX512CvtOp::F32_TO_I64)
                    : (IsUnsigned ? CPU::AVX512CvtOp::F32_TO_U32 : CPU::AVX512CvtOp::F32_TO_I32);
  } else {
    CvtOp = Is64Dst ? (IsUnsigned ? CPU::AVX512CvtOp::F64_TO_U64 : CPU::AVX512CvtOp::F64_TO_I64)
                    : (IsUnsigned ? CPU::AVX512CvtOp::F64_TO_U32 : CPU::AVX512CvtOp::F64_TO_I32);
  }

  const uint32_t Ctrl = CPU::PackAVX512FallbackControl(CPU::AVX512FallbackOp::FP_CVT, Trunc ? 1 : 0, IR::OpSizeToSize(DstSize), HasER,
                                                       Op->EVEX.LL, Op->EVEX.b && IsRegMod, true, static_cast<uint8_t>(CvtOp));
  Ref OutVec = _AVX512FallbackV128(Src.Lanes[0], Zero, Zero, Ctrl);
  Ref Val = _VExtractToGPR(OpSize::i128Bit, DstSize, OutVec, 0);
  StoreResultGPR_WithOpSize(Op, Op->Dest, Val, DstSize);
}

void OpDispatchBuilder::AVX512_VCVTGPR2Scalar(OpcodeArgs, OpSize FPSize, bool IsUnsigned) {
  const bool Is64Src = (Op->Flags & X86Tables::DecodeFlags::FLAG_OPTION_AVX_W) != 0 && Is64BitMode;
  const OpSize SrcSize = Is64Src ? OpSize::i64Bit : OpSize::i32Bit;
  const bool IsRegMod = ((Op->ModRM >> 6) & 0b11) == 0b11;
  const bool HasER = Op->EVEX.b && IsRegMod && (Op->TableInfo->Flags & X86Tables::InstFlags::FLAGS_EVEX_ALLOW_ER) != 0;
  Ref Zero = LoadZeroVector(OpSize::i128Bit);

  ZMMQuad Src1 = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, 1);
  Ref IntVal = LoadSourceGPR_WithOpSize(Op, Op->Src[1], SrcSize, Op->Flags);
  Ref IntVec = _VInsGPR(OpSize::i128Bit, SrcSize, 0, Zero, IntVal);

  CPU::AVX512CvtOp CvtOp;
  if (FPSize == OpSize::i32Bit) {
    CvtOp = Is64Src ? (IsUnsigned ? CPU::AVX512CvtOp::U64_TO_F32 : CPU::AVX512CvtOp::I64_TO_F32)
                    : (IsUnsigned ? CPU::AVX512CvtOp::U32_TO_F32 : CPU::AVX512CvtOp::I32_TO_F32);
  } else {
    CvtOp = Is64Src ? (IsUnsigned ? CPU::AVX512CvtOp::U64_TO_F64 : CPU::AVX512CvtOp::I64_TO_F64)
                    : (IsUnsigned ? CPU::AVX512CvtOp::U32_TO_F64 : CPU::AVX512CvtOp::I32_TO_F64);
  }

  const uint32_t Ctrl = CPU::PackAVX512FallbackControl(CPU::AVX512FallbackOp::FP_CVT, 0, IR::OpSizeToSize(FPSize), HasER, Op->EVEX.LL,
                                                       HasER, true, static_cast<uint8_t>(CvtOp));
  Ref OutVec = _AVX512FallbackV128(IntVec, Zero, Zero, Ctrl);
  ZMMQuad Out {};
  Out.Lanes[0] = _VInsElement(OpSize::i128Bit, FPSize, 0, 0, Src1.Lanes[0], OutVec);
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Out, 1);
}

void OpDispatchBuilder::AVX512_VCVTScalarFP2FP(OpcodeArgs, OpSize SrcSize, OpSize DstSize) {
  Ref KMask = Op->EVEX.aaa ? AVX512_LoadKReg(X86State::REG_K_0 + Op->EVEX.aaa) : nullptr;
  const bool IsRegMod = ((Op->ModRM >> 6) & 0b11) == 0b11;
  const bool HasER = Op->EVEX.b && IsRegMod && (Op->TableInfo->Flags & X86Tables::InstFlags::FLAGS_EVEX_ALLOW_ER) != 0;
  Ref Zero = LoadZeroVector(OpSize::i128Bit);

  ZMMQuad Src1 = AVX512_LoadZMMReg(Op->Src[0].Data.GPR.GPR, 1);
  ZMMQuad Src2 = Op->Src[1].IsGPR() ? AVX512_LoadZMMReg(Op->Src[1].Data.GPR.GPR, 1)
                                    : AVX512_LoadZMMMem(Op, Op->Src[1], 1, IR::OpSizeToSize(SrcSize), SrcSize, true, KMask);

  const CPU::AVX512CvtOp CvtOp = (DstSize == OpSize::i64Bit) ? CPU::AVX512CvtOp::F32_TO_F64 : CPU::AVX512CvtOp::F64_TO_F32;
  const uint32_t Ctrl = CPU::PackAVX512FallbackControl(CPU::AVX512FallbackOp::FP_CVT, 0, IR::OpSizeToSize(DstSize), HasER, Op->EVEX.LL,
                                                       Op->EVEX.b && IsRegMod, true, static_cast<uint8_t>(CvtOp));
  Ref OutVec = _AVX512FallbackV128(Src2.Lanes[0], Zero, Zero, Ctrl);
  Ref Merged = _VInsElement(OpSize::i128Bit, DstSize, 0, 0, Src1.Lanes[0], OutVec);

  if (KMask) {
    Ref Bit0 = _And(OpSize::i64Bit, KMask, Constant(1));
    Ref ElemMask = _Select(OpSize::i64Bit, OpSize::i64Bit, CondClass::NEQ, Bit0, Constant(0), Constant(~0ULL), Constant(0));
    Ref MaskVec = _VInsGPR(OpSize::i128Bit, DstSize, 0, Zero, ElemMask);
    Ref FallbackElem = Op->EVEX.z ? Zero : AVX512_LoadZMMReg(Op->Dest.Data.GPR.GPR, 1).Lanes[0];
    Ref FallbackFull = _VInsElement(OpSize::i128Bit, DstSize, 0, 0, Src1.Lanes[0], FallbackElem);
    Merged = _VBSL(OpSize::i128Bit, MaskVec, Merged, FallbackFull);
  }

  ZMMQuad Out {};
  Out.Lanes[0] = Merged;
  AVX512_StoreZMMReg(Op->Dest.Data.GPR.GPR, Out, 1);
}

#undef OpcodeArgs

} // namespace FEXCore::IR
