%ifdef CONFIG
{
  "RegData": {
    "RAX": "1"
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
jmp far [rsp]

hlt

.success:
mov rax, 1
hlt
