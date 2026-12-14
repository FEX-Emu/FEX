%ifdef CONFIG
{
  "HostFeatures": ["AVX512F", "AVX512VL"],
  "RegData": {
    "RAX": "0x000000000000AAAA",
    "RBX": "0x00000000000000AA",
    "RCX": "0x000000000000000A",
    "XMM0": [
      "0x0000000C0000000A", "0x0000000E0000000A",
      "0x000000100000000A", "0x000000120000000A",
      "0x000000140000000A", "0x000000160000000A",
      "0x000000180000000A", "0x0000001A0000000A"
    ],
    "XMM1": [
      "0xFFFFFFFFFFFFFF9C", "0x0000000000000032",
      "0x8000000000000000", "0x8000000000000000",
      "0xFFFFFFFFFFFFFFFF", "0xFFFFFFFFFFFFFFFF",
      "0x00000000000003E7", "0xFFFFFFFFFFFFFC18"
    ],
    "XMM2": [
      "0x0000000000000010", "0x8000000000000000",
      "0xFFFFFFFFFFFFFF80", "0xFFFFFFFFFFFFFFFF",
      "0x0000000000000000", "0xFFFFFFFFFFFFFFFF",
      "0x0000000000000004", "0x0000000000000000"
    ],
    "XMM3": [
      "0x0000000200000001", "0x0000000400000003",
      "0x0000000600000005", "0x0000000800000007",
      "0x0000000000000000", "0x0000000000000000",
      "0x0000000000000000", "0x0000000000000000"
    ]
  }
}
%endif

lea rsi, [rel .base]

; 1. Masked broadcast add + compressed disp8*4 ([rsi+4]) + disp8*64 ([rsi+64]):
;    zmm0 = [10, 10, ...] (merge base)
;    [rsi+64] = [1, 2, 3, 4, ..., 16]
;    [rsi+4]  = 10 (broadcast {1to16})
;    k1 = 0xAAAA (odd elements active) -> even stay 10, odd become (2,4,6..16) + 10 = 12,14,16..26
vpbroadcastd zmm0, [rsi + 4]
vmovdqu32 zmm4, [rsi + 64]
mov edi, 0xAAAA
kmovw k1, edi
vpaddd zmm0{k1}, zmm4, [rsi + 4]{1to16}

; 2. 64-bit signed min (uses CMPGT+BSL path on ASIMD)
vmovdqu64 zmm5, [rsi + 128]
vmovdqu64 zmm6, [rsi + 192]
vpminsq zmm1, zmm5, zmm6

; 3. 64-bit arithmetic right shift (VPSRAVQ) & rotate (VPROLD / VPRORVQ)
vmovdqu64 zmm7, [rsi + 256]
vmovdqu64 zmm8, [rsi + 320]
vpsravq zmm2, zmm7, zmm8

; 4. Compare & test masks (VPCMPD, VPTESTMD, VL=128 VPCMPQ)
vpcmpd k2, zmm0, zmm4, 6   ; NLE (GT): odd elems 12..26 > 2..16 (1), wait: even elems 10 vs 1,3,5,7,9,11,13,15
; Instead compare zmm0 > 10 (only odd elements 12..26 are > 10 -> 0xAAAA!)
vpbroadcastd zmm9, [rsi + 4]
vpcmpd k2, zmm0, zmm9, 6
kmovw eax, k2

; VPTESTMQ: test zmm5 & 1 (odd elements in .q1? Check low bit of [rsi+64] -> odd dwords!)
vpbroadcastd zmm10, [rsi + 0] ; all 1s
vptestmd k3, zmm4, zmm10      ; elements 1,3,5..15 have bit0=1 -> 0x5555; testn -> 0xAAAA
vptestnmd k4, zmm4, zmm10
kmovb ebx, k4                 ; low 8 bits = 0xAA

; VL=256 VPTERNLOGD (0xCA mux) zeros upper 256 bits of zmm3!
vmovdqu32 zmm3, [rsi + 64]    ; seed upper 256 non-zero
vmovdqu32 ymm11, [rsi + 64]
vmovdqu32 ymm12, [rsi + 64]
vpxord ymm13, ymm13, ymm13
vpternlogd ymm3, ymm11, ymm12, 0xCC ; copy B (ymm11 = [1..8]), must zero zmm3[511:256]!

; VL=128 VPROLD + VPCMPD
vmovdqu32 xmm14, [rsi + 64]   ; [1, 2, 3, 4]
vprold xmm15, xmm14, 1        ; [2, 4, 6, 8]
vprord xmm15, xmm15, 1        ; [1, 2, 3, 4]
vpcmpd k5, xmm14, xmm15, 0    ; all 4 equal -> 0xF
mov edi, 0xA
kmovw k6, edi
vpcmpd k5{k6}, xmm14, xmm15, 0 ; masked by 0xA -> 0xA
kmovw ecx, k5

hlt

align 64
.base:
; offset 0: 1, offset 4: 10, padding to 64
dd 1, 10, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
; offset 64: 1..16
dd 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16
; offset 128: q1 (8x i64)
dq -100, 50, 0x8000000000000000, 0x7FFFFFFFFFFFFFFF, 0, -1, 1000, -1000
; offset 192: q2 (8x i64)
dq -50, 60, 0x7FFFFFFFFFFFFFFF, 0x8000000000000000, -1, 1, 999, -999
; offset 256: sravq input (8x i64)
dq 0x40, 0x8000000000000000, -256, -1, 0x1234, -5, 0x100, 0x7FFFFFFFFFFFFFFF
; offset 320: sravq shift counts (8x u64)
dq 2, 0, 1, 100, 64, 63, 6, 63
