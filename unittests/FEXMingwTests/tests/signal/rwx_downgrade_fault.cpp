#include <catch2/catch_test_macros.hpp>
#include <cstdint>
#include <windows.h>

// FEX-Emu previously left downgraded RX pages in RWXIntervals, causing the SMC write-trap handler
// to reprotect read-only RX pages back to RWX instead of delivering STATUS_ACCESS_VIOLATION.
static ULONG_PTR ExpectedFaultAddr {};
static bool Faulted {};

__attribute__((stdcall)) static long CapturingHandler(EXCEPTION_POINTERS* ExceptionInfo) {
  const auto* ExcRec = ExceptionInfo->ExceptionRecord;
  if (ExcRec->ExceptionCode == STATUS_ACCESS_VIOLATION && ExcRec->NumberParameters >= 2 && ExcRec->ExceptionInformation[0] == 1 &&
      ExcRec->ExceptionInformation[1] == ExpectedFaultAddr) {
    Faulted = true;
#ifdef __x86_64__
    ExceptionInfo->ContextRecord->Rip += 3; // skip `c6 00 90`
#else
    ExceptionInfo->ContextRecord->Eip += 3; // skip `c6 00 90`
#endif
    return EXCEPTION_CONTINUE_EXECUTION;
  }
  return EXCEPTION_CONTINUE_SEARCH;
}

TEST_CASE("Write to RWX page downgraded to RX raises access violation") {
  PVOID Veh = AddVectoredExceptionHandler(true, CapturingHandler);
  auto* Page = static_cast<uint8_t*>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
  REQUIRE(Page != nullptr);

  Page[0] = 0xC3; // ret
  reinterpret_cast<void (*)()>(Page)();

  DWORD OldProt {};
  REQUIRE(VirtualProtect(Page, 4096, PAGE_EXECUTE_READ, &OldProt) != 0);

  ExpectedFaultAddr = reinterpret_cast<ULONG_PTR>(Page);
  Faulted = false;
  __asm volatile("mov byte ptr [%0], 0x90" ::"a"(Page) : "memory");

  MEMORY_BASIC_INFORMATION Mbi {};
  REQUIRE(VirtualQuery(Page, &Mbi, sizeof(Mbi)) == sizeof(Mbi));
  CHECK(Faulted);
  CHECK(Page[0] == 0xC3);
  CHECK(Mbi.Protect == PAGE_EXECUTE_READ);

  VirtualFree(Page, 0, MEM_RELEASE);
  RemoveVectoredExceptionHandler(Veh);
}
