%ifdef CONFIG
{
  "HostFeatures": ["AVX512F", "AVX512BW", "AVX512VL"],
  "RegData": {
    "RAX": "0xF0F05555AAAA0F0F",
    "RBX": "0x000000000000ABCD",
    "RCX": "0x00000000000000FF",
    "XMM0": [
      "0x2019201B201D201F", "0x2011201320152017",
      "0x2009200B200D200F", "0x2001200320052007",
      "0x1019101B101D101F", "0x1011101310151017",
      "0x1009100B100D100F", "0x1001100310051007"
    ],
    "XMM1": [
      "0x0403020100000000", "0x0C0B0A0908070605",
      "0x1413121110000000", "0x1C1B1A1918171615",
      "0x2423222120000000", "0x2C2B2A2928272625",
      "0x3433323130000000", "0x3C3B3A3938373635"
    ],
    "XMM2": [
      "0x0000000000000000", "0xFF140A0000050A0F",
      "0x0000000000000000", "0x0000000000000000",
      "0x0000000000000000", "0x0000000000000000",
      "0x0000000000000000", "0x0000000000000000"
    ],
    "XMM3": [
      "0x0008000800080008", "0x0008000800080008",
      "0x0000000000000000", "0x0000000000000000",
      "0x0000000000000000", "0x0000000000000000",
      "0x0000000000000000", "0x0000000000000000"
    ]
  }
}
%endif

lea rsi, [rel .w1]
lea rdi, [rel .w2]
lea rbp, [rel .widx]

; 1. 64-bit byte mask roundtrip: VPMOVM2B <-> VPMOVB2M
mov r8, 0xF0F05555AAAA0F0F
kmovq k1, r8
vpmovm2b zmm10, k1
vpmovb2m k2, zmm10
kmovq rax, k2

; 2. 512-bit VPERMT2W (64-word = 128-byte table lookup!)
vmovdqu16 zmm0, [rsi]
vmovdqu16 zmm11, [rbp]
vpermt2w zmm0, zmm11, [rdi]

; 3. 512-bit VPSLLDQ (shift left by 3 bytes per 128-bit lane)
lea rdx, [rel .bytes]
vmovdqu8 zmm12, [rdx]
vpslldq zmm1, zmm12, 3

; 4. VPACKUSWB with masked memory load (k3 = 0xFF00 -> only high 8 bytes from [mem] active!)
lea rdx, [rel .pk1]
lea r9, [rel .pk2]
mov r10d, 0xFF00
kmovw k3, r10d
vmovdqu16 xmm13, [rdx]
vpackuswb xmm2{k3}{z}, xmm13, [r9]

; 5. VDBPSADBW (128-bit): each 4-byte diff between [10,10,...] and [12,12,...] is 4*2 = 8
lea rdx, [rel .sad1]
vmovdqu8 xmm14, [rdx]
vdbpsadbw xmm3, xmm14, [rdx + 16], 0x00

; 6. VPINSRW / VPEXTRW on xmm16/xmm17
vpxord xmm16, xmm16, xmm16
mov r11d, 0xABCD
vpinsrw xmm17, xmm16, r11d, 5
vpextrw ebx, xmm17, 5

; 7. VPSRAVW + VPCMPW
lea rdx, [rel .shw]
vmovdqu16 xmm18, [rdx]      ; [-16, -32, 64, 128, -1, 0, 32767, -32768]
vmovdqu16 xmm19, [rdx + 16] ; [2, 3, 4, 5, 16, 0, 1, 15]
vpsravw xmm20, xmm18, xmm19
vpcmpw k4, xmm20, [rdx + 32], 0 ; all 8 equal -> 0xFF
kmovb ecx, k4

hlt

align 64
.w1:
dw 0x1000,0x1001,0x1002,0x1003,0x1004,0x1005,0x1006,0x1007
dw 0x1008,0x1009,0x100A,0x100B,0x100C,0x100D,0x100E,0x100F
dw 0x1010,0x1011,0x1012,0x1013,0x1014,0x1015,0x1016,0x1017
dw 0x1018,0x1019,0x101A,0x101B,0x101C,0x101D,0x101E,0x101F
.w2:
dw 0x2000,0x2001,0x2002,0x2003,0x2004,0x2005,0x2006,0x2007
dw 0x2008,0x2009,0x200A,0x200B,0x200C,0x200D,0x200E,0x200F
dw 0x2010,0x2011,0x2012,0x2013,0x2014,0x2015,0x2016,0x2017
dw 0x2018,0x2019,0x201A,0x201B,0x201C,0x201D,0x201E,0x201F
.widx:
dw 63,61,59,57,55,53,51,49,47,45,43,41,39,37,35,33
dw 31,29,27,25,23,21,19,17,15,13,11,9,7,5,3,1
.bytes:
db 0x00,0x01,0x02,0x03,0x04,0x05,0x06,0x07,0x08,0x09,0x0A,0x0B,0x0C,0x0D,0x0E,0x0F
db 0x10,0x11,0x12,0x13,0x14,0x15,0x16,0x17,0x18,0x19,0x1A,0x1B,0x1C,0x1D,0x1E,0x1F
db 0x20,0x21,0x22,0x23,0x24,0x25,0x26,0x27,0x28,0x29,0x2A,0x2B,0x2C,0x2D,0x2E,0x2F
db 0x30,0x31,0x32,0x33,0x34,0x35,0x36,0x37,0x38,0x39,0x3A,0x3B,0x3C,0x3D,0x3E,0x3F
.pk1:
dw 1, 2, 3, 4, 5, 6, 7, 8
.pk2:
dw 15, 10, 5, -5, 0, 10, 20, 300
.sad1:
times 16 db 10
times 16 db 12
.shw:
dw -16, -32, 64, 128, -1, 0, 32767, -32768
dw 2, 3, 4, 5, 16, 0, 1, 15
dw -4, -4, 4, 4, -1, 0, 16383, -1
