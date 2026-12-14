%ifdef CONFIG
{
  "HostFeatures": ["AVX512F", "AVX512CD", "AVX512VL"],
  "RegData": {
    "XMM0": [
      "0x0000000100000000", "0x0000000300000000",
      "0x0000000000000004", "0x0000000B00000020",
      "0x0000000000000000", "0x0000000000000000",
      "0x0000000000000000", "0x0000000000000000"
    ],
    "XMM1": [
      "0x0000001F00000020", "0x000000000000001E",
      "0x0000001C00000008", "0x000000000000001B",
      "0x0000000000000000", "0x0000000000000000",
      "0x0000000000000000", "0x0000000000000000"
    ],
    "XMM2": [
      "0x00000000000000A5", "0x00000000000000A5",
      "0x00000000000000A5", "0x00000000000000A5",
      "0x00000000000000A5", "0x00000000000000A5",
      "0x00000000000000A5", "0x00000000000000A5"
    ],
    "XMM3": [
      "0x0000BEEF0000BEEF", "0x0000BEEF0000BEEF",
      "0x0000BEEF0000BEEF", "0x0000BEEF0000BEEF",
      "0x0000000000000000", "0x0000000000000000",
      "0x0000000000000000", "0x0000000000000000"
    ]
  }
}
%endif

lea rsi, [rel .data]

; 1. VPCONFLICTD with masked-off elem 0: elem 1 MUST still report conflict with elem 0!
;    [7, 7, 3, 7, 3, 9, 9, 7] -> conflicts: [0, 0x1, 0, 0x3, 0x4, 0, 0x20, 0xB]
mov eax, 0xFE
kmovw k1, eax
vpconflictd ymm0{k1}{z}, [rsi]

; 2. VPLZCNTD on [0, 1, 2, 0x80000000, 0x00FF0000, 15, 16, 0xFFFFFFFF]
vplzcntd ymm1, [rsi + 32]

; 3. VPBROADCASTMB2Q (512-bit) & VPBROADCASTMW2D (256-bit)
mov eax, 0x12A5
kmovw k2, eax
vpbroadcastmb2q zmm2, k2

mov eax, 0xBEEF
kmovw k3, eax
vpbroadcastmw2d ymm3, k3

hlt

align 64
.data:
dd 7, 7, 3, 7, 3, 9, 9, 7
dd 0, 1, 2, 0x80000000, 0x00FF0000, 15, 16, 0xFFFFFFFF
