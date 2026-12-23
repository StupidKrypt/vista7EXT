/* Direct2D's "hardware only" on a Vista or 7 without a 3D driver
 * (src/d2vx/d2vx.c), with the d2d1.dll of fake.c.
 *     d2dtest <d2vx.dll> */
#define COBJMACROS
#define INITGUID
#include "../../src/common/vx.h"
#include <objbase.h>
#include <d2d1.h>
#include "../../src/common/console.h"

#define NO_HARDWARE ((HRESULT)0x8899000BL)
#define SOFT D2D1_RENDER_TARGET_TYPE_SOFTWARE
#define HARD D2D1_RENDER_TARGET_TYPE_HARDWARE
typedef HRESULT (WINAPI *create_fn)(D2D1_FACTORY_TYPE, REFIID, const D2D1_FACTORY_OPTIONS *, void **);

static D2D1_RENDER_TARGET_PROPERTIES *asked;
static int *calls, g_bad;
static HRESULT *hardware, *software;

static void check(BOOL ok, const WCHAR *what, HRESULT hr)
{
    con_print(L"  %s  %s (0x%08x, %d call(s))\r\n", ok ? L"ok  " : L"FAIL", what, (UINT)hr, *calls);
    if (!ok) g_bad++;
}

/* the launcher's own request, but for the type */
static D2D1_RENDER_TARGET_PROPERTIES props(D2D1_RENDER_TARGET_TYPE type)
{
    D2D1_RENDER_TARGET_PROPERTIES p;
    p.type = type;
    p.pixelFormat.format = DXGI_FORMAT_B8G8R8A8_UNORM;
    p.pixelFormat.alphaMode = D2D1_ALPHA_MODE_IGNORE;
    p.dpiX = 96.0f; p.dpiY = 120.0f;
    p.usage = D2D1_RENDER_TARGET_USAGE_GDI_COMPATIBLE;
    p.minLevel = D2D1_FEATURE_LEVEL_10;
    return p;
}
static BOOL same_but_type(const D2D1_RENDER_TARGET_PROPERTIES *a, const D2D1_RENDER_TARGET_PROPERTIES *b)
{
    return a->pixelFormat.format == b->pixelFormat.format && a->pixelFormat.alphaMode == b->pixelFormat.alphaMode &&
           a->dpiX == b->dpiX && a->dpiY == b->dpiY && a->usage == b->usage && a->minLevel == b->minLevel;
}

static HRESULT dc(ID2D1Factory *f, D2D1_RENDER_TARGET_TYPE type, ID2D1DCRenderTarget **out)
{
    D2D1_RENDER_TARGET_PROPERTIES p = props(type), before = p;
    HRESULT hr;
    *calls = 0;
    *out = (ID2D1DCRenderTarget *)1;
    hr = ID2D1Factory_CreateDCRenderTarget(f, &p, out);
    if (p.type != before.type || !same_but_type(&p, &before)) { con_print(L"  FAIL  the program's own request was changed\r\n"); g_bad++; }
    return hr;
}

static void factory(create_fn create, D2D1_FACTORY_TYPE type, REFIID iid, const WCHAR *name)
{
    D2D1_RENDER_TARGET_PROPERTIES p = props(HARD);
    D2D1_HWND_RENDER_TARGET_PROPERTIES w = { (HWND)0x1234, { 10, 10 }, D2D1_PRESENT_OPTIONS_NONE };
    ID2D1Factory *f = NULL;
    ID2D1DCRenderTarget *t;
    ID2D1HwndRenderTarget *h = NULL;
    HRESULT hr;
    con_print(L"  %s\r\n", name);
    *hardware = NO_HARDWARE; *software = S_OK; *calls = 0;
    hr = create(type, iid, NULL, (void **)&f);
    check(hr == S_OK && f, L"D2D1CreateFactory", hr);
    if (!f) return;

    hr = dc(f, HARD, &t);
    check(hr == S_OK && t && *calls == 2 && asked[0].type == HARD && asked[1].type == SOFT && same_but_type(&asked[1], &p),
          L"a DC target, hardware only: the software one, all else as asked", hr);
    *calls = 0;
    hr = ID2D1Factory_CreateHwndRenderTarget(f, &p, &w, &h);
    check(hr == S_OK && h && *calls == 2 && asked[0].type == HARD && asked[1].type == SOFT && same_but_type(&asked[1], &p),
          L"a window target, hardware only: the software one, all else as asked", hr);

    hr = dc(f, D2D1_RENDER_TARGET_TYPE_DEFAULT, &t);
    check(hr == S_OK && t && *calls == 1 && asked[0].type == D2D1_RENDER_TARGET_TYPE_DEFAULT, L"no type: Direct2D's own choice", hr);
    hr = dc(f, SOFT, &t);
    check(hr == S_OK && t && *calls == 1, L"software: once", hr);

    *software = E_OUTOFMEMORY;
    hr = dc(f, HARD, &t);
    check(hr == NO_HARDWARE && !t && *calls == 2, L"no software device either: Direct2D's first answer", hr);
    *software = NO_HARDWARE;
    hr = dc(f, D2D1_RENDER_TARGET_TYPE_DEFAULT, &t);
    check(hr == NO_HARDWARE && !t && *calls == 1, L"the same error for another type: left alone", hr);
    *software = S_OK;
    *hardware = 0x887A0002;                                                 /* DXGI_ERROR_NOT_FOUND */
    hr = dc(f, HARD, &t);
    check(hr == S_OK && t && *calls == 2, L"7 with KB2670838 says there is no adapter: the software one", hr);
    *hardware = E_INVALIDARG;
    hr = dc(f, HARD, &t);
    check(hr == E_INVALIDARG && !t && *calls == 1, L"another error: left alone", hr);
    *hardware = S_OK;                                                       /* a PC with a 3D driver */
    hr = dc(f, HARD, &t);
    check(hr == S_OK && t && *calls == 1 && asked[0].type == HARD, L"hardware there: untouched", hr);
    ID2D1Factory_Release(f);
}

/* Direct3D has a hardware device, Direct2D refuses all the same (a card below the level asked for) */
static void with_hardware(create_fn create)
{
    int *d3d_calls = (void *)GetProcAddress(GetModuleHandleW(L"d3d10_1.dll"), "fake_d3d_calls"), *args = (void *)GetProcAddress(GetModuleHandleW(L"d3d10_1.dll"), "fake_d3d_args");
    HRESULT *d3d = (void *)GetProcAddress(GetModuleHandleW(L"d3d10_1.dll"), "fake_d3d"), hr, no = *d3d;
    ID2D1Factory *f = NULL;
    ID2D1DCRenderTarget *t;
    *hardware = NO_HARDWARE; *software = S_OK; *calls = 0;
    create(D2D1_FACTORY_TYPE_SINGLE_THREADED, &IID_ID2D1Factory, NULL, (void **)&f);
    *d3d = S_OK;
    hr = dc(f, HARD, &t);
    check(hr == NO_HARDWARE && !t && *calls == 1 && *d3d_calls == 1 && *args, L"Direct3D has hardware: Direct2D's refusal stands", hr);
    *d3d = no;
    hr = dc(f, HARD, &t);
    check(hr == S_OK && t && *d3d_calls == 2, L"now it has none: the software one", hr);
    dc(f, HARD, &t);
    check(*d3d_calls == 2, L"... and Direct3D is not asked again", *d3d_calls);
    ID2D1Factory_Release(f);
}

int wmain(int argc, WCHAR **argv)
{
    HMODULE m = argc > 1 ? LoadLibraryW(argv[1]) : NULL, fk = GetModuleHandleW(L"d2d1.dll");
    create_fn create = m ? (create_fn)(void *)GetProcAddress(m, "D2D1CreateFactory") : NULL;
    void **tables = (void **)GetProcAddress(fk, "fake_tables"), *was[2][17];
    int i, k, changed = 0;
    asked = (void *)GetProcAddress(fk, "fake_asked");
    calls = (void *)GetProcAddress(fk, "fake_calls");
    hardware = (void *)GetProcAddress(fk, "fake_hardware");
    software = (void *)GetProcAddress(fk, "fake_software");
    if (!GetModuleHandleW(L"d3d10_1.dll")) LoadLibraryW(L"d3d10_1.dll");
    if (!create || !asked) { con_print(L"  FAIL  d2vx.dll does not load (%u)\r\n", GetLastError()); return 1; }
    for (i = 0; i < 2; i++) for (k = 0; k < 17; k++) was[i][k] = ((void **)tables[i])[k];

    check((void *)create == (void *)GetProcAddress(m, (LPCSTR)1), L"number 1 is D2D1CreateFactory (the launcher imports it by number)", 0);
    with_hardware(create);
    factory(create, D2D1_FACTORY_TYPE_SINGLE_THREADED, &IID_ID2D1Factory, L"a factory for one thread:");
    factory(create, D2D1_FACTORY_TYPE_MULTI_THREADED, &IID_IUnknown, L"a factory for more threads, asked for as IUnknown:");
    factory(create, D2D1_FACTORY_TYPE_SINGLE_THREADED, &IID_ID2D1Factory, L"a second one for one thread:");
    for (i = 0; i < 2; i++) for (k = 0; k < 17; k++) if (((void **)tables[i])[k] != was[i][k]) changed |= 1 << k;
    check(changed == (1 << 14 | 1 << 16), L"only the two functions are changed", (HRESULT)changed);
    {
        void *f = (void *)1;
        HRESULT hr = create((D2D1_FACTORY_TYPE)7, &IID_ID2D1Factory, NULL, &f);
        check(hr == E_INVALIDARG && !f, L"no factory: Direct2D's answer", hr);
    }
    con_print(L"  %d failed\r\n", g_bad);
    return g_bad != 0;
}
