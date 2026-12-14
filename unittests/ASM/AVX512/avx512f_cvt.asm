%ifdef CONFIG
{
  "HostFeatures": ["AVX512F", "AVX512VL"],
  "RegData": {
    "RAX": "0x00000000B2D05E00",
    "RBX": "0x00000000FFFFFFFF",
    "RCX": "0x8000000000000000",
    "RDX": "0x43E0000000000000",
    "XMM0": [
      "0x0000002A00000000", "0xB2D05E00FFFFFFFF",
      "0xFFFFFFFFFFFFFFFF", "0xFFFFFFFFFFFFFFFF",
      "0x0000000000000000", "0x0000000000000000",
      "0x0000000000000000", "0x0000000000000000"
    ],
    "XMM1": [
      "0x0000002A00000000", "0x80000000FFFFFFD6",
      "0x80000000FFFFFFFF", "0x8000000080000000",
      "0x0000000000000000", "0x0000000000000000",
      "0x0000000000000000", "0x0000000000000000"
    ],
    "XMM2": [
      "0x3F80000000000000", "0x477FE000C0200000",
      "0x0000000000000000", "0x0000000000000000",
      "0x0000000000000000", "0x0000000000000000",
      "0x0000000000000000", "0x0000000000000000"
    ]
  }
}
%endif

lea rsi, [rel .dbls]

; 1. VCVTTPD2UDQ (8x f64 -> 8x u32, negative/overflow/NaN -> 0xFFFFFFFF)
vmovupd zmm10, [rsi]
vcvttpd2udq ymm0, zmm10

; 2. VCVTTPD2DQ (8x f64 -> 8x i32, overflow/NaN -> 0x80000000)
vcvttpd2dq ymm1, zmm10

; 3. Scalar unsigned/signed conversions: VCVTSS2USI (32), VCVTSD2USI (-1 -> 0xFFFFFFFF),
;    VCVTTSD2SI (64-bit NaN -> 0x8000000000000000), VCVTUSI2SD (2^63 -> 0x43E0000000000000)
lea rdi, [rel .scalars]
vmovss xmm11, [rdi]       ; 3000000000.0f
vcvtss2usi eax, xmm11
vmovsd xmm12, [rsi + 32]  ; -1.0
vcvtsd2usi ebx, xmm12
vmovsd xmm13, [rsi + 48]  ; NaN
vcvttsd2si rcx, xmm13

mov r8, 0x8000000000000000
vpxord xmm14, xmm14, xmm14
vcvtusi2sd xmm14, xmm14, r8
vmovq rdx, xmm14

; 4. FP16 <-> FP32 roundtrip (VCVTPS2PH + VCVTPH2PS)
vmovups xmm15, [rdi + 16] ; [0.0f, 1.0f, -2.5f, 65504.0f]
vcvtps2ph xmm16, xmm15, 0
vcvtph2ps xmm2, xmm16

hlt

align 64
.dbls:
dq 0x0000000000000000 ; 0:  0.0
dq 0x404559999999999A ; 8:  42.7
dq 0xC04559999999999A ; 16: -42.7
dq 0x41E65A0BC0000000 ; 24: 3000000000.0
dq 0xBFF0000000000000 ; 32: -1.0
dq 0x4415AF1D78B58C40 ; 40: 1e20
dq 0x7FF8000000000000 ; 48: qNaN
dq 0x43E0000000000000 ; 56: 2^63
align 16
.scalars:
dd 0x4F32D05E, 0, 0, 0 ; 3000000000.0f
dd 0x00000000, 0x3F800000, 0xC0200000, 0x477FE000 ; 0.0f, 1.0f, -2.5f, 65504.0f
