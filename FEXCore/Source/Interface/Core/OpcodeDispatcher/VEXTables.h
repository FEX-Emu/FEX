// SPDX-License-Identifier: MIT
#pragma once
#include "Interface/Core/OpcodeDispatcher.h"

namespace FEXCore::IR {
#define OPD(map_select, pp, opcode) (((map_select - 1) << 10) | (pp << 8) | (opcode))
constexpr DispatchTableEntry OpDispatch_VEXTable[] = {
  {OPD(2, 0b11, 0xCB), 1, &OpDispatchBuilder::VSHA512RNDS2Op},
  {OPD(2, 0b11, 0xCC), 1, &OpDispatchBuilder::VSHA512MSG1Op},
  {OPD(2, 0b11, 0xCD), 1, &OpDispatchBuilder::VSHA512MSG2Op},

  {OPD(2, 0b01, 0xE0), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::CMPccXADDOp, 0x0>}, // CMPOXADD
  {OPD(2, 0b01, 0xE1), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::CMPccXADDOp, 0x1>}, // CMPNOXADD
  {OPD(2, 0b01, 0xE2), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::CMPccXADDOp, 0x2>}, // CMPBXADD (or CMPNAEXADD)
  {OPD(2, 0b01, 0xE3), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::CMPccXADDOp, 0x3>}, // CMPNBXADD (or CMPAEXADD)
  {OPD(2, 0b01, 0xE4), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::CMPccXADDOp, 0x4>}, // CMPZXADD
  {OPD(2, 0b01, 0xE5), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::CMPccXADDOp, 0x5>}, // CMPNZXADD
  {OPD(2, 0b01, 0xE6), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::CMPccXADDOp, 0x6>}, // CMPBEXADD (or CMPNAXADD)
  {OPD(2, 0b01, 0xE7), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::CMPccXADDOp, 0x7>}, // CMPNBEXADD (or CMPAXADD)
  {OPD(2, 0b01, 0xE8), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::CMPccXADDOp, 0x8>}, // CMPSXADD
  {OPD(2, 0b01, 0xE9), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::CMPccXADDOp, 0x9>}, // CMPNSXADD
  {OPD(2, 0b01, 0xEA), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::CMPccXADDOp, 0xA>}, // CMPPXADD
  {OPD(2, 0b01, 0xEB), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::CMPccXADDOp, 0xB>}, // CMPNPXADD
  {OPD(2, 0b01, 0xEC), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::CMPccXADDOp, 0xC>}, // CMPLXADD (or CMPNGEXADD)
  {OPD(2, 0b01, 0xED), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::CMPccXADDOp, 0xD>}, // CMPNLXADD (or CMPGEXADD)
  {OPD(2, 0b01, 0xEE), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::CMPccXADDOp, 0xE>}, // CMPLEXADD (or CMPNGXADD)
  {OPD(2, 0b01, 0xEF), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::CMPccXADDOp, 0xF>}, // CMPNLEXADD (or CMPGXADD)

  {OPD(2, 0b00, 0xF2), 1, &OpDispatchBuilder::ANDNBMIOp},
  {OPD(2, 0b00, 0xF5), 1, &OpDispatchBuilder::BZHI},
  {OPD(2, 0b10, 0xF5), 1, &OpDispatchBuilder::PEXT},
  {OPD(2, 0b11, 0xF5), 1, &OpDispatchBuilder::PDEP},
  {OPD(2, 0b11, 0xF6), 1, &OpDispatchBuilder::MULX},
  {OPD(2, 0b00, 0xF7), 1, &OpDispatchBuilder::BEXTRBMIOp},
  {OPD(2, 0b01, 0xF7), 1, &OpDispatchBuilder::BMI2Shift},
  {OPD(2, 0b10, 0xF7), 1, &OpDispatchBuilder::BMI2Shift},
  {OPD(2, 0b11, 0xF7), 1, &OpDispatchBuilder::BMI2Shift},

  {OPD(3, 0b11, 0xF0), 1, &OpDispatchBuilder::RORX},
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
