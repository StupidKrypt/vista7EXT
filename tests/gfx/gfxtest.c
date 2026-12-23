/* gfxtest.c - d11vx.dll and dxvx.dll as programs use them (run_gfx.sh).
 *
 *   gfxtest.exe [old10|old11|old12|old13] [native|installed]  (words in any order)
 *
 * native: without the companions, what Windows does by itself (its failures say what VistaExt is for).
 * installed: LoadLibrary("dxgi.dll") and GetProcAddress as programs do, on a PC where VistaExt is set up for this exe.
 *
 * Beside the exe: the two companions of one build and, when there are any, the real d3d11.dll, dxgi.dll and
 * d3d10warp.dll of one old Windows (Wine then runs Microsoft's own code; natfix.h). Without them Wine's
 * DXGI is made to answer like an old one: old11 = DXGI 1.1 (Vista, 7), old12 = 1.2 (8), old13 = 1.3 (8.1).
 * Says what it checks; exit code = number of failures. */
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <d3d11_4.h>
#include <dxgi1_6.h>
#include "../../src/common/compchain.h"
#include "natfix.h"
#include "shaders.h"

static int g_fail, g_ok;
static void out(const char *f, ...) { char b[700]; DWORD n; va_list a; va_start(a, f); wvsprintfA(b, f, a); va_end(a); WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), b, lstrlenA(b), &n, 0); }
#define CHECK(c, ...) do { if (c) { g_ok++; out("  ok    "); } else { g_fail++; out("  FAIL  "); } out(__VA_ARGS__); out("\n"); } while (0)
void *memset(void *d, int c, size_t n) { unsigned char *p = d; while (n--) *p++ = (unsigned char)c; return d; }
void *memcpy(void *d, const void *s, size_t n) { unsigned char *p = d; const unsigned char *q = s; while (n--) *p++ = *q++; return d; }
int memcmp(const void *a, const void *b, size_t n) { const unsigned char *p = a, *q = b; while (n--) if (*p++ != *q++) return 1; return 0; }
#define E_CALL ((HRESULT)0x887A0001)
WINBASEAPI BOOL WINAPI GetProcessHandleCount(HANDLE, DWORD *);

typedef HRESULT (WINAPI *mk2)(UINT, REFIID, void **);
static HMODULE g_d11, g_dxgi, g_d11vx, g_dxvx;
static PFN_D3D11_CREATE_DEVICE make_dev;
static PFN_D3D11_CREATE_DEVICE_AND_SWAP_CHAIN make_both;
static mk2 make_fac;
static D3D_DRIVER_TYPE g_type = D3D_DRIVER_TYPE_HARDWARE;
static UINT g_vendor;
static BOOL g_nocard, g_win8, g_wine, g_native;
static BOOL g_pixels;                   /* the device draws */
static UINT g_dxgi_minor;               /* the DXGI under test: 1.<this> */

/* the object's identity */
static IUnknown *id(void *o) { IUnknown *u = NULL; if (!o || FAILED(IUnknown_QueryInterface((IUnknown *)o, &IID_IUnknown, (void **)&u))) return NULL; IUnknown_Release(u); return u; }
static HRESULT has(void *o, REFIID iid) { IUnknown *u = NULL; HRESULT hr = IUnknown_QueryInterface((IUnknown *)o, iid, (void **)&u); if (SUCCEEDED(hr) && u) IUnknown_Release(u); return hr; }

/* ---- Wine's DXGI, made older: the interfaces, swap effects and flags of a newer one refused as
 * the real DLLs refuse them (measured, see run_gfx.sh) */
static UINT g_old = 99;
static HRESULT (STDMETHODCALLTYPE *was_fqi)(void *, REFIID, void **), (STDMETHODCALLTYPE *was_sqi)(void *, REFIID, void **),
    (STDMETHODCALLTYPE *was_mk)(IDXGIFactory *, IUnknown *, DXGI_SWAP_CHAIN_DESC *, IDXGISwapChain **),
    (STDMETHODCALLTYPE *was_mkh)(IDXGIFactory2 *, IUnknown *, HWND, const DXGI_SWAP_CHAIN_DESC1 *, const DXGI_SWAP_CHAIN_FULLSCREEN_DESC *, IDXGIOutput *, IDXGISwapChain1 **),
    (STDMETHODCALLTYPE *was_rs)(IDXGISwapChain *, UINT, UINT, UINT, DXGI_FORMAT, UINT);
static void put(void *obj, UINT slot, void *to, void **was)
{
    void **at = &(*(void ***)obj)[slot]; DWORD old;
    if (*at == to || *was) return;       /* (once for a class: VistaExt changes the entry after it) */
    VirtualProtect(at, sizeof(*at), PAGE_READWRITE, &old); *was = *at; *at = to; VirtualProtect(at, sizeof(*at), old, &old);
}
static HRESULT STDMETHODCALLTYPE old_fqi(void *me, REFIID iid, void **o)
{
    const GUID *g[] = { &IID_IDXGIFactory1, &IID_IDXGIFactory2, &IID_IDXGIFactory3, &IID_IDXGIFactory4, &IID_IDXGIFactory5, &IID_IDXGIFactory6, &IID_IDXGIFactory7 }; UINT i;
    for (i = 0; i < 7; i++) if (i + 1 > g_old && IsEqualGUID(iid, g[i])) { *o = NULL; return E_NOINTERFACE; }
    return was_fqi(me, iid, o);
}
static HRESULT STDMETHODCALLTYPE old_sqi(void *me, REFIID iid, void **o)
{
    const GUID *g[] = { &IID_IDXGISwapChain1, &IID_IDXGISwapChain2, &IID_IDXGISwapChain3, &IID_IDXGISwapChain4 }; UINT i;
    for (i = 0; i < 4; i++) if (i + 2 > g_old && IsEqualGUID(iid, g[i])) { *o = NULL; return E_NOINTERFACE; }
    return was_sqi(me, iid, o);
}
static BOOL too_new(UINT effect, UINT flags) { return effect == 4 || (effect == 3 && g_old < 2) || (flags & 0x800) || ((flags & 0x40) && (g_old < 3 || effect < 3)); }
static HRESULT STDMETHODCALLTYPE old_rs(IDXGISwapChain *me, UINT n, UINT w, UINT h, DXGI_FORMAT f, UINT fl) { return (fl & 0x800) || ((fl & 0x40) && g_old < 3) ? E_CALL : was_rs(me, n, w, h, f, fl); }
static void old_chain(IUnknown *s) { if (s) { put(s, 0, old_sqi, (void **)&was_sqi); put(s, 13, old_rs, (void **)&was_rs); } }
static HRESULT STDMETHODCALLTYPE old_mk(IDXGIFactory *me, IUnknown *dev, DXGI_SWAP_CHAIN_DESC *d, IDXGISwapChain **o)
{
    HRESULT hr;
    if (too_new(d->SwapEffect, d->Flags)) return E_CALL;
    hr = was_mk(me, dev, d, o); if (SUCCEEDED(hr)) old_chain((IUnknown *)*o); return hr;
}
static HRESULT STDMETHODCALLTYPE old_mkh(IDXGIFactory2 *me, IUnknown *dev, HWND h, const DXGI_SWAP_CHAIN_DESC1 *d, const DXGI_SWAP_CHAIN_FULLSCREEN_DESC *f, IDXGIOutput *r, IDXGISwapChain1 **o)
{
    HRESULT hr;
    if (too_new(d->SwapEffect, d->Flags) || (d->Scaling == DXGI_SCALING_NONE && d->SwapEffect < 3)) return E_CALL;
    hr = was_mkh(me, dev, h, d, f, r, o); if (SUCCEEDED(hr)) old_chain((IUnknown *)*o); return hr;
}
static void make_old(UINT minor)
{
    IDXGIFactory2 *f = NULL;
    HRESULT (WINAPI *f1)(REFIID, void **) = (void *)GetProcAddress(g_dxgi, "CreateDXGIFactory1");
    g_old = minor;
    f1(&IID_IDXGIFactory2, (void **)&f);
    put(f, 15, old_mkh, (void **)&was_mkh); put(f, 10, old_mk, (void **)&was_mk); put(f, 0, old_fqi, (void **)&was_fqi);
    IDXGIFactory2_Release(f);
}

/* ---- Drawing and looking */
static ID3D11Device *g_dev; static ID3D11DeviceContext *g_ctx;
static HWND window(void)
{
    WNDCLASSW c = { 0, DefWindowProcW, 0, 0, GetModuleHandleW(NULL), 0, 0, 0, 0, L"gfxtest" };
    RegisterClassW(&c);
    return CreateWindowExW(WS_EX_TOPMOST, L"gfxtest", L"gfxtest", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 10, 10, 200, 200, 0, 0, c.hInstance, 0);
}
#define SIDE 32
/* fills <r> of the back buffer with one colour, as a program draws its dirty rectangle */
static void draw(IDXGISwapChain *sc, RECT r, UINT col)
{
    static UINT px[SIDE * SIDE]; ID3D11Resource *t = NULL; D3D11_BOX b = { r.left, r.top, 0, r.right, r.bottom, 1 }; UINT i;
    for (i = 0; i < SIDE * SIDE; i++) px[i] = 0xff000000 | col;
    if (FAILED(IDXGISwapChain_GetBuffer(sc, 0, &IID_ID3D11Resource, (void **)&t))) return;
    ID3D11DeviceContext_UpdateSubresource(g_ctx, t, 0, &b, px, SIDE * 4, 0); ID3D11Resource_Release(t);
}
static UINT g_seen[SIDE][SIDE];
static BOOL look(IDXGISwapChain *sc, UINT buffer)
{
    ID3D11Texture2D *t = NULL, *s = NULL; D3D11_TEXTURE2D_DESC d; D3D11_MAPPED_SUBRESOURCE m; UINT x, y; BOOL ok = FALSE;
    if (FAILED(IDXGISwapChain_GetBuffer(sc, buffer, &IID_ID3D11Texture2D, (void **)&t))) return FALSE;
    ID3D11Texture2D_GetDesc(t, &d); d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ; d.MiscFlags = 0;
    if (SUCCEEDED(ID3D11Device_CreateTexture2D(g_dev, &d, NULL, &s))) {
        ID3D11DeviceContext_CopyResource(g_ctx, (ID3D11Resource *)s, (ID3D11Resource *)t);
        if (SUCCEEDED(ID3D11DeviceContext_Map(g_ctx, (ID3D11Resource *)s, 0, D3D11_MAP_READ, 0, &m))) {
            for (y = 0; y < SIDE; y++) for (x = 0; x < SIDE; x++) g_seen[y][x] = ((UINT *)((BYTE *)m.pData + y * m.RowPitch))[x] & 0xffffff;
            ID3D11DeviceContext_Unmap(g_ctx, (ID3D11Resource *)s, 0); ok = TRUE;
        }
        ID3D11Texture2D_Release(s);
    }
    ID3D11Texture2D_Release(t);
    return ok;
}

/* ---- What newer programs ask */
static void test_device(void)
{
    static const D3D_FEATURE_LEVEL lv[] = { D3D_FEATURE_LEVEL_12_1, D3D_FEATURE_LEVEL_12_0, D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0 };
    static const struct { const GUID *g; const char *n; } q[] = { { &IID_ID3D11Device1, "ID3D11Device1" }, { &IID_ID3D11Device2, "ID3D11Device2" }, { &IID_ID3D11Device3, "ID3D11Device3" },
        { &IID_ID3D11Device4, "ID3D11Device4" }, { &IID_ID3D11Device5, "ID3D11Device5" }, { &IID_ID3D11Multithread, "ID3D11Multithread" }, { &IID_IDXGIDevice1, "IDXGIDevice1" },
        { &IID_IDXGIDevice2, "IDXGIDevice2" }, { &IID_IDXGIDevice3, "IDXGIDevice3" }, { &IID_IDXGIDevice4, "IDXGIDevice4" }, { &IID_ID3D11DeviceContext1, "ID3D11DeviceContext1" },
        { &IID_ID3D11DeviceContext2, "ID3D11DeviceContext2" }, { &IID_ID3D11DeviceContext3, "ID3D11DeviceContext3" }, { &IID_ID3D11DeviceContext4, "ID3D11DeviceContext4" } };
    D3D_FEATURE_LEVEL got = 0, ref = 0; HRESULT hr; UINT i, wrong = 0;
    ID3D11Device *a = NULL, *b = NULL, *own = NULL; ID3D11DeviceContext *c = NULL, *ownctx = NULL; ID3D11Texture2D *t = NULL; ID3D11Buffer *bu = NULL; IDXGIDevice *dd = NULL;
    D3D11_TEXTURE2D_DESC td = { 64, 64, 1, 1, DXGI_FORMAT_B8G8R8A8_UNORM, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, 0, 0 };
    D3D11_BUFFER_DESC bd = { 256, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };

    hr = make_dev(NULL, g_type, NULL, D3D11_CREATE_DEVICE_BGRA_SUPPORT, lv, 6, D3D11_SDK_VERSION, &g_dev, &got, &g_ctx);
    if (FAILED(hr)) hr = make_dev(NULL, g_type = D3D_DRIVER_TYPE_WARP, NULL, D3D11_CREATE_DEVICE_BGRA_SUPPORT, lv, 6, D3D11_SDK_VERSION, &g_dev, &got, &g_ctx);
    if (FAILED(hr)) hr = make_dev(NULL, g_type = D3D_DRIVER_TYPE_NULL, NULL, D3D11_CREATE_DEVICE_BGRA_SUPPORT, lv, 6, D3D11_SDK_VERSION, &g_dev, &got, &g_ctx);
    CHECK(SUCCEEDED(hr) && g_dev && g_ctx, "D3D11CreateDevice, levels 12_1 to 10_0 asked: 0x%08x, level %x (%s)", hr, got, g_type == D3D_DRIVER_TYPE_HARDWARE ? "HARDWARE" : g_type == D3D_DRIVER_TYPE_WARP ? "WARP" : "NULL");
    if (!g_dev || !g_ctx) return;
    ((PFN_D3D11_CREATE_DEVICE)(void *)GetProcAddress(g_d11, "D3D11CreateDevice"))(NULL, g_type == D3D_DRIVER_TYPE_HARDWARE && g_nocard ? D3D_DRIVER_TYPE_WARP : g_type, NULL, D3D11_CREATE_DEVICE_BGRA_SUPPORT, lv + 3, 3, D3D11_SDK_VERSION, &own, &ref, &ownctx);
    CHECK(got == ID3D11Device_GetFeatureLevel(g_dev) && got >= ref, "the level is the device's own (Windows without VistaExt: %x)", ref);

    /* ANGLE, Renderer11::getD3DTextureInfo: "if (textureDevice != mDevice) ... Texture's device does not match." */
    ID3D11Device_CreateTexture2D(g_dev, &td, NULL, &t);
    if (t) ID3D11Texture2D_GetDevice(t, &a);
    CHECK(t && a == g_dev, "ANGLE: a texture's device is the device (%p, %p)", a, g_dev);
    if (a) ID3D11Device_Release(a);
    ID3D11DeviceContext_GetDevice(g_ctx, &b);
    CHECK(b == g_dev, "the context's device is the device");
    if (b) ID3D11Device_Release(b);
    ID3D11Device_GetImmediateContext(g_dev, &c);
    CHECK(c == g_ctx, "there is one immediate context");
    if (c) ID3D11DeviceContext_Release(c);
    a = NULL; ID3D11Device_CreateBuffer(g_dev, &bd, NULL, &bu); if (bu) ID3D11Buffer_GetDevice(bu, &a);
    CHECK(a == g_dev, "a buffer's device is the device");
    if (a) ID3D11Device_Release(a);
    if (bu) ID3D11Buffer_Release(bu);
    /* Chromium, d3d_image_backing.cc: CHECK(texture_d3d11_device_ == angle_d3d11_device_), the one from IDXGIDevice and back */
    a = NULL; ID3D11Device_QueryInterface(g_dev, &IID_IDXGIDevice, (void **)&dd);
    if (dd) IDXGIDevice_QueryInterface(dd, &IID_ID3D11Device, (void **)&a);
    CHECK(a == g_dev && id(dd) == id(g_dev), "Chromium: device -> IDXGIDevice -> device is the same");
    if (a) ID3D11Device_Release(a);
    if (t) ID3D11Texture2D_Release(t);
    for (i = 0; own && i < sizeof(q) / sizeof(q[0]); i++) {
        BOOL ctx = i >= 10;
        HRESULT x = has(ctx ? (void *)g_ctx : (void *)g_dev, q[i].g), y = has(ctx ? (void *)ownctx : (void *)own, q[i].g);
        if (x != y) { wrong++; out("        %s: 0x%08x, Windows itself 0x%08x\n", q[i].n, x, y); }
    }
    CHECK(own && !wrong, "newer interfaces: exactly the ones Windows has");
    CHECK(has(g_ctx, &IID_ID3D11Multithread) == has(ownctx, &IID_ID3D11Multithread), "ID3D11Multithread of the context: Windows' own answer (0x%08x)", has(ownctx, &IID_ID3D11Multithread));
    if (own) ID3D11Device_Release(own);
    if (ownctx) ID3D11DeviceContext_Release(ownctx);
    {   ID3D11Device *v = NULL; hr = make_dev(NULL, g_type, NULL, D3D11_CREATE_DEVICE_VIDEO_SUPPORT, NULL, 0, D3D11_SDK_VERSION, &v, NULL, NULL);
        CHECK(SUCCEEDED(hr) || g_dxgi_minor >= 2, "a flag Direct3D 11.0 does not know (VIDEO_SUPPORT) does not stop the device: 0x%08x", hr); if (v) ID3D11Device_Release(v); }
    if (dd) IDXGIDevice_Release(dd);
}

static IDXGIFactory6 *g_f6;
static void test_factory(void)
{
    IDXGIDevice *dd = NULL; IDXGIAdapter *a = NULL, *a2 = NULL; IDXGIFactory *f0 = NULL, *f1 = NULL; IDXGIFactory2 *f2 = NULL; IDXGIFactory6 *f6 = NULL, *g6 = NULL;
    HRESULT hr; BOOL tear = 77; DXGI_ADAPTER_DESC d, e; ULONG r1, r2; UINT i;
    static const struct { const GUID *g; const char *n; } q[] = { { &IID_IDXGIFactory1, "1" }, { &IID_IDXGIFactory2, "2" }, { &IID_IDXGIFactory3, "3" }, { &IID_IDXGIFactory4, "4" }, { &IID_IDXGIFactory5, "5" }, { &IID_IDXGIFactory6, "6" } };
    /* Microsoft's own way to the factory of a device (and ANGLE's, Direct2D programs') */
    ID3D11Device_QueryInterface(g_dev, &IID_IDXGIDevice, (void **)&dd);
    IDXGIDevice_GetAdapter(dd, &a); IDXGIDevice_GetAdapter(dd, &a2);
    CHECK(a && a == a2, "the device's adapter is one object");
    IDXGIAdapter_GetParent(a, &IID_IDXGIFactory, (void **)&f0); IDXGIAdapter_GetParent(a, &IID_IDXGIFactory, (void **)&f1);
    CHECK(f0 && f0 == f1, "its factory is one object");
    hr = IDXGIAdapter_GetParent(a, &IID_IDXGIFactory2, (void **)&f2);
    CHECK(SUCCEEDED(hr) && id(f2) == id(f0), "device -> adapter -> GetParent(IDXGIFactory2): 0x%08x, the same object", hr);
    hr = IDXGIAdapter_GetParent(a, &IID_IDXGIFactory6, (void **)&f6);
    CHECK(SUCCEEDED(hr) && id(f6) == id(f0), "... IDXGIFactory6: 0x%08x, the same object", hr);
    if (f2) {
        r1 = IDXGIFactory2_AddRef(f2); r2 = IDXGIFactory_AddRef(f0);
        CHECK(r2 == r1 + 1, "all its interfaces count its references together (%u, %u)", r1, r2);
        IDXGIFactory2_Release(f2); IDXGIFactory_Release(f0);
    }
    hr = make_fac(0, &IID_IDXGIFactory6, (void **)&g_f6);
    CHECK(SUCCEEDED(hr) && g_f6, "CreateDXGIFactory2(IDXGIFactory6): 0x%08x", hr);
    if (!g_f6) return;
    for (i = 0; i < 6; i++) {
        IUnknown *u = NULL, *w = NULL;
        hr = IDXGIFactory6_QueryInterface(g_f6, q[i].g, (void **)&u);
        if (SUCCEEDED(hr)) IUnknown_QueryInterface(u, q[i].g, (void **)&w);
        CHECK(u && u == w && id(u) == id(g_f6), "IDXGIFactory%s: asked again, the same pointer; one identity", q[i].n);
        if (u) IUnknown_Release(u);
        if (w) IUnknown_Release(w);
    }
    IDXGIFactory6_QueryInterface(g_f6, &IID_IDXGIFactory6, (void **)&g6);
    hr = IDXGIFactory6_CheckFeatureSupport(g_f6, DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tear, sizeof(tear));
    CHECK(SUCCEEDED(hr) && !tear, "tearing: asked 0x%08x, not there", hr);
    IDXGIAdapter_Release(a2); a2 = NULL;
    IDXGIFactory6_EnumAdapters(g_f6, 0, &a2);
    if (a2) {
        IDXGIAdapter1 *l = NULL, *p = NULL;
        IDXGIAdapter_GetDesc(a2, &d);
        hr = IDXGIFactory6_EnumAdapterByLuid(g_f6, d.AdapterLuid, &IID_IDXGIAdapter1, (void **)&l);
        if (l) IDXGIAdapter1_GetDesc(l, &e);
        CHECK(l && e.AdapterLuid.LowPart == d.AdapterLuid.LowPart, "EnumAdapterByLuid finds the adapter: 0x%08x", hr);
        hr = IDXGIFactory6_EnumAdapterByGpuPreference(g_f6, 0, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, &IID_IDXGIAdapter1, (void **)&p);
        CHECK(SUCCEEDED(hr) && p, "EnumAdapterByGpuPreference(0): 0x%08x", hr);
        if (l) IDXGIAdapter1_Release(l);
        if (p) IDXGIAdapter1_Release(p);
        CHECK(IDXGIFactory6_EnumAdapterByGpuPreference(g_f6, 99, 0, &IID_IDXGIAdapter1, (void **)&p) == (HRESULT)0x887A0002, "... number 99: not found");
        CHECK(g_wine || g_dxgi_minor >= 4 || has(a2, &IID_IDXGIAdapter3) == E_NOINTERFACE, "no IDXGIAdapter3: nothing can count video memory here");
        if (g_type != D3D_DRIVER_TYPE_NULL) {
            ID3D11Device *x = NULL; hr = make_dev(a2, D3D_DRIVER_TYPE_UNKNOWN, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &x, NULL, NULL);
            out("        a device on the enumerated adapter: 0x%08x\n", hr); if (x) ID3D11Device_Release(x);
        }
        IDXGIAdapter_Release(a2);
    }
    if (g6) IDXGIFactory6_Release(g6);
    if (f0) IDXGIFactory_Release(f0);
    if (f1) IDXGIFactory_Release(f1);
    if (f2) IDXGIFactory2_Release(f2);
    if (f6) IDXGIFactory6_Release(f6);
    if (a) IDXGIAdapter_Release(a);
    IDXGIDevice_Release(dd);
}

/* the picture last shown is <want>? (buffer N-1: measured with the real DLLs) */
static UINT g_want[SIDE][SIDE];
static void want(RECT r, UINT col) { LONG x, y; for (y = r.top; y < r.bottom; y++) for (x = r.left; x < r.right; x++) g_want[y][x] = col; }
static int differ(void) { int n = 0, x, y; for (y = 0; y < SIDE; y++) for (x = 0; x < SIDE; x++) n += g_seen[y][x] != g_want[y][x]; return n; }

/* (while the window is covered, 8 turns the buffers and a chain that copies does not) */
static BOOL shown_is_wanted(IDXGISwapChain *sc, HRESULT hr, UINT n)
{
    return (look(sc, n - 1) && !differ()) || (hr == (HRESULT)0x087A0001 && look(sc, 0) && !differ());
}
static void test_parts(HWND h, UINT buffers)
{
    DXGI_SWAP_CHAIN_DESC1 d = { SIDE, SIDE, DXGI_FORMAT_B8G8R8A8_UNORM, FALSE, { 1, 0 }, DXGI_USAGE_RENDER_TARGET_OUTPUT, buffers, DXGI_SCALING_STRETCH, DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL, DXGI_ALPHA_MODE_IGNORE, 0 };
    IDXGISwapChain1 *sc = NULL; HRESULT hr; UINT i; DXGI_PRESENT_PARAMETERS pp = { 0 };
    static const RECT full = { 0, 0, SIDE, SIDE }, part[4] = { { 4, 4, 12, 12 }, { 8, 8, 20, 16 }, { 0, 30, 32, 32 }, { 10, 2, 11, 3 } };
    hr = IDXGIFactory6_CreateSwapChainForHwnd(g_f6, (IUnknown *)g_dev, h, &d, NULL, NULL, &sc);
    if (FAILED(hr)) { CHECK(0, "FLIP_SEQUENTIAL, %d buffers: 0x%08x", buffers, hr); return; }
    /* first frame: all of it; then parts, the rest never drawn again */
    draw((IDXGISwapChain *)sc, full, 0x112233); want(full, 0x112233);
    hr = IDXGISwapChain1_Present1(sc, 0, 0, &pp);
    CHECK(SUCCEEDED(hr), "%d buffers: Present1, the whole picture: 0x%08x", buffers, hr);
    for (i = 0; i < 4; i++) {
        RECT r = part[i]; pp.DirtyRectsCount = 1; pp.pDirtyRects = &r;
        draw((IDXGISwapChain *)sc, r, 0x40 * (i + 1)); want(r, 0x40 * (i + 1));
        hr = IDXGISwapChain1_Present1(sc, 0, 0, &pp);
        CHECK(SUCCEEDED(hr) && shown_is_wanted((IDXGISwapChain *)sc, hr, buffers), "%d buffers: Present1 with one dirty rectangle, frame %d: 0x%08x, %d wrong pixels in the picture shown", buffers, i + 2, hr, differ());
    }
    {   /* Microsoft's example: scrolled up by ten lines, a new line at the bottom, something that moves on top */
        RECT dirty[2] = { { 3, 12, 9, 18 }, { 0, 22, 32, 32 } }, sr = { 0, 0, 32, 22 }; POINT off = { 0, -10 }; int x, y;
        for (y = 0; y < 22; y++) for (x = 0; x < SIDE; x++) g_want[y][x] = g_want[y + 10][x];
        for (i = 0; i < 2; i++) { draw((IDXGISwapChain *)sc, dirty[i], 0xabc000 + i); want(dirty[i], 0xabc000 + i); }
        pp.DirtyRectsCount = 2; pp.pDirtyRects = dirty; pp.pScrollRect = &sr; pp.pScrollOffset = &off;
        hr = IDXGISwapChain1_Present1(sc, 0, 0, &pp);
        CHECK(SUCCEEDED(hr) && shown_is_wanted((IDXGISwapChain *)sc, hr, buffers), "%d buffers: Present1, scrolled, with two dirty rectangles: 0x%08x, %d wrong pixels", buffers, hr, differ());
    }
    IDXGISwapChain1_Release(sc);
    ID3D11DeviceContext_ClearState(g_ctx); ID3D11DeviceContext_Flush(g_ctx);
}

static void test_chain(HWND h)
{
    static const GUID *const sg[] = { &IID_IDXGISwapChain, &IID_IDXGISwapChain1, &IID_IDXGISwapChain2, &IID_IDXGISwapChain3, &IID_IDXGISwapChain4 };
    DXGI_SWAP_CHAIN_DESC d = { { SIDE, SIDE, { 0, 0 }, DXGI_FORMAT_B8G8R8A8_UNORM, 0, 0 }, { 1, 0 }, DXGI_USAGE_RENDER_TARGET_OUTPUT, 2, h, TRUE, DXGI_SWAP_EFFECT_FLIP_DISCARD, DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT }, g;
    IDXGISwapChain *sc = NULL; HRESULT hr; UINT i, lat = 0; IDXGISwapChain4 *s4 = NULL; DWORD w[6]; HANDLE e1, e2;
    /* OBS (d3d11-subsystem.cpp, gs_swap_chain): IDXGIFactory5 there -> flip model, waitable object, IDXGISwapChain2 taken for granted */
    hr = IDXGIFactory6_CreateSwapChain(g_f6, (IUnknown *)g_dev, &d, &sc);
    if (hr == (HRESULT)0xC00000BB) { out("  skip  8.1's own waitable object needs a window manager Wine has not (0x%08x)\n", hr); d.Flags = 0; hr = IDXGIFactory6_CreateSwapChain(g_f6, (IUnknown *)g_dev, &d, &sc); }
    CHECK(SUCCEEDED(hr) && sc, "FLIP_DISCARD%s, as OBS: 0x%08x", d.Flags ? " with a waitable object" : "", hr);
    if (sc) {
        ID3D11Device *a = NULL, *b = NULL; IDXGIFactory2 *p = NULL; ID3D11Texture2D *t = NULL;
        IDXGISwapChain_GetDevice(sc, &IID_ID3D11Device, (void **)&a);
        IDXGISwapChain_GetBuffer(sc, 0, &IID_ID3D11Texture2D, (void **)&t); if (t) ID3D11Texture2D_GetDevice(t, &b);
        CHECK(a == g_dev && b == g_dev, "the chain's device and its buffer's device are the device");
        if (a) ID3D11Device_Release(a);
        if (b) ID3D11Device_Release(b);
        if (t) ID3D11Texture2D_Release(t);
        /* (made by another factory of the program's; Windows' own rule from 7 with KB2670838 on: the parent is the device's) */
        hr = IDXGISwapChain_GetParent(sc, &IID_IDXGIFactory2, (void **)&p);
        {   IDXGIDevice *dd = NULL; IDXGIAdapter *da = NULL; IDXGIFactory *df = NULL; ID3D11Device_QueryInterface(g_dev, &IID_IDXGIDevice, (void **)&dd); IDXGIDevice_GetAdapter(dd, &da); IDXGIAdapter_GetParent(da, &IID_IDXGIFactory, (void **)&df);
            CHECK(SUCCEEDED(hr) && (id(p) == id(df) || id(p) == id(g_f6)), "its parent is the device's factory, or the one asked (0x%08x)", hr); IDXGIFactory_Release(df); IDXGIAdapter_Release(da); IDXGIDevice_Release(dd); }
        if (p) IDXGIFactory2_Release(p);
        for (i = 0; i < 5; i++) {
            IUnknown *u = NULL, *v = NULL;
            hr = IDXGISwapChain_QueryInterface(sc, sg[i], (void **)&u); IDXGISwapChain_QueryInterface(sc, sg[i], (void **)&v);
            CHECK(SUCCEEDED(hr) && u == v && id(u) == id(sc) && (i || u == (IUnknown *)sc), "IDXGISwapChain%d: 0x%08x, the same object, the same pointer each time", i, hr);
            if (u) IUnknown_Release(u);
            if (v) IUnknown_Release(v);
        }
        IDXGISwapChain_QueryInterface(sc, &IID_IDXGISwapChain4, (void **)&s4);
    }
    if (s4) {
        UINT can = 9; DXGI_SWAP_CHAIN_DESC1 d1; HWND hw = NULL; ID3D11DeviceContext_Flush(g_ctx);
        IDXGISwapChain4_GetDesc(s4, &g); IDXGISwapChain4_GetDesc1(s4, &d1); IDXGISwapChain4_GetHwnd(s4, &hw);
        CHECK(g.SwapEffect == d1.SwapEffect && g.Flags == d1.Flags && d1.Width == SIDE && hw == h, "GetDesc, GetDesc1 and GetHwnd agree: effect %d, flags 0x%x, %d buffers", g.SwapEffect, g.Flags, g.BufferCount);
        CHECK(g_dxgi_minor >= 5 || g.SwapEffect != DXGI_SWAP_EFFECT_FLIP_DISCARD, "GetDesc does not claim the swap effect Windows does not have");
        CHECK((g.Flags & 0x40) == (d.Flags & 0x40), "GetDesc: the waitable object is reported");
        hr = IDXGISwapChain4_CheckColorSpaceSupport(s4, DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020, &can);
        CHECK(g_dxgi_minor >= 4 || (SUCCEEDED(hr) && !can && FAILED(IDXGISwapChain4_SetColorSpace1(s4, DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020)) && SUCCEEDED(IDXGISwapChain4_SetColorSpace1(s4, 0))),
              "HDR10 is neither claimed nor accepted, sRGB is");
        CHECK(g_dxgi_minor >= 5 || FAILED(IDXGISwapChain4_SetHDRMetaData(s4, DXGI_HDR_METADATA_TYPE_HDR10, sizeof(DXGI_HDR_METADATA_HDR10), &can)), "HDR metadata: refused");
        if (d.Flags) {
            e1 = IDXGISwapChain4_GetFrameLatencyWaitableObject(s4); e2 = IDXGISwapChain4_GetFrameLatencyWaitableObject(s4);
            CHECK(e1 && e2 && e1 != e2, "the waitable object: a handle of the program's own each time");
            CloseHandle(e2);
            hr = IDXGISwapChain4_GetMaximumFrameLatency(s4, &lat);
            CHECK(SUCCEEDED(hr) && lat == 1, "one frame at a time by default (%d)", lat);
            w[0] = WaitForSingleObject(e1, 0); w[1] = WaitForSingleObject(e1, 0);
            hr = IDXGISwapChain4_Present(s4, 1, 0);
            w[2] = WaitForSingleObject(e1, 2000); w[3] = WaitForSingleObject(e1, 100);
            CHECK(!w[0] && w[1] == WAIT_TIMEOUT, "ready before the first frame, then not again");
            CHECK(SUCCEEDED(hr) && !w[2] && w[3] == WAIT_TIMEOUT, "one presented frame (0x%08x) signals it once (%d, %d)", hr, w[2], w[3]);
            IDXGISwapChain4_Present(s4, 0, DXGI_PRESENT_TEST);
            CHECK(WaitForSingleObject(e1, 100) == WAIT_TIMEOUT, "DXGI_PRESENT_TEST is no frame");
            hr = IDXGISwapChain4_SetMaximumFrameLatency(s4, 3); w[4] = WaitForSingleObject(e1, 0); w[5] = WaitForSingleObject(e1, 0);
            CHECK(SUCCEEDED(hr) && !w[4] && !w[5] && WaitForSingleObject(e1, 0) == WAIT_TIMEOUT, "three frames allowed instead of one: two more at once");
            CHECK(IDXGISwapChain4_SetMaximumFrameLatency(s4, 0) == E_CALL && IDXGISwapChain4_SetMaximumFrameLatency(s4, 17) == E_CALL, "0 and 17 frames are refused");
            CloseHandle(e1);
        }
        hr = IDXGISwapChain4_ResizeBuffers(s4, 0, 48, 48, DXGI_FORMAT_UNKNOWN, d.Flags);
        CHECK(SUCCEEDED(hr), "ResizeBuffers with the flags of the chain: 0x%08x", hr);
        i = IDXGISwapChain4_Release(s4);
        CHECK(i == 1, "IDXGISwapChain4 let go of: %d reference left", i);
        i = IDXGISwapChain_Release(sc);
        CHECK(!i, "the chain is gone with its last reference (%d)", i);
        ID3D11DeviceContext_ClearState(g_ctx); ID3D11DeviceContext_Flush(g_ctx);
    }
    /* without the flag there is no object ("NULL if the swap chain was not created with ...") */
    {   IDXGISwapChain2 *s2 = NULL; d.Flags = 0; d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL; sc = NULL;
        IDXGIFactory6_CreateSwapChain(g_f6, (IUnknown *)g_dev, &d, &sc); if (sc) IDXGISwapChain_QueryInterface(sc, &IID_IDXGISwapChain2, (void **)&s2);
        CHECK(s2 && !IDXGISwapChain2_GetFrameLatencyWaitableObject(s2) && IDXGISwapChain2_SetMaximumFrameLatency(s2, 2) == E_CALL, "a chain without the flag has no waitable object and no latency of its own");
        if (s2) IDXGISwapChain2_Release(s2);
        if (sc) IDXGISwapChain_Release(sc);
        ID3D11DeviceContext_Flush(g_ctx); }
    /* gpui (Discord Phoenix, Zed), directx_renderer.rs create_swap_chain: scaling NONE, three buffers */
    {   DXGI_SWAP_CHAIN_DESC1 z = { SIDE, SIDE, DXGI_FORMAT_B8G8R8A8_UNORM, FALSE, { 1, 0 }, DXGI_USAGE_RENDER_TARGET_OUTPUT, 3, DXGI_SCALING_NONE, DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL, DXGI_ALPHA_MODE_IGNORE, 0 }; IDXGISwapChain1 *s1 = NULL;
        hr = IDXGIFactory6_CreateSwapChainForHwnd(g_f6, (IUnknown *)g_dev, h, &z, NULL, NULL, &s1);
        CHECK(SUCCEEDED(hr) && s1, "FLIP_SEQUENTIAL, not scaled, 3 buffers, as gpui: 0x%08x", hr);
        if (s1) { hr = IDXGISwapChain1_Present(s1, 1, 0); CHECK(SUCCEEDED(hr), "... Present(1): 0x%08x", hr); IDXGISwapChain1_Release(s1); }
        ID3D11DeviceContext_ClearState(g_ctx); ID3D11DeviceContext_Flush(g_ctx);
        z.BufferCount = 1; s1 = NULL; hr = IDXGIFactory6_CreateSwapChainForHwnd(g_f6, (IUnknown *)g_dev, h, &z, NULL, NULL, &s1);
        CHECK(hr == E_CALL && !s1, "the flip model with one buffer is refused, as documented (0x%08x)", hr);
        z.BufferCount = 2; z.Format = DXGI_FORMAT_B8G8R8A8_UNORM_SRGB; hr = IDXGIFactory6_CreateSwapChainForHwnd(g_f6, (IUnknown *)g_dev, h, &z, NULL, NULL, &s1);
        CHECK(hr == E_CALL && !s1, "... with an sRGB format too (0x%08x)", hr);
        z.Format = DXGI_FORMAT_B8G8R8A8_UNORM; z.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED; hr = IDXGIFactory6_CreateSwapChainForHwnd(g_f6, (IUnknown *)g_dev, h, &z, NULL, NULL, &s1);
        CHECK(g_old < 99 ? g_dxgi_minor >= 2 || hr == E_CALL : hr == E_CALL, "a window's chain with transparency is refused (0x%08x)", hr); if (s1) IDXGISwapChain1_Release(s1); }
    /* all in one call, with every new flag */
    {   ID3D11Device *x = NULL; ID3D11DeviceContext *c = NULL; IDXGISwapChain *s = NULL; UINT asked = d.Flags = g_dxgi_minor == 3 ? 0x800 : 0x840; d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        hr = make_both(NULL, g_type, NULL, D3D11_CREATE_DEVICE_BGRA_SUPPORT, NULL, 0, D3D11_SDK_VERSION, &d, &s, &x, NULL, &c);
        CHECK(SUCCEEDED(hr) && s && x, "D3D11CreateDeviceAndSwapChain, FLIP_DISCARD, flags 0x%x: 0x%08x", asked, hr);
        if (s) {
            ID3D11Device *y = NULL; IDXGISwapChain_GetDevice(s, &IID_ID3D11Device, (void **)&y);
            CHECK(y == x && SUCCEEDED(has(s, &IID_IDXGISwapChain4)), "its chain belongs to its device and has the newer interfaces"); if (y) ID3D11Device_Release(y);
            hr = IDXGISwapChain_Present(s, 0, DXGI_PRESENT_ALLOW_TEARING); CHECK(SUCCEEDED(hr), "Present with ALLOW_TEARING on it: 0x%08x", hr);
            hr = IDXGISwapChain_ResizeBuffers(s, 0, 0, 0, 0, asked); CHECK(SUCCEEDED(hr), "ResizeBuffers with the same flags: 0x%08x", hr);
            IDXGISwapChain_Release(s);
        }
        if (c) { ID3D11DeviceContext_ClearState(c); ID3D11DeviceContext_Flush(c); ID3D11DeviceContext_Release(c); }
        if (x) CHECK(!ID3D11Device_Release(x), "nothing of the device is left behind"); }
}

/* threads and handles of many waitable chains */
static void test_leaks(HWND h)
{
    DWORD a = 0, b = 0; UINT i; HRESULT hr = S_OK;
    for (i = 0; i < 24 && SUCCEEDED(hr); i++) {
        DXGI_SWAP_CHAIN_DESC d = { { SIDE, SIDE, { 0, 0 }, DXGI_FORMAT_B8G8R8A8_UNORM, 0, 0 }, { 1, 0 }, DXGI_USAGE_RENDER_TARGET_OUTPUT, 2, h, TRUE, DXGI_SWAP_EFFECT_FLIP_DISCARD, 0x40 };
        IDXGISwapChain *sc = NULL; IDXGISwapChain2 *s2 = NULL; HANDLE e = NULL;
        if (i == 4) { Sleep(200); GetProcessHandleCount(GetCurrentProcess(), &a); }
        hr = IDXGIFactory6_CreateSwapChain(g_f6, (IUnknown *)g_dev, &d, &sc); if (FAILED(hr)) break;
        IDXGISwapChain_QueryInterface(sc, &IID_IDXGISwapChain2, (void **)&s2); if (s2) { e = IDXGISwapChain2_GetFrameLatencyWaitableObject(s2); IDXGISwapChain2_Release(s2); }
        IDXGISwapChain_Present(sc, 1, 0); IDXGISwapChain_Present(sc, 0, 0); if (e) CloseHandle(e);
        IDXGISwapChain_Release(sc); ID3D11DeviceContext_ClearState(g_ctx); ID3D11DeviceContext_Flush(g_ctx);
    }
    if (hr == (HRESULT)0xC00000BB) return;
    Sleep(500); GetProcessHandleCount(GetCurrentProcess(), &b);
    /* (8.1 itself keeps a handle for each waitable chain until the program ends: measured without VistaExt) */
    CHECK(SUCCEEDED(hr) && b <= a + (g_dxgi_minor == 3 ? 24 : 3), "twenty waitable chains made and ended while frames are on their way: %d handles before, %d after", a, b);
}

/* ---- On a screen, with shaders: what the program draws is what is seen -------------------------- */
#define DONE(o) do { if (o) { IUnknown_Release((IUnknown *)(o)); (o) = NULL; } } while (0)
static void flush(void) { ID3D11DeviceContext_ClearState(g_ctx); ID3D11DeviceContext_Flush(g_ctx); }
static BOOL near_by(UINT a, UINT b, int by) { int i; for (i = 0; i < 24; i += 8) { int d = (int)(a >> i & 255) - (int)(b >> i & 255); if (d > by || d < -by) return FALSE; } return TRUE; }
static BOOL g_screen;                   /* the screen can be read (Wine: only in a virtual desktop) */
/* pixels of the window (32x32, not scaled) that are not g_want; waits for the window manager */
static int screen_differs(HWND h)
{
    static UINT px[SIDE * SIDE]; BITMAPINFO bi = { { sizeof(BITMAPINFOHEADER), SIDE, -SIDE, 1, 32, BI_RGB } }; int n = 0, x, y, tries;
    HDC s = GetDC(NULL), m = CreateCompatibleDC(s); void *bits; HBITMAP b = CreateDIBSection(s, &bi, DIB_RGB_COLORS, &bits, NULL, 0); HGDIOBJ was = SelectObject(m, b); POINT p = { 0, 0 };
    ClientToScreen(h, &p);
    for (tries = 0; tries < 25; tries++) {
        BitBlt(m, 0, 0, SIDE, SIDE, s, p.x, p.y, SRCCOPY); GdiFlush(); memcpy(px, bits, sizeof(px));
        for (n = y = 0; y < SIDE; y++) for (x = 0; x < SIDE; x++) n += !near_by(px[y * SIDE + x] & 0xffffff, g_want[y][x], 1);
        if (!n) break;
        Sleep(20);
    }
    SelectObject(m, was); DeleteObject(b); DeleteDC(m); ReleaseDC(NULL, s);
    return n;
}
static HWND small_window(void)
{
    static const RECT all = { 0, 0, SIDE, SIDE };
    HWND h = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"gfxtest", L"small", WS_POPUP | WS_VISIBLE, 300, 260, SIDE, SIDE, 0, 0, GetModuleHandleW(NULL), 0);
    HDC d = GetDC(h); RECT r = all; HBRUSH b = CreateSolidBrush(RGB(0x12, 0x34, 0x56)); MSG m;
    while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
    FillRect(d, &r, b); GdiFlush(); DeleteObject(b); ReleaseDC(h, d); want(all, 0x123456);
    g_screen = !screen_differs(h);
    return h;
}
static HRESULT small_chain(HWND h, UINT effect, UINT n, UINT flags, IDXGISwapChain **sc)
{
    DXGI_SWAP_CHAIN_DESC d = { { SIDE, SIDE, { 0, 0 }, DXGI_FORMAT_B8G8R8A8_UNORM, 0, 0 }, { 1, 0 }, DXGI_USAGE_RENDER_TARGET_OUTPUT, n, h, TRUE, effect, flags };
    *sc = NULL;
    return IDXGIFactory6_CreateSwapChain(g_f6, (IUnknown *)g_dev, &d, sc);
}

/* a picture of a texture of 2x2 pixels, a constant and the position, made by a vertex and a pixel shader of level 10 */
static const UINT g_tex[4] = { 0xff0000ff, 0xff00ff00, 0xff00ffff, 0xff808040 };       /* RGBA8: red, green, yellow, dark */
static void shader_want(int k)          /* k: 256ths */
{
    int x, y;
    for (y = 0; y < SIDE; y++) for (x = 0; x < SIDE; x++) {
        UINT t = g_tex[(y >= SIDE / 2) * 2 + (x >= SIDE / 2)];
        g_want[y][x] = ((t & 255) * k + 128) / 256 << 16 | ((t >> 8 & 255) * k + 128) / 256 << 8 | (UINT)((2 * x + 1) * 255 + SIDE) / (2 * SIDE);
    }
}
static int near_differ(void) { int n = 0, x, y; for (y = 0; y < SIDE; y++) for (x = 0; x < SIDE; x++) n += !near_by(g_seen[y][x], g_want[y][x], 1); return n; }
static ID3D11VertexShader *g_vs; static ID3D11PixelShader *g_ps; static ID3D11ShaderResourceView *g_srv; static ID3D11SamplerState *g_smp; static ID3D11Buffer *g_cb;
static BOOL shaders_ready(void)
{
    D3D11_TEXTURE2D_DESC td = { 2, 2, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, { 1, 0 }, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, 0 }; D3D11_SUBRESOURCE_DATA in = { g_tex, 8, 0 };
    D3D11_SAMPLER_DESC sd = { D3D11_FILTER_MIN_MAG_MIP_POINT, D3D11_TEXTURE_ADDRESS_CLAMP, D3D11_TEXTURE_ADDRESS_CLAMP, D3D11_TEXTURE_ADDRESS_CLAMP, 0, 1, D3D11_COMPARISON_NEVER };
    D3D11_BUFFER_DESC bd = { 16, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 }; ID3D11Texture2D *t = NULL; HRESULT a, b, c, e, f, g;
    a = ID3D11Device_CreateVertexShader(g_dev, sh_vs, sizeof(sh_vs), NULL, &g_vs); b = ID3D11Device_CreatePixelShader(g_dev, sh_ps, sizeof(sh_ps), NULL, &g_ps);
    c = ID3D11Device_CreateTexture2D(g_dev, &td, &in, &t); e = t ? ID3D11Device_CreateShaderResourceView(g_dev, (ID3D11Resource *)t, NULL, &g_srv) : c;
    f = ID3D11Device_CreateSamplerState(g_dev, &sd, &g_smp); g = ID3D11Device_CreateBuffer(g_dev, &bd, NULL, &g_cb); DONE(t);
    CHECK(g_vs && g_ps && g_srv && g_smp && g_cb, "shaders, texture, sampler, constants: 0x%08x 0x%08x 0x%08x 0x%08x 0x%08x 0x%08x", a, b, c, e, f, g);
    return g_vs && g_ps && g_srv && g_smp && g_cb;
}
static BOOL shade(IDXGISwapChain *sc, float k)
{
    ID3D11Resource *t = NULL; ID3D11RenderTargetView *v = NULL; D3D11_VIEWPORT vp = { 0, 0, SIDE, SIDE, 0, 1 }; float c[4] = { k, 0, 0, 0 };
    if (FAILED(IDXGISwapChain_GetBuffer(sc, 0, &IID_ID3D11Resource, (void **)&t))) return FALSE;
    ID3D11Device_CreateRenderTargetView(g_dev, t, NULL, &v); DONE(t);
    if (!v) return FALSE;
    ID3D11DeviceContext_UpdateSubresource(g_ctx, (ID3D11Resource *)g_cb, 0, NULL, c, 0, 0);
    ID3D11DeviceContext_OMSetRenderTargets(g_ctx, 1, &v, NULL); ID3D11DeviceContext_RSSetViewports(g_ctx, 1, &vp);
    ID3D11DeviceContext_IASetPrimitiveTopology(g_ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(g_ctx, g_vs, NULL, 0); ID3D11DeviceContext_PSSetShader(g_ctx, g_ps, NULL, 0);
    ID3D11DeviceContext_PSSetShaderResources(g_ctx, 0, 1, &g_srv); ID3D11DeviceContext_PSSetSamplers(g_ctx, 0, 1, &g_smp); ID3D11DeviceContext_PSSetConstantBuffers(g_ctx, 0, 1, &g_cb);
    ID3D11DeviceContext_Draw(g_ctx, 3, 0);
    ID3D11RenderTargetView_Release(v);
    return TRUE;
}
static void test_pictures(HWND h)
{
    static const struct { UINT effect, n; const char *name; } e[] = { { 0, 1, "DISCARD, 1 buffer" }, { 0, 2, "DISCARD, 2" }, { 1, 1, "SEQUENTIAL, 1" }, { 1, 3, "SEQUENTIAL, 3" },
        { 3, 2, "FLIP_SEQUENTIAL, 2" }, { 3, 3, "FLIP_SEQUENTIAL, 3" }, { 4, 2, "FLIP_DISCARD, 2" }, { 4, 3, "FLIP_DISCARD, 3" } };
    UINT i, f; IDXGISwapChain *sc; HRESULT hr;
    if (!shaders_ready()) return;
    DestroyWindow(small_window());
    if (!g_screen) out("  skip  the screen cannot be read here: only the back buffer is looked at\n");
    for (i = 0; i < sizeof(e) / sizeof(e[0]); i++) {
        UINT bad = 0, badscreen = 0, badturn = 0, count = 0, covered = 0; BOOL full = 9; DXGI_FRAME_STATISTICS st; IDXGISwapChain3 *s3 = NULL; IDXGIOutput *o = NULL; HRESULT hs, hf, ho;
        HWND w = small_window();        /* (a window that had a flip chain cannot be copied into afterwards: DXGI_SWAP_EFFECT) */
        hr = small_chain(w, e[i].effect, e[i].n, 0, &sc);
        if (FAILED(hr)) { CHECK(0, "%s: 0x%08x", e[i].name, hr); DestroyWindow(w); continue; }
        IDXGISwapChain_QueryInterface(sc, &IID_IDXGISwapChain3, (void **)&s3);
        for (f = 0; f < 6 && SUCCEEDED(hr); f++) {
            int k = 256 - (int)f * 32;
            shader_want(k);
            if (s3 && e[i].effect >= 3 && IDXGISwapChain3_GetCurrentBackBufferIndex(s3) != f % e[i].n) badturn++;
            if (!shade(sc, k / 256.0f) || !look(sc, 0) || near_differ()) bad++;
            hr = IDXGISwapChain_Present(sc, f & 1, 0); if (hr != S_OK) covered++;
            if (g_screen && screen_differs(w)) badscreen++;
        }
        CHECK(SUCCEEDED(hr) && !bad && !badscreen, "%s: six pictures drawn with shaders (0x%08x): %d wrong in the buffer, %d wrong on the screen", e[i].name, hr, bad, badscreen);
        if (e[i].effect >= 3) CHECK(s3 && (!badturn || covered), "    GetCurrentBackBufferIndex goes round the %d buffers (%d wrong)", e[i].n, badturn);
        hr = IDXGISwapChain_GetLastPresentCount(sc, &count);
        CHECK(SUCCEEDED(hr) && (count == 6 || count == 6 - covered), "    GetLastPresentCount 0x%08x: %d (%d while the window was covered)", hr, count, covered);
        hs = IDXGISwapChain_GetFrameStatistics(sc, &st); hf = IDXGISwapChain_GetFullscreenState(sc, &full, NULL); ho = IDXGISwapChain_GetContainingOutput(sc, &o);
        CHECK((SUCCEEDED(hs) || hs == (HRESULT)0x887A000B || hs == (HRESULT)0x887A0004) && SUCCEEDED(hf) && !full, "    statistics 0x%08x, full screen 0x%08x %d, output 0x%08x", hs, hf, full, ho); DONE(o);
        if (e[i].effect == 1 || e[i].effect == 3) { shader_want(256 - 5 * 32); CHECK(look(sc, e[i].n - 1) && !near_differ(), "    buffer %d keeps the last picture", e[i].n - 1); }
        flush();
        hr = IDXGISwapChain_ResizeBuffers(sc, 0, 0, 0, DXGI_FORMAT_UNKNOWN, 0); if (SUCCEEDED(hr)) { shader_want(256); shade(sc, 1); hr = IDXGISwapChain_Present(sc, 0, 0); }
        CHECK(SUCCEEDED(hr) && (!g_screen || !screen_differs(w)), "    after ResizeBuffers: 0x%08x, the next picture is seen", hr);
        DONE(s3); flush(); f = IDXGISwapChain_Release(sc); flush();
        CHECK(!f, "    gone with its last reference (%d)", f);
        DestroyWindow(w);
    }
    if (ID3D11Device_GetFeatureLevel(g_dev) >= D3D_FEATURE_LEVEL_11_0) {
        ID3D11ComputeShader *cs = NULL; ID3D11Buffer *b = NULL, *r = NULL; ID3D11UnorderedAccessView *u = NULL; D3D11_MAPPED_SUBRESOURCE m; UINT ok = 0;
        D3D11_BUFFER_DESC bd = { 64, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS, 0, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4 };
        ID3D11Device_CreateComputeShader(g_dev, sh_cs, sizeof(sh_cs), NULL, &cs); ID3D11Device_CreateBuffer(g_dev, &bd, NULL, &b);
        if (b) ID3D11Device_CreateUnorderedAccessView(g_dev, (ID3D11Resource *)b, NULL, &u);
        bd.Usage = D3D11_USAGE_STAGING; bd.BindFlags = 0; bd.CPUAccessFlags = D3D11_CPU_ACCESS_READ; ID3D11Device_CreateBuffer(g_dev, &bd, NULL, &r);
        if (cs && u && r) {
            ID3D11DeviceContext_CSSetShader(g_ctx, cs, NULL, 0); ID3D11DeviceContext_CSSetUnorderedAccessViews(g_ctx, 0, 1, &u, NULL); ID3D11DeviceContext_Dispatch(g_ctx, 2, 1, 1);
            ID3D11DeviceContext_CopyResource(g_ctx, (ID3D11Resource *)r, (ID3D11Resource *)b);
            if (SUCCEEDED(ID3D11DeviceContext_Map(g_ctx, (ID3D11Resource *)r, 0, D3D11_MAP_READ, 0, &m))) { for (i = 0; i < 16; i++) ok += ((UINT *)m.pData)[i] == i * i + 3; ID3D11DeviceContext_Unmap(g_ctx, (ID3D11Resource *)r, 0); }
        }
        CHECK(ok == 16, "a compute shader of level 11: %d of 16 numbers right", ok);
        flush(); DONE(u); DONE(r); DONE(b); DONE(cs);
    }
}

/* ANGLE, Chromium: Present1 with a dirty rectangle; only the rest of the last picture may stay */
static void test_screen_parts(HWND h, UINT effect, UINT n)
{
    static const RECT full = { 0, 0, SIDE, SIDE }, part[4] = { { 4, 4, 12, 12 }, { 8, 8, 20, 16 }, { 0, 30, 32, 32 }, { 10, 2, 11, 3 } };
    DXGI_SWAP_CHAIN_DESC1 d = { SIDE, SIDE, DXGI_FORMAT_B8G8R8A8_UNORM, FALSE, { 1, 0 }, DXGI_USAGE_RENDER_TARGET_OUTPUT | DXGI_USAGE_SHADER_INPUT, n, DXGI_SCALING_STRETCH, effect, DXGI_ALPHA_MODE_IGNORE, 0 };
    IDXGISwapChain1 *sc = NULL; DXGI_PRESENT_PARAMETERS pp = { 0 }; HRESULT hr; UINT i, bad = 0; HWND w = small_window();
    hr = IDXGIFactory6_CreateSwapChainForHwnd(g_f6, (IUnknown *)g_dev, w, &d, NULL, NULL, &sc);
    if (SUCCEEDED(hr)) {
        draw((IDXGISwapChain *)sc, full, 0x102030); want(full, 0x102030); hr = IDXGISwapChain1_Present1(sc, 0, 0, &pp); bad += screen_differs(w) != 0;
        for (i = 0; i < 4 && SUCCEEDED(hr); i++) {
            RECT r = part[i]; pp.DirtyRectsCount = 1; pp.pDirtyRects = &r;
            draw((IDXGISwapChain *)sc, r, 0x3f3f00 + 0x30 * i); want(r, 0x3f3f00 + 0x30 * i); hr = IDXGISwapChain1_Present1(sc, 0, 0, &pp); bad += screen_differs(w) != 0;
        }
    }
    /* the window is covered for two frames, then seen again */
    if (sc) {
        static const RECT p1 = { 2, 2, 9, 9 }, p2 = { 20, 3, 30, 11 }, p3 = { 5, 20, 25, 28 }; const RECT *q[3] = { &p1, &p2, &p3 }; HRESULT x[3]; HWND over = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"gfxtest", L"over", WS_POPUP | WS_VISIBLE, 290, 250, 60, 60, 0, 0, GetModuleHandleW(NULL), 0);
        for (i = 0; i < 3; i++) { RECT r = *q[i]; pp.DirtyRectsCount = 1; pp.pDirtyRects = &r; if (i == 2) { DestroyWindow(over); SetWindowPos(w, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE); Sleep(50); }
            draw((IDXGISwapChain *)sc, r, 0xc00000 + 0x40 * i); want(r, 0xc00000 + 0x40 * i); x[i] = IDXGISwapChain1_Present1(sc, 0, 0, &pp); }
        CHECK(SUCCEEDED(x[0]) && SUCCEEDED(x[1]) && SUCCEEDED(x[2]) && !screen_differs(w), "effect %d, %d buffers: ... covered for two frames (0x%08x 0x%08x), then seen again (0x%08x)", effect, n, x[0], x[1], x[2]);
        flush(); IDXGISwapChain1_Release(sc); flush();
    }
    CHECK(SUCCEEDED(hr) && !bad, "effect %d, %d buffers: Present1 with dirty rectangles, on the screen: 0x%08x, %d of 5 pictures wrong", effect, n, hr, bad);
    DestroyWindow(w);
}

/* ---- The adapters, and a PC without a graphics driver (g_nocard: looked at before VistaExt was there) -- */
static void test_adapters(HWND h)
{
    static const D3D_FEATURE_LEVEL lv[] = { D3D_FEATURE_LEVEL_12_1, D3D_FEATURE_LEVEL_12_0, D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0 };
    IDXGIFactory1 *f = NULL; IDXGIFactory4 *f4 = NULL; IDXGIFactory *f0 = NULL; IDXGIAdapter1 *a = NULL, *b = NULL; IDXGIAdapter *c = NULL; ID3D11Device *x = NULL, *y = NULL; IDXGIDevice *dd = NULL; HRESULT hr, h2;
    DXGI_ADAPTER_DESC1 d = { 0 }, e = { 0 }; DXGI_ADAPTER_DESC g = { 0 }; D3D_FEATURE_LEVEL got = 0; UINT n = 0; LARGE_INTEGER v; ULONG left;
    HRESULT (WINAPI *mk1)(REFIID, void **) = (void *)GetProcAddress(g_dxvx, "CreateDXGIFactory1");
    out("  (%s)\n", g_nocard ? "Windows itself lists no adapter" : "Windows itself lists an adapter");
    hr = mk1(&IID_IDXGIFactory1, (void **)&f);
    CHECK(SUCCEEDED(hr) && f, "CreateDXGIFactory1: 0x%08x", hr); if (!f) return;
    hr = IDXGIFactory1_EnumAdapters1(f, 0, &a); h2 = IDXGIFactory1_EnumAdapters(f, 0, &c);
    CHECK(SUCCEEDED(hr) && SUCCEEDED(h2) && a && c, "OBS: there is an adapter 0: EnumAdapters1 0x%08x, EnumAdapters 0x%08x", hr, h2);
    DONE(c);
    if (a) {
        IDXGIAdapter1_GetDesc1(a, &d); IDXGIAdapter1_GetDesc(a, &g);
        out("        \"%ls\" %x:%x, %u MB own, LUID %x:%x, flags %x\n", d.Description, d.VendorId, d.DeviceId, (UINT)(d.DedicatedVideoMemory >> 20), d.AdapterLuid.HighPart, d.AdapterLuid.LowPart, d.Flags);
        g_vendor = d.VendorId;
        CHECK(d.Description[0] && (!g_nocard || (d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)), "it has a name and, without a driver, says it is software");
        IDXGIFactory1_EnumAdapters1(f, 0, &b); if (b) IDXGIAdapter1_GetDesc1(b, &e);
        CHECK(b && !memcmp(&d, &e, sizeof(d)) && !memcmp(&d.AdapterLuid, &g.AdapterLuid, 8) && (d.AdapterLuid.LowPart || d.AdapterLuid.HighPart), "asked again it is the same adapter, LUID too");
        DONE(b);
        while (SUCCEEDED(IDXGIFactory1_EnumAdapters1(f, n, &b))) { DONE(b); n++; }
        CHECK(n && (!g_nocard || n == 1), "the list ends (%d)", n);
        hr = IDXGIAdapter1_GetParent(a, &IID_IDXGIFactory, (void **)&f0); CHECK(SUCCEEDED(hr) && id(f0) == id(f), "its parent is the factory that lists it (0x%08x)", hr); DONE(f0);
        IDXGIFactory1_QueryInterface(f, &IID_IDXGIFactory4, (void **)&f4);
        if (f4) { hr = IDXGIFactory4_EnumAdapterByLuid(f4, d.AdapterLuid, &IID_IDXGIAdapter1, (void **)&b); CHECK(SUCCEEDED(hr) && b, "EnumAdapterByLuid: 0x%08x", hr); DONE(b); hr = IDXGIFactory4_EnumWarpAdapter(f4, &IID_IDXGIAdapter1, (void **)&b);
            memset(&e, 0, sizeof(e)); if (b) IDXGIAdapter1_GetDesc1(b, &e); CHECK(SUCCEEDED(hr) && b && (e.Flags & DXGI_ADAPTER_FLAG_SOFTWARE), "EnumWarpAdapter: 0x%08x \"%ls\" flags %x", hr, e.Description, e.Flags); }
        if (b) { hr = make_dev((IDXGIAdapter *)b, D3D_DRIVER_TYPE_UNKNOWN, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &x, &got, NULL); CHECK(SUCCEEDED(hr) && x, "    a device on it: 0x%08x, level %x", hr, got); DONE(x); DONE(b); }
        DONE(f4);
        hr = IDXGIAdapter1_CheckInterfaceSupport(a, &IID_ID3D10Device, &v); CHECK(SUCCEEDED(hr), "CheckInterfaceSupport(ID3D10Device): 0x%08x", hr);
        hr = make_dev((IDXGIAdapter *)a, D3D_DRIVER_TYPE_UNKNOWN, NULL, D3D11_CREATE_DEVICE_BGRA_SUPPORT, lv, 6, D3D11_SDK_VERSION, &x, &got, NULL);
        CHECK(SUCCEEDED(hr) && x, "OBS, Qt, Unreal: a device on adapter 0: 0x%08x, level %x", hr, got);
    }
    hr = g_wine ? E_FAIL : make_dev(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, D3D11_CREATE_DEVICE_BGRA_SUPPORT, lv, 6, D3D11_SDK_VERSION, &y, &got, NULL);
    if (!g_wine) CHECK(SUCCEEDED(hr) && y, "D3D_DRIVER_TYPE_HARDWARE: 0x%08x, level %x", hr, got);
    if (y) {
        DXGI_ADAPTER_DESC z; ID3D11Device_QueryInterface(y, &IID_IDXGIDevice, (void **)&dd); IDXGIDevice_GetAdapter(dd, &c); IDXGIAdapter_GetDesc(c, &z);
        CHECK(!memcmp(&z.AdapterLuid, &d.AdapterLuid, 8), "    its adapter is the one in the list (LUID %x:%x)", z.AdapterLuid.HighPart, z.AdapterLuid.LowPart); DONE(c); DONE(dd);
    }
    {   /* chains by the program's own factory, for a device that came from it and for one that did not (Windows 10 takes both) */
        ID3D11Device *q[2] = { x, y }; UINT i; HWND w = small_window();
        for (i = 0; i < 2; i++) {
            DXGI_SWAP_CHAIN_DESC s = { { SIDE, SIDE, { 0, 0 }, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 0 }, { 1, 0 }, DXGI_USAGE_RENDER_TARGET_OUTPUT, 2, w, TRUE, DXGI_SWAP_EFFECT_DISCARD, 0 }; IDXGISwapChain *sc = NULL; ID3D11Device *back = NULL; ID3D11DeviceContext *cx = NULL;
            if (!q[i]) continue;
            hr = IDXGIFactory1_CreateSwapChain(f, (IUnknown *)q[i], &s, &sc); h2 = sc ? IDXGISwapChain_Present(sc, 0, 0) : E_FAIL; if (sc) IDXGISwapChain_GetDevice(sc, &IID_ID3D11Device, (void **)&back);
            CHECK(SUCCEEDED(hr) && SUCCEEDED(h2) && back == q[i], "a swap chain by the program's factory, %s: 0x%08x, Present 0x%08x", i ? "of a device made without it" : "of a device on its adapter", hr, h2);
            hr = IDXGIFactory1_MakeWindowAssociation(f, w, DXGI_MWA_NO_ALT_ENTER); CHECK(SUCCEEDED(hr), "    MakeWindowAssociation: 0x%08x", hr);
            DONE(back); DONE(sc); ID3D11Device_GetImmediateContext(q[i], &cx); ID3D11DeviceContext_ClearState(cx); ID3D11DeviceContext_Flush(cx); DONE(cx);
        }
        DestroyWindow(w);
    }
    if (x) { left = ID3D11Device_Release(x); CHECK(!left, "the devices end with their last reference (%d)", left); }
    if (y) { left = ID3D11Device_Release(y); CHECK(!left, "    ... (%d)", left); }
    if (a) IDXGIAdapter1_Release(a);
    left = IDXGIFactory1_Release(f); CHECK(!left, "    and the factory (%d)", left);
}

/* ---- What a program asks before it uses something: the answers are Windows' own ---- */
static void test_features(void)
{
    UINT i, b, bad = 0, n = 0; BYTE x[256], y[256]; ID3D11Device *own = NULL; D3D_FEATURE_LEVEL l = ID3D11Device_GetFeatureLevel(g_dev);
    ((PFN_D3D11_CREATE_DEVICE)(void *)GetProcAddress(g_d11, "D3D11CreateDevice"))(NULL, g_nocard || g_wine ? D3D_DRIVER_TYPE_WARP : D3D_DRIVER_TYPE_HARDWARE, NULL, D3D11_CREATE_DEVICE_BGRA_SUPPORT, &l, 1, D3D11_SDK_VERSION, &own, NULL, NULL);
    if (!own) return;
    for (i = 0; i < 24; i++) for (b = 4; b <= 96; b += 4) {
        HRESULT p, q; memset(x, 0, sizeof(x)); memset(y, 0, sizeof(y));
        if (i == 2 || i == 3) *(UINT *)x = *(UINT *)y = DXGI_FORMAT_B8G8R8A8_UNORM;
        p = ID3D11Device_CheckFeatureSupport(g_dev, i, x, b); q = ID3D11Device_CheckFeatureSupport(own, i, y, b);
        if (p != q || (SUCCEEDED(p) && memcmp(x, y, b))) { bad++; out("        feature %d, %d bytes: 0x%08x, Windows itself 0x%08x\n", i, b, p, q); }
        n += SUCCEEDED(p);
    }
    CHECK(!bad, "CheckFeatureSupport: %d questions answered, all as Windows' own device does", n);
    DONE(own);
}

/* ---- Full screen, pace, cost, leaks ---- */
static void test_fullscreen(HWND h)
{
    IDXGISwapChain *sc; BOOL on = 9, off = 9; HRESULT a, b, c, e, p, q; HWND w = CreateWindowW(L"gfxtest", L"full", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 40, 40, 400, 300, 0, 0, GetModuleHandleW(NULL), 0);
    if (FAILED(a = small_chain(w, DXGI_SWAP_EFFECT_FLIP_DISCARD, 2, DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH, &sc))) { CHECK(0, "chain for full screen: 0x%08x", a); return; }
    SetForegroundWindow(w);
    a = IDXGISwapChain_SetFullscreenState(sc, TRUE, NULL); b = IDXGISwapChain_GetFullscreenState(sc, &on, NULL);
    c = IDXGISwapChain_ResizeBuffers(sc, 0, 0, 0, DXGI_FORMAT_UNKNOWN, DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH); p = IDXGISwapChain_Present(sc, 1, 0);
    e = IDXGISwapChain_SetFullscreenState(sc, FALSE, NULL); IDXGISwapChain_GetFullscreenState(sc, &off, NULL);
    q = IDXGISwapChain_ResizeBuffers(sc, 0, 0, 0, DXGI_FORMAT_UNKNOWN, DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH);
    CHECK((SUCCEEDED(a) ? on == TRUE : (a == (HRESULT)0x887A0004 || a == (HRESULT)0x887A0022) && !on) && SUCCEEDED(b) && SUCCEEDED(c) && SUCCEEDED(p) && SUCCEEDED(e) && !off && SUCCEEDED(q),
          "full screen and back: 0x%08x (%d), ResizeBuffers 0x%08x, Present 0x%08x, back 0x%08x (%d), ResizeBuffers 0x%08x", a, on, c, p, e, off, q);
    flush(); IDXGISwapChain_Release(sc); flush(); DestroyWindow(w);
}
static UINT qpc_us(void) { static LARGE_INTEGER c0; LARGE_INTEGER f, c; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&c); if (!c0.QuadPart) c0 = c; return (UINT)(double)((double)(c.QuadPart - c0.QuadPart) * 1e6 / (double)f.QuadPart); }
static void test_pace(HWND h)
{
    static const UINT fx[] = { 0, 1, 4 }; UINT i, k; IDXGISwapChain *sc;
    for (i = 0; i < 3; i++) {
        HWND w = small_window(); UINT t0, t1, t2; HRESULT hr = small_chain(w, fx[i], 2, 0, &sc);
        if (FAILED(hr)) { CHECK(0, "effect %d: 0x%08x", fx[i], hr); DestroyWindow(w); continue; }
        for (k = 0; k < 20; k++) IDXGISwapChain_Present(sc, 0, 0);
        t0 = qpc_us(); for (k = 0; k < 500; k++) IDXGISwapChain_Present(sc, 0, 0);
        t1 = qpc_us(); for (k = 0; k < 30; k++) IDXGISwapChain_Present(sc, 1, 0);
        t2 = qpc_us();
        out("        effect %d: Present(0) %d us a frame, Present(1) %d us\n", fx[i], (int)((t1 - t0) / 500), (int)((t2 - t1) / 30));
        /* (Windows 10's own flip model paces Present(0) too) */
        CHECK(!g_nocard || (t2 - t1 > 30 * 10000 && t2 - t1 < 30 * 25000), "effect %d: Present with SyncInterval 1 keeps the pace of a screen: %d ms for 30 frames", fx[i], (int)((t2 - t1) / 1000));
        flush(); IDXGISwapChain_Release(sc); flush(); DestroyWindow(w);
    }
}
typedef struct { DWORD cb, faults; SIZE_T peak, ws, a, b, c, d, page, peakpage; } mem_counters;
static UINT private_kb(void)
{
    static BOOL (WINAPI *f)(HANDLE, mem_counters *, DWORD); mem_counters m = { sizeof(m) };
    if (!f) f = (void *)GetProcAddress(LoadLibraryW(L"psapi.dll"), "GetProcessMemoryInfo");
    return f && f(GetCurrentProcess(), &m, sizeof(m)) ? (UINT)(m.page / 1024) : 0;
}
static void test_thousand(void)
{
    UINT i, m0 = 0, m1; DWORD h0 = 0, h1, t; HRESULT hr = S_OK; HWND w = small_window();
    for (i = 0; i < 1100 && SUCCEEDED(hr); i++) {
        IDXGISwapChain *sc; IDXGISwapChain4 *s4 = NULL; IDXGIFactory6 *f6 = NULL; IDXGIAdapter1 *a = NULL;
        if (i == 100) { flush(); m0 = private_kb(); GetProcessHandleCount(GetCurrentProcess(), &h0); t = GetTickCount(); }
        if (FAILED(hr = small_chain(w, DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL, 2, 0, &sc))) break;
        if (FAILED(hr = IDXGISwapChain_QueryInterface(sc, &IID_IDXGISwapChain4, (void **)&s4))) break;
        if (FAILED(hr = make_fac(0, &IID_IDXGIFactory6, (void **)&f6))) break;
        if (i % 10 == 0) { IDXGIFactory6_EnumAdapterByGpuPreference(f6, 0, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, &IID_IDXGIAdapter1, (void **)&a); DONE(a); IDXGISwapChain_Present(sc, 0, 0); }
        DONE(f6); IDXGISwapChain4_Release(s4); IDXGISwapChain_Release(sc); flush();
    }
    m1 = private_kb(); GetProcessHandleCount(GetCurrentProcess(), &h1);
    CHECK(SUCCEEDED(hr) && m1 < m0 + 3000 && h1 <= h0 + 30, "a thousand swap chains and factories (0x%08x at %d, %d ms): %d KB before, %d after; handles %d, %d", hr, i, GetTickCount() - t, m0, m1, h0, h1);
    DestroyWindow(w);
}

/* ---- gpui (Discord's Phoenix, Zed), Qt's see-through windows: a chain for DirectComposition ---- */
static void test_composition(void)
{
    static const RECT full = { 0, 0, SIDE, SIDE };
    DXGI_SWAP_CHAIN_DESC1 d = { SIDE, SIDE, DXGI_FORMAT_B8G8R8A8_UNORM, FALSE, { 1, 0 }, DXGI_USAGE_RENDER_TARGET_OUTPUT, 2, DXGI_SCALING_STRETCH, DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL, DXGI_ALPHA_MODE_PREMULTIPLIED, 0x40 };
    IDXGISwapChain1 *sc = NULL; IDXGISwapChain2 *s2 = NULL; IDXGISwapChain4 *s4 = NULL; VxCompChain *vc = NULL; HRESULT hr; UINT lat = 0; HANDLE e = NULL; HWND w; DXGI_SWAP_CHAIN_DESC1 z = { 0 }; ID3D11Device *back = NULL;
    hr = IDXGIFactory6_CreateSwapChainForComposition(g_f6, (IUnknown *)g_dev, &d, NULL, &sc);
    if (hr == (HRESULT)0xC00000BB) { out("  skip  8.1's own waitable object needs a window manager Wine has not\n"); return; }
    CHECK(SUCCEEDED(hr) && sc, "CreateSwapChainForComposition, waitable, as gpui: 0x%08x", hr); if (!sc) return;
    hr = IDXGISwapChain1_QueryInterface(sc, &IID_IDXGISwapChain2, (void **)&s2); IDXGISwapChain1_QueryInterface(sc, &IID_IDXGISwapChain4, (void **)&s4);
    CHECK(SUCCEEDED(hr) && s2 && s4 && id(s2) == id(sc) && id(s4) == id(sc), "    IDXGISwapChain2 and 4 of it: 0x%08x, the same object", hr); if (!s2) return;
    hr = IDXGISwapChain2_SetMaximumFrameLatency(s2, 1); IDXGISwapChain2_GetMaximumFrameLatency(s2, &lat); e = IDXGISwapChain2_GetFrameLatencyWaitableObject(s2);
    CHECK(SUCCEEDED(hr) && lat == 1 && e && !WaitForSingleObject(e, 0), "    one frame at a time, a waitable object, ready (0x%08x)", hr);
    IDXGISwapChain1_GetDevice(sc, &IID_ID3D11Device, (void **)&back); CHECK(back == g_dev, "    its device is the device"); DONE(back);
    IDXGISwapChain1_GetDesc1(sc, &z); CHECK((z.Flags & 0x40) && z.AlphaMode == DXGI_ALPHA_MODE_PREMULTIPLIED && z.SwapEffect == 3, "    its description is the program's (flags %x)", z.Flags);
    draw((IDXGISwapChain *)sc, full, 0x204060); hr = IDXGISwapChain1_Present(sc, 1, 0);
    CHECK(SUCCEEDED(hr) && !WaitForSingleObject(e, 2000), "    Present 0x%08x, and the object is signalled", hr);
    IDXGISwapChain1_QueryInterface(sc, &IID_VxCompChain, (void **)&vc);
    if (vc) {
        POINT at = { 0, 0 }; w = small_window(); hr = vc->lpVtbl->Bind(vc, w, at, NULL); want(full, 0x204060);
        CHECK(SUCCEEDED(hr) && (!g_screen || !screen_differs(w)), "    shown in a window (Bind 0x%08x): the picture presented before is seen", hr);
        draw((IDXGISwapChain *)sc, full, 0x806020); want(full, 0x806020); hr = IDXGISwapChain1_Present(sc, 0, 0); CHECK(SUCCEEDED(hr) && (!g_screen || !screen_differs(w)), "    the next one too (0x%08x)", hr);
        vc->lpVtbl->Bind(vc, NULL, at, NULL); DONE(vc); DestroyWindow(w);
    } else out("        (Windows' own)\n");
    flush();
    hr = IDXGISwapChain1_ResizeBuffers(sc, 2, 64, 48, DXGI_FORMAT_B8G8R8A8_UNORM, 0x40); CHECK(SUCCEEDED(hr), "    ResizeBuffers with its flags, as gpui: 0x%08x", hr);
    CloseHandle(e); DONE(s4); DONE(s2); flush(); lat = IDXGISwapChain1_Release(sc); CHECK(!lat, "    gone with its last reference (%d)", lat);
}

static BOOL word(const char *w)          /* on the command line */
{
    const char *c = GetCommandLineA();
    for (; *c; c++) { int i = 0; while (w[i] && c[i] == w[i]) i++; if (!w[i]) return TRUE; }
    return FALSE;
}
int mainCRTStartup(void)
{
    HWND h; UINT i; DWORD t = GetTickCount(); BOOL installed = word("installed"); OSVERSIONINFOEXW v = { sizeof(v) };
    LONG (WINAPI *ver)(OSVERSIONINFOEXW *) = (void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
    static const char *const old[] = { "old10", "old11", "old12", "old13" };
    g_native = word("native"); g_wine = GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version") != NULL;
    ver(&v); g_win8 = v.dwMajorVersion > 6 || (v.dwMajorVersion == 6 && v.dwMinorVersion >= 2);
    g_d11 = LoadLibraryW(L"d3d11.dll"); g_dxgi = LoadLibraryW(L"dxgi.dll");
    if (g_wine) { nat_all(g_dxgi, g_d11); g_type = D3D_DRIVER_TYPE_WARP; }    /* (Wine's kernel side has no graphics card for Microsoft's DLLs) */
    for (i = 0; i < 4; i++) if (word(old[i])) make_old(g_dxgi_minor = i);
    {   IDXGIFactory *f = NULL; IDXGIAdapter *a = NULL; HRESULT (WINAPI *f1)(REFIID, void **) = (void *)GetProcAddress(g_dxgi, "CreateDXGIFactory1");
        if (f1 && SUCCEEDED(f1(&IID_IDXGIFactory, (void **)&f))) { g_nocard = IDXGIFactory_EnumAdapters(f, 0, &a) == (HRESULT)0x887A0002; if (a) IDXGIAdapter_Release(a); IDXGIFactory_Release(f); } }
    /* (installed: GetProcAddress already gave VistaExt's, which list the software adapter) */
    if (installed && !g_win8) g_nocard = TRUE;
    if (g_native || installed) { g_dxvx = g_dxgi; g_d11vx = g_d11; }
    else { g_dxvx = LoadLibraryW(L"dxvx.dll"); g_d11vx = LoadLibraryW(L"d11vx.dll"); }
    make_dev = (void *)GetProcAddress(g_d11vx, "D3D11CreateDevice"); make_both = (void *)GetProcAddress(g_d11vx, "D3D11CreateDeviceAndSwapChain"); make_fac = (void *)GetProcAddress(g_dxvx, "CreateDXGIFactory2");
    if (!make_dev || !make_fac) { out("FAIL: no %s (%p %p)\n", g_native ? "CreateDXGIFactory2" : "companions", g_dxvx, g_d11vx); if (!g_native || !make_dev) ExitProcess(99); }
    if (g_old == 99) {      /* which DXGI is it? */
        static const GUID *const f[] = { &IID_IDXGIFactory1, &IID_IDXGIFactory2, &IID_IDXGIFactory3, &IID_IDXGIFactory4, &IID_IDXGIFactory5, &IID_IDXGIFactory6 };
        HRESULT (WINAPI *f1)(REFIID, void **) = (void *)GetProcAddress(g_dxgi, "CreateDXGIFactory1"); IUnknown *u;
        if (installed) g_dxgi_minor = v.dwMajorVersion > 6 ? 6 : v.dwMinorVersion >= 3 ? 3 : v.dwMinorVersion == 2 ? 2 : GetProcAddress(LoadLibraryW(L"d3d11.dll"), "D3D11CreateDevice") && word("pu") ? 2 : 1;
        else for (i = 0; i < 6; i++) if (f1 && SUCCEEDED(f1(f[i], (void **)&u))) { g_dxgi_minor = i + 1; IUnknown_Release(u); }
    }
    out("Windows %d.%d.%d, DXGI 1.%d%s\n", v.dwMajorVersion, v.dwMinorVersion, v.dwBuildNumber, g_dxgi_minor, g_native ? ", without VistaExt" : installed ? ", VistaExt installed" : "");
    test_device();
    if (g_dev && g_ctx) {
        g_pixels = g_type != D3D_DRIVER_TYPE_NULL;
        h = window();
        if (make_fac) test_factory();
        if (g_f6) {
            test_chain(h);
            if (g_pixels && g_dxgi_minor < 3) { test_parts(h, 2); test_parts(h, 3); }
            test_leaks(h);
        }
        if (g_pixels) { if (!g_wine) test_adapters(h); test_features(); }
        if (g_pixels && g_f6) {
            test_pictures(h);
            if (g_screen && g_vendor == 0x80ee) out("  skip  VirtualBox's driver shows no dirty rectangles of a chain that copies (the same without VistaExt)\n");
            else if (g_screen) { test_screen_parts(h, 1, 1); test_screen_parts(h, 1, 2); }
            if (g_screen) { test_screen_parts(h, 3, 2); test_screen_parts(h, 3, 3); }
            test_composition(); if (!g_wine) { test_fullscreen(h); test_pace(h); test_thousand(); }
        }
    }
    out("%d passed, %d failed (%d ms)\n", g_ok, g_fail, GetTickCount() - t);
    ExitProcess(g_fail);
}
