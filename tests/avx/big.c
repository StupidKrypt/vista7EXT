/* What an AVX instruction done in software costs in a DLL with much code, beside one with little (for Windows without
 * AVX: Vista). 2026-12-23: Counter-Strike 2 stood at its logo, all its time in VirtualQuery for phonon.dll. */
#include "../../src/common/vx.h"
#include "../../src/common/console.h"
BOOL in_sandbox(void) { return FALSE; }
#include "../../src/kernelvx/avxemu.c"

typedef float (*work_fn)(const float *, int);
static float g_in[8 * 1000];

static double cost(const WCHAR *name, BOOL *right)
{
    LARGE_INTEGER f, a, b;
    HMODULE m = LoadLibraryW(name);
    work_fn work = m ? (work_fn)(void *)GetProcAddress(m, "work") : NULL;
    float r;
    if (!work) { con_print(L"%s: error %lu\n", name, GetLastError()); *right = FALSE; return 0; }
    {
        ULONGLONG x = ((ULONGLONG (*)(void))(void *)GetProcAddress(m, "asks"))();
        con_print(L"XGETBV: %lu %lu\n", (DWORD)(x >> 32), (DWORD)x);
        *right = *right && x == 3;
    }
    work(g_in, 1);
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&a);
    r = work(g_in, 1000);
    QueryPerformanceCounter(&b);
    *right = *right && r == 8000.0f;
    return (double)(b.QuadPart - a.QuadPart) * 1e6 / (double)f.QuadPart / 2000;      /* two exceptions a round */
}

int wmain(int argc, WCHAR **argv)
{
    BOOL right = TRUE;
    double small, big;
    int i, bad;
    (void)argc; (void)argv;
    for (i = 0; i < 8000; i++) g_in[i] = 1.0f;
    avx_start();
    small = cost(L"small.dll", &right);
    big = cost(L"big.dll", &right);
    bad = !right || big > small * 3;
    con_print(L"an exception: %lu ns with little code, %lu ns with 41 MB; the sums are %s\n", (DWORD)(small * 1000), (DWORD)(big * 1000), right ? L"right" : L"WRONG");
    con_print(L"RESULT: %d passed, %d failed\n", !bad, bad);
    return bad;
}
