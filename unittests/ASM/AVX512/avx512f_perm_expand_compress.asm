%ifdef CONFIG
{
  "HostFeatures": ["AVX512F", "AVX512VL"],
  "MemoryRegions": {
    "0x100000000": "4096"
  },
  "RegData": {
    "XMM0": [
      "0x000000CD000000CC", "0x000000CF000000CE",
      "0x000000D1000000D0", "0x000000D3000000D2",
      "0x000000D5000000D4", "0x000000D7000000D6",
      "0x0000006500000064", "0x0000006700000066"
    ],
    "XMM1": [
      "0x000000D700000064", "0x000000D600000065",
      "0x000000D500000066", "0x000000D400000067",
      "0x000000D300000068", "0x000000D200000069",
      "0x000000D10000006A", "0x000000D00000006B"
    ],
    "XMM2": [
      "0x0000000000000064", "0x0000000000000000",
      "0x0000006500000000", "0x0000000000000000",
      "0x0000000000000066", "0x0000006700000000",
      "0x0000000000000000", "0x0000000000000068"
    ],
    "XMM3": [
      "0x0000006700000064", "0x0000006D0000006A",
      "0x0000007300000070", "0x0000000000000000",
      "0x0000000000000000", "0x0000000000000000",
      "0x0000000000000000", "0x0000000000000000"
    ],
    "XMM4": [
      "0x0000000000000000", "0x0000000100000000",
      "0x0000000000000000", "0x0000000300000000",
      "0x0000000000000000", "0x0000000500000000",
      "0x0000000000000000", "0x0000000700000000"
    ],
    "RAX": "0x7F0080FF000180FF"
  }
}
%endif

lea rsi, [rel .a]
lea rdi, [rel .b]
lea rbp, [rel .idx]
mov r14, 0x100000000

vmovdqu32 zmm10, [rsi]
vmovdqu32 zmm11, [rdi]
vmovdqu32 zmm12, [rbp]

; 1. VALIGND zmm0, zmm10, [rdi], 4 -> [b[4..15], a[0..3]]
valignd zmm0, zmm10, [rdi], 4

; 2. VPERMT2D: select alternating from zmm10 (0..7) and [rdi] (31..24 -> b[15..8])
vmovdqu32 zmm1, zmm10
vpermt2d zmm1, zmm12, [rdi]

; 3. VPEXPANDD zmm2{k1}{z}, [rsi] with k1 = 0x9249 (bits 0,3,6,9,12,15) -> places a[0..5]
;    Wait: 0x4921 = bits 0,3,6,9,14 -> let's use 0x4921: bit0=a0, bit3=a1, bit6=a2, bit9=a3, bit14=a4
mov eax, 0x4921
kmovw k1, eax
vpexpandd zmm2{k1}{z}, [rsi]

; 4. VPCOMPRESSD [r14]{k2}, zmm10 -> pack bits 0,3,6,9,12,15 (0x9249) to memory, reload!
vpxord zmm13, zmm13, zmm13
vmovdqu32 [r14], zmm13
mov eax, 0x9249
kmovw k2, eax
vpcompressd [r14]{k2}, zmm10
vmovdqu32 zmm3, [r14]

; 5. VMOVSLDUP with masked memory (k3=0x8888: only lane-element 3 active -> must still load elem 2!)
lea rdx, [rel .dup]
mov eax, 0x8888
kmovw k3, eax
vmovsldup zmm4{k3}{z}, [rdx]

; 6. VPMOVSDB (signed sat 32->8) on 8 dwords -> 8 bytes in RAX
lea rdx, [rel .sat]
vmovdqu32 ymm14, [rdx]
vpmovsdb xmm15, ymm14
vmovq rax, xmm15

hlt

align 64
.a:
dd 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6A, 0x6B, 0x6C, 0x6D, 0x6E, 0x6F, 0x70, 0x71, 0x72, 0x73
.b:
dd 0xC8, 0xC9, 0xCA, 0xCB, 0xCC, 0xCD, 0xCE, 0xCF, 0xD0, 0xD1, 0xD2, 0xD3, 0xD4, 0xD5, 0xD6, 0xD7
.idx:
dd 0, 31, 1, 30, 2, 29, 3, 28, 4, 27, 5, 26, 6, 25, 7, 24
.dup:
dd 0, 99, 1, 99, 2, 99, 3, 99, 4, 99, 5, 99, 6, 99, 7, 99
.sat:
dd -1, -200, 1, 0, -1, -128, 0, 500
