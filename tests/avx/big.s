# One loop as Steam Audio's (phonon.dll: a filter, 41 MB of code), in a DLL with little or with much code (-defsym,BIG=1).
# float work(const float *in, int n): the sum of n * 8 numbers' halves
.text
.globl DllMainCRTStartup, work, asks
DllMainCRTStartup:
 movl $1, %eax
 ret
work:
 vxorps %ymm0, %ymm0, %ymm0
1:
 vaddps (%rcx), %ymm0, %ymm0
 leaq 32(%rcx), %rcx
 vaddps %ymm0, %ymm0, %ymm1
 vsubps %ymm0, %ymm1, %ymm0
 decl %edx
 jne 1b
 vextractf128 $1, %ymm0, %xmm1
 vaddps %xmm1, %xmm0, %xmm0
 vhaddps %xmm0, %xmm0, %xmm0
 vhaddps %xmm0, %xmm0, %xmm0
 vzeroupper
 ret
asks:
 xorl %ecx, %ecx
 movl $-1, %edx
 xgetbv
 shlq $32, %rdx
 orq %rdx, %rax
 ret
.ifdef BIG
 .fill 41000000, 1, 0x90
.endif
.section .drectve,"yn"
 .ascii " -export:work -export:asks"
