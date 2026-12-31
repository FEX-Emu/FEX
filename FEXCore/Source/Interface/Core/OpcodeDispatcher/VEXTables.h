// SPDX-License-Identifier: MIT
#pragma once
#include "Interface/Core/OpcodeDispatcher.h"

namespace FEXCore::IR {
using namespace X86Tables;
#define OPD(map_select, pp, opcode) ((map_select << 10) | (pp << 8) | (opcode))
constexpr DispatchTableEntry OpDispatch_VEXTable[] = {
  {OPD(VEX_TABLE_MAP_2, 0b11, 0xCB), 1, &OpDispatchBuilder::VSHA512RNDS2Op},
  {OPD(VEX_TABLE_MAP_2, 0b11, 0xCC), 1, &OpDispatchBuilder::VSHA512MSG1Op},
  {OPD(VEX_TABLE_MAP_2, 0b11, 0xCD), 1, &OpDispatchBuilder::VSHA512MSG2Op},

  {OPD(VEX_TABLE_MAP_2, 0b01, 0xE0), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::CMPccXADDOp, 0x0>}, // CMPOXADD
  {OPD(VEX_TABLE_MAP_2, 0b01, 0xE1), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::CMPccXADDOp, 0x1>}, // CMPNOXADD
  {OPD(VEX_TABLE_MAP_2, 0b01, 0xE2), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::CMPccXADDOp, 0x2>}, // CMPBXADD (or CMPNAEXADD)
  {OPD(VEX_TABLE_MAP_2, 0b01, 0xE3), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::CMPccXADDOp, 0x3>}, // CMPNBXADD (or CMPAEXADD)
  {OPD(VEX_TABLE_MAP_2, 0b01, 0xE4), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::CMPccXADDOp, 0x4>}, // CMPZXADD
  {OPD(VEX_TABLE_MAP_2, 0b01, 0xE5), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::CMPccXADDOp, 0x5>}, // CMPNZXADD
  {OPD(VEX_TABLE_MAP_2, 0b01, 0xE6), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::CMPccXADDOp, 0x6>}, // CMPBEXADD (or CMPNAXADD)
  {OPD(VEX_TABLE_MAP_2, 0b01, 0xE7), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::CMPccXADDOp, 0x7>}, // CMPNBEXADD (or CMPAXADD)
  {OPD(VEX_TABLE_MAP_2, 0b01, 0xE8), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::CMPccXADDOp, 0x8>}, // CMPSXADD
  {OPD(VEX_TABLE_MAP_2, 0b01, 0xE9), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::CMPccXADDOp, 0x9>}, // CMPNSXADD
  {OPD(VEX_TABLE_MAP_2, 0b01, 0xEA), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::CMPccXADDOp, 0xA>}, // CMPPXADD
  {OPD(VEX_TABLE_MAP_2, 0b01, 0xEB), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::CMPccXADDOp, 0xB>}, // CMPNPXADD
  {OPD(VEX_TABLE_MAP_2, 0b01, 0xEC), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::CMPccXADDOp, 0xC>}, // CMPLXADD (or CMPNGEXADD)
  {OPD(VEX_TABLE_MAP_2, 0b01, 0xED), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::CMPccXADDOp, 0xD>}, // CMPNLXADD (or CMPGEXADD)
  {OPD(VEX_TABLE_MAP_2, 0b01, 0xEE), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::CMPccXADDOp, 0xE>}, // CMPLEXADD (or CMPNGXADD)
  {OPD(VEX_TABLE_MAP_2, 0b01, 0xEF), 1, &OpDispatchBuilder::Bind<&OpDispatchBuilder::CMPccXADDOp, 0xF>}, // CMPNLEXADD (or CMPGXADD)

  {OPD(VEX_TABLE_MAP_2, 0b00, 0xF2), 1, &OpDispatchBuilder::ANDNBMIOp},
  {OPD(VEX_TABLE_MAP_2, 0b00, 0xF5), 1, &OpDispatchBuilder::BZHI},
  {OPD(VEX_TABLE_MAP_2, 0b10, 0xF5), 1, &OpDispatchBuilder::PEXT},
  {OPD(VEX_TABLE_MAP_2, 0b11, 0xF5), 1, &OpDispatchBuilder::PDEP},
  {OPD(VEX_TABLE_MAP_2, 0b11, 0xF6), 1, &OpDispatchBuilder::MULX},
  {OPD(VEX_TABLE_MAP_2, 0b00, 0xF7), 1, &OpDispatchBuilder::BEXTRBMIOp},
  {OPD(VEX_TABLE_MAP_2, 0b01, 0xF7), 1, &OpDispatchBuilder::BMI2Shift},
  {OPD(VEX_TABLE_MAP_2, 0b10, 0xF7), 1, &OpDispatchBuilder::BMI2Shift},
  {OPD(VEX_TABLE_MAP_2, 0b11, 0xF7), 1, &OpDispatchBuilder::BMI2Shift},

  {OPD(VEX_TABLE_MAP_3, 0b11, 0xF0), 1, &OpDispatchBuilder::RORX},

  {OPD(VEX_TABLE_MAP_7, 0b00, 0xF5), 1, &OpDispatchBuilder::BINSOp},
  {OPD(VEX_TABLE_MAP_7, 0b00, 0xF7), 1, &OpDispatchBuilder::BEXTOp},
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
