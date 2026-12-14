%ifdef CONFIG
{
  "HostFeatures": ["AVX512F", "AVX512VL"],
  "RegData": {
    "RAX": "0x0000000000000001",
    "RBX": "0x0000000000000045",
    "RCX": "0x0000000000000005",
    "XMM0": [
      "0x3F8000003F800000", "0x3F8000003F800000",
      "0x3F8000003F800000", "0x3F8000003F800000",
      "0x3F8000003F800000", "0x3F8000003F800000",
      "0x3F8000003F800000", "0x3F8000003F800000"
    ],
    "XMM1": [
      "0x3F8000013F800001", "0x3F8000013F800001",
      "0x3F8000013F800001", "0x3F8000013F800001",
      "0x3F8000013F800001", "0x3F8000013F800001",
      "0x3F8000013F800001", "0x3F8000013F800001"
    ],
    "XMM2": [
      "0x4188000040E00000", "0x4188000040E00000",
      "0x4188000040E00000", "0x4188000040E00000",
      "0x4188000040E00000", "0x4188000040E00000",
      "0x4188000040E00000", "0x4188000040E00000"
    ],
    "XMM3": [
      "0x40E0000041880000", "0x40E0000041880000",
      "0x40E0000041880000", "0x40E0000041880000",
      "0x40E0000041880000", "0x40E0000041880000",
      "0x40E0000041880000", "0x40E0000041880000"
    ],
    "XMM4": [
      "0x3FC0000040400000", "0x4140000040400000",
      "0x0000000000000000", "0x0000000000000000",
      "0x0000000000000000", "0x0000000000000000",
      "0x0000000000000000", "0x0000000000000000"
    ]
  }
}
%endif

mov rsp, 0xe000_1000
lea rsi, [rel .fp]

; 1. Embedded rounding: 1.0f + 1e-8f
vbroadcastss zmm10, [rsi + 0]  ; 1.0f
vbroadcastss zmm11, [rsi + 4]  ; 1e-8f
vaddps zmm0, zmm10, zmm11, {rd-sae}  ; 1.0f (0x3F800000)
vaddps zmm1, zmm10, zmm11, {ru-sae}  ; nextafter(1.0f,2.0f) (0x3F800001)

; 2. VFMADDSUB213PS & VFMSUBADD213PS (masked + unmasked)
vbroadcastss zmm12, [rsi + 8]  ; 3.0f
vbroadcastss zmm13, [rsi + 12] ; 4.0f
vbroadcastss zmm14, [rsi + 16] ; 5.0f
vmovaps zmm2, zmm12
vfmaddsub213ps zmm2, zmm13, zmm14 ; even: 3*4-5=7 (0x40E00000), odd: 3*4+5=17 (0x41880000)

vmovaps zmm3, zmm12
mov edx, 0xFFFF
kmovw k1, edx
vfmsubadd213ps zmm3{k1}, zmm13, zmm14 ; even: 17, odd: 7

; 3. VCOMISS / VUCOMISS on xmm16/xmm17
vmovss xmm16, [rsi + 0]  ; 1.0f
vmovss xmm17, [rsi + 8]  ; 3.0f
vcomiss xmm16, xmm17     ; 1 < 3 -> CF=1
pushfq
pop rax
and rax, 0x45

vmovss xmm18, [rsi + 20] ; qNaN
vucomiss xmm16, xmm18    ; NaN -> ZF=PF=CF=1 (0x45)
pushfq
pop rbx
and rbx, 0x45

; 4. VCMPPS EQ_OQ (0) on 4 floats
vmovups xmm19, [rsi + 32] ; [1.0, 2.0, -0.0, NaN]
vmovups xmm20, [rsi + 48] ; [1.0, 3.0, +0.0, 1.0]
vcmpps k2, xmm19, xmm20, 0 ; elem 0 (1==1), elem 2 (-0==+0) -> 0b0101 = 5
kmovw ecx, k2

; 5. Special FP: VGETEXPPS(12)=3.0, VGETMANTPS(12)=1.5, VRNDSCALEPS(3.14, floor 2^-2)=3.0, VSCALEFPS(1.5, 3.0)=12.0
vmovss xmm21, [rsi + 24] ; 12.0f
vgetexpps xmm4, xmm21    ; [3.0, 0, 0, 0]
vgetmantps xmm22, xmm21, 0x00 ; [1.5, ...]
vinsertps xmm4, xmm4, xmm22, 0x10 ; lane1 = 1.5
vmovss xmm23, [rsi + 28] ; 3.14159f
vrndscaleps xmm24, xmm23, 0x29    ; 3.0f
vinsertps xmm4, xmm4, xmm24, 0x20 ; lane2 = 3.0
vscalefps xmm25, xmm22, xmm17     ; 1.5 * 2^3 = 12.0f
vinsertps xmm4, xmm4, xmm25, 0x30 ; lane3 = 12.0

hlt

align 64
.fp:
dd 0x3F800000 ; 0:  1.0f
dd 0x322BCC77 ; 4:  1e-8f
dd 0x40400000 ; 8:  3.0f
dd 0x40800000 ; 12: 4.0f
dd 0x40A00000 ; 16: 5.0f
dd 0x7FC00000 ; 20: qNaN
dd 0x41400000 ; 24: 12.0f
dd 0x40490FD8 ; 28: 3.14159f
; offset 32:
dd 0x3F800000, 0x40000000, 0x80000000, 0x7FC00000
; offset 48:
dd 0x3F800000, 0x40400000, 0x00000000, 0x3F800000
