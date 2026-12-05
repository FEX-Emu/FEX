// SPDX-License-Identifier: MIT
#pragma once
#include <cstdint>

namespace FEXCore::CPUID {
struct FunctionResults {
  uint32_t eax, ebx, ecx, edx;
};

struct XCRResults {
  uint32_t eax, edx;
};

struct ARMFeatureRegisters {
  uint64_t ISAR0 {};
  uint64_t ISAR1 {};
  uint64_t ISAR2 {};
  uint64_t ISAR3 {};

  uint64_t MMFR0 {};
  uint64_t MMFR1 {};
  uint64_t MMFR2 {};
  uint64_t MMFR3 {};
  uint64_t MMFR4 {};

  uint64_t PFR0 {};
  uint64_t PFR1 {};
  uint64_t PFR2 {};

  uint64_t DCZID {};
  uint64_t ZFR0 {};
  uint64_t SMFR0 {};
  uint64_t FPFR0 {};

  uint64_t CTR {};
};
} // namespace FEXCore::CPUID
