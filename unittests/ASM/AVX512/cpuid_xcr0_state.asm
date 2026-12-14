%ifdef CONFIG
{
  "HostFeatures": ["AVX512F", "AVX512CD", "AVX512DQ", "AVX512BW", "AVX512VL"],
  "MemoryRegions": {
    "0x100000000": "4096"
  },
  "RegData": {
    "RAX": "0xD0030000",
    "RBX": "0x00000000",
    "RCX": "0x000000E7",
    "RDX": "0x0000000000000001",
    "R8":  "0xDEADBEEFCAFEBABE",
    "R9":  "0x0123456789ABCDEF",
    "XMM0": [
      "0x0000000000000001", "0x0000000000000002",
      "0x0000000000000000", "0x0000000000000000",
      "0x0000000000000000", "0x0000000000000000",
      "0x0000000000000000", "0x0000000000000000"
    ],
    "XMM1": [
      "0x0000000000000011", "0x0000000000000012",
      "0x0000000000000013", "0x0000000000000014",
      "0x0000000000000015", "0x0000000000000016",
      "0x0000000000000017", "0x0000000000000018"
    ],
    "XMM2": [
      "0x0000000000000001", "0x0000000000000002",
      "0x0000000000000003", "0x0000000000000004",
      "0x0000000000000000", "0x0000000000000000",
      "0x0000000000000000", "0x0000000000000000"
    ],
    "XMM3": [
      "0x0000000000000001", "0x0000000000000002",
      "0x0000000000000003", "0x0000000000000004",
      "0x0000000000000005", "0x0000000000000006",
      "0x0000000000000007", "0x0000000000000008"
    ]
  }
}
%endif

; 1. CPUID 7:0 check: required v4 bits (16,17,28,30,31 = 0xD0030000) set,
;    non-v4 AVX-512 bits in EBX (21,26,27 = 0x0C200000) and ECX (1,6,11,12,14 = 0x5842) clear.
mov eax, 7
xor ecx, ecx
cpuid
mov r10d, ebx
and r10d, 0xD0030000
mov r11d, ebx
and r11d, 0x0C200000
mov r12d, ecx
and r12d, 0x5842
or r11d, r12d

; 2. XGETBV(0) & 0xE7 == 0xE7
xor ecx, ecx
xgetbv
mov r13d, eax
and r13d, 0xE7

; 3. Test VEX zeroing of zmm2[511:256] and VZEROUPPER preserving zmm16[511:0]
lea rsi, [rel .data0]
lea rdi, [rel .data16]
vmovdqu64 zmm0, [rsi]
vmovdqu64 zmm2, [rsi]
vmovdqu64 zmm16, [rdi]

; VEX write to ymm2 must zero zmm2[511:256]
vmovdqu ymm2, [rsi]

; VZEROUPPER clears zmm0[511:128], keeps zmm0[127:0], preserves zmm16[511:0]
vzeroupper
vmovdqu64 zmm1, zmm16

; 4. Test XSAVE64/XRSTOR64 of k3, k7, zmm3 (hi256) and zmm31 (hi16)
mov r14, 0x100000000
vmovdqu64 zmm3, [rsi]
vmovdqu64 zmm31, [rdi]
mov rax, 0xDEADBEEFCAFEBABE
kmovq k3, rax
mov rax, 0x0123456789ABCDEF
kmovq k7, rax

mov eax, 0xE7
xor edx, edx
xsave64 [r14]

; Clobber zmm3, zmm31, k3, k7
vpxord zmm3, zmm3, zmm3
vpxord zmm31, zmm31, zmm31
kxorq k3, k3, k3
kxorq k7, k7, k7

; Restore
mov eax, 0xE7
xor edx, edx
xrstor64 [r14]

; Verify zmm31 == zmm16 (via vpcmpeqq -> k1 == 0xFF)
vpcmpeqq k1, zmm31, zmm1
kmovb eax, k1
xor edx, edx
cmp eax, 0xFF
sete dl

kmovq r8, k3
kmovq r9, k7

; Restore zmm2 (vzeroupper cleared ymm2 earlier, re-run VEX zeroing on zmm2)
vmovdqu64 zmm2, [rsi]
vmovdqu ymm2, [rsi]

mov eax, r10d
mov ebx, r11d
mov ecx, r13d
hlt

align 64
.data0:
dq 1, 2, 3, 4, 5, 6, 7, 8
.data16:
dq 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18
