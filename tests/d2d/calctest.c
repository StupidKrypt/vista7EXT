/* The functions Windows 8, 8.1 and 10 added to d2d1.dll (src/d2vx/d2vx.c).
 *     calctest <dll>          against the answers of Microsoft's own (expected.h)
 *     calctest <dll> print    writes expected.h's lines: how it was made, with Windows 10's d2d1.dll */
#define COBJMACROS
#define INITGUID
#include "../../src/common/vx.h"
#include <objbase.h>
#include <d2d1_2.h>
#include "../../src/common/console.h"

typedef struct { char what; float in[7]; } line;
static const struct { char what; DWORD in[6], out[4]; } g_lines[] = {
#include "expected.h"
    { 0 } };
/* what to ask: SinCos, Tan, Vec3Length, scale factor (Matrix), colours (to Linear, to sRGB, same, unknown spaces) */
static const line g_ask[] = {
    { 's', { 0 } }, { 's', { 0.5f } }, { 's', { -1.5707964f } }, { 's', { 3.1415927f } }, { 's', { 12345.678f } }, { 's', { 1e-20f } },
    { 't', { 0 } }, { 't', { 0.78539819f } }, { 't', { -1.2f } }, { 't', { 1.5f } }, { 't', { 100 } },
    { 'v', { 0, 0, 0 } }, { 'v', { 1, 2, 2 } }, { 'v', { -0.1f, 0.2f, 0.3f } }, { 'v', { 3e4f, 4e4f, 1 } },
    { 'm', { 1, 0, 0, 1, 5, 6 } }, { 'm', { -3, 0, 0, 2, 0, 0 } }, { 'm', { 0, 2, -5, 0, 0, 0 } }, { 'm', { 1, 2, 3, 4, 0, 0 } },
    { 'm', { 0.8660254f, 0.5f, -0.5f, 0.8660254f, 9, 9 } }, { 'm', { 0, 0, 0, 0, 1, 1 } }, { 'm', { 1, 0, 1.5f, 1, 0, 0 } },
    { 'm', { 1, 0, 0, -7, 0, 0 } },
    { 'c', { 1, 2, 0, 0.04f, 0.0405f, 1 } }, { 'c', { 1, 2, 0.5f, 0.99f, 1, 0.25f } }, { 'c', { 1, 2, -1, 2, 0.2f, 3 } },
    { 'c', { 2, 1, 0, 0.003f, 0.0032f, 1 } }, { 'c', { 2, 1, 0.5f, 0.99f, 1, 0.25f } }, { 'c', { 2, 1, -1, 2, 0.2f, -3 } },
    { 'c', { 1, 1, -1, 2, 0.5f, 1 } }, { 'c', { 2, 2, -1, 2, 0.5f, 1 } }, { 'c', { 0, 1, 1, 1, 1, 1 } }, { 'c', { 1, 0, 1, 1, 1, 1 } },
    { 'c', { 0, 0, 1, 1, 1, 1 } }, { 'c', { 1, 3, 1, 1, 1, 1 } }, { 'c', { -1, 2, 1, 1, 1, 1 } },
    { 0 } };

static HMODULE g_dll;
static int g_bad;
static void ok(BOOL good, const WCHAR *what, DWORD v)
{
    con_print(L"  %s  %s (0x%08x)\r\n", good ? L"ok  " : L"FAIL", what, v);
    if (!good) g_bad++;
}

static BOOL ask(const line *l, float *o)
{
    const float *i = l->in;
    void *f = NULL;
    o[0] = o[1] = o[2] = o[3] = 0;
    switch (l->what) {
    case 's': if ((f = GetProcAddress(g_dll, "D2D1SinCos"))) ((void (WINAPI *)(float, float *, float *))f)(i[0], &o[0], &o[1]); break;
    case 't': if ((f = GetProcAddress(g_dll, "D2D1Tan"))) o[0] = ((float (WINAPI *)(float))f)(i[0]); break;
    case 'v': if ((f = GetProcAddress(g_dll, "D2D1Vec3Length"))) o[0] = ((float (WINAPI *)(float, float, float))f)(i[0], i[1], i[2]); break;
    case 'm': if ((f = GetProcAddress(g_dll, "D2D1ComputeMaximumScaleFactor"))) o[0] = ((float (WINAPI *)(const float *))f)(i); break;
    case 'c': if ((f = GetProcAddress(g_dll, "D2D1ConvertColorSpace")))
                  *(D2D1_COLOR_F *)o = ((D2D1_COLOR_F (WINAPI *)(int, int, const float *))f)((int)i[0], (int)i[1], i + 2);
              break;
    case 'p': if ((f = GetProcAddress(g_dll, "D2D1GetGradientMeshInteriorPointsFromCoonsPatch"))) {   /* point number in[0] is (1, 10), the others 0 */
                  D2D1_POINT_2F p[12] = { { 0 } }, t[4];
                  p[(int)i[0]].x = 1; p[(int)i[0]].y = 10;
                  ((void (WINAPI *)(void *, void *, void *, void *, void *, void *, void *, void *, void *, void *, void *, void *,
                                    void *, void *, void *, void *))f)(p, p + 1, p + 2, p + 3, p + 4, p + 5, p + 6, p + 7, p + 8, p + 9,
                                                                       p + 10, p + 11, t, t + 1, t + 2, t + 3);
                  for (int k = 0; k < 4; k++) o[k] = t[k].x + t[k].y;
              }
    }
    return f != NULL;
}

/* the last digits may differ: another C library calculates */
static BOOL near_(DWORD a, DWORD b)
{
    float x = *(float *)&a, y = *(float *)&b, d = x > y ? x - y : y - x, m = x < 0 ? -x : x;
    return a == b || d <= m * 8e-7f || d < 1e-10f;
}

static void print(const line *l)
{
    float o[4];
    DWORD *b = (DWORD *)o;
    int k;
    if (!ask(l, o)) return;
    con_print(L"    { '%c', { ", l->what);
    for (k = 0; k < 6; k++) con_print(L"%s0x%08x", k ? L", " : L"", *(DWORD *)&l->in[k]);
    con_print(L" }, { 0x%08x, 0x%08x, 0x%08x, 0x%08x } },\r\n", b[0], b[1], b[2], b[3]);
}

typedef HRESULT (WINAPI *make_fn)(void *, const D2D1_CREATION_PROPERTIES *, void **);
static HRESULT STDMETHODCALLTYPE none(void *t, REFIID i, void **o) { *o = NULL; return E_NOINTERFACE; }

int wmain(int argc, WCHAR **argv)
{
    static const char *const names[] = { "D2D1CreateFactory", "D2D1MakeRotateMatrix", "D2D1MakeSkewMatrix", "D2D1IsMatrixInvertible",
        "D2D1InvertMatrix", "D2D1ConvertColorSpace", "D2D1CreateDevice", "D2D1CreateDeviceContext", "D2D1SinCos", "D2D1Tan",
        "D2D1Vec3Length", "D2D1ComputeMaximumScaleFactor", "D2D1GetGradientMeshInteriorPointsFromCoonsPatch" };
    const line *l;
    int k, i, n = 0, bad = 0;
    g_dll = argc > 1 ? LoadLibraryW(argv[1]) : NULL;
    if (!g_dll) { con_print(L"  FAIL  the DLL does not load (%u)\r\n", GetLastError()); return 1; }
    if (argc > 2) {
        for (l = g_ask; l->what; l++) print(l);
        for (k = 0; k < 12; k++) { line p = { 'p', { (float)k } }; print(&p); }
        return 0;
    }
    for (n = 0; g_lines[n].what; n++) {
        line q = { g_lines[n].what };
        const DWORD *w = g_lines[n].out;
        float o[4];
        DWORD *r = (DWORD *)o;
        BOOL same;
        for (i = 0; i < 6; i++) ((DWORD *)q.in)[i] = g_lines[n].in[i];
        same = ask(&q, o);
        for (i = 0; i < 4; i++) if (!near_(w[i], r[i])) same = FALSE;
        if (same) continue;
        bad++;
        con_print(L"  '%c' line %d: %08x %08x %08x %08x, Windows' %08x %08x %08x %08x\r\n", q.what, n + 1, r[0], r[1], r[2], r[3], w[0], w[1], w[2], w[3]);
    }
    ok(n > 40 && !bad, L"calculated as Microsoft's d2d1.dll does; answers that differ", bad);
    for (k = n = 0; k < 13; k++) if (!GetProcAddress(g_dll, names[k]) || GetProcAddress(g_dll, names[k]) != GetProcAddress(g_dll, (LPCSTR)(ULONG_PTR)(k + 1))) n++;
    ok(!n, L"every function has the number newer Windows gives it; wrong ones", n);
    if (!GetEnvironmentVariableW(L"VX_NO_NATIVE", NULL, 0)) return g_bad;
    for (k = 7; k <= 8; k++) {
        make_fn f = (make_fn)(void *)GetProcAddress(g_dll, (LPCSTR)(ULONG_PTR)k);
        void *vt[] = { (void *)none }, *obj = vt, *out = (void *)1;
        HRESULT hr = f ? f(&obj, NULL, &out) : 0;
        ok(hr == E_NOINTERFACE && !out, k == 7 ? L"D2D1CreateDevice: no Direct2D 1.1, no device" : L"D2D1CreateDeviceContext: likewise", hr);
        out = (void *)1;
        hr = f ? f(NULL, NULL, &out) : 0;
        ok(hr == E_INVALIDARG && !out, L"... for nothing: a wrong argument", hr);
    }
    return g_bad;
}
