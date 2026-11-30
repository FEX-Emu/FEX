// SPDX-License-Identifier: MIT
#pragma once

#include <windef.h>
#include <winternl.h>

#include <Common/HostFeatures.h>

namespace FEXCore::Context {
class Context;
}

/**
 * @brief Maps CPUID results to Windows CPU info structures
 */
namespace FEX::Windows {
class CPUFeatures {
public:
  static FEXCore::HostFeatures FetchHostFeatures(bool IsWine, FEXCore::HostFeatures::HostTypeEnum HostType, uint32_t ProcessPID);

  CPUFeatures(FEXCore::Context::Context& CTX);

  /**
   * @brief If the given PF_* feature is supported
   */
  bool IsFeaturePresent(uint32_t Feature);

  /**
   * @brief Fills in `Info` according to the detected CPU features
   */
  void UpdateInformation(SYSTEM_CPU_INFORMATION* Info);

private:
  SYSTEM_CPU_INFORMATION CpuInfo {};
};

FEX::CPUFeatures FetchCPUFeatures();
} // namespace FEX::Windows
