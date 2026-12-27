/* swapchain.c - swap chains: IDXGISwapChain1..4 where Windows has less, and what a chain that was asked for as
 * a newer one than this Windows makes (dxvx.c, next_way) does differently. */
#include "dxvx_int.h"
#include <d3d11.h>

const GUID dx_iid_sc0 = { 0x310d36a0, 0xd2e7, 0x4c0a, { 0xaa, 0x04, 0x6a, 0x9d, 0x23, 0xb8, 0x88, 0x6a } };
static const GUID g_sc[] = {    /* IDXGISwapChain1 .. 4 */
    { 0x790a45f7, 0x0d42, 0x4876, { 0x98, 0x3a, 0x0a, 0x55, 0xcf, 0xe6, 0xf4, 0xaa } },
    { 0xa8be2ac4, 0x199f, 0x4946, { 0xb3, 0x31, 0x79, 0x59, 0x9f, 0xb9, 0x8d, 0xe7 } },
    { 0x94d99bdb, 0xf1f8, 0x4ab0, { 0xb2, 0x36, 0x7d, 0xa0, 0x17, 0x0e, 0xda, 0xb1 } },
    { 0x3d585d5a, 0xbd4a, 0x489e, { 0xb1, 0xf4, 0x3d, 0xbc, 0xb6, 0x45, 0x2f, 0xfb } },
};
static const GUID g_iid_dev = { 0xdb6f6ddb, 0xac77, 0x4e88, { 0x82, 0x53, 0x81, 0x9d, 0xf9, 0xbb, 0xf1, 0x40 } };   /* ID3D11Device */
static const GUID g_iid_res = { 0xdc8e63f3, 0xd12b, 0x4952, { 0xb4, 0x7b, 0x5e, 0x45, 0x02, 0x6a, 0x86, 0x2d } };   /* ID3D11Resource */

typedef struct {
    dx_tear t;
    IDXGISwapChain1 *s1;        /* Windows' own, NULL where it has none; no references */
    IDXGISwapChain2 *s2;
    UINT lost;                  /* flags the program asked for and Windows' chain does not have */
    UINT flip;                  /* the flip model that was asked for, where the chain copies; else 0 */
    BOOL shown;                 /* there is a last picture */
    BOOL turned;                /* and the buffers took their turn after it */
    UINT count;                 /* GetLastPresentCount then */
    ID3D11Resource *held;       /* the last picture, while the window is covered (hold) */
    LONG inside;                /* Windows' Present calls Present1, or the other way round: one frame */
    BOOL no_blank;              /* a PC without a graphics driver (blank_due) */
    DWORD due;
    UINT latency;
    dx_frames *frames;          /* the waitable object made here, once the program has asked for it */
    DXGI_RGBA back;
} chain;
#define REAL(c) ((IDXGISwapChain *)(c)->t.real)
static const void *const g_sc_vt[41];

static HRESULT STDMETHODCALLTYPE sc_qi(IUnknown *me, REFIID iid, void **out);

static void chain_done(dx_tear *t)
{
    chain *c = (chain *)t;
    if (c->frames) dx_frames_end(c->frames);
    DX_REL(c->held);
}
static void chain_init(dx_tear *t)
{
    chain *c = (chain *)t;
    dx_qi_fn was = (dx_qi_fn)dx_was(t->real, (void *)sc_qi);
    IUnknown *u;
    t->vt = g_sc_vt;
    t->done = chain_done;
    c->latency = 1;
    if (SUCCEEDED(was(t->real, &g_sc[0], (void **)&u))) { u->lpVtbl->Release(u); c->s1 = (IDXGISwapChain1 *)u; }
    if (SUCCEEDED(was(t->real, &g_sc[1], (void **)&u))) { u->lpVtbl->Release(u); c->s2 = (IDXGISwapChain2 *)u; }
}
static HRESULT STDMETHODCALLTYPE sc_qi(IUnknown *me, REFIID iid, void **out)
{
    dx_qi_fn was = (dx_qi_fn)dx_was(me, (void *)sc_qi);
    HRESULT hr = was(me, iid, out);
    IUnknown *s = NULL;
    void *t;
    if (hr != E_NOINTERFACE || !out || !dx_one_of(iid, g_sc, 4) || FAILED(was(me, &dx_iid_sc0, (void **)&s))) return hr;
    if (!(t = dx_tear_of(s, sizeof(chain), chain_init))) { s->lpVtbl->Release(s); return E_OUTOFMEMORY; }
    *out = t;
    return S_OK;
}

/* ---- Present -------------------------------------------------------------- */
/* Tearing was asked for and is not there. (DXGI 1.1 lets flags it does not know pass, measured.) */
static UINT present_flags(const chain *c, UINT flags)
{
    return c && (c->lost & FL_TEARING) ? flags & ~DXGI_PRESENT_ALLOW_TEARING : flags;
}
static HRESULT copy_of(ID3D11Device *dev, ID3D11Resource *from, ID3D11Resource **out)
{
    static const GUID iid_tex = { 0x6f15aaf2, 0xd208, 0x4e89, { 0x9a, 0xb4, 0x48, 0x95, 0x35, 0xd3, 0x4f, 0x9c } };     /* ID3D11Texture2D */
    ID3D11Texture2D *t = NULL, *n = NULL;
    ID3D11DeviceContext *ctx = NULL;
    D3D11_TEXTURE2D_DESC d;
    HRESULT hr = from->lpVtbl->QueryInterface(from, &iid_tex, (void **)&t);
    if (FAILED(hr)) return hr;
    t->lpVtbl->GetDesc(t, &d);
    t->lpVtbl->Release(t);
    d.MiscFlags = 0;
    if (FAILED(hr = dev->lpVtbl->CreateTexture2D(dev, &d, NULL, &n))) return hr;
    dev->lpVtbl->GetImmediateContext(dev, &ctx);
    ctx->lpVtbl->CopyResource(ctx, (ID3D11Resource *)n, from);
    ctx->lpVtbl->Release(ctx);
    *out = (ID3D11Resource *)n;
    return S_OK;
}
/* A covered window's picture stays in buffer 0, where the program draws the next one: what that one scrolls comes from here. */
static void hold(chain *c)
{
    ID3D11Device *dev = NULL;
    ID3D11Resource *now = NULL;
    DX_REL(c->held);
    if (c->flip != DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL || c->turned) return;
    if (SUCCEEDED(REAL(c)->lpVtbl->GetDevice(REAL(c), &g_iid_dev, (void **)&dev)) &&
        SUCCEEDED(REAL(c)->lpVtbl->GetBuffer(REAL(c), 0, &g_iid_res, (void **)&now)) &&
        FAILED(copy_of(dev, now, &c->held))) c->held = NULL;
    DX_REL(now);
    DX_REL(dev);
}
static void presented(chain *c, HRESULT hr, UINT sync, UINT flags)
{
    if (c && !InterlockedDecrement(&c->inside) && SUCCEEDED(hr) && !(flags & DXGI_PRESENT_TEST)) {
        UINT n = c->count;
        /* (DXGI_STATUS_OCCLUDED: nothing was shown, not counted, and buffer 0 is still the same one; measured) */
        REAL(c)->lpVtbl->GetLastPresentCount(REAL(c), &n);
        c->shown = TRUE;
        c->turned = n != c->count;
        c->count = n;
        hold(c);
        if (c->frames) dx_frames_shown(c->frames, REAL(c), hr == S_OK ? sync : 0, c->no_blank);     /* (0 also: the window is covered) */
    }
}
/* Without a graphics driver there is no vertical blank to wait for. Vista's DXGI takes the refresh rate that the VGA
 * driver reports, 1 ("the default"), for 1 Hz: a program that draws with SyncInterval 1 shows a picture
 * a second. 7's does not wait at all, and the program takes a whole processor (both measured). Windows 8 shows them
 * at the usual pace; so it is done here, for a screen of 60 Hz. */
static UINT blank_due(chain *c, UINT sync, UINT flags)
{
    DWORD now, wait;
    if (!c || !c->no_blank || !sync || (flags & DXGI_PRESENT_TEST)) return sync;
    if (sync > 4) return sync;                      /* (refused) */
    now = GetTickCount();
    if ((LONG)(c->due - now) < -100 || (LONG)(c->due - now) > 100) c->due = now;
    wait = c->due - now;
    c->due += sync * 50 / 3;
    if ((LONG)wait > 0) Sleep(wait);
    return 0;
}
typedef HRESULT (STDMETHODCALLTYPE *present_fn)(IDXGISwapChain *, UINT, UINT);
static HRESULT STDMETHODCALLTYPE sc_present(IDXGISwapChain *me, UINT sync, UINT flags)
{
    chain *c = (chain *)dx_find(me);
    HRESULT hr;
    if (c) InterlockedIncrement(&c->inside);
    hr = ((present_fn)dx_was(me, (void *)sc_present))(me, blank_due(c, sync, flags), present_flags(c, flags));
    presented(c, hr, sync, flags);
    return hr;
}

static void copy_rects(ID3D11DeviceContext *ctx, ID3D11Resource *to, ID3D11Resource *from, HRGN rg, LONG dx, LONG dy)
{
    DWORD n = GetRegionData(rg, 0, NULL), i;
    RGNDATA *d = n ? dx_zalloc(n) : NULL;
    if (d && GetRegionData(rg, n, d)) {
        const RECT *r = (const RECT *)d->Buffer;
        for (i = 0; i < d->rdh.nCount; i++) {
            D3D11_BOX b = { (UINT)(r[i].left - dx), (UINT)(r[i].top - dy), 0, (UINT)(r[i].right - dx), (UINT)(r[i].bottom - dy), 1 };
            ctx->lpVtbl->CopySubresourceRegion(ctx, to, 0, (UINT)r[i].left, (UINT)r[i].top, 0, from, 0, &b);
        }
    }
    dx_free(d);
}
/* Present1 with a part of the picture. The program drew only the dirty rectangles; Windows 8 fills in the rest of
 * the back buffer from the picture before, moved within the scroll rectangle ("Enhancing presentation
 * with the flip model, dirty rectangles, and scrolled areas"). A chain that copies knows no scrolling, and before
 * DXGI 1.2 no rectangles: so the back buffer is filled in here, and all of it is shown.
 * Buffers of a SEQUENTIAL chain take turns as in the flip model: the last one is the picture before
 * (measured with the dxgi.dll of Vista, 7 and KB2670838). */
static HRESULT whole_picture(chain *c, const DXGI_PRESENT_PARAMETERS *pp)
{
    DXGI_SWAP_CHAIN_DESC d;
    ID3D11Device *dev = NULL;
    ID3D11DeviceContext *ctx = NULL;
    ID3D11Resource *now = NULL, *last = NULL;
    HRGN rest = NULL, one = NULL, moved = NULL;
    HRESULT hr = REAL(c)->lpVtbl->GetDesc(REAL(c), &d);
    LONG w, h;
    UINT i;
    if (FAILED(hr)) return hr;
    if (!c->shown) return pp->pScrollRect ? DXE_INVALID_CALL : S_OK;                          /* (nothing before it) */
    if (d.BufferCount < 2 || !c->turned) {          /* it is in the buffer still, under what the program has drawn */
        if (!pp->pScrollRect) return S_OK;
        if (d.BufferCount < 2 || !c->held) return DXE_INVALID_CALL;
    }
    w = (LONG)d.BufferDesc.Width;
    h = (LONG)d.BufferDesc.Height;
    hr = REAL(c)->lpVtbl->GetDevice(REAL(c), &g_iid_dev, (void **)&dev);                       /* (Direct3D 10: E_NOINTERFACE) */
    if (SUCCEEDED(hr)) hr = REAL(c)->lpVtbl->GetBuffer(REAL(c), 0, &g_iid_res, (void **)&now);
    if (SUCCEEDED(hr) && !c->turned) {
        last = c->held;
        last->lpVtbl->AddRef(last);
    } else if (SUCCEEDED(hr)) hr = REAL(c)->lpVtbl->GetBuffer(REAL(c), d.BufferCount - 1, &g_iid_res, (void **)&last);
    if (SUCCEEDED(hr)) {
        dev->lpVtbl->GetImmediateContext(dev, &ctx);
        rest = CreateRectRgn(0, 0, w, h);
        one = CreateRectRgn(0, 0, 0, 0);
        for (i = 0; i < pp->DirtyRectsCount; i++) {
            const RECT *r = &pp->pDirtyRects[i];
            SetRectRgn(one, r->left, r->top, r->right, r->bottom);
            CombineRgn(rest, rest, one, RGN_DIFF);
        }
        if (pp->pScrollRect) {
            const RECT *r = pp->pScrollRect;
            LONG dx = pp->pScrollOffset ? pp->pScrollOffset->x : 0, dy = pp->pScrollOffset ? pp->pScrollOffset->y : 0;
            moved = CreateRectRgn(r->left, r->top, r->right, r->bottom);
            CombineRgn(moved, moved, rest, RGN_AND);
            CombineRgn(rest, rest, moved, RGN_DIFF);
            SetRectRgn(one, dx, dy, w + dx, h + dy);                /* (what comes from outside the picture: nothing) */
            CombineRgn(moved, moved, one, RGN_AND);
            copy_rects(ctx, now, last, moved, dx, dy);
            DeleteObject(moved);
        }
        copy_rects(ctx, now, last, rest, 0, 0);
        DeleteObject(rest);
        DeleteObject(one);
    }
    DX_REL(now); DX_REL(last); DX_REL(ctx); DX_REL(dev);
    return hr;
}
static BOOL parts(const DXGI_PRESENT_PARAMETERS *pp) { return pp && (pp->DirtyRectsCount || pp->pScrollRect); }

typedef HRESULT (STDMETHODCALLTYPE *present1_fn)(IDXGISwapChain1 *, UINT, UINT, const DXGI_PRESENT_PARAMETERS *);
static HRESULT STDMETHODCALLTYPE sc_present1(IDXGISwapChain1 *me, UINT sync, UINT flags, const DXGI_PRESENT_PARAMETERS *pp)
{
    chain *c = (chain *)dx_find(me);
    static const DXGI_PRESENT_PARAMETERS all;
    HRESULT hr;
    if (pp && pp->DirtyRectsCount && !pp->pDirtyRects) return DXGI_ERROR_INVALID_CALL;
    if (pp && pp->pScrollRect && c && c->flip == DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL) {
        if (FAILED(hr = whole_picture(c, pp))) return hr;
        pp = &all;
    }
    if (c) InterlockedIncrement(&c->inside);
    hr = ((present1_fn)dx_was(me, (void *)sc_present1))(me, blank_due(c, sync, flags), present_flags(c, flags), pp);
    presented(c, hr, sync, flags);
    return hr;
}

/* ---- The other methods with a difference ---------------------------------- */
typedef HRESULT (STDMETHODCALLTYPE *desc_fn)(IDXGISwapChain *, DXGI_SWAP_CHAIN_DESC *);
static HRESULT STDMETHODCALLTYPE sc_desc(IDXGISwapChain *me, DXGI_SWAP_CHAIN_DESC *d)
{
    HRESULT hr = ((desc_fn)dx_was(me, (void *)sc_desc))(me, d);
    chain *c = SUCCEEDED(hr) && d ? (chain *)dx_find(me) : NULL;
    if (c) d->Flags |= c->lost & FL_WAITABLE;       /* it has one (frames.c) */
    return hr;
}
typedef HRESULT (STDMETHODCALLTYPE *desc1_fn)(IDXGISwapChain1 *, DXGI_SWAP_CHAIN_DESC1 *);
static HRESULT STDMETHODCALLTYPE sc_desc1(IDXGISwapChain1 *me, DXGI_SWAP_CHAIN_DESC1 *d)
{
    HRESULT hr = ((desc1_fn)dx_was(me, (void *)sc_desc1))(me, d);
    chain *c = SUCCEEDED(hr) && d ? (chain *)dx_find(me) : NULL;
    if (c) d->Flags |= c->lost & FL_WAITABLE;
    return hr;
}
typedef HRESULT (STDMETHODCALLTYPE *resize_fn)(IDXGISwapChain *, UINT, UINT, UINT, DXGI_FORMAT, UINT);
static HRESULT STDMETHODCALLTYPE sc_resize(IDXGISwapChain *me, UINT n, UINT w, UINT h, DXGI_FORMAT f, UINT flags)
{
    chain *c = (chain *)dx_find(me);
    HRESULT hr = ((resize_fn)dx_was(me, (void *)sc_resize))(me, n, w, h, f, c ? flags & ~c->lost : flags);
    if (c && SUCCEEDED(hr)) { c->shown = FALSE; DX_REL(c->held); }
    return hr;
}

/* Every chain gets the newer interfaces. The other entries are changed when the first chain is made
 * that needs it, not before: tools that draw into games (OBS's game capture, frame counters) read where Present and
 * ResizeBuffers are from the table and take that for a place in dxgi.dll. */
HRESULT dx_chain_made(IDXGISwapChain *sc, UINT lost, UINT flip, BOOL no_card)
{
    IDXGISwapChain1 *s1 = NULL;
    chain *c;
    if (!dx_hook_qi(sc, (void *)sc_qi)) return lost || flip ? DXE_UNSUPPORTED : S_OK;       /* (S_OK: it is what Windows made, no more) */
    if (FAILED(((dx_qi_fn)dx_was(sc, (void *)sc_qi))(sc, &g_sc[0], (void **)&s1))) s1 = NULL;
    if (!lost && !flip && !no_card) {
        DXGI_SWAP_CHAIN_DESC d;
        /* (Present1 is made here then, and has to know when there is a picture before: whole_picture) */
        BOOL parts_here = !s1 && SUCCEEDED(sc->lpVtbl->GetDesc(sc, &d)) && d.SwapEffect == DXGI_SWAP_EFFECT_SEQUENTIAL && d.BufferCount >= 2;
        if (!parts_here) { DX_REL(s1); return S_OK; }
    }
    if (s1) {
        dx_hook(s1, 18, (void *)sc_desc1);
        dx_hook(s1, 22, (void *)sc_present1);
        s1->lpVtbl->Release(s1);
    }
    dx_hook(sc, 8, (void *)sc_present);
    dx_hook(sc, 12, (void *)sc_desc);
    dx_hook(sc, 13, (void *)sc_resize);
    if (!(c = (chain *)dx_tear_of(sc, sizeof(chain), chain_init))) return E_OUTOFMEMORY;
    c->lost = lost;
    c->flip = flip;
    c->no_blank = no_card;
    return S_OK;
}

/* ---- IDXGISwapChain1 (Vista, 7 without KB2670838); Windows' own elsewhere -- */
DX_GO_ON(3) DX_GO_ON(4) DX_GO_ON(5) DX_GO_ON(6) DX_GO_ON(7) DX_GO_ON(8) DX_GO_ON(9) DX_GO_ON(10) DX_GO_ON(11) DX_GO_ON(12)
DX_GO_ON(13) DX_GO_ON(14) DX_GO_ON(15) DX_GO_ON(16) DX_GO_ON(17)

static HRESULT STDMETHODCALLTYPE c_desc1(chain *c, DXGI_SWAP_CHAIN_DESC1 *d)
{
    DXGI_SWAP_CHAIN_DESC d0;
    HRESULT hr;
    if (c->s1) return c->s1->lpVtbl->GetDesc1(c->s1, d);
    if (!d) return DXE_INVALID_CALL;
    hr = REAL(c)->lpVtbl->GetDesc(REAL(c), &d0);
    if (FAILED(hr)) return hr;
    d->Width = d0.BufferDesc.Width;
    d->Height = d0.BufferDesc.Height;
    d->Format = d0.BufferDesc.Format;
    d->Stereo = FALSE;
    d->SampleDesc = d0.SampleDesc;
    d->BufferUsage = d0.BufferUsage;
    d->BufferCount = d0.BufferCount;
    d->Scaling = DXGI_SCALING_STRETCH;
    d->SwapEffect = d0.SwapEffect;
    d->AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    d->Flags = d0.Flags;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE c_fulldesc(chain *c, DXGI_SWAP_CHAIN_FULLSCREEN_DESC *d)
{
    DXGI_SWAP_CHAIN_DESC d0;
    HRESULT hr;
    if (c->s1) return c->s1->lpVtbl->GetFullscreenDesc(c->s1, d);
    if (!d) return DXE_INVALID_CALL;
    hr = REAL(c)->lpVtbl->GetDesc(REAL(c), &d0);
    if (FAILED(hr)) return hr;
    d->RefreshRate = d0.BufferDesc.RefreshRate;
    d->ScanlineOrdering = d0.BufferDesc.ScanlineOrdering;
    d->Scaling = d0.BufferDesc.Scaling;
    d->Windowed = d0.Windowed;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE c_hwnd(chain *c, HWND *h)
{
    DXGI_SWAP_CHAIN_DESC d0;
    HRESULT hr;
    if (c->s1) return c->s1->lpVtbl->GetHwnd(c->s1, h);
    if (!h) return DXE_INVALID_CALL;
    hr = REAL(c)->lpVtbl->GetDesc(REAL(c), &d0);
    if (SUCCEEDED(hr)) *h = d0.OutputWindow;
    return hr;
}
static HRESULT STDMETHODCALLTYPE c_corewnd(chain *c, REFIID iid, void **out)
{
    if (c->s1) return c->s1->lpVtbl->GetCoreWindow(c->s1, iid, out);
    if (out) *out = NULL;
    return DXE_INVALID_CALL;                        /* "not associated with a CoreWindow object" */
}
static HRESULT STDMETHODCALLTYPE c_present1(chain *c, UINT sync, UINT flags, const DXGI_PRESENT_PARAMETERS *pp)
{
    DXGI_SWAP_CHAIN_DESC d;
    HRESULT hr;
    if (c->s1) return c->s1->lpVtbl->Present1(c->s1, sync, flags, pp);
    if (!pp) return DXE_INVALID_CALL;
    if (parts(pp)) {
        if (FAILED(hr = REAL(c)->lpVtbl->GetDesc(REAL(c), &d))) return hr;
        /* no parts where pictures are not kept, no scrolling where the program asked for copying (DXGI_PRESENT_PARAMETERS) */
        if ((d.SwapEffect == DXGI_SWAP_EFFECT_DISCARD && !c->flip) || (pp->pScrollRect && !c->flip) || (pp->DirtyRectsCount && !pp->pDirtyRects))
            return DXE_INVALID_CALL;
        /* (FLIP_DISCARD keeps nothing: the program has drawn all of it, and the rectangles are advice) */
        if (d.SwapEffect != DXGI_SWAP_EFFECT_DISCARD && FAILED(hr = whole_picture(c, pp))) return hr;
        if (d.SwapEffect == DXGI_SWAP_EFFECT_DISCARD && pp->pScrollRect) return DXE_INVALID_CALL;
    }
    return REAL(c)->lpVtbl->Present(REAL(c), sync, flags);              /* = sc_present */
}
static BOOL STDMETHODCALLTYPE c_mono(chain *c) { return c->s1 ? c->s1->lpVtbl->IsTemporaryMonoSupported(c->s1) : FALSE; }
static HRESULT STDMETHODCALLTYPE c_only(chain *c, IDXGIOutput **out)
{
    if (c->s1) return c->s1->lpVtbl->GetRestrictToOutput(c->s1, out);
    if (!out) return E_INVALIDARG;
    *out = NULL;                                    /* (f_hwnd takes none) */
    return S_OK;
}
/* the colour round a picture that is not stretched: kept, without effect, as on 7 with KB2670838 */
static HRESULT STDMETHODCALLTYPE c_setback(chain *c, const DXGI_RGBA *col)
{
    if (c->s1) return c->s1->lpVtbl->SetBackgroundColor(c->s1, col);
    if (!col) return E_INVALIDARG;
    c->back = *col;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE c_getback(chain *c, DXGI_RGBA *col)
{
    if (c->s1) return c->s1->lpVtbl->GetBackgroundColor(c->s1, col);
    if (!col) return E_INVALIDARG;
    *col = c->back;
    return S_OK;
}
/* "DXGI_ERROR_INVALID_CALL if the swap chain is bitblt model" */
static HRESULT STDMETHODCALLTYPE c_setrot(chain *c, DXGI_MODE_ROTATION r) { return c->s1 ? c->s1->lpVtbl->SetRotation(c->s1, r) : DXE_INVALID_CALL; }
static HRESULT STDMETHODCALLTYPE c_getrot(chain *c, DXGI_MODE_ROTATION *r) { return c->s1 ? c->s1->lpVtbl->GetRotation(c->s1, r) : DXE_INVALID_CALL; }

/* ---- IDXGISwapChain2 (before 8.1) ----------------------------------------- */
static HRESULT STDMETHODCALLTYPE c_getsize(chain *c, UINT *w, UINT *h)
{
    DXGI_SWAP_CHAIN_DESC d;
    HRESULT hr;
    if (c->s2) return c->s2->lpVtbl->GetSourceSize(c->s2, w, h);
    if (!w || !h) return E_INVALIDARG;
    if (FAILED(hr = REAL(c)->lpVtbl->GetDesc(REAL(c), &d))) return hr;
    *w = d.BufferDesc.Width;
    *h = d.BufferDesc.Height;
    return S_OK;
}
/* showing a corner of the back buffer: only all of it, here */
static HRESULT STDMETHODCALLTYPE c_setsize(chain *c, UINT w, UINT h)
{
    UINT bw, bh;
    HRESULT hr;
    if (c->s2) return c->s2->lpVtbl->SetSourceSize(c->s2, w, h);
    if (FAILED(hr = c_getsize(c, &bw, &bh))) return hr;
    if (!w || !h || w > bw || h > bh) return E_INVALIDARG;
    return w == bw && h == bh ? S_OK : DXE_UNSUPPORTED;
}
/* The waitable object: Windows' (8.1), or the one made here for a chain that was asked for with one. As 8.1's:
 * 1 to 16 frames; a higher number lets more frames start at once, a lower one is only noted. */
static HRESULT STDMETHODCALLTYPE c_setlat(chain *c, UINT n)
{
    if (c->s2 && !(c->lost & FL_WAITABLE)) return c->s2->lpVtbl->SetMaximumFrameLatency(c->s2, n);
    if (!(c->lost & FL_WAITABLE) || !n || n > 16) return DXE_INVALID_CALL;
    if (c->frames && n > c->latency) dx_frames_more(c->frames, n - c->latency);
    c->latency = n;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE c_getlat(chain *c, UINT *n)
{
    if (c->s2 && !(c->lost & FL_WAITABLE)) return c->s2->lpVtbl->GetMaximumFrameLatency(c->s2, n);
    if (!(c->lost & FL_WAITABLE) || !n) return DXE_INVALID_CALL;
    *n = c->latency;
    return S_OK;
}
static HANDLE STDMETHODCALLTYPE c_waitable(chain *c)
{
    dx_frames *f;
    if (c->s2 && !(c->lost & FL_WAITABLE)) return c->s2->lpVtbl->GetFrameLatencyWaitableObject(c->s2);
    if (!(c->lost & FL_WAITABLE)) return NULL;
    if (!c->frames && (f = dx_frames_new(c->latency)) &&
        InterlockedCompareExchangePointer((void *volatile *)&c->frames, f, NULL)) dx_frames_end(f);
    return c->frames ? dx_frames_handle(c->frames) : NULL;
}
/* "DXGI_ERROR_INVALID_CALL if the method is called on a swap chain that was not created with CreateSwapChainForComposition" */
static HRESULT STDMETHODCALLTYPE c_setmat(chain *c, const DXGI_MATRIX_3X2_F *m) { return c->s2 ? c->s2->lpVtbl->SetMatrixTransform(c->s2, m) : DXE_INVALID_CALL; }
static HRESULT STDMETHODCALLTYPE c_getmat(chain *c, DXGI_MATRIX_3X2_F *m) { return c->s2 ? c->s2->lpVtbl->GetMatrixTransform(c->s2, m) : DXE_INVALID_CALL; }

/* ---- IDXGISwapChain3 and 4 (Windows 10: here for all) --------------------- */
static UINT STDMETHODCALLTYPE c_index(chain *c)
{
    DXGI_SWAP_CHAIN_DESC d;
    UINT n;
    if (FAILED(REAL(c)->lpVtbl->GetDesc(REAL(c), &d)) || (d.SwapEffect == DXGI_SWAP_EFFECT_DISCARD && !c->flip) || !d.BufferCount ||
        FAILED(REAL(c)->lpVtbl->GetLastPresentCount(REAL(c), &n))) return 0;
    return n % d.BufferCount;
}
/* sRGB is all the desktop of these Windows shows */
static HRESULT STDMETHODCALLTYPE c_chkspace(chain *c, DXGI_COLOR_SPACE_TYPE s, UINT *can)
{
    if (!can) return E_INVALIDARG;
    *can = s == DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709 ? DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT : 0;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE c_setspace(chain *c, DXGI_COLOR_SPACE_TYPE s) { return s == DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709 ? S_OK : DXE_UNSUPPORTED; }
/* its two last arguments are for Direct3D 12 */
static HRESULT STDMETHODCALLTYPE c_resize1(chain *c, UINT n, UINT w, UINT h, DXGI_FORMAT f, UINT flags, const UINT *nodes, IUnknown *const *queues)
    { return queues ? DXE_INVALID_CALL : REAL(c)->lpVtbl->ResizeBuffers(REAL(c), n, w, h, f, flags); }
static HRESULT STDMETHODCALLTYPE c_hdr(chain *c, DXGI_HDR_METADATA_TYPE t, UINT size, void *d) { return t == DXGI_HDR_METADATA_TYPE_NONE ? S_OK : DXE_UNSUPPORTED; }

static const void *const g_sc_vt[41] = {
    (void *)dx_tear_qi, (void *)dx_tear_addref, (void *)dx_tear_release,
    (void *)go_on_3, (void *)go_on_4, (void *)go_on_5, (void *)go_on_6, (void *)go_on_7,     /* IDXGIObject, GetDevice */
    (void *)go_on_8, (void *)go_on_9, (void *)go_on_10, (void *)go_on_11, (void *)go_on_12,  /* Present .. GetDesc */
    (void *)go_on_13, (void *)go_on_14, (void *)go_on_15, (void *)go_on_16, (void *)go_on_17,
    (void *)c_desc1, (void *)c_fulldesc, (void *)c_hwnd, (void *)c_corewnd, (void *)c_present1,
    (void *)c_mono, (void *)c_only, (void *)c_setback, (void *)c_getback, (void *)c_setrot, (void *)c_getrot,
    (void *)c_setsize, (void *)c_getsize, (void *)c_setlat, (void *)c_getlat, (void *)c_waitable, (void *)c_setmat, (void *)c_getmat,
    (void *)c_index, (void *)c_chkspace, (void *)c_setspace, (void *)c_resize1, (void *)c_hdr
};
