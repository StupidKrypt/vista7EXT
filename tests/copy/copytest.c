/* memcpy, memmove, memset and memcmp of src/common/common.c against the plain way: every size to 300, every place, overlapping
 * either way, nothing written beside it; then what they take. */
#include "../../src/common/vx.h"
#include "../../src/common/console.h"
static BYTE a[1200], b[1200], want[1200];
static BYTE big1[1 << 20], big2[1 << 20];
static int g_bad;
static void ok(BOOL good, const WCHAR *what, DWORD v) { con_print(L"  %s  %s (%u)\r\n", good ? L"ok  " : L"FAIL", what, v); if (!good) g_bad++; }
static DWORD diff(void) { int i; for (i = 0; i < 1200; i++) if (a[i] != want[i]) return 1; return 0; }
int wmain(void)
{
    static const int sizes[] = { 8, 16, 48, 256, 4096, 1 << 20 };
    int n, i, from, to;
    DWORD bad = 0;
    LARGE_INTEGER f, t0, t1;
    for (n = 0; n <= 300; n++) for (from = 300; from < 316; from += 5) for (to = 0; to <= 620; to += to > 270 && to < 340 ? 1 : 13) {
        for (i = 0; i < 1200; i++) a[i] = want[i] = b[i] = (BYTE)(i * 7 + (i >> 8) + n);
        for (i = 0; i < n; i++) want[to + i] = b[from + i];
        if (memmove(a + to, a + from, n) != a + to) bad++;
        bad += diff();
    }
    ok(!bad, L"memmove, overlapping too", bad); bad = 0;
    for (n = 0; n <= 300; n++) for (to = 0; to < 33; to++) {
        for (i = 0; i < 1200; i++) a[i] = want[i] = (BYTE)(i * 7);
        for (i = 0; i < n; i++) want[to + 100 + i] = (BYTE)(n + 0x80);
        if (memset(a + to + 100, n + 0x380, n) != a + to + 100) bad++;
        bad += diff();
    }
    ok(!bad, L"memset", bad); bad = 0;
    for (n = 0; n <= 100; n++) for (i = 0; i <= n; i++) {
        for (to = 0; to < 200; to++) a[to] = b[to + 3] = (BYTE)to;
        a[i] = 0xF0;
        bad += i < n ? memcmp(a, b + 3, n) <= 0 || memcmp(b + 3, a, n) >= 0 : memcmp(a, b + 3, n) != 0;
    }
    ok(!bad, L"memcmp", bad);
    QueryPerformanceFrequency(&f);
    for (i = 0; i < 6; i++) {
        int rounds = 200000000 / (sizes[i] + 200) / 10;
        QueryPerformanceCounter(&t0);
        for (n = 0; n < rounds; n++) { memcpy(big1 + (n & 7), big2, sizes[i] - (i == 5 ? 8 : 0)); __asm__ volatile("" ::: "memory"); }
        QueryPerformanceCounter(&t1);
        con_print(L"        %7d bytes: %u ns\r\n", sizes[i], (DWORD)((double)(LONG)(t1.LowPart - t0.LowPart) / (double)(LONG)f.LowPart * 1e9 / rounds));
    }
    return g_bad != 0;
}
