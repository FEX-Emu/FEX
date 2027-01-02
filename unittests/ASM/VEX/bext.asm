%ifdef CONFIG
{
  "RegData": {
      "RAX": "0xFEDCBA9876543210",
      "RBX": "0x0000000000000108",
      "RCX": "0x0000000076543210",
      "RDX": "0x0000000000000000",
      "RSI": "0x0000000000000000",
      "RDI": "0x000000000000ECA8",
      "R8": "0x0000000000000987",
      "R9": "0xFEDCBA9876543210",
      "R10": "0x0000000000000000",
      "R11": "0x0000000000000000",
      "R12": "0x0000001FDB97530E"
  },
  "HostFeatures": ["BMI3"]
}
%endif

; throughout, also test that the upper 16 bits of the immediate are ignored completely

; bit pattern to extract from
mov rax, 0xFEDCBA9876543210

; 32-bit registers

; bext ebx, eax, 0xFADE0A01 ; normal extraction
db 0xC4, 0b11100111, 0b01111000, 0xF7, 0b11011000
dd 0xFADE0A01

; bext ecx, eax, 0xEAAEFF00 ; extract entire register
db 0xC4, 0b11100111, 0b01111000, 0xF7, 0b11001000
dd 0xEAAEFF00

; bext edx, eax, 0x00000000 ; length = 0
db 0xC4, 0b11100111, 0b01111000, 0xF7, 0b11010000
dd 0x00000000

; bext esi, eax, 0x123410EE ; start > operand size
db 0xC4, 0b11100111, 0b01111000, 0xF7, 0b11110000
dd 0x123410EE

; bext edi, eax, 0xABCD420F ; length beyond top of operand
db 0xC4, 0b11100111, 0b01111000, 0xF7, 0b11111000
dd 0xABCD420F

; 64-bit registers

; bext r8, rax, 0xFADE0D1C ; normal extraction
db 0xC4, 0b01100111, 0b11111000, 0xF7, 0b11000000
dd 0xFADE0D1C

; bext r9, rax, 0xEAAEFF00 ; extract entire register
db 0xC4, 0b01100111, 0b11111000, 0xF7, 0b11001000
dd 0xEAAEFF00

; bext r10, rax, 0x00000000 ; length = 0
db 0xC4, 0b01100111, 0b11111000, 0xF7, 0b11010000
dd 0x00000000

; bext r11, rax, 0x123410EE ; start > operand size
db 0xC4, 0b01100111, 0b11111000, 0xF7, 0b11011000
dd 0x123410EE

; bext r12, rax, 0xABCD521B ; length beyond top of operand
db 0xC4, 0b01100111, 0b11111000, 0xF7, 0b11100000
dd 0xABCD521B

hlt
