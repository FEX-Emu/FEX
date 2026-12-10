// SPDX-License-Identifier: MIT

#include <catch2/catch_all.hpp>
#include <catch2/catch_test_macros.hpp>

#include <windows.h>

struct cpuid_fn {
  uint32_t eax, ebx, ecx, edx;
};

static cpuid_fn get_cpuid(uint32_t func, uint32_t leaf = 0) {
  cpuid_fn fn {};
  __asm volatile("cpuid" : "=a"(fn.eax), "=b"(fn.ebx), "=c"(fn.ecx), "=d"(fn.edx) : "a"(func), "c"(leaf));

  return fn;
}

TEST_CASE("Check Count matches") {
  const auto fn0 = get_cpuid(0, 0);
  if (fn0.eax < 1) {
    SKIP("Nope");
  }

  const auto fn1 = get_cpuid(1, 0);
  if ((fn1.edx & (1U << 28)) == 0) {
    SKIP("Nope");
  }

  const uint32_t cpuid_cpu_count = (fn1.ebx >> 16) & 0xFF;
  SYSTEM_INFO system_info {};
  GetSystemInfo(&system_info);

  // Ensure these two numbers match.
  // Dyson Sphere Program (1366540) will throw a stack overflow otherwise.
  // https://github.com/FEX-Emu/FEX/issues/6228
  REQUIRE(cpuid_cpu_count == system_info.dwNumberOfProcessors);
}
