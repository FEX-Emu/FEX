%ifdef CONFIG
{
  "RegData": {
    "RAX": "0",
    "RBX": "0",
    "RCX": "0"
  },
  "HostFeatures": ["CMPCCXADD"]
}
%endif

mov rax, 0
mov rbx, 0

%assign i 0
%rep 64
  ; Just ensure that unaligned accesses are handled.
  cmpbexadd [rel .data + 64 - i], rax, rbx
  cmpbxadd [rel .data + 64 - i], rax, rbx
  cmplexadd [rel .data + 64 - i], rax, rbx
  cmplxadd [rel .data + 64 - i], rax, rbx
  cmpnbexadd [rel .data + 64 - i], rax, rbx
  cmpnbxadd [rel .data + 64 - i], rax, rbx
  cmpnlexadd [rel .data + 64 - i], rax, rbx
  cmpnlxadd [rel .data + 64 - i], rax, rbx
  cmpnoxadd [rel .data + 64 - i], rax, rbx
  cmpnpxadd [rel .data + 64 - i], rax, rbx
  cmpnsxadd [rel .data + 64 - i], rax, rbx
  cmpnzxadd [rel .data + 64 - i], rax, rbx
  cmpoxadd [rel .data + 64 - i], rax, rbx
  cmppxadd [rel .data + 64 - i], rax, rbx
  cmpsxadd [rel .data + 64 - i], rax, rbx
  cmpzxadd [rel .data + 64 - i], rax, rbx

  ; 32-bit as well
  cmpbexadd [rel .data + 64 - i], eax, ebx
  cmpbxadd [rel .data + 64 - i], eax, ebx
  cmplexadd [rel .data + 64 - i], eax, ebx
  cmplxadd [rel .data + 64 - i], eax, ebx
  cmpnbexadd [rel .data + 64 - i], eax, ebx
  cmpnbxadd [rel .data + 64 - i], eax, ebx
  cmpnlexadd [rel .data + 64 - i], eax, ebx
  cmpnlxadd [rel .data + 64 - i], eax, ebx
  cmpnoxadd [rel .data + 64 - i], eax, ebx
  cmpnpxadd [rel .data + 64 - i], eax, ebx
  cmpnsxadd [rel .data + 64 - i], eax, ebx
  cmpnzxadd [rel .data + 64 - i], eax, ebx
  cmpoxadd [rel .data + 64 - i], eax, ebx
  cmppxadd [rel .data + 64 - i], eax, ebx
  cmpsxadd [rel .data + 64 - i], eax, ebx
  cmpzxadd [rel .data + 64 - i], eax, ebx

  %assign i i+1
%endrep

hlt

align 4096
.data:
times 64 dq 0
