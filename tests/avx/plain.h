/* avxplain.h: ordinary instructions against the processor, then whole loops as a program runs them (for avxtest.c) */
static int g_plain_done[512];
static DWORD g_quiet = 0x1F80;                  /* (avx_step() sets d->mx first in a program) */
static const plain_ctx g_all = { 0, ~(ULONG_PTR)0, 0 };

static int plain_make(BYTE *c, DWORD *undefined)
{
    static const BYTE one_[] = { 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x69, 0x6B, 0x80, 0x81, 0x83, 0x84, 0x85, 0x88, 0x89, 0x8A, 0x8B, 0x8D, 0x90, 0xA8, 0xA9,
                                 0xB0, 0xB8, 0xC0, 0xC1, 0xC6, 0xC7, 0xD0, 0xD1, 0xD2, 0xD3, 0xF6, 0xF7, 0xFE, 0xFF, 0x63, 0x40 };
    static const BYTE two_[] = { 0x1F, 0x40, 0x90, 0xAF, 0xB6, 0xB7, 0xBE, 0xBF };
    static const BYTE regs[] = { 0, 1, 2, 6, 7, 8, 9, 10, 11 };
    BYTE *p = c;
    BOOL t = !(rnd() % 4), o16 = !(rnd() % 4), mod = TRUE, byte;
    int op = t ? two_[rnd() % 8] : one_[rnd() % sizeof(one_)], rex = 0, reg = regs[rnd() % 5], rm = regs[rnd() % 5], imm = 0, n, mem = rnd() % 3 == 0, ext = -1;
    *undefined = 0;
    if (!t && op < 8) op += (rnd() % 8) * 8;
    if (t && (op == 0x40 || op == 0x90)) op += rnd() % 16;
    if (sizeof(void *) == 8) { if (rnd() % 2) rex = 0x40 | (rnd() % 8 ? rnd() & 0xD : 0); }
    if (!t && op == 0xB0) { op += regs[rnd() % 3]; mod = FALSE; }
    if (!t && op == 0xB8) { op += regs[rnd() % (rex & 1 ? 3 : 5)]; mod = FALSE; }    /* (not R14, R15) */
    if (!t && op == 0x63) { if (sizeof(void *) == 4) return 0; rex |= 0x48; }
    if (!t && op == 0x40) { if (sizeof(void *) == 8) return 0; op += regs[rnd() % 5] + (rnd() & 1) * 8; mod = FALSE; }
    if (o16) *p++ = 0x66;
    n = rex & 8 ? 8 : o16 ? 2 : 4;
    if (!t && (op == 0x90 || op == 0xA8 || op == 0xA9 || (op < 0x40 && (op & 7) > 3))) { mod = FALSE; rex &= ~1; }
    byte = t ? op != 0xAF && (op < 0x40 || op > 0x4F) : op < 0x40 ? !(op & 1) : (op == 0x80 || op == 0x84 || op == 0x88 || op == 0x8A || op == 0xC0 || op == 0xC6 || op == 0xD0 || op == 0xD2 || op == 0xF6 || op == 0xFE);
    if (byte && !rex) { reg = rnd() % 7; if (reg == 3) reg = 0; rm = rnd() % 7; if (rm == 3) rm = 0; if (t && (op & 0xF7) == 0xB7 && rm > 2) rm = 2; }  /* AH, CH, DH too, not BL, BH */
    if (t && !rex && (reg == 4 || reg == 5 || reg == 3)) reg = 1;                               /* (MOVZX's target is no byte) */
    if (t && op >= 0x90 && op <= 0x9F) reg = 0;
    if (rex & 1) rm &= 3;                                   /* R8 to R11 */
    if (rex & 4) reg &= 3;
    if (rex) *p++ = (BYTE)rex;
    if (t) *p++ = 0x0F;
    *p++ = (BYTE)op;
    if (!t) switch (op) {
        case 0x80: case 0x83: ext = rnd() & 7; imm = 1; break;
        case 0x81: ext = rnd() & 7; imm = n == 2 ? 2 : 4; break;
        case 0xC0: case 0xC1: imm = 1; /* fall through */
        case 0xD0: case 0xD1: case 0xD2: case 0xD3: ext = "\4\5\7"[rnd() % 3]; *undefined = F_AF | F_OF; break;
        case 0xC6: ext = 0; imm = 1; break;
        case 0xC7: ext = 0; imm = n == 2 ? 2 : 4; break;
        case 0xF6: case 0xF7: ext = rnd() % 4; if (ext < 2) { ext = 0; imm = op == 0xF6 ? 1 : n == 2 ? 2 : 4; *undefined = F_AF; } break;
        case 0xFE: case 0xFF: ext = rnd() & 1; break;
        case 0x69: imm = n == 2 ? 2 : 4; *undefined = F_SF | F_ZF | F_AF | F_PF; break;
        case 0x6B: imm = 1; *undefined = F_SF | F_ZF | F_AF | F_PF; break;
        case 0x84: case 0x85: *undefined = F_AF; break;
        case 0xA8: imm = 1; *undefined = F_AF; break;
        case 0xA9: imm = n == 2 ? 2 : 4; *undefined = F_AF; break;
        case 0x8D: mem = 1; break;
        default:
            if (op < 0x40) { if ((op & 7) == 4) imm = 1; if ((op & 7) == 5) imm = n == 2 ? 2 : 4; if (op >> 3 == 1 || op >> 3 == 4 || op >> 3 == 6) *undefined = F_AF; }
            else if (op >= 0xB8 && op <= 0xBF) imm = rex & 8 ? 8 : n == 2 ? 2 : 4;
            else if (op >= 0xB0 && op <= 0xB7) imm = 1;
    } else if (op == 0xAF) *undefined = F_SF | F_ZF | F_AF | F_PF;
    if (mod && ext >= 0 && (ext == 1 || ext == 4 || ext == 6) && (op == 0x80 || op == 0x81 || op == 0x83)) *undefined = F_AF;
    if (mod) {
        if (ext >= 0) reg = ext;
        if (!mem) *p++ = (BYTE)(0xC0 | reg << 3 | rm);
        else {                                              /* [rsi], [rsi+d8], [rsi+rcx*s+d32] */
            int kind = rnd() % 3;
            if (rex & 3) { c[(o16 != 0)] &= ~3; }
            if (kind == 0) *p++ = (BYTE)(reg << 3 | 6);
            else if (kind == 1) { *p++ = (BYTE)(0x40 | reg << 3 | 6); *p++ = (BYTE)rnd(); }
            else { *p++ = (BYTE)(0x80 | reg << 3 | 4); *p++ = (BYTE)((rnd() & 3) << 6 | 1 << 3 | 6); *(LONG UNALIGNED *)p = (LONG)(rnd() % 64); p += 4; }
        }
    }
    while (imm--) *p++ = rnd() % 4 ? (BYTE)rnd() : rnd() % 2 ? 0xFF : 0;
    if (!t && (op == 0xC0 || op == 0xC1) && n < 4 | (op == 0xC0)) p[-1] &= 7;
    *p = 0xC3;
    return (int)(p - c) | (t ? 0x10000 : 0) | op << 8;
}

static void plain_one(void)
{
    static BYTE cb[sizeof(CONTEXT) + 16], db[sizeof(insn) + 16];
    CONTEXT *c = (CONTEXT *)(((ULONG_PTR)cb + 15) & ~(ULONG_PTR)15);
    insn *d = (insn *)(((ULONG_PTR)db + 15) & ~(ULONG_PTR)15);
    static const BYTE used[] = { 0, 1, 2, 6, 7, 8, 9, 10, 11 };
    static int told;
    DWORD undef;
    int len = plain_make(g_code, &undef), i, k, op = len >> 8 & 0x1FF, bad = 0, y, sh;
    if (!len) return;
    len &= 0xFF;
    fill(g_mem0, sizeof(g_mem0));
    vx_memset(&g_in, 0, sizeof(g_in));
    for (i = 0; i < 9; i++) g_in.g[used[i]] = rnd() % 3 ? (ULONGLONG)rnd() << 32 | rnd() : rnd() % 2 ? (ULONGLONG)(LONGLONG)((int)(rnd() % 5) - 2) : 0x8000000080008080ULL;
    g_in.g[6] = (ULONG_PTR)g_mem + 160; g_in.g[1] = rnd() % 17;
    if (sizeof(void *) == 4) for (i = 0; i < 8; i++) g_in.g[i] = (DWORD)g_in.g[i];
    g_in.mx = 0x1F80; g_in.fl = 0x202 | (rnd() & ARITH);
    vx_memset(c, 0, sizeof(*c));
    for (i = 0; i < REGS; i++) *gpr(c, i) = (ULONG_PTR)g_in.g[i];
    c->EFlags = (DWORD)g_in.fl;
    *ip_of(c) = (ULONG_PTR)g_code;
    vx_memcpy(d->i, g_code, 16);
    d->mx = &g_quiet;
    vx_memcpy(g_mem, g_mem0, sizeof(g_mem));
    y = plain_step(d, c, 16, &g_all);
    vx_memcpy(g_mem1, g_mem, sizeof(g_mem));
    if (!y) return;
    vx_memcpy(g_mem, g_mem0, sizeof(g_mem));
    g_out = g_in;
    g_native = 1; g_fault = 0;
    native(&g_out, g_code);
    g_native = 0;
    /* a shift by 0 leaves the flags; by 1 it sets F_OF */
    sh = op == 0xD0 || op == 0xD1 ? 1 : op == 0xD2 || op == 0xD3 ? (int)g_in.g[1] & 31 : op == 0xC0 || op == 0xC1 ? g_code[len - 1] & 63 : -1;
    if (sh == 0) undef = 0; else if (sh == 1) undef &= ~F_OF;
    for (i = 0; i < 9 && used[i] < REGS; i++) bad |= *gpr(c, used[i]) != (ULONG_PTR)g_out.g[used[i]];
    bad |= ((c->EFlags ^ (DWORD)g_out.fl) & ARITH & ~undef) ? 2 : 0;
    bad |= !same(g_mem, g_mem1, sizeof(g_mem)) ? 4 : 0;
    bad |= *ip_of(c) != (ULONG_PTR)g_code + len ? 8 : 0;
    bad |= g_fault ? 16 : 0;
    g_plain_done[op]++;
    if (bad) {
        g_bad++;
        if (told++ < 12) {
            con_print(L"  FAIL  (%x) flags in %x, processor %x, here %x; rax %x %x; rcx %x; code", bad, (DWORD)g_in.fl, (DWORD)g_out.fl, c->EFlags, (DWORD)g_out.g[0], (DWORD)*gpr(c, 0), (DWORD)g_in.g[1]);
            for (k = 0; k < len; k++) con_print(L" %02x", g_code[k]);
            con_print(L"\r\n");
        }
    }
}

/* ---- loops ---- */
#define AVX2 __attribute__((target("avx2,fma"), noinline))
typedef float f8 __attribute__((vector_size(32), aligned(4)));
typedef int i8_ __attribute__((vector_size(32), aligned(4)));
AVX2 static void saxpy(float *y, const float *x, int n, const float *a)
{
    int i;
    f8 k = { *a, *a, *a, *a, *a, *a, *a, *a };
    for (i = 0; i + 8 <= n; i += 8) *(f8 *)(y + i) += k * *(const f8 *)(x + i);
    for (; i < n; i++) y[i] += *a * x[i];
}
AVX2 static int sum_ints(const int *x, int n)
{
    i8_ s = { 0 };
    int i, t = 0;
#pragma clang loop vectorize(disable) unroll(disable)
    for (i = 0; i + 8 <= n; i += 8) s += *(const i8_ *)(x + i);
#pragma clang loop vectorize(disable) unroll(disable)
    for (; i < n; i++) t += x[i];
    return t + s[0] + s[1] + s[2] + s[3] + s[4] + s[5] + s[6] + s[7];
}
AVX2 static void blend(BYTE *d, const BYTE *a, const BYTE *b, int n)       /* a picture's rows: bytes, tails, branches */
{
    int i, y;
#pragma clang loop vectorize(enable) unroll(disable)
    for (y = 0; y < 8; y++) for (i = 0; i < n; i++) d[y * n + i] = (BYTE)((a[y * n + i] * 3 + b[y * n + i] * 5 + 4) >> 3);
}
void loop_end(void);
__asm__(".text\n.p2align 4\n.globl " 
#ifdef _WIN64
        "loop_end\nloop_end:\n ud2\n");
#else
        "_loop_end\n_loop_end:\n ud2\n");
#endif
static int g_exceptions, g_plain_alone;
static ULONG_PTR as_program(void *fn, ULONG_PTR a, ULONG_PTR b, ULONG_PTR n, ULONG_PTR m)
{
    static BYTE cb[sizeof(CONTEXT) + 16], db[sizeof(insn) + 16];
    static ULONG_PTR stack[4096] __attribute__((aligned(64)));
    static const plain_ctx any = { 0, ~(ULONG_PTR)0, 0 };
    CONTEXT *c = (CONTEXT *)(((ULONG_PTR)cb + 15) & ~(ULONG_PTR)15);
    insn *d = (insn *)(((ULONG_PTR)db + 15) & ~(ULONG_PTR)15);
    ULONG_PTR *sp = stack + 4000;
    EXCEPTION_RECORD e;
    int stuck = 0, i;
    g_exceptions = g_plain_alone = 0;
    vx_memset(c, 0, sizeof(*c));
    c->ContextFlags = CONTEXT_ALL; c->EFlags = 0x202;
#ifdef _WIN64
    c->MxCsr = 0x1F80; sp--; c->Rcx = a; c->Rdx = b; c->R8 = n; c->R9 = m;
#else
    *(DWORD *)(c->ExtendedRegisters + 24) = 0x1F80; sp[1] = a; sp[2] = b; sp[3] = n; sp[4] = m;
#endif
    d->mx = &g_quiet;
    *sp = (ULONG_PTR)loop_end;
    *gpr(c, 4) = (ULONG_PTR)sp;
    *ip_of(c) = (ULONG_PTR)fn;
    while (*ip_of(c) != (ULONG_PTR)loop_end) {
        const BYTE *p = (const BYTE *)*ip_of(c);
        BOOL vex = *p == 0xC4 || *p == 0xC5;
        if (vex) {
            g_exceptions++;
            if (raise(c, &e) == EXCEPTION_CONTINUE_EXECUTION) continue;
        } else {                                            /* (the processor's work) */
            for (i = 0; i < 16; i++) d->i[i] = p[i];
            if (plain_step(d, c, 16, &any)) { g_plain_alone++; continue; }
        }
        con_print(L"  FAIL  stopped at %02x %02x %02x %02x %02x\r\n", p[0], p[1], p[2], p[3], p[4]);
        g_bad++;
        return 0;
    }
    return *gpr(c, 0);
}
static void loops(void)
{
    static float x[1000], y[1000], z[1000];
    static BYTE a[2400], b[2400], o1[2400], o2[2400];
    static int v[1000];
    float k = 0.37f;
    LARGE_INTEGER t0, t1, f;
    int i, r, want;
    DWORD us;
    QueryPerformanceFrequency(&f);
    for (i = 0; i < 1000; i++) { x[i] = (float)(i * 3 % 17); y[i] = z[i] = (float)i; v[i] = i * i - 77; }
    for (i = 0; i < 2400; i++) { a[i] = (BYTE)rnd(); b[i] = (BYTE)rnd(); }
    QueryPerformanceCounter(&t0);
    for (i = 0; i < 100; i++) as_program(saxpy, (ULONG_PTR)y, (ULONG_PTR)x, 1000, (ULONG_PTR)&k);
    QueryPerformanceCounter(&t1);
    us = (DWORD)((t1.LowPart - t0.LowPart) * 10 / (f.LowPart / 1000000));
    for (i = 0; i < 100; i++) saxpy(z, x, 1000, &k);
    ok_(same(y, z, sizeof(y)), L"a loop with floats: the same numbers", 0);
    con_print(L"        exceptions for 1000 numbers: %d (125 rounds); %u ns per number\r\n", g_exceptions, us / 1000);
    ok_(g_exceptions < 8, L"the whole loop with few exceptions", g_exceptions);
    want = sum_ints(v, 1000);
    r = (int)as_program(sum_ints, (ULONG_PTR)v, 1000, 0, 0);
    ok_(r == want && g_exceptions < 4, L"a loop with whole numbers", g_exceptions);
    blend(o1, a, b, 299);
    as_program(blend, (ULONG_PTR)o2, (ULONG_PTR)a, (ULONG_PTR)b, 299);
    ok_(same(o1, o2, sizeof(o1)) && g_exceptions < 24, L"rows of bytes with ends that do not fill a register", g_exceptions);
}
/* the quick FMA against the one in whole numbers, which the comparison with the processor has shown to be right */
static void fmas(void)
{
    static const BYTE nan_[3] = { 0, 1, 2 };
    DWORD mx = 0x1F80, f1, f2, quick = 0, wrong = 0;
    ULONGLONG s[3], a, b;
    int i, k, w;
    for (i = 0; i < 6000000; i++) {
        w = i & 1; f1 = f2 = 0;
        for (k = 0; k < 3; k++) {
            ULONGLONG bits = (ULONGLONG)rnd() << 32 | rnd();
            int e = (int)(rnd() % (rnd() % 4 ? 12 : w ? 420 : 90));
            if (!(rnd() % 3)) bits &= ~0ULL << (rnd() % 60);        /* few bits: ties, exact results */
            s[k] = w ? (bits & 0x800FFFFFFFFFFFFFULL) | (ULONGLONG)(1023 - (e > 300 ? 200 : 6) + e % 406) << 52 : (DWORD)((bits >> 32 & 0x807FFFFF) | (DWORD)(127 - (e > 60 ? 40 : 6) + e % 87) << 23);
            if (!(rnd() % 50)) s[k] = w ? s[k] & 1ULL << 63 : s[k] & 0x80000000u;
        }
        if (!(rnd() % 4)) {                                         /* the summand nearly takes the product away */
            DWORD t = 0;
            ULONGLONG z[3];
            z[0] = s[0]; z[1] = s[1]; z[2] = 0;
            s[2] = fma1(z, nan_, w ? g_double : g_single, TRUE, FALSE, mx, &t) + (rnd() % 3) - 1;
        }
        a = fma1(s, nan_, w ? g_double : g_single, (i & 2) != 0, (i & 4) != 0, mx, &f1);
        if (!(w ? fast_double : fast_single)(s, (i & 2) != 0, (i & 4) != 0, &b, &f2)) continue;
        quick++;
        if (a != b || f1 != f2) {
            if (wrong++ < 5) con_print(L"  wrong: %d %08x%08x %08x%08x %08x%08x: %08x%08x %x, quick %08x%08x %x\r\n", w, (DWORD)(s[0] >> 32), (DWORD)s[0], (DWORD)(s[1] >> 32), (DWORD)s[1],
                                       (DWORD)(s[2] >> 32), (DWORD)s[2], (DWORD)(a >> 32), (DWORD)a, f1, (DWORD)(b >> 32), (DWORD)b, f2);
        }
    }
    ok_(!wrong && quick > 4000000, L"FMA the quick way: the same", wrong);
}

/* what one costs without the exception, in 1/10 ns */
static void costs(void)
{
    static const struct { const WCHAR *name; BYTE c[8]; int n; } k[] = {
        { L"vmovups ymm0,[mem]", { 0xC5, 0xFC, 0x10, 0x06 }, 4 }, { L"vmovups [mem],ymm0", { 0xC5, 0xFC, 0x11, 0x06 }, 4 },
        { L"vaddps ymm0,ymm0,ymm1", { 0xC5, 0xFC, 0x58, 0xC1 }, 4 }, { L"vpaddb ymm0,ymm0,ymm1", { 0xC5, 0xFD, 0xFC, 0xC1 }, 4 },
        { L"vmulpd ymm0,ymm0,ymm1", { 0xC5, 0xFD, 0x59, 0xC1 }, 4 }, { L"vpermq ymm0,ymm1,imm", { 0xC4, 0xE3, 0xFD, 0x00, 0xC1, 0x4E }, 6 },
        { L"vpbroadcastd ymm0,xmm1", { 0xC4, 0xE2, 0x7D, 0x58, 0xC1 }, 5 },
        { L"vfmadd231ps ymm0,ymm1,ymm2", { 0xC4, 0xE2, 0x75, 0xB8, 0xC2 }, 5 }, { L"vfmadd231pd ymm0,ymm1,ymm2", { 0xC4, 0xE2, 0xF5, 0xB8, 0xC2 }, 5 },
        { L"vfmadd231ss xmm0,xmm1,xmm2", { 0xC4, 0xE2, 0x71, 0xB9, 0xC2 }, 5 }, { L"vaddsd xmm0,xmm0,xmm1", { 0xC5, 0xFB, 0x58, 0xC1 }, 4 },
        { L"add ecx,eax", { 0x01, 0xC1 }, 2 }, { L"mov ecx,[esi+8]", { 0x8B, 0x4E, 0x08 }, 3 } };
    static BYTE cb[sizeof(CONTEXT) + 16], db[sizeof(insn) + 16], mem[64] __attribute__((aligned(32)));
    static uppers u;
    CONTEXT *c = (CONTEXT *)(((ULONG_PTR)cb + 15) & ~(ULONG_PTR)15);
    insn *d = (insn *)(((ULONG_PTR)db + 15) & ~(ULONG_PTR)15);
    LARGE_INTEGER t0, t1, f;
    int i, j;
    float *x;
    QueryPerformanceFrequency(&f);
    vx_memset(c, 0, sizeof(*c));
#ifdef _WIN64
    c->MxCsr = 0x1F80; x = (float *)c->FltSave.XmmRegisters;
#else
    *(DWORD *)(c->ExtendedRegisters + 24) = 0x1F80; x = (float *)(c->ExtendedRegisters + 160);
#endif
    for (i = 0; i < 12; i++) x[i] = u.r[i / 4].f[i & 3] = 1.25f;
    *gpr(c, 6) = (ULONG_PTR)mem;
    d->mx = &g_quiet;
    for (j = 0; j < (int)(sizeof(k) / sizeof(k[0])); j++) {
        vx_memcpy(g_code, k[j].c, 8);
        QueryPerformanceCounter(&t0);
        for (i = 0; i < 500000; i++) { *ip_of(c) = (ULONG_PTR)g_code; if (avx_step(d, c, &u) <= 0) plain_step(d, c, 16, &g_all); }
        QueryPerformanceCounter(&t1);
        con_print(L"        %-30s %4u ns\r\n", k[j].name, (DWORD)((t1.LowPart - t0.LowPart) / (f.LowPart / 1000000) / 500));
    }
}
static void plains(void)
{
    int i, kinds = 0, bad = g_bad;
    DWORD mx = 0x1F80;
    __asm__ volatile("ldmxcsr %0" :: "m"(mx));         /* (what the last CONTEXT had was 0) */
    for (i = 0; i < 2000000; i++) plain_one();
    for (i = 0; i < 512; i++) kinds += g_plain_done[i] != 0;
    ok_(g_bad == bad && kinds > 100, L"ordinary instructions, the same as the processor; kinds", kinds);
    fmas();
    loops();
    costs();
}
