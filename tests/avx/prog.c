/* A program that uses AVX without asking, on the real Windows:
 *     avxprog            as it is (VistaExt installed, or a Windows with AVX)
 *     avxprog own        with src/kernelvx/avxemu.c inside, for a Windows without VistaExt
 *     avxprog own long   thirty times as many rounds
 *     avxprog x          no AVX: whether Windows itself keeps the XMM registers over an exception
 *     avxprog none       nothing may do it: every AVX instruction ends as "illegal instruction"
 * The processor or Windows lacks AVX: Vista on every processor; the others with VX_VM_CPU=Nehalem-v1. */
#include "../../src/common/vx.h"
#include "../../src/common/console.h"
BOOL in_sandbox(void) { return FALSE; }
#include "../../src/kernelvx/avxemu.c"

static int g_bad;
static volatile DWORD g_ill, g_code;
static void ok(BOOL good, const WCHAR *what, DWORD v)
{
    con_print(L"  %s  %s (%u)\r\n", good ? L"ok  " : L"FAIL", what, v);
    if (!good) g_bad++;
}
/* the program's own handler: what is still illegal is jumped over (each such instruction here is followed by a NOP slide) */
static LONG CALLBACK after(EXCEPTION_POINTERS *ep)
{
    BYTE *p = (BYTE *)*ip_of(ep->ContextRecord);
    if (ep->ExceptionRecord->ExceptionCode != 0xC000001D) return EXCEPTION_CONTINUE_SEARCH;
    g_ill++; g_code = ep->ExceptionRecord->ExceptionCode;
    while (*(DWORD *)p != 0x90909090) p++;
    *ip_of(ep->ContextRecord) = (ULONG_PTR)p;
    return EXCEPTION_CONTINUE_EXECUTION;
}
#define NOPS "\n nop\n nop\n nop\n nop\n nop\n nop\n nop\n nop\n"

static int g_rounds = 2000;
static volatile LONG g_shown;
static DWORD WINAPI work(void *arg)
{
    float a[8], b[8], r[8] = { 0 }, want[8];
    DWORD k[8], sq[8] = { 0 }, bad = 0;
    int i, round, base = (int)(ULONG_PTR)arg;
    for (round = 0; round < g_rounds; round++) {
        for (i = 0; i < 8; i++) { a[i] = (float)(base + i); b[i] = (float)(round + i); k[i] = base * 7 + i * round; want[i] = a[i] * b[i] + a[i]; }
        __asm__ volatile("vmovups (%0), %%ymm0\n vmovups (%1), %%ymm1\n vmulps %%ymm1, %%ymm0, %%ymm2\n vaddps %%ymm0, %%ymm2, %%ymm2\n"
                         "pause\n vmovups %%ymm2, (%2)" NOPS "vmovdqu (%3), %%ymm3\n vpmulld %%ymm3, %%ymm3, %%ymm4\n vmovdqu %%ymm4, (%4)\n vzeroupper" NOPS
                         :: "r"(a), "r"(b), "r"(r), "r"(k), "r"(sq) : "memory", "xmm0", "xmm1", "xmm2", "xmm3", "xmm4");
        for (i = 0; i < 8; i++) {
            BOOL f = r[i] != want[i], q = sq[i] != k[i] * k[i];
            bad += f || q;
            if ((f || q) && InterlockedIncrement(&g_shown) <= 24)
                con_print(L"  wrong: thread %d round %d element %d: float %08x for %08x, product %08x for %08x\r\n", base, round, i, *(DWORD *)&r[i], *(DWORD *)&want[i], sq[i], k[i] * k[i]);
        }
        if (!(round & 63)) Sleep(0);
    }
    return bad;
}

static int ns(const LARGE_INTEGER *a, const LARGE_INTEGER *b, const LARGE_INTEGER *f, int n)
{
    return (int)((double)(LONG)(b->LowPart - a->LowPart) / (double)(LONG)f->LowPart * 1e9 / n);
}

/* Windows' own part, without any of ours: do the XMM registers survive an exception while threads change?
 * What the handler was given (wrong there: g_in_bad) and what the program finds after it (g_out_bad). */
static volatile LONG g_in_bad, g_out_bad;
static LONG CALLBACK plain(EXCEPTION_POINTERS *ep)
{
    static const DWORD junk[4] __attribute__((aligned(16))) = { 0x11111111, 0x22222222, 0x33333333, 0x44444444 };
    CONTEXT *c = ep->ContextRecord;
    DWORD want = (DWORD)*gpr(c, 1), *x;
    int i;
    if (ep->ExceptionRecord->ExceptionCode != 0xC000001D) return EXCEPTION_CONTINUE_SEARCH;
#ifdef _WIN64
    x = (DWORD *)&c->FltSave.XmmRegisters[2];
#else
    x = (DWORD *)(c->ExtendedRegisters + 160 + 32);
#endif
    for (i = 0; i < 4; i++) if (x[i] != want) { InterlockedIncrement(&g_in_bad); break; }
    __asm__ volatile("movaps (%0), %%xmm2" :: "r"(junk) : "xmm2");
    *ip_of(c) += 2;
    return EXCEPTION_CONTINUE_EXECUTION;
}
static DWORD WINAPI keep(void *arg)
{
    DWORD out[4], v = (DWORD)(ULONG_PTR)arg << 24;
    int n, i;
    for (n = 0; n < 300000; n++, v++) {
        __asm__ volatile("movd %1, %%xmm2\n pshufd $0, %%xmm2, %%xmm2\n ud2\n movups %%xmm2, (%0)\n" :: "r"(out), "c"(v) : "xmm2", "memory");
        for (i = 0; i < 4; i++) if (out[i] != v) {
            if (InterlockedIncrement(&g_out_bad) <= 4) con_print(L"  after: %08x %08x %08x %08x for %08x\r\n", out[0], out[1], out[2], out[3], v);
            break;
        }
        if (!(n & 63)) Sleep(0);
    }
    return 0;
}

/* a loop as compilers make them: AVX, a counter, a jump */
typedef float f8 __attribute__((vector_size(32), aligned(4)));
__attribute__((target("avx2,fma"), noinline)) static void saxpy(float *y, const float *x, int n, const float *a)
{
    int i;
    f8 k = { *a, *a, *a, *a, *a, *a, *a, *a };
    for (i = 0; i + 8 <= n; i += 8) *(f8 *)(y + i) += k * *(const f8 *)(x + i);
}

int wmain(int argc, WCHAR **argv)
{
    DWORD before[4], r[4], lo = 0, hi, bad = 0, t;
    BOOL real, none = argc > 1 && argv[1][0] == 'n', pf = IsProcessorFeaturePresent(17);
    LARGE_INTEGER f, t0, t1;
    HANDLE th[4];
    int i;
    float one[8] = { 1, 1, 1, 1, 1, 1, 1, 1 }, sum[8] = { 0 };
    if (argc > 1 && argv[1][0] == 'x') {
        AddVectoredExceptionHandler(1, plain);
        for (i = 0; i < 4; i++) th[i] = CreateThread(NULL, 0, keep, (void *)(ULONG_PTR)(i + 1), 0, NULL);
        WaitForMultipleObjects(4, th, TRUE, INFINITE);
        con_print(L"  Windows' own XMM registers over 1200000 exceptions: wrong for the handler %d, after it %d\r\n", g_in_bad, g_out_bad);
        return 0;
    }
    cpuid(1, before);
    if (argc > 1 && argv[1][0] == 'o') avx_start();
    cpuid(1, r);
    if (r[2] & 1 << 27) __asm__ volatile(".byte 0x0F, 0x01, 0xD0" : "=a"(lo), "=d"(hi) : "c"(0));
    real = (lo & 6) == 6 && (r[2] & 1 << 28);
    con_print(L"  AVX for this program: %s (processor: %d, saved by Windows: %d)\r\n", real ? L"yes" : L"no", (r[2] >> 28) & 1, (lo & 6) == 6);
    ok(r[2] == before[2] && pf == IsProcessorFeaturePresent(17) && (real || !pf || !(r[2] & 1 << 28)), L"CPUID and IsProcessorFeaturePresent say the same as before", pf);
    AddVectoredExceptionHandler(0, after);
    if (argc > 2) g_rounds = 60000;
    if (none) {
        work((void *)1);
        ok(real || g_ill, L"without VistaExt's: illegal instructions", g_ill);
        con_print(L"%d failed\r\n", g_bad);
        return g_bad;
    }
    for (i = 0; i < 4; i++) th[i] = CreateThread(NULL, 0, work, (void *)(ULONG_PTR)(i * 100 + 3), 0, NULL);
    WaitForMultipleObjects(4, th, TRUE, INFINITE);
    for (i = 0; i < 4; i++) { GetExitCodeThread(th[i], &t); bad += t; }
    ok(!bad, L"four threads with their own registers; wrong results", bad);
    ok(!g_ill, L"no illegal instruction came through", g_ill);
    g_ill = 0;
    __asm__ volatile("ud2" NOPS);
    ok(g_ill == 1 && g_code == 0xC000001D, L"UD2 is still one", g_ill);
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t0);
    for (i = 0; i < 20000; i++) __asm__ volatile("vaddps (%0), %%ymm0, %%ymm0\n pause\n" ::"r"(one) : "xmm0", "memory");
    QueryPerformanceCounter(&t1);
    con_print(L"  time: one alone    %u ns\r\n", ns(&t0, &t1, &f, 20000));
    QueryPerformanceCounter(&t0);
    for (i = 0; i < 2000; i++) __asm__ volatile("vxorps %%ymm0, %%ymm0, %%ymm0\n .rept 98\n vaddps (%0), %%ymm0, %%ymm0\n .endr\n vmovups %%ymm0, (%1)\n pause\n" ::"r"(one), "r"(sum) : "xmm0", "memory");
    QueryPerformanceCounter(&t1);
    con_print(L"  time: 100 in a row %u ns each\r\n", ns(&t0, &t1, &f, 200000));
    ok(sum[0] == 98 && sum[7] == 98, L"98 additions", (DWORD)sum[7]);
    {
        static float x[4096], y[4096];
        float k = 0.5f;
        for (i = 0; i < 4096; i++) x[i] = (float)(i & 63);
        QueryPerformanceCounter(&t0);
        for (i = 0; i < 20; i++) saxpy(y, x, 4096, &k);
        QueryPerformanceCounter(&t1);
        con_print(L"  time: a loop       %u ns a round (8 numbers)\r\n", ns(&t0, &t1, &f, 20 * 512));
        for (i = 0, bad = 0; i < 4096; i++) bad += y[i] != (float)(i & 63) * 10;
        ok(!bad, L"the loop's results; wrong", bad);
    }
    con_print(L"%d failed\r\n", g_bad);
    return g_bad;
}
