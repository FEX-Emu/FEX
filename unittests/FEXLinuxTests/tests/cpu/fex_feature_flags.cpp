#include <catch2/catch_test_macros.hpp>

#include <cpuid.h>
#include <unistd.h>

struct cpuid_fn {
  uint32_t eax, ebx, ecx, edx;
};

cpuid_fn get_cpuid(uint32_t func, uint32_t leaf = 0) {
  cpuid_fn fn {};
  __asm volatile("cpuid" : "=a"(fn.eax), "=b"(fn.ebx), "=c"(fn.ecx), "=d"(fn.edx) : "a"(func), "c"(leaf));

  return fn;
}

bool IsFEX() {
  const auto fn_4000_0000 = get_cpuid(0x4000'0000U, 0);
  if (fn_4000_0000.eax >= 0x4000'0001U) {
    char str[13] {};
    memcpy(str, &fn_4000_0000.ebx, sizeof(uint32_t) * 3);
    return std::string_view(str) == "FEXIFEXIEMU";
  }
  return false;
}

TEST_CASE("cpu flags") {
  if (!IsFEX()) {
    SKIP("Only runs under FEX");
  }

  const auto fn_4000_0001 = get_cpuid(0x4000'0001U, 0);
  const uint16_t MaxKnownLeaf = 9;
  const uint16_t MaxLeaf = fn_4000_0001.eax >> 16;
  if (MaxLeaf < 3) {
    SKIP("Unsupported cpu features");
  }

  // Scan the sub-leafs to determine if FEX is passing data correctly.
  // Out of the known feature registers, at least one is non-zero.
  // Leafs 1,2 are FEX's git string, skip those.
  bool FoundNonZero = false;
  for (size_t i = 3; i <= std::min(MaxKnownLeaf, MaxLeaf); ++i) {
    const auto fn_4000_0001_x = get_cpuid(0x4000'0001U, i);
    uint64_t Reg, Reg2 {};
    // Each sub-leaf is a pair of uint64_t ARM64 MSRs.
    // Read CPUID.md to know which ones.
    memcpy(&Reg, &fn_4000_0001_x.eax, sizeof(uint64_t));
    memcpy(&Reg, &fn_4000_0001_x.ecx, sizeof(uint64_t));

    if (Reg || Reg2) {
      FoundNonZero = true;
      break;
    }
  }

  CHECK(FoundNonZero == true);
}
