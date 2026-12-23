/* tree.c - DirectComposition's visual tree on Vista and 7.
 *
 * Windows 8 composes a tree of visuals in the Desktop Window Manager. Here a
 * window shows one picture: the swap chain (CreateSwapChainForComposition,
 * src/dxvx/compchain.c) of the one visual in its tree that has a content, moved by the
 * offsets on its way down and cut to the clip rectangles. That is all of
 * DirectComposition that gpui (Discord's Phoenix client, Zed) and Qt 6 use when
 * they get a device of version 1:
 *     CreateTargetForHwnd, CreateVisual, SetContent, SetRoot, Commit.
 *
 * What cannot be drawn is refused, with DXGI_ERROR_UNSUPPORTED and a line in
 * the trace: surfaces, transforms, effects, animations, and, at Commit, two
 * pictures in one window. Only IDCompositionDevice is offered: a program that finds
 * IDCompositionDevice2 or 3 goes on to use them (Phoenix: "video layers").
 *
 * Errors are Windows 8's own (dcomp.dll 6.2.9200.16384, CDevice::HRESULTFromNTSTATUS). */
#include "../common/vx.h"
#include "../common/compchain.h"
#include "tree.h"
#include <d3d11.h>
#include <dcomp.h>
#include <dwmapi.h>

#define UNSUPPORTED ((HRESULT)0x887A0004L)
#define COMPOSED    ((HRESULT)0x88980800L)           /* DCOMPOSITION_ERROR_WINDOW_ALREADY_COMPOSED */

static const GUID iid_unk    = { 0x00000000, 0x0000, 0x0000, { 0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
static const GUID iid_device = { 0xc37ea93a, 0xe7aa, 0x450d, { 0xb1, 0x6f, 0x97, 0x46, 0xcb, 0x04, 0x07, 0xf3 } };
static const GUID iid_target = { 0xeacdd04c, 0x117e, 0x4e17, { 0x88, 0xf4, 0xd1, 0xb1, 0x2b, 0x0e, 0x3d, 0x89 } };
static const GUID iid_visual = { 0x4d93059d, 0x097b, 0x4651, { 0x9a, 0x60, 0xf0, 0xf2, 0x51, 0x16, 0xe2, 0xf3 } };
static const GUID iid_dev11  = { 0xdb6f6ddb, 0xac77, 0x4e88, { 0x82, 0x53, 0x81, 0x9d, 0xf9, 0xbb, 0xf1, 0x40 } };

typedef struct visual {
    const IDCompositionVisualVtbl *vt;
    LONG refs;
    struct visual *up, *first, *next;  /* children from the lowest to the highest; a parent holds them */
    BOOL root;                         /* of a target */
    VxCompChain *content;
    float x, y;
    D2D_RECT_F clip;
    BOOL clipped;
} visual;

typedef struct {
    const IDCompositionDeviceVtbl *vt;
    LONG refs;
    IUnknown *rendering;
} device;

typedef struct target {
    const IDCompositionTargetVtbl *vt;
    LONG refs;
    device *dev;                       /* held */
    HWND hwnd;
    BOOL topmost;
    visual *root;
    VxCompChain *shown;                /* what Commit put into the window */
    LONG commit;                       /* the last Commit that has looked at it */
    struct target *next;
} target;

/* All trees and the list of targets. Never held while a chain is called: that can
 * send messages to the window, and its procedure may come back here. */
static SRWLOCK g_lock = SRWLOCK_INIT;
static target *g_targets;
static LONG g_commits;
#define LOCK   AcquireSRWLockExclusive(&g_lock)
#define UNLOCK ReleaseSRWLockExclusive(&g_lock)

static void *zalloc(SIZE_T n) { return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n); }

static HRESULT no(void *out, const char *what)
{
    if (out) *(void **)out = NULL;
    if (vx_tracing) vx_trace(what);
    return UNSUPPORTED;
}
#define NO(out, what) no(out, "DirectComposition: " what " is not here")

/* ---- visuals ------------------------------------------------------------------- */
static const IDCompositionVisualVtbl g_visual_vt;
static visual *own_visual(IDCompositionVisual *p) { return p && p->lpVtbl == &g_visual_vt ? (visual *)p : NULL; }

static HRESULT STDMETHODCALLTYPE v_QueryInterface(IDCompositionVisual *p, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!IsEqualGUID(iid, &iid_unk) && !IsEqualGUID(iid, &iid_visual)) return E_NOINTERFACE;
    InterlockedIncrement(&((visual *)p)->refs);
    *out = p;
    return S_OK;
}
static ULONG STDMETHODCALLTYPE v_AddRef(IDCompositionVisual *p) { return (ULONG)InterlockedIncrement(&((visual *)p)->refs); }
static ULONG STDMETHODCALLTYPE v_Release(IDCompositionVisual *p)
{
    visual *v = (visual *)p, *c;
    LONG n = InterlockedDecrement(&v->refs);
    if (!n) {
        while ((c = v->first)) {
            LOCK;
            v->first = c->next;
            c->next = c->up = NULL;
            UNLOCK;
            v_Release((IDCompositionVisual *)c);
        }
        if (v->content) v->content->lpVtbl->Release(v->content);
        HeapFree(GetProcessHeap(), 0, v);
    }
    return (ULONG)n;
}
static HRESULT STDMETHODCALLTYPE v_SetOffsetX(IDCompositionVisual *p, float x) { ((visual *)p)->x = x; return S_OK; }
static HRESULT STDMETHODCALLTYPE v_SetOffsetY(IDCompositionVisual *p, float y) { ((visual *)p)->y = y; return S_OK; }
static HRESULT STDMETHODCALLTYPE v_SetOffsetXAnim(IDCompositionVisual *p, IDCompositionAnimation *a) { return a ? NO(NULL, "an animated offset") : E_INVALIDARG; }
static HRESULT STDMETHODCALLTYPE v_SetOffsetYAnim(IDCompositionVisual *p, IDCompositionAnimation *a) { return a ? NO(NULL, "an animated offset") : E_INVALIDARG; }
static HRESULT STDMETHODCALLTYPE v_SetTransformObj(IDCompositionVisual *p, IDCompositionTransform *t) { return t ? NO(NULL, "a transform") : S_OK; }
static HRESULT STDMETHODCALLTYPE v_SetTransform(IDCompositionVisual *p, const D2D_MATRIX_3X2_F *m)
{
    if (!m) return E_INVALIDARG;
    return m->_11 == 1.0f && m->_22 == 1.0f && !m->_12 && !m->_21 && !m->_31 && !m->_32 ? S_OK : NO(NULL, "a transform");
}
static HRESULT STDMETHODCALLTYPE v_SetTransformParent(IDCompositionVisual *p, IDCompositionVisual *o) { return o ? NO(NULL, "a transform parent") : S_OK; }
static HRESULT STDMETHODCALLTYPE v_SetEffect(IDCompositionVisual *p, IDCompositionEffect *e) { return e ? NO(NULL, "an effect") : S_OK; }
/* How a scaled or turned picture is smoothed, and its edges: one that is only
 * moved by whole pixels looks the same with every value. */
static HRESULT STDMETHODCALLTYPE v_SetBitmapInterpolationMode(IDCompositionVisual *p, enum DCOMPOSITION_BITMAP_INTERPOLATION_MODE m) { return S_OK; }
static HRESULT STDMETHODCALLTYPE v_SetBorderMode(IDCompositionVisual *p, enum DCOMPOSITION_BORDER_MODE m) { return S_OK; }
static HRESULT STDMETHODCALLTYPE v_SetClipObj(IDCompositionVisual *p, IDCompositionClip *c)
{
    if (c) return NO(NULL, "a clip object");
    ((visual *)p)->clipped = FALSE;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE v_SetClip(IDCompositionVisual *p, const D2D_RECT_F *r)
{
    visual *v = (visual *)p;
    if (!r) return E_INVALIDARG;
    LOCK;
    v->clip = *r;
    v->clipped = TRUE;
    UNLOCK;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE v_SetContent(IDCompositionVisual *p, IUnknown *content)
{
    visual *v = (visual *)p;
    VxCompChain *c = NULL, *was;
    if (content && FAILED(content->lpVtbl->QueryInterface(content, &IID_VxCompChain, (void **)&c))) {
        VX_TRACE("DirectComposition: SetContent with something that is not a composition swap chain");
        return E_INVALIDARG;
    }
    LOCK;
    was = v->content;
    v->content = c;
    UNLOCK;
    if (was) was->lpVtbl->Release(was);
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE v_AddVisual(IDCompositionVisual *p, IDCompositionVisual *child, BOOL above, IDCompositionVisual *ref)
{
    visual *v = (visual *)p, *c = own_visual(child), *r = own_visual(ref), *u, **at;
    HRESULT hr = E_INVALIDARG;
    if (!c || (ref && !r)) return E_INVALIDARG;
    LOCK;
    u = v;
    while (u && u != c) u = u->up;                   /* not into itself */
    if (!u && !c->up && !c->root && (!r || r->up == v)) {
        /* "If insertAbove is TRUE, the new child visual is above no sibling, therefore it
         * is rendered below all of its siblings" and the other way round (Microsoft
         * Learn, for no reference visual) */
        at = &v->first;
        while (*at && (r ? *at != r : !above)) at = &(*at)->next;
        if (r && above) at = &r->next;
        c->next = *at;
        *at = c;
        c->up = v;
        InterlockedIncrement(&c->refs);
        hr = S_OK;
    }
    UNLOCK;
    return hr;
}
static BOOL take_out(visual *v, visual *c)           /* (g_lock held) */
{
    visual **at;
    for (at = &v->first; *at && *at != c; at = &(*at)->next) ;
    if (!*at) return FALSE;
    *at = c->next;
    c->next = c->up = NULL;
    return TRUE;
}
static HRESULT STDMETHODCALLTYPE v_RemoveVisual(IDCompositionVisual *p, IDCompositionVisual *child)
{
    visual *c = own_visual(child);
    BOOL had;
    if (!c) return E_INVALIDARG;
    LOCK;
    had = take_out((visual *)p, c);
    UNLOCK;
    if (!had) return E_INVALIDARG;
    v_Release(child);
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE v_RemoveAllVisuals(IDCompositionVisual *p)
{
    visual *v = (visual *)p, *c;
    for (;;) {
        LOCK;
        if ((c = v->first)) take_out(v, c);
        UNLOCK;
        if (!c) return S_OK;
        v_Release((IDCompositionVisual *)c);
    }
}
static HRESULT STDMETHODCALLTYPE v_SetCompositeMode(IDCompositionVisual *p, enum DCOMPOSITION_COMPOSITE_MODE m)
    { return m == DCOMPOSITION_COMPOSITE_MODE_SOURCE_OVER || m == DCOMPOSITION_COMPOSITE_MODE_INHERIT ? S_OK : NO(NULL, "that composite mode"); }

/* (of two methods with one name the later one comes first in the table: dcomp.h) */
static const IDCompositionVisualVtbl g_visual_vt = {
    v_QueryInterface, v_AddRef, v_Release,
    v_SetOffsetXAnim, v_SetOffsetX, v_SetOffsetYAnim, v_SetOffsetY, v_SetTransformObj, v_SetTransform,
    v_SetTransformParent, v_SetEffect, v_SetBitmapInterpolationMode, v_SetBorderMode, v_SetClipObj, v_SetClip,
    v_SetContent, v_AddVisual, v_RemoveVisual, v_RemoveAllVisuals, v_SetCompositeMode
};

/* ---- Commit ---------------------------------------------------------------------- */
typedef struct { VxCompChain *chain; int n; float x, y; float l, t, r, b; BOOL clipped; } picture;

static void look(const visual *v, picture at, picture *found)
{
    const visual *c;
    at.x += v->x;
    at.y += v->y;
    if (v->clipped) {
        float l = at.x + v->clip.left, t = at.y + v->clip.top, r = at.x + v->clip.right, b = at.y + v->clip.bottom;
        if (!at.clipped || l > at.l) at.l = l;
        if (!at.clipped || t > at.t) at.t = t;
        if (!at.clipped || r < at.r) at.r = r;
        if (!at.clipped || b < at.b) at.b = b;
        at.clipped = TRUE;
    }
    if (v->content) {
        at.chain = v->content;
        at.n = found->n + 1;
        *found = at;
    }
    for (c = v->first; c; c = c->next) look(c, at, found);
}

static LONG whole(float f)
{
    if (f > 1e6f) return 1000000;
    if (f < -1e6f) return -1000000;
    return f < 0 ? -(LONG)(0.5f - f) : (LONG)(f + 0.5f);
}

static void unshow(VxCompChain *c, HWND hwnd, BOOL repaint)
{
    POINT zero = { 0, 0 };
    c->lpVtbl->Bind(c, NULL, zero, NULL);
    c->lpVtbl->Release(c);
    if (repaint && IsWindow(hwnd)) InvalidateRect(hwnd, NULL, TRUE);       /* the program's own drawing is seen again */
}

/* (a target whose last reference is gone is still in the list until t_Release
 * gets the lock: not that one) */
static BOOL hold(target *t)
{
    LONG n;
    while ((n = t->refs) > 0) if (InterlockedCompareExchange(&t->refs, n + 1, n) == n) return TRUE;
    return FALSE;
}

static ULONG STDMETHODCALLTYPE t_Release(IDCompositionTarget *p);

static HRESULT commit(device *d)
{
    HRESULT res = S_OK, hr;
    LONG turn;
    LOCK;
    turn = ++g_commits;
    UNLOCK;
    for (;;) {
        picture none, p;
        target *t, *o;
        VxCompChain *old = NULL;
        HWND hwnd;
        BOOL shared = FALSE;
        vx_memset(&none, 0, sizeof(none));
        p = none;
        LOCK;
        for (t = g_targets; t && (t->dev != d || t->commit - turn >= 0 || !hold(t)); t = t->next) ;
        if (!t) { UNLOCK; return res; }
        t->commit = turn;
        hwnd = t->hwnd;
        if (t->root) look(t->root, none, &p);
        for (o = g_targets; o; o = o->next) if (o != t && o->hwnd == hwnd && o->shown) shared = TRUE;
        if (p.n > 1 || (p.n && shared)) {
            UNLOCK;
            VX_TRACE("DirectComposition: Commit with more than one picture in a window");
            res = UNSUPPORTED;
            t_Release((IDCompositionTarget *)t);
            continue;
        }
        if (t->shown != p.chain) {
            old = t->shown;
            if ((t->shown = p.chain)) p.chain->lpVtbl->AddRef(p.chain);
        }
        if (p.chain) p.chain->lpVtbl->AddRef(p.chain);
        UNLOCK;
        if (old) unshow(old, hwnd, !p.chain);
        if (p.chain) {
            POINT at = { whole(p.x), whole(p.y) };
            RECT r = { whole(p.l), whole(p.t), whole(p.r), whole(p.b) };
            if (FAILED(hr = p.chain->lpVtbl->Bind(p.chain, hwnd, at, p.clipped ? &r : NULL))) {
                BOOL ours;
                res = hr;
                LOCK;                                /* not this target's to take away again: it may be in another window */
                if ((ours = t->shown == p.chain)) t->shown = NULL;
                UNLOCK;
                if (ours) p.chain->lpVtbl->Release(p.chain);
            }
            p.chain->lpVtbl->Release(p.chain);
        }
        t_Release((IDCompositionTarget *)t);
    }
}

/* ---- targets ---------------------------------------------------------------------- */
static ULONG device_release(device *d);

static HRESULT STDMETHODCALLTYPE t_QueryInterface(IDCompositionTarget *p, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!IsEqualGUID(iid, &iid_unk) && !IsEqualGUID(iid, &iid_target)) return E_NOINTERFACE;
    InterlockedIncrement(&((target *)p)->refs);
    *out = p;
    return S_OK;
}
static ULONG STDMETHODCALLTYPE t_AddRef(IDCompositionTarget *p) { return (ULONG)InterlockedIncrement(&((target *)p)->refs); }
static ULONG STDMETHODCALLTYPE t_Release(IDCompositionTarget *p)
{
    target *t = (target *)p, **at;
    LONG n = InterlockedDecrement(&t->refs);
    if (!n) {
        LOCK;
        for (at = &g_targets; *at != t; at = &(*at)->next) ;
        *at = t->next;
        if (t->root) t->root->root = FALSE;
        UNLOCK;
        if (t->shown) unshow(t->shown, t->hwnd, TRUE);
        if (t->root) v_Release((IDCompositionVisual *)t->root);
        device_release(t->dev);
        HeapFree(GetProcessHeap(), 0, t);
    }
    return (ULONG)n;
}
static HRESULT STDMETHODCALLTYPE t_SetRoot(IDCompositionTarget *p, IDCompositionVisual *root)
{
    target *t = (target *)p;
    visual *v = own_visual(root), *was;
    HRESULT hr = S_OK;
    if (root && !v) return E_INVALIDARG;
    LOCK;
    was = t->root;
    if (v == was) was = NULL;                                              /* (Qt sets the same one again) */
    else if (v && (v->up || v->root)) { hr = E_INVALIDARG; was = NULL; }   /* it is in another tree */
    else {
        if (was) was->root = FALSE;
        if (v) { v->root = TRUE; InterlockedIncrement(&v->refs); }
        t->root = v;
    }
    UNLOCK;
    if (was) v_Release((IDCompositionVisual *)was);
    return hr;
}
static const IDCompositionTargetVtbl g_target_vt = { t_QueryInterface, t_AddRef, t_Release, t_SetRoot };

/* ---- the device --------------------------------------------------------------------- */
static HRESULT STDMETHODCALLTYPE d_QueryInterface(IDCompositionDevice *p, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!IsEqualGUID(iid, &iid_unk) && !IsEqualGUID(iid, &iid_device)) return E_NOINTERFACE;
    InterlockedIncrement(&((device *)p)->refs);
    *out = p;
    return S_OK;
}
static ULONG STDMETHODCALLTYPE d_AddRef(IDCompositionDevice *p) { return (ULONG)InterlockedIncrement(&((device *)p)->refs); }
static ULONG device_release(device *d)
{
    LONG n = InterlockedDecrement(&d->refs);
    if (!n) {
        if (d->rendering) d->rendering->lpVtbl->Release(d->rendering);
        HeapFree(GetProcessHeap(), 0, d);
    }
    return (ULONG)n;
}
static ULONG STDMETHODCALLTYPE d_Release(IDCompositionDevice *p) { return device_release((device *)p); }
static HRESULT STDMETHODCALLTYPE d_Commit(IDCompositionDevice *p) { return commit((device *)p); }
static HRESULT STDMETHODCALLTYPE d_WaitForCommitCompletion(IDCompositionDevice *p)
{
    HRESULT (WINAPI *flush)(void) = (void *)vx_native(L"dwmapi.dll", "DwmFlush");
    if (flush) flush();                              /* (fails where the desktop is not composed: then it is done already) */
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE d_GetFrameStatistics(IDCompositionDevice *p, DCOMPOSITION_FRAME_STATISTICS *s)
{
    HRESULT (WINAPI *timing)(HWND, DWM_TIMING_INFO *) = (void *)vx_native(L"dwmapi.dll", "DwmGetCompositionTimingInfo");
    DWM_TIMING_INFO t;
    LARGE_INTEGER now, freq;
    LONGLONG next;
    volatile ULONGLONG period;                       /* (or clang makes a 64-bit division of the loop: no CRT here) */
    if (!s) return E_INVALIDARG;
    vx_memset(s, 0, sizeof(*s));
    vx_memset(&t, 0, sizeof(t));
    t.cbSize = sizeof(t);
    if (!timing || FAILED(timing(NULL, &t)) || !t.qpcRefreshPeriod) return NO(NULL, "a frame statistic without a composed desktop");
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&freq);
    next = (LONGLONG)t.qpcVBlank;
    period = t.qpcRefreshPeriod;
    if (now.QuadPart - next > freq.QuadPart) next = now.QuadPart;           /* (an old time: do not count up to now) */
    while (next <= now.QuadPart) next += (LONGLONG)period;
    s->lastFrameTime.QuadPart = (LONGLONG)t.qpcVBlank;
    s->currentCompositionRate.Numerator = t.rateCompose.uiNumerator;
    s->currentCompositionRate.Denominator = t.rateCompose.uiDenominator;
    s->currentTime = now;
    s->timeFrequency = freq;
    s->nextEstimatedFrameTime.QuadPart = next;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE d_CreateTargetForHwnd(IDCompositionDevice *p, HWND hwnd, BOOL topmost, IDCompositionTarget **out)
{
    target *t, *o;
    DWORD pid = 0;
    if (!out) return E_INVALIDARG;
    *out = NULL;
    if (!GetWindowThreadProcessId(hwnd, &pid)) return HRESULT_FROM_WIN32(ERROR_INVALID_HANDLE);
    if (pid != GetCurrentProcessId()) return E_ACCESSDENIED;
    if (!(t = zalloc(sizeof(*t)))) return E_OUTOFMEMORY;
    t->vt = &g_target_vt;
    t->refs = 1;
    t->hwnd = hwnd;
    t->topmost = topmost != FALSE;
    LOCK;
    for (o = g_targets; o && (o->hwnd != hwnd || o->topmost != t->topmost); o = o->next) ;
    if (!o) {
        t->commit = g_commits;
        t->next = g_targets;
        g_targets = t;
        d_AddRef(p);
        t->dev = (device *)p;
    }
    UNLOCK;
    if (o) { HeapFree(GetProcessHeap(), 0, t); return COMPOSED; }
    *out = (IDCompositionTarget *)t;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE d_CreateVisual(IDCompositionDevice *p, IDCompositionVisual **out)
{
    visual *v;
    if (!out) return E_INVALIDARG;
    *out = NULL;
    if (!(v = zalloc(sizeof(*v)))) return E_OUTOFMEMORY;
    v->vt = &g_visual_vt;
    v->refs = 1;
    *out = (IDCompositionVisual *)v;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE d_CheckDeviceState(IDCompositionDevice *p, BOOL *valid)
{
    IUnknown *r = ((device *)p)->rendering;
    ID3D11Device *d = NULL;
    if (!valid) return E_INVALIDARG;
    *valid = TRUE;
    if (r && SUCCEEDED(r->lpVtbl->QueryInterface(r, &iid_dev11, (void **)&d))) {
        *valid = d->lpVtbl->GetDeviceRemovedReason(d) == S_OK;
        d->lpVtbl->Release(d);
    }
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE d_CreateSurface(IDCompositionDevice *p, UINT w, UINT h, DXGI_FORMAT f, DXGI_ALPHA_MODE a, IDCompositionSurface **o) { return NO(o, "CreateSurface"); }
static HRESULT STDMETHODCALLTYPE d_CreateVirtualSurface(IDCompositionDevice *p, UINT w, UINT h, DXGI_FORMAT f, DXGI_ALPHA_MODE a, IDCompositionVirtualSurface **o) { return NO(o, "CreateVirtualSurface"); }
static HRESULT STDMETHODCALLTYPE d_CreateSurfaceFromHandle(IDCompositionDevice *p, HANDLE h, IUnknown **o) { return NO(o, "CreateSurfaceFromHandle"); }
static HRESULT STDMETHODCALLTYPE d_CreateSurfaceFromHwnd(IDCompositionDevice *p, HWND h, IUnknown **o) { return NO(o, "CreateSurfaceFromHwnd"); }
static HRESULT STDMETHODCALLTYPE d_CreateTranslateTransform(IDCompositionDevice *p, IDCompositionTranslateTransform **o) { return NO(o, "CreateTranslateTransform"); }
static HRESULT STDMETHODCALLTYPE d_CreateScaleTransform(IDCompositionDevice *p, IDCompositionScaleTransform **o) { return NO(o, "CreateScaleTransform"); }
static HRESULT STDMETHODCALLTYPE d_CreateRotateTransform(IDCompositionDevice *p, IDCompositionRotateTransform **o) { return NO(o, "CreateRotateTransform"); }
static HRESULT STDMETHODCALLTYPE d_CreateSkewTransform(IDCompositionDevice *p, IDCompositionSkewTransform **o) { return NO(o, "CreateSkewTransform"); }
static HRESULT STDMETHODCALLTYPE d_CreateMatrixTransform(IDCompositionDevice *p, IDCompositionMatrixTransform **o) { return NO(o, "CreateMatrixTransform"); }
static HRESULT STDMETHODCALLTYPE d_CreateTransformGroup(IDCompositionDevice *p, IDCompositionTransform **t, UINT n, IDCompositionTransform **o) { return NO(o, "CreateTransformGroup"); }
static HRESULT STDMETHODCALLTYPE d_CreateTranslateTransform3D(IDCompositionDevice *p, IDCompositionTranslateTransform3D **o) { return NO(o, "CreateTranslateTransform3D"); }
static HRESULT STDMETHODCALLTYPE d_CreateScaleTransform3D(IDCompositionDevice *p, IDCompositionScaleTransform3D **o) { return NO(o, "CreateScaleTransform3D"); }
static HRESULT STDMETHODCALLTYPE d_CreateRotateTransform3D(IDCompositionDevice *p, IDCompositionRotateTransform3D **o) { return NO(o, "CreateRotateTransform3D"); }
static HRESULT STDMETHODCALLTYPE d_CreateMatrixTransform3D(IDCompositionDevice *p, IDCompositionMatrixTransform3D **o) { return NO(o, "CreateMatrixTransform3D"); }
static HRESULT STDMETHODCALLTYPE d_CreateTransform3DGroup(IDCompositionDevice *p, IDCompositionTransform3D **t, UINT n, IDCompositionTransform3D **o) { return NO(o, "CreateTransform3DGroup"); }
static HRESULT STDMETHODCALLTYPE d_CreateEffectGroup(IDCompositionDevice *p, IDCompositionEffectGroup **o) { return NO(o, "CreateEffectGroup"); }
static HRESULT STDMETHODCALLTYPE d_CreateRectangleClip(IDCompositionDevice *p, IDCompositionRectangleClip **o) { return NO(o, "CreateRectangleClip"); }
static HRESULT STDMETHODCALLTYPE d_CreateAnimation(IDCompositionDevice *p, IDCompositionAnimation **o) { return NO(o, "CreateAnimation"); }

static const IDCompositionDeviceVtbl g_device_vt = {
    d_QueryInterface, d_AddRef, d_Release,
    d_Commit, d_WaitForCommitCompletion, d_GetFrameStatistics, d_CreateTargetForHwnd, d_CreateVisual,
    d_CreateSurface, d_CreateVirtualSurface, d_CreateSurfaceFromHandle, d_CreateSurfaceFromHwnd,
    d_CreateTranslateTransform, d_CreateScaleTransform, d_CreateRotateTransform, d_CreateSkewTransform, d_CreateMatrixTransform,
    d_CreateTransformGroup, d_CreateTranslateTransform3D, d_CreateScaleTransform3D, d_CreateRotateTransform3D,
    d_CreateMatrixTransform3D, d_CreateTransform3DGroup, d_CreateEffectGroup, d_CreateRectangleClip, d_CreateAnimation,
    d_CheckDeviceState
};

HRESULT tree_device(IUnknown *rendering, REFIID iid, void **out)
{
    device *d = zalloc(sizeof(*d));
    HRESULT hr;
    if (!d) return E_OUTOFMEMORY;
    d->vt = &g_device_vt;
    d->refs = 1;
    if ((d->rendering = rendering)) rendering->lpVtbl->AddRef(rendering);
    hr = d_QueryInterface((IDCompositionDevice *)d, iid, out);
    device_release(d);
    return hr;
}
