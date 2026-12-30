// SPDX-License-Identifier: MIT
/*
$info$
tags: frontend|x86-to-ir, opcodes|dispatcher-implementations
desc: Handles x86/64 Crypto instructions to IR
$end_info$
*/

#include "Interface/Core/X86Tables/X86Tables.h"

#include <FEXCore/Utils/LogManager.h>
#include "Interface/Core/OpcodeDispatcher.h"

#include <array>
#include <cstdint>

namespace FEXCore::IR {
class OrderedNode;

#define OpcodeArgs [[maybe_unused]] FEXCore::X86Tables::DecodedOp Op

// These lists are used for identifying an already emitted SHADataShuffle operation.
constexpr std::array Sha1RoundOps = {OP_VSHA1C, OP_VSHA1P, OP_VSHA1M};
constexpr std::array Sha1MessageOps = {OP_VSHA1SU1};

void OpDispatchBuilder::SHA1NEXTEOp(OpcodeArgs) {
  if (!CTX->HostFeatures.SupportsSHA) {
    UnimplementedOp(Op);
    return;
  }
  Ref Dest = LoadSourceFPR(Op, Op->Dest, Op->Flags);
  Ref Src = LoadSourceFPR(Op, Op->Src[0], Op->Flags);

  // Peephole: Attempt to identify this pattern:
  //   sha1rnds4 xmm1, xmm2, imm
  //   movaps xmm3, xmm1
  //   sha1nexte xmm3, xmm4
  //    OR
  //   sha1rnds4 xmm1, xmm2, imm
  //   sha1nexte xmm1, xmm4
  const Ref DestLastWrite = LastDefFollowCopy(Op->Dest);
  const Ref PrevRoundInstruction = IsSHADataShuffle(DestLastWrite, Sha1RoundOps) ? GetArgIfOp(DestLastWrite, OP_VTBL1, 0) : nullptr;

  // Peephole: Attempt to identify this pattern:
  //   sha1msg2 xmm4, xmm3
  //   sha1nexte xmm1, xmm4
  // Use the IR value that sha1msg2 wrote to xmm4 as the message, instead of loading xmm4 again.
  // This will save us a shuffle if another sha1rnds4 comes next.
  const Ref SrcLastWrite = LastDefFollowCopy(Op->Src[0]);
  if (IsSHADataShuffle(SrcLastWrite, Sha1MessageOps)) {
    Src = SrcLastWrite;
  }

  Ref Result {};
  if (CTX->HostFeatures.SupportsSVE128() && !PrevRoundInstruction) {
    auto ZeroVec = LoadZeroVector(OpSize::i128Bit);
    auto Tmp = _VInsElement(OpSize::i128Bit, OpSize::i32Bit, 3, 3, ZeroVec, Dest);
    auto Xar = _VXar(OpSize::i128Bit, OpSize::i32Bit, ZeroVec, Tmp, 2);
    Result = _VAdd(OpSize::i128Bit, OpSize::i32Bit, Src, Xar);
  } else {
    // ARMv8 SHA1 extension provides a `SHA1H` instruction which does a fixed rotate by 30.
    // This only operates on element 0 rather than element 3. We don't have the luxury of rewriting the x86 SHA algorithm to take advantage of this.
    // Move the element to zero, rotate, and then move back (Using duplicates).
    // Saves one instruction versus that path that doesn't support SHA extension.
    auto Duplicated = PrevRoundInstruction ? PrevRoundInstruction : _VDupElement(OpSize::i128Bit, OpSize::i32Bit, Dest, 3);
    auto Sha1HRotated = _VSha1H(Duplicated);
    auto RotatedNode = _VDupElement(OpSize::i128Bit, OpSize::i32Bit, Sha1HRotated, 0);
    auto Tmp = _VAdd(OpSize::i128Bit, OpSize::i32Bit, Src, RotatedNode);
    Result = _VInsElement(OpSize::i128Bit, OpSize::i32Bit, 3, 3, Src, Tmp);
  }

  StoreResult_WithAVXInsert(VectorOpType::SSE, RegClass::FPR, Op, Result);
}

void OpDispatchBuilder::SHA1MSG1Op(OpcodeArgs) {
  if (!CTX->HostFeatures.SupportsSHA) {
    UnimplementedOp(Op);
    return;
  }
  Ref Dest = LoadSourceFPR(Op, Op->Dest, Op->Flags);
  Ref Src = LoadSourceFPR(Op, Op->Src[0], Op->Flags);

  Ref NewVec = _VExtr(OpSize::i128Bit, OpSize::i64Bit, Dest, Src, 1);

  // [W0, W1, W2, W3] ^ [W2, W3, W4, W5]
  Ref Result = _VXor(OpSize::i128Bit, Dest, NewVec);

  StoreResult_WithAVXInsert(VectorOpType::SSE, RegClass::FPR, Op, Result);
}

void OpDispatchBuilder::SHA1MSG2Op(OpcodeArgs) {
  if (!CTX->HostFeatures.SupportsSHA) {
    UnimplementedOp(Op);
    return;
  }
  Ref Dest = LoadSourceFPR(Op, Op->Dest, Op->Flags);
  Ref Src = LoadSourceFPR(Op, Op->Src[0], Op->Flags);

  // ARM SHA1 mostly matches x86 semantics, except the input and outputs are both flipped from elements 0,1,2,3 to 3,2,1,0.
  auto Src1 = SHADataShuffle(Dest);

  // Peephole: Attempt to identify this pattern:
  //   sha1msg2 xmm3, xmm2
  //   sha1msg2 xmm4, xmm3
  // In this case we can elide one of the shuffles between the two instructions,
  // and just pass the result of the first one to the second.
  const Ref SrcLastWrite = LastDefFollowCopy(Op->Src[0]);
  auto Src2 = IsSHADataShuffle(SrcLastWrite, Sha1MessageOps) ? GetArgIfOp(SrcLastWrite, OP_VTBL1, 0) : SHADataShuffle(Src);

  // The result is swizzled differently than expected
  auto Result = SHADataShuffle(_VSha1SU1(Src1, Src2));

  StoreResult_WithAVXInsert(VectorOpType::SSE, RegClass::FPR, Op, Result);
}

void OpDispatchBuilder::SHA1RNDS4Op(OpcodeArgs) {
  if (!CTX->HostFeatures.SupportsSHA) {
    UnimplementedOp(Op);
    return;
  }
  const uint64_t Imm8 = Op->Src[1].Literal() & 0b11;
  Ref Dest = LoadSourceFPR(Op, Op->Dest, Op->Flags);
  Ref Src = LoadSourceFPR(Op, Op->Src[0], Op->Flags);

  Ref Result {};
  Ref ConstantVector {};
  switch (Imm8) {
  case 0:
    ConstantVector = LoadAndCacheNamedVectorConstant(OpSize::i128Bit, FEXCore::IR::NamedVectorConstant::NAMED_VECTOR_SHA1RNDS_K0);
    break;
  case 1:
    ConstantVector = LoadAndCacheNamedVectorConstant(OpSize::i128Bit, FEXCore::IR::NamedVectorConstant::NAMED_VECTOR_SHA1RNDS_K1);
    break;
  case 2:
    ConstantVector = LoadAndCacheNamedVectorConstant(OpSize::i128Bit, FEXCore::IR::NamedVectorConstant::NAMED_VECTOR_SHA1RNDS_K2);
    break;
  case 3:
    ConstantVector = LoadAndCacheNamedVectorConstant(OpSize::i128Bit, FEXCore::IR::NamedVectorConstant::NAMED_VECTOR_SHA1RNDS_K3);
    break;
  }

  const auto ZeroRegister = LoadZeroVector(OpSize::i128Bit);

  // Peephole: Attempt to identify this pattern:
  //   sha1rnds4 xmm1, xmm2, imm
  //   sha1nexte xmm2, xmm3
  //   sha1rnds4 xmm1, xmm2, imm

  // Peephole: If Dest is the shuffled result of a SHA1RNDS4, we can elide one of the shuffles between the two instructions,
  // and just pass the result of the first one to the second.
  const Ref StateLastWrite = LastDefFollowCopy(Op->Dest);
  const Ref RoundState = IsSHADataShuffle(StateLastWrite, Sha1RoundOps) ? GetArgIfOp(StateLastWrite, OP_VTBL1, 0) : SHADataShuffle(Dest);

  // Peephole: If Src is the result of a SHA1NEXTE, we can directly use the E value
  // from that instruction, instead of reconstructing it.
  const Ref SrcLastWrite = LastDefFollowCopy(Op->Src[0]);
  const Ref Sha1NextEMessage = GetArgIfOp(SrcLastWrite, OP_VINSELEMENT, 0);
  const Ref Sha1NextEMessagePlusE = GetArgIfOp(SrcLastWrite, OP_VINSELEMENT, 1);
  const Ref Sha1NextERotatedA = GetArgIfOp(GetArgIfOp(Sha1NextEMessagePlusE, OP_VADD, 1), OP_VDUPELEMENT, 0);
  const bool SrcIsSha1NextE = Sha1NextERotatedA && GetOpHeader(WrapNode(Sha1NextERotatedA))->Op == OP_VSHA1H &&
                              GetArgIfOp(Sha1NextEMessagePlusE, OP_VADD, 0) == Sha1NextEMessage;
  const Ref RoundE = SrcIsSha1NextE ? Sha1NextERotatedA : ZeroRegister;
  const Ref RoundMessage = SrcIsSha1NextE ? Sha1NextEMessage : Src;

  // Peephole: If RoundMessage is the shuffled result of a SHA1MSG2,
  // we can reuse the result from that instruction and elide a shuffle.
  const Ref RoundMessageArm =
    IsSHADataShuffle(RoundMessage, Sha1MessageOps) ? GetArgIfOp(RoundMessage, OP_VTBL1, 0) : SHADataShuffle(RoundMessage);
  const Ref RoundMessagePlusK = _VAdd(OpSize::i128Bit, OpSize::i32Bit, RoundMessageArm, ConstantVector);

  switch (Imm8) {
  case 0: Result = SHADataShuffle(_VSha1C(RoundState, RoundE, RoundMessagePlusK)); break;
  case 2: Result = SHADataShuffle(_VSha1M(RoundState, RoundE, RoundMessagePlusK)); break;
  case 1:
  case 3: Result = SHADataShuffle(_VSha1P(RoundState, RoundE, RoundMessagePlusK)); break;
  }

  StoreResult_WithAVXInsert(VectorOpType::SSE, RegClass::FPR, Op, Result);
}

void OpDispatchBuilder::SHA256MSG1Op(OpcodeArgs) {
  if (!CTX->HostFeatures.SupportsSHA) {
    UnimplementedOp(Op);
    return;
  }
  Ref Dest = LoadSourceFPR(Op, Op->Dest, Op->Flags);
  Ref Src = LoadSourceFPR(Op, Op->Src[0], Op->Flags);

  auto Result = _VSha256U0(Dest, Src);

  StoreResult_WithAVXInsert(VectorOpType::SSE, RegClass::FPR, Op, Result);
}

void OpDispatchBuilder::SHA256MSG2Op(OpcodeArgs) {
  if (!CTX->HostFeatures.SupportsSHA) {
    UnimplementedOp(Op);
    return;
  }
  Ref Dest = LoadSourceFPR(Op, Op->Dest, Op->Flags);
  Ref Src = LoadSourceFPR(Op, Op->Src[0], Op->Flags);

  auto Src1 = _VExtr(OpSize::i128Bit, OpSize::i32Bit, Dest, Dest, 3);
  auto DupDst = _VDupElement(OpSize::i128Bit, OpSize::i32Bit, Dest, 3);
  auto Src2 = _VZip2(OpSize::i128Bit, OpSize::i64Bit, DupDst, Src);

  auto Result = _VSha256U1(Src1, Src2);

  StoreResult_WithAVXInsert(VectorOpType::SSE, RegClass::FPR, Op, Result);
}

void OpDispatchBuilder::SHA256RNDS2Op(OpcodeArgs) {
  if (!CTX->HostFeatures.SupportsSHA) {
    UnimplementedOp(Op);
    return;
  }
  auto shuffle_abcd = [this](Ref Src1, Ref Src2) -> Ref {
    // Generates a suitable SHA256 `abcd` configuration from x86 format.
    auto Tmp = _VZip2(OpSize::i128Bit, OpSize::i64Bit, Src2, Src1);
    return _VRev64(OpSize::i128Bit, OpSize::i32Bit, Tmp);
  };

  auto shuffle_efgh = [this](Ref Src1, Ref Src2) -> Ref {
    // Generates a suitable SHA256 `efgh` configuration from x86 format.
    auto Tmp = _VZip(OpSize::i128Bit, OpSize::i64Bit, Src2, Src1);
    return _VRev64(OpSize::i128Bit, OpSize::i32Bit, Tmp);
  };

  // Peephole: Attempt to identify this pattern:
  //   sha256rnds2 xmm1, xmm2
  //   pshufd xmm0, xmm0, 0xe (or psrldq xmm0, 8)
  //   sha256rnds2 xmm2, xmm1
  // This is an idiom used by various crypto libraries (OpenSSL etc).
  // Since the ARM64 SHA256 instructions compute all four rounds,
  // we can elide the second SHA256RNDS2 and the key shuffle.
  // Since this matching is done on IR nodes, this is somewhat fragile,
  // since changes to the translation of the constitiuent instructions
  // would break the pattern.
  //
  // NB: xmm1 and xmm2 are used here as examples, but note that
  // xmm0 is hardcoded as the key register in SHA256RNDS2.

  if (Op->Dest.IsGPR() && Op->Src[0].IsGPR()) {
    // xmm1 in our example above.
    const auto X = Op->Src[0].Data.GPR.GPR - X86State::REG_XMM_0;
    // xmm2 in our example above.
    const auto Y = Op->Dest.Data.GPR.GPR - X86State::REG_XMM_0;

    const int KeyIndex = FPR0Index;
    const int XIndex = FPR0Index + X;
    const int YIndex = FPR0Index + Y;

    // It is helpful to remember that the current Op
    // is the "second" SHA256RNDS2 in the example, so we are looking
    // backwards to find the rest of the pattern.
    const Ref XLastWritten = RegCache.LastDef[XIndex];
    const auto XLastWrittenIndex = RegCache.LastDefIndex[XIndex];
    const Ref KeyLastWritten = RegCache.LastDef[KeyIndex];
    // xmm0 and X must have been written to in in this block.
    if (!XLastWritten || !KeyLastWritten) {
      goto no_peephole;
    }

    // True if no instruction wrote Y after the first SHA256RNDS2.
    const bool YUnchanged = !RegCache.LastDef[YIndex] || RegCache.LastDefIndex[YIndex] < XLastWrittenIndex;
    // True if the key shift is after the first SHA256RNDS2, and no instruction wrote XMM0 afterwards.
    const bool KeyUnchanged = RegCache.LastDefIndex[KeyIndex] > XLastWrittenIndex &&
                              (!RegCache.PrevDef[KeyIndex] || RegCache.PrevDefIndex[KeyIndex] < XLastWrittenIndex);
    if (!YUnchanged || !KeyUnchanged) {
      goto no_peephole;
    }

    // Now make sure that the op that wrote the key is what we expect.
    // This should match the translation of a `pshufd xmm0, xmm0, 0xe` or `psrldq xmm0, 8` instruction.
    const auto KeyShift = GetOpHeader(WrapNode(KeyLastWritten));
    const bool IsVExtr = KeyShift->Op == OP_VEXTR && KeyShift->Size == OpSize::i128Bit;
    if (!IsVExtr) {
      goto no_peephole;
    }

    // Compute shift in bytes, since pshufd and psrldq use different element sizes.
    const auto ShiftInBytes = KeyShift->C<IR::IROp_VExtr>()->Index * IR::OpSizeToSize(KeyShift->ElementSize);
    const bool IsKeyShift = ShiftInBytes == 8 && IsValueLoadRegister(KeyShift->C<IR::IROp_VExtr>()->VectorUpper, RegClass::FPR, 0);
    if (!IsKeyShift) {
      goto no_peephole;
    }

    // Now check that the rest of the OPs match the pattern.
    const Ref FirstZip = GetArgIfOp(XLastWritten, OP_VREV64, 0);
    // A and B are the SHA256H and SHA256H2 output of the first SHA256RNDS2 instruction
    const Ref A = GetArgIfOp(FirstZip, OP_VZIP2, 1);
    const Ref B = GetArgIfOp(FirstZip, OP_VZIP2, 0);
    // Figure out based on A what the source of the first SHA256RNDS2 was.
    const Ref FirstSrc = GetArgIfOp(GetArgIfOp(GetArgIfOp(A, OP_VSHA256H, 0), OP_VREV64, 0), OP_VZIP2, 0);
    // True if X holds the result of the first SHA256RNDS2, and its source register was Y.
    const bool IsFirstResult = FirstSrc && IsValueLoadRegister(WrapNode(FirstSrc), RegClass::FPR, Y);
    if (!IsFirstResult) {
      goto no_peephole;
    }

    // The pattern matched, so we can elide the second SHA256RNDS2,
    // and instead use the result of the first pair of SHA256H and SHA256H2 instructions
    // to populate the final result.
    StoreResult_WithAVXInsert(VectorOpType::SSE, RegClass::FPR, Op, shuffle_efgh(A, B));
    return;
  }

no_peephole:
  Ref Dest = LoadSourceFPR(Op, Op->Dest, Op->Flags);
  Ref Src = LoadSourceFPR(Op, Op->Src[0], Op->Flags);
  // Hardcoded to XMM0
  auto XMM0 = LoadXMMRegister(0);

  auto ABCD = shuffle_abcd(Dest, Src);
  auto EFGH = shuffle_efgh(Dest, Src);

  // x86 uses only the lower 64 bits of the key for two rounds.
  // ARM64 does four rounds, so in order to support the peephole optimization,
  // we use the full key always.
  auto A = _VSha256H(ABCD, EFGH, XMM0);
  auto B = _VSha256H2(EFGH, ABCD, XMM0);
  auto Result = shuffle_abcd(A, B);

  StoreResult_WithAVXInsert(VectorOpType::SSE, RegClass::FPR, Op, Result);
}

void OpDispatchBuilder::VSHA512MSG1Op(OpcodeArgs) {
  if (!CTX->HostFeatures.SupportsSHA512) {
    UnimplementedOp(Op);
    return;
  }

  Ref DestLow, DestHigh, Src, ResLow, ResHigh;

  // ignored, In[4]
  Src = LoadSourceFPR_WithOpSize(Op, Op->Src[0], OpSize::i128Bit, Op->Flags);

  if (CTX->HostFeatures.SupportsSVE256()) {
    // In[3], In[2], In[1], In[0]
    auto Dest = LoadSourceFPR_WithOpSize(Op, Op->Dest, OpSize::i256Bit, Op->Flags);

    // In[1], In[0]
    DestLow = Dest;

    // In[3], In[2]
    DestHigh = _VDupElement(OpSize::i256Bit, OpSize::i128Bit, Dest, 1);
  } else {
    // In[3], In[2], In[1], In[0]
    auto Dest = AVX128_LoadSource_WithOpSize(Op, Op->Dest, Op->Flags, true);

    // In[1], In[0]
    DestLow = Dest.Low;

    // In[3], In[2]
    DestHigh = Dest.High;
  }

  // Out[1], Out[0] = (In[1], In[0]) + S0(In[2], In[1])
  ResLow = _VSha512U0(DestLow, DestHigh);

  // Out[3], Out[2] = (In[3], In[2]) + S0(In[4], In[3])
  ResHigh = _VSha512U0(DestHigh, Src);

  if (CTX->HostFeatures.SupportsSVE256()) {
    // Out[3], Out[2], Out[1], Out[0]
    auto Result = _VInsElement(OpSize::i256Bit, OpSize::i128Bit, 1, 0, ResLow, ResHigh);

    StoreResultFPR_WithOpSize(Op, Op->Dest, Result, OpSize::i256Bit);
  } else {
    // Out[3], Out[2], Out[1], Out[0]
    RefPair Result {.Low = ResLow, .High = ResHigh};

    AVX128_StoreResult_WithOpSize(Op, Op->Dest, Result);
  }
}

void OpDispatchBuilder::VSHA512MSG2Op(OpcodeArgs) {
  if (!CTX->HostFeatures.SupportsSHA512) {
    UnimplementedOp(Op);
    return;
  }

  Ref DestLow, DestHigh, SrcHigh, ResLow, ResHigh;

  if (CTX->HostFeatures.SupportsSVE256()) {
    // In[1], In[0], ignored, ignored
    auto Src = LoadSourceFPR_WithOpSize(Op, Op->Src[0], OpSize::i256Bit, Op->Flags);

    // In[1], In[0]
    SrcHigh = _VDupElement(OpSize::i256Bit, OpSize::i128Bit, Src, 1);

    // In[5], In[4], In[3], In[2]
    auto Dest = LoadSourceFPR_WithOpSize(Op, Op->Dest, OpSize::i256Bit, Op->Flags);

    // In[3], In[2]
    DestLow = Dest;

    // In[5], In[4]
    DestHigh = _VDupElement(OpSize::i256Bit, OpSize::i128Bit, Dest, 1);
  } else {
    // In[1], In[0], ignored, ignored
    auto Src = AVX128_LoadSource_WithOpSize(Op, Op->Src[0], Op->Flags, true);

    // In[1], In[0]
    SrcHigh = Src.High;

    // In[5], In[4], In[3], In[2]
    auto Dest = AVX128_LoadSource_WithOpSize(Op, Op->Dest, Op->Flags, true);

    // In[3], In[2]
    DestLow = Dest.Low;

    // In[5], In[4]
    DestHigh = Dest.High;
  }

  auto Zeros = LoadZeroVector(OpSize::i128Bit);

  // Out[1], Out[0] = (In[3], In[2]) + S1(In[1], In[0]) + 0
  ResLow = _VSha512U1(DestLow, SrcHigh, Zeros);

  // Out[3], Out[2] = (In[5], In[4]) + S1(Out[1], Out[0]) + 0
  ResHigh = _VSha512U1(DestHigh, ResLow, Zeros);

  if (CTX->HostFeatures.SupportsSVE256()) {
    // Out[3], Out[2], Out[1], Out[0]
    auto Result = _VInsElement(OpSize::i256Bit, OpSize::i128Bit, 1, 0, ResLow, ResHigh);

    StoreResultFPR_WithOpSize(Op, Op->Dest, Result, OpSize::i256Bit);
  } else {
    // Out[3], Out[2], Out[1], Out[0]
    RefPair Result {.Low = ResLow, .High = ResHigh};

    AVX128_StoreResult_WithOpSize(Op, Op->Dest, Result);
  }
}

void OpDispatchBuilder::VSHA512RNDS2Op(OpcodeArgs) {
  if (!CTX->HostFeatures.SupportsSHA512) {
    UnimplementedOp(Op);
    return;
  }

  Ref BA_init, FE_init, DC_init, HG_init;
  if (CTX->HostFeatures.SupportsSVE256()) {
    auto HGDC_init = LoadSourceFPR_WithOpSize(Op, Op->Dest, OpSize::i256Bit, Op->Flags);
    HG_init = HGDC_init;
    DC_init = _VDupElement(OpSize::i256Bit, OpSize::i128Bit, HGDC_init, 1);
    auto FEBA_init = LoadSourceFPR_WithOpSize(Op, Op->Src[1], OpSize::i256Bit, Op->Flags);
    FE_init = FEBA_init;
    BA_init = _VDupElement(OpSize::i256Bit, OpSize::i128Bit, FEBA_init, 1);
  } else {
    auto HGDC_init = AVX128_LoadSource_WithOpSize(Op, Op->Dest, Op->Flags, true);
    HG_init = HGDC_init.Low;
    DC_init = HGDC_init.High;
    auto FEBA_init = AVX128_LoadSource_WithOpSize(Op, Op->Src[1], Op->Flags, true);
    FE_init = FEBA_init.Low;
    BA_init = FEBA_init.High;
  }
  auto KeyXY = LoadSourceFPR_WithOpSize(Op, Op->Src[0], OpSize::i128Bit, Op->Flags);

  // Shuffle inputs from x86 to Arm arrangement.
  auto AB_init = _VExtr(OpSize::i128Bit, OpSize::i64Bit, BA_init, BA_init, 1);
  auto CD_init = _VExtr(OpSize::i128Bit, OpSize::i64Bit, DC_init, DC_init, 1);
  auto GH_init = _VExtr(OpSize::i128Bit, OpSize::i64Bit, HG_init, HG_init, 1);
  auto DE_init = _VInsElement(OpSize::i128Bit, OpSize::i64Bit, 1, 1, DC_init, FE_init);
  auto FG_init = _VInsElement(OpSize::i128Bit, OpSize::i64Bit, 1, 1, FE_init, HG_init);
  auto KeyYX = _VExtr(OpSize::i128Bit, OpSize::i64Bit, KeyXY, KeyXY, 1);

  // Core computation; see also section K10.2.1 in the Arm A-profile ARM release N.a.
  // Reference code for how this is all put together: https://godbolt.org/z/sjWPvTvr8
  Ref Vd, Ve, Vk, Vna, Vma, Vnb, Vmb;
  Vd = GH_init;
  Vk = KeyYX;
  Vna = FG_init;
  Vma = DE_init;
  Vnb = CD_init;
  Vmb = AB_init;
  Vd = _VAdd(OpSize::i128Bit, OpSize::i64Bit, Vd, Vk);
  Vd = _VSha512H(Vd, Vna, Vma);
  Ve = _VAdd(OpSize::i128Bit, OpSize::i64Bit, Vnb, Vd);
  Vd = _VSha512H2(Vd, Vnb, Vmb);
  auto AB_res = Vd;
  auto EF_res = Ve;

  // Shuffle outputs from Arm to x86 arrangement.
  auto FE_res = _VExtr(OpSize::i128Bit, OpSize::i64Bit, EF_res, EF_res, 1);
  auto BA_res = _VExtr(OpSize::i128Bit, OpSize::i64Bit, AB_res, AB_res, 1);

  if (CTX->HostFeatures.SupportsSVE256()) {
    auto FEBA_res = _VInsElement(OpSize::i256Bit, OpSize::i128Bit, 1, 0, FE_res, BA_res);
    StoreResultFPR_WithOpSize(Op, Op->Dest, FEBA_res, OpSize::i256Bit);
  } else {
    RefPair FEBA_res {.Low = FE_res, .High = BA_res};
    AVX128_StoreResult_WithOpSize(Op, Op->Dest, FEBA_res);
  }
}

void OpDispatchBuilder::AESImcOp(OpcodeArgs, bool IsAVX) {
  if (!CTX->HostFeatures.SupportsAES) {
    UnimplementedOp(Op);
    return;
  }
  Ref Src = LoadSourceFPR(Op, Op->Src[0], Op->Flags);
  Ref Result = _VAESImc(Src);

  if (IsAVX) {
    StoreResultFPR(Op, Result);
  } else {
    StoreResult_WithAVXInsert(VectorOpType::SSE, RegClass::FPR, Op, Result);
  }
}

void OpDispatchBuilder::AESEncOp(OpcodeArgs) {
  if (!CTX->HostFeatures.SupportsAES) {
    UnimplementedOp(Op);
    return;
  }
  Ref Dest = LoadSourceFPR(Op, Op->Dest, Op->Flags);
  Ref Src = LoadSourceFPR(Op, Op->Src[0], Op->Flags);
  Ref Result = _VAESEnc(OpSize::i128Bit, Dest, Src, LoadZeroVector(OpSize::i128Bit));
  StoreResult_WithAVXInsert(VectorOpType::SSE, RegClass::FPR, Op, Result);
}

void OpDispatchBuilder::VAESEncOp(OpcodeArgs) {
  const auto DstSize = OpSizeFromDst(Op);
  const auto Is256Bit = DstSize == OpSize::i256Bit;

  Ref State = LoadSourceFPR(Op, Op->Src[0], Op->Flags);
  Ref Key = LoadSourceFPR(Op, Op->Src[1], Op->Flags);
  Ref ZeroVec = LoadZeroVector(DstSize);

  Ref Result {};
  if (Is256Bit) {
    // TODO: Handle as one operation once vixl supports it.
    auto UpperState = _VDupElement(DstSize, OpSize::i128Bit, State, 1);
    auto UpperKey = _VDupElement(DstSize, OpSize::i128Bit, Key, 1);

    auto Lower = _VAESEnc(OpSize::i128Bit, State, Key, ZeroVec);
    auto Upper = _VAESEnc(OpSize::i128Bit, UpperState, UpperKey, ZeroVec);

    Result = _VInsElement(DstSize, OpSize::i128Bit, 1, 0, Lower, Upper);
  } else {
    Result = _VAESEnc(DstSize, State, Key, ZeroVec);
  }

  StoreResultFPR(Op, Result);
}

void OpDispatchBuilder::AESEncLastOp(OpcodeArgs) {
  if (!CTX->HostFeatures.SupportsAES) {
    UnimplementedOp(Op);
    return;
  }
  Ref Dest = LoadSourceFPR(Op, Op->Dest, Op->Flags);
  Ref Src = LoadSourceFPR(Op, Op->Src[0], Op->Flags);
  Ref Result = _VAESEncLast(OpSize::i128Bit, Dest, Src, LoadZeroVector(OpSize::i128Bit));
  StoreResult_WithAVXInsert(VectorOpType::SSE, RegClass::FPR, Op, Result);
}

void OpDispatchBuilder::VAESEncLastOp(OpcodeArgs) {
  const auto DstSize = OpSizeFromDst(Op);
  const auto Is256Bit = DstSize == OpSize::i256Bit;

  Ref State = LoadSourceFPR(Op, Op->Src[0], Op->Flags);
  Ref Key = LoadSourceFPR(Op, Op->Src[1], Op->Flags);
  Ref ZeroVec = LoadZeroVector(DstSize);

  Ref Result {};
  if (Is256Bit) {
    // TODO: Handle as one operation once vixl supports it.
    auto UpperState = _VDupElement(DstSize, OpSize::i128Bit, State, 1);
    auto UpperKey = _VDupElement(DstSize, OpSize::i128Bit, Key, 1);

    auto Lower = _VAESEncLast(OpSize::i128Bit, State, Key, ZeroVec);
    auto Upper = _VAESEncLast(OpSize::i128Bit, UpperState, UpperKey, ZeroVec);

    Result = _VInsElement(DstSize, OpSize::i128Bit, 1, 0, Lower, Upper);
  } else {
    Result = _VAESEncLast(DstSize, State, Key, ZeroVec);
  }

  StoreResultFPR(Op, Result);
}

void OpDispatchBuilder::AESDecOp(OpcodeArgs) {
  if (!CTX->HostFeatures.SupportsAES) {
    UnimplementedOp(Op);
    return;
  }
  Ref Dest = LoadSourceFPR(Op, Op->Dest, Op->Flags);
  Ref Src = LoadSourceFPR(Op, Op->Src[0], Op->Flags);
  Ref Result = _VAESDec(OpSize::i128Bit, Dest, Src, LoadZeroVector(OpSize::i128Bit));
  StoreResult_WithAVXInsert(VectorOpType::SSE, RegClass::FPR, Op, Result);
}

void OpDispatchBuilder::VAESDecOp(OpcodeArgs) {
  const auto DstSize = OpSizeFromDst(Op);
  const auto Is256Bit = DstSize == OpSize::i256Bit;

  Ref State = LoadSourceFPR(Op, Op->Src[0], Op->Flags);
  Ref Key = LoadSourceFPR(Op, Op->Src[1], Op->Flags);
  Ref ZeroVec = LoadZeroVector(DstSize);

  Ref Result {};
  if (Is256Bit) {
    // TODO: Handle as one operation once vixl supports it.
    auto UpperState = _VDupElement(DstSize, OpSize::i128Bit, State, 1);
    auto UpperKey = _VDupElement(DstSize, OpSize::i128Bit, Key, 1);

    auto Lower = _VAESDec(OpSize::i128Bit, State, Key, ZeroVec);
    auto Upper = _VAESDec(OpSize::i128Bit, UpperState, UpperKey, ZeroVec);

    Result = _VInsElement(DstSize, OpSize::i128Bit, 1, 0, Lower, Upper);
  } else {
    Result = _VAESDec(DstSize, State, Key, ZeroVec);
  }

  StoreResultFPR(Op, Result);
}

void OpDispatchBuilder::AESDecLastOp(OpcodeArgs) {
  if (!CTX->HostFeatures.SupportsAES) {
    UnimplementedOp(Op);
    return;
  }
  Ref Dest = LoadSourceFPR(Op, Op->Dest, Op->Flags);
  Ref Src = LoadSourceFPR(Op, Op->Src[0], Op->Flags);
  Ref Result = _VAESDecLast(OpSize::i128Bit, Dest, Src, LoadZeroVector(OpSize::i128Bit));
  StoreResult_WithAVXInsert(VectorOpType::SSE, RegClass::FPR, Op, Result);
}

void OpDispatchBuilder::VAESDecLastOp(OpcodeArgs) {
  const auto DstSize = OpSizeFromDst(Op);
  const auto Is256Bit = DstSize == OpSize::i256Bit;

  Ref State = LoadSourceFPR(Op, Op->Src[0], Op->Flags);
  Ref Key = LoadSourceFPR(Op, Op->Src[1], Op->Flags);
  Ref ZeroVec = LoadZeroVector(DstSize);

  Ref Result {};
  if (Is256Bit) {
    // TODO: Handle as one operation once vixl supports it.
    auto UpperState = _VDupElement(DstSize, OpSize::i128Bit, State, 1);
    auto UpperKey = _VDupElement(DstSize, OpSize::i128Bit, Key, 1);

    auto Lower = _VAESDecLast(OpSize::i128Bit, State, Key, ZeroVec);
    auto Upper = _VAESDecLast(OpSize::i128Bit, UpperState, UpperKey, ZeroVec);

    Result = _VInsElement(DstSize, OpSize::i128Bit, 1, 0, Lower, Upper);
  } else {
    Result = _VAESDecLast(DstSize, State, Key, ZeroVec);
  }

  StoreResultFPR(Op, Result);
}

Ref OpDispatchBuilder::AESKeyGenAssistImpl(OpcodeArgs) {
  Ref Src = LoadSourceFPR(Op, Op->Src[0], Op->Flags);
  const uint64_t RCON = Op->Src[1].Literal();

  auto KeyGenSwizzle = LoadAndCacheNamedVectorConstant(OpSize::i128Bit, NAMED_VECTOR_AESKEYGENASSIST_SWIZZLE);
  return _VAESKeyGenAssist(Src, KeyGenSwizzle, LoadZeroVector(OpSize::i128Bit), RCON);
}

void OpDispatchBuilder::AESKeyGenAssist(OpcodeArgs, bool IsAVX) {
  if (!CTX->HostFeatures.SupportsAES) {
    UnimplementedOp(Op);
    return;
  }

  Ref Result = AESKeyGenAssistImpl(Op);

  if (IsAVX) {
    StoreResultFPR(Op, Result);
  } else {
    StoreResult_WithAVXInsert(VectorOpType::SSE, RegClass::FPR, Op, Result);
  }
}

void OpDispatchBuilder::PCLMULQDQOp(OpcodeArgs) {
  if (!CTX->HostFeatures.SupportsPMULL_128Bit) {
    UnimplementedOp(Op);
    return;
  }
  Ref Dest = LoadSourceFPR(Op, Op->Dest, Op->Flags);
  Ref Src = LoadSourceFPR(Op, Op->Src[0], Op->Flags);
  const auto Selector = static_cast<uint8_t>(Op->Src[1].Literal());

  auto Result = _PCLMUL(OpSize::i128Bit, Dest, Src, Selector & 0b1'0001);
  StoreResult_WithAVXInsert(VectorOpType::SSE, RegClass::FPR, Op, Result);
}

void OpDispatchBuilder::VPCLMULQDQOp(OpcodeArgs) {
  if (!CTX->HostFeatures.SupportsPMULL_128Bit) {
    UnimplementedOp(Op);
    return;
  }
  const auto DstSize = OpSizeFromDst(Op);

  Ref Src1 = LoadSourceFPR(Op, Op->Src[0], Op->Flags);
  Ref Src2 = LoadSourceFPR(Op, Op->Src[1], Op->Flags);
  const auto Selector = static_cast<uint8_t>(Op->Src[2].Literal());

  Ref Res = _PCLMUL(DstSize, Src1, Src2, Selector & 0b1'0001);
  StoreResultFPR(Op, Res);
}

} // namespace FEXCore::IR
