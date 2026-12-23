/* DirectComposition as gpui (Discord Phoenix, Zed) and Qt 6 use it: a swap chain
 * made with CreateSwapChainForComposition, shown in a window by a tree of one
 * visual (src/dcomp/tree.c, src/dxvx/compchain.c). The picture is read back from
 * the screen: a tree that takes every call and draws nothing fails here.
 *
 *   dcomptest             dxgi.dll, d3d11.dll and dcomp.dll as a program finds
 *                         them: VistaExt's in a program it runs, Windows' own
 *                         on 8 and later without it (what to compare with)
 *   dcomptest /private    VistaExt's by their own names, from this folder (Wine)
 * Exit code: the number of failed checks. */
#define COBJMACROS
#include "../../src/common/vx.h"
#include "../../src/common/console.h"
#include "../../src/common/ntinternals.h"
#include <objbase.h>
#include <d3d11.h>
#include <dxgi1_3.h>
#include <dcomp.h>

static const GUID iid_dxgidev  = { 0x54ec77fa, 0x1377, 0x44e6, { 0x8c, 0x32, 0x88, 0xfd, 0x5f, 0x44, 0xc8, 0x4c } };
static const GUID iid_factory2 = { 0x50c83a1c, 0xe072, 0x4c48, { 0x87, 0xb0, 0x36, 0x30, 0xfa, 0x36, 0xa6, 0xd0 } };
static const GUID iid_chain2   = { 0xa8be2ac4, 0x199f, 0x4946, { 0xb3, 0x31, 0x79, 0x59, 0x9f, 0xb9, 0x8d, 0xe7 } };
static const GUID iid_tex2d    = { 0x6f15aaf2, 0xd208, 0x4e89, { 0x9a, 0xb4, 0x48, 0x95, 0x35, 0xd3, 0x4f, 0x9c } };
static const GUID iid_dcdev    = { 0xc37ea93a, 0xe7aa, 0x450d, { 0xb1, 0x6f, 0x97, 0x46, 0xcb, 0x04, 0x07, 0xf3 } };
static const GUID iid_dcdesk   = { 0x5f4633fe, 0x1e08, 0x4cb8, { 0x8c, 0x75, 0xce, 0x24, 0x33, 0x3f, 0x56, 0x02 } };
static const GUID iid_dcdev3   = { 0x0987cb06, 0xf916, 0x48bf, { 0x8d, 0x35, 0xce, 0x76, 0x41, 0x78, 0x1b, 0xd9 } };

#define UNSUPPORTED  ((HRESULT)0x887A0004L)
#define INVALID_CALL ((HRESULT)0x887A0001L)
#define COMPOSED     ((HRESULT)0x88980800L)       /* DCOMPOSITION_ERROR_WINDOW_ALREADY_COMPOSED */

typedef HRESULT (WINAPI *dc_fn)(IUnknown *, REFIID, void **);
static int g_ok, g_bad;
static ID3D11Device *g_dev;
static ID3D11DeviceContext *g_ctx;
static IDXGIFactory2 *g_fac;

static void check(BOOL ok, const WCHAR *what, HRESULT hr)
{
    if (ok) g_ok++; else g_bad++;
    con_print(L"  %s  %s (0x%08x)\r\n", ok ? L"ok   " : L"FAIL ", what, (UINT)hr);
}

static void pump(DWORD ms)
{
    DWORD t0 = GetTickCount();
    MSG m;
    do {
        while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
        Sleep(5);
    } while (GetTickCount() - t0 < ms);
}

/* ---- what is on the screen ------------------------------------------------- */
static COLORREF at_screen(HWND w, int x, int y)
{
    POINT p = { x, y };
    HDC dc = GetDC(NULL);
    COLORREF c;
    ClientToScreen(w, &p);
    c = GetPixel(dc, p.x, p.y);
    ReleaseDC(NULL, dc);
    return c;
}

static BOOL near_to(COLORREF a, COLORREF b)
{
    int i, d;
    if (a == CLR_INVALID) return FALSE;
    for (i = 0; i < 24; i += 8) { d = (int)((a >> i) & 255) - (int)((b >> i) & 255); if (d < -12 || d > 12) return FALSE; }
    return TRUE;
}

/* the point (x, y) of the window's client area gets this colour within 2 s
 * (or, "not": keeps another one for half a second) */
/* Wine's own Direct3D often loses the first picture of a new swap chain (its X window
 * is not shown yet): there it is presented again. With Microsoft's DLLs it is there. */
static void first_picture(HWND w, int x, int y, COLORREF want, IDXGISwapChain1 *sc)
{
    if (!GetModuleHandleW(L"wined3d.dll")) return;
    pump(300);
    if (!near_to(at_screen(w, x, y), want)) { con_print(L"  info   Wine lost the first picture: presented again\r\n"); IDXGISwapChain1_Present(sc, 0, 0); }
}
static void see(HWND w, int x, int y, COLORREF want, BOOL not, const WCHAR *what)
{
    COLORREF c = 0;
    int i;
    if (not) { pump(500); c = at_screen(w, x, y); check(!near_to(c, want), what, (HRESULT)c); return; }
    for (i = 0; i < 40; i++) {
        c = at_screen(w, x, y);
        if (near_to(c, want)) break;
        pump(50);
    }
    check(near_to(c, want), what, (HRESULT)c);
}

/* ---- drawing ----------------------------------------------------------------- */
/* a whole back buffer in one colour, and optionally its left <half> pixels in another */
static HRESULT paint(IDXGISwapChain1 *sc, float r, float g, float b, float a)
{
    ID3D11Texture2D *t = NULL;
    ID3D11RenderTargetView *v = NULL;
    float c[4] = { r, g, b, a };
    HRESULT hr = IDXGISwapChain1_GetBuffer(sc, 0, &iid_tex2d, (void **)&t);
    if (FAILED(hr)) return hr;
    hr = ID3D11Device_CreateRenderTargetView(g_dev, (ID3D11Resource *)t, NULL, &v);
    if (SUCCEEDED(hr)) {
        ID3D11DeviceContext_OMSetRenderTargets(g_ctx, 1, &v, NULL);
        ID3D11DeviceContext_ClearRenderTargetView(g_ctx, v, c);
        ID3D11DeviceContext_OMSetRenderTargets(g_ctx, 0, NULL, NULL);
        ID3D11RenderTargetView_Release(v);
    }
    ID3D11Texture2D_Release(t);
    return hr;
}

static HRESULT show(IDXGISwapChain1 *sc, float r, float g, float b, float a)
{
    HRESULT hr = paint(sc, r, g, b, a);
    return SUCCEEDED(hr) ? IDXGISwapChain1_Present(sc, 0, 0) : hr;
}

/* Discord Phoenix's description (0x1519efe00 of its Discord.exe 2.0.101989) */
static void phoenix_desc(DXGI_SWAP_CHAIN_DESC1 *d, UINT w, UINT h)
{
    vx_memset(d, 0, sizeof(*d));
    d->Width = w; d->Height = h;
    d->Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    d->SampleDesc.Count = 1;
    d->BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    d->BufferCount = 2;
    d->Scaling = DXGI_SCALING_STRETCH;
    d->SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    d->AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
    d->Flags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
}

static IDXGISwapChain1 *chain(UINT w, UINT h)
{
    DXGI_SWAP_CHAIN_DESC1 d;
    IDXGISwapChain1 *sc = NULL;
    phoenix_desc(&d, w, h);
    if (FAILED(IDXGIFactory2_CreateSwapChainForComposition(g_fac, (IUnknown *)g_dev, &d, NULL, &sc))) {
        d.Flags = 0;                       /* (Windows 8.0 has no waitable chains) */
        IDXGIFactory2_CreateSwapChainForComposition(g_fac, (IUnknown *)g_dev, &d, NULL, &sc);
    }
    return sc;
}

static LRESULT CALLBACK wndproc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_ERASEBKGND) {              /* where nothing draws: yellow, or the window's own colour */
        RECT r;
        COLORREF own = (COLORREF)GetWindowLongPtrW(w, GWLP_USERDATA);
        HBRUSH b = CreateSolidBrush(own ? own : RGB(255, 255, 0));
        GetClientRect(w, &r);
        FillRect((HDC)wp, &r, b);
        DeleteObject(b);
        return 1;
    }
    return DefWindowProcW(w, m, wp, lp);
}

static HWND window_ex(DWORD ex, int x, int y, int w, int h)
{
    HWND wnd = CreateWindowExW(ex | WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"dcomptest", L"dcomptest", WS_POPUP, x, y, w, h, NULL, NULL, GetModuleHandleW(NULL), NULL);
    ShowWindow(wnd, SW_SHOWNOACTIVATE);
    UpdateWindow(wnd);
    pump(100);
    return wnd;
}
static HWND window(int x, int y, int w, int h) { return window_ex(0, x, y, w, h); }

typedef struct { IDXGISwapChain1 *sc; HANDLE go; HRESULT hr; } other;
static DWORD WINAPI other_thread(void *p)
{
    other *o = p;
    int i;
    for (i = 0; i < 20 && SUCCEEDED(o->hr); i++) { o->hr = show(o->sc, 1, 0, 1, 1); Sleep(10); }
    SetEvent(o->go);
    return 0;
}

int wmain(int argc, WCHAR **argv)
{
    const WCHAR *n_dxgi = L"dxgi.dll", *n_d3d = L"d3d11.dll", *n_dc = L"dcomp.dll";
    HMODULE m_dxgi, m_d3d, m_dc;
    HRESULT (WINAPI *mkfac)(UINT, REFIID, void **);
    PFN_D3D11_CREATE_DEVICE mkdev;
    dc_fn mk1, mk3;
    D3D_FEATURE_LEVEL fl = 0;
    IDXGIDevice *dxgi = NULL;
    IDCompositionDevice *dc = NULL;
    IDCompositionTarget *t = NULL, *t2 = NULL;
    IDCompositionVisual *v = NULL, *v2 = NULL, *root = NULL;
    IDXGISwapChain1 *sc, *sc2;
    IUnknown *u;
    WNDCLASSW wc;
    HWND w, w2;
    HRESULT hr;
    ULONG left;
    BOOL ours = VX_KUSER_NT_MAJOR == 6 && VX_KUSER_NT_MINOR < 2;       /* Vista and 7 have none: it is VistaExt's */
    int i;

    for (i = 1; i < argc; i++) {
        if (!vx_wcsicmp(argv[i], L"/private")) { n_dxgi = L"dxvx.dll"; n_d3d = L"d11vx.dll"; n_dc = L"dcvx.dll"; ours = TRUE; }
    }
    m_dxgi = LoadLibraryW(n_dxgi); m_d3d = LoadLibraryW(n_d3d); m_dc = LoadLibraryW(n_dc);
    {
        WCHAR p[MAX_PATH];
        GetModuleFileNameW(m_dc, p, MAX_PATH);
        con_print(L"  info   dcomp is %s\r\n", m_dc ? p : L"not there");
    }
    mkfac = (void *)GetProcAddress(m_dxgi, "CreateDXGIFactory2");
    mkdev = (void *)GetProcAddress(m_d3d, "D3D11CreateDevice");
    mk1 = (dc_fn)(void *)GetProcAddress(m_dc, "DCompositionCreateDevice");
    mk3 = (dc_fn)(void *)GetProcAddress(m_dc, "DCompositionCreateDevice3");
    if (!mkfac) {                          /* (Windows 8.0 has no CreateDXGIFactory2) */
        HRESULT (WINAPI *f1)(REFIID, void **) = (void *)GetProcAddress(m_dxgi, "CreateDXGIFactory1");
        if (f1) f1(&iid_factory2, (void **)&g_fac);
    } else mkfac(0, &iid_factory2, (void **)&g_fac);
    if (!g_fac || !mkdev || !mk1) { con_print(L"no DXGI 1.2 factory, no Direct3D 11 or no dcomp: nothing to test\r\nRESULT: FAILED\r\n"); return 1; }
    /* DCOMP_WARP=1: the software device (a VM whose driver does not show Direct3D 11 windows) */
    hr = GetEnvironmentVariableW(L"DCOMP_WARP", NULL, 0) ? E_FAIL : mkdev(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, D3D11_CREATE_DEVICE_BGRA_SUPPORT, NULL, 0, D3D11_SDK_VERSION, &g_dev, &fl, &g_ctx);
    if (FAILED(hr)) {
        con_print(L"  info   no Direct3D 11 hardware (0x%08x): WARP\r\n", (UINT)hr);
        hr = mkdev(NULL, D3D_DRIVER_TYPE_WARP, NULL, D3D11_CREATE_DEVICE_BGRA_SUPPORT, NULL, 0, D3D11_SDK_VERSION, &g_dev, &fl, &g_ctx);
    }
    con_print(L"  info   device 0x%08x, feature level %x\r\n", (UINT)hr, fl);
    if (!g_dev) { con_print(L"RESULT: FAILED (no Direct3D 11 device)\r\n"); return 1; }
    ID3D11Device_QueryInterface(g_dev, &iid_dxgidev, (void **)&dxgi);

    vx_memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = wndproc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.lpszClassName = L"dcomptest";
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    RegisterClassW(&wc);

    /* ---- the chain ---- */
    {
        DXGI_SWAP_CHAIN_DESC1 d, got;
        IDXGISwapChain2 *sc2_ = NULL;
        HWND h = NULL;
        BOOL fs = TRUE;
        sc = NULL;
        phoenix_desc(&d, 200, 150);
        hr = IDXGIFactory2_CreateSwapChainForComposition(g_fac, (IUnknown *)g_dev, &d, NULL, &sc);
        check(SUCCEEDED(hr) && sc, L"CreateSwapChainForComposition, as Phoenix asks", hr);
        if (!sc) { con_print(L"RESULT: FAILED (%d passed)\r\n", g_ok); return g_bad; }
        vx_memset(&got, 0, sizeof(got));
        hr = IDXGISwapChain1_GetDesc1(sc, &got);
        check(SUCCEEDED(hr) && got.Width == 200 && got.Height == 150 && got.Format == d.Format && got.BufferCount == 2 &&
              got.AlphaMode == DXGI_ALPHA_MODE_PREMULTIPLIED && got.SwapEffect == DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL, L"GetDesc1 gives back what was asked for", hr);
        check((hr = IDXGISwapChain1_GetHwnd(sc, &h)) == INVALID_CALL, L"GetHwnd fails: the chain has no window", hr);
        hr = IDXGISwapChain1_GetFullscreenState(sc, &fs, NULL);
        check(SUCCEEDED(hr) && !fs, L"GetFullscreenState: windowed", hr);
        check(FAILED(hr = IDXGISwapChain1_SetFullscreenState(sc, TRUE, NULL)), L"SetFullscreenState fails", hr);
        if (SUCCEEDED(IDXGISwapChain1_QueryInterface(sc, &iid_chain2, (void **)&sc2_))) {
            HANDLE wait;
            hr = IDXGISwapChain2_SetMaximumFrameLatency(sc2_, 1);
            wait = IDXGISwapChain2_GetFrameLatencyWaitableObject(sc2_);
            check(SUCCEEDED(hr) && wait && WaitForSingleObject(wait, 1000) == WAIT_OBJECT_0, L"frame latency: the first wait ends", hr);
            if (wait) CloseHandle(wait);
            IDXGISwapChain2_Release(sc2_);
        }
        d.SwapEffect = DXGI_SWAP_EFFECT_DISCARD; sc2 = NULL;
        hr = IDXGIFactory2_CreateSwapChainForComposition(g_fac, (IUnknown *)g_dev, &d, NULL, &sc2);
        check(hr == INVALID_CALL && !sc2, L"not a flip chain: DXGI_ERROR_INVALID_CALL", hr);
        phoenix_desc(&d, 0, 150);
        hr = IDXGIFactory2_CreateSwapChainForComposition(g_fac, (IUnknown *)g_dev, &d, NULL, &sc2);
        check(hr == INVALID_CALL && !sc2, L"no width: DXGI_ERROR_INVALID_CALL", hr);
    }

    /* ---- the devices ---- */
    u = (IUnknown *)&u;
    hr = mk1((IUnknown *)dxgi, &iid_dcdev, (void **)&dc);
    check(SUCCEEDED(hr) && dc, L"DCompositionCreateDevice(IDCompositionDevice)", hr);
    hr = mk1((IUnknown *)dxgi, &iid_dcdesk, (void **)&u);
    check(hr == E_NOINTERFACE && !u, L"DCompositionCreateDevice(another interface): E_NOINTERFACE", hr);
    if (mk3) {
        /* Phoenix: asks for IDCompositionDevice, then for IDCompositionDevice3, and goes
         * to DCompositionCreateDevice if either fails */
        u = NULL;
        hr = mk3((IUnknown *)dxgi, &iid_dcdev, (void **)&u);
        check(SUCCEEDED(hr) && u, L"DCompositionCreateDevice3(IDCompositionDevice)", hr);
        if (u) IUnknown_Release(u);
        /* Chromium 159+: E_ACCESSDENIED, or a device that is an IDCompositionDevice3;
         * anything else ends its GPU process (direct_composition_support.cc) */
        u = NULL;
        hr = mk3((IUnknown *)dxgi, &iid_dcdesk, (void **)&u);
        if (u) {
            IUnknown *u3 = NULL;
            hr = IUnknown_QueryInterface(u, &iid_dcdev3, (void **)&u3);
            check(SUCCEEDED(hr) && u3, L"DCompositionCreateDevice3(IDCompositionDesktopDevice): an IDCompositionDevice3 too", hr);
            if (u3) IUnknown_Release(u3);
            IUnknown_Release(u);
        } else check(hr == E_ACCESSDENIED, L"DCompositionCreateDevice3(IDCompositionDesktopDevice): E_ACCESSDENIED", hr);
    }
    if (!dc) { con_print(L"RESULT: FAILED (%d passed)\r\n", g_ok); return g_bad; }

    /* ---- one visual in a window: gpui ---- */
    w = window(40, 40, 200, 150);
    see(w, 100, 75, RGB(255, 255, 0), FALSE, L"(the empty window is yellow)");
    hr = IDCompositionDevice_CreateTargetForHwnd(dc, w, TRUE, &t);
    check(SUCCEEDED(hr) && t, L"CreateTargetForHwnd", hr);
    hr = IDCompositionDevice_CreateTargetForHwnd(dc, w, TRUE, &t2);
    check(hr == COMPOSED && !t2, L"a second topmost target for the window: already composed", hr);
    hr = IDCompositionDevice_CreateTargetForHwnd(dc, (HWND)(ULONG_PTR)0xdead0, TRUE, &t2);
    check(FAILED(hr) && !t2, L"CreateTargetForHwnd: no such window", hr);
    hr = IDCompositionDevice_CreateVisual(dc, &v);
    check(SUCCEEDED(hr) && v, L"CreateVisual", hr);
    if (!t || !v) { con_print(L"RESULT: FAILED (%d passed)\r\n", g_ok); return g_bad; }
    check((hr = IDCompositionVisual_SetContent(v, (IUnknown *)g_dev)) == E_INVALIDARG, L"SetContent: a device is no content", hr);
    check(SUCCEEDED(hr = IDCompositionVisual_SetContent(v, (IUnknown *)sc)), L"SetContent(chain)", hr);
    check(SUCCEEDED(hr = IDCompositionTarget_SetRoot(t, v)), L"SetRoot", hr);
    check(SUCCEEDED(hr = IDCompositionDevice_Commit(dc)), L"Commit", hr);
    check(SUCCEEDED(hr = show(sc, 1, 0, 0, 1)), L"Present: red", hr);
    first_picture(w, 100, 75, RGB(255, 0, 0), sc);
    see(w, 100, 75, RGB(255, 0, 0), FALSE, L"the window is red");
    check(SUCCEEDED(hr = show(sc, 0, 1, 0, 1)), L"Present: green", hr);
    see(w, 100, 75, RGB(0, 255, 0), FALSE, L"the window is green");

    /* ---- the window grows; the chain is not stretched, then follows ---- */
    SetWindowPos(w, NULL, 0, 0, 300, 220, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    pump(100);
    show(sc, 0, 0, 1, 1);
    see(w, 190, 140, RGB(0, 0, 255), FALSE, L"a larger window: the picture is blue up to its corner");
    see(w, 280, 200, RGB(0, 0, 255), TRUE, L"and not stretched beyond it");
    hr = IDXGISwapChain1_ResizeBuffers(sc, 2, 300, 220, DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT);
    if (FAILED(hr)) hr = IDXGISwapChain1_ResizeBuffers(sc, 2, 300, 220, DXGI_FORMAT_B8G8R8A8_UNORM, 0);      /* (8.0) */
    check(SUCCEEDED(hr), L"ResizeBuffers", hr);
    show(sc, 1, 0, 0, 1);
    see(w, 280, 200, RGB(255, 0, 0), FALSE, L"then red up to the new corner");

    /* ---- moved, and clipped ---- */
    hr = IDCompositionVisual_SetOffsetX(v, 60.0f);
    if (SUCCEEDED(hr)) hr = IDCompositionVisual_SetOffsetY(v, 40.0f);
    if (SUCCEEDED(hr)) hr = IDCompositionDevice_Commit(dc);
    check(SUCCEEDED(hr), L"SetOffsetX, SetOffsetY, Commit", hr);
    see(w, 30, 20, RGB(255, 0, 0), TRUE, L"nothing red left of the visual");
    see(w, 70, 50, RGB(255, 0, 0), FALSE, L"red inside it");
    {
        D2D_RECT_F r = { 0, 0, 100, 100 };
        IDCompositionVisual_SetOffsetX(v, 0.0f);
        IDCompositionVisual_SetOffsetY(v, 0.0f);
        hr = IDCompositionVisual_SetClip(v, &r);
        if (SUCCEEDED(hr)) hr = IDCompositionDevice_Commit(dc);
        check(SUCCEEDED(hr), L"SetClip(rectangle), Commit", hr);
        see(w, 90, 90, RGB(255, 0, 0), FALSE, L"red inside the clip");
        see(w, 150, 150, RGB(255, 0, 0), TRUE, L"not outside");
    }

    /* ---- drawn first, bound after: Qt 6 (Present, then Commit) ---- */
    w2 = window(400, 40, 160, 120);
    see(w2, 80, 60, RGB(255, 255, 0), FALSE, L"(the second window is yellow)");       /* (Wine: paints it now, not over the picture later) */
    sc2 = chain(160, 120);
    show(sc2, 0, 1, 1, 1);
    hr = IDCompositionDevice_CreateTargetForHwnd(dc, w2, FALSE, &t2);
    check(SUCCEEDED(hr) && t2, L"another window, a target that is not topmost", hr);
    IDCompositionDevice_CreateVisual(dc, &root);
    IDCompositionDevice_CreateVisual(dc, &v2);
    hr = IDCompositionVisual_AddVisual(root, v2, FALSE, NULL);
    check(SUCCEEDED(hr), L"AddVisual", hr);
    hr = IDCompositionVisual_SetContent(v2, (IUnknown *)sc2);
    if (SUCCEEDED(hr)) hr = IDCompositionTarget_SetRoot(t2, root);
    if (SUCCEEDED(hr)) hr = IDCompositionDevice_Commit(dc);
    check(SUCCEEDED(hr), L"the chain on a child of the root, Commit", hr);
    first_picture(w2, 80, 60, RGB(0, 255, 255), sc2);
    see(w2, 80, 60, RGB(0, 255, 255), FALSE, L"the picture presented before is there");
    {
        other o;
        o.sc = sc2; o.hr = S_OK; o.go = CreateEventW(NULL, TRUE, FALSE, NULL);
        CloseHandle(CreateThread(NULL, 0, other_thread, &o, 0, NULL));
        while (WaitForSingleObject(o.go, 5) == WAIT_TIMEOUT) pump(1);
        CloseHandle(o.go);
        check(SUCCEEDED(o.hr), L"Present from another thread", o.hr);
        see(w2, 80, 60, RGB(255, 0, 255), FALSE, L"magenta");
    }

    /* ---- what VistaExt's cannot do is refused, not dropped ---- */
    if (ours) {
        IDCompositionSurface *s = (void *)&s;
        IDCompositionVisual *v3 = NULL;
        IDXGISwapChain1 *sc3 = chain(50, 50);
        hr = IDCompositionDevice_CreateSurface(dc, 64, 64, DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_ALPHA_MODE_PREMULTIPLIED, &s);
        check(hr == UNSUPPORTED && !s, L"CreateSurface: DXGI_ERROR_UNSUPPORTED", hr);
        IDCompositionDevice_CreateVisual(dc, &v3);
        IDCompositionVisual_AddVisual(root, v3, FALSE, NULL);
        IDCompositionVisual_SetContent(v3, (IUnknown *)sc3);
        check((hr = IDCompositionDevice_Commit(dc)) == UNSUPPORTED, L"two pictures in one window: Commit says DXGI_ERROR_UNSUPPORTED", hr);
        check(SUCCEEDED(hr = IDCompositionVisual_RemoveVisual(root, v3)) && SUCCEEDED(hr = IDCompositionDevice_Commit(dc)), L"without the second one it is fine again", hr);
        IDCompositionVisual_Release(v3);
        IDXGISwapChain1_Release(sc3);
    }

    /* ---- the picture taken away (Phoenix hides a window) ---- */
    hr = IDCompositionVisual_SetContent(v2, NULL);
    if (SUCCEEDED(hr)) hr = IDCompositionDevice_Commit(dc);
    check(SUCCEEDED(hr), L"SetContent(NULL), Commit", hr);
    check(SUCCEEDED(hr = show(sc2, 1, 0, 0, 1)), L"Present without a window", hr);
    see(w2, 80, 60, RGB(255, 0, 0), TRUE, L"is not seen");
    hr = IDCompositionVisual_SetContent(v2, (IUnknown *)sc2);
    if (SUCCEEDED(hr)) hr = IDCompositionDevice_Commit(dc);
    check(SUCCEEDED(hr), L"SetContent(chain) again, Commit", hr);
    see(w2, 80, 60, RGB(255, 0, 0), FALSE, L"and now it is");

    /* ---- see-through (only where the desktop is composed) ---- */
    {
        BOOL on = FALSE;
        HRESULT (WINAPI *en)(BOOL *) = (void *)GetProcAddress(LoadLibraryW(L"dwmapi.dll"), "DwmIsCompositionEnabled");
        if (en) en(&on);
        if (GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version")) con_print(L"  info   Wine composes no transparency: not tested\r\n");
        else if (on) {
            /* Windows shows a window's own surface under the visuals (its background, yellow here). A
             * program that wants to be see-through makes its window without one, as Phoenix does:
             * WS_EX_NOREDIRECTIONBITMAP. Vista and 7 refuse that style; VistaExt leaves it out there. */
            HWND under = window(380, 200, 200, 160), w3 = window_ex(0x00200000, 400, 220, 160, 120);
            IDXGISwapChain1 *sc4 = chain(160, 120);
            IDCompositionTarget *t3 = NULL;
            IDCompositionVisual *v3 = NULL;
            check(w3 != NULL, L"a window without its own surface", (HRESULT)GetLastError());
            SetWindowLongPtrW(under, GWLP_USERDATA, RGB(0, 255, 0));
            InvalidateRect(under, NULL, TRUE);
            hr = IDCompositionDevice_CreateTargetForHwnd(dc, w3, TRUE, &t3);
            if (SUCCEEDED(hr)) hr = IDCompositionDevice_CreateVisual(dc, &v3);
            if (SUCCEEDED(hr)) hr = IDCompositionVisual_SetContent(v3, (IUnknown *)sc4);
            if (SUCCEEDED(hr)) hr = IDCompositionTarget_SetRoot(t3, v3);
            if (SUCCEEDED(hr)) hr = IDCompositionDevice_Commit(dc);
            check(SUCCEEDED(hr), L"a picture in it, Commit", hr);
            show(sc4, 1, 0, 0, 1);
            see(w3, 80, 60, RGB(255, 0, 0), FALSE, L"alpha 1: red");
            show(sc4, 0, 0, 0, 0);
            see(w3, 80, 60, RGB(0, 255, 0), FALSE, L"alpha 0: the window behind shows (green)");
            show(sc4, 0, 0, 0.5f, 0.5f);
            see(w3, 80, 60, RGB(0, 128, 128), FALSE, L"half blue over green");
            if (v3) IDCompositionVisual_Release(v3);
            if (t3) IDCompositionTarget_Release(t3);
            IDCompositionDevice_Commit(dc);
            if (sc4) IDXGISwapChain1_Release(sc4);
            DestroyWindow(w3);
            DestroyWindow(under);
        } else con_print(L"  info   the desktop is not composed: transparency not tested\r\n");
    }

    /* ---- the end ---- */
    IDCompositionVisual_Release(v2); IDCompositionVisual_Release(root); IDCompositionTarget_Release(t2);
    hr = IDCompositionDevice_Commit(dc);
    check(SUCCEEDED(hr), L"the second tree released, Commit", hr);
    left = IDXGISwapChain1_Release(sc2);
    if (ours) check(!left, L"nothing holds its chain", (HRESULT)left);
    DestroyWindow(w);
    pump(50);
    check(SUCCEEDED(hr = show(sc, 0, 1, 0, 1)), L"Present after the window is gone", hr);
    check(SUCCEEDED(hr = IDCompositionDevice_Commit(dc)), L"Commit after the window is gone", hr);
    IDCompositionVisual_Release(v); IDCompositionTarget_Release(t);
    left = IDCompositionDevice_Release(dc);
    check(!left, L"nothing holds the DirectComposition device", (HRESULT)left);
    IDXGISwapChain1_Release(sc);
    DestroyWindow(w2);
    con_print(L"RESULT: %s (%d passed, %d failed)\r\n", g_bad ? L"FAILED" : L"passed", g_ok, g_bad);
    return g_bad;
}
