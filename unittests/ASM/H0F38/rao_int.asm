%ifdef CONFIG
{
  "RegData": {
    "RAX": "0x0000000099999999",
    "RBX": "0x0000000040424240",
    "RCX": "0x0000000055575759",
    "RDX": "0x0000000015111115",
    "R8": "0x9999999999999999",
    "R9": "0x4042424444424240",
    "R10": "0x5957575555575759",
    "R11": "0x1915151111151519"
  },
  "HostFeatures": ["RAO_INT"]
}
%endif

mov rsp, 0xe000_1000

mov rax, 0x4142434445464748

mov qword [rel .data], rax
mov qword [rel .data + 8], rax
mov qword [rel .data + 16], rax
mov qword [rel .data + 32], rax
mov qword [rel .data + 48], rax
mov qword [rel .data + 64], rax

mfence

mov rbx, 0x5857565554535251

aadd dword [rel .data], ebx
aand dword [rel .data + 4], ebx
aor dword [rel .data + 8], ebx
axor dword [rel .data + 12], ebx

aadd qword [rel .data + 16], rbx
aand qword [rel .data + 32], rbx
aor qword [rel .data + 48], rbx
axor qword [rel .data + 64], rbx

mfence

; Load the eight memory results.
mov eax, dword [rel .data]
mov ebx, dword [rel .data + 4]
mov ecx, dword [rel .data + 8]
mov edx, dword [rel .data + 12]
mov r8, qword [rel .data + 16]
mov r9, qword [rel .data + 32]
mov r10, qword [rel .data + 48]
mov r11, qword [rel .data + 64]

hlt

align 4096
.data:
times 12 dd 0
