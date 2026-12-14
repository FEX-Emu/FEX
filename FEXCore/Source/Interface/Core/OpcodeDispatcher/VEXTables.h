// SPDX-License-Identifier: MIT
#pragma once
#include "Interface/Core/OpcodeDispatcher.h"

namespace FEXCore::IR {
#define OPD(map_select, pp, opcode) (((map_select - 1) << 10) | (pp << 8) | (opcode))
constexpr DispatchTableEntry OpDispatch_VEXTable[] = {
  {OPD(2, 0b00, 0xF2), 1, &OpDispatchBuilder::ANDNBMIOp}, {OPD(2, 0b00, 0xF5), 1, &OpDispatchBuilder::BZHI},
  {OPD(2, 0b10, 0xF5), 1, &OpDispatchBuilder::PEXT},      {OPD(2, 0b11, 0xF5), 1, &OpDispatchBuilder::PDEP},
  {OPD(2, 0b11, 0xF6), 1, &OpDispatchBuilder::MULX},      {OPD(2, 0b00, 0xF7), 1, &OpDispatchBuilder::BEXTRBMIOp},
  {OPD(2, 0b01, 0xF7), 1, &OpDispatchBuilder::BMI2Shift}, {OPD(2, 0b10, 0xF7), 1, &OpDispatchBuilder::BMI2Shift},
  {OPD(2, 0b11, 0xF7), 1, &OpDispatchBuilder::BMI2Shift},

  {OPD(3, 0b11, 0xF0), 1, &OpDispatchBuilder::RORX},

  // AVX-512 VEX-encoded opmask instructions
  {OPD(1, 0b00, 0x41), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::AVX512_KBinary, 0, false>}, // KANDW/Q
  {OPD(1, 0b01, 0x41), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::AVX512_KBinary, 0, true>},  // KANDB/D
  {OPD(1, 0b00, 0x42), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::AVX512_KBinary, 1, false>}, // KANDNW/Q
  {OPD(1, 0b01, 0x42), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::AVX512_KBinary, 1, true>},  // KANDNB/D
  {OPD(1, 0b00, 0x44), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::AVX512_KNOT, false>},       // KNOTW/Q
  {OPD(1, 0b01, 0x44), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::AVX512_KNOT, true>},        // KNOTB/D
  {OPD(1, 0b00, 0x45), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::AVX512_KBinary, 2, false>}, // KORW/Q
  {OPD(1, 0b01, 0x45), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::AVX512_KBinary, 2, true>},  // KORB/D
  {OPD(1, 0b00, 0x46), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::AVX512_KBinary, 4, false>}, // KXNORW/Q
  {OPD(1, 0b01, 0x46), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::AVX512_KBinary, 4, true>},  // KXNORB/D
  {OPD(1, 0b00, 0x47), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::AVX512_KBinary, 3, false>}, // KXORW/Q
  {OPD(1, 0b01, 0x47), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::AVX512_KBinary, 3, true>},  // KXORB/D
  {OPD(1, 0b00, 0x4A), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::AVX512_KBinary, 5, false>}, // KADDW/Q
  {OPD(1, 0b01, 0x4A), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::AVX512_KBinary, 5, true>},  // KADDB/D
  {OPD(1, 0b00, 0x4B), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::AVX512_KUNPCK, false>},     // KUNPCKWD/DQ
  {OPD(1, 0b01, 0x4B), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::AVX512_KUNPCK, true>},      // KUNPCKBW

  {OPD(1, 0b00, 0x90), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::AVX512_KMOV, 0, false>}, // KMOVW/Q k, k/m
  {OPD(1, 0b01, 0x90), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::AVX512_KMOV, 0, true>},  // KMOVB/D k, k/m
  {OPD(1, 0b00, 0x91), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::AVX512_KMOV, 1, false>}, // KMOVW/Q m, k
  {OPD(1, 0b01, 0x91), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::AVX512_KMOV, 1, true>},  // KMOVB/D m, k
  {OPD(1, 0b00, 0x92), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::AVX512_KMOV, 2, false>}, // KMOVW k, r32
  {OPD(1, 0b01, 0x92), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::AVX512_KMOV, 2, true>},  // KMOVB k, r32
  {OPD(1, 0b11, 0x92), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::AVX512_KMOV, 4, true>},  // KMOVD/Q k, r32/r64
  {OPD(1, 0b00, 0x93), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::AVX512_KMOV, 3, false>}, // KMOVW r32, k
  {OPD(1, 0b01, 0x93), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::AVX512_KMOV, 3, true>},  // KMOVB r32, k
  {OPD(1, 0b11, 0x93), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::AVX512_KMOV, 5, true>},  // KMOVD/Q r32/r64, k

  {OPD(1, 0b00, 0x98), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::AVX512_KTest, false, false>}, // KORTESTW/Q
  {OPD(1, 0b01, 0x98), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::AVX512_KTest, false, true>},  // KORTESTB/D
  {OPD(1, 0b00, 0x99), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::AVX512_KTest, true, false>},  // KTESTW/Q
  {OPD(1, 0b01, 0x99), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::AVX512_KTest, true, true>},   // KTESTB/D

  {OPD(3, 0b01, 0x30), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::AVX512_KSHIFT, false, false>}, // KSHIFTRB/W
  {OPD(3, 0b01, 0x31), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::AVX512_KSHIFT, false, true>},  // KSHIFTRD/Q
  {OPD(3, 0b01, 0x32), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::AVX512_KSHIFT, true, false>},  // KSHIFTLB/W
  {OPD(3, 0b01, 0x33), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::AVX512_KSHIFT, true, true>},   // KSHIFTLD/Q
};
#undef OPD

#define OPD(group, pp, opcode) (((group - X86Tables::InstType::TYPE_VEX_GROUP_12) << 4) | (pp << 3) | (opcode))
constexpr DispatchTableEntry OpDispatch_VEXGroupTable[] = {
  {OPD(X86Tables::InstType::TYPE_VEX_GROUP_17, 0, 0b001), 1, &OpDispatchBuilder::BLSRBMIOp},
  {OPD(X86Tables::InstType::TYPE_VEX_GROUP_17, 0, 0b010), 1, &OpDispatchBuilder::BLSMSKBMIOp},
  {OPD(X86Tables::InstType::TYPE_VEX_GROUP_17, 0, 0b011), 1, &OpDispatchBuilder::BLSIBMIOp},
};
#undef OPD

} // namespace FEXCore::IR
