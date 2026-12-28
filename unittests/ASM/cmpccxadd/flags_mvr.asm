%ifdef CONFIG
{
  "RegData": {
    "R10": "0x929496989a9c9ea0"
  },
  "MemoryRegions": {
    "0x10000000": "4096"
  },
  "MemoryData": {
    "0x10000000": "0x4142434445464748"
  },
  "HostFeatures": ["CMPCCXADD"]
}
%endif

; Store incoming result
mov rbx, 0x5152535455565758
mov rax, [ABS 0x10000000]

; Need to set some flags here I think?
add rax, 1

cmpbxadd [ABS 0x10000000], rax, rbx

; Load the six memory results.
mov r10, [ABS 0x10000000]

hlt
