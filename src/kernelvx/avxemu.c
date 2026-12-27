/* avxemu.c - AVX, AVX2, FMA and F16C where Windows or the processor has them not.
 *
 * The 256-bit registers need Windows' help (it must save them when it changes
 * threads, and says so in CR4.OSXSAVE); Vista and 7 without Service Pack 1 do not
 * give it, on any processor. A program must ask before it uses them (Intel's
 * manual, volume 1, 14.3). Some do not: they need Windows 10, where every PC they
 * support has AVX2, and end with "illegal instruction" (0xC000001D). Seen: the
 * Rockstar Games Launcher 1.0.111 at its first download, NVIDIA's 365.19 on Vista.
 *
 * Here that exception is taken, the instruction done in software, and the program
 * goes on behind it; so are those that follow, and the ordinary ones between them (avxplain.h): a loop costs one exception. Nothing of the program is changed. The upper halves of the
 * registers are kept per thread (per fiber: FLS); the lower halves are the SSE
 * registers of the exception's CONTEXT. Nearly every instruction is one of SSE's
 * (up to 4.2), done once per half: a small piece of code with that SSE
 * instruction, for XMM0 and XMM1, is made once and kept (stub). What SSE has not
 * is written out below.
 *
 * XGETBV is answered too: SSE only.
 *
 * CPUID still tells the truth: a program that asks keeps its own SSE code, which is
 * many times faster than this. An instruction not done here (AVX-512, AMD's
 * XOP...) ends as before. Used only where XGETBV says that Windows does not save
 * the registers, and never in a process with anti-cheat or anti-tamper protection
 * (guarded()). VX_NO_AVXEMU=1 switches it off. tests/avx compares every
 * instruction with a processor that has them. */
#include "kernelvx_int.h"
#include <winternl.h>

typedef union { BYTE b[16]; WORD w[8]; DWORD d[4]; ULONGLONG q[2]; float f[4]; double g[2]; } __attribute__((aligned(16))) v128;
typedef struct { v128 r[16]; } uppers;

/* ---- two pieces of assembly ----------------------------------------------- */
/* avx_run(r, code): calls the code with XMM0, XMM1, (E)AX, (E)CX, (E)DX and MXCSR
 *     from r, and puts them and the flags back there.
 * avx_copy(to, from, n, fault): copies 1, 2, 4, 8 or 16 bytes in one move. If the memory
 *     is not there, avx_exception() below sends the thread to avx_copy_fail:
 *     returns 1, *fault filled. */
typedef struct { v128 a, b; ULONG_PTR ax, cx, dx, flags; DWORD mx, mxold; } run_regs;
typedef struct { ULONG_PTR addr, code; } fault_info;
void avx_run(run_regs *r, const void *code) __asm__("avx_run");
int avx_copy(void *to, const void *from, SIZE_T n, fault_info *f) __asm__("avx_copy");
extern BYTE avx_copy_fail[] __asm__("avx_copy_fail");

#ifdef _WIN64
__asm__(".text\n.p2align 4\navx_run:\n"
        "  pushq %rbx\n  movq %rcx, %rbx\n  movq %rdx, %r11\n"
        "  stmxcsr 68(%rbx)\n  ldmxcsr 64(%rbx)\n  movups (%rbx), %xmm0\n  movups 16(%rbx), %xmm1\n"
        "  movq 32(%rbx), %rax\n  movq 40(%rbx), %rcx\n  movq 48(%rbx), %rdx\n  call *%r11\n"
        "  pushfq\n  popq 56(%rbx)\n  movups %xmm0, (%rbx)\n  movq %rax, 32(%rbx)\n  movq %rcx, 40(%rbx)\n"
        "  stmxcsr 64(%rbx)\n  ldmxcsr 68(%rbx)\n  popq %rbx\n  ret\n"
        ".p2align 4\navx_copy:\n"
        "  cmpq $16, %r8\n  je 16f\n  cmpq $8, %r8\n  je 8f\n  cmpq $4, %r8\n  je 4f\n  cmpq $2, %r8\n  je 2f\n"
        "  movb (%rdx), %al\n  movb %al, (%rcx)\n  jmp 9f\n2: movw (%rdx), %ax\n  movw %ax, (%rcx)\n  jmp 9f\n"
        "4: movl (%rdx), %eax\n  movl %eax, (%rcx)\n  jmp 9f\n8: movq (%rdx), %rax\n  movq %rax, (%rcx)\n  jmp 9f\n"
        "16: movups (%rdx), %xmm0\n  movups %xmm0, (%rcx)\n9: xorl %eax, %eax\n  ret\n"
        "avx_copy_fail:\n  movq %rdx, (%r9)\n  movq %r8, 8(%r9)\n  movl $1, %eax\n  ret\n");
#else
__asm__(".text\n.p2align 4\navx_run:\n"
        "  pushl %ebx\n  movl 8(%esp), %ebx\n  pushl %esi\n  movl 16(%esp), %esi\n"
        "  stmxcsr 52(%ebx)\n  ldmxcsr 48(%ebx)\n  movups (%ebx), %xmm0\n  movups 16(%ebx), %xmm1\n"
        "  movl 32(%ebx), %eax\n  movl 36(%ebx), %ecx\n  movl 40(%ebx), %edx\n  call *%esi\n"
        "  pushfl\n  popl 44(%ebx)\n  movups %xmm0, (%ebx)\n  movl %eax, 32(%ebx)\n  movl %ecx, 36(%ebx)\n"
        "  stmxcsr 48(%ebx)\n  ldmxcsr 52(%ebx)\n  popl %esi\n  popl %ebx\n  ret\n"
        ".p2align 4\navx_copy:\n"
        "  movl 4(%esp), %ecx\n  movl 8(%esp), %edx\n  movl 12(%esp), %eax\n"
        "  cmpl $16, %eax\n  je 16f\n  cmpl $8, %eax\n  je 8f\n  cmpl $4, %eax\n  je 4f\n  cmpl $2, %eax\n  je 2f\n"
        "  movb (%edx), %al\n  movb %al, (%ecx)\n  jmp 9f\n2: movw (%edx), %ax\n  movw %ax, (%ecx)\n  jmp 9f\n"
        "4: movl (%edx), %eax\n  movl %eax, (%ecx)\n  jmp 9f\n8: movq (%edx), %xmm0\n  movq %xmm0, (%ecx)\n  jmp 9f\n"
        "16: movups (%edx), %xmm0\n  movups %xmm0, (%ecx)\n9: xorl %eax, %eax\n  ret\n"
        "avx_copy_fail:\n  movl 16(%esp), %eax\n  movl %edx, (%eax)\n  movl %ecx, 4(%eax)\n  movl $1, %eax\n  ret\n");
#endif

/* ---- the SSE instructions, made when first needed ------------------------- */
enum { SLOTS = 4096, SLOT = 16, ONES = 0xC1 /* ModRM: register 0 (XMM0, EAX), register 1 (XMM1, ECX) */ };
static BYTE *g_code_w, *g_code_x;       /* the same memory, once to write and once to run */
static DWORD g_keys[SLOTS];
static volatile LONG g_making;
static DWORD g_fls = FLS_OUT_OF_INDEXES, g_have;       /* CPUID 1, ECX */

/* prefix pp: none, 66, F3, F2; map: 0F, 0F 38, 0F 3A */
static const void *stub(int pp, int map, int op, BOOL w, int modrm, int imm)
{
    DWORD key = 0x80000000u | (DWORD)pp | (DWORD)map << 2 | (DWORD)op << 4 | (DWORD)(w != 0) << 12 | (DWORD)(imm >= 0) << 13 |
                (DWORD)(modrm & 63) << 14 | (DWORD)(imm >= 0 ? imm & 255 : 0) << 20;
    DWORD h = (key * 2654435761u) >> 20, i;
    const void *found = NULL;
    for (i = 0; i < SLOTS; i++, h = (h + 1) % SLOTS) {
        if (g_keys[h] == key) return g_code_x + h * SLOT;
        if (!g_keys[h]) break;
    }
    while (InterlockedExchange(&g_making, 1)) Sleep(0);
    for (i = 0; i < SLOTS && !found; i++, h = (h + 1) % SLOTS) {
        if (g_keys[h] == key) found = g_code_x + h * SLOT;
        else if (!g_keys[h]) {
            BYTE *c = g_code_w + h * SLOT;
            if (pp) *c++ = pp == 1 ? 0x66 : pp == 2 ? 0xF3 : 0xF2;
#ifdef _WIN64
            if (w) *c++ = 0x48;
#endif
            *c++ = 0x0F;
            if (map > 1) *c++ = map == 2 ? 0x38 : 0x3A;
            *c++ = (BYTE)op;
            *c++ = (BYTE)modrm;
            if (imm >= 0) *c++ = (BYTE)imm;
            *c = 0xC3;
            InterlockedExchange((volatile LONG *)&g_keys[h], (LONG)key);
            found = g_code_x + h * SLOT;
        }
    }
    InterlockedExchange(&g_making, 0);
    return found;
}

/* ---- one instruction ------------------------------------------------------ */
typedef struct {
    CONTEXT *c;
    v128 *lo, *hi;                  /* the registers' halves */
    DWORD *mx;
    BYTE i[16];                     /* the instruction */
    int got, len, map, pp, op, reg, rm, v, imm;     /* (got: how many bytes of i are there) */
    BOOL w, l, mem, bad;            /* W and L bits; an operand in memory; memory not there */
    ULONG_PTR ea, base, index_scale;
    int index;                      /* for gathers: the vector register, base without it */
    fault_info f;
#ifndef _WIN64
    v128 low[8];                    /* a CONTEXT's are not aligned there: a copy */
#endif
    BOOL wrote;                     /* the bad access was a write */
    DWORD raised;                   /* the floating-point exceptions of this instruction */
} insn;

static ULONG_PTR *gpr(CONTEXT *c, int n)
{
#ifdef _WIN64
    return (ULONG_PTR *)&c->Rax + n;            /* Rax, Rcx, Rdx, Rbx, Rsp, Rbp, Rsi, Rdi, R8... */
#else
    switch (n & 7) {
    case 0: return &c->Eax; case 1: return &c->Ecx; case 2: return &c->Edx; case 3: return &c->Ebx;
    case 4: return &c->Esp; case 5: return &c->Ebp; case 6: return &c->Esi; default: return &c->Edi;
    }
#endif
}
static ULONG_PTR *ip_of(CONTEXT *c)
{
#ifdef _WIN64
    return &c->Rip;
#else
    return &c->Eip;
#endif
}

/* An exception the program wants (MXCSR's masks) would have to be Windows' own, with the state before the
 * instruction: those are passed on (trapped). "Too small" is told also of exact results then, which cannot
 * be seen afterwards, so what calculates is not even begun with it (floats). */
static BOOL floats(insn *d) { return (*d->mx & 0x800) != 0; }
static BOOL calculates(int map, int op)
{
    return map == 1 ? op == 0x51 || (op >= 0x58 && op <= 0x5A) || op == 0x5C || op == 0x5E || op == 0x7C || op == 0x7D || op == 0xD0 : map == 3 && (op == 0x40 || op == 0x41);
}
static BOOL trapped(insn *d) { return (d->raised & ~(*d->mx >> 7) & 0x3F) != 0; }

static BOOL rd(insn *d, void *to, ULONG_PTR from, SIZE_T n)
{
    if (d->bad || avx_copy(to, (const void *)from, n, &d->f)) { d->bad = TRUE; return FALSE; }
    return TRUE;
}
static BOOL wr(insn *d, ULONG_PTR to, const void *from, SIZE_T n)
{
    if (trapped(d)) return TRUE;
    if (d->bad || avx_copy((void *)to, from, n, &d->f)) { d->bad = d->wrote = TRUE; return FALSE; }
    return TRUE;
}

static v128 zero(void) { v128 z; z.q[0] = z.q[1] = 0; return z; }

/* half h of the operand in register or memory */
static v128 src(insn *d, int h)
{
    v128 x;
    if (!d->mem) return h ? d->hi[d->rm] : d->lo[d->rm];
    x = zero();
    rd(d, &x, d->ea + 16 * h, 16);
    return x;
}
/* its first n bytes, the rest zero */
static v128 src_n(insn *d, SIZE_T n)
{
    v128 x = zero(), r;
    if (d->mem) rd(d, &x, d->ea, n);
    else {
        r = d->lo[d->rm];
        vx_memcpy(&x, &r, n);
    }
    return x;
}
static ULONGLONG src_gpr(insn *d, int n)
{
    ULONGLONG x = 0;
    if (d->mem) rd(d, &x, d->ea, n);
    else x = *gpr(d->c, d->rm);
    return n == 8 ? x : n == 4 ? (DWORD)x : n == 2 ? (WORD)x : (BYTE)x;
}
/* the result: done only when all memory was there */
static BOOL put(insn *d, int reg, v128 a, v128 b)
{
    if (d->bad || trapped(d)) return TRUE;
    d->lo[reg] = a;
    d->hi[reg] = d->l ? b : zero();
    return TRUE;
}
static BOOL put1(insn *d, v128 a)
{
    if (d->bad || trapped(d)) return TRUE;
    d->lo[d->reg] = a;
    d->hi[d->reg] = zero();
    return TRUE;
}
static BOOL put_gpr(insn *d, int reg, ULONGLONG x, BOOL wide)
{
    if (!d->bad && !trapped(d)) *gpr(d->c, reg) = wide ? (ULONG_PTR)x : (DWORD)x;
    return TRUE;
}

/* a = a <SSE instruction> b. FALSE: cannot be made */
static BOOL sse_regs(insn *d, run_regs *r, int pp, int map, int op, BOOL w, int modrm, int imm)
{
    const void *code = stub(pp, map, op, w, modrm, imm);
    if (!code) return FALSE;
    if (calculates(map, op) && !floats(d)) return FALSE;
    r->mx = (*d->mx & ~0x3Fu) | 0x1F80;             /* the program's rounding; no exceptions, their flags kept */
    avx_run(r, code);
    d->raised |= r->mx & 0x3F;
    return TRUE;
}
static BOOL sse(insn *d, int pp, int map, int op, v128 *a, const v128 *b, int imm)
{
    run_regs r;
    r.a = *a; r.b = *b;
    r.ax = r.cx = r.dx = 0;
    if (!sse_regs(d, &r, pp, map, op, FALSE, ONES, imm)) return FALSE;
    *a = r.a;
    return TRUE;
}

/* the kinds most instructions are of, each half by the same SSE instruction */
static BOOL two(insn *d, int imm)                   /* v, r/m -> reg */
{
    v128 a = d->lo[d->v], b = src(d, 0), ah = zero(), bh;
    if (!sse(d, d->pp, d->map, d->op, &a, &b, imm)) return FALSE;
    if (d->l) {
        ah = d->hi[d->v]; bh = src(d, 1);
        if (!sse(d, d->pp, d->map, d->op, &ah, &bh, imm)) return FALSE;
    }
    return put(d, d->reg, a, ah);
}
static BOOL one(insn *d, int imm)                   /* r/m -> reg */
{
    v128 a = zero(), b = src(d, 0), ah = zero(), bh;
    if (!sse(d, d->pp, d->map, d->op, &a, &b, imm)) return FALSE;
    if (d->l) {
        bh = src(d, 1);
        if (!sse(d, d->pp, d->map, d->op, &ah, &bh, imm)) return FALSE;
    }
    return put(d, d->reg, a, ah);
}
static BOOL scalar(insn *d, int n, int imm)         /* v with the lowest n bytes from r/m */
{
    v128 a = d->lo[d->v], b = src_n(d, n);
    return sse(d, d->pp, d->map, d->op, &a, &b, imm) && put1(d, a);
}
static BOOL count(insn *d, int imm, int modrm)      /* shifts: by an XMM register, or by a number */
{
    v128 a, b, ah = zero();
    run_regs r;
    BOOL by_imm = imm >= 0;
    r.ax = r.cx = r.dx = 0;
    b = by_imm ? zero() : src(d, 0);
    r.a = d->lo[by_imm ? d->rm : d->v]; r.b = b;
    if (!sse_regs(d, &r, d->pp, d->map, d->op, FALSE, modrm, imm)) return FALSE;
    a = r.a;
    if (d->l) {
        r.a = d->hi[by_imm ? d->rm : d->v]; r.b = b;
        if (!sse_regs(d, &r, d->pp, d->map, d->op, FALSE, modrm, imm)) return FALSE;
        ah = r.a;
    }
    return put(d, by_imm ? d->v : d->reg, a, ah);
}
static BOOL load(insn *d)
{
    v128 a = src(d, 0), b = zero();
    if (d->l) b = src(d, 1);
    return put(d, d->reg, a, b);
}
static BOOL store(insn *d)
{
    v128 a = d->lo[d->reg], b = d->hi[d->reg];
    if (!d->mem) return put(d, d->rm, a, b);
    /* (the far half first: if that is not there, nothing is written) */
    if (d->l) wr(d, d->ea + 16, &b, 16);
    wr(d, d->ea, &a, 16);
    return TRUE;
}
static BOOL store_n(insn *d, const void *from, int n)
{
    wr(d, d->ea, from, n);
    return TRUE;
}
/* n elements half as wide (or a quarter, an eighth) -> reg */
static BOOL widen(insn *d, int n)
{
    v128 b, a = zero(), ah = zero(), s;
    b = d->l && n == 8 ? src(d, 0) : src_n(d, d->l ? n * 2 : n);
    if (!sse(d, d->pp, d->map, d->op, &a, &b, -1)) return FALSE;
    if (d->l) {
        s = zero();
        vx_memcpy(&s, b.b + n, n);
        if (!sse(d, d->pp, d->map, d->op, &ah, &s, -1)) return FALSE;
    }
    return put(d, d->reg, a, ah);
}
static BOOL narrow(insn *d)                         /* 2 doubles per half -> 64 bits */
{
    v128 a = zero(), b = src(d, 0), ah = zero(), bh;
    if (!sse(d, d->pp, d->map, d->op, &a, &b, -1)) return FALSE;
    if (d->l) {
        bh = src(d, 1);
        if (!sse(d, d->pp, d->map, d->op, &ah, &bh, -1)) return FALSE;
        a.q[1] = ah.q[0];
    }
    return put1(d, a);
}

/* ---- comparisons 8 to 31, which SSE has not ------------------------------- */
/* bit 0: less, 1: equal, 2: greater, 3: not comparable. For 0..15; 16..31 differ in the exceptions only */
static const BYTE g_true[16] = { 2, 1, 3, 8, 13, 14, 12, 7, 10, 9, 11, 0, 5, 6, 4, 15 };
static BOOL compare(insn *d, v128 *a, const v128 *b)
{
    int is_double = d->pp & 1, n = d->pp == 0 ? 4 : d->pp == 1 ? 2 : 1, i, quiet, sort;
    BYTE t = g_true[d->imm & 15];
    /* LT LE NLT NLE NGE NGT GE GT signal for every NaN, the others only for signalling ones; 16..31: the reverse */
    quiet = !((0x6666 >> (d->imm & 15)) & 1);
    if (d->imm & 16) quiet = !quiet;
    if (d->imm < 8) return sse(d, d->pp, 1, 0xC2, a, b, d->imm);
    {   /* the exceptions: those of the SSE comparison that signals alike */
        v128 x = *a;
        if (!sse(d, d->pp, 1, 0xC2, &x, b, quiet ? 0 : 1)) return FALSE;
    }
    if (d->pp == 3) is_double = 1;
    for (i = 0; i < n; i++) {
        ULONGLONG x = is_double ? a->q[i] : a->d[i], y = is_double ? b->q[i] : b->d[i];
        ULONGLONG sign = is_double ? 1ULL << 63 : 0x80000000u, inf = is_double ? 0x7FFULL << 52 : 0x7F800000u;
        ULONGLONG xa = x & ~sign, ya = y & ~sign;
        if (*d->mx & 0x40) {                        /* denormals are zero */
            if (!(xa & inf)) xa = 0;
            if (!(ya & inf)) ya = 0;
        }
        if (xa > inf || ya > inf) sort = 8;
        else {
            LONGLONG p = x & sign ? -(LONGLONG)xa : (LONGLONG)xa, q = y & sign ? -(LONGLONG)ya : (LONGLONG)ya;
            sort = p < q ? 1 : p == q ? 2 : 4;
        }
        if (is_double) a->q[i] = t & sort ? ~0ULL : 0;
        else a->d[i] = t & sort ? ~0u : 0;
    }
    return TRUE;
}

/* element i of a register pair, 4 or 8 bytes wide */
static ULONGLONG elem(const v128 *p, int i, int n) { return n == 8 ? p[i >> 1].q[i & 1] : p[i >> 2].d[i & 3]; }
static void set_elem(v128 *p, int i, int n, ULONGLONG x)
{
    if (n == 8) p[i >> 1].q[i & 1] = x;
    else p[i >> 2].d[i & 3] = (DWORD)x;
}

/* ---- FMA and F16C, in whole numbers --------------------------------------- */
/* SSE has neither. Done by the rules of IEEE 754 and of Intel's manual (volume 1, 14.5.2 and 11.5), exceptions'
 * flags included; the processor's own numbers with it would round twice. */
typedef struct { ULONGLONG h, l; } u128;
typedef struct { int m, max; } fmt;                 /* bits of the fraction; the exponent of infinity */
static const fmt g_half = { 10, 31 }, g_single = { 23, 255 }, g_double = { 52, 2047 };
enum { FI = 1, FD = 2, FO = 8, FU = 16, FP = 32, DAZ = 0x40, FTZ = 0x8000 };

static u128 shl(u128 x, int n)                      /* 0..127 */
{
    if (n >= 64) { x.h = x.l << (n - 64); x.l = 0; }
    else if (n) { x.h = x.h << n | x.l >> (64 - n); x.l <<= n; }
    return x;
}
static u128 shr_odd(u128 x, int n)                  /* what falls off is kept as the last bit */
{
    BOOL lost;
    if (n <= 0) return x;
    if (n > 127) { lost = (x.h | x.l) != 0; x.h = x.l = 0; }
    else if (n >= 64) { lost = x.l || (n > 64 && x.h << (128 - n)); x.l = x.h >> (n - 64); x.h = 0; }
    else { lost = (x.l << (64 - n)) != 0; x.l = x.l >> n | x.h << (64 - n); x.h >>= n; }
    x.l |= lost;
    return x;
}
static int top(u128 x)                              /* its highest bit; x is not 0 */
{
    int n = 127;
    if (!x.h) { x.h = x.l; n = 63; }
    while (!(x.h >> 63)) { x.h <<= 1; n--; }
    return n;
}
static u128 mul(ULONGLONG a, ULONGLONG b)
{
    ULONGLONG al = (DWORD)a, ah = a >> 32, bl = (DWORD)b, bh = b >> 32, x = al * bl, y = ah * bl + (x >> 32), z = al * bh + (DWORD)y;
    u128 r;
    r.l = z << 32 | (DWORD)x;
    r.h = ah * bh + (y >> 32) + (z >> 32);
    return r;
}
/* x without its last n bits; *more: something was there */
static ULONGLONG cut(u128 x, int n, int mode, BOOL neg, BOOL *more)
{
    u128 t = shr_odd(x, n - 2);                     /* two bits stay: the half, and whether there is more */
    int rest = (int)(t.l & 3);
    ULONGLONG r = t.l >> 2 | t.h << 62;
    *more = rest != 0;
    if (mode == 0 ? rest == 3 || (rest == 2 && (r & 1)) : mode == 1 ? neg && rest : mode == 2 ? !neg && rest : 0) r++;
    return r;
}
/* (-1)^neg * x * 2^e in a format; x is not 0 */
static ULONGLONG pack(BOOL neg, u128 x, int e, fmt f, int mode, BOOL ftz, DWORD *fl)
{
    ULONGLONG sign = neg ? (ULONGLONG)(f.max + 1) << f.m : 0, r;
    int n = top(x), ex = e + n + (f.max >> 1);
    BOOL more, tiny;
    x = shl(x, 127 - n);
    if (ex <= 0) {
        r = cut(x, 127 - f.m, mode, neg, &more);    /* too small also when rounded? */
        tiny = !(ex == 0 && r >> (f.m + 1));
        if (tiny && ftz) { *fl |= FU | FP; return sign; }
        r = cut(x, 128 - f.m - ex, mode, neg, &more);
        if (more) *fl |= tiny ? FU | FP : FP;
        return sign | r;
    }
    r = cut(x, 127 - f.m, mode, neg, &more);
    r += (ULONGLONG)(ex - 1) << f.m;                /* (its highest bit adds the one) */
    if (ex >= f.max || r >> f.m >= (unsigned)f.max) {
        *fl |= FO | FP;
        r = (ULONGLONG)f.max << f.m;
        if (mode == 3 || mode == (neg ? 2 : 1)) r--;
        return sign | r;
    }
    if (more) *fl |= FP;
    return sign | r;
}
/* a number's parts: 0 zero, 1 a number, 2 infinite, 3 NaN, 4 signalling NaN */
static int parts(ULONGLONG x, fmt f, BOOL daz, BOOL *neg, ULONGLONG *m, int *e, DWORD *den)
{
    *neg = (x >> f.m) & (f.max + 1) ? TRUE : FALSE;
    *e = (int)(x >> f.m) & f.max;
    *m = x & ((1ULL << f.m) - 1);
    if (*e == f.max) return !*m ? 2 : *m >> (f.m - 1) ? 3 : 4;
    if (!*e) {
        if (!*m || daz) return 0;
        *den = FD;
        *e = 1;
    } else *m |= 1ULL << f.m;
    *e -= (f.max >> 1) + f.m;
    return 1;
}
/* s[0] * s[1] + s[2]; nan: the order in which their NaNs count */
static ULONGLONG fma1(const ULONGLONG *s, const BYTE *nan, fmt f, BOOL neg_p, BOOL neg_c, DWORD mx, DWORD *flags)
{
    ULONGLONG m[3], quiet = 1ULL << (f.m - 1), inf = (ULONGLONG)f.max << f.m, sign = inf + (1ULL << f.m);
    int k[3], e[3], i, mode = (mx >> 13) & 3, ep, ec, d;
    BOOL neg[3], np, nc, bad, any = FALSE;
    DWORD den = 0;
    u128 p, c, t;
    for (i = 0; i < 3; i++) { k[i] = parts(s[i], f, (mx & DAZ) != 0, &neg[i], &m[i], &e[i], &den); any |= k[i] >= 3; }
    bad = (k[0] == 2 && !k[1]) || (k[1] == 2 && !k[0]);
    if (any) {
        for (i = 0; i < 3; i++) if (k[i] == 4) *flags |= FI;
        for (i = 0; k[nan[i]] < 3; i++) ;
        return s[nan[i]] | quiet;
    }
    np = neg[0] ^ neg[1] ^ neg_p; nc = neg[2] ^ neg_c;
    if (bad || ((k[0] == 2 || k[1] == 2) && k[2] == 2 && np != nc)) { *flags |= FI; return sign | inf | quiet; }
    *flags |= den;
    if (k[0] == 2 || k[1] == 2) return (np ? sign : 0) | inf;
    if (k[2] == 2) return (nc ? sign : 0) | inf;
    if (!k[0] || !k[1]) {
        if (!k[2]) return np == nc ? (np ? sign : 0) : mode == 1 ? sign : 0;
        t.h = 0; t.l = m[2];
        return pack(nc, t, e[2], f, mode, (mx & FTZ) != 0, flags);
    }
    p = mul(m[0], m[1]); ep = e[0] + e[1];
    d = 125 - top(p); p = shl(p, d); ep -= d;       /* both with their highest bit at 125: room for a sum */
    if (k[2]) {
        c.h = 0; c.l = m[2]; ec = e[2];
        d = 125 - top(c); c = shl(c, d); ec -= d;
        if (ec > ep || (ec == ep && (c.h > p.h || (c.h == p.h && c.l > p.l)))) {
            t = p; p = c; c = t;
            d = ep; ep = ec; ec = d;
            d = np; np = nc; nc = d;
        }
        c = shr_odd(c, ep - ec);
        if (np == nc) { t.l = p.l + c.l; t.h = p.h + c.h + (t.l < p.l); }
        else { t.l = p.l - c.l; t.h = p.h - c.h - (p.l < c.l); }
        if (!(t.h | t.l)) return mode == 1 ? sign : 0;
        p = t;
    }
    return pack(np, p, ep, f, mode, (mx & FTZ) != 0, flags);
}
/* The same for ordinary numbers with the processor's own, five to ten times as fast: rounded once, by Boldo and Melquiond's
 * way ("Emulation of FMA and correctly rounded sums: proved algorithms using rounding to odd", IEEE Transactions on
 * Computers, 2008): the sum before the last is rounded to odd, which keeps what the last rounding must know.
 * Only to nearest, and only with exponents where nothing gets too big or too small on the way; FALSE: not one of these. */
typedef union { double d; ULONGLONG u; } dbits;
static double odd_sum(double a, double b, BOOL *inexact)
{
    dbits s;
    double bb, err;
    s.d = a + b;
    bb = s.d - a;
    err = (a - (s.d - bb)) + (b - bb);
    if (err != 0) {
        *inexact = TRUE;
        if (!(s.u & 1)) { if ((err > 0) == (s.d > 0)) s.u++; else s.u--; }
    }
    return s.d;
}
static BOOL fast_single(const ULONGLONG *s, BOOL neg_p, BOOL neg_c, ULONGLONG *out, DWORD *flags)
{
    union { DWORD u; float f; } x[3], r;
    double p, sum;
    BOOL inexact = FALSE;
    int i;
    for (i = 0; i < 3; i++) {
        DWORD e = ((x[i].u = (DWORD)s[i]) >> 23) & 255;
        if (e - (127 - 40) > 80 && x[i].u << 1) return FALSE;       /* 2^-40 to 2^40, and zero */
    }
    if (neg_p) x[0].u ^= 0x80000000u;
    if (neg_c) x[2].u ^= 0x80000000u;
    p = (double)x[0].f * (double)x[1].f;                            /* exact: 48 bits */
    sum = odd_sum(p, (double)x[2].f, &inexact);
    r.f = (float)sum;
    if (inexact || (double)r.f != sum) *flags |= FP;
    *out = r.u;
    return TRUE;
}
static BOOL fast_double(const ULONGLONG *s, BOOL neg_p, BOOL neg_c, ULONGLONG *out, DWORD *flags)
{
    dbits a, b, c, r;
    double p, ep, ah, al, bh, bl, t, uh, ul, th, tl, v, bb;
    BOOL inexact = FALSE;
    a.u = s[0]; b.u = s[1]; c.u = s[2];
    if (((a.u >> 52) & 2047) - (1023 - 200) > 400 || ((b.u >> 52) & 2047) - (1023 - 200) > 400 || ((c.u >> 52) & 2047) - (1023 - 200) > 400) return FALSE;
    if (neg_p) a.u ^= 1ULL << 63;
    if (neg_c) c.u ^= 1ULL << 63;
    p = a.d * b.d;                                  /* p + ep: the product, by Dekker and Veltkamp */
    t = a.d * 134217729.0; ah = t - (t - a.d); al = a.d - ah;
    t = b.d * 134217729.0; bh = t - (t - b.d); bl = b.d - bh;
    ep = ((ah * bh - p) + ah * bl + al * bh) + al * bl;
    uh = c.d + ep; bb = uh - c.d; ul = (c.d - (uh - bb)) + (ep - bb);
    th = p + uh; bb = th - p; tl = (p - (th - bb)) + (uh - bb);
    v = odd_sum(tl, ul, &inexact);
    r.d = th + v;
    bb = r.d - th;
    if (inexact || (th - (r.d - bb)) + (v - bb) != 0) *flags |= FP;
    *out = r.u;
    return TRUE;
}
static BOOL fma(insn *d)
{
    /* which operand (reg, v, r/m) is a factor, a factor, the summand: 132, 213, 231 */
    static const BYTE order[3][3] = { { 0, 2, 1 }, { 1, 0, 2 }, { 1, 2, 0 } };
    static const BYTE nan[3][3] = { { 0, 1, 2 }, { 0, 1, 2 }, { 0, 1, 2 } };
    int kind = d->op & 15, form = (d->op >> 4) - 9, n = d->w ? 8 : 4, i, j;
    BOOL one_only = kind >= 9 && (kind & 1), neg_c;
    int all = one_only ? 1 : (d->l ? 32 : 16) / n;
    v128 o[3][2];
    DWORD was, quiet = 0x1F80;
    o[0][0] = d->lo[d->reg]; o[0][1] = d->hi[d->reg]; o[1][0] = d->lo[d->v]; o[1][1] = d->hi[d->v];
    o[2][0] = one_only ? src_n(d, n) : src(d, 0);
    o[2][1] = d->l && !one_only ? src(d, 1) : zero();
    if (!floats(d)) return FALSE;
    __asm__ volatile("stmxcsr %0\n ldmxcsr %1" : "=m"(was) : "m"(quiet));
    for (i = 0; i < all; i++) {
        ULONGLONG s[3], x;
        for (j = 0; j < 3; j++) s[j] = elem(o[order[form][j]], i, n);
        /* 6: fmaddsub (the even ones subtract), 7: fmsubadd; 8 9 fmadd, A B fmsub, C D fnmadd, E F fnmsub */
        neg_c = kind == 6 ? !(i & 1) : kind == 7 ? (i & 1) : (kind & 2) != 0;
        if ((*d->mx & 0x6000) || !(d->w ? fast_double : fast_single)(s, kind >= 12, neg_c, &x, &d->raised))
            x = fma1(s, nan[form], d->w ? g_double : g_single, kind >= 12, neg_c, *d->mx, &d->raised);
        set_elem(o[0], i, n, x);
    }
    __asm__ volatile("ldmxcsr %0" :: "m"(was));
    return one_only ? put1(d, o[0][0]) : put(d, d->reg, o[0][0], o[0][1]);
}
static DWORD from_half(WORD h, DWORD *fl)
{
    BOOL neg;
    ULONGLONG m;
    int e, k;
    DWORD den = 0, sign = (DWORD)(h & 0x8000) << 16;
    u128 x;
    k = parts(h, g_half, FALSE, &neg, &m, &e, &den);
    if (k == 4) *fl |= FI;
    if (k >= 2) return sign | 0x7F800000 | (DWORD)m << 13 | (k > 2 ? 0x400000 : 0);
    if (!k) return sign;
    /* (a denormal one is not told: a normal single) */
    x.h = 0; x.l = m;
    return (DWORD)pack(neg, x, e, g_single, 0, FALSE, fl);
}
static WORD to_half(DWORD s, int mode, BOOL daz, DWORD *fl)
{
    BOOL neg;
    ULONGLONG m;
    int e, k;
    WORD sign = (WORD)(s >> 16 & 0x8000);
    DWORD den = 0;
    u128 x;
    k = parts(s, g_single, daz, &neg, &m, &e, &den);
    if (k == 4) *fl |= FI;
    if (k >= 2) return (WORD)(sign | 0x7C00 | (DWORD)(m >> 13) | (k > 2 ? 0x200 : 0));
    if (!k) return sign;
    *fl |= den;
    x.h = 0; x.l = m;
    return (WORD)pack(neg, x, e, g_half, mode, FALSE, fl);
}

/* ---- the three tables of instructions -------------------------------------- */
#define ZF 0x40
#define FLAGS 0x8D5             /* OF SF ZF AF PF CF */
static BOOL set_flags(insn *d, ULONG_PTR f)
{
    if (!d->bad && !trapped(d)) d->c->EFlags = (d->c->EFlags & ~FLAGS) | ((DWORD)f & FLAGS);
    return TRUE;
}

static BOOL map1(insn *d)
{
    int pp = d->pp, op = d->op, h, i;
    v128 a, b;
    run_regs r;
    BOOL single = pp >= 2;
    int n = pp == 2 ? 4 : 8;                        /* the size of a scalar */
    switch (op) {
    case 0x10: case 0x11:
        if (!single) return op == 0x10 ? load(d) : store(d);
        if (d->mem) {
            if (op == 0x11) return store_n(d, &d->lo[d->reg], n);
            return put1(d, src_n(d, n));
        }
        a = d->lo[d->v];
        vx_memcpy(&a, op == 0x10 ? &d->lo[d->rm] : &d->lo[d->reg], n);
        if (op == 0x11) d->reg = d->rm;
        return put1(d, a);
    case 0x12:
        if (pp == 2) return one(d, -1);
        if (pp == 3) {
            if (d->l) return one(d, -1);
            a = src_n(d, 8); a.q[1] = a.q[0];
            return put1(d, a);
        }
        if (d->l || (pp == 1 && !d->mem)) return FALSE;
        a = d->lo[d->v];
        a.q[0] = d->mem ? src_n(d, 8).q[0] : d->lo[d->rm].q[1];
        return put1(d, a);
    case 0x16:
        if (pp == 2) return one(d, -1);
        if (pp == 3 || d->l || (pp == 1 && !d->mem)) return FALSE;
        a = d->lo[d->v];
        a.q[1] = src_n(d, 8).q[0];
        return put1(d, a);
    case 0x13: case 0x17:
        if (single || !d->mem || d->l) return FALSE;
        return store_n(d, &d->lo[d->reg].q[op == 0x17], 8);
    case 0x28: case 0x29:
        if (single) return FALSE;
        return op == 0x28 ? load(d) : store(d);
    case 0x2B: return !single && d->mem && store(d);
    case 0xE7: return pp == 1 && d->mem && store(d);
    case 0x6F: case 0x7F:
        if (pp != 1 && pp != 2) return FALSE;
        return op == 0x6F ? load(d) : store(d);
    case 0xF0: return pp == 3 && d->mem && load(d);
    case 0x14: case 0x15: case 0x54: case 0x55: case 0x56: case 0x57:
        return !single && two(d, -1);
    case 0x2A:
        if (!single) return FALSE;
        r.a = d->lo[d->v]; r.b = zero(); r.ax = r.dx = 0;
#ifndef _WIN64
        d->w = FALSE;
#endif
        r.cx = (ULONG_PTR)src_gpr(d, d->w ? 8 : 4);
        return sse_regs(d, &r, pp, 1, op, d->w, ONES, -1) && put1(d, r.a);
    case 0x2C: case 0x2D:
        if (!single) return FALSE;
#ifndef _WIN64
        d->w = FALSE;
#endif
        r.a = zero(); r.b = src_n(d, n); r.ax = r.cx = r.dx = 0;
        return sse_regs(d, &r, pp, 1, op, d->w, ONES, -1) && put_gpr(d, d->reg, r.ax, d->w);
    case 0x2E: case 0x2F:
        if (single) return FALSE;
        r.a = d->lo[d->reg]; r.b = src_n(d, pp ? 8 : 4); r.ax = r.cx = r.dx = 0;
        return sse_regs(d, &r, pp, 1, op, FALSE, ONES, -1) && set_flags(d, r.flags);
    case 0x50: case 0xD7: {
        DWORD mask = 0;
        int per = op == 0xD7 ? 16 : pp ? 2 : 4;
        if (single || d->mem || (op == 0xD7 && pp != 1)) return FALSE;
        for (h = 0; h <= d->l; h++) {
            a = src(d, h);
            for (i = 0; i < per; i++) mask |= (DWORD)(a.b[(i + 1) * (16 / per) - 1] >> 7) << (h * per + i);
        }
        return put_gpr(d, d->reg, mask, FALSE);
    }
    case 0x51: return single ? scalar(d, n, -1) : one(d, -1);
    case 0x52: case 0x53:
        if (pp & 1) return FALSE;
        return single ? scalar(d, 4, -1) : one(d, -1);
    case 0x58: case 0x59: case 0x5C: case 0x5D: case 0x5E: case 0x5F:
        return single ? scalar(d, n, -1) : two(d, -1);
    case 0x5A: return single ? scalar(d, n, -1) : pp ? narrow(d) : widen(d, 8);
    case 0x5B: return pp != 3 && one(d, -1);
    case 0xE6: return pp == 0 ? FALSE : pp == 2 ? widen(d, 8) : narrow(d);
    case 0x6E:
        if (pp != 1 || d->l) return FALSE;
#ifndef _WIN64
        d->w = FALSE;
#endif
        a = zero(); a.q[0] = src_gpr(d, d->w ? 8 : 4);
        return put1(d, a);
    case 0x7E:
        if (d->l) return FALSE;
        if (pp == 2) return put1(d, src_n(d, 8));
        if (pp != 1) return FALSE;
#ifndef _WIN64
        d->w = FALSE;
#endif
        if (d->mem) return store_n(d, &d->lo[d->reg], d->w ? 8 : 4);
        return put_gpr(d, d->rm, d->lo[d->reg].q[0], d->w);
    case 0xD6:
        if (pp != 1 || d->l) return FALSE;
        if (d->mem) return store_n(d, &d->lo[d->reg], 8);
        a = zero(); a.q[0] = d->lo[d->reg].q[0];
        d->reg = d->rm;
        return put1(d, a);
    case 0x70: return pp && one(d, d->imm);
    case 0x71: case 0x72: case 0x73: {
        int k = d->reg & 7;
        if (pp != 1 || d->mem || (op == 0x73 ? !(k == 2 || k == 3 || k == 6 || k == 7) : !(k == 2 || k == 4 || k == 6))) return FALSE;
        return count(d, d->imm, 0xC0 | k << 3);
    }
    case 0x77:
        if (pp || d->v) return FALSE;
        for (i = 0; i < (sizeof(void *) == 8 ? 16 : 8); i++) {
            d->hi[i] = zero();
            if (d->l) d->lo[i] = zero();
        }
        return TRUE;
    case 0x7C: case 0x7D: case 0xD0: return (pp & 1) && two(d, -1);
    case 0xAE:
        if (pp || !d->mem || d->l) return FALSE;
        if ((d->reg & 7) == 2) {
            DWORD m = 0;
            if (rd(d, &m, d->ea, 4)) *d->mx = m & 0xFFFF;
            return TRUE;
        }
        return (d->reg & 7) == 3 && store_n(d, d->mx, 4);
    case 0xC2:
        d->imm &= 31;
        a = d->lo[d->v];
        b = single ? src_n(d, n) : src(d, 0);
        if (!compare(d, &a, &b)) return FALSE;
        if (single) return put1(d, a);
        {
            v128 ah = zero();
            if (d->l) {
                ah = d->hi[d->v]; b = src(d, 1);
                if (!compare(d, &ah, &b)) return FALSE;
            }
            return put(d, d->reg, a, ah);
        }
    case 0xC4:
        if (pp != 1 || d->l) return FALSE;
        a = d->lo[d->v];
        a.w[d->imm & 7] = (WORD)src_gpr(d, 2);
        return put1(d, a);
    case 0xC5: return pp == 1 && !d->mem && !d->l && put_gpr(d, d->reg, d->lo[d->rm].w[d->imm & 7], FALSE);
    case 0xC6:
        if (single) return FALSE;
        a = d->lo[d->v]; b = src(d, 0);
        if (!sse(d, pp, 1, op, &a, &b, d->imm)) return FALSE;
        {
            v128 ah = d->hi[d->v];
            if (d->l) {
                b = src(d, 1);                      /* (doubles: two bits of the number for each half) */
                if (!sse(d, pp, 1, op, &ah, &b, pp ? d->imm >> 2 : d->imm)) return FALSE;
            }
            return put(d, d->reg, a, ah);
        }
    case 0xD1: case 0xD2: case 0xD3: case 0xE1: case 0xE2: case 0xF1: case 0xF2: case 0xF3: return pp == 1 && count(d, -1, ONES);
    case 0xF7: {
        ULONG_PTR to = *gpr(d->c, 7);
        if (pp != 1 || d->mem || d->l) return FALSE;
        for (i = 0; i < 16; i++) if (d->lo[d->rm].b[i] & 0x80) wr(d, to + i, &d->lo[d->reg].b[i], 1);
        return TRUE;
    }
    }
    if (pp == 1 && ((op >= 0x60 && op <= 0x6D) || (op >= 0x74 && op <= 0x76) || (op >= 0xD4 && op <= 0xFE && op != 0xFF))) return two(d, -1);
    return FALSE;
}

static BOOL map2(insn *d)
{
    int op = d->op, h, i, n = d->w ? 8 : 4, all = (d->l ? 32 : 16) / n;
    v128 a, x[2], y[2], o[2];
    if (d->pp != 1) return FALSE;
    if (op <= 0x0B) return two(d, -1);
    if ((op >= 0x96 && op <= 0x9F) || (op >= 0xA6 && op <= 0xAF) || (op >= 0xB6 && op <= 0xBF)) return fma(d);
    o[0] = o[1] = zero();
    switch (op) {
    case 0x0C: case 0x0D:
        if (d->w) return FALSE;
        for (h = 0; h <= d->l; h++) {
            v128 s = h ? d->hi[d->v] : d->lo[d->v], k = src(d, h);
            if (op == 0x0C) for (i = 0; i < 4; i++) o[h].d[i] = s.d[k.d[i] & 3];
            else for (i = 0; i < 2; i++) o[h].q[i] = s.q[(k.q[i] >> 1) & 1];
        }
        return put(d, d->reg, o[0], o[1]);
    case 0x0E: case 0x0F: case 0x17: {
        ULONGLONG and_ = 0, andn = 0, mask = op == 0x17 ? ~0ULL : op == 0x0E ? 0x8000000080000000ULL : 1ULL << 63;
        if (op != 0x17 && d->w) return FALSE;
        for (h = 0; h <= d->l; h++) {
            v128 s = h ? d->hi[d->reg] : d->lo[d->reg], k = src(d, h);
            for (i = 0; i < 2; i++) { and_ |= s.q[i] & k.q[i] & mask; andn |= ~s.q[i] & k.q[i] & mask; }
        }
        return set_flags(d, (and_ ? 0 : ZF) | (andn ? 0 : 1));
    }
    case 0x13: {
        if (d->w) return FALSE;
        a = d->l ? src(d, 0) : src_n(d, 8);
        if (!floats(d)) return FALSE;
        for (i = 0; i < (d->l ? 8 : 4); i++) o[i >> 2].d[i & 3] = from_half(a.w[i], &d->raised);
        return put(d, d->reg, o[0], o[1]);
    }
    case 0x18: case 0x58: case 0x19: case 0x59: case 0x78: case 0x79: {
        int s = op == 0x78 ? 1 : op == 0x79 ? 2 : op & 1 ? 8 : 4;
        if (d->w || (op == 0x19 && !d->l)) return FALSE;
        a = src_n(d, s);
        if (s == 1) a.w[0] = a.b[0] * 0x101;
        if (s <= 2) a.d[0] = a.w[0] * 0x10001u;
        if (s <= 4) a.d[1] = a.d[0];
        a.q[1] = a.q[0];
        return put(d, d->reg, a, a);
    }
    case 0x1A: case 0x5A:
        if (d->w || !d->l || !d->mem) return FALSE;
        a = src(d, 0);
        return put(d, d->reg, a, a);
    case 0x1C: case 0x1D: case 0x1E: return one(d, -1);
    case 0x41: return !d->l && one(d, -1);
    case 0x20: case 0x23: case 0x25: case 0x30: case 0x33: case 0x35: return widen(d, 8);
    case 0x21: case 0x24: case 0x31: case 0x34: return widen(d, 4);
    case 0x22: case 0x32: return widen(d, 2);
    case 0x2A: return d->mem && load(d);
    case 0x28: case 0x29: case 0x2B: case 0x37: case 0x38: case 0x39: case 0x3A: case 0x3B: case 0x3C: case 0x3D: case 0x3E:
    case 0x3F: case 0x40: return two(d, -1);
    case 0x16: case 0x36:
        if (!d->l || d->w) return FALSE;
        x[0] = src(d, 0); x[1] = src(d, 1);
        y[0] = d->lo[d->v]; y[1] = d->hi[d->v];
        for (i = 0; i < 8; i++) set_elem(o, i, 4, elem(x, (int)elem(y, i, 4) & 7, 4));
        return put(d, d->reg, o[0], o[1]);
    case 0x45: case 0x46: case 0x47:
        if (op == 0x46 && d->w) return FALSE;
        x[0] = d->lo[d->v]; x[1] = d->hi[d->v];
        y[0] = src(d, 0); if (d->l) y[1] = src(d, 1);
        for (i = 0; i < all; i++) {
            ULONGLONG s = elem(x, i, n), k = elem(y, i, n);
            if (op == 0x46) s = (ULONGLONG)((LONGLONG)(LONG)s >> (k > 31 ? 31 : k));
            else if (k >= (unsigned)n * 8) s = 0;
            else s = op == 0x45 ? s >> k : s << k;
            set_elem(o, i, n, s);
        }
        return put(d, d->reg, o[0], o[1]);
    case 0x2C: case 0x2D: case 0x2E: case 0x2F: case 0x8C: case 0x8E: {
        BOOL st = op == 0x8E || op == 0x2E || op == 0x2F;
        if (!d->mem || (op < 0x80 && d->w)) return FALSE;
        if (op < 0x80) { n = op & 1 ? 8 : 4; all = (d->l ? 32 : 16) / n; }
        x[0] = d->lo[d->v]; x[1] = d->hi[d->v];
        y[0] = d->lo[d->reg]; y[1] = d->hi[d->reg];
        for (i = 0; i < all; i++) {
            ULONGLONG t = 0;
            if (!((elem(x, i, n) >> (n * 8 - 1)) & 1)) continue;
            if (st) { t = elem(y, i, n); wr(d, d->ea + i * n, &t, n); }
            else { rd(d, &t, d->ea + i * n, n); set_elem(o, i, n, t); }
        }
        return st || put(d, d->reg, o[0], o[1]);
    }
    case 0x90: case 0x91: case 0x92: case 0x93: {   /* gathers: index 4 or 8 bytes, elements 4 or 8 */
        int in = op & 1 ? 8 : 4, cnt = all;
        if (!d->mem || d->index < 0 || d->index == d->reg || d->index == d->v || d->reg == d->v) return FALSE;
        if (in == 8 && n == 4) cnt = d->l ? 4 : 2;
        x[0] = d->lo[d->index]; x[1] = d->hi[d->index];
        y[0] = d->lo[d->v]; y[1] = d->hi[d->v];
        o[0] = d->lo[d->reg]; o[1] = d->hi[d->reg];
        for (i = 0; i < cnt; i++) {
            ULONGLONG t = 0, k = elem(x, i, in);
            LONG_PTR off = in == 8 ? (LONG_PTR)k : (LONG_PTR)(LONG)k;
            if (!((elem(y, i, n) >> (n * 8 - 1)) & 1)) continue;
            if (rd(d, &t, d->base + (ULONG_PTR)off * d->index_scale, n)) set_elem(o, i, n, t);
        }
        if (d->bad || trapped(d)) return TRUE;
        if (in == 8 && n == 4) {                    /* fewer elements than there is room for */
            if (!d->l) o[0].q[1] = 0;
            d->lo[d->reg] = o[0];
            d->hi[d->reg] = zero();
        } else put(d, d->reg, o[0], o[1]);
        d->lo[d->v] = d->hi[d->v] = zero();
        return TRUE;
    }
    case 0xDB: return !d->l && (g_have & 1 << 25) && one(d, -1);
    case 0xDC: case 0xDD: case 0xDE: case 0xDF: return (g_have & 1 << 25) && two(d, -1);
    }
    return FALSE;
}

static BOOL map3(insn *d)
{
    int op = d->op, h, i, n = d->w ? 8 : 4, imm = d->imm;
    v128 a, b, x[2], o[2];
    run_regs r;
    if (d->pp != 1) return FALSE;
    o[0] = o[1] = zero();
    switch (op) {
    case 0x00: case 0x01:
        if (!d->l || !d->w) return FALSE;
        x[0] = src(d, 0); x[1] = src(d, 1);
        for (i = 0; i < 4; i++) set_elem(o, i, 8, elem(x, (imm >> (2 * i)) & 3, 8));
        return put(d, d->reg, o[0], o[1]);
    case 0x02:
        if (d->w) return FALSE;
        for (h = 0; h <= d->l; h++) {
            a = h ? d->hi[d->v] : d->lo[d->v]; b = src(d, h);
            for (i = 0; i < 4; i++) o[h].d[i] = (imm >> (h * 4 + i)) & 1 ? b.d[i] : a.d[i];
        }
        return put(d, d->reg, o[0], o[1]);
    case 0x04: case 0x05:
        if (d->w) return FALSE;
        for (h = 0; h <= d->l; h++) {
            a = src(d, h);
            if (op == 4) for (i = 0; i < 4; i++) o[h].d[i] = a.d[(imm >> (2 * i)) & 3];
            else for (i = 0; i < 2; i++) o[h].q[i] = a.q[(imm >> (h * 2 + i)) & 1];
        }
        return put(d, d->reg, o[0], o[1]);
    case 0x06: case 0x46:
        if (!d->l || d->w) return FALSE;
        x[0] = src(d, 0); x[1] = src(d, 1);
        for (h = 0; h < 2; h++) {
            int k = imm >> (4 * h);
            if (k & 8) continue;
            o[h] = k & 2 ? x[k & 1] : k & 1 ? d->hi[d->v] : d->lo[d->v];
        }
        return put(d, d->reg, o[0], o[1]);
    case 0x08: case 0x09: return one(d, imm);
    case 0x0A: return scalar(d, 4, imm);
    case 0x0B: return scalar(d, 8, imm);
    case 0x0C: case 0x0D:
        for (h = 0; h <= d->l; h++) {
            o[h] = h ? d->hi[d->v] : d->lo[d->v]; b = src(d, h);
            if (!sse(d, 1, 3, op, &o[h], &b, op == 0x0C ? (imm >> (4 * h)) & 15 : (imm >> (2 * h)) & 3)) return FALSE;
        }
        return put(d, d->reg, o[0], o[1]);
    case 0x42:
        for (h = 0; h <= d->l; h++) {
            o[h] = h ? d->hi[d->v] : d->lo[d->v]; b = src(d, h);
            if (!sse(d, 1, 3, op, &o[h], &b, (imm >> (3 * h)) & 7)) return FALSE;
        }
        return put(d, d->reg, o[0], o[1]);
    case 0x0E: case 0x0F: case 0x40: return two(d, imm);
    case 0x41: return !d->l && two(d, imm);
    case 0x44: return (g_have & 1 << 1) && two(d, imm);
    case 0xDF: return !d->l && (g_have & 1 << 25) && one(d, imm);
    case 0x14: case 0x15: case 0x16: case 0x17: {
        ULONGLONG t;
        int s = op == 0x14 ? 1 : op == 0x15 ? 2 : 4;
        if (d->l) return FALSE;
        a = d->lo[d->reg];
#ifdef _WIN64
        if (op == 0x16 && d->w) s = 8;
#endif
        t = s == 1 ? a.b[imm & 15] : s == 2 ? a.w[imm & 7] : s == 4 ? a.d[imm & 3] : a.q[imm & 1];
        return d->mem ? store_n(d, &t, s) : put_gpr(d, d->rm, t, s == 8);
    }
    case 0x18: case 0x38:
        if (!d->l || d->w) return FALSE;
        o[0] = d->lo[d->v]; o[1] = d->hi[d->v];
        o[imm & 1] = src(d, 0);
        return put(d, d->reg, o[0], o[1]);
    case 0x19: case 0x39:
        if (!d->l || d->w) return FALSE;
        a = imm & 1 ? d->hi[d->reg] : d->lo[d->reg];
        if (d->mem) return store_n(d, &a, 16);
        d->reg = d->rm;
        return put1(d, a);
    case 0x1D: {
        int mode = imm & 4 ? (int)(*d->mx >> 13) & 3 : imm & 3;
        if (d->w) return FALSE;
        if (!floats(d)) return FALSE;
        x[0] = d->lo[d->reg]; x[1] = d->hi[d->reg];
        for (i = 0; i < (d->l ? 8 : 4); i++) o[0].w[i] = to_half(x[i >> 2].d[i & 3], mode, (*d->mx & DAZ) != 0, &d->raised);
        if (d->mem) return store_n(d, &o[0], d->l ? 16 : 8);
        d->reg = d->rm;
        return put1(d, o[0]);
    }
    case 0x20: case 0x22:
        if (d->l) return FALSE;
        a = d->lo[d->v];
#ifndef _WIN64
        n = 4;
#endif
        if (op == 0x20) a.b[imm & 15] = (BYTE)src_gpr(d, 1);
        else if (n == 8) a.q[imm & 1] = src_gpr(d, 8);
        else a.d[imm & 3] = (DWORD)src_gpr(d, 4);
        return put1(d, a);
    case 0x21:
        if (d->l) return FALSE;
        a = d->lo[d->v];
        /* (from memory there is one element only, whatever the number says) */
        b = d->mem ? src_n(d, 4) : d->lo[d->rm];
        return sse(d, 1, 3, op, &a, &b, d->mem ? imm & 0x3F : imm) && put1(d, a);
    case 0x4A: case 0x4B: case 0x4C: {
        int s = op == 0x4A ? 4 : op == 0x4B ? 8 : 1, m = (imm >> 4) & (sizeof(void *) == 8 ? 15 : 7), k;
        if (d->w) return FALSE;
        for (h = 0; h <= d->l; h++) {
            v128 c = h ? d->hi[m] : d->lo[m];
            o[h] = h ? d->hi[d->v] : d->lo[d->v]; b = src(d, h);
            for (i = 0; i < 16; i += s)
                if (c.b[i + s - 1] & 0x80) for (k = 0; k < s; k++) o[h].b[i + k] = b.b[i + k];
        }
        return put(d, d->reg, o[0], o[1]);
    }
    case 0x60: case 0x61: case 0x62: case 0x63:
        if (d->l) return FALSE;
        r.a = d->lo[d->reg]; r.b = src(d, 0);
        r.ax = *gpr(d->c, 0); r.dx = *gpr(d->c, 2); r.cx = 0;
#ifndef _WIN64
        d->w = FALSE;
#endif
        if (!sse_regs(d, &r, 1, 3, op, d->w && !(op & 2), ONES, imm)) return FALSE;
        if (d->bad || trapped(d)) return TRUE;
        if (op & 1) put_gpr(d, 1, r.cx, FALSE);
        else { d->lo[0] = r.a; d->hi[0] = zero(); }
        return set_flags(d, r.flags);
    }
    return FALSE;
}

/* ---- reading it ------------------------------------------------------------ */
/* FALSE: not a VEX instruction */
static BOOL decode(insn *d, ULONG_PTR ip)
{
    const BYTE *p = d->i;
    ULONG_PTR seg = 0;
    BOOL addr32 = FALSE;
    int r = 0, x = 0, b = 0, mod, rm;
    d->got = 0;
    /* (the instruction may end where the memory does) */
    if ((ip & 4095) <= 4096 - 16) { if (avx_copy(d->i, (void *)ip, 16, &d->f)) { d->i[0] = 0; return FALSE; } d->got = 16; }
    else {
        for (r = 0; r < 16; r++) d->i[r] = 0;
        r = 0;
        for (; d->got < 15; d->got++) if (avx_copy(d->i + d->got, (void *)(ip + d->got), 1, &d->f)) break;
    }
    for (;; p++) {
        if (p - d->i > 4) return FALSE;
#ifdef _WIN64
        if (*p == 0x65) seg = (ULONG_PTR)NtCurrentTeb();
        else if (*p == 0x64) return FALSE;          /* (FS: nothing of a program's there) */
#else
        if (*p == 0x64) seg = (ULONG_PTR)NtCurrentTeb();
        else if (*p == 0x65) return FALSE;
#endif
        else if (*p == 0x67) addr32 = TRUE;
        else if (*p != 0x2E && *p != 0x36 && *p != 0x3E && *p != 0x26) break;
    }
    if (*p != 0xC4 && *p != 0xC5) return FALSE;
#ifndef _WIN64
    if ((p[1] & 0xC0) != 0xC0 || addr32) return FALSE;      /* LES, LDS; 16-bit addresses */
#endif
    r = p[1] & 0x80 ? 0 : 8;
    if (*p == 0xC5) { d->map = 1; d->w = FALSE; p++; }
    else {
        x = p[1] & 0x40 ? 0 : 8;
        b = p[1] & 0x20 ? 0 : 8;
        d->map = p[1] & 31;
        d->w = p[2] >> 7;
        p += 2;
    }
    d->v = (~*p >> 3) & 15;
    d->l = (*p >> 2) & 1;
    d->pp = *p & 3;
    d->op = p[1];
    p += 2;
#ifndef _WIN64
    r = x = b = 0;
    d->v &= 7;
#endif
    if (d->map < 1 || d->map > 3) return FALSE;
    d->mem = FALSE;
    d->imm = 0;
    if (d->map != 1 || d->op != 0x77) {
        mod = *p >> 6; rm = *p & 7;
        d->reg = ((*p >> 3) & 7) | r;
        p++;
        d->index = -1;
        if (mod == 3) d->rm = rm | b;
        else {
            BOOL rip = FALSE;
            d->mem = TRUE;
            d->ea = 0;
            if (rm == 4) {
                int s = *p >> 6, ix = ((*p >> 3) & 7) | x, bs = (*p & 7);
                p++;
                if (bs == 5 && !mod) { d->ea = (ULONG_PTR)(LONG_PTR)*(const LONG UNALIGNED *)p; p += 4; }
                else d->ea = *gpr(d->c, bs | b);
                d->index = ix;
                d->index_scale = (ULONG_PTR)1 << s;
                if (d->map == 2 && d->op >= 0x90 && d->op <= 0x93) d->base = 0;       /* a gather's: added per element */
                else if (ix != 4) d->ea += *gpr(d->c, ix) << s;
            } else if (rm == 5 && !mod) {
                d->ea = (ULONG_PTR)(LONG_PTR)*(const LONG UNALIGNED *)p;
                p += 4;
                rip = sizeof(void *) == 8;
            } else d->ea = *gpr(d->c, rm | b);
            if (mod == 1) d->ea += (LONG_PTR)(signed char)*p++;
            else if (mod == 2) { d->ea += (LONG_PTR)*(const LONG UNALIGNED *)p; p += 4; }
            if (rip) d->ea += ip + (p - d->i) + (d->map == 3 || (d->map == 1 && ((d->op >= 0x70 && d->op <= 0x73) || d->op == 0xC2 || (d->op >= 0xC4 && d->op <= 0xC6))));
            if (addr32) {
                if (d->map == 2 && d->op >= 0x90 && d->op <= 0x93) return FALSE;
                d->ea = (DWORD)d->ea;
            }
            d->ea += seg;
            d->base = d->ea;
        }
        if (d->map == 3 || (d->map == 1 && ((d->op >= 0x70 && d->op <= 0x73) || d->op == 0xC2 || (d->op >= 0xC4 && d->op <= 0xC6)))) d->imm = *p++;
    }
    d->len = (int)(p - d->i);
    return d->len <= 15;
}

/* One instruction at c's address: 1 done (c goes on behind it), 0 not one that is done here,
 * -1 its memory is not there (d->f). Also called by tests/avx. */
static int avx_step(insn *d, CONTEXT *c, uppers *u)
{
    BOOL ok;
    ULONG_PTR *ip = ip_of(c);
    d->c = c;
    d->hi = u->r;
#ifdef _WIN64
    d->lo = (v128 *)c->FltSave.XmmRegisters;
    d->mx = &c->MxCsr;
#else
    d->lo = d->low;
    vx_memcpy(d->low, c->ExtendedRegisters + 160, sizeof(d->low));
    d->mx = (DWORD *)(c->ExtendedRegisters + 24);
#endif
    d->bad = d->wrote = FALSE;
    d->raised = 0;
    if (!decode(d, *ip)) {
        /* XGETBV, asked without looking first whether Windows has it (CPUID's OSXSAVE; the Epic Games Launcher does
         * if the processor has AVX2): Windows saves the x87 and SSE registers, not AVX's. */
        if (d->i[0] != 0x0F || d->i[1] != 0x01 || d->i[2] != 0xD0 || (DWORD)*gpr(c, 1)) return 0;
        *gpr(c, 0) = 3; *gpr(c, 2) = 0;
        *ip += 3;
        return 1;
    }
    ok = d->map == 1 ? map1(d) : d->map == 2 ? map2(d) : map3(d);
    if (!ok) return 0;
    if (d->bad) return -1;
    if (trapped(d)) return 0;
    *d->mx |= d->raised;
#ifdef _WIN64
    c->FltSave.MxCsr = c->MxCsr;
#else
    vx_memcpy(c->ExtendedRegisters + 160, d->low, sizeof(d->low));
#endif
    *ip += d->len;
    return 1;
}

#include "avxplain.h"

/* ---- in a program ---------------------------------------------------------- */
static void WINAPI free_uppers(void *p) { if (p) VirtualFree(p, 0, MEM_RELEASE); }

/* Protected programs watch over their own running and are left alone: nothing is done in a process with an
 * anti-cheat, or for code that is encrypted in its file (as the Rockstar launcher's is: Vista ends there). */
static volatile LONG g_off;
/* Modules looked at: where each begins and ends. NULL: never used; FREE: unloaded; BUSY: being written. */
enum { FINE = 256 };
#define FREE ((void *)1)
#define BUSY ((void *)2)
static void *volatile g_fine[FINE];
static volatile ULONG_PTR g_fine_end[FINE];
static const WCHAR *const g_guards[] = { L"EasyAntiCheat", L"BEClient", L"BattlEye", L"GameGuard", L"npggNT", L"XIGNCODE", L"x3_x", L"EAAntiCheat", L"RobloxPlayerBeta", L"netc.dll" };

static BOOL guard_name(const WCHAR *path)
{
    const WCHAR *n = path;
    int i, k;
    for (; *path; path++) if (*path == '\\') n = path + 1;
    for (i = 0; i < (int)(sizeof(g_guards) / sizeof(g_guards[0])); i++) {
        for (k = 0; g_guards[i][k] && ((n[k] | 32) == (g_guards[i][k] | 32)); k++) ;
        if (!g_guards[i][k]) return TRUE;
    }
    return FALSE;
}
/* Encrypted or packed: the bytes of a code section are spread evenly. 256 * the sum of the squares of their shares
 * is 1.03 for such 8 KB, and 5 to 30 for processor code (the lowest seen, a table in it: 2.4). */
static BOOL file_guarded(HMODULE m)
{
    static const char *const own[] = { ".vmp", ".themida", ".winlice", ".byfron", ".enigma" };
    WCHAR path[MAX_PATH];
    BYTE *b = VirtualAlloc(NULL, 8192, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    HANDLE f = INVALID_HANDLE_VALUE;
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)m;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)((BYTE *)m + dos->e_lfanew);
    IMAGE_SECTION_HEADER *s = IMAGE_FIRST_SECTION(nt);
    DWORD n = GetModuleFileNameW(m, path, MAX_PATH), got;
    int i, k, j;
    BOOL bad = TRUE;                                /* what cannot be looked at counts as protected */
    if (b && n && n < MAX_PATH)
        f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) goto done;
    for (i = 0; i < nt->FileHeader.NumberOfSections; i++, s++) {
        int even = 0, looked = 0;
        for (k = 0; k < (int)(sizeof(own) / sizeof(own[0])); k++) {
            for (j = 0; own[k][j] && s->Name[j] == (BYTE)own[k][j]; j++) ;
            if (!own[k][j]) goto done;
        }
        if (!(s->Characteristics & IMAGE_SCN_MEM_EXECUTE) || s->SizeOfRawData < 8192) continue;
        for (k = 0; k < 8; k++) {
            DWORD h[256], sum = 0;
            if (SetFilePointer(f, (LONG)(s->PointerToRawData + (s->SizeOfRawData - 8192) / 8 * k), NULL, FILE_BEGIN) == INVALID_SET_FILE_POINTER ||
                !ReadFile(f, b, 8192, &got, NULL) || got != 8192) goto done;
            vx_memset(h, 0, sizeof(h));
            for (j = 0; j < 8192; j++) h[b[j]]++;
            for (j = 0; j < 256; j++) sum += h[j] * h[j];
            looked++;
            even += sum < 8192 / 256 * 8192 / 2 * 3;                            /* 1.5 */
        }
        if (even * 2 > looked) goto done;
    }
    bad = FALSE;
done:
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    if (b) VirtualFree(b, 0, MEM_RELEASE);
    return bad;
}
static BOOL known_fine(ULONG_PTR ip)
{
    int i;
    void *b;
    for (i = 0; i < FINE && (b = g_fine[i]); i++)
        if ((ULONG_PTR)b > 0xFFFF && ip >= (ULONG_PTR)b && ip < g_fine_end[i] && g_fine[i] == b) return TRUE;
    return FALSE;
}
static BOOL module_guarded(HMODULE m)
{
    int i;
    void *was;
    if (known_fine((ULONG_PTR)m)) return FALSE;
    if (file_guarded(m)) return TRUE;
    for (i = 0; i < FINE; i++) {                    /* (two threads at once: it is there twice, no more) */
        was = g_fine[i];
        if ((was && was != FREE) || InterlockedCompareExchangePointer(&g_fine[i], BUSY, was) != was) continue;
        g_fine_end[i] = (ULONG_PTR)m + ((IMAGE_NT_HEADERS *)((BYTE *)m + ((IMAGE_DOS_HEADER *)m)->e_lfanew))->OptionalHeader.SizeOfImage;
        InterlockedExchangePointer(&g_fine[i], m);
        break;
    }
    return FALSE;
}
/* the program and the code at ip. VirtualQuery only for a module's first instruction: Vista goes through all pages
 * of the section for it, 0.26 ms for 41 MB of code (Counter-Strike 2's phonon.dll), a hundred times the rest. */
static volatile LONG g_folder;                      /* the program's folder was looked through: nothing there */
static BOOL guard_folder(void);
static BOOL guarded(ULONG_PTR ip)
{
    MEMORY_BASIC_INFORMATION mi;
    if (g_off) return TRUE;
    if (!g_folder) {                                /* (at the first AVX instruction: hardly a program has one, and a folder can be big) */
        if (guard_folder()) { g_off = 1; return TRUE; }
        g_folder = 1;
    }
    if (module_guarded(GetModuleHandleW(NULL))) { g_off = 1; return TRUE; }
    if (known_fine(ip)) return FALSE;
    if (!VirtualQuery((void *)ip, &mi, sizeof(mi))) return TRUE;
    return mi.Type == MEM_IMAGE && module_guarded((HMODULE)mi.AllocationBase);
}
/* an anti-cheat's DLL that comes later: from then on nothing is done any more */
typedef struct { ULONG flags; const UNICODE_STRING *full, *base; void *dll; ULONG size; } dll_note;
static void CALLBACK on_dll(ULONG why, const dll_note *n, void *ctx)
{
    WCHAR name[64];
    int i;
    (void)ctx;
    if (why != 1) {                                 /* unloaded: another may come to its address */
        for (i = 0; i < FINE; i++) InterlockedCompareExchangePointer(&g_fine[i], FREE, n->dll);
        return;
    }
    for (i = 0; i < 63 && i < n->base->Length / 2; i++) name[i] = n->base->Buffer[i];
    name[i] = 0;
    if (guard_name(name)) g_off = 1;
}
/* one is there already */
static BOOL guard_loaded(void)
{
    PEB_LDR_DATA *ldr = NtCurrentTeb()->Peb->LdrData;
    LIST_ENTRY *e;
    for (e = ldr->InLoadOrderModuleList.Flink; e != &ldr->InLoadOrderModuleList; e = e->Flink) {
        LDR_DATA_TABLE_ENTRY *m = CONTAINING_RECORD(e, LDR_DATA_TABLE_ENTRY, InLoadOrderLinks);
        if (m->BaseDllName.Buffer && guard_name(m->BaseDllName.Buffer)) return TRUE;
    }
    return FALSE;
}
/* its files are beside the program */
static BOOL guard_folder(void)
{
    WCHAR p[MAX_PATH];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    BOOL found = FALSE;
    DWORD n = GetModuleFileNameW(NULL, p, MAX_PATH);
    if (!n || n >= MAX_PATH - 2) return TRUE;
    while (n && p[n - 1] != '\\') n--;
    p[n] = '*'; p[n + 1] = 0;
    if ((h = FindFirstFileW(p, &fd)) == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_ACCESS_DENIED;      /* (cannot be told) */
    do found = guard_name(fd.cFileName) || !vx_wcsicmp(fd.cFileName, L"start_protected_game.exe"); while (!found && FindNextFileW(h, &fd));
    FindClose(h);
    return found;
}

/* Where the code may go on to without a new look at whose it is: its module, or the 64 KB around it (Windows gives out
 * addresses in such pieces: they are one owner's). */
static void surroundings(plain_ctx *w, ULONG_PTR ip)
{
    int i;
    void *b;
    w->lo = ip & ~(ULONG_PTR)0xFFFF; w->hi = w->lo + 0x10000;
    for (i = 0; i < FINE && (b = g_fine[i]); i++)
        if ((ULONG_PTR)b > 0xFFFF && ip >= (ULONG_PTR)b && ip < g_fine_end[i] && g_fine[i] == b) { w->lo = (ULONG_PTR)b; w->hi = g_fine_end[i]; return; }
}
/* How far to look for the next AVX instruction: about what one exception costs. Where none came, four times one after
 * the other, it is not looked for again but now and then (by where the row of them ended). */
enum { LOOK = 64, ROWS = 1024, ENOUGH = 1 << 20 };
static BYTE g_barren[ROWS];

static LONG CALLBACK avx_exception(EXCEPTION_POINTERS *ep)
{
    EXCEPTION_RECORD *e = ep->ExceptionRecord;
    CONTEXT *c = ep->ContextRecord;
    ULONG_PTR ip = (ULONG_PTR)e->ExceptionAddress;
    BYTE raw[sizeof(insn) + 16];
    insn *d = (insn *)(((ULONG_PTR)raw + 15) & ~(ULONG_PTR)15);
    uppers *u;
    DWORD err;
    int n, done = 0, dry = 0, all = 0, row = 0;
    plain_ctx w;
    if (e->ExceptionCode != 0xC000001D && e->ExceptionCode != 0xC0000096 /* XGETBV, on Vista */) {
        /* avx_copy's memory was not there */
        if (ip >= (ULONG_PTR)avx_copy && ip < (ULONG_PTR)avx_copy_fail && e->NumberParameters >= 2) {
            *ip_of(c) = (ULONG_PTR)avx_copy_fail;
#ifdef _WIN64
            c->Rdx = e->ExceptionInformation[1]; c->R8 = e->ExceptionCode;
#else
            c->Edx = e->ExceptionInformation[1]; c->Ecx = e->ExceptionCode;
#endif
            return EXCEPTION_CONTINUE_EXECUTION;
        }
        return EXCEPTION_CONTINUE_SEARCH;
    }
#ifndef _WIN64
    if ((c->ContextFlags & CONTEXT_EXTENDED_REGISTERS) != CONTEXT_EXTENDED_REGISTERS) return EXCEPTION_CONTINUE_SEARCH;
#endif
    err = GetLastError();
    if (ip != *ip_of(c) || guarded(ip)) { SetLastError(err); return EXCEPTION_CONTINUE_SEARCH; }
    if (!(u = FlsGetValue(g_fls))) {
        if ((u = VirtualAlloc(NULL, sizeof(*u), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE))) FlsSetValue(g_fls, u);
        VX_TRACE("AVX instructions done in software");
    }
    /* The next ones too, while they are AVX's: an exception costs far more than an instruction. */
    if (u) {
        surroundings(&w, ip);
        w.sp = *gpr(c, 4);
    }
    while (u && all++ < ENOUGH) {
        if ((n = avx_step(d, c, u)) > 0) {
            if (dry) { g_barren[row] = 0; dry = 0; }
            done++;
            continue;
        }
        if (n < 0 || !done || (c->EFlags & 0x100)) break;      /* (0x100: a debugger goes step by step) */
        if (!dry) {
            static volatile BYTE now_and_then;
            row = (int)((*ip_of(c) * 2654435761u) >> 12) & (ROWS - 1);
            if (g_barren[row] >= 4 && ++now_and_then & 63) break;
        }
        if (dry++ >= LOOK || !plain_step(d, c, d->got, &w)) {
            if (g_barren[row] < 4) g_barren[row]++;
            break;
        }
    }
    SetLastError(err);
    if (done) {
#ifndef _WIN64
        /* 32-bit Windows 7 now and then goes on without taking the XMM registers from the CONTEXT (85 of
         * 1200000 exceptions with four threads, tests/avx/prog.c "x"): the program then finds what the
         * handler left in them. So that is the same. Nothing may come between this and the return. */
        __asm__ volatile("ldmxcsr 24(%0)\n movups 160(%0), %%xmm0\n movups 176(%0), %%xmm1\n movups 192(%0), %%xmm2\n movups 208(%0), %%xmm3\n"
                         "movups 224(%0), %%xmm4\n movups 240(%0), %%xmm5\n movups 256(%0), %%xmm6\n movups 272(%0), %%xmm7\n"
                         :: "r"(c->ExtendedRegisters) : "memory", "xmm0", "xmm1", "xmm2", "xmm3", "xmm4", "xmm5", "xmm6", "xmm7");
#endif
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    if (u && n < 0) {                               /* what the processor would have said */
        e->ExceptionCode = (DWORD)d->f.code;
        e->NumberParameters = 2;
        e->ExceptionInformation[0] = d->wrote;
        e->ExceptionInformation[1] = d->f.addr;
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

static void cpuid(DWORD leaf, DWORD *r) { __asm__ volatile("cpuid" : "=a"(r[0]), "=b"(r[1]), "=c"(r[2]), "=d"(r[3]) : "a"(leaf), "c"(0)); }

static BOOL avx_init(void)
{
    HANDLE m;
    DWORD r[4];
    cpuid(1, r);
    g_have = r[2];
    if (!(g_have & 1 << 20)) return FALSE;          /* no SSE4.2: older than any program with AVX */
    if (!(m = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_EXECUTE_READWRITE, 0, SLOTS * SLOT, NULL))) return FALSE;
    g_code_w = MapViewOfFile(m, FILE_MAP_WRITE, 0, 0, 0);
    g_code_x = MapViewOfFile(m, FILE_MAP_READ | FILE_MAP_EXECUTE, 0, 0, 0);
    CloseHandle(m);
    return g_code_w && g_code_x;
}

void avx_start(void)
{
    LONG (WINAPI *notify)(ULONG, void *, void *, void **) = (void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "LdrRegisterDllNotification");
    DWORD r[4], lo = 0, hi;
    void *cookie;
    cpuid(1, r);
    if (r[2] & 1 << 27) __asm__ volatile(".byte 0x0F, 0x01, 0xD0" : "=a"(lo), "=d"(hi) : "c"(0));     /* XGETBV */
    if ((lo & 6) == 6 && (r[2] & 1 << 28)) return;  /* Windows and the processor have AVX */
    if (GetEnvironmentVariableW(L"VX_NO_AVXEMU", NULL, 0)) return;
    if (!notify || guard_loaded()) return;
    if (in_sandbox()) {                             /* (it can look at no folder later) */
        if (guard_folder()) return;
        g_folder = 1;
    }
    if (notify(0, (void *)on_dll, NULL, &cookie)) return;
    if ((g_fls = FlsAlloc(free_uppers)) == FLS_OUT_OF_INDEXES || !avx_init()) return;
    AddVectoredExceptionHandler(1, avx_exception);
}
