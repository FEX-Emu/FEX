%ifdef CONFIG
{
  "RegData": {
    "RAX": "0x0095000000000000",
    "RBX": "0x0000000000950095",
    "R8": "0x929496989a9c9ea0",
    "R9": "0x929496989a9c9ea0",
    "R10": "0x929496989a9c9ea0",
    "R11": "0x4142434445464748",
    "R12": "0x4142434445464748",
    "R13": "0x4142434445464748"
  },
  "HostFeatures": ["CMPCCXADD"]
}
%endif

%macro save_flags 1
  pushfq
  pop rax
  ; Save only flags affected by sub.
  and rax, (1 << 11) | (1 << 7) | (1 << 6) | (1 << 4) | (1 << 2) | (1 << 0)

  mov word [rel .flags + (%1 * 2)], ax
%endmacro

mov rsp, 0xe000_1000

mov rax, 0x4142434445464748
mov qword [rel .data + 16 - 4], rax
mov qword [rel .data + 32 - 4], rax
mov qword [rel .data + 64 - 4], rax

mov qword [rel .data + 64 + 16 - 4], rax
mov qword [rel .data + 64 + 32 - 4], rax
mov qword [rel .data + 64 + 64 - 4], rax

; Check matching
mov rax, 0x4142434445464747
mov rbx, 0x5152535455565758
cmpnlexadd [rel .data + 16 - 4], rax, rbx
save_flags 0

mov rax, 0x4142434445464747
mov rbx, 0x5152535455565758
cmpnlexadd [rel .data + 32 - 4], rax, rbx
save_flags 1

mov rax, 0x4142434445464747
mov rbx, 0x5152535455565758
cmpnlexadd [rel .data + 64 - 4], rax, rbx
save_flags 2

; Check non-match
mov rax, 0x4142434445464749
mov rbx, 0x5152535455565758
cmpnlexadd [rel .data + 64 + 16 - 4], rax, rbx
save_flags 3

mov rax, 0x4142434445464749
mov rbx, 0x5152535455565758
cmpnlexadd [rel .data + 64 + 32 - 4], rax, rbx
save_flags 4

mov rax, 0x4142434445464749
mov rbx, 0x5152535455565758
cmpnlexadd [rel .data + 64 + 64 - 4], rax, rbx
save_flags 5

; Load 8 flags
mov rax, [rel .flags]
mov rbx, [rel .flags + 8]

; Load the six memory results.
mov r8, [rel .data + 16 - 4]
mov r9, [rel .data + 32 - 4]
mov r10, [rel .data + 64 - 4]
mov r11, [rel .data + 64 + 16 - 4]
mov r12, [rel .data + 64 + 32 - 4]
mov r13, [rel .data + 64 + 64 - 4]

hlt

align 4096
.data:
times 64 dq 0

.flags:
times 8 dw 0
