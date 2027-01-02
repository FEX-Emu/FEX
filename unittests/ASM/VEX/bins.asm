%ifdef CONFIG
{
  "RegData": {
      "RAX": "0x0123456789ABCDEF",
      "RBX": "0x00000000765433DE",
      "RCX": "0x0000000089ABCDEF",
      "RDX": "0x0000000076543210",
      "RSI": "0x0000000076543210",
      "RDI": "0x00000000E6F7B210",
      "R8": "0xFEDCBADEF6543210",
      "R9": "0x0123456789ABCDEF",
      "R10": "0xFEDCBA9876543210",
      "R11": "0xFEDCBA9876543210",
      "R12": "0x3C4D5E6F7E543210",
      "R13": "0xFEDCBA9876543210"
  },
  "HostFeatures": ["BMI3"]
}
%endif

; throughout, also test that the upper 16 bits of the immediate are ignored completely

; bit pattern to extract from
mov rax, 0x0123456789ABCDEF

; bit pattern to insert into
mov r13, 0xFEDCBA9876543210

; 32-bit registers

; bins r13d, ebx, eax, 0xFADE0A01 ; normal insertion
db 0xC4, 0b11100111, 0b00010000, 0xF5, 0b11011000
dd 0xFADE0A01

; bins ecx, r13d, eax, 0xEAAEFF00 ; insert entire register
db 0xC4, 0b11100111, 0b00010000, 0xF5, 0b11001000
dd 0xEAAEFF00

; bins edx, r13d, eax, 0x00000000 ; length = 0
db 0xC4, 0b11100111, 0b00010000, 0xF5, 0b11010000
dd 0x00000000

; bins esi, r13d, eax, 0x123410EE ; start > operand size
db 0xC4, 0b11100111, 0b00010000, 0xF5, 0b11110000
dd 0x123410EE

; bins edi, r13d, eax, 0xABCD420F ; length beyond top of operand
db 0xC4, 0b11100111, 0b00010000, 0xF5, 0b11111000
dd 0xABCD420F

; 64-bit registers

; bins r8, r13, rax, 0xFADE0D1C ; normal insertion
db 0xC4, 0b01100111, 0b10010000, 0xF5, 0b11000000
dd 0xFADE0D1C

; bins r9, r13, rax, 0xEAAEFF00 ; insert entire register
db 0xC4, 0b01100111, 0b10010000, 0xF5, 0b11001000
dd 0xEAAEFF00

; bins r10, r13, rax, 0x00000000 ; length = 0
db 0xC4, 0b01100111, 0b10010000, 0xF5, 0b11010000
dd 0x00000000

; bins r11, r13, rax, 0x123410EE ; start > operand size
db 0xC4, 0b01100111, 0b10010000, 0xF5, 0b11011000
dd 0x123410EE

; bins r12, r13, rax, 0xABCD521B ; length beyond top of operand
db 0xC4, 0b01100111, 0b10010000, 0xF5, 0b11100000
dd 0xABCD521B

hlt
