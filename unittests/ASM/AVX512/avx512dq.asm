%ifdef CONFIG
{
  "HostFeatures": ["AVX512F", "AVX512DQ", "AVX512VL"],
  "RegData": {
    "RAX": "0x000000000000007F",
    "RBX": "0x000000000000A53C",
    "RCX": "0x000000000000005A",
    "XMM0": [
      "0x0000000300000002", "0xFFFFFFFE00000001",
      "0x000000000000002A", "0x0000000000000000",
      "0x0000000000000000", "0x0000000000000000",
      "0x0000000000000000", "0x0000000000000000"
    ],
    "XMM1": [
      "0x000000000000002A", "0x8000000000000000",
      "0xFFFFFFFFFFFFFFD6", "0x8000000000000000",
      "0x0000000000000000", "0x0000000000000000",
      "0x0000000000000000", "0x0000000000000000"
    ],
    "XMM2": [
      "0x000000000000002A", "0x8000000000000000",
      "0xFFFFFFFFFFFFFFFF", "0xFFFFFFFFFFFFFFFF",
      "0x0000000000000000", "0x0000000000000000",
      "0x0000000000000000", "0x0000000000000000"
    ],
    "XMM3": [
      "0x3F400000C0A00000", "0x0000000000000000",
      "0x0000000000000000", "0x0000000000000000",
      "0x0000000000000000", "0x0000000000000000",
      "0x0000000000000000", "0x0000000000000000"
    ],
    "XMM4": [
      "0x0000000100000000", "0x0000000100000000",
      "0x0000000100000000", "0x0000000100000000",
      "0x0000000100000000", "0x0000000100000000",
      "0x0000000100000000", "0x0000000100000000"
    ]
  }
}
%endif

lea rsi, [rel .data]

; 1. VPMULLQ (256-bit): [0x100000001 * 0x100000002, 0xFFFFFFFF * 0xFFFFFFFF, 7 * 6, 0 * 9]
vmovdqu64 ymm10, [rsi + 0]
vmovdqu64 ymm11, [rsi + 32]
vpmullq ymm0, ymm10, ymm11

; 2. VCVTTPD2QQ & VCVTTPD2UQQ (64-bit int converts + overflow/negative indefinite)
vmovupd ymm12, [rsi + 64]  ; [42.7, 2^63, -42.7, NaN]
vcvttpd2qq ymm1, ymm12
vcvttpd2uqq ymm2, ymm12

; 3. VFPCLASSPS: [qNaN, +0, -0, +Inf, -Inf, denorm, -5.0, +5.0] with mask 0x7F (bits 0..6 match 0..6, bit 7 false!)
vmovups ymm13, [rsi + 96]
vfpclassps k1, ymm13, 0x7F
kmovw eax, k1

; 4. VRANGEPS & VREDUCEPS
vmovss xmm14, [rsi + 120]  ; -5.0f
vmovss xmm15, [rsi + 128]  ; 3.0f
vrangess xmm3, xmm14, xmm15, 0x03 ; max(|-5|,|3|) with sign of src1 -> -5.0f (0xC0A00000)
vmovss xmm16, [rsi + 132]  ; 3.75f
vreducess xmm17, xmm16, xmm16, 0x09 ; 3.75 - floor(3.75) = 0.75f (0x3F400000)
vinsertps xmm3, xmm3, xmm17, 0x10

; 5. VBROADCASTF32X2 + VANDPS/VXORPS + VPMOVM2D/D2M + VPMOVM2Q/Q2M
vbroadcastf32x2 zmm4, [rsi + 136] ; [0, 1] repeated 8x

mov edx, 0xA53C
kmovw k2, edx
vpmovm2d zmm18, k2
vpmovd2m k3, zmm18
kmovw ebx, k3

mov edx, 0x5A
kmovb k4, edx
vpmovm2q zmm19, k4
vpmovq2m k5, zmm19
kmovb ecx, k5

hlt

align 64
.data:
; offset 0: ma
dq 0x0000000100000001, 0x00000000FFFFFFFF, 7, 0
; offset 32: mb
dq 0x0000000100000002, 0x00000000FFFFFFFF, 6, 9
; offset 64: f64 convert input [42.7, 2^63, -42.7, qNaN]
dq 0x404559999999999A, 0x43E0000000000000, 0xC04559999999999A, 0x7FF8000000000000
; offset 96: fpclass floats [qNaN, +0, -0, +Inf, -Inf, denorm, -5.0, +5.0]
dd 0x7FC00000, 0x00000000, 0x80000000, 0x7F800000, 0xFF800000, 0x00000001, 0xC0A00000, 0x40A00000
; offset 128: 3.0f, 3.75f, 0, 1
dd 0x40400000, 0x40700000, 0, 1
