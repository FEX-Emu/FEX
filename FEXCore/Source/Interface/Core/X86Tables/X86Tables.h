// SPDX-License-Identifier: MIT
/*
$info$
tags: frontend|x86-tables
$end_info$
*/

#pragma once

#include <FEXCore/Utils/EnumUtils.h>
#include <FEXCore/Utils/LogManager.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>

namespace FEXCore::IR {
class OpDispatchBuilder;
}

namespace FEXCore::X86Tables {
struct X86InstInfo;

namespace DecodeFlags {
  constexpr uint32_t FLAG_OPERAND_SIZE = (1 << 0);
  constexpr uint32_t FLAG_ADDRESS_SIZE = (1 << 1);
  constexpr uint32_t FLAG_LOCK = (1 << 2);
  constexpr uint32_t FLAG_LEGACY_PREFIX = (1 << 3);
  constexpr uint32_t FLAG_REX_PREFIX = (1 << 4);
  constexpr uint32_t FLAG_VSIB_BYTE = (1 << 5);
  constexpr uint32_t FLAG_OPTION_AVX_W = (1 << 6);
  constexpr uint32_t FLAG_REX_WIDENING = (1 << 7);
  constexpr uint32_t FLAG_REX_XGPR_B = (1 << 8);
  constexpr uint32_t FLAG_REX_XGPR_X = (1 << 9);
  constexpr uint32_t FLAG_REX_XGPR_R = (1 << 10);
  constexpr uint32_t FLAG_NO_PREFIX = (0b000 << 11);
  constexpr uint32_t FLAG_ES_PREFIX = (0b001 << 11);
  constexpr uint32_t FLAG_CS_PREFIX = (0b010 << 11);
  constexpr uint32_t FLAG_SS_PREFIX = (0b011 << 11);
  constexpr uint32_t FLAG_DS_PREFIX = (0b100 << 11);
  constexpr uint32_t FLAG_FS_PREFIX = (0b101 << 11);
  constexpr uint32_t FLAG_GS_PREFIX = (0b110 << 11);
  constexpr uint32_t FLAG_SEGMENTS = (0b111 << 11);
  constexpr uint32_t FLAG_FORCE_TSO = (1 << 14);
  constexpr uint32_t FLAG_DECODED_MODRM = (1 << 15);
  constexpr uint32_t FLAG_DECODED_SIB = (1 << 16);
  constexpr uint32_t FLAG_REP_PREFIX = (1 << 17);
  constexpr uint32_t FLAG_REPNE_PREFIX = (1 << 18);
  // Size flags
  constexpr uint32_t FLAG_SIZE_DST_OFF = 19;
  constexpr uint32_t FLAG_SIZE_SRC_OFF = FLAG_SIZE_DST_OFF + 3;
  constexpr uint32_t SIZE_MASK = 0b111;
  constexpr uint32_t SIZE_DEF = 0b000; // This should be invalid past decoding
  constexpr uint32_t SIZE_8BIT = 0b001;
  constexpr uint32_t SIZE_16BIT = 0b010;
  constexpr uint32_t SIZE_32BIT = 0b011;
  constexpr uint32_t SIZE_64BIT = 0b100;
  constexpr uint32_t SIZE_128BIT = 0b101;
  constexpr uint32_t SIZE_256BIT = 0b110;
  constexpr uint32_t SIZE_512BIT = 0b111;

  constexpr uint32_t FLAG_OPADDR_OFF = (FLAG_SIZE_SRC_OFF + 3);
  constexpr uint32_t FLAG_OPADDR_STACKSIZE = 4; // Two level deep stack
  constexpr uint32_t FLAG_OPADDR_FLAG_SIZE = 2;
  constexpr uint32_t FLAG_OPADDR_MASK = (((1 << FLAG_OPADDR_STACKSIZE) - 1) << FLAG_OPADDR_OFF);

  // 00 = NONE
  constexpr uint32_t FLAG_OPERAND_SIZE_LAST = 0b01;
  constexpr uint32_t FLAG_WIDENING_SIZE_LAST = 0b10;

  constexpr uint32_t GetSizeDstFlags(uint32_t Flags) {
    return (Flags >> FLAG_SIZE_DST_OFF) & SIZE_MASK;
  }
  constexpr uint32_t GetSizeSrcFlags(uint32_t Flags) {
    return (Flags >> FLAG_SIZE_SRC_OFF) & SIZE_MASK;
  }

  constexpr uint32_t GenSizeDstSize(uint32_t Size) {
    return Size << FLAG_SIZE_DST_OFF;
  }
  constexpr uint32_t GenSizeSrcSize(uint32_t Size) {
    return Size << FLAG_SIZE_SRC_OFF;
  }

  constexpr uint32_t GetOpAddr(uint32_t Flags, uint32_t Index) {
    return (((Flags & FLAG_OPADDR_MASK) >> FLAG_OPADDR_OFF) >> (Index * 2)) & ((1 << FLAG_OPADDR_FLAG_SIZE) - 1);
  }

  inline void PushOpAddr(uint32_t* Flags, uint32_t Flag) {
    uint32_t TmpFlags = *Flags;
    uint32_t BottomOfStack = ((TmpFlags & FLAG_OPADDR_MASK) >> FLAG_OPADDR_OFF) & ((1 << FLAG_OPADDR_FLAG_SIZE) - 1);

    TmpFlags &= ~(FLAG_OPADDR_MASK);
    TmpFlags |= (BottomOfStack << (FLAG_OPADDR_OFF + FLAG_OPADDR_FLAG_SIZE)) | (Flag << FLAG_OPADDR_OFF);

    *Flags = TmpFlags;
  }

  inline void PopOpAddrIf(uint32_t* Flags, uint32_t Flag) {
    uint32_t TmpFlags = *Flags;
    uint32_t BottomOfStack = ((TmpFlags & FLAG_OPADDR_MASK) >> FLAG_OPADDR_OFF) & ((1 << FLAG_OPADDR_FLAG_SIZE) - 1);

    // Only pop the stack if the bottom flag is the one we care about
    // Necessary for escape prefixes that overlap regular prefixes
    if (BottomOfStack != Flag) {
      return;
    }

    uint32_t TopOfStack = ((TmpFlags & FLAG_OPADDR_MASK) >> (FLAG_OPADDR_OFF + FLAG_OPADDR_FLAG_SIZE)) & ((1 << FLAG_OPADDR_FLAG_SIZE) - 1);

    TmpFlags &= ~(FLAG_OPADDR_MASK);
    TmpFlags |= (TopOfStack << FLAG_OPADDR_OFF);

    *Flags = TmpFlags;
  }

} // namespace DecodeFlags

struct DecodedOperand {
  enum class OpType : uint8_t {
    Nothing,
    GPR,
    GPRDirect,
    GPRIndirect,
    GPRIndirectRelocation,
    RIPRelative,
    RIPRelativeRelocation,
    Literal,
    LiteralRelocation,
    LiteralPatchable,
    SIB,
    SIBRelocation
  };

  bool IsNone() const {
    return Type == OpType::Nothing;
  }
  bool IsGPR() const {
    return Type == OpType::GPR;
  }
  bool IsGPRDirect() const {
    return Type == OpType::GPRDirect;
  }
  bool IsGPRIndirect() const {
    return Type == OpType::GPRIndirect;
  }
  bool IsGPRIndirectRelocation() const {
    return Type == OpType::GPRIndirectRelocation;
  }
  bool IsRIPRelative() const {
    return Type == OpType::RIPRelative;
  }
  bool IsRIPRelativeRelocation() const {
    return Type == OpType::RIPRelativeRelocation;
  }
  bool IsLiteral() const {
    return Type == OpType::Literal;
  }
  bool IsLiteralRelocation() const {
    return Type == OpType::LiteralRelocation;
  }
  bool IsLiteralPatchable() const {
    return Type == OpType::LiteralPatchable;
  }
  bool IsSIB() const {
    return Type == OpType::SIB;
  }
  bool IsSIBRelocation() const {
    return Type == OpType::SIBRelocation;
  }

  uint64_t Literal() const {
    LOGMAN_THROW_A_FMT(IsLiteral() || IsLiteralPatchable(), "Precondition: must be a literal");
    return Data.Literal.Value;
  }

  union TypeUnion {
    struct GPRType {
      bool HighBits;
      uint8_t GPR;
      auto operator<=>(const GPRType&) const = default;
    } GPR;

    struct {
      int64_t Displacement;
      uint8_t GPR;
      bool PatchableDisp;
      uint8_t DispOffset;
    } GPRIndirect; // Shared with GPRIndirectRelocation

    struct {
      int64_t Value;
      bool PatchableDisp;
      uint8_t DispOffset;
    } RIPLiteral; // Shared with RIPLiteralRelocation

    struct LiteralType {
      uint64_t Value;
      uint8_t Size;
    } Literal;

    struct {
      int64_t EntrypointOffset;
    } LiteralRelocation;

    struct {
      uint64_t Value;
      uint8_t Size;
      uint8_t FieldOffset;
      uint8_t Width;
    } LiteralPatchable;
    struct {
      int64_t Offset;
      uint8_t Scale;
      uint8_t Index; // ~0 invalid
      uint8_t Base;  // ~0 invalid
      bool PatchableDisp;
      uint8_t DispOffset;
    } SIB; // Shared with SIBRelocation
  };

  TypeUnion Data;
  OpType Type;
};

union EVEXDecoded {
  uint8_t Hex {};
  struct {
    uint8_t aaa    : 3; // Opmask register index (k0..k7)
    uint8_t z      : 1; // Zeroing-masking (1) vs merging-masking (0)
    uint8_t b      : 1; // Broadcast (mem) or SAE/ER (reg)
    uint8_t LL     : 2; // Vector length (0=128, 1=256, 2=512) or Rounding Mode (when b=1 && ER)
    uint8_t IsEVEX : 1; // 1 if decoded from EVEX prefix
  };
};

struct DecodedInst {
  uint64_t PC;

  DecodedOperand Dest;
  DecodedOperand Src[3];

  // Constains the dispatcher handler pointer
  const X86InstInfo* TableInfo;

  uint32_t Flags;
  uint16_t OP;
  uint8_t OPRaw;

  uint8_t ModRM;
  uint8_t SIB;
  uint8_t InstSize;
  int8_t REXIndex;
  EVEXDecoded EVEX;
};

union ModRMDecoded {
  uint8_t Hex {};
  struct {
    uint8_t rm  : 3;
    uint8_t reg : 3;
    uint8_t mod : 2;
  };
};

union SIBDecoded {
  uint8_t Hex {};
  struct {
    uint8_t base  : 3;
    uint8_t index : 3;
    uint8_t scale : 2;
  };
};

enum InstType {
  TYPE_UNKNOWN,
  TYPE_LEGACY_PREFIX,
  TYPE_PREFIX,
  TYPE_REX_PREFIX,
  TYPE_SECONDARY_TABLE_PREFIX,
  TYPE_X87_TABLE_PREFIX,
  TYPE_VEX_TABLE_PREFIX,
  TYPE_INST,
  TYPE_X87 = TYPE_INST,
  TYPE_INVALID,
  TYPE_UNIMPLEMENTED,
  TYPE_COPY_OTHER,
  // Changes `X86InstInfo::OpcodeDispatcher` member to use the `Indirect` version.
  // Points to a 2 member array of X86InstInfo to choose instruction description based on executing bitness.
  TYPE_ARCH_DISPATCHER,

  // Must be in order
  // Groups 1, 1a, 2, 3, 4, 5, 11 are for the primary op table
  // Groups 6, 7, 8, 9, 10, 12, 13, 14, 15, 16, 17, p are for the secondary op table
  TYPE_GROUP_1,
  TYPE_GROUP_1A,
  TYPE_GROUP_2,
  TYPE_GROUP_3,
  TYPE_GROUP_4,
  TYPE_GROUP_5,
  TYPE_GROUP_11,

  // Must be in order
  // Groups 6-p Are for the secondary op table
  TYPE_GROUP_6,
  TYPE_GROUP_7,
  TYPE_GROUP_8,
  TYPE_GROUP_9,
  TYPE_GROUP_10,
  TYPE_GROUP_12,
  TYPE_GROUP_13,
  TYPE_GROUP_14,
  TYPE_GROUP_15,
  TYPE_GROUP_16,
  TYPE_GROUP_17,
  TYPE_GROUP_P,

  // The secondary op extension table allows further extensions
  // Group 7 allows additional extensions to this table
  TYPE_SECOND_GROUP_MODRM,

  TYPE_VEX_GROUP_12,
  TYPE_VEX_GROUP_13,
  TYPE_VEX_GROUP_14,
  TYPE_VEX_GROUP_15,
  TYPE_VEX_GROUP_17,

  TYPE_EVEX_GROUP_12,
  TYPE_EVEX_GROUP_13,
  TYPE_EVEX_GROUP_14,

  TYPE_GROUP_EVEX,

  // Exists in the table but isn't decoded correctly
  TYPE_UNDEC = TYPE_INVALID,
  TYPE_MMX = TYPE_INVALID,
  TYPE_PRIV = TYPE_INVALID,
  TYPE_0F38_TABLE = TYPE_INVALID,
  TYPE_0F3A_TABLE = TYPE_INVALID,
  TYPE_3DNOW_TABLE = TYPE_INVALID,
};

namespace InstFlags {

  using InstFlagType = uint64_t;

  constexpr InstFlagType FLAGS_NONE = 0;
  // The secondary Opcode Map uses prefix bytes to overlay more instruction
  // But some instructions need to ignore this overlay and consume these prefixes.
  constexpr InstFlagType FLAGS_NO_OVERLAY = (1ULL << 0);
  // Some instructions partially ignore overlay
  // Ignore OpSize (0x66) in this case
  constexpr InstFlagType FLAGS_NO_OVERLAY66 = (1ULL << 1);
  constexpr InstFlagType FLAGS_DEBUG_MEM_ACCESS = (1ULL << 2);
  // Only SEXT if the instruction is operating in 64bit operand size
  constexpr InstFlagType FLAGS_SRC_SEXT64BIT = (1ULL << 3);
  constexpr InstFlagType FLAGS_BLOCK_END = (1ULL << 4);
  constexpr InstFlagType FLAGS_SETS_RIP = (1ULL << 5);

  constexpr InstFlagType FLAGS_DISPLACE_SIZE_MUL_2 = (1ULL << 6);
  constexpr InstFlagType FLAGS_DISPLACE_SIZE_DIV_2 = (1ULL << 7);
  constexpr InstFlagType FLAGS_SRC_SEXT = (1ULL << 8);
  constexpr InstFlagType FLAGS_MEM_OFFSET = (1ULL << 9);

  // Enables XMM based subflags
  // Current reserved range for this SF is [10, 15]
  constexpr InstFlagType FLAGS_XMM_FLAGS = (1ULL << 10);

  // X87 flags aliased to XMM flags selection
  // Allows X87 instruction table that is abusing the flag for 64BIT selection to work
  constexpr InstFlagType FLAGS_X87_FLAGS = (1ULL << 10);

  // Non-XMM subflags
  constexpr InstFlagType FLAGS_SF_REX_IN_BYTE = (1ULL << 11);
  // subflag [15:12] unused

  // XMM subflags
  constexpr InstFlagType FLAGS_SF_UNUSED = (1ULL << 11); // No assigned behavior yet
  constexpr InstFlagType FLAGS_SF_DST_GPR = (1ULL << 12);
  constexpr InstFlagType FLAGS_SF_SRC_GPR = (1ULL << 13);
  constexpr InstFlagType FLAGS_SF_MMX_DST = (1ULL << 14);
  constexpr InstFlagType FLAGS_SF_MMX_SRC = (1ULL << 15);
  constexpr InstFlagType FLAGS_SF_MMX = FLAGS_SF_MMX_DST | FLAGS_SF_MMX_SRC;

  // Enables MODRM specific subflags
  // Current reserved range for this SF is [14, 17]
  constexpr InstFlagType FLAGS_MODRM = (1ULL << 16);

  // With ModRM SF flag enabled
  // Direction of ModRM. Dst ^ Src
  // Set means destination is rm bits
  // Unset means src is rm bits
  constexpr InstFlagType FLAGS_SF_MOD_DST = (1ULL << 17);

  // If the instruction is restricted to mem or reg only
  // 0b00 = Regular ModRM support
  // 0b01 = Memory accesses only
  // 0b10 = Register accesses only
  // 0b11 = <Reserved>
  constexpr InstFlagType FLAGS_SF_MOD_MEM_ONLY = (1ULL << 18);
  constexpr InstFlagType FLAGS_SF_MOD_REG_ONLY = (1ULL << 19);

  constexpr InstFlagType FLAGS_SF_MOD_ZERO_REG = (1ULL << 20);

  // x87
  constexpr InstFlagType FLAGS_POP = (1ULL << 21);

  // Whether or not the instruction has a VEX prefix for the dest, first, or second source.
  constexpr InstFlagType FLAGS_VEX_SRC_MASK = (0b11ULL << 22);
  constexpr InstFlagType FLAGS_VEX_NO_OPERAND = (0b00ULL << 22);
  constexpr InstFlagType FLAGS_VEX_DST = (0b01ULL << 22);
  constexpr InstFlagType FLAGS_VEX_1ST_SRC = (0b10ULL << 22);
  constexpr InstFlagType FLAGS_VEX_2ND_SRC = (0b11ULL << 22);
  // Whether or not the instruction has a VSIB byte
  constexpr InstFlagType FLAGS_VEX_VSIB = (1ULL << 24);
  constexpr InstFlagType FLAGS_VEX_L_IGNORE = (1ULL << 25);
  constexpr InstFlagType FLAGS_VEX_L_0 = (1ULL << 26);
  constexpr InstFlagType FLAGS_VEX_L_1 = (1ULL << 27);

  constexpr InstFlagType FLAGS_REX_W_0 = (1ULL << 28);
  constexpr InstFlagType FLAGS_REX_W_1 = (1ULL << 29);

  constexpr InstFlagType FLAGS_CALL = (1ULL << 30);
  constexpr InstFlagType FLAGS_SUPPORTS_LOCK = (1ULL << 31);
  constexpr InstFlagType FLAGS_LITERAL_PATCHABLE = (1ULL << 32);
  constexpr InstFlagType FLAGS_NO_PREFIX_ORDER = (1ULL << 33);

  // Opmask register operand flags (used by both VEX K* and EVEX mask instructions)
  constexpr InstFlagType FLAGS_SF_DST_KREG = (1ULL << 34);
  constexpr InstFlagType FLAGS_SF_SRC_KREG = (1ULL << 35);
  constexpr InstFlagType FLAGS_SF_VEX_KREG = (1ULL << 36);

  // EVEX compressed disp8*N tuple type (4 bits: [40..37])
  constexpr InstFlagType FLAGS_EVEX_TUPLE_OFF = 37;
  constexpr InstFlagType FLAGS_EVEX_TUPLE_MASK = (0xFULL << FLAGS_EVEX_TUPLE_OFF);

  enum EVEXTuple : uint8_t {
    EVEX_TUPLE_1 = 0,       // Scale = 1 (byte or no memory)
    EVEX_TUPLE_2 = 1,       // Scale = 2 (word)
    EVEX_TUPLE_4 = 2,       // Scale = 4 (dword / T1S_32)
    EVEX_TUPLE_8 = 3,       // Scale = 8 (qword / T1S_64 / T1F_64 / T2_32)
    EVEX_TUPLE_16 = 4,      // Scale = 16 (Mem128 / T4_32 / T2_64)
    EVEX_TUPLE_32 = 5,      // Scale = 32 (T8_32 / T4_64)
    EVEX_TUPLE_FV_32 = 6,   // Full Vector 32-bit: b ? 4 : (16 << LL)
    EVEX_TUPLE_FV_64 = 7,   // Full Vector 64-bit: b ? 8 : (16 << LL)
    EVEX_TUPLE_HV_32 = 8,   // Half Vector 32-bit: b ? 4 : (8 << LL)
    EVEX_TUPLE_FVM = 9,     // Full Vector Mem (no broadcast): 16 << LL
    EVEX_TUPLE_HVM = 10,    // Half Vector Mem: 8 << LL
    EVEX_TUPLE_QVM = 11,    // Quarter Vector Mem: 4 << LL
    EVEX_TUPLE_OVM = 12,    // Eighth Vector Mem: 2 << LL
    EVEX_TUPLE_MOVDDUP = 13,// MOVDDUP: LL==0 ? 8 : (16 << LL)
  };

  constexpr InstFlagType GenFlagsEVEXTuple(EVEXTuple Tuple) {
    return static_cast<InstFlagType>(Tuple) << FLAGS_EVEX_TUPLE_OFF;
  }

  constexpr EVEXTuple GetEVEXTuple(InstFlagType Flags) {
    return static_cast<EVEXTuple>((Flags & FLAGS_EVEX_TUPLE_MASK) >> FLAGS_EVEX_TUPLE_OFF);
  }

  constexpr uint8_t GetEVEXDisp8Scale(InstFlagType Flags, uint8_t LL, bool b) {
    switch (GetEVEXTuple(Flags)) {
    case EVEX_TUPLE_1: return 1;
    case EVEX_TUPLE_2: return 2;
    case EVEX_TUPLE_4: return 4;
    case EVEX_TUPLE_8: return 8;
    case EVEX_TUPLE_16: return 16;
    case EVEX_TUPLE_32: return 32;
    case EVEX_TUPLE_FV_32: return b ? 4 : static_cast<uint8_t>(16u << LL);
    case EVEX_TUPLE_FV_64: return b ? 8 : static_cast<uint8_t>(16u << LL);
    case EVEX_TUPLE_HV_32: return b ? 4 : static_cast<uint8_t>(8u << LL);
    case EVEX_TUPLE_FVM: return static_cast<uint8_t>(16u << LL);
    case EVEX_TUPLE_HVM: return static_cast<uint8_t>(8u << LL);
    case EVEX_TUPLE_QVM: return static_cast<uint8_t>(4u << LL);
    case EVEX_TUPLE_OVM: return static_cast<uint8_t>(2u << LL);
    case EVEX_TUPLE_MOVDDUP: return LL == 0 ? 8 : static_cast<uint8_t>(16u << LL);
    default: return 1;
    }
  }

  // EVEX encoding and validation flags (bits [51..41])
  constexpr InstFlagType FLAGS_EVEX_ALLOW_B = (1ULL << 41);
  constexpr InstFlagType FLAGS_EVEX_ALLOW_ER = (1ULL << 42);
  constexpr InstFlagType FLAGS_EVEX_ALLOW_SAE = (1ULL << 43);
  constexpr InstFlagType FLAGS_EVEX_NO_ZEROING = (1ULL << 44);
  constexpr InstFlagType FLAGS_EVEX_NO_MASK = (1ULL << 45);
  constexpr InstFlagType FLAGS_EVEX_MUST_MASK = (1ULL << 46);
  constexpr InstFlagType FLAGS_EVEX_SCALAR = (1ULL << 47);
  constexpr InstFlagType FLAGS_EVEX_VL_128_ONLY = (1ULL << 48);
  constexpr InstFlagType FLAGS_EVEX_VL_256_512 = (1ULL << 49);
  constexpr InstFlagType FLAGS_EVEX_VL_512_ONLY = (1ULL << 50);
  constexpr InstFlagType FLAGS_EVEX_VVVV_REG_ONLY = (1ULL << 51);

  // Flags [57..52]: Undefined
  // Flags [60..58]: Dst size
  constexpr InstFlagType FLAGS_SIZE_DST_OFF = 58;
  // Flags [63..61]: Src size
  constexpr InstFlagType FLAGS_SIZE_SRC_OFF = FLAGS_SIZE_DST_OFF + 3;

  constexpr InstFlagType SIZE_MASK = 0b111;
  constexpr InstFlagType SIZE_DEF = 0b000;
  constexpr InstFlagType SIZE_8BIT = 0b001;
  constexpr InstFlagType SIZE_16BIT = 0b010;
  constexpr InstFlagType SIZE_32BIT = 0b011;
  constexpr InstFlagType SIZE_64BIT = 0b100;
  constexpr InstFlagType SIZE_128BIT = 0b101;
  constexpr InstFlagType SIZE_256BIT = 0b110;
  constexpr InstFlagType SIZE_64BITDEF = 0b111; // Default mode is 64bit instead of typical 32bit

  constexpr InstFlagType GetSizeDstFlags(InstFlagType Flags) {
    return (Flags >> FLAGS_SIZE_DST_OFF) & SIZE_MASK;
  }
  constexpr InstFlagType GetSizeSrcFlags(InstFlagType Flags) {
    return (Flags >> FLAGS_SIZE_SRC_OFF) & SIZE_MASK;
  }

  constexpr InstFlagType GenFlagsDstSize(InstFlagType Size) {
    return Size << FLAGS_SIZE_DST_OFF;
  }
  constexpr InstFlagType GenFlagsSrcSize(InstFlagType Size) {
    return Size << FLAGS_SIZE_SRC_OFF;
  }
  constexpr InstFlagType GenFlagsSameSize(InstFlagType Size) {
    return (Size << FLAGS_SIZE_DST_OFF) | (Size << FLAGS_SIZE_SRC_OFF);
  }
  constexpr InstFlagType GenFlagsSizes(InstFlagType Dest, InstFlagType Src) {
    return (Dest << FLAGS_SIZE_DST_OFF) | (Src << FLAGS_SIZE_SRC_OFF);
  }

// If it has an xmm subflag
#define HAS_XMM_SUBFLAG(x, flag) \
  (((x) & (FEXCore::X86Tables::InstFlags::FLAGS_XMM_FLAGS | (flag))) == (FEXCore::X86Tables::InstFlags::FLAGS_XMM_FLAGS | (flag)))

// If it has non-xmm subflag
#define HAS_NON_XMM_SUBFLAG(x, flag) (((x) & (FEXCore::X86Tables::InstFlags::FLAGS_XMM_FLAGS | (flag))) == (flag))
} // namespace InstFlags

constexpr uint8_t OpToIndex(uint8_t Op) {
  switch (Op) {
  // Group 1
  case 0x80: return 0;
  case 0x81: return 1;
  case 0x82: return 2;
  case 0x83: return 3;
  // Group 2
  case 0xC0: return 0;
  case 0xC1: return 1;
  case 0xD0: return 2;
  case 0xD1: return 3;
  case 0xD2: return 4;
  case 0xD3: return 5;
  // Group 3
  case 0xF6: return 0;
  case 0xF7: return 1;
  // Group 4
  case 0xFE: return 0;
  // Group 5
  case 0xFF: return 0;
  // Group 11
  case 0xC6: return 0;
  case 0xC7: return 1;
  }
  return 0;
}

using DecodedOp = const DecodedInst*;
using OpDispatchPtr = void (IR::OpDispatchBuilder::*)(DecodedOp);

union OpDispatchPtrWrapper {
  OpDispatchPtr OpDispatch;
  const struct X86InstInfo* Indirect;
};

struct X86InstInfo {
  const char* Name;
  InstType Type;
  InstFlags::InstFlagType Flags; ///< Must be larger than InstFlags enum
  uint8_t MoreBytes;
  OpDispatchPtrWrapper OpcodeDispatcher;

  bool operator==(const X86InstInfo& b) const {
    if (strcmp(Name, b.Name) != 0 || Type != b.Type || Flags != b.Flags || MoreBytes != b.MoreBytes) {
      return false;
    }

    // We don't care if the opcode dispatcher differs
    return true;
  }
  bool operator!=(const X86InstInfo& b) const {
    return !operator==(b);
  }
};

static_assert(std::is_trivially_copyable_v<X86InstInfo>);

constexpr size_t MAX_PRIMARY_TABLE_SIZE = 256;
constexpr size_t MAX_SECOND_TABLE_SIZE = 256;
constexpr size_t MAX_REP_MOD_TABLE_SIZE = 256;
constexpr size_t MAX_REPNE_MOD_TABLE_SIZE = 256;
constexpr size_t MAX_OPSIZE_MOD_TABLE_SIZE = 256;
// 6 (groups) | 6 (max indexes) | 8 ops = 0b111'111'111 = 9 bits
constexpr size_t MAX_INST_GROUP_TABLE_SIZE = 512;
// 12 (groups) | 3(max indexes) | 8 ops = 0b1111'11'111 = 9 bits
constexpr size_t MAX_INST_SECOND_GROUP_TABLE_SIZE = 512;
constexpr size_t MAX_X87_TABLE_SIZE = 1 << 11;
constexpr size_t MAX_SECOND_MODRM_TABLE_SIZE = 40;
// (3 bit prefixes) | 8 bit opcode
constexpr size_t MAX_0F_38_TABLE_SIZE = (1 << 11);
// 1 REX | 1 prefixes | 8 bit opcode
constexpr size_t MAX_0F_3A_TABLE_SIZE = (1 << 11);
constexpr size_t MAX_3DNOW_TABLE_SIZE = 256;
// VEX
// map_select(2 bits for now) | vex.pp (2 bits) | opcode (8bit)
constexpr size_t MAX_VEX_TABLE_SIZE = (1 << 13);
// VEX group ops
// group select (3 bits for now) | ModRM opcode (3 bits)
constexpr size_t MAX_VEX_GROUP_TABLE_SIZE = (1 << 7);
// EVEX
// (mm - 1) (2 bits) | EVEX.W (1 bit) | EVEX.pp (2 bits) | opcode (8 bits)
constexpr size_t MAX_EVEX_TABLE_SIZE = (1 << 13);
// EVEX group ops (0x71, 0x72, 0x73)
// group select (2 bits) | EVEX.W (1 bit) | ModRM.reg (3 bits)
constexpr size_t MAX_EVEX_GROUP_TABLE_SIZE = (1 << 6);

extern const std::array<X86InstInfo, MAX_PRIMARY_TABLE_SIZE> BaseOps;
extern const std::array<X86InstInfo, MAX_SECOND_TABLE_SIZE> SecondBaseOps;
extern const std::array<X86InstInfo, MAX_REP_MOD_TABLE_SIZE> RepModOps;
extern const std::array<X86InstInfo, MAX_REPNE_MOD_TABLE_SIZE> RepNEModOps;
extern const std::array<X86InstInfo, MAX_OPSIZE_MOD_TABLE_SIZE> OpSizeModOps;

extern const std::array<X86InstInfo, MAX_INST_GROUP_TABLE_SIZE> PrimaryInstGroupOps;
extern const std::array<X86InstInfo, MAX_INST_SECOND_GROUP_TABLE_SIZE> SecondInstGroupOps;
extern const std::array<X86InstInfo, MAX_SECOND_MODRM_TABLE_SIZE> SecondModRMTableOps;
extern const std::array<X86InstInfo, MAX_X87_TABLE_SIZE> X87F80Ops;
extern const std::array<X86InstInfo, MAX_X87_TABLE_SIZE> X87F64Ops;
extern const std::array<X86InstInfo, MAX_3DNOW_TABLE_SIZE> DDDNowOps;
extern const std::array<X86InstInfo, MAX_0F_38_TABLE_SIZE> H0F38TableOps;
extern const std::array<X86InstInfo, MAX_0F_3A_TABLE_SIZE> H0F3ATableOps;

// VEX
extern const std::array<X86InstInfo, MAX_VEX_TABLE_SIZE> VEXTableOps;
extern const std::array<X86InstInfo, MAX_VEX_GROUP_TABLE_SIZE> VEXTableGroupOps;

extern const std::array<X86InstInfo, MAX_VEX_TABLE_SIZE> VEXTableOps_AVX128;
extern const std::array<X86InstInfo, MAX_VEX_GROUP_TABLE_SIZE> VEXTableGroupOps_AVX128;

// EVEX
extern const std::array<X86InstInfo, MAX_EVEX_TABLE_SIZE> EVEXTableOps;
extern const std::array<X86InstInfo, MAX_EVEX_GROUP_TABLE_SIZE> EVEXTableGroupOps;

template<typename OpcodeType>
struct X86TablesInfoStruct {
  OpcodeType first;
  uint8_t second;
  X86InstInfo Info;
};
using U8U8InfoStruct = X86TablesInfoStruct<uint8_t>;
using U16U8InfoStruct = X86TablesInfoStruct<uint16_t>;

template<typename OpcodeType>
constexpr static inline void GenerateTable(X86InstInfo* FinalTable, const X86TablesInfoStruct<OpcodeType>* LocalTable, size_t TableSize) {
  for (size_t j = 0; j < TableSize; ++j) {
    const X86TablesInfoStruct<OpcodeType>& Op = LocalTable[j];
    auto OpNum = Op.first;
    const X86InstInfo& Info = Op.Info;
    for (uint32_t i = 0; i < Op.second; ++i) {
      if (FinalTable[OpNum + i].Type != TYPE_UNKNOWN) {
        LOGMAN_MSG_A_FMT("Duplicate Entry {}->{}", FinalTable[OpNum + i].Name, Info.Name);
      }
      if (FinalTable[OpNum + i].OpcodeDispatcher.OpDispatch) {
        LOGMAN_MSG_A_FMT("Already installed an OpcodeDispatcher for 0x{:x}", OpNum + i);
      }
      FinalTable[OpNum + i] = Info;
    }
  }
};

template<typename OpcodeType>
constexpr static inline void GenerateTableWithCopy(X86InstInfo* FinalTable, const X86TablesInfoStruct<OpcodeType>* LocalTable,
                                                   size_t TableSize, const X86InstInfo* OtherLocal) {
  for (size_t j = 0; j < TableSize; ++j) {
    const X86TablesInfoStruct<OpcodeType>& Op = LocalTable[j];
    auto OpNum = Op.first;
    const X86InstInfo& Info = Op.Info;
    for (uint32_t i = 0; i < Op.second; ++i) {
      if (FinalTable[OpNum + i].Type != TYPE_UNKNOWN) {
        LOGMAN_MSG_A_FMT("Duplicate Entry {}->{}", FinalTable[OpNum + i].Name, Info.Name);
      }
      if (Info.Type == TYPE_COPY_OTHER) {
        FinalTable[OpNum + i] = OtherLocal[OpNum + i];
      } else {
        FinalTable[OpNum + i] = Info;
      }
    }
  }
};

template<typename OpcodeType>
constexpr static inline void GenerateX87Table(X86InstInfo* FinalTable, const X86TablesInfoStruct<OpcodeType>* LocalTable, size_t TableSize) {
  for (size_t j = 0; j < TableSize; ++j) {
    const X86TablesInfoStruct<OpcodeType>& Op = LocalTable[j];
    auto OpNum = Op.first;
    const X86InstInfo& Info = Op.Info;
    for (uint32_t i = 0; i < Op.second; ++i) {
      if (FinalTable[OpNum + i].Type != TYPE_UNKNOWN) {
        LOGMAN_MSG_A_FMT("Duplicate Entry {}->{}", FinalTable[OpNum + i].Name, Info.Name);
      }
      if ((OpNum & 0b11'000'000) == 0b11'000'000) {
        // If the mod field is 0b11 then it is a regular op
        FinalTable[OpNum + i] = Info;
      } else {
        // If the mod field is !0b11 then this instruction is duplicated through the whole mod [0b00, 0b10] range
        // and the modrm.rm space because that is used part of the instruction encoding
        if ((OpNum & 0b11'000'000) != 0) {
          ERROR_AND_DIE_FMT("Only support mod field of zero in this path");
        }
        for (uint16_t mod = 0b00'000'000; mod < 0b11'000'000; mod += 0b01'000'000) {
          for (uint16_t rm = 0b000; rm < 0b1'000; ++rm) {
            FinalTable[(OpNum | mod | rm) + i] = Info;
          }
        }
      }
    }
  }
};

FEX_DEFINE_ENUM_FMT_PASSTHROUGH(FEXCore::X86Tables::DecodedOperand::OpType);

} // namespace FEXCore::X86Tables
