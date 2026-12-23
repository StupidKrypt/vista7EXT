/* Direct2D as a program for Windows 10 asks for it, on the real d2d1.dll, WARP and Direct3D of a Windows:
 *     real <d2vx.dll> [<olevx.dll>]
 * A picture is drawn by Windows' own Direct2D with each kind of target, then through d2vx.dll, and compared
 * dot by dot. Run by real.sh (Microsoft's files under Wine) and by tests/vm/cases/d2d.cmd (real Windows). */
#define COBJMACROS
#define INITGUID
#include "../../src/common/vx.h"
#include <objbase.h>
#include <d2d1.h>
#include <d3d11.h>
#include <wincodec.h>
#include "../../src/common/console.h"

typedef HRESULT (WINAPI *create_fn)(D2D1_FACTORY_TYPE, REFIID, const D2D1_FACTORY_OPTIONS *, void **);
enum { SIDE = 64 };
static int g_bad;
static DWORD g_soft[SIDE * SIDE], g_got[SIDE * SIDE];

static void check(BOOL ok, const WCHAR *what, HRESULT hr)
{
    con_print(L"  %s  %s (0x%08x)\r\n", ok ? L"ok  " : L"FAIL", what, (UINT)hr);
    if (!ok) g_bad++;
}

/* red, a blue half, a slanted green line (soft edges) */
static HRESULT paint(ID2D1RenderTarget *t)
{
    static const D2D1_COLOR_F red = { 1, 0, 0, 1 }, blue = { 0, 0, 1, 1 }, green = { 0, 1, 0, 0.5f };
    static const D2D1_RECT_F half = { 0, 0, SIDE / 2, SIDE };
    static const D2D1_POINT_2F from = { 3, 5 }, to = { 60, 47 };
    ID2D1SolidColorBrush *b = NULL, *g = NULL;
    HRESULT hr;
    ID2D1RenderTarget_BeginDraw(t);
    ID2D1RenderTarget_Clear(t, &red);
    ID2D1RenderTarget_CreateSolidColorBrush(t, &blue, NULL, &b);
    ID2D1RenderTarget_CreateSolidColorBrush(t, &green, NULL, &g);
    if (b) ID2D1RenderTarget_FillRectangle(t, &half, (ID2D1Brush *)b);
    if (g) ID2D1RenderTarget_DrawLine(t, from, to, (ID2D1Brush *)g, 5, NULL);
    hr = ID2D1RenderTarget_EndDraw(t, NULL, NULL);
    if (b) ID2D1SolidColorBrush_Release(b);
    if (g) ID2D1SolidColorBrush_Release(g);
    return b && g ? hr : E_FAIL;
}

/* the picture on a DC target (the Rockstar Games Launcher's request but for the type) */
static HRESULT dc_target(create_fn c, D2D1_RENDER_TARGET_TYPE type, D2D1_ALPHA_MODE alpha, DWORD *out)
{
    D2D1_RENDER_TARGET_PROPERTIES p = { type, { DXGI_FORMAT_B8G8R8A8_UNORM, alpha }, 0, 0, 0, 0 };
    BITMAPINFO bi = { { sizeof(BITMAPINFOHEADER), SIDE, -SIDE, 1, 32, BI_RGB } };
    RECT r = { 0, 0, SIDE, SIDE };
    HDC dc = CreateCompatibleDC(NULL);
    DWORD *bits = NULL;
    HBITMAP bm = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, (void **)&bits, NULL, 0);
    ID2D1Factory *f = NULL;
    ID2D1DCRenderTarget *t = NULL;
    HRESULT hr;
    int i;
    SelectObject(dc, bm);
    hr = c(D2D1_FACTORY_TYPE_SINGLE_THREADED, &IID_ID2D1Factory, NULL, (void **)&f);
    if (SUCCEEDED(hr)) hr = ID2D1Factory_CreateDCRenderTarget(f, &p, &t);
    if (SUCCEEDED(hr)) hr = ID2D1DCRenderTarget_BindDC(t, dc, &r);
    if (SUCCEEDED(hr)) hr = paint((ID2D1RenderTarget *)t);
    GdiFlush();
    for (i = 0; bits && i < SIDE * SIDE; i++) out[i] = bits[i] & 0xFFFFFF;
    if (t) ID2D1DCRenderTarget_Release(t);
    if (f) ID2D1Factory_Release(f);
    DeleteDC(dc);
    DeleteObject(bm);
    return hr;
}
static BOOL right(const DWORD *p)
{
    return p[SIDE * 60 + 8] == 0x0000FF && p[SIDE * 8 + 56] == 0xFF0000 && p[SIDE * 26 + 32] != 0x0000FF && p[SIDE * 26 + 32] != 0xFF0000;
}
static int differ(const DWORD *a, const DWORD *b)
{
    int i, n = 0;
    for (i = 0; i < SIDE * SIDE; i++) n += a[i] != b[i];
    return n;
}

static HRESULT window_target(create_fn c, HWND w, D2D1_RENDER_TARGET_TYPE type)
{
    D2D1_RENDER_TARGET_PROPERTIES p = { type };
    D2D1_HWND_RENDER_TARGET_PROPERTIES h = { w, { SIDE, SIDE }, D2D1_PRESENT_OPTIONS_IMMEDIATELY };
    ID2D1Factory *f = NULL;
    ID2D1HwndRenderTarget *t = NULL;
    HRESULT hr = c(D2D1_FACTORY_TYPE_MULTI_THREADED, &IID_ID2D1Factory, NULL, (void **)&f);
    if (SUCCEEDED(hr)) hr = ID2D1Factory_CreateHwndRenderTarget(f, &p, &h, &t);
    if (SUCCEEDED(hr)) hr = paint((ID2D1RenderTarget *)t);
    if (t) ID2D1HwndRenderTarget_Release(t);
    if (f) ID2D1Factory_Release(f);
    return hr;
}

/* a target on a DXGI surface of the software device: does "hardware" matter there? (only told) */
static HRESULT surface_target(create_fn c, D2D1_RENDER_TARGET_TYPE type)
{
    D2D1_RENDER_TARGET_PROPERTIES p = { type, { DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED }, 96, 96, 0, 0 };
    D3D11_TEXTURE2D_DESC td = { SIDE, SIDE, 1, 1, DXGI_FORMAT_B8G8R8A8_UNORM, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE };
    HMODULE m = LoadLibraryW(L"d3d11.dll");
    HRESULT (WINAPI *mk)(void *, int, HMODULE, UINT, void *, UINT, UINT, ID3D11Device **, void *, void *) = m ? (void *)GetProcAddress(m, "D3D11CreateDevice") : NULL;
    static const int levels[] = { 0xa000 };
    ID3D11Device *d = NULL;
    ID3D11Texture2D *x = NULL;
    IDXGISurface *s = NULL;
    ID2D1Factory *f = NULL;
    ID2D1RenderTarget *t = NULL;
    HRESULT hr = mk ? mk(NULL, 5 /* WARP */, NULL, 0x20, (void *)levels, 1, 7, &d, NULL, NULL) : E_NOTIMPL;
    if (SUCCEEDED(hr)) hr = ID3D11Device_CreateTexture2D(d, &td, NULL, &x);
    if (SUCCEEDED(hr)) hr = ID3D11Texture2D_QueryInterface(x, &IID_IDXGISurface, (void **)&s);
    if (SUCCEEDED(hr)) hr = c(D2D1_FACTORY_TYPE_SINGLE_THREADED, &IID_ID2D1Factory, NULL, (void **)&f);
    if (SUCCEEDED(hr)) hr = ID2D1Factory_CreateDxgiSurfaceRenderTarget(f, s, &p, &t);
    if (SUCCEEDED(hr)) hr = paint(t);
    return hr;                                          /* (the program ends soon) */
}

int wmain(int argc, WCHAR **argv)
{
    static const CLSID wic2 = { 0x317d06e8, 0x5f24, 0x433d, { 0xbd, 0xf7, 0x79, 0xce, 0x68, 0xd8, 0xab, 0xc2 } };
    static const WCHAR *const types[] = { L"any", L"software", L"hardware" };
    HMODULE raw = LoadLibraryW(L"d2d1.dll"), vx = argc > 1 ? LoadLibraryW(argv[1]) : NULL, ole = argc > 2 ? LoadLibraryW(argv[2]) : NULL;
    HMODULE d3 = LoadLibraryW(L"d3d10_1.dll");
    HRESULT (WINAPI *d10)(void *, int, HMODULE, UINT, int, UINT, IUnknown **) = d3 ? (void *)GetProcAddress(d3, "D3D10CreateDevice1") : NULL;
    create_fn c0 = raw ? (create_fn)(void *)GetProcAddress(raw, "D2D1CreateFactory") : NULL, c1 = vx ? (create_fn)(void *)GetProcAddress(vx, (LPCSTR)1) : NULL;
    HRESULT own[3], hr;
    IUnknown *dev = NULL;
    HWND w;
    int i, n;
    WCHAR name[MAX_PATH] = L"";
    CoInitialize(NULL);
    if (!c0) { con_print(L"  FAIL  no d2d1.dll on this Windows (%u)\r\n", GetLastError()); return 1; }
    GetModuleFileNameW(raw, name, MAX_PATH);
    hr = d10 ? d10(NULL, 0, NULL, 0x20, 0x9100, 0x20, &dev) : E_NOTIMPL;
    con_print(L"  %s; D3D10CreateDevice1, hardware: 0x%08x\r\n", name, (UINT)hr);
    w = CreateWindowExW(0, L"STATIC", L"d2d", WS_POPUP | WS_VISIBLE, 10, 10, SIDE, SIDE, NULL, NULL, NULL, NULL);
    for (i = 0; i < 3; i++) {
        own[i] = dc_target(c0, i, D2D1_ALPHA_MODE_IGNORE, i == 1 ? g_soft : g_got);
        con_print(L"        Windows' own, %s: DC 0x%08x, window 0x%08x, surface 0x%08x\r\n", types[i], (UINT)own[i], (UINT)window_target(c0, w, i), (UINT)surface_target(c0, i));
    }
    check(own[1] == S_OK && right(g_soft), L"Windows draws the picture in software", own[1]);
    if (!c1) { con_print(L"  FAIL  no d2vx.dll (%u)\r\n", GetLastError()); return 1; }
    for (i = 0; i < 2; i++) {
        hr = dc_target(c1, D2D1_RENDER_TARGET_TYPE_HARDWARE, i ? D2D1_ALPHA_MODE_PREMULTIPLIED : D2D1_ALPHA_MODE_IGNORE, g_got);
        n = differ(g_soft, g_got);
        /* (a real card's edges differ a little from the software's) */
        check(hr == S_OK && right(g_got) && (own[2] == S_OK || !n), i ? L"through VistaExt, hardware only, with alpha: the same picture" : L"through VistaExt, hardware only: the same picture", hr);
        if (n) con_print(L"        (%d of %d dots differ)\r\n", n, SIDE * SIDE);
    }
    hr = window_target(c1, w, D2D1_RENDER_TARGET_TYPE_HARDWARE);
    check(hr == S_OK, L"through VistaExt, hardware only, a window", hr);
    hr = dc_target(c1, D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1_ALPHA_MODE_IGNORE, g_got);
    check(hr == own[0] && right(g_got), L"through VistaExt, any: as Windows'", hr);
    con_print(L"        through VistaExt, surface: 0x%08x\r\n", (UINT)surface_target(c1, 2));
    if (argc > 2) {
        HRESULT (WINAPI *cci)(REFCLSID, IUnknown *, DWORD, REFIID, void **) = ole ? (void *)GetProcAddress(ole, "CoCreateInstance") : NULL;
        IUnknown *u = NULL;
        hr = CoCreateInstance(&wic2, NULL, CLSCTX_INPROC_SERVER, &IID_IWICImagingFactory, (void **)&u);
        con_print(L"        Windows' own WICImagingFactory2: 0x%08x\r\n", (UINT)hr);
        u = NULL;
        hr = cci ? cci(&wic2, NULL, CLSCTX_INPROC_SERVER, &IID_IWICImagingFactory, (void **)&u) : E_FAIL;
        check(hr == S_OK && u, L"through VistaExt, WICImagingFactory2", hr);
    }
    con_print(L"  %d failed\r\n", g_bad);
    return g_bad != 0;
}
