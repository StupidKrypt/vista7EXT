/* compchain.c - IDXGIFactory2::CreateSwapChainForComposition on Vista and 7.
 *
 * A composition swap chain has no window: the program draws and presents, and
 * DirectComposition shows the last picture where its visual tree says. Vista's
 * DXGI has no such chain; in Windows 7's Platform Update (KB2670838, dxgi.dll
 * 6.2.9200.16492) the function only returns DXGI_ERROR_UNSUPPORTED. Discord's
 * Phoenix client, Zed (both gpui) and Qt 6's see-through windows draw this way.
 *
 * Here the chain is a texture on the program's own Direct3D 11 device. Present
 * copies it into an ordinary swap chain of the window that VistaExt's dcomp.dll
 * bound it to (Bind, src/common/compchain.h), made when it is first needed and kept
 * at the size of the window's client area: a composed picture is never stretched.
 * Without a window Present only keeps the picture, as with DirectComposition.
 *
 * What differs from Windows 8: the buffer still has the last picture after
 * Present (a flip chain promises less, never more), and an _SRGB view of the
 * buffer needs an _SRGB format, which these chains cannot have. */
#include "../common/vx.h"
#include "../common/compchain.h"
#include "compchain.h"
void dx_no_tear(void *real);     /* hook.c: the object ends now; its private data lies in something that may outlive it */
#include <d3d11.h>
#include <dwmapi.h>

#define INVALID_CALL  ((HRESULT)0x887A0001L)
#define UNSUPPORTED   ((HRESULT)0x887A0004L)
#define DISJOINT      ((HRESULT)0x887A000BL)         /* DXGI_ERROR_FRAME_STATISTICS_DISJOINT */

static const GUID iid_unk    = { 0x00000000, 0x0000, 0x0000, { 0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
static const GUID iid_obj    = { 0xaec22fb8, 0x76f3, 0x4639, { 0x9b, 0xe0, 0x28, 0xeb, 0x43, 0xa6, 0x7a, 0x2e } };
static const GUID iid_devsub = { 0x3d3e0379, 0xf9de, 0x4d58, { 0xbb, 0x6c, 0x18, 0xd6, 0x29, 0x92, 0xf1, 0xa6 } };
static const GUID iid_sc0    = { 0x310d36a0, 0xd2e7, 0x4c0a, { 0xaa, 0x04, 0x6a, 0x9d, 0x23, 0xb8, 0x88, 0x6a } };
static const GUID iid_sc1    = { 0x790a45f7, 0x0d42, 0x4876, { 0x98, 0x3a, 0x0a, 0x55, 0xcf, 0xe6, 0xf4, 0xaa } };
static const GUID iid_dev11  = { 0xdb6f6ddb, 0xac77, 0x4e88, { 0x82, 0x53, 0x81, 0x9d, 0xf9, 0xbb, 0xf1, 0x40 } };
static const GUID iid_tex2d  = { 0x6f15aaf2, 0xd208, 0x4e89, { 0x9a, 0xb4, 0x48, 0x95, 0x35, 0xd3, 0x4f, 0x9c } };
static const GUID iid_mt     = { 0x9b7e4e00, 0x342c, 0x4106, { 0xa1, 0x9f, 0x4f, 0x27, 0x04, 0xf6, 0x89, 0xf0 } };

/* ID3D10Multithread (d3d10.h) */
typedef struct mt_if { const struct mt_vtbl *lpVtbl; } mt_if;
struct mt_vtbl {
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(mt_if *, REFIID, void **);
    ULONG   (STDMETHODCALLTYPE *AddRef)(mt_if *);
    ULONG   (STDMETHODCALLTYPE *Release)(mt_if *);
    void    (STDMETHODCALLTYPE *Enter)(mt_if *);
    void    (STDMETHODCALLTYPE *Leave)(mt_if *);
    BOOL    (STDMETHODCALLTYPE *SetMultithreadProtected)(mt_if *, BOOL);
    BOOL    (STDMETHODCALLTYPE *GetMultithreadProtected)(mt_if *);
};

typedef struct {
    const IDXGISwapChain1Vtbl *vt;     /* what the program has */
    const VxCompChainVtbl *cvt;        /* what dcomp.dll has */
    LONG refs;
    IDXGIFactory *fac;
    ID3D11Device *dev;
    ID3D11DeviceContext *ctx;
    ID3D11Query *data;                 /* keeps the chain's private data */
    DXGI_SWAP_CHAIN_DESC1 d;
    DXGI_RGBA bg;
    ID3D11Texture2D *buf;
    UINT presents;
    BOOL drawn;                        /* buf has a picture that was presented */
    DWORD thread;                      /* of the last Present */

    CRITICAL_SECTION where;            /* held for a moment only: the next five */
    HWND hwnd;
    POINT at;
    RECT clip;
    BOOL clipped, unseen;              /* unseen: a picture that no window has shown yet */

    CRITICAL_SECTION show;             /* held while drawing into the window: the rest */
    IDXGISwapChain *win;
    HWND win_hwnd;
    LONG win_w, win_h;
    BOOL composed;                     /* the desktop was, when last looked at */
} chain;

#define REL(p) do { if (p) { (p)->lpVtbl->Release(p); (p) = NULL; } } while (0)
static chain *from_c(VxCompChain *p) { return (chain *)((BYTE *)p - offsetof(chain, cvt)); }

/* ---- the window's alpha ------------------------------------------------------
 * A composed picture is see-through where its alpha says so. The Desktop
 * Window Manager of Vista and 7 looks at a window's alpha only while "blur
 * behind" is on; with a region that is nowhere in the window nothing is
 * blurred. With opaque window frames (7) it would add each picture to the last one
 * instead of replacing it, so then the window stays opaque. (Both found by
 * GLFW, src/win32_window.c updateFramebufferTransparency; zlib licence, no code
 * taken.) It has to be asked again each time composition was switched on. */
static void see_through(chain *c, HWND hwnd)
{
    static HRESULT (WINAPI *volatile enabled)(BOOL *);
    HRESULT (WINAPI *color)(DWORD *, BOOL *);
    HRESULT (WINAPI *blur)(HWND, const DWM_BLURBEHIND *);
    BOOL on = FALSE, opaque = TRUE;
    DWORD argb;
    if (c->d.AlphaMode != DXGI_ALPHA_MODE_PREMULTIPLIED) return;
    if (!enabled) enabled = (void *)vx_native(L"dwmapi.dll", "DwmIsCompositionEnabled");
    if (!enabled || FAILED(enabled(&on))) on = FALSE;
    if (on == c->composed) return;
    c->composed = on;
    if (!on || GetAncestor(hwnd, GA_ROOT) != hwnd) return;
    color = (void *)vx_native(L"dwmapi.dll", "DwmGetColorizationColor");
    blur = (void *)vx_native(L"dwmapi.dll", "DwmEnableBlurBehindWindow");
    if (color && blur && SUCCEEDED(color(&argb, &opaque)) && !opaque) {
        DWM_BLURBEHIND b;
        vx_memset(&b, 0, sizeof(b));
        b.dwFlags = DWM_BB_ENABLE | DWM_BB_BLURREGION;
        b.fEnable = TRUE;
        b.hRgnBlur = CreateRectRgn(0, 0, -1, -1);
        if (FAILED(blur(hwnd, &b))) VX_TRACE("composition swap chain: DwmEnableBlurBehindWindow failed, the window stays opaque");
        DeleteObject(b.hRgnBlur);
    } else VX_TRACE("composition swap chain: opaque window frames, so the window stays opaque");
}

/* ---- the picture into the window (c->show held) -------------------------------- */
static void drop_window(chain *c)
{
    REL(c->win);
    c->win_hwnd = NULL;
    c->composed = FALSE;
}

static const GUID iid_fac_first = { 0x7b7166ec, 0x21c7, 0x44ae, { 0xb2, 0x1a, 0xc9, 0xae, 0x32, 0x1a, 0xe3, 0x69 } };     /* IDXGIFactory */

/* the window's own swap chain, at the size of its client area */
static HRESULT window_chain(chain *c, HWND hwnd, LONG w, LONG h)
{
    DXGI_SWAP_CHAIN_DESC s;
    HRESULT hr;
    if (c->win && c->win_hwnd != hwnd) drop_window(c);
    if (c->win && (c->win_w != w || c->win_h != h)) {
        if (FAILED(c->win->lpVtbl->ResizeBuffers(c->win, 1, (UINT)w, (UINT)h, DXGI_FORMAT_UNKNOWN, 0))) REL(c->win);
        else { c->win_w = w; c->win_h = h; }
    }
    if (c->win) return S_OK;
    vx_memset(&s, 0, sizeof(s));
    s.BufferDesc.Width = (UINT)w;
    s.BufferDesc.Height = (UINT)h;
    s.BufferDesc.Format = c->d.Format;
    s.SampleDesc.Count = 1;
    s.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    s.BufferCount = 1;
    s.OutputWindow = hwnd;
    s.Windowed = TRUE;
    s.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
    hr = c->fac->lpVtbl->CreateSwapChain(c->fac, (IUnknown *)c->dev, &s, &c->win);
    if (FAILED(hr)) {
        VX_TRACE("composition swap chain: no swap chain for the window");
        c->win = NULL;
        return hr;
    }
    /* DXGI would make Alt+Enter full screen of any window with a swap chain;
     * the program knows of none */
    {
        IDXGIFactory *f = NULL;                          /* (the one that made it: dxvx may have taken the device's own) */
        if (FAILED(c->win->lpVtbl->GetParent(c->win, &iid_fac_first, (void **)&f))) f = NULL;
        (f ? f : (IDXGIFactory *)c->fac)->lpVtbl->MakeWindowAssociation(f ? f : (IDXGIFactory *)c->fac, hwnd, DXGI_MWA_NO_WINDOW_CHANGES | DXGI_MWA_NO_ALT_ENTER);
        REL(f);
    }
    c->win_hwnd = hwnd;
    c->win_w = w;
    c->win_h = h;
    return S_OK;
}

/* nothing to see: a program that draws one picture for each blank still waits for one */
static HRESULT nothing_shown(UINT sync) { if (sync) Sleep(15); return S_OK; }

static HRESULT draw(chain *c, UINT sync)
{
    static const float nothing[4];
    ID3D11Texture2D *back = NULL;
    RECT client, pic, clip;
    BOOL clipped;
    HWND hwnd;
    POINT at;
    HRESULT hr;
    EnterCriticalSection(&c->where);
    hwnd = c->hwnd; at = c->at; clip = c->clip; clipped = c->clipped;
    c->unseen = !hwnd;
    LeaveCriticalSection(&c->where);
    if (!hwnd || !GetClientRect(hwnd, &client)) { drop_window(c); return nothing_shown(sync); }
    if (IsRectEmpty(&client)) return nothing_shown(sync);                     /* minimized: Windows shows nothing, and the next Present draws again */
    if (FAILED(hr = window_chain(c, hwnd, client.right, client.bottom))) return hr;
    see_through(c, hwnd);
    if (FAILED(hr = c->win->lpVtbl->GetBuffer(c->win, 0, &iid_tex2d, (void **)&back))) return hr;
    SetRect(&pic, at.x, at.y, at.x + (LONG)c->d.Width, at.y + (LONG)c->d.Height);
    if (clipped) IntersectRect(&pic, &pic, &clip);
    IntersectRect(&pic, &pic, &client);
    if (!EqualRect(&pic, &client)) {
        ID3D11RenderTargetView *v = NULL;
        if (SUCCEEDED(c->dev->lpVtbl->CreateRenderTargetView(c->dev, (ID3D11Resource *)back, NULL, &v))) {
            c->ctx->lpVtbl->ClearRenderTargetView(c->ctx, v, nothing);
            REL(v);
        }
    }
    if (!IsRectEmpty(&pic)) {
        D3D11_BOX b = { (UINT)(pic.left - at.x), (UINT)(pic.top - at.y), 0, (UINT)(pic.right - at.x), (UINT)(pic.bottom - at.y), 1 };
        /* (a copy leaves the program's state on the context alone) */
        c->ctx->lpVtbl->CopySubresourceRegion(c->ctx, (ID3D11Resource *)back, 0, (UINT)pic.left, (UINT)pic.top, 0, (ID3D11Resource *)c->buf, 0, &b);
    }
    REL(back);
    return c->win->lpVtbl->Present(c->win, sync, 0);
}

static HRESULT present(chain *c, UINT sync, UINT flags)
{
    HRESULT hr;
    if (sync > 4) return INVALID_CALL;
    if (FAILED(c->dev->lpVtbl->GetDeviceRemovedReason(c->dev))) return DXGI_ERROR_DEVICE_REMOVED;
    EnterCriticalSection(&c->show);
    if (flags & DXGI_PRESENT_TEST) hr = c->win ? c->win->lpVtbl->Present(c->win, 0, DXGI_PRESENT_TEST) : S_OK;
    else {
        c->thread = GetCurrentThreadId();
        c->presents++;
        c->drawn = TRUE;
        hr = draw(c, sync);
    }
    LeaveCriticalSection(&c->show);
    return hr;
}

static HRESULT STDMETHODCALLTYPE cc_bind(VxCompChain *p, HWND hwnd, POINT at, const RECT *clip)
{
    chain *c = from_c(p);
    HRESULT hr = S_OK;
    BOOL other, again;
    EnterCriticalSection(&c->where);
    other = hwnd && c->hwnd && c->hwnd != hwnd && IsWindow(c->hwnd);
    again = c->hwnd != hwnd || c->at.x != at.x || c->at.y != at.y || c->clipped != (clip != NULL) || (clip && !EqualRect(clip, &c->clip));
    if (!other) {
        c->hwnd = hwnd;
        c->at = at;
        c->clipped = clip != NULL;
        if (clip) c->clip = *clip;
    }
    again |= c->unseen;
    LeaveCriticalSection(&c->where);
    if (other) { VX_TRACE("composition swap chain: in two windows at once"); return INVALID_CALL; }
    if (!again || (hwnd && !c->drawn)) return S_OK;
    /* A picture presented before is shown now (Qt 6 presents, then commits). The
     * device context is the program's: only on the thread that presents, or
     * where the program made its device safe for several. Otherwise, and
     * while it is presenting, the next Present shows it. */
    if (!TryEnterCriticalSection(&c->show)) return S_OK;
    if (!hwnd) drop_window(c);
    else if (c->thread == GetCurrentThreadId()) hr = draw(c, 0);
    else {
        mt_if *mt = NULL;
        c->dev->lpVtbl->QueryInterface(c->dev, &iid_mt, (void **)&mt);
        if (mt && mt->lpVtbl->GetMultithreadProtected(mt)) {
            mt->lpVtbl->Enter(mt);
            hr = draw(c, 0);
            mt->lpVtbl->Leave(mt);
        } else VX_TRACE("composition swap chain: committed on another thread, shown at the next Present");
        REL(mt);
    }
    LeaveCriticalSection(&c->show);
    return hr;
}

/* ---- the chain the program has ------------------------------------------------ */
static HRESULT new_buffer(chain *c, const DXGI_SWAP_CHAIN_DESC1 *d)
{
    D3D11_TEXTURE2D_DESC t;
    ID3D11Texture2D *n = NULL;
    HRESULT hr;
    vx_memset(&t, 0, sizeof(t));
    t.Width = d->Width;
    t.Height = d->Height;
    t.MipLevels = t.ArraySize = 1;
    t.Format = d->Format;
    t.SampleDesc.Count = 1;
    t.Usage = D3D11_USAGE_DEFAULT;
    t.BindFlags = D3D11_BIND_RENDER_TARGET;
    if (d->BufferUsage & DXGI_USAGE_SHADER_INPUT) t.BindFlags |= D3D11_BIND_SHADER_RESOURCE;
    if (d->BufferUsage & DXGI_USAGE_UNORDERED_ACCESS) t.BindFlags |= D3D11_BIND_UNORDERED_ACCESS;
    if (d->Flags & DXGI_SWAP_CHAIN_FLAG_GDI_COMPATIBLE) t.MiscFlags = D3D11_RESOURCE_MISC_GDI_COMPATIBLE;
    if (FAILED(hr = c->dev->lpVtbl->CreateTexture2D(c->dev, &t, NULL, &n))) return hr == E_INVALIDARG ? INVALID_CALL : hr;
    REL(c->buf);
    c->buf = n;
    c->d = *d;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE cc_QueryInterface(IDXGISwapChain1 *p, REFIID iid, void **out)
{
    chain *c = (chain *)p;
    if (!out) return E_POINTER;
    *out = NULL;
    if (IsEqualGUID(iid, &iid_unk) || IsEqualGUID(iid, &iid_obj) || IsEqualGUID(iid, &iid_devsub) ||
        IsEqualGUID(iid, &iid_sc0) || IsEqualGUID(iid, &iid_sc1)) *out = c;
    else if (IsEqualGUID(iid, &IID_VxCompChain)) *out = &c->cvt;
    else return E_NOINTERFACE;
    InterlockedIncrement(&c->refs);
    return S_OK;
}
static ULONG STDMETHODCALLTYPE cc_AddRef(IDXGISwapChain1 *p) { return (ULONG)InterlockedIncrement(&((chain *)p)->refs); }
static ULONG STDMETHODCALLTYPE cc_Release(IDXGISwapChain1 *p)
{
    chain *c = (chain *)p;
    LONG n = InterlockedDecrement(&c->refs);
    if (!n) {
        if (c->data) dx_no_tear(c);     /* (Direct3D may keep the query, which holds it, for a while) */
        REL(c->win); REL(c->buf); REL(c->data); REL(c->ctx); REL(c->dev); REL(c->fac);
        DeleteCriticalSection(&c->show);
        DeleteCriticalSection(&c->where);
        HeapFree(GetProcessHeap(), 0, c);
    }
    return (ULONG)n;
}
static HRESULT STDMETHODCALLTYPE cc_SetPrivateData(IDXGISwapChain1 *p, REFGUID g, UINT n, const void *d)
    { chain *c = (chain *)p; return c->data->lpVtbl->SetPrivateData(c->data, g, n, d); }
static HRESULT STDMETHODCALLTYPE cc_SetPrivateDataInterface(IDXGISwapChain1 *p, REFGUID g, const IUnknown *o)
    { chain *c = (chain *)p; return c->data->lpVtbl->SetPrivateDataInterface(c->data, g, o); }
static HRESULT STDMETHODCALLTYPE cc_GetPrivateData(IDXGISwapChain1 *p, REFGUID g, UINT *n, void *d)
    { chain *c = (chain *)p; return c->data->lpVtbl->GetPrivateData(c->data, g, n, d); }
static HRESULT STDMETHODCALLTYPE cc_GetParent(IDXGISwapChain1 *p, REFIID iid, void **out)
    { chain *c = (chain *)p; return c->fac->lpVtbl->QueryInterface(c->fac, iid, out); }
static HRESULT STDMETHODCALLTYPE cc_GetDevice(IDXGISwapChain1 *p, REFIID iid, void **out)
    { chain *c = (chain *)p; return c->dev->lpVtbl->QueryInterface(c->dev, iid, out); }
static HRESULT STDMETHODCALLTYPE cc_Present(IDXGISwapChain1 *p, UINT sync, UINT flags) { return present((chain *)p, sync, flags); }
static HRESULT STDMETHODCALLTYPE cc_GetBuffer(IDXGISwapChain1 *p, UINT i, REFIID iid, void **out)
{
    chain *c = (chain *)p;
    if (!out) return INVALID_CALL;
    *out = NULL;
    /* (Direct3D 11 programs draw into buffer 0; the older pictures in the
     * others can only be read, and there are none here) */
    if (i) { VX_TRACE("composition swap chain: a buffer other than 0 asked for"); return INVALID_CALL; }
    return c->buf->lpVtbl->QueryInterface(c->buf, iid, out);
}
static HRESULT STDMETHODCALLTYPE cc_GetFullscreenState(IDXGISwapChain1 *p, BOOL *fs, IDXGIOutput **o)
{
    if (fs) *fs = FALSE;
    if (o) *o = NULL;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE cc_GetDesc(IDXGISwapChain1 *p, DXGI_SWAP_CHAIN_DESC *d)
{
    chain *c = (chain *)p;
    if (!d) return INVALID_CALL;
    vx_memset(d, 0, sizeof(*d));
    d->BufferDesc.Width = c->d.Width;
    d->BufferDesc.Height = c->d.Height;
    d->BufferDesc.Format = c->d.Format;
    d->SampleDesc = c->d.SampleDesc;
    d->BufferUsage = c->d.BufferUsage;
    d->BufferCount = c->d.BufferCount;
    d->Windowed = TRUE;
    d->SwapEffect = c->d.SwapEffect;
    d->Flags = c->d.Flags;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE cc_ResizeBuffers(IDXGISwapChain1 *p, UINT n, UINT w, UINT h, DXGI_FORMAT f, UINT flags)
{
    chain *c = (chain *)p;
    DXGI_SWAP_CHAIN_DESC1 d = c->d;
    HRESULT hr;
    if (!w || !h || n == 1 || n > DXGI_MAX_SWAP_CHAIN_BUFFERS) return INVALID_CALL;         /* (there is no window to take a size from) */
    if (n) d.BufferCount = n;
    if (f != DXGI_FORMAT_UNKNOWN) d.Format = f;
    d.Width = w;
    d.Height = h;
    d.Flags = flags;
    EnterCriticalSection(&c->show);
    if (d.Format != c->d.Format) drop_window(c);              /* its buffers have the old format */
    hr = new_buffer(c, &d);
    if (SUCCEEDED(hr)) c->drawn = FALSE;
    LeaveCriticalSection(&c->show);
    return hr;
}
static HRESULT STDMETHODCALLTYPE cc_GetFrameStatistics(IDXGISwapChain1 *p, DXGI_FRAME_STATISTICS *s)
{
    chain *c = (chain *)p;
    HRESULT hr;
    EnterCriticalSection(&c->show);
    hr = c->win ? c->win->lpVtbl->GetFrameStatistics(c->win, s) : DISJOINT;
    LeaveCriticalSection(&c->show);
    return hr;
}
static HRESULT STDMETHODCALLTYPE cc_GetLastPresentCount(IDXGISwapChain1 *p, UINT *n)
{
    if (!n) return INVALID_CALL;
    *n = ((chain *)p)->presents;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE cc_GetDesc1(IDXGISwapChain1 *p, DXGI_SWAP_CHAIN_DESC1 *d)
{
    if (!d) return INVALID_CALL;
    *d = ((chain *)p)->d;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE cc_Present1(IDXGISwapChain1 *p, UINT sync, UINT flags, const DXGI_PRESENT_PARAMETERS *pp)
{
    /* rectangles say which parts changed: the rest is still in the buffer. A
     * scrolled part would have to be moved before what the program has drawn. */
    if (pp && pp->pScrollRect) { VX_TRACE("composition swap chain: Present1 with a scrolled part"); return UNSUPPORTED; }
    return present((chain *)p, sync, flags);
}
static BOOL STDMETHODCALLTYPE cc_IsTemporaryMonoSupported(IDXGISwapChain1 *p) { return FALSE; }
static HRESULT STDMETHODCALLTYPE cc_GetRestrictToOutput(IDXGISwapChain1 *p, IDXGIOutput **o)
{
    if (!o) return INVALID_CALL;
    *o = NULL;
    return S_OK;
}
/* (seen only behind a picture that is smaller than its window's chain: never here) */
static HRESULT STDMETHODCALLTYPE cc_SetBackgroundColor(IDXGISwapChain1 *p, const DXGI_RGBA *b)
{
    if (!b) return INVALID_CALL;
    ((chain *)p)->bg = *b;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE cc_GetBackgroundColor(IDXGISwapChain1 *p, DXGI_RGBA *b)
{
    if (!b) return INVALID_CALL;
    *b = ((chain *)p)->bg;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE cc_SetRotation(IDXGISwapChain1 *p, DXGI_MODE_ROTATION r)
    { return r == DXGI_MODE_ROTATION_UNSPECIFIED || r == DXGI_MODE_ROTATION_IDENTITY ? S_OK : INVALID_CALL; }
static HRESULT STDMETHODCALLTYPE cc_GetRotation(IDXGISwapChain1 *p, DXGI_MODE_ROTATION *r)
{
    if (!r) return INVALID_CALL;
    *r = DXGI_MODE_ROTATION_IDENTITY;
    return S_OK;
}

/* "aren't valid on this type of swap chain. If you call any of these methods on
 * this type of swap chain, they fail" (Microsoft Learn, CreateSwapChainForComposition) */
static HRESULT STDMETHODCALLTYPE cc_SetFullscreenState(IDXGISwapChain1 *p, BOOL fs, IDXGIOutput *o) { return INVALID_CALL; }
static HRESULT STDMETHODCALLTYPE cc_ResizeTarget(IDXGISwapChain1 *p, const DXGI_MODE_DESC *m) { return INVALID_CALL; }
static HRESULT STDMETHODCALLTYPE cc_GetContainingOutput(IDXGISwapChain1 *p, IDXGIOutput **o) { if (o) *o = NULL; return INVALID_CALL; }
static HRESULT STDMETHODCALLTYPE cc_GetFullscreenDesc(IDXGISwapChain1 *p, DXGI_SWAP_CHAIN_FULLSCREEN_DESC *d) { return INVALID_CALL; }
static HRESULT STDMETHODCALLTYPE cc_GetHwnd(IDXGISwapChain1 *p, HWND *h) { if (h) *h = NULL; return INVALID_CALL; }
static HRESULT STDMETHODCALLTYPE cc_GetCoreWindow(IDXGISwapChain1 *p, REFIID iid, void **o) { if (o) *o = NULL; return INVALID_CALL; }

static const IDXGISwapChain1Vtbl g_chain_vt = {
    cc_QueryInterface, cc_AddRef, cc_Release,
    cc_SetPrivateData, cc_SetPrivateDataInterface, cc_GetPrivateData, cc_GetParent,
    cc_GetDevice,
    cc_Present, cc_GetBuffer, cc_SetFullscreenState, cc_GetFullscreenState, cc_GetDesc, cc_ResizeBuffers, cc_ResizeTarget,
    cc_GetContainingOutput, cc_GetFrameStatistics, cc_GetLastPresentCount,
    cc_GetDesc1, cc_GetFullscreenDesc, cc_GetHwnd, cc_GetCoreWindow, cc_Present1, cc_IsTemporaryMonoSupported, cc_GetRestrictToOutput,
    cc_SetBackgroundColor, cc_GetBackgroundColor, cc_SetRotation, cc_GetRotation
};

static HRESULT STDMETHODCALLTYPE cc_c_qi(VxCompChain *p, REFIID iid, void **out) { return cc_QueryInterface((IDXGISwapChain1 *)from_c(p), iid, out); }
static ULONG STDMETHODCALLTYPE cc_c_addref(VxCompChain *p) { return cc_AddRef((IDXGISwapChain1 *)from_c(p)); }
static ULONG STDMETHODCALLTYPE cc_c_release(VxCompChain *p) { return cc_Release((IDXGISwapChain1 *)from_c(p)); }
static const VxCompChainVtbl g_comp_vt = { cc_c_qi, cc_c_addref, cc_c_release, cc_bind };

HRESULT comp_chain_create(IDXGIFactory *fac, IUnknown *dev, const DXGI_SWAP_CHAIN_DESC1 *d, IDXGISwapChain1 **out)
{
    D3D11_QUERY_DESC q = { D3D11_QUERY_EVENT, 0 };
    chain *c;
    HRESULT hr;
    *out = NULL;
    /* what Windows 8 asks for: a flip chain, a size, no multisampling */
    if (!dev || !d->Width || !d->Height || d->SampleDesc.Count != 1 || d->SampleDesc.Quality || d->Stereo ||
        d->BufferCount < 2 || d->BufferCount > DXGI_MAX_SWAP_CHAIN_BUFFERS || d->Scaling != DXGI_SCALING_STRETCH ||
        (d->SwapEffect != DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL && d->SwapEffect != DXGI_SWAP_EFFECT_FLIP_DISCARD) ||
        d->AlphaMode == DXGI_ALPHA_MODE_STRAIGHT) return INVALID_CALL;
    c = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*c));
    if (!c) return E_OUTOFMEMORY;
    c->vt = &g_chain_vt;
    c->cvt = &g_comp_vt;
    c->refs = 1;
    InitializeCriticalSection(&c->where);
    InitializeCriticalSection(&c->show);
    (c->fac = fac)->lpVtbl->AddRef(fac);
    hr = dev->lpVtbl->QueryInterface(dev, &iid_dev11, (void **)&c->dev);
    if (FAILED(hr)) { VX_TRACE("CreateSwapChainForComposition: not a Direct3D 11 device"); hr = UNSUPPORTED; }
    else {
        c->dev->lpVtbl->GetImmediateContext(c->dev, &c->ctx);
        hr = c->dev->lpVtbl->CreateQuery(c->dev, &q, &c->data);
        if (SUCCEEDED(hr)) hr = new_buffer(c, d);
    }
    if (SUCCEEDED(hr)) *out = (IDXGISwapChain1 *)c;
    else cc_Release((IDXGISwapChain1 *)c);
    return hr;
}
