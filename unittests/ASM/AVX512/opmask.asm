%ifdef CONFIG
{
  "HostFeatures": ["AVX512F", "AVX512DQ", "AVX512BW"],
  "RegData": {
    "RAX": "0x0000000000000088",
    "RBX": "0x0FF00FF00FF00FF0",
    "RCX": "0x000000000000F0F0",
    "RDX": "0xAABBCCDD11223344",
    "R8":  "0x00000000000000D0",
    "R9":  "0x000000000000000F",
    "R10": "0x0000000000000040",
    "R11": "0x0000000000000001",
    "R12": "0x0000000000000001",
    "R13": "0x0000000000000041",
    "R14": "0x00000000000000FF",
    "R15": "0x0000000000003478"
  }
}
%endif

mov rsp, 0xe000_1000
lea rsi, [rel .memval]

; KMOVB mem -> k1 -> GPR (zero-extended)
kmovb k1, [rsi]
kmovq rax, k1

; KANDQ / KANDNQ / KORQ / KXORQ / KXNORB / KADDW / KNOTD
mov rdi, 0xF0F0F0F0F0F0F0F0
mov rbp, 0x0FF00FF00FF00FF0
kmovq k1, rdi
kmovq k2, rbp
kandq k3, k1, k2      ; 0x00F000F000F000F0
kandnq k4, k1, k2     ; 0x0F000F000F000F00
korq k5, k3, k4       ; 0x0FF00FF00FF00FF0
kmovq rbx, k5

kxorw k6, k1, k2      ; 0xFF00
knotw k6, k6          ; 0x00FF
kmovq r14, k6

; KADDW: 0xF0F0 + 0x0FF0 = 0x100E0 -> truncated to 16-bit 0x00E0, then kxnorb
kmovw k1, edi         ; 0xF0F0
kmovw k2, ebp         ; 0x0FF0
kaddw k3, k1, k2      ; 0x00E0
kmovw k4, edi
kxorw k3, k3, k3
korw k3, k1, k3       ; 0xF0F0
kmovq rcx, k3

; KUNPCKBW & KUNPCKDQ
mov edi, 0x1234
mov ebp, 0x5678
kmovw k1, edi
kmovw k2, ebp
kunpckbw k3, k1, k2   ; (0x34 << 8) | 0x78 = 0x3478
kmovq r15, k3

mov edi, 0xAABBCCDD
mov ebp, 0x11223344
kmovd k1, edi
kmovd k2, ebp
kunpckdq k3, k1, k2   ; 0xAABBCCDD11223344
kmovq rdx, k3

; KSHIFTLB / KSHIFTRQ
mov edi, 0xABCD
kmovw k1, edi
kshiftlb k2, k1, 4    ; (0xCD << 4) & 0xFF = 0xD0
kmovq r8, k2

mov rdi, 0xF000000000000000
kmovq k1, rdi
kshiftrq k2, k1, 60   ; 0xF
kmovq r9, k2

; KORTESTB zero -> ZF=1, CF=0 (flags & 0x8D5 == 0x40)
mov edi, 0xFF00
kmovw k1, edi
kmovw k2, edi
kortestb k1, k2
pushfq
pop r10
and r10, 0x8D5

; KORTESTB all-1s -> ZF=0, CF=1 (0x01)
mov edi, 0xAA
mov ebp, 0x55
kmovb k1, edi
kmovb k2, ebp
kortestb k1, k2
pushfq
pop r11
and r11, 0x8D5

; KTESTW subset -> ZF=0, CF=1 (0x01)
mov edi, 0x0F0F
mov ebp, 0x0F00
kmovw k1, edi
kmovw k2, ebp
ktestw k1, k2
pushfq
pop r12
and r12, 0x8D5

; KTESTW k2==0 -> ZF=1, CF=1 (0x41)
xor ebp, ebp
kmovw k2, ebp
ktestw k1, k2
pushfq
pop r13
and r13, 0x8D5

hlt

align 8
.memval:
dq 0x1122334455667788
