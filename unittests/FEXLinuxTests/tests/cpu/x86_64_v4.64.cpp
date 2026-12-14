#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cpuid.h>
#include <csetjmp>
#include <csignal>
#include <cstdint>
#include <cstring>
#include <immintrin.h>
#include <sys/mman.h>
#include <unistd.h>

namespace {

bool HasX86_64_v4() {
  unsigned eax = 0, ebx = 0, ecx = 0, edx = 0;
  __cpuid_count(7, 0, eax, ebx, ecx, edx);
  constexpr unsigned V4Mask = (1u << 16) | (1u << 17) | (1u << 28) | (1u << 30) | (1u << 31);
  return (ebx & V4Mask) == V4Mask;
}

bool IsFEX() {
  unsigned eax = 0, ebx = 0, ecx = 0, edx = 0;
  __cpuid_count(0x40000000U, 0, eax, ebx, ecx, edx);
  if (eax >= 0x40000001U) {
    char str[13] {};
    std::memcpy(str + 0, &ebx, 4);
    std::memcpy(str + 4, &ecx, 4);
    std::memcpy(str + 8, &edx, 4);
    return std::memcmp(str, "FEXIFEXIEMU", 11) == 0;
  }
  return false;
}

static volatile sig_atomic_t g_sig_seen = 0;

__attribute__((target("avx512f,avx512dq,avx512bw,avx512vl")))
void sigusr1_clobber_handler(int) {
  g_sig_seen = 1;
  uint64_t trash[8] = {0x999, 0x999, 0x999, 0x999, 0x999, 0x999, 0x999, 0x999};
  uint64_t kt = 0x5555555555555555ULL;
  __asm__ volatile(
      "vmovdqu64 zmm0, [%[t]]\n\t"
      "vmovdqu64 zmm17, [%[t]]\n\t"
      "vmovdqu64 zmm31, [%[t]]\n\t"
      "kmovq k2, %[kt]\n\t"
      "kmovq k5, %[kt]\n\t"
      :
      : [t] "r"(trash), [kt] "r"(kt)
      : "zmm0", "zmm17", "zmm31", "k2", "k5");
}

static sigjmp_buf g_ill_jmp;
void sigill_trap_handler(int sig) {
  siglongjmp(g_ill_jmp, sig);
}

int RunRawInsnExpectTrap(uint8_t* code_page, void* data_buf, const uint8_t* insn, size_t len) {
  static const uint8_t prolog[] = {
    0x48, 0x89, 0xf8,                   // mov rax, rdi
    0x48, 0x31, 0xc9,                   // xor rcx, rcx
    0x62, 0xf1, 0x7d, 0x48, 0xef, 0xc0, // vpxord zmm0, zmm0, zmm0
    0x62, 0xf1, 0x75, 0x48, 0xef, 0xc9, // vpxord zmm1, zmm1, zmm1
  };
  static const uint8_t epilog[] = {0xc3}; // ret

  size_t p = 0;
  std::memcpy(code_page + p, prolog, sizeof(prolog));
  p += sizeof(prolog);
  std::memcpy(code_page + p, insn, len);
  p += len;
  std::memcpy(code_page + p, epilog, sizeof(epilog));
  p += sizeof(epilog);
  __builtin___clear_cache(reinterpret_cast<char*>(code_page), reinterpret_cast<char*>(code_page + p));

  int sig = sigsetjmp(g_ill_jmp, 1);
  if (sig != 0) {
    return sig;
  }
  auto fn = reinterpret_cast<void (*)(void*)>(code_page);
  fn(data_buf);
  return 0;
}

__attribute__((noinline, target("avx512f,avx512cd,avx512dq,avx512bw,avx512vl")))
void RunSignalPreservationAsm(const uint64_t* z0_in, const uint64_t* z17_in, const uint64_t* z31_in, uint64_t* z0_out, uint64_t* z17_out,
                              uint64_t* z31_out, uint64_t k2_in, uint64_t k5_in, uint64_t* k2_out, uint64_t* k5_out, pid_t pid) {
  uint64_t k2o = 0, k5o = 0;
  __asm__ volatile(
      "vmovdqu64 zmm0, [%[z0]]\n\t"
      "vmovdqu64 zmm17, [%[z17]]\n\t"
      "vmovdqu64 zmm31, [%[z31]]\n\t"
      "kmovq k2, %[k2]\n\t"
      "kmovq k5, %[k5]\n\t"
      "mov eax, 62\n\t"
      "mov edi, %[pid]\n\t"
      "mov esi, 10\n\t"
      "syscall\n\t"
      "vmovdqu64 [%[z0o]], zmm0\n\t"
      "vmovdqu64 [%[z17o]], zmm17\n\t"
      "vmovdqu64 [%[z31o]], zmm31\n\t"
      "kmovq %[k2o], k2\n\t"
      "kmovq %[k5o], k5\n\t"
      : [k2o] "=r"(k2o), [k5o] "=r"(k5o)
      : [z0] "r"(z0_in), [z17] "r"(z17_in), [z31] "r"(z31_in),
        [z0o] "r"(z0_out), [z17o] "r"(z17_out), [z31o] "r"(z31_out),
        [k2] "r"(k2_in), [k5] "r"(k5_in), [pid] "r"(pid)
      : "rax", "rcx", "rdi", "rsi", "r11", "zmm0", "zmm17", "zmm31", "k2", "k5", "memory");
  *k2_out = k2o;
  *k5_out = k5o;
}

__attribute__((noinline, target("avx512f,avx512cd,avx512dq,avx512bw,avx512vl")))
void RunFaultSuppressionAsm(int32_t* edge, uint8_t* guard, int32_t* load_out, const int32_t* store_in, const int64_t* gidx, int32_t* gout) {
  __asm__ volatile(
      "kmovw k1, %[k]\n\t"
      "vmovdqu32 zmm0%{k1%}%{z%}, [%[p]]\n\t"
      "vmovdqu32 [%[o]], zmm0\n\t"
      :
      : [k] "r"(0x00FFu), [p] "r"(edge), [o] "r"(load_out)
      : "k1", "zmm0", "memory");

  __asm__ volatile(
      "kmovw k1, %[k]\n\t"
      "vmovdqu32 zmm0, [%[s]]\n\t"
      "vmovdqu32 [%[p]]%{k1%}, zmm0\n\t"
      :
      : [k] "r"(0x00FFu), [p] "r"(edge), [s] "r"(store_in)
      : "k1", "zmm0", "memory");

  __asm__ volatile(
      "kxorw k1, k1, k1\n\t"
      "vpaddd zmm1%{k1%}%{z%}, zmm0, dword ptr [%[bad]]%{1to16%}\n\t"
      "mov eax, 0xFF00\n\t"
      "kmovw k1, eax\n\t"
      "vcvtps2pd zmm1%{k1%}%{z%}, dword ptr [%[bad]]%{1to8%}\n\t"
      :
      : [bad] "r"(guard)
      : "eax", "k1", "zmm0", "zmm1");

  __asm__ volatile(
      "mov eax, 0x55\n\t"
      "kmovw k1, eax\n\t"
      "vmovdqu64 zmm1, [%[idx]]\n\t"
      "vmovdqu32 ymm0, [%[out]]\n\t"
      "vpgatherqd ymm0%{k1%}, [%[base] + zmm1*1]\n\t"
      "vmovdqu32 [%[out]], ymm0\n\t"
      :
      : [idx] "r"(gidx), [out] "r"(gout), [base] "r"(edge)
      : "eax", "k1", "zmm0", "zmm1", "memory");
}

__attribute__((noinline, target("avx512f,avx512cd,avx512dq,avx512bw,avx512vl,prefer-vector-width=512")))
float AutoVecV4Kernel(const float* __restrict__ a, const float* __restrict__ b, float* __restrict__ out, int n) {
  float sum = 0.0f;
  for (int i = 0; i < n; ++i) {
    float v = a[i] * b[i] + (a[i] > b[i] ? a[i] - b[i] : b[i] - a[i]);
    out[i] = v;
    sum += v;
  }
  return sum;
}

} // namespace

TEST_CASE("x86-64-v4 CPUID and XCR0") {
  if (!IsFEX() && !HasX86_64_v4()) {
    SKIP("Host CPU does not support x86-64-v4");
  }

  unsigned eax = 0, ebx = 0, ecx = 0, edx = 0;
  __cpuid_count(7, 0, eax, ebx, ecx, edx);
  // Required x86-64-v4 bits
  CHECK((ebx & (1u << 16)) != 0); // AVX512F
  CHECK((ebx & (1u << 17)) != 0); // AVX512DQ
  CHECK((ebx & (1u << 28)) != 0); // AVX512CD
  CHECK((ebx & (1u << 30)) != 0); // AVX512BW
  CHECK((ebx & (1u << 31)) != 0); // AVX512VL

  if (IsFEX()) {
    // Non-v4 AVX-512 extensions must not be advertised by FEX
    CHECK((ebx & (1u << 21)) == 0); // AVX512IFMA
    CHECK((ecx & (1u << 1)) == 0);  // AVX512VBMI
    CHECK((ecx & (1u << 11)) == 0); // AVX512VNNI
    CHECK((ecx & (1u << 14)) == 0); // AVX512VPOPCNTDQ
    CHECK((edx & (1u << 23)) == 0); // AVX512FP16
  }

  __cpuid_count(0xD, 0, eax, ebx, ecx, edx);
  CHECK((eax & 0xE7u) == 0xE7u);
  CHECK(ebx >= 2688);

  __cpuid_count(0xD, 5, eax, ebx, ecx, edx);
  CHECK(eax == 64);
  CHECK(ebx == 1088);
  __cpuid_count(0xD, 6, eax, ebx, ecx, edx);
  CHECK(eax == 512);
  CHECK(ebx == 1152);
  __cpuid_count(0xD, 7, eax, ebx, ecx, edx);
  CHECK(eax == 1024);
  CHECK(ebx == 1664);

  uint32_t xlo = 0, xhi = 0;
  __asm__ volatile("xgetbv" : "=a"(xlo), "=d"(xhi) : "c"(0));
  CHECK((xlo & 0xE7u) == 0xE7u);
}

TEST_CASE("x86-64-v4 signal preservation of ZMM0..31 and K0..7") {
  if (!IsFEX() && !HasX86_64_v4()) {
    SKIP("Host CPU does not support x86-64-v4");
  }

  struct sigaction sa {};
  sa.sa_handler = sigusr1_clobber_handler;
  sigaction(SIGUSR1, &sa, nullptr);
  g_sig_seen = 0;

  uint64_t z0_in[8] = {10, 20, 30, 40, 50, 60, 70, 80};
  uint64_t z17_in[8] = {101, 202, 303, 404, 505, 606, 707, 808};
  uint64_t z31_in[8] = {1001, 2002, 3003, 4004, 5005, 6006, 7007, 8008};
  uint64_t z0_out[8] {}, z17_out[8] {}, z31_out[8] {};
  uint64_t k2_in = 0xF00DCAFE12345678ULL, k5_in = 0xABCD000011112222ULL;
  uint64_t k2_out = 0, k5_out = 0;
  pid_t pid = getpid();

  RunSignalPreservationAsm(z0_in, z17_in, z31_in, z0_out, z17_out, z31_out, k2_in, k5_in, &k2_out, &k5_out, pid);

  CHECK(g_sig_seen == 1);
  CHECK(std::memcmp(z0_out, z0_in, 64) == 0);
  CHECK(std::memcmp(z17_out, z17_in, 64) == 0);
  CHECK(std::memcmp(z31_out, z31_in, 64) == 0);
  CHECK(k2_out == k2_in);
  CHECK(k5_out == k5_in);
}

TEST_CASE("x86-64-v4 masked fault suppression on PROT_NONE guard page") {
  if (!IsFEX() && !HasX86_64_v4()) {
    SKIP("Host CPU does not support x86-64-v4");
  }

  const size_t pg = static_cast<size_t>(sysconf(_SC_PAGESIZE));
  auto* buf = static_cast<uint8_t*>(mmap(nullptr, pg * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
  REQUIRE(buf != MAP_FAILED);
  REQUIRE(mprotect(buf + pg, pg, PROT_NONE) == 0);

  auto* edge = reinterpret_cast<int32_t*>(buf + pg - 32);
  for (int i = 0; i < 8; ++i) {
    edge[i] = 700 + i;
  }

  int32_t load_out[16] {}, store_in[16] {};
  for (int i = 0; i < 8; ++i) store_in[i] = 900 + i;
  int64_t gidx[8] = {0, 4096, 4, 4096, 8, 4096, 12, 4096};
  int32_t gout[8] = {-1, -1, -1, -1, -1, -1, -1, -1};

  RunFaultSuppressionAsm(edge, buf + pg, load_out, store_in, gidx, gout);
  for (int i = 0; i < 8; ++i) CHECK(load_out[i] == 700 + i);
  for (int i = 8; i < 16; ++i) CHECK(load_out[i] == 0);
  for (int i = 0; i < 8; ++i) CHECK(edge[i] == 900 + i);
  CHECK(gout[0] == 900);
  CHECK(gout[1] == -1);
  CHECK(gout[2] == 901);
  CHECK(gout[3] == -1);

  munmap(buf, pg * 2);
}

TEST_CASE("x86-64-v4 illegal EVEX encodings trap with SIGILL") {
  if (!IsFEX() && !HasX86_64_v4()) {
    SKIP("Host CPU does not support x86-64-v4");
  }

  struct sigaction sa {}, old_sa {};
  sa.sa_handler = sigill_trap_handler;
  sigaction(SIGILL, &sa, &old_sa);

  auto* code = static_cast<uint8_t*>(mmap(nullptr, 4096, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
  auto* data = static_cast<uint8_t*>(mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
  REQUIRE(code != MAP_FAILED);
  REQUIRE(data != MAP_FAILED);

  const uint8_t z_with_k0[] = {0x62, 0xf1, 0x7c, 0xc8, 0x58, 0xc1};             // vaddps zmm0{k0}{z}, zmm0, zmm1
  const uint8_t z_on_store[] = {0x62, 0xf1, 0x7c, 0xc9, 0x11, 0x00};            // vmovups [rax]{k1}{z}, zmm0
  const uint8_t b_on_byte[] = {0x62, 0xf1, 0x7d, 0x58, 0xfc, 0x00};             // vpaddb zmm0, zmm0, [rax]{1to64}
  const uint8_t k0_on_gather[] = {0x62, 0xf2, 0x7d, 0x48, 0x90, 0x04, 0x08};    // vpgatherdd zmm0{k0}, [rax+zmm1]
  const uint8_t alias_gather[] = {0x62, 0xf2, 0x7d, 0x49, 0x90, 0x04, 0x00};    // vpgatherdd zmm0{k1}, [rax+zmm0]

  CHECK(RunRawInsnExpectTrap(code + 0 * 128, data, z_with_k0, sizeof(z_with_k0)) == SIGILL);
  CHECK(RunRawInsnExpectTrap(code + 1 * 128, data, z_on_store, sizeof(z_on_store)) == SIGILL);
  CHECK(RunRawInsnExpectTrap(code + 2 * 128, data, b_on_byte, sizeof(b_on_byte)) == SIGILL);
  CHECK(RunRawInsnExpectTrap(code + 3 * 128, data, k0_on_gather, sizeof(k0_on_gather)) == SIGILL);
  CHECK(RunRawInsnExpectTrap(code + 4 * 128, data, alias_gather, sizeof(alias_gather)) == SIGILL);

  if (IsFEX()) {
    // Non-v4 AVX-512 instructions must also raise SIGILL under FEX
    const uint8_t vpopcntd[] = {0x62, 0xf2, 0x7d, 0x48, 0x55, 0xc1};
    const uint8_t vpmadd52[] = {0x62, 0xf2, 0xfd, 0x48, 0xb4, 0xc1};
    CHECK(RunRawInsnExpectTrap(code + 5 * 128, data, vpopcntd, sizeof(vpopcntd)) == SIGILL);
    CHECK(RunRawInsnExpectTrap(code + 6 * 128, data, vpmadd52, sizeof(vpmadd52)) == SIGILL);
  }

  sigaction(SIGILL, &old_sa, nullptr);
  munmap(code, 4096);
  munmap(data, 4096);
}

TEST_CASE("x86-64-v4 auto-vectorized kernel") {
  if (!IsFEX() && !HasX86_64_v4()) {
    SKIP("Host CPU does not support x86-64-v4");
  }

  constexpr int N = 137;
  float a[N], b[N], out[N], ref[N];
  float ref_sum = 0.0f;
  for (int i = 0; i < N; ++i) {
    a[i] = static_cast<float>((i * 17) % 31 - 15) * 0.5f;
    b[i] = static_cast<float>((i * 13) % 29 - 14) * 0.25f;
    ref[i] = a[i] * b[i] + (a[i] > b[i] ? a[i] - b[i] : b[i] - a[i]);
    ref_sum += ref[i];
  }
  float got_sum = AutoVecV4Kernel(a, b, out, N);
  for (int i = 0; i < N; ++i) {
    CHECK(std::fabs(out[i] - ref[i]) < 1e-4f);
  }
  CHECK(std::fabs(got_sum - ref_sum) < 1e-2f);
}
