%ifdef CONFIG
{
  "RegData": {
    "RAX": "1",
    "RBX": "0xe0000fe0",
    "RSP": "0xe00090f0"
  }
}
%endif

mov rsp, 0xe000_1000
mov ax, cs
lea edi, [rel .success]

; o64 far call/jmp behaviour:
; AMD/FEX: 32-bit RIP + 16-bit CS
; Intel: 64-bit RIP + 16-bit CS
; Expects AMD/FEX behaviour.
sub rsp, 16
mov [rsp], edi
mov [rsp+4], cs

mov rax, 0
o64 call far [rsp]

hlt

.success:
mov rax, 1
mov rbx, rsp
o64 retf 0x8100
