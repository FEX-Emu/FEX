%ifdef CONFIG
{
  "HostFeatures": ["AVX512F", "AVX512VL"],
  "MemoryRegions": {
    "0x100000000": "4096"
  },
  "RegData": {
    "RAX": "0x0000000000000000",
    "RBX": "0x0000000000000000",
    "XMM0": [
      "0xFFFFFFFE000003FC", "0xFFFFFFFC000003F8",
      "0xFFFFFFFA00000408", "0xFFFFFFF800000410",
      "0xFFFFFFF600000404", "0xFFFFFFF4000003F4",
      "0xFFFFFFF20000040C", "0xFFFFFFF0000003F0"
    ],
    "XMM1": [
      "0x0000000000000064", "0x0000006600000000",
      "0x0000000000000068", "0x0000006A00000000",
      "0x0000000000000000", "0x0000000000000000",
      "0x0000000000000000", "0x0000000000000000"
    ]
  }
}
%endif

lea rsi, [rel .tbl_mid]
lea rdi, [rel .idx32]
lea rbp, [rel .init]
mov r14, 0x100000000

; 1. VPGATHERDD using zmm18 as index (with negative indices!) and zmm19 as dest
vmovdqu32 zmm18, [rdi]
vmovdqu32 zmm19, [rbp]
mov eax, 0x5555 ; even elements active
kmovw k2, eax
vpgatherdd zmm19{k2}, [rsi + zmm18*4]
vmovdqu32 zmm0, zmm19
kmovq rax, k2   ; MUST be cleared to 0!

; 2. VPSCATTERDD to [r14] with k3 = 0x55 -> write even dwords [0,2,4,6] = [100,102,104,106]
vpxord zmm20, zmm20, zmm20
vmovdqu32 [r14], zmm20
lea rdx, [rel .sidx]
lea rcx, [rel .sval]
vmovdqu32 ymm21, [rdx]
vmovdqu32 ymm22, [rcx]
mov ebx, 0x55
kmovw k3, ebx
vpscatterdd [r14 + ymm21*4]{k3}, ymm22
kmovq rbx, k3   ; MUST be cleared to 0!
vmovdqu32 ymm1, [r14]

hlt

align 64
.tbl:
dd 0x3F0, 0x3F4, 0x3F8, 0x3FC
.tbl_mid:
dd 0x400, 0x404, 0x408, 0x40C, 0x410
align 64
.idx32:
dd -1, 0, -2, 0, 2, 0, 4, 0, 1, 0, -3, 0, 3, 0, -4, 0
.init:
dd -1, -2, -3, -4, -5, -6, -7, -8, -9, -10, -11, -12, -13, -14, -15, -16
.sidx:
dd 0, 1, 3, 2, 4, 5, 7, 6
.sval:
dd 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6A, 0x6B
