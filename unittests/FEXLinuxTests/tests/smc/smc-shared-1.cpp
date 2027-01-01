/*
    tests shared / mirrored mappings
*/

#include "smc-common.h"

#include <catch2/catch_test_macros.hpp>

TEST_CASE("SMC: mmap_mremap") {
  auto code = (char*)mmap(0, 4096, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_SHARED | MAP_ANON, 0, 0);

  auto code2 = (char*)mremap(code, 0, 4096, MREMAP_MAYMOVE);

  CHECK(test_shared(code, code2, "mmap_mremap") == 0);
}

TEST_CASE("SMC: mmap_mremap_mid") {
  auto code = (char*)mmap(0, 8192, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_SHARED | MAP_ANON, 0, 0);

  auto code2 = (char*)mremap(code + 4096, 0, 4096, MREMAP_MAYMOVE);

  CHECK(test_shared(code + 4096, code2, "mmap_mremap_mid") == 0);
}

TEST_CASE("SMC: shmat") {
  auto shm = shmget(IPC_PRIVATE, 4096, IPC_CREAT | 0777);
  auto code3 = (char*)shmat(shm, nullptr, 0);
  auto code4 = (char*)shmat(shm, nullptr, SHM_EXEC);
  CHECK(test_shared(code3, code4, "shmat") == 0);
}

TEST_CASE("SMC: shmat_mremap") {
  auto shm2 = shmget(IPC_PRIVATE, 4096, IPC_CREAT | 0777);
  auto code5 = (char*)shmat(shm2, nullptr, SHM_EXEC);
  auto code6 = (char*)mremap(code5, 0, 4096, MREMAP_MAYMOVE);

  CHECK(test_shared(code5, code6, "shmat_mremap") == 0);
}

TEST_CASE("SMC: shmat_mremap_mid") {
  auto shm2 = shmget(IPC_PRIVATE, 8192, IPC_CREAT | 0777);
  auto code5 = (char*)shmat(shm2, nullptr, SHM_EXEC);
  auto code6 = (char*)mremap(code5 + 4096, 0, 4096, MREMAP_MAYMOVE);

  CHECK(test_shared(code5 + 4096, code6, "shmat_mremap_mid") == 0);
}

TEST_CASE("SMC: mmap_mmap") {
  char file[] = "smc-tests.XXXXXXXX";
  int fd = mkstemp(file);
  unlink(file);
  REQUIRE(ftruncate(fd, 4096) == 0);

  auto code7 = (char*)mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  auto code8 = (char*)mmap(0, 4096, PROT_READ | PROT_EXEC, MAP_SHARED, fd, 0);
  CHECK(test_shared(code7, code8, "mmap_mmap") == 0);
}

TEST_CASE("SMC: mmap_mmap_fd_fd2") {
  char file[] = "smc-tests.XXXXXXXX";
  int fd = mkstemp(file);
  int fd2 = open(file, O_RDONLY);
  unlink(file);
  REQUIRE(ftruncate(fd, 4096) == 0);

  auto code = (char*)mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  auto code2 = (char*)mmap(0, 4096, PROT_READ | PROT_EXEC, MAP_SHARED, fd2, 0);
  CHECK(test_shared(code, code2, "mmap_mmap_fd_fd2") == 0);
}

TEST_CASE("SMC: shm_open_mmap_mmap") {
  char file[] = "smc-tests.XXXXXXXX";
  mktemp(file);
  int fd = shm_open(file, O_RDWR | O_CREAT, 0700);
  shm_unlink(file);
  REQUIRE(ftruncate(fd, 4096) == 0);

  auto code7 = (char*)mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  auto code8 = (char*)mmap(0, 4096, PROT_READ | PROT_EXEC, MAP_SHARED, fd, 0);
  CHECK(test_shared(code7, code8, "shm_open_mmap_mmap") == 0);
}

TEST_CASE("SMC: shm_open_mmap_mmap_fd_fd2") {
  char file[] = "smc-tests.XXXXXXXX";
  mktemp(file);
  int fd = shm_open(file, O_RDWR | O_CREAT, 0700);
  int fd2 = shm_open(file, O_RDONLY, 0700);
  shm_unlink(file);
  REQUIRE(ftruncate(fd, 4096) == 0);

  auto code7 = (char*)mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  auto code8 = (char*)mmap(0, 4096, PROT_READ | PROT_EXEC, MAP_SHARED, fd2, 0);
  CHECK(test_shared(code7, code8, "shm_open_mmap_mmap_fd_fd2") == 0);
}

// Tests for WriteProtectMirrorsOfExecutableMemory. Inspired partly by the
// behavior of CoreCLR's W-xor-X semantics.
TEST_CASE("SMC: memfd_mmap_after_exec") {
  // mov eax, 0xDDCCBBAA; ret
  const uint32_t expected_value = 0xDDCCBBAA;
  const uint8_t mov_eax_ret[] = {0xB8, 0xAA, 0xBB, 0xCC, 0xDD, 0xC3};
  const int ps = 4096;

  int fd = memfd_create("doublemapper", 0);
  REQUIRE(ftruncate(fd, ps * 2) == 0);

  // Map the second page as executable.
  auto codeexec = (char*)mmap(0, ps, PROT_READ | PROT_EXEC, MAP_SHARED, fd, ps);
  auto fn = (uint32_t (*)())codeexec;

  // Also map the second page as writable, then copy the code into the
  // writable mapping, unmap it, and then execute it from the executable mapping.
  auto code = (char*)mmap(0, ps, PROT_READ | PROT_WRITE, MAP_SHARED, fd, ps);
  memcpy(code, mov_eax_ret, sizeof(mov_eax_ret));
  munmap(code, ps);
  CHECK(fn() == expected_value);

  // Now map it RW, patch the immediate value, make the mapping RO,
  // and then execute it from the executable mapping.
  code = (char*)mmap(0, ps, PROT_READ | PROT_WRITE, MAP_SHARED, fd, ps);
  code[1] += 1;
  mprotect(code, ps, PROT_READ);
  CHECK(fn() == expected_value + 1);

  // Similar to the last test, except that we just unmap
  // the RW mapping before executing the patched code
  // from the executable mapping.
  mprotect(code, ps, PROT_READ | PROT_WRITE);
  code[1] += 1;
  munmap(code, ps);
  CHECK(fn() == expected_value + 2);

  // Similar to the previous tests, but now using remap.
  auto first_page = (char*)mmap(0, ps, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  first_page = (char*)mremap(first_page, ps, ps * 2, MREMAP_MAYMOVE);
  code = first_page + ps;
  code[1] += 1;
  munmap(first_page, ps * 2);
  CHECK(fn() == expected_value + 3);
}
