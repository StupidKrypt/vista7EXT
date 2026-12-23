.text
.globl DllMainCRTStartup, _DllMainCRTStartup@12
DllMainCRTStartup:
_DllMainCRTStartup@12:
 movl $1, %eax
.ifdef X86
 ret $12
.else
 ret
.endif
.section .text2,"xr"
.incbin "enc.bin"
