/* chkstk.S - stack probes, which the compiler calls for a function with more
 * than a page (4 KB) of local variables.
 *
 * Windows gives a thread its stack page by page: touching the guard page below
 * the used part adds the next one. A function that moves the stack pointer by
 * more than a page could jump over the guard page and crash; so every page in
 * between is touched, in order. (Usually part of the compiler's runtime
 * library, which VistaExt is built without. As in LLVM's compiler-rt,
 * lib/builtins/x86_64/chkstk.S and i386/chkstk.S.) */
#ifdef __x86_64__
/* rax: the size; changes nothing (the caller moves rsp afterwards) */
    .section .text$___chkstk_ms,"xr"
    .globl ___chkstk_ms
    .def ___chkstk_ms; .scl 2; .type 32; .endef
    .seh_proc ___chkstk_ms
___chkstk_ms:
    push %rcx
    .seh_pushreg %rcx
    push %rax
    .seh_pushreg %rax
    .seh_endprologue
    cmp $0x1000, %rax
    lea 24(%rsp), %rcx
    jb 2f
1:  sub $0x1000, %rcx
    test %rcx, (%rcx)
    sub $0x1000, %rax
    cmp $0x1000, %rax
    ja 1b
2:  sub %rax, %rcx
    test %rcx, (%rcx)
    pop %rax
    pop %rcx
    ret
    .seh_endproc
#else
/* eax: the size; returns with esp moved down by it, eax as it was */
    .section .text$_alloca,"xr"
    .globl __alloca
    .def __alloca; .scl 2; .type 32; .endef
__alloca:
    push %ecx
    cmp $0x1000, %eax
    lea 8(%esp), %ecx            /* esp before the call */
    jb 2f
1:  sub $0x1000, %ecx
    test %ecx, (%ecx)
    sub $0x1000, %eax
    cmp $0x1000, %eax
    ja 1b
2:  sub %eax, %ecx
    test %ecx, (%ecx)
    lea 4(%esp), %eax            /* where the return address is */
    mov %ecx, %esp
    mov -4(%eax), %ecx
    push (%eax)
    sub %esp, %eax
    ret
#endif
