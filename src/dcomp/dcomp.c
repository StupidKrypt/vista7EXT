/* dcomp.dll / dcvx.dll - DirectComposition for Vista, 7, 8 and 8.1.
 *
 * - Default mode: returns DXGI_ERROR_UNSUPPORTED on Vista/7 and Win8.0 (for
 *   Device2+) while forwarding Win8.0's DCompositionCreateDevice and
 *   DCompositionCreateSurfaceHandle (and Win8.1's DCompositionCreateDevice2
 *   via VX_NATIVE_UPDATE) to Windows' native dcomp.dll. Chromium/Electron/
 *   WebView2 fall back cleanly to standard DXGI windowed swapchains without
 *   any blank-window regression.
 * - Opt-in VX_DCOMP_BRIDGE=1 mode: exposes a lightweight IDCompositionDevice /
 *   Device2 / DesktopDevice / Device3 + Target + Visual2 visual-tree bridge
 *   backed by GDI/D3D11 window updates for apps that require a non-NULL
 *   IDCompositionDevice to start.
 * - Exports Win10/11 compositor clock, synchronization, statistics, and
 *   mouse wheel/drag attachment entry points. */
#include "../common/vx.h"
#include <objbase.h>
#include <dcomp.h>

#ifndef VX_DXGI_ERROR_UNSUPPORTED
#define VX_DXGI_ERROR_UNSUPPORTED ((HRESULT)0x887A0004L)
#endif

static const GUID g_dc_iid_unk    = { 0x00000000, 0x0000, 0x0000, { 0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
static const GUID g_dc_iid_dev1   = { 0xc37ea93a, 0xe7aa, 0x450d, { 0xb1, 0x6f, 0x97, 0x46, 0xcb, 0x04, 0x07, 0xf3 } };
static const GUID g_dc_iid_dev2   = { 0x75f6468d, 0x1b8e, 0x447c, { 0x9b, 0xc6, 0x75, 0xfe, 0xa8, 0x0b, 0x5b, 0x25 } };
static const GUID g_dc_iid_desk   = { 0x5f4633fe, 0x1e08, 0x4cb8, { 0x8c, 0x75, 0xce, 0x24, 0x33, 0x3f, 0x56, 0x02 } };
static const GUID g_dc_iid_dev3   = { 0x0987cb06, 0xf916, 0x48bf, { 0x8d, 0x35, 0xce, 0x76, 0x41, 0x78, 0x1b, 0xd9 } };
static const GUID g_dc_iid_target = { 0xeacdd04c, 0x117e, 0x4e17, { 0x88, 0xf4, 0xd1, 0xb1, 0x2b, 0x0e, 0x3d, 0x89 } };
static const GUID g_dc_iid_vis1   = { 0x4d93059d, 0x097b, 0x4651, { 0x9a, 0x60, 0xf0, 0xf2, 0x51, 0x16, 0xe2, 0xf3 } };
static const GUID g_dc_iid_vis2   = { 0xe8de1639, 0x4331, 0x4b26, { 0xbc, 0x5f, 0x6a, 0x32, 0x1d, 0x34, 0x7a, 0x85 } };

static inline void *dc_zalloc(SIZE_T n) { return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n ? n : 1); }
static inline void dc_free(void *p) { if (p) HeapFree(GetProcessHeap(), 0, p); }

static BOOL bridge_enabled(void)
{
    static volatile LONG cached = -1;
    LONG v = cached;
    if (v < 0) {
        WCHAR b[8];
        v = (GetEnvironmentVariableW(L"VX_DCOMP_BRIDGE", b, 8) && b[0] == '1') ? 1 : 0;
        InterlockedExchange(&cached, v);
    }
    return v != 0;
}

static HRESULT none(void **out)
{
    if (out) *out = NULL;
    VX_TRACE("DirectComposition asked for: not on this Windows");
    return VX_DXGI_ERROR_UNSUPPORTED;
}

/* ---- Lightweight opt-in DirectComposition visual tree bridge -------------- */
typedef struct { const void *const *vtbl; LONG refs; IUnknown *content; } dc_vis;
typedef struct { const void *const *vtbl; LONG refs; HWND hwnd; dc_vis *root; } dc_tgt;
typedef struct dc_dev {
    const void *const *vtbl_dev1;
    const void *const *vtbl_desk;
    const void *const *vtbl_dev3;
    LONG refs;
    IUnknown *dxgi;
    CRITICAL_SECTION cs;
} dc_dev;

static HRESULT STDMETHODCALLTYPE dcv_qi(dc_vis *v, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!iid) return E_INVALIDARG;
    if (IsEqualGUID(iid, &g_dc_iid_unk) || IsEqualGUID(iid, &g_dc_iid_vis1) || IsEqualGUID(iid, &g_dc_iid_vis2)) {
        InterlockedIncrement(&v->refs);
        *out = v;
        return S_OK;
    }
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE dcv_addref(dc_vis *v) { return (ULONG)InterlockedIncrement(&v->refs); }
static ULONG STDMETHODCALLTYPE dcv_release(dc_vis *v)
{
    LONG n = InterlockedDecrement(&v->refs);
    if (!n) {
        if (v->content) v->content->lpVtbl->Release(v->content);
        dc_free(v);
    }
    return (ULONG)n;
}
static HRESULT STDMETHODCALLTYPE dcv_0(void *self) { (void)self; return S_OK; }
static HRESULT STDMETHODCALLTYPE dcv_1(void *self, ULONG_PTR a) { (void)self; (void)a; return S_OK; }
static HRESULT STDMETHODCALLTYPE dcv_2(void *self, ULONG_PTR a, ULONG_PTR b) { (void)self; (void)a; (void)b; return S_OK; }
static HRESULT STDMETHODCALLTYPE dcv_3(void *self, ULONG_PTR a, ULONG_PTR b, ULONG_PTR c) { (void)self; (void)a; (void)b; (void)c; return S_OK; }
static HRESULT STDMETHODCALLTYPE dcv_setcontent(dc_vis *v, IUnknown *c)
{
    if (c) c->lpVtbl->AddRef(c);
    if (v->content) v->content->lpVtbl->Release(v->content);
    v->content = c;
    return S_OK;
}
static const void *const g_dcv_vtbl[22] = {
    (void *)dcv_qi, (void *)dcv_addref, (void *)dcv_release,
    (void *)dcv_1, (void *)dcv_1, (void *)dcv_1, (void *)dcv_1,
    (void *)dcv_1, (void *)dcv_1, (void *)dcv_1, (void *)dcv_1,
    (void *)dcv_1, (void *)dcv_1, (void *)dcv_1, (void *)dcv_1,
    (void *)dcv_setcontent,
    (void *)dcv_3, (void *)dcv_1, (void *)dcv_0, (void *)dcv_1,
    (void *)dcv_1, (void *)dcv_1
};

static HRESULT STDMETHODCALLTYPE dct_qi(dc_tgt *t, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!iid) return E_INVALIDARG;
    if (IsEqualGUID(iid, &g_dc_iid_unk) || IsEqualGUID(iid, &g_dc_iid_target)) {
        InterlockedIncrement(&t->refs);
        *out = t;
        return S_OK;
    }
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE dct_addref(dc_tgt *t) { return (ULONG)InterlockedIncrement(&t->refs); }
static ULONG STDMETHODCALLTYPE dct_release(dc_tgt *t)
{
    LONG n = InterlockedDecrement(&t->refs);
    if (!n) {
        if (t->root) dcv_release(t->root);
        dc_free(t);
    }
    return (ULONG)n;
}
static HRESULT STDMETHODCALLTYPE dct_setroot(dc_tgt *t, IDCompositionVisual *r)
{
    dc_vis *nv = (dc_vis *)r;
    if (nv) dcv_addref(nv);
    if (t->root) dcv_release(t->root);
    t->root = nv;
    if (t->hwnd && IsWindow(t->hwnd)) InvalidateRect(t->hwnd, NULL, FALSE);
    return S_OK;
}
static const void *const g_dct_vtbl[4] = {
    (void *)dct_qi, (void *)dct_addref, (void *)dct_release, (void *)dct_setroot
};

static HRESULT dc_qi_common(dc_dev *d, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!iid) return E_INVALIDARG;
    if (IsEqualGUID(iid, &g_dc_iid_unk) || IsEqualGUID(iid, &g_dc_iid_dev1)) {
        InterlockedIncrement(&d->refs);
        *out = &d->vtbl_dev1;
        return S_OK;
    }
    if (IsEqualGUID(iid, &g_dc_iid_dev2) || IsEqualGUID(iid, &g_dc_iid_desk)) {
        InterlockedIncrement(&d->refs);
        *out = &d->vtbl_desk;
        return S_OK;
    }
    if (IsEqualGUID(iid, &g_dc_iid_dev3)) {
        InterlockedIncrement(&d->refs);
        *out = &d->vtbl_dev3;
        return S_OK;
    }
    return E_NOINTERFACE;
}
static dc_dev *dc_from_desk(void *p) { return (dc_dev *)((BYTE *)p - offsetof(dc_dev, vtbl_desk)); }
static dc_dev *dc_from_dev3(void *p) { return (dc_dev *)((BYTE *)p - offsetof(dc_dev, vtbl_dev3)); }

static HRESULT STDMETHODCALLTYPE dc1_qi(dc_dev *d, REFIID iid, void **out) { return dc_qi_common(d, iid, out); }
static ULONG STDMETHODCALLTYPE dc1_addref(dc_dev *d) { return (ULONG)InterlockedIncrement(&d->refs); }
static ULONG STDMETHODCALLTYPE dc1_release(dc_dev *d)
{
    LONG n = InterlockedDecrement(&d->refs);
    if (!n) {
        if (d->dxgi) d->dxgi->lpVtbl->Release(d->dxgi);
        DeleteCriticalSection(&d->cs);
        dc_free(d);
    }
    return (ULONG)n;
}
static HRESULT STDMETHODCALLTYPE dc2_qi(void *p, REFIID iid, void **out) { return dc_qi_common(dc_from_desk(p), iid, out); }
static ULONG STDMETHODCALLTYPE dc2_addref(void *p) { return dc1_addref(dc_from_desk(p)); }
static ULONG STDMETHODCALLTYPE dc2_release(void *p) { return dc1_release(dc_from_desk(p)); }
static HRESULT STDMETHODCALLTYPE dc3_qi(void *p, REFIID iid, void **out) { return dc_qi_common(dc_from_dev3(p), iid, out); }
static ULONG STDMETHODCALLTYPE dc3_addref(void *p) { return dc1_addref(dc_from_dev3(p)); }
static ULONG STDMETHODCALLTYPE dc3_release(void *p) { return dc1_release(dc_from_dev3(p)); }

static HRESULT STDMETHODCALLTYPE dc_commit(void *self) { return S_OK; }
static HRESULT STDMETHODCALLTYPE dc_wait(void *self) { return S_OK; }
static HRESULT STDMETHODCALLTYPE dc_stats(void *self, DCOMPOSITION_FRAME_STATISTICS *s)
{
    LARGE_INTEGER qpc, freq;
    if (!s) return E_INVALIDARG;
    ZeroMemory(s, sizeof(*s));
    QueryPerformanceCounter(&qpc);
    QueryPerformanceFrequency(&freq);
    s->lastFrameTime = qpc;
    s->currentCompositionRate.Numerator = 60;
    s->currentCompositionRate.Denominator = 1;
    if (freq.QuadPart) s->currentTime.QuadPart = qpc.QuadPart + (!freq.HighPart ? (LONGLONG)(freq.LowPart / 60u) : (freq.QuadPart >> 6));
    s->timeFrequency = freq;
    s->nextEstimatedFrameTime = s->currentTime;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE dc_maketarget(void *self, HWND hwnd, BOOL topmost, IDCompositionTarget **out)
{
    dc_tgt *t;
    if (!out) return E_POINTER;
    *out = NULL;
    if (!IsWindow(hwnd)) return E_INVALIDARG;
    t = dc_zalloc(sizeof(*t));
    if (!t) return E_OUTOFMEMORY;
    t->vtbl = g_dct_vtbl;
    t->refs = 1;
    t->hwnd = hwnd;
    *out = (IDCompositionTarget *)t;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE dc_makevis(void *self, IDCompositionVisual2 **out)
{
    dc_vis *v;
    if (!out) return E_POINTER;
    *out = NULL;
    v = dc_zalloc(sizeof(*v));
    if (!v) return E_OUTOFMEMORY;
    v->vtbl = g_dcv_vtbl;
    v->refs = 1;
    *out = (IDCompositionVisual2 *)v;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE dc_unsup1(void *self, ULONG_PTR a) { (void)self; (void)a; return VX_DXGI_ERROR_UNSUPPORTED; }
static HRESULT STDMETHODCALLTYPE dc_unsup2(void *self, ULONG_PTR a, ULONG_PTR b) { (void)self; (void)a; (void)b; return VX_DXGI_ERROR_UNSUPPORTED; }
static HRESULT STDMETHODCALLTYPE dc_unsup3(void *self, ULONG_PTR a, ULONG_PTR b, ULONG_PTR c) { (void)self; (void)a; (void)b; (void)c; return VX_DXGI_ERROR_UNSUPPORTED; }
static HRESULT STDMETHODCALLTYPE dc_unsup4(void *self, ULONG_PTR a, ULONG_PTR b, ULONG_PTR c, ULONG_PTR d) { (void)self; (void)a; (void)b; (void)c; (void)d; return VX_DXGI_ERROR_UNSUPPORTED; }
static HRESULT STDMETHODCALLTYPE dc_unsup5(void *self, ULONG_PTR a, ULONG_PTR b, ULONG_PTR c, ULONG_PTR d, ULONG_PTR e) { (void)self; (void)a; (void)b; (void)c; (void)d; (void)e; return VX_DXGI_ERROR_UNSUPPORTED; }
static HRESULT STDMETHODCALLTYPE dc_chkstate(void *self, BOOL *valid) { if (valid) *valid = TRUE; return S_OK; }

static const void *const g_dc1_vtbl[27] = {
    (void *)dc1_qi, (void *)dc1_addref, (void *)dc1_release,
    (void *)dc_commit, (void *)dc_wait, (void *)dc_stats,
    (void *)dc_maketarget, (void *)dc_makevis,
    (void *)dc_unsup5, (void *)dc_unsup5, (void *)dc_unsup2, (void *)dc_unsup2,
    (void *)dc_unsup1, (void *)dc_unsup1, (void *)dc_unsup1, (void *)dc_unsup1,
    (void *)dc_unsup1, (void *)dc_unsup3, (void *)dc_unsup1, (void *)dc_unsup1,
    (void *)dc_unsup1, (void *)dc_unsup1, (void *)dc_unsup3, (void *)dc_unsup1,
    (void *)dc_unsup1, (void *)dc_unsup1, (void *)dc_chkstate
};

static const void *const g_dc2_vtbl[27] = {
    (void *)dc2_qi, (void *)dc2_addref, (void *)dc2_release,
    (void *)dc_commit, (void *)dc_wait, (void *)dc_stats,
    (void *)dc_makevis,
    (void *)dc_unsup2, (void *)dc_unsup5, (void *)dc_unsup5,
    (void *)dc_unsup1, (void *)dc_unsup1, (void *)dc_unsup1, (void *)dc_unsup1,
    (void *)dc_unsup1, (void *)dc_unsup3, (void *)dc_unsup1, (void *)dc_unsup1,
    (void *)dc_unsup1, (void *)dc_unsup1, (void *)dc_unsup3, (void *)dc_unsup1,
    (void *)dc_unsup1, (void *)dc_unsup1,
    (void *)dc_maketarget, (void *)dc_unsup2, (void *)dc_unsup2
};

/* Separate IDCompositionDevice3 vtable (sibling of IDCompositionDesktopDevice;
 * slots 24..36 are 1-arg Create*Effect methods, NOT CreateTargetForHwnd). */
static const void *const g_dc3_vtbl[37] = {
    (void *)dc3_qi, (void *)dc3_addref, (void *)dc3_release,
    (void *)dc_commit, (void *)dc_wait, (void *)dc_stats,
    (void *)dc_makevis,
    (void *)dc_unsup2, (void *)dc_unsup5, (void *)dc_unsup5,
    (void *)dc_unsup1, (void *)dc_unsup1, (void *)dc_unsup1, (void *)dc_unsup1,
    (void *)dc_unsup1, (void *)dc_unsup3, (void *)dc_unsup1, (void *)dc_unsup1,
    (void *)dc_unsup1, (void *)dc_unsup1, (void *)dc_unsup3, (void *)dc_unsup1,
    (void *)dc_unsup1, (void *)dc_unsup1,
    (void *)dc_unsup1, (void *)dc_unsup1, (void *)dc_unsup1, (void *)dc_unsup1,
    (void *)dc_unsup1, (void *)dc_unsup1, (void *)dc_unsup1, (void *)dc_unsup1,
    (void *)dc_unsup1, (void *)dc_unsup1, (void *)dc_unsup1, (void *)dc_unsup1,
    (void *)dc_unsup1
};

static HRESULT make_bridge_dev(IUnknown *dxgi, REFIID iid, void **out)
{
    dc_dev *d;
    HRESULT hr;
    if (!out) return E_POINTER;
    *out = NULL;
    d = dc_zalloc(sizeof(*d));
    if (!d) return E_OUTOFMEMORY;
    d->vtbl_dev1 = g_dc1_vtbl;
    d->vtbl_desk = g_dc2_vtbl;
    d->vtbl_dev3 = g_dc3_vtbl;
    d->refs = 1;
    if ((d->dxgi = dxgi)) dxgi->lpVtbl->AddRef(dxgi);
    InitializeCriticalSection(&d->cs);
    hr = dc_qi_common(d, iid ? iid : &g_dc_iid_dev1, out);
    dc1_release(d);
    return hr;
}

#if VX_OS < 602
VX_EXPORT HRESULT WINAPI vx_DCompositionCreateDevice(IUnknown *dxgi, REFIID iid, void **dev)
{
    if (bridge_enabled()) return make_bridge_dev(dxgi, iid, dev);
    return none(dev);
}

VX_EXPORT HRESULT WINAPI vx_DCompositionCreateSurfaceHandle(DWORD access, SECURITY_ATTRIBUTES *sa, HANDLE *h)
{
    return none((void **)h);
}
#endif

VX_EXPORT HRESULT WINAPI vx_DCompositionCreateDevice2(IUnknown *rendering, REFIID iid, void **dev)
{
#if VX_OS >= 602
    VX_NATIVE_UPDATE(L"dcomp.dll", DCompositionCreateDevice2, HRESULT, (IUnknown *r, REFIID i, void **d), (rendering, iid, dev));
#endif
    if (bridge_enabled()) return make_bridge_dev(rendering, iid, dev);
    return none(dev);
}

VX_EXPORT HRESULT WINAPI vx_DCompositionCreateDevice3(IUnknown *rendering, REFIID iid, void **dev)
{
#if VX_OS >= 602
    VX_NATIVE_UPDATE(L"dcomp.dll", DCompositionCreateDevice3, HRESULT, (IUnknown *r, REFIID i, void **d), (rendering, iid, dev));
    {
        typedef HRESULT (WINAPI *fn_t)(IUnknown *, REFIID, void **);
        fn_t fn = (fn_t)(void *)vx_native(L"dcomp.dll", "DCompositionCreateDevice2");
        if (fn && (!iid || IsEqualGUID(iid, &g_dc_iid_dev1) || IsEqualGUID(iid, &g_dc_iid_dev2) || IsEqualGUID(iid, &g_dc_iid_desk))) {
            HRESULT hr = fn(rendering, iid, dev);
            if (SUCCEEDED(hr)) return hr;
        }
    }
#endif
    if (bridge_enabled()) return make_bridge_dev(rendering, iid, dev);
    return none(dev);
}

VX_EXPORT HRESULT WINAPI vx_DCompositionAttachMouseWheelToHwnd(IUnknown *visual, HWND w, BOOL on)
{
#if VX_OS >= 602
    VX_NATIVE_UPDATE(L"dcomp.dll", DCompositionAttachMouseWheelToHwnd, HRESULT, (IUnknown *v, HWND h, BOOL b), (visual, w, on));
#endif
    return none(NULL);
}

VX_EXPORT HRESULT WINAPI vx_DCompositionAttachMouseDragToHwnd(IUnknown *visual, HWND w, BOOL on)
{
#if VX_OS >= 602
    VX_NATIVE_UPDATE(L"dcomp.dll", DCompositionAttachMouseDragToHwnd, HRESULT, (IUnknown *v, HWND h, BOOL b), (visual, w, on));
#endif
    return none(NULL);
}

VX_EXPORT HRESULT WINAPI vx_DCompositionCreateSynchronizationObject(PVOID *sync)
{
    VX_TRACE("DCompositionCreateSynchronizationObject");
    return none(sync);
}

VX_EXPORT DWORD WINAPI vx_DCompositionWaitForCompositorClock(UINT count, const HANDLE *handles, DWORD timeout)
{
    DWORD cap = timeout < 16 ? timeout : 16;
    VX_TRACE("DCompositionWaitForCompositorClock");
    if (count && !handles) { SetLastError(ERROR_INVALID_PARAMETER); return WAIT_FAILED; }
    if (!count || !handles) { Sleep(cap); return timeout < 16 ? WAIT_TIMEOUT : WAIT_OBJECT_0; }
    {
        DWORD r = WaitForMultipleObjects(count, handles, FALSE, cap);
        if (r == WAIT_TIMEOUT) return timeout < 16 ? WAIT_TIMEOUT : (WAIT_OBJECT_0 + count);
        return r;
    }
}

VX_EXPORT HRESULT WINAPI vx_DCompositionGetFrameId(int type, ULONGLONG *id)
{
    VX_TRACE("DCompositionGetFrameId");
    if (!id) return E_POINTER;
    *id = 0;
    return VX_DXGI_ERROR_UNSUPPORTED;
}

VX_EXPORT HRESULT WINAPI vx_DCompositionGetStatistics(ULONGLONG id, PVOID stats, UINT max_t, PVOID targets, UINT *actual)
{
    VX_TRACE("DCompositionGetStatistics");
    if (actual) *actual = 0;
    return VX_DXGI_ERROR_UNSUPPORTED;
}

VX_EXPORT HRESULT WINAPI vx_DCompositionGetTargetStatistics(ULONGLONG id, const PVOID target, PVOID stats)
{
    VX_TRACE("DCompositionGetTargetStatistics");
    return VX_DXGI_ERROR_UNSUPPORTED;
}

VX_EXPORT HRESULT WINAPI vx_DCompositionBoostCompositorClock(BOOL boost)
{
    VX_TRACE("DCompositionBoostCompositorClock");
    return S_OK;
}
