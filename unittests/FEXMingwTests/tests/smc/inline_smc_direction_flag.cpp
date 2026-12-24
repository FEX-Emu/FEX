#include <catch2/catch_all.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstdint>
#include <cstring>
#include <windows.h>

// A backward `rep stosb` into the page that holds the running code faults as inline self-modifying code. The faulting
// instruction is single-stepped from the reconstructed state, which must include the DF set by `std` earlier in the
// same block. Otherwise the bytes are cleared forwards instead.

#ifdef __x86_64__
// push rdi; mov rdi, rcx; mov rcx, rdx; xor eax, eax; std; rep stosb; cld; pop rdi; ret
constexpr std::array<uint8_t, 15> WipeBackward = {0x57, 0x48, 0x89, 0xcf, 0x48, 0x89, 0xd1, 0x31, 0xc0, 0xfd, 0xf3, 0xaa, 0xfc, 0x5f, 0xc3};
#else
// push edi; mov edi, [esp+8]; mov ecx, [esp+12]; xor eax, eax; std; rep stosb; cld; pop edi; ret
constexpr std::array<uint8_t, 17> WipeBackward = {0x57, 0x8b, 0x7c, 0x24, 0x08, 0x8b, 0x4c, 0x24, 0x0c,
                                                  0x31, 0xc0, 0xfd, 0xf3, 0xaa, 0xfc, 0x5f, 0xc3};
#endif

using WipeFn = void (*)(uint8_t* Last, size_t Count);

TEST_CASE("Inline SMC keeps the direction flag") {
  constexpr size_t CodeOffset = 0x40;
  constexpr size_t DataOffset = 0x200;
  constexpr size_t DataSize = 0x80;
  constexpr size_t WipeEnd = 0x40;
  constexpr size_t WipeCount = 0x20;

  for (int i = 0; i < 4; i++) {
    auto Page = static_cast<uint8_t*>(::VirtualAlloc(nullptr, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    REQUIRE(Page != nullptr);

    uint8_t* Data = Page + DataOffset;
    memset(Data, 'A', DataSize);
    memcpy(Page + CodeOffset, WipeBackward.data(), WipeBackward.size());
    ::FlushInstructionCache(::GetCurrentProcess(), Page, 0x1000);

    reinterpret_cast<WipeFn>(Page + CodeOffset)(Data + WipeEnd - 1, WipeCount);

    for (size_t j = 0; j < DataSize; j++) {
      const bool Wiped = j >= WipeEnd - WipeCount && j < WipeEnd;
      CHECK(Data[j] == (Wiped ? 0 : 'A'));
    }

    ::VirtualFree(Page, 0, MEM_RELEASE);
  }
}
