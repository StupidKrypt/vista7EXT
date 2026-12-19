/* dxvx.dll - DXGI 1.2..1.6 companion over DXGI 1.1 for Windows Vista, 7, 8 and 8.1.
 *
 * Wraps CreateDXGIFactory, CreateDXGIFactory1, and CreateDXGIFactory2 so that:
 *   - IDXGIFactory2..6, IDXGIAdapter2..4, IDXGISwapChain1..4, IDXGIOutput1..6
 *     are exposed uniformly while forwarding to native DXGI 1.2/1.3 when present.
 *   - DXGI_SWAP_EFFECT_FLIP_DISCARD (4) and FLIP_SEQUENTIAL (3) downgrade cleanly
 *     to FLIP_SEQUENTIAL / DISCARD / SEQUENTIAL when the OS lacks them.
 *   - DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT (0x40) is emulated via
 *     a Win32 semaphore signaled on Present/Present1, and ALLOW_TEARING is
 *     stripped and reported unsupported cleanly.
 *   - EnumAdapterByLuid, EnumWarpAdapter, EnumAdapterByGpuPreference,
 *     QueryVideoMemoryInfo, GetCurrentBackBufferIndex, SetColorSpace1 work.
 */
#include "../common/vx.h"
#include <objbase.h>
#include <dxgi1_6.h>

#define DXGI_DLL L"dxgi.dll"
#define VX_DXGI_ERROR_INVALID_CALL ((HRESULT)0x887A0001L)
#define VX_DXGI_ERROR_NOT_FOUND    ((HRESULT)0x887A0002L)
#define VX_DXGI_ERROR_UNSUPPORTED  ((HRESULT)0x887A0004L)

static const GUID g_iid_unk       = { 0x00000000, 0x0000, 0x0000, { 0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
static const GUID g_iid_dxgiobj   = { 0xaec22fb8, 0x76f3, 0x4639, { 0x9b, 0xe0, 0x28, 0xeb, 0x43, 0xa6, 0x7a, 0x2e } };
static const GUID g_iid_devsub    = { 0x3d3e0379, 0xf9de, 0x4d58, { 0xbb, 0x6c, 0x18, 0xd6, 0x29, 0x92, 0xf1, 0xa6 } };
static const GUID g_iid_fac0      = { 0x7b7166ec, 0x21c7, 0x44ae, { 0xb2, 0x1a, 0xc9, 0xae, 0x32, 0x1a, 0xe3, 0x69 } };
static const GUID g_iid_fac1      = { 0x770aae78, 0xf26f, 0x4dba, { 0xa8, 0x29, 0x25, 0x3c, 0x83, 0xd1, 0xb3, 0x87 } };
static const GUID g_iid_fac2      = { 0x50c83a1c, 0xe072, 0x4c48, { 0x87, 0xb0, 0x36, 0x30, 0xfa, 0x36, 0xa6, 0xd0 } };
static const GUID g_iid_fac3      = { 0x25483823, 0xcd46, 0x4c7d, { 0x86, 0xca, 0x47, 0xaa, 0x95, 0xb8, 0x37, 0xbd } };
static const GUID g_iid_fac4      = { 0x1bc6ea02, 0xef36, 0x464f, { 0xbf, 0x0c, 0x21, 0xca, 0x39, 0xe5, 0x16, 0x8a } };
static const GUID g_iid_fac5      = { 0x7632e1f5, 0xee65, 0x4dca, { 0x87, 0xfd, 0x84, 0xcd, 0x75, 0xf8, 0x83, 0x8d } };
static const GUID g_iid_fac6      = { 0xc1b6694f, 0xff09, 0x44a9, { 0xb0, 0x3c, 0x77, 0x90, 0x0a, 0x0a, 0x1d, 0x17 } };
static const GUID g_iid_adp0      = { 0x2411e7e1, 0x12ac, 0x4ccf, { 0xbd, 0x14, 0x97, 0x98, 0xe8, 0x53, 0x4d, 0xc0 } };
static const GUID g_iid_adp1      = { 0x29038f61, 0x3839, 0x4626, { 0x91, 0xfd, 0x08, 0x68, 0x79, 0x01, 0x1a, 0x05 } };
static const GUID g_iid_adp2      = { 0x0aa1ae0a, 0xfa0e, 0x4b84, { 0x86, 0x44, 0xe0, 0x5f, 0xf8, 0xe5, 0xac, 0xb5 } };
static const GUID g_iid_adp3      = { 0x645967a4, 0x1392, 0x4310, { 0xa7, 0x98, 0x80, 0x53, 0xce, 0x3e, 0x93, 0xfd } };
static const GUID g_iid_adp4      = { 0x3c8d99d1, 0x4fbf, 0x4181, { 0xa8, 0x2c, 0xaf, 0x66, 0xbf, 0x7b, 0xd2, 0x4e } };
static const GUID g_iid_sc0       = { 0x310d36a0, 0xd2e7, 0x4c0a, { 0xaa, 0x04, 0x6a, 0x9d, 0x23, 0xb8, 0x88, 0x6a } };
static const GUID g_iid_sc1       = { 0x790a45f7, 0x0d42, 0x4876, { 0x98, 0x3a, 0x0a, 0x55, 0xcf, 0xe6, 0xf4, 0xaa } };
static const GUID g_iid_sc2       = { 0xa8be2ac4, 0x199f, 0x4946, { 0xb3, 0x31, 0x79, 0x59, 0x9f, 0xb9, 0x8d, 0xe7 } };
static const GUID g_iid_sc3       = { 0x94d99bdb, 0xf1f8, 0x4ab0, { 0xb2, 0x36, 0x7d, 0xa0, 0x17, 0x0e, 0xda, 0xb1 } };
static const GUID g_iid_sc4       = { 0x3d585d5a, 0xbd4a, 0x489e, { 0xb1, 0xf4, 0x3d, 0xbc, 0xb6, 0x45, 0x2f, 0xfb } };
static const GUID g_iid_out0      = { 0xae02eedb, 0xc735, 0x4690, { 0x8d, 0x52, 0x5a, 0x8d, 0xc2, 0x02, 0x13, 0xaa } };
static const GUID g_iid_out1      = { 0x00cddea8, 0x939b, 0x4b83, { 0xa3, 0x40, 0xa6, 0x85, 0x22, 0x66, 0x66, 0xcc } };
static const GUID g_iid_out2      = { 0x595e39d1, 0x2724, 0x4663, { 0x99, 0xb1, 0xda, 0x96, 0x9d, 0xe2, 0x83, 0x64 } };
static const GUID g_iid_out3      = { 0x8a6bb301, 0x7e7e, 0x41f4, { 0xa8, 0xe0, 0x5b, 0x32, 0xf7, 0xf9, 0x9b, 0x18 } };
static const GUID g_iid_out4      = { 0xdc7dca35, 0x2196, 0x414d, { 0x9f, 0x53, 0x61, 0x78, 0x84, 0x03, 0x2a, 0x60 } };
static const GUID g_iid_out5      = { 0x80a07424, 0xab52, 0x42eb, { 0x83, 0x3c, 0x0c, 0x42, 0xfd, 0x28, 0x2d, 0x98 } };
static const GUID g_iid_out6      = { 0x068346e8, 0xaaec, 0x4b84, { 0xad, 0xd7, 0x13, 0x7f, 0x51, 0x3f, 0x77, 0xa1 } };

#define DX_REL(o) do { if (o) { ((IUnknown *)(o))->lpVtbl->Release((IUnknown *)(o)); (o) = NULL; } } while (0)
static inline void *dx_zalloc(SIZE_T n) { return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n ? n : 1); }
static inline void dx_free(void *p) { if (p) HeapFree(GetProcessHeap(), 0, p); }

static HMODULE get_dxgi(void)
{
    static volatile LONG state;
    static HMODULE mod;
    if (state != 2) {
        if (InterlockedCompareExchange(&state, 1, 0) == 0) {
            WCHAR p[MAX_PATH];
            UINT n = GetSystemDirectoryW(p, MAX_PATH - 16);
            HMODULE m = GetModuleHandleW(DXGI_DLL);
            if (!m && n && n < MAX_PATH - 16) {
                p[n] = '\\';
                vx_wcscpyn(p + n + 1, DXGI_DLL, MAX_PATH - n - 1);
                m = LoadLibraryExW(p, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
            }
            mod = m;
            InterlockedExchange(&state, 2);
        } else {
            while (state != 2) Sleep(0);
        }
    }
    return mod;
}

/* ---- Forward wrapper constructors ----------------------------------------- */
static HRESULT wrap_factory(IUnknown *base, UINT flags, REFIID iid, void **out);
static HRESULT wrap_adapter(IDXGIAdapter *base, REFIID iid, void **out);
static HRESULT wrap_swapchain(IDXGISwapChain *base, HWND hwnd, const DXGI_SWAP_CHAIN_DESC1 *d1,
                              const DXGI_SWAP_CHAIN_FULLSCREEN_DESC *fsd, HANDLE wait_sem,
                              BOOL native_waitable, REFIID iid, void **out);

/* ---- IDXGIOutput6 wrapper ------------------------------------------------- */
typedef struct {
    const void *const *vtbl;
    LONG refs;
    IDXGIOutput *real;
    IDXGIOutput1 *real1;
    IDXGIOutput2 *real2;
    IDXGIOutput3 *real3;
    IDXGIOutput4 *real4;
    IDXGIOutput5 *real5;
    IDXGIOutput6 *real6;
} out_wrap;

static HRESULT STDMETHODCALLTYPE ow_qi(out_wrap *w, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!iid) return E_INVALIDARG;
    if (IsEqualGUID(iid, &g_iid_unk) || IsEqualGUID(iid, &g_iid_dxgiobj) ||
        IsEqualGUID(iid, &g_iid_out0) || IsEqualGUID(iid, &g_iid_out1) ||
        IsEqualGUID(iid, &g_iid_out2) || IsEqualGUID(iid, &g_iid_out3) ||
        IsEqualGUID(iid, &g_iid_out4) || IsEqualGUID(iid, &g_iid_out5) ||
        IsEqualGUID(iid, &g_iid_out6)) {
        InterlockedIncrement(&w->refs);
        *out = w;
        return S_OK;
    }
    return w->real->lpVtbl->QueryInterface(w->real, iid, out);
}
static ULONG STDMETHODCALLTYPE ow_addref(out_wrap *w) { return (ULONG)InterlockedIncrement(&w->refs); }
static ULONG STDMETHODCALLTYPE ow_release(out_wrap *w)
{
    LONG n = InterlockedDecrement(&w->refs);
    if (!n) {
        DX_REL(w->real6); DX_REL(w->real5); DX_REL(w->real4); DX_REL(w->real3);
        DX_REL(w->real2); DX_REL(w->real1); DX_REL(w->real);
        dx_free(w);
    }
    return (ULONG)n;
}
static HRESULT STDMETHODCALLTYPE ow_setpd(out_wrap *w, REFGUID g, UINT s, const void *d) { return w->real->lpVtbl->SetPrivateData(w->real, g, s, d); }
static HRESULT STDMETHODCALLTYPE ow_setpdi(out_wrap *w, REFGUID g, const IUnknown *o) { return w->real->lpVtbl->SetPrivateDataInterface(w->real, g, o); }
static HRESULT STDMETHODCALLTYPE ow_getpd(out_wrap *w, REFGUID g, UINT *s, void *d) { return w->real->lpVtbl->GetPrivateData(w->real, g, s, d); }
static HRESULT STDMETHODCALLTYPE ow_parent(out_wrap *w, REFIID iid, void **p) { return w->real->lpVtbl->GetParent(w->real, iid, p); }
static HRESULT STDMETHODCALLTYPE ow_desc(out_wrap *w, DXGI_OUTPUT_DESC *d) { return w->real->lpVtbl->GetDesc(w->real, d); }
static HRESULT STDMETHODCALLTYPE ow_modes(out_wrap *w, DXGI_FORMAT fmt, UINT fl, UINT *n, DXGI_MODE_DESC *m) { return w->real->lpVtbl->GetDisplayModeList(w->real, fmt, fl, n, m); }
static HRESULT STDMETHODCALLTYPE ow_closest(out_wrap *w, const DXGI_MODE_DESC *m, DXGI_MODE_DESC *c, IUnknown *dev) { return w->real->lpVtbl->FindClosestMatchingMode(w->real, m, c, dev); }
static HRESULT STDMETHODCALLTYPE ow_vblank(out_wrap *w) { return w->real->lpVtbl->WaitForVBlank(w->real); }
static HRESULT STDMETHODCALLTYPE ow_take(out_wrap *w, IUnknown *dev, BOOL ex) { return w->real->lpVtbl->TakeOwnership(w->real, dev, ex); }
static void STDMETHODCALLTYPE ow_rel(out_wrap *w) { w->real->lpVtbl->ReleaseOwnership(w->real); }
static HRESULT STDMETHODCALLTYPE ow_gammacaps(out_wrap *w, DXGI_GAMMA_CONTROL_CAPABILITIES *c) { return w->real->lpVtbl->GetGammaControlCapabilities(w->real, c); }
static HRESULT STDMETHODCALLTYPE ow_setgamma(out_wrap *w, const DXGI_GAMMA_CONTROL *c) { return w->real->lpVtbl->SetGammaControl(w->real, c); }
static HRESULT STDMETHODCALLTYPE ow_getgamma(out_wrap *w, DXGI_GAMMA_CONTROL *c) { return w->real->lpVtbl->GetGammaControl(w->real, c); }
static HRESULT STDMETHODCALLTYPE ow_setsurf(out_wrap *w, IDXGISurface *s) { return w->real->lpVtbl->SetDisplaySurface(w->real, s); }
static HRESULT STDMETHODCALLTYPE ow_getsurf(out_wrap *w, IDXGISurface *s) { return w->real->lpVtbl->GetDisplaySurfaceData(w->real, s); }
static HRESULT STDMETHODCALLTYPE ow_stats(out_wrap *w, DXGI_FRAME_STATISTICS *s) { return w->real->lpVtbl->GetFrameStatistics(w->real, s); }
/* IDXGIOutput1..6 */
static HRESULT STDMETHODCALLTYPE ow_modes1(out_wrap *w, DXGI_FORMAT fmt, UINT fl, UINT *n, DXGI_MODE_DESC1 *m)
{
    DXGI_MODE_DESC *tmp;
    UINT i;
    HRESULT hr;
    if (w->real1) return w->real1->lpVtbl->GetDisplayModeList1(w->real1, fmt, fl, n, m);
    if (!n) return E_POINTER;
    if (!m) return w->real->lpVtbl->GetDisplayModeList(w->real, fmt, fl, n, NULL);
    tmp = dx_zalloc((*n ? *n : 1) * sizeof(*tmp));
    if (!tmp) return E_OUTOFMEMORY;
    hr = w->real->lpVtbl->GetDisplayModeList(w->real, fmt, fl, n, tmp);
    if (SUCCEEDED(hr)) {
        for (i = 0; i < *n; i++) {
            m[i].Width = tmp[i].Width; m[i].Height = tmp[i].Height;
            m[i].RefreshRate = tmp[i].RefreshRate; m[i].Format = tmp[i].Format;
            m[i].ScanlineOrdering = tmp[i].ScanlineOrdering; m[i].Scaling = tmp[i].Scaling;
            m[i].Stereo = FALSE;
        }
    }
    dx_free(tmp);
    return hr;
}
static HRESULT STDMETHODCALLTYPE ow_closest1(out_wrap *w, const DXGI_MODE_DESC1 *m, DXGI_MODE_DESC1 *c, IUnknown *dev)
{
    DXGI_MODE_DESC m0, c0;
    HRESULT hr;
    if (w->real1) return w->real1->lpVtbl->FindClosestMatchingMode1(w->real1, m, c, dev);
    if (!m || !c) return E_POINTER;
    m0.Width = m->Width; m0.Height = m->Height; m0.RefreshRate = m->RefreshRate;
    m0.Format = m->Format; m0.ScanlineOrdering = m->ScanlineOrdering; m0.Scaling = m->Scaling;
    hr = w->real->lpVtbl->FindClosestMatchingMode(w->real, &m0, &c0, dev);
    if (SUCCEEDED(hr)) {
        c->Width = c0.Width; c->Height = c0.Height; c->RefreshRate = c0.RefreshRate;
        c->Format = c0.Format; c->ScanlineOrdering = c0.ScanlineOrdering; c->Scaling = c0.Scaling;
        c->Stereo = FALSE;
    }
    return hr;
}
static HRESULT STDMETHODCALLTYPE ow_getsurf1(out_wrap *w, IDXGIResource *dst)
    { return w->real1 ? w->real1->lpVtbl->GetDisplaySurfaceData1(w->real1, dst) : VX_DXGI_ERROR_UNSUPPORTED; }
static HRESULT STDMETHODCALLTYPE ow_dup(out_wrap *w, IUnknown *dev, IDXGIOutputDuplication **out)
{
    if (w->real1) return w->real1->lpVtbl->DuplicateOutput(w->real1, dev, out);
    if (out) *out = NULL;
    return VX_DXGI_ERROR_UNSUPPORTED;
}
static BOOL STDMETHODCALLTYPE ow_overlays(out_wrap *w) { return w->real2 ? w->real2->lpVtbl->SupportsOverlays(w->real2) : FALSE; }
static HRESULT STDMETHODCALLTYPE ow_ovsup(out_wrap *w, DXGI_FORMAT fmt, IUnknown *dev, UINT *fl)
{
    if (w->real3) return w->real3->lpVtbl->CheckOverlaySupport(w->real3, fmt, dev, fl);
    if (fl) *fl = 0;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE ow_ovcs(out_wrap *w, DXGI_FORMAT fmt, DXGI_COLOR_SPACE_TYPE cs, IUnknown *dev, UINT *fl)
{
    if (w->real4) return w->real4->lpVtbl->CheckOverlayColorSpaceSupport(w->real4, fmt, cs, dev, fl);
    if (fl) *fl = 0;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE ow_dup1(out_wrap *w, IUnknown *dev, UINT fl, UINT nf, const DXGI_FORMAT *fmts, IDXGIOutputDuplication **out)
{
    if (w->real5) return w->real5->lpVtbl->DuplicateOutput1(w->real5, dev, fl, nf, fmts, out);
    if (out) *out = NULL;
    return VX_DXGI_ERROR_UNSUPPORTED;
}
static HRESULT STDMETHODCALLTYPE ow_desc1(out_wrap *w, DXGI_OUTPUT_DESC1 *d)
{
    DXGI_OUTPUT_DESC d0;
    HRESULT hr;
    if (w->real6) return w->real6->lpVtbl->GetDesc1(w->real6, d);
    if (!d) return E_POINTER;
    hr = w->real->lpVtbl->GetDesc(w->real, &d0);
    if (FAILED(hr)) return hr;
    vx_memset(d, 0, sizeof(*d));
    vx_memcpy(d->DeviceName, d0.DeviceName, sizeof(d0.DeviceName));
    d->DesktopCoordinates = d0.DesktopCoordinates;
    d->AttachedToDesktop = d0.AttachedToDesktop;
    d->Rotation = d0.Rotation;
    d->Monitor = d0.Monitor;
    d->BitsPerColor = 8;
    d->ColorSpace = DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
    d->RedPrimary[0] = 0.64f; d->RedPrimary[1] = 0.33f;
    d->GreenPrimary[0] = 0.30f; d->GreenPrimary[1] = 0.60f;
    d->BluePrimary[0] = 0.15f; d->BluePrimary[1] = 0.06f;
    d->WhitePoint[0] = 0.3127f; d->WhitePoint[1] = 0.3290f;
    d->MinLuminance = 0.5f; d->MaxLuminance = 270.0f; d->MaxFullFrameLuminance = 270.0f;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE ow_hwcomp(out_wrap *w, UINT *fl)
{
    if (w->real6) return w->real6->lpVtbl->CheckHardwareCompositionSupport(w->real6, fl);
    if (fl) *fl = 0;
    return S_OK;
}

static const void *const g_out_vtbl[29] = {
    (void *)ow_qi, (void *)ow_addref, (void *)ow_release,
    (void *)ow_setpd, (void *)ow_setpdi, (void *)ow_getpd, (void *)ow_parent,
    (void *)ow_desc, (void *)ow_modes, (void *)ow_closest, (void *)ow_vblank,
    (void *)ow_take, (void *)ow_rel, (void *)ow_gammacaps, (void *)ow_setgamma,
    (void *)ow_getgamma, (void *)ow_setsurf, (void *)ow_getsurf, (void *)ow_stats,
    (void *)ow_modes1, (void *)ow_closest1, (void *)ow_getsurf1, (void *)ow_dup,
    (void *)ow_overlays, (void *)ow_ovsup, (void *)ow_ovcs, (void *)ow_dup1,
    (void *)ow_desc1, (void *)ow_hwcomp
};

static HRESULT wrap_output(IDXGIOutput *base, REFIID iid, void **out)
{
    out_wrap *w;
    HRESULT hr;
    if (!out) return E_POINTER;
    *out = NULL;
    if (!base) return E_INVALIDARG;
    w = dx_zalloc(sizeof(*w));
    if (!w) return E_OUTOFMEMORY;
    w->vtbl = g_out_vtbl;
    w->refs = 1;
    (w->real = base)->lpVtbl->AddRef(base);
    base->lpVtbl->QueryInterface(base, &g_iid_out1, (void **)&w->real1);
    base->lpVtbl->QueryInterface(base, &g_iid_out2, (void **)&w->real2);
    base->lpVtbl->QueryInterface(base, &g_iid_out3, (void **)&w->real3);
    base->lpVtbl->QueryInterface(base, &g_iid_out4, (void **)&w->real4);
    base->lpVtbl->QueryInterface(base, &g_iid_out5, (void **)&w->real5);
    base->lpVtbl->QueryInterface(base, &g_iid_out6, (void **)&w->real6);
    hr = iid ? ow_qi(w, iid, out) : ((*out = w), ow_addref(w), S_OK);
    ow_release(w);
    return hr;
}

/* ---- IDXGIAdapter4 wrapper ------------------------------------------------ */
typedef struct {
    const void *const *vtbl;
    LONG refs;
    IDXGIAdapter *real;
    IDXGIAdapter1 *real1;
    IDXGIAdapter2 *real2;
    IDXGIAdapter3 *real3;
    IDXGIAdapter4 *real4;
} adp_wrap;

static HRESULT STDMETHODCALLTYPE aw_qi(adp_wrap *w, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!iid) return E_INVALIDARG;
    if (IsEqualGUID(iid, &g_iid_unk) || IsEqualGUID(iid, &g_iid_dxgiobj) ||
        IsEqualGUID(iid, &g_iid_adp0) || IsEqualGUID(iid, &g_iid_adp1) ||
        IsEqualGUID(iid, &g_iid_adp2) || IsEqualGUID(iid, &g_iid_adp3) ||
        IsEqualGUID(iid, &g_iid_adp4)) {
        InterlockedIncrement(&w->refs);
        *out = w;
        return S_OK;
    }
    return w->real->lpVtbl->QueryInterface(w->real, iid, out);
}
static ULONG STDMETHODCALLTYPE aw_addref(adp_wrap *w) { return (ULONG)InterlockedIncrement(&w->refs); }
static ULONG STDMETHODCALLTYPE aw_release(adp_wrap *w)
{
    LONG n = InterlockedDecrement(&w->refs);
    if (!n) {
        DX_REL(w->real4); DX_REL(w->real3); DX_REL(w->real2); DX_REL(w->real1); DX_REL(w->real);
        dx_free(w);
    }
    return (ULONG)n;
}
static HRESULT STDMETHODCALLTYPE aw_setpd(adp_wrap *w, REFGUID g, UINT s, const void *d) { return w->real->lpVtbl->SetPrivateData(w->real, g, s, d); }
static HRESULT STDMETHODCALLTYPE aw_setpdi(adp_wrap *w, REFGUID g, const IUnknown *o) { return w->real->lpVtbl->SetPrivateDataInterface(w->real, g, o); }
static HRESULT STDMETHODCALLTYPE aw_getpd(adp_wrap *w, REFGUID g, UINT *s, void *d) { return w->real->lpVtbl->GetPrivateData(w->real, g, s, d); }
static HRESULT STDMETHODCALLTYPE aw_parent(adp_wrap *w, REFIID iid, void **p)
{
    IUnknown *par = NULL;
    HRESULT hr = w->real->lpVtbl->GetParent(w->real, &g_iid_unk, (void **)&par);
    if (FAILED(hr) || !par) return hr;
    hr = wrap_factory(par, 0, iid, p);
    DX_REL(par);
    if (FAILED(hr)) return w->real->lpVtbl->GetParent(w->real, iid, p);
    return hr;
}
static HRESULT STDMETHODCALLTYPE aw_enum_out(adp_wrap *w, UINT idx, IDXGIOutput **out)
{
    IDXGIOutput *raw = NULL;
    HRESULT hr;
    if (!out) return E_POINTER;
    *out = NULL;
    hr = w->real->lpVtbl->EnumOutputs(w->real, idx, &raw);
    if (FAILED(hr) || !raw) return hr;
    hr = wrap_output(raw, &g_iid_out0, (void **)out);
    DX_REL(raw);
    return hr;
}
static HRESULT STDMETHODCALLTYPE aw_desc0(adp_wrap *w, DXGI_ADAPTER_DESC *d) { return w->real->lpVtbl->GetDesc(w->real, d); }
static HRESULT STDMETHODCALLTYPE aw_chk(adp_wrap *w, REFGUID g, LARGE_INTEGER *v) { return w->real->lpVtbl->CheckInterfaceSupport(w->real, g, v); }
static HRESULT STDMETHODCALLTYPE aw_desc1(adp_wrap *w, DXGI_ADAPTER_DESC1 *d)
{
    DXGI_ADAPTER_DESC d0;
    HRESULT hr;
    if (w->real1) return w->real1->lpVtbl->GetDesc1(w->real1, d);
    if (!d) return E_POINTER;
    hr = w->real->lpVtbl->GetDesc(w->real, &d0);
    if (SUCCEEDED(hr)) { vx_memcpy(d, &d0, sizeof(d0)); d->Flags = 0; }
    return hr;
}
static HRESULT STDMETHODCALLTYPE aw_desc2(adp_wrap *w, DXGI_ADAPTER_DESC2 *d)
{
    DXGI_ADAPTER_DESC1 d1;
    HRESULT hr;
    if (w->real2) return w->real2->lpVtbl->GetDesc2(w->real2, d);
    if (!d) return E_POINTER;
    hr = aw_desc1(w, &d1);
    if (SUCCEEDED(hr)) {
        vx_memcpy(d, &d1, sizeof(d1));
        d->GraphicsPreemptionGranularity = DXGI_GRAPHICS_PREEMPTION_DMA_BUFFER_BOUNDARY;
        d->ComputePreemptionGranularity = DXGI_COMPUTE_PREEMPTION_DMA_BUFFER_BOUNDARY;
    }
    return hr;
}
static HRESULT STDMETHODCALLTYPE aw_reg_hc(adp_wrap *w, HANDLE ev, DWORD *ck)
{
    if (w->real3) return w->real3->lpVtbl->RegisterHardwareContentProtectionTeardownStatusEvent(w->real3, ev, ck);
    if (ck) *ck = 1;
    return S_OK;
}
static void STDMETHODCALLTYPE aw_unreg_hc(adp_wrap *w, DWORD ck)
    { if (w->real3) w->real3->lpVtbl->UnregisterHardwareContentProtectionTeardownStatus(w->real3, ck); }
static HRESULT STDMETHODCALLTYPE aw_vmem(adp_wrap *w, UINT node, DXGI_MEMORY_SEGMENT_GROUP grp, DXGI_QUERY_VIDEO_MEMORY_INFO *info)
{
    DXGI_ADAPTER_DESC1 d1;
    HRESULT hr;
    if (w->real3) return w->real3->lpVtbl->QueryVideoMemoryInfo(w->real3, node, grp, info);
    if (!info) return E_POINTER;
    hr = aw_desc1(w, &d1);
    if (FAILED(hr)) return hr;
    vx_memset(info, 0, sizeof(*info));
    info->Budget = grp == DXGI_MEMORY_SEGMENT_GROUP_LOCAL ? d1.DedicatedVideoMemory : d1.SharedSystemMemory;
    if (!info->Budget) info->Budget = d1.SharedSystemMemory ? d1.SharedSystemMemory : (256ULL * 1024 * 1024);
    info->AvailableForReservation = info->Budget / 2;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE aw_res(adp_wrap *w, UINT node, DXGI_MEMORY_SEGMENT_GROUP grp, UINT64 res)
    { return w->real3 ? w->real3->lpVtbl->SetVideoMemoryReservation(w->real3, node, grp, res) : S_OK; }
static HRESULT STDMETHODCALLTYPE aw_reg_bud(adp_wrap *w, HANDLE ev, DWORD *ck)
{
    if (w->real3) return w->real3->lpVtbl->RegisterVideoMemoryBudgetChangeNotificationEvent(w->real3, ev, ck);
    if (ck) *ck = 1;
    return S_OK;
}
static void STDMETHODCALLTYPE aw_unreg_bud(adp_wrap *w, DWORD ck)
    { if (w->real3) w->real3->lpVtbl->UnregisterVideoMemoryBudgetChangeNotification(w->real3, ck); }
static HRESULT STDMETHODCALLTYPE aw_desc3(adp_wrap *w, DXGI_ADAPTER_DESC3 *d)
{
    DXGI_ADAPTER_DESC2 d2;
    HRESULT hr;
    if (w->real4) return w->real4->lpVtbl->GetDesc3(w->real4, d);
    if (!d) return E_POINTER;
    hr = aw_desc2(w, &d2);
    if (SUCCEEDED(hr)) {
        vx_memcpy(d, &d2, sizeof(d2));
        d->Flags = (DXGI_ADAPTER_FLAG3)d2.Flags;
    }
    return hr;
}

static const void *const g_adp_vtbl[19] = {
    (void *)aw_qi, (void *)aw_addref, (void *)aw_release,
    (void *)aw_setpd, (void *)aw_setpdi, (void *)aw_getpd, (void *)aw_parent,
    (void *)aw_enum_out, (void *)aw_desc0, (void *)aw_chk, (void *)aw_desc1,
    (void *)aw_desc2, (void *)aw_reg_hc, (void *)aw_unreg_hc, (void *)aw_vmem,
    (void *)aw_res, (void *)aw_reg_bud, (void *)aw_unreg_bud, (void *)aw_desc3
};

static HRESULT wrap_adapter(IDXGIAdapter *base, REFIID iid, void **out)
{
    adp_wrap *w;
    HRESULT hr;
    if (!out) return E_POINTER;
    *out = NULL;
    if (!base) return E_INVALIDARG;
    w = dx_zalloc(sizeof(*w));
    if (!w) return E_OUTOFMEMORY;
    w->vtbl = g_adp_vtbl;
    w->refs = 1;
    (w->real = base)->lpVtbl->AddRef(base);
    base->lpVtbl->QueryInterface(base, &g_iid_adp1, (void **)&w->real1);
    base->lpVtbl->QueryInterface(base, &g_iid_adp2, (void **)&w->real2);
    base->lpVtbl->QueryInterface(base, &g_iid_adp3, (void **)&w->real3);
    base->lpVtbl->QueryInterface(base, &g_iid_adp4, (void **)&w->real4);
    hr = iid ? aw_qi(w, iid, out) : ((*out = w), aw_addref(w), S_OK);
    aw_release(w);
    return hr;
}

/* ---- IDXGISwapChain4 wrapper ---------------------------------------------- */
typedef struct {
    const void *const *vtbl;
    LONG refs;
    IDXGISwapChain *real;
    IDXGISwapChain1 *real1;
    IDXGISwapChain2 *real2;
    IDXGISwapChain3 *real3;
    IDXGISwapChain4 *real4;
    HWND hwnd;
    DXGI_SWAP_CHAIN_DESC1 desc1;
    DXGI_SWAP_CHAIN_FULLSCREEN_DESC fsdesc;
    BOOL has_desc1;
    HANDLE wait_sem;
    BOOL native_waitable;
    UINT max_latency;
    DXGI_COLOR_SPACE_TYPE colorspace;
} sc_wrap;

static HRESULT STDMETHODCALLTYPE sc_qi(sc_wrap *w, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!iid) return E_INVALIDARG;
    if (IsEqualGUID(iid, &g_iid_unk) || IsEqualGUID(iid, &g_iid_dxgiobj) || IsEqualGUID(iid, &g_iid_devsub) ||
        IsEqualGUID(iid, &g_iid_sc0) || IsEqualGUID(iid, &g_iid_sc1) || IsEqualGUID(iid, &g_iid_sc2) ||
        IsEqualGUID(iid, &g_iid_sc3) || IsEqualGUID(iid, &g_iid_sc4)) {
        InterlockedIncrement(&w->refs);
        *out = w;
        return S_OK;
    }
    return w->real->lpVtbl->QueryInterface(w->real, iid, out);
}
static ULONG STDMETHODCALLTYPE sc_addref(sc_wrap *w) { return (ULONG)InterlockedIncrement(&w->refs); }
static ULONG STDMETHODCALLTYPE sc_release(sc_wrap *w)
{
    LONG n = InterlockedDecrement(&w->refs);
    if (!n) {
        if (w->wait_sem) CloseHandle(w->wait_sem);
        DX_REL(w->real4); DX_REL(w->real3); DX_REL(w->real2); DX_REL(w->real1); DX_REL(w->real);
        dx_free(w);
    }
    return (ULONG)n;
}
static HRESULT STDMETHODCALLTYPE sc_setpd(sc_wrap *w, REFGUID g, UINT s, const void *d) { return w->real->lpVtbl->SetPrivateData(w->real, g, s, d); }
static HRESULT STDMETHODCALLTYPE sc_setpdi(sc_wrap *w, REFGUID g, const IUnknown *o) { return w->real->lpVtbl->SetPrivateDataInterface(w->real, g, o); }
static HRESULT STDMETHODCALLTYPE sc_getpd(sc_wrap *w, REFGUID g, UINT *s, void *d) { return w->real->lpVtbl->GetPrivateData(w->real, g, s, d); }
static HRESULT STDMETHODCALLTYPE sc_parent(sc_wrap *w, REFIID iid, void **p)
{
    IUnknown *par = NULL;
    HRESULT hr = w->real->lpVtbl->GetParent(w->real, &g_iid_unk, (void **)&par);
    if (FAILED(hr) || !par) return hr;
    hr = wrap_factory(par, 0, iid, p);
    DX_REL(par);
    if (FAILED(hr)) return w->real->lpVtbl->GetParent(w->real, iid, p);
    return hr;
}
static HRESULT STDMETHODCALLTYPE sc_device(sc_wrap *w, REFIID iid, void **d) { return w->real->lpVtbl->GetDevice(w->real, iid, d); }
static HRESULT STDMETHODCALLTYPE sc_present(sc_wrap *w, UINT sync, UINT fl)
{
    UINT clean = fl & ~DXGI_PRESENT_ALLOW_TEARING;
    HRESULT hr;
    if (!w->real1) clean &= ~0x8u; /* DXGI_PRESENT_DO_NOT_WAIT (DXGI 1.2+) */
    hr = w->real->lpVtbl->Present(w->real, sync, clean);
    if (SUCCEEDED(hr) && w->wait_sem) ReleaseSemaphore(w->wait_sem, 1, NULL);
    return hr;
}
static HRESULT STDMETHODCALLTYPE sc_getbuf(sc_wrap *w, UINT idx, REFIID iid, void **s)
    { return w->real->lpVtbl->GetBuffer(w->real, idx, iid, s); }
static IDXGIOutput *unwrap_output(IDXGIOutput *o)
{
    if (o && *(const void **)o == g_out_vtbl) return ((out_wrap *)o)->real;
    return o;
}
static HRESULT STDMETHODCALLTYPE sc_setfs(sc_wrap *w, BOOL fs, IDXGIOutput *t)
    { return w->real->lpVtbl->SetFullscreenState(w->real, fs, unwrap_output(t)); }
static HRESULT STDMETHODCALLTYPE sc_getfs(sc_wrap *w, BOOL *fs, IDXGIOutput **t)
    { return w->real->lpVtbl->GetFullscreenState(w->real, fs, t); }
static HRESULT STDMETHODCALLTYPE sc_desc0(sc_wrap *w, DXGI_SWAP_CHAIN_DESC *d) { return w->real->lpVtbl->GetDesc(w->real, d); }
static UINT clean_sc_flags(sc_wrap *w, UINT fl)
{
    if (!w->native_waitable) fl &= ~DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
    if (!w->real4) fl &= ~DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;
    return fl;
}
static HRESULT STDMETHODCALLTYPE sc_resize(sc_wrap *w, UINT cnt, UINT wd, UINT ht, DXGI_FORMAT fmt, UINT fl)
    { return w->real->lpVtbl->ResizeBuffers(w->real, cnt, wd, ht, fmt, clean_sc_flags(w, fl)); }
static HRESULT STDMETHODCALLTYPE sc_resizetgt(sc_wrap *w, const DXGI_MODE_DESC *m)
    { return w->real->lpVtbl->ResizeTarget(w->real, m); }
static HRESULT STDMETHODCALLTYPE sc_out(sc_wrap *w, IDXGIOutput **out)
{
    IDXGIOutput *raw = NULL;
    HRESULT hr;
    if (!out) return E_POINTER;
    *out = NULL;
    hr = w->real->lpVtbl->GetContainingOutput(w->real, &raw);
    if (FAILED(hr) || !raw) return hr;
    hr = wrap_output(raw, &g_iid_out0, (void **)out);
    DX_REL(raw);
    return hr;
}
static HRESULT STDMETHODCALLTYPE sc_stats(sc_wrap *w, DXGI_FRAME_STATISTICS *s) { return w->real->lpVtbl->GetFrameStatistics(w->real, s); }
static HRESULT STDMETHODCALLTYPE sc_lastp(sc_wrap *w, UINT *c) { return w->real->lpVtbl->GetLastPresentCount(w->real, c); }
/* IDXGISwapChain1 */
static HRESULT STDMETHODCALLTYPE sc_desc1(sc_wrap *w, DXGI_SWAP_CHAIN_DESC1 *d)
{
    DXGI_SWAP_CHAIN_DESC d0;
    HRESULT hr;
    if (w->real1) return w->real1->lpVtbl->GetDesc1(w->real1, d);
    if (!d) return E_POINTER;
    hr = w->real->lpVtbl->GetDesc(w->real, &d0);
    if (FAILED(hr)) return hr;
    d->Width = d0.BufferDesc.Width; d->Height = d0.BufferDesc.Height;
    d->Format = d0.BufferDesc.Format; d->Stereo = FALSE;
    d->SampleDesc = d0.SampleDesc; d->BufferUsage = d0.BufferUsage;
    d->BufferCount = d0.BufferCount; d->Scaling = DXGI_SCALING_STRETCH;
    d->SwapEffect = w->has_desc1 ? w->desc1.SwapEffect : d0.SwapEffect;
    d->AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    d->Flags = d0.Flags | (w->wait_sem ? DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT : 0);
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE sc_fsdesc(sc_wrap *w, DXGI_SWAP_CHAIN_FULLSCREEN_DESC *d)
{
    DXGI_SWAP_CHAIN_DESC d0;
    HRESULT hr;
    if (w->real1) return w->real1->lpVtbl->GetFullscreenDesc(w->real1, d);
    if (!d) return E_POINTER;
    hr = w->real->lpVtbl->GetDesc(w->real, &d0);
    if (FAILED(hr)) return hr;
    d->RefreshRate = d0.BufferDesc.RefreshRate;
    d->ScanlineOrdering = d0.BufferDesc.ScanlineOrdering;
    d->Scaling = d0.BufferDesc.Scaling;
    d->Windowed = d0.Windowed;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE sc_hwnd(sc_wrap *w, HWND *h)
{
    DXGI_SWAP_CHAIN_DESC d0;
    HRESULT hr;
    if (w->real1) return w->real1->lpVtbl->GetHwnd(w->real1, h);
    if (!h) return E_POINTER;
    if (w->hwnd) { *h = w->hwnd; return S_OK; }
    hr = w->real->lpVtbl->GetDesc(w->real, &d0);
    if (SUCCEEDED(hr)) *h = d0.OutputWindow;
    return hr;
}
static HRESULT STDMETHODCALLTYPE sc_corewnd(sc_wrap *w, REFIID iid, void **p)
{
    if (w->real1) return w->real1->lpVtbl->GetCoreWindow(w->real1, iid, p);
    if (p) *p = NULL;
    return VX_DXGI_ERROR_UNSUPPORTED;
}
static HRESULT STDMETHODCALLTYPE sc_present1(sc_wrap *w, UINT sync, UINT fl, const DXGI_PRESENT_PARAMETERS *pp)
{
    HRESULT hr;
    UINT clean = fl & ~DXGI_PRESENT_ALLOW_TEARING;
    if (w->real1) hr = w->real1->lpVtbl->Present1(w->real1, sync, clean, pp);
    else hr = w->real->lpVtbl->Present(w->real, sync, clean & ~0x8u);
    if (SUCCEEDED(hr) && w->wait_sem) ReleaseSemaphore(w->wait_sem, 1, NULL);
    return hr;
}
static BOOL STDMETHODCALLTYPE sc_mono(sc_wrap *w) { return w->real1 ? w->real1->lpVtbl->IsTemporaryMonoSupported(w->real1) : FALSE; }
static HRESULT STDMETHODCALLTYPE sc_rest_out(sc_wrap *w, IDXGIOutput **o)
{
    if (w->real1) return w->real1->lpVtbl->GetRestrictToOutput(w->real1, o);
    if (o) *o = NULL;
    return VX_DXGI_ERROR_NOT_FOUND;
}
static HRESULT STDMETHODCALLTYPE sc_setbg(sc_wrap *w, const DXGI_RGBA *c) { return w->real1 ? w->real1->lpVtbl->SetBackgroundColor(w->real1, c) : S_OK; }
static HRESULT STDMETHODCALLTYPE sc_getbg(sc_wrap *w, DXGI_RGBA *c)
{
    if (w->real1) return w->real1->lpVtbl->GetBackgroundColor(w->real1, c);
    if (c) vx_memset(c, 0, sizeof(*c));
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE sc_setrot(sc_wrap *w, DXGI_MODE_ROTATION r) { return w->real1 ? w->real1->lpVtbl->SetRotation(w->real1, r) : S_OK; }
static HRESULT STDMETHODCALLTYPE sc_getrot(sc_wrap *w, DXGI_MODE_ROTATION *r)
{
    if (w->real1) return w->real1->lpVtbl->GetRotation(w->real1, r);
    if (r) *r = DXGI_MODE_ROTATION_IDENTITY;
    return S_OK;
}
/* IDXGISwapChain2 */
static HRESULT STDMETHODCALLTYPE sc_setsrc(sc_wrap *w, UINT wd, UINT ht) { return w->real2 ? w->real2->lpVtbl->SetSourceSize(w->real2, wd, ht) : S_OK; }
static HRESULT STDMETHODCALLTYPE sc_getsrc(sc_wrap *w, UINT *wd, UINT *ht)
{
    DXGI_SWAP_CHAIN_DESC d0;
    if (w->real2) return w->real2->lpVtbl->GetSourceSize(w->real2, wd, ht);
    if (!wd || !ht) return E_POINTER;
    if (FAILED(w->real->lpVtbl->GetDesc(w->real, &d0))) return E_FAIL;
    *wd = d0.BufferDesc.Width; *ht = d0.BufferDesc.Height;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE sc_setlat(sc_wrap *w, UINT lat)
{
    UINT prev;
    if (w->real2 && w->native_waitable) return w->real2->lpVtbl->SetMaximumFrameLatency(w->real2, lat);
    if (!lat || lat > 16) return VX_DXGI_ERROR_INVALID_CALL;
    prev = w->max_latency ? w->max_latency : 1;
    w->max_latency = lat;
    /* Keep emulated semaphore count aligned when latency increases so callers
     * waiting for N frames before Present do not deadlock on frame 2. */
    if (w->wait_sem && lat > prev)
        ReleaseSemaphore(w->wait_sem, (LONG)(lat - prev), NULL);
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE sc_getlat(sc_wrap *w, UINT *lat)
{
    if (w->real2 && w->native_waitable) return w->real2->lpVtbl->GetMaximumFrameLatency(w->real2, lat);
    if (!lat) return E_POINTER;
    *lat = w->max_latency ? w->max_latency : 1;
    return S_OK;
}
static IUnknown *unwrap_device(IUnknown *u)
{
    typedef IUnknown *(WINAPI *unwrap_fn)(IUnknown *);
    HMODULE d11;
    unwrap_fn fn;
    if (!u) return NULL;
    d11 = GetModuleHandleW(L"d11vx.dll");
    fn = d11 ? (unwrap_fn)(void *)GetProcAddress(d11, "VxD3D11UnwrapDevice") : NULL;
    return fn ? fn(u) : u;
}

static HANDLE STDMETHODCALLTYPE sc_waitobj(sc_wrap *w)
{
    HANDLE dup = NULL;
    if (w->real2 && w->native_waitable) return w->real2->lpVtbl->GetFrameLatencyWaitableObject(w->real2);
    if (!w->wait_sem) {
        LONG init_cnt = (LONG)(w->max_latency ? w->max_latency : 1);
        HANDLE sem = CreateSemaphoreW(NULL, init_cnt, 16, NULL);
        if (sem && InterlockedCompareExchangePointer(&w->wait_sem, sem, NULL) != NULL) CloseHandle(sem);
    }
    if (w->wait_sem) DuplicateHandle(GetCurrentProcess(), w->wait_sem, GetCurrentProcess(), &dup, 0, FALSE, DUPLICATE_SAME_ACCESS);
    return dup;
}
static HRESULT STDMETHODCALLTYPE sc_setmat(sc_wrap *w, const DXGI_MATRIX_3X2_F *m) { return w->real2 ? w->real2->lpVtbl->SetMatrixTransform(w->real2, m) : S_OK; }
static HRESULT STDMETHODCALLTYPE sc_getmat(sc_wrap *w, DXGI_MATRIX_3X2_F *m)
{
    if (w->real2) return w->real2->lpVtbl->GetMatrixTransform(w->real2, m);
    if (m) { vx_memset(m, 0, sizeof(*m)); m->_11 = m->_22 = 1.0f; }
    return S_OK;
}
/* IDXGISwapChain3..4 */
static UINT STDMETHODCALLTYPE sc_backidx(sc_wrap *w)
    { return w->real3 ? w->real3->lpVtbl->GetCurrentBackBufferIndex(w->real3) : 0; }
static HRESULT STDMETHODCALLTYPE sc_chkcs(sc_wrap *w, DXGI_COLOR_SPACE_TYPE cs, UINT *sup)
{
    if (w->real3) return w->real3->lpVtbl->CheckColorSpaceSupport(w->real3, cs, sup);
    if (!sup) return E_POINTER;
    *sup = (cs == DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709) ? DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT : 0;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE sc_setcs(sc_wrap *w, DXGI_COLOR_SPACE_TYPE cs)
{
    if (w->real3) return w->real3->lpVtbl->SetColorSpace1(w->real3, cs);
    w->colorspace = cs;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE sc_resize1(sc_wrap *w, UINT cnt, UINT wd, UINT ht, DXGI_FORMAT fmt, UINT fl, const UINT *nm, IUnknown *const *pq)
{
    UINT cfl = clean_sc_flags(w, fl);
    if (w->real3) {
        if (pq && cnt > 0 && cnt <= 16) {
            IUnknown *raw_pq[16];
            UINT i;
            for (i = 0; i < cnt; i++) raw_pq[i] = unwrap_device(pq[i]);
            return w->real3->lpVtbl->ResizeBuffers1(w->real3, cnt, wd, ht, fmt, cfl, nm, raw_pq);
        }
        return w->real3->lpVtbl->ResizeBuffers1(w->real3, cnt, wd, ht, fmt, cfl, nm, pq);
    }
    return w->real->lpVtbl->ResizeBuffers(w->real, cnt, wd, ht, fmt, cfl);
}
static HRESULT STDMETHODCALLTYPE sc_hdr(sc_wrap *w, DXGI_HDR_METADATA_TYPE t, UINT sz, void *d)
    { return w->real4 ? w->real4->lpVtbl->SetHDRMetaData(w->real4, t, sz, d) : S_OK; }

static const void *const g_sc_vtbl[41] = {
    (void *)sc_qi, (void *)sc_addref, (void *)sc_release,
    (void *)sc_setpd, (void *)sc_setpdi, (void *)sc_getpd, (void *)sc_parent,
    (void *)sc_device, (void *)sc_present, (void *)sc_getbuf, (void *)sc_setfs, (void *)sc_getfs,
    (void *)sc_desc0, (void *)sc_resize, (void *)sc_resizetgt, (void *)sc_out, (void *)sc_stats, (void *)sc_lastp,
    (void *)sc_desc1, (void *)sc_fsdesc, (void *)sc_hwnd, (void *)sc_corewnd, (void *)sc_present1,
    (void *)sc_mono, (void *)sc_rest_out, (void *)sc_setbg, (void *)sc_getbg, (void *)sc_setrot, (void *)sc_getrot,
    (void *)sc_setsrc, (void *)sc_getsrc, (void *)sc_setlat, (void *)sc_getlat, (void *)sc_waitobj,
    (void *)sc_setmat, (void *)sc_getmat,
    (void *)sc_backidx, (void *)sc_chkcs, (void *)sc_setcs, (void *)sc_resize1, (void *)sc_hdr
};

static HRESULT wrap_swapchain(IDXGISwapChain *base, HWND hwnd, const DXGI_SWAP_CHAIN_DESC1 *d1,
                              const DXGI_SWAP_CHAIN_FULLSCREEN_DESC *fsd, HANDLE wait_sem,
                              BOOL native_waitable, REFIID iid, void **out)
{
    sc_wrap *w;
    HRESULT hr;
    if (!out) return E_POINTER;
    *out = NULL;
    if (!base) return E_INVALIDARG;
    w = dx_zalloc(sizeof(*w));
    if (!w) { if (wait_sem) CloseHandle(wait_sem); return E_OUTOFMEMORY; }
    w->vtbl = g_sc_vtbl;
    w->refs = 1;
    (w->real = base)->lpVtbl->AddRef(base);
    base->lpVtbl->QueryInterface(base, &g_iid_sc1, (void **)&w->real1);
    base->lpVtbl->QueryInterface(base, &g_iid_sc2, (void **)&w->real2);
    base->lpVtbl->QueryInterface(base, &g_iid_sc3, (void **)&w->real3);
    base->lpVtbl->QueryInterface(base, &g_iid_sc4, (void **)&w->real4);
    w->hwnd = hwnd;
    if (d1) { w->desc1 = *d1; w->has_desc1 = TRUE; }
    if (fsd) w->fsdesc = *fsd; else w->fsdesc.Windowed = TRUE;
    w->wait_sem = wait_sem;
    w->native_waitable = native_waitable;
    w->max_latency = 1;
    hr = iid ? sc_qi(w, iid, out) : ((*out = w), sc_addref(w), S_OK);
    sc_release(w);
    return hr;
}

/* ---- IDXGIFactory6 wrapper ------------------------------------------------ */
typedef struct {
    const void *const *vtbl;
    LONG refs;
    IDXGIFactory *real;
    IDXGIFactory1 *real1;
    IDXGIFactory2 *real2;
    IDXGIFactory3 *real3;
    IDXGIFactory4 *real4;
    IDXGIFactory5 *real5;
    IDXGIFactory6 *real6;
    UINT flags;
} fac_wrap;

static HRESULT STDMETHODCALLTYPE fw_qi(fac_wrap *w, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!iid) return E_INVALIDARG;
    if (IsEqualGUID(iid, &g_iid_unk) || IsEqualGUID(iid, &g_iid_dxgiobj) ||
        IsEqualGUID(iid, &g_iid_fac0) || IsEqualGUID(iid, &g_iid_fac1) ||
        IsEqualGUID(iid, &g_iid_fac2) || IsEqualGUID(iid, &g_iid_fac3) ||
        IsEqualGUID(iid, &g_iid_fac4) || IsEqualGUID(iid, &g_iid_fac5) ||
        IsEqualGUID(iid, &g_iid_fac6)) {
        InterlockedIncrement(&w->refs);
        *out = w;
        return S_OK;
    }
    return w->real->lpVtbl->QueryInterface(w->real, iid, out);
}
static ULONG STDMETHODCALLTYPE fw_addref(fac_wrap *w) { return (ULONG)InterlockedIncrement(&w->refs); }
static ULONG STDMETHODCALLTYPE fw_release(fac_wrap *w)
{
    LONG n = InterlockedDecrement(&w->refs);
    if (!n) {
        DX_REL(w->real6); DX_REL(w->real5); DX_REL(w->real4); DX_REL(w->real3);
        DX_REL(w->real2); DX_REL(w->real1); DX_REL(w->real);
        dx_free(w);
    }
    return (ULONG)n;
}
static HRESULT STDMETHODCALLTYPE fw_setpd(fac_wrap *w, REFGUID g, UINT s, const void *d) { return w->real->lpVtbl->SetPrivateData(w->real, g, s, d); }
static HRESULT STDMETHODCALLTYPE fw_setpdi(fac_wrap *w, REFGUID g, const IUnknown *o) { return w->real->lpVtbl->SetPrivateDataInterface(w->real, g, o); }
static HRESULT STDMETHODCALLTYPE fw_getpd(fac_wrap *w, REFGUID g, UINT *s, void *d) { return w->real->lpVtbl->GetPrivateData(w->real, g, s, d); }
static HRESULT STDMETHODCALLTYPE fw_parent(fac_wrap *w, REFIID iid, void **p) { return w->real->lpVtbl->GetParent(w->real, iid, p); }
static HRESULT STDMETHODCALLTYPE fw_enum0(fac_wrap *w, UINT idx, IDXGIAdapter **out)
{
    IDXGIAdapter *raw = NULL;
    HRESULT hr;
    if (!out) return E_POINTER;
    *out = NULL;
    hr = w->real->lpVtbl->EnumAdapters(w->real, idx, &raw);
    if (FAILED(hr) || !raw) return hr;
    hr = wrap_adapter(raw, &g_iid_adp0, (void **)out);
    DX_REL(raw);
    return hr;
}
static HRESULT STDMETHODCALLTYPE fw_mkwnd(fac_wrap *w, HWND h, UINT fl) { return w->real->lpVtbl->MakeWindowAssociation(w->real, h, fl); }
static HRESULT STDMETHODCALLTYPE fw_getwnd(fac_wrap *w, HWND *h) { return w->real->lpVtbl->GetWindowAssociation(w->real, h); }
static HRESULT STDMETHODCALLTYPE fw_createsc0(fac_wrap *w, IUnknown *dev, DXGI_SWAP_CHAIN_DESC *desc, IDXGISwapChain **out)
{
    DXGI_SWAP_CHAIN_DESC copy;
    IDXGISwapChain *raw = NULL;
    HANDLE sem = NULL;
    BOOL want_wait = FALSE, native_wait = FALSE;
    HRESULT hr;
    if (!out) return E_POINTER;
    *out = NULL;
    if (!desc) return VX_DXGI_ERROR_INVALID_CALL;
    copy = *desc;
    want_wait = (copy.Flags & DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT) != 0;
    if (!w->real5) copy.Flags &= ~DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;
    if (!w->real3) copy.Flags &= ~DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
    if (!w->real4 && copy.SwapEffect == DXGI_SWAP_EFFECT_FLIP_DISCARD)
        copy.SwapEffect = w->real2 ? DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL : DXGI_SWAP_EFFECT_DISCARD;
    if (!w->real2 && copy.SwapEffect == DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL)
        copy.SwapEffect = DXGI_SWAP_EFFECT_SEQUENTIAL;
    {
        IUnknown *raw_dev = unwrap_device(dev);
        hr = w->real->lpVtbl->CreateSwapChain(w->real, raw_dev, &copy, &raw);
        if (FAILED(hr) && copy.SwapEffect == DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL) {
            copy.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
            copy.Flags &= ~DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
            hr = w->real->lpVtbl->CreateSwapChain(w->real, raw_dev, &copy, &raw);
        }
    }
    if (FAILED(hr) || !raw) return hr;
    native_wait = w->real3 != NULL && (copy.Flags & DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT) != 0;
    if (want_wait && !native_wait) sem = CreateSemaphoreW(NULL, 1, 16, NULL);
    hr = wrap_swapchain(raw, copy.OutputWindow, NULL, NULL, sem, native_wait, &g_iid_sc0, (void **)out);
    DX_REL(raw);
    return hr;
}
static HRESULT STDMETHODCALLTYPE fw_swadp(fac_wrap *w, HMODULE m, IDXGIAdapter **out)
{
    IDXGIAdapter *raw = NULL;
    HRESULT hr;
    if (!out) return E_POINTER;
    *out = NULL;
    hr = w->real->lpVtbl->CreateSoftwareAdapter(w->real, m, &raw);
    if (FAILED(hr) || !raw) return hr;
    hr = wrap_adapter(raw, &g_iid_adp0, (void **)out);
    DX_REL(raw);
    return hr;
}
static HRESULT STDMETHODCALLTYPE fw_enum1(fac_wrap *w, UINT idx, IDXGIAdapter1 **out)
{
    IDXGIAdapter1 *raw = NULL;
    HRESULT hr;
    if (!out) return E_POINTER;
    *out = NULL;
    if (!w->real1) return fw_enum0(w, idx, (IDXGIAdapter **)out);
    hr = w->real1->lpVtbl->EnumAdapters1(w->real1, idx, &raw);
    if (FAILED(hr) || !raw) return hr;
    hr = wrap_adapter((IDXGIAdapter *)raw, &g_iid_adp1, (void **)out);
    DX_REL(raw);
    return hr;
}
static BOOL STDMETHODCALLTYPE fw_iscur(fac_wrap *w) { return w->real1 ? w->real1->lpVtbl->IsCurrent(w->real1) : TRUE; }
static BOOL STDMETHODCALLTYPE fw_stereo(fac_wrap *w) { return w->real2 ? w->real2->lpVtbl->IsWindowedStereoEnabled(w->real2) : FALSE; }
static HRESULT STDMETHODCALLTYPE fw_createsc_hwnd(fac_wrap *w, IUnknown *dev, HWND hwnd, const DXGI_SWAP_CHAIN_DESC1 *d1,
                                                 const DXGI_SWAP_CHAIN_FULLSCREEN_DESC *fsd, IDXGIOutput *restr, IDXGISwapChain1 **out)
{
    DXGI_SWAP_CHAIN_DESC1 c1;
    IDXGISwapChain1 *raw1 = NULL;
    IDXGISwapChain *raw0 = NULL;
    HANDLE sem = NULL;
    BOOL want_wait = FALSE, native_wait = FALSE;
    HRESULT hr;
    if (!out) return E_POINTER;
    *out = NULL;
    if (!dev || !d1) return VX_DXGI_ERROR_INVALID_CALL;
    c1 = *d1;
    want_wait = (c1.Flags & DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT) != 0;
    if (!w->real5) c1.Flags &= ~DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;
    if (!w->real3) c1.Flags &= ~DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
    if (w->real2) {
        IDXGIOutput *raw_restr = unwrap_output(restr);
        IUnknown *raw_dev = unwrap_device(dev);
        if (!w->real4 && c1.SwapEffect == DXGI_SWAP_EFFECT_FLIP_DISCARD)
            c1.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
        if (!w->real3 && c1.Scaling == DXGI_SCALING_NONE)
            c1.Scaling = DXGI_SCALING_STRETCH;
        hr = w->real2->lpVtbl->CreateSwapChainForHwnd(w->real2, raw_dev, hwnd, &c1, fsd, raw_restr, &raw1);
        if (FAILED(hr) && (c1.SwapEffect == DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL || c1.SwapEffect == DXGI_SWAP_EFFECT_FLIP_DISCARD)) {
            c1.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
            c1.Flags &= ~DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
            if (c1.Scaling == DXGI_SCALING_NONE) c1.Scaling = DXGI_SCALING_STRETCH;
            hr = w->real2->lpVtbl->CreateSwapChainForHwnd(w->real2, raw_dev, hwnd, &c1, fsd, raw_restr, &raw1);
        }
        if (FAILED(hr) || !raw1) return hr;
        native_wait = w->real3 != NULL && (c1.Flags & DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT) != 0;
        if (want_wait && !native_wait) sem = CreateSemaphoreW(NULL, 1, 16, NULL);
        hr = wrap_swapchain((IDXGISwapChain *)raw1, hwnd, d1, fsd, sem, native_wait, &g_iid_sc1, (void **)out);
        DX_REL(raw1);
        return hr;
    }
    /* DXGI 1.1 path (Vista SP2 / Win7 without KB2670838) */
    {
        DXGI_SWAP_CHAIN_DESC d0;
        vx_memset(&d0, 0, sizeof(d0));
        d0.BufferDesc.Width = c1.Width;
        d0.BufferDesc.Height = c1.Height;
        d0.BufferDesc.Format = c1.Format;
        if (fsd) {
            d0.BufferDesc.RefreshRate = fsd->RefreshRate;
            d0.BufferDesc.ScanlineOrdering = fsd->ScanlineOrdering;
            d0.BufferDesc.Scaling = fsd->Scaling;
            d0.Windowed = fsd->Windowed;
        } else d0.Windowed = TRUE;
        d0.SampleDesc = c1.SampleDesc;
        d0.BufferUsage = c1.BufferUsage;
        d0.BufferCount = c1.BufferCount ? c1.BufferCount : 2;
        d0.OutputWindow = hwnd;
        d0.SwapEffect = (c1.SwapEffect == DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL || c1.SwapEffect == DXGI_SWAP_EFFECT_SEQUENTIAL)
                        ? DXGI_SWAP_EFFECT_SEQUENTIAL : DXGI_SWAP_EFFECT_DISCARD;
        d0.Flags = c1.Flags;
        hr = w->real->lpVtbl->CreateSwapChain(w->real, unwrap_device(dev), &d0, &raw0);
        if (FAILED(hr) || !raw0) return hr;
        if (want_wait) sem = CreateSemaphoreW(NULL, 1, 16, NULL);
        hr = wrap_swapchain(raw0, hwnd, d1, fsd, sem, FALSE, &g_iid_sc1, (void **)out);
        DX_REL(raw0);
        return hr;
    }
}
static HRESULT STDMETHODCALLTYPE fw_createsc_cw(fac_wrap *w, IUnknown *dev, IUnknown *cw, const DXGI_SWAP_CHAIN_DESC1 *d1, IDXGIOutput *r, IDXGISwapChain1 **out)
{
    if (w->real2) return w->real2->lpVtbl->CreateSwapChainForCoreWindow(w->real2, unwrap_device(dev), cw, d1, unwrap_output(r), out);
    if (out) *out = NULL;
    return VX_DXGI_ERROR_UNSUPPORTED;
}
static HRESULT STDMETHODCALLTYPE fw_shared_luid(fac_wrap *w, HANDLE h, LUID *luid)
{
    if (w->real2) return w->real2->lpVtbl->GetSharedResourceAdapterLuid(w->real2, h, luid);
    return VX_DXGI_ERROR_UNSUPPORTED;
}
static HRESULT STDMETHODCALLTYPE fw_reg_sw(fac_wrap *w, HWND h, UINT m, DWORD *ck)
    { if (w->real2) return w->real2->lpVtbl->RegisterStereoStatusWindow(w->real2, h, m, ck); if (ck) *ck = 1; return S_OK; }
static HRESULT STDMETHODCALLTYPE fw_reg_se(fac_wrap *w, HANDLE e, DWORD *ck)
    { if (w->real2) return w->real2->lpVtbl->RegisterStereoStatusEvent(w->real2, e, ck); if (ck) *ck = 1; return S_OK; }
static void STDMETHODCALLTYPE fw_unreg_s(fac_wrap *w, DWORD ck)
    { if (w->real2) w->real2->lpVtbl->UnregisterStereoStatus(w->real2, ck); }
static HRESULT STDMETHODCALLTYPE fw_reg_ow(fac_wrap *w, HWND h, UINT m, DWORD *ck)
    { if (w->real2) return w->real2->lpVtbl->RegisterOcclusionStatusWindow(w->real2, h, m, ck); if (ck) *ck = 1; return S_OK; }
static HRESULT STDMETHODCALLTYPE fw_reg_oe(fac_wrap *w, HANDLE e, DWORD *ck)
    { if (w->real2) return w->real2->lpVtbl->RegisterOcclusionStatusEvent(w->real2, e, ck); if (ck) *ck = 1; return S_OK; }
static void STDMETHODCALLTYPE fw_unreg_o(fac_wrap *w, DWORD ck)
    { if (w->real2) w->real2->lpVtbl->UnregisterOcclusionStatus(w->real2, ck); }
static HRESULT STDMETHODCALLTYPE fw_createsc_comp(fac_wrap *w, IUnknown *dev, const DXGI_SWAP_CHAIN_DESC1 *d1, IDXGIOutput *restr, IDXGISwapChain1 **out)
{
    DXGI_SWAP_CHAIN_DESC1 c1;
    IDXGISwapChain1 *raw1 = NULL;
    HANDLE sem = NULL;
    BOOL want_wait = FALSE, native_wait = FALSE;
    HRESULT hr;
    if (!out) return E_POINTER;
    *out = NULL;
    if (!w->real2) return VX_DXGI_ERROR_UNSUPPORTED;
    if (!d1) return VX_DXGI_ERROR_INVALID_CALL;
    c1 = *d1;
    want_wait = (c1.Flags & DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT) != 0;
    if (!w->real5) c1.Flags &= ~DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;
    if (!w->real3) c1.Flags &= ~DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
    if (!w->real4 && c1.SwapEffect == DXGI_SWAP_EFFECT_FLIP_DISCARD)
        c1.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    hr = w->real2->lpVtbl->CreateSwapChainForComposition(w->real2, unwrap_device(dev), &c1, unwrap_output(restr), &raw1);
    if (FAILED(hr) || !raw1) return hr;
    native_wait = w->real3 != NULL && want_wait;
    if (want_wait && !native_wait) sem = CreateSemaphoreW(NULL, 1, 16, NULL);
    hr = wrap_swapchain((IDXGISwapChain *)raw1, NULL, d1, NULL, sem, native_wait, &g_iid_sc1, (void **)out);
    DX_REL(raw1);
    return hr;
}
static UINT STDMETHODCALLTYPE fw_cflags(fac_wrap *w) { return w->real3 ? w->real3->lpVtbl->GetCreationFlags(w->real3) : w->flags; }
static HRESULT get_adp_desc_safe(fac_wrap *w, IDXGIAdapter1 *a, DXGI_ADAPTER_DESC *d0)
{
    if (w->real1) {
        DXGI_ADAPTER_DESC1 d1;
        HRESULT hr = a->lpVtbl->GetDesc1(a, &d1);
        if (SUCCEEDED(hr)) vx_memcpy(d0, &d1, sizeof(*d0));
        return hr;
    }
    return ((IDXGIAdapter *)a)->lpVtbl->GetDesc((IDXGIAdapter *)a, d0);
}
static HRESULT STDMETHODCALLTYPE fw_by_luid(fac_wrap *w, LUID luid, REFIID iid, void **out)
{
    UINT i;
    if (w->real4) {
        IDXGIAdapter *raw = NULL;
        HRESULT hr = w->real4->lpVtbl->EnumAdapterByLuid(w->real4, luid, &g_iid_adp0, (void **)&raw);
        if (FAILED(hr) || !raw) return hr;
        hr = wrap_adapter(raw, iid, out);
        DX_REL(raw);
        return hr;
    }
    if (!out) return E_POINTER;
    *out = NULL;
    for (i = 0; ; i++) {
        IDXGIAdapter1 *a = NULL;
        DXGI_ADAPTER_DESC d;
        HRESULT hr = w->real1 ? w->real1->lpVtbl->EnumAdapters1(w->real1, i, &a)
                              : w->real->lpVtbl->EnumAdapters(w->real, i, (IDXGIAdapter **)&a);
        if (FAILED(hr) || !a) break;
        if (SUCCEEDED(get_adp_desc_safe(w, a, &d)) &&
            d.AdapterLuid.LowPart == luid.LowPart && d.AdapterLuid.HighPart == luid.HighPart) {
            hr = wrap_adapter((IDXGIAdapter *)a, iid, out);
            DX_REL(a);
            return hr;
        }
        DX_REL(a);
    }
    return VX_DXGI_ERROR_NOT_FOUND;
}
static HRESULT STDMETHODCALLTYPE fw_warp(fac_wrap *w, REFIID iid, void **out)
{
    UINT i;
    if (w->real4) {
        IDXGIAdapter *raw = NULL;
        HRESULT hr = w->real4->lpVtbl->EnumWarpAdapter(w->real4, &g_iid_adp0, (void **)&raw);
        if (FAILED(hr) || !raw) return hr;
        hr = wrap_adapter(raw, iid, out);
        DX_REL(raw);
        return hr;
    }
    if (!out) return E_POINTER;
    *out = NULL;
    for (i = 0; ; i++) {
        IDXGIAdapter1 *a = NULL;
        DXGI_ADAPTER_DESC d;
        HRESULT hr = w->real1 ? w->real1->lpVtbl->EnumAdapters1(w->real1, i, &a)
                              : w->real->lpVtbl->EnumAdapters(w->real, i, (IDXGIAdapter **)&a);
        if (FAILED(hr) || !a) break;
        if (SUCCEEDED(get_adp_desc_safe(w, a, &d)) && d.VendorId == 0x1414 && d.DeviceId == 0x8c) {
            hr = wrap_adapter((IDXGIAdapter *)a, iid, out);
            DX_REL(a);
            return hr;
        }
        DX_REL(a);
    }
    /* Vista/Win7 DXGI does not enumerate Microsoft Basic Render Driver (0x1414/0x8c)
     * in EnumAdapters; fall back to creating a temporary D3D11 WARP device and
     * querying its IDXGIDevice::GetAdapter. */
    {
        WCHAR p[MAX_PATH];
        UINT n = GetSystemDirectoryW(p, MAX_PATH - 16);
        HMODULE d11 = GetModuleHandleW(L"d3d11.dll");
        if (!d11 && n && n < MAX_PATH - 16) {
            p[n] = '\\';
            vx_wcscpyn(p + n + 1, L"d3d11.dll", MAX_PATH - n - 1);
            d11 = LoadLibraryExW(p, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
        }
        if (d11) {
            typedef HRESULT (WINAPI *d11_create_fn)(IDXGIAdapter *, UINT, HMODULE, UINT, const UINT *, UINT, UINT, IUnknown **, UINT *, IUnknown **);
            d11_create_fn cfn = (d11_create_fn)(void *)GetProcAddress(d11, "D3D11CreateDevice");
            IUnknown *dev = NULL;
            if (cfn && SUCCEEDED(cfn(NULL, 5 /* D3D_DRIVER_TYPE_WARP */, NULL, 0, NULL, 0, 7 /* D3D11_SDK_VERSION */, &dev, NULL, NULL)) && dev) {
                static const GUID iid_dxgi_dev = { 0x54ec77fa, 0x1377, 0x44e6, { 0x8c, 0x32, 0x88, 0xfd, 0x5f, 0x44, 0xc8, 0x4c } };
                IDXGIDevice *dd = NULL;
                if (SUCCEEDED(dev->lpVtbl->QueryInterface(dev, &iid_dxgi_dev, (void **)&dd)) && dd) {
                    IDXGIAdapter *raw = NULL;
                    if (SUCCEEDED(dd->lpVtbl->GetAdapter(dd, &raw)) && raw) {
                        HRESULT hr = wrap_adapter(raw, iid, out);
                        DX_REL(raw);
                        DX_REL(dd);
                        DX_REL(dev);
                        return hr;
                    }
                    DX_REL(dd);
                }
                DX_REL(dev);
            }
        }
    }
    return VX_DXGI_ERROR_NOT_FOUND;
}
static HRESULT STDMETHODCALLTYPE fw_chkfeat(fac_wrap *w, DXGI_FEATURE feat, void *data, UINT sz)
{
    if (w->real5) return w->real5->lpVtbl->CheckFeatureSupport(w->real5, feat, data, sz);
    if (feat == DXGI_FEATURE_PRESENT_ALLOW_TEARING && data && sz == sizeof(BOOL)) {
        *(BOOL *)data = FALSE;
        return S_OK;
    }
    return VX_DXGI_ERROR_UNSUPPORTED;
}
static HRESULT STDMETHODCALLTYPE fw_by_pref(fac_wrap *w, UINT idx, DXGI_GPU_PREFERENCE pref, REFIID iid, void **out)
{
    typedef struct { IDXGIAdapter1 *a; SIZE_T vram; UINT is_sw; } adp_item;
    adp_item list[16];
    UINT n = 0, i, j;
    HRESULT hr;
    if (w->real6) {
        IDXGIAdapter *raw = NULL;
        hr = w->real6->lpVtbl->EnumAdapterByGpuPreference(w->real6, idx, pref, &g_iid_adp0, (void **)&raw);
        if (FAILED(hr) || !raw) return hr;
        hr = wrap_adapter(raw, iid, out);
        DX_REL(raw);
        return hr;
    }
    if (!out) return E_POINTER;
    *out = NULL;
    for (i = 0; n < 16; i++) {
        IDXGIAdapter1 *a = NULL;
        DXGI_ADAPTER_DESC d;
        hr = w->real1 ? w->real1->lpVtbl->EnumAdapters1(w->real1, i, &a)
                              : w->real->lpVtbl->EnumAdapters(w->real, i, (IDXGIAdapter **)&a);
        if (FAILED(hr) || !a) break;
        list[n].a = a;
        list[n].vram = 0;
        list[n].is_sw = 0;
        if (SUCCEEDED(get_adp_desc_safe(w, a, &d))) {
            list[n].vram = d.DedicatedVideoMemory;
            list[n].is_sw = (d.VendorId == 0x1414 && d.DeviceId == 0x8c) ? 1 : 0;
        }
        n++;
    }
    if (pref == DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE || pref == DXGI_GPU_PREFERENCE_MINIMUM_POWER) {
        for (i = 0; i < n; i++) {
            for (j = i + 1; j < n; j++) {
                BOOL swap = FALSE;
                if (list[i].is_sw != list[j].is_sw) swap = list[i].is_sw > list[j].is_sw;
                else if (pref == DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE) swap = list[j].vram > list[i].vram;
                else swap = list[j].vram < list[i].vram;
                if (swap) { adp_item t = list[i]; list[i] = list[j]; list[j] = t; }
            }
        }
    }
    hr = idx < n ? wrap_adapter((IDXGIAdapter *)list[idx].a, iid, out) : VX_DXGI_ERROR_NOT_FOUND;
    for (i = 0; i < n; i++) DX_REL(list[i].a);
    return hr;
}

static const void *const g_fac_vtbl[30] = {
    (void *)fw_qi, (void *)fw_addref, (void *)fw_release,
    (void *)fw_setpd, (void *)fw_setpdi, (void *)fw_getpd, (void *)fw_parent,
    (void *)fw_enum0, (void *)fw_mkwnd, (void *)fw_getwnd, (void *)fw_createsc0, (void *)fw_swadp,
    (void *)fw_enum1, (void *)fw_iscur,
    (void *)fw_stereo, (void *)fw_createsc_hwnd, (void *)fw_createsc_cw, (void *)fw_shared_luid,
    (void *)fw_reg_sw, (void *)fw_reg_se, (void *)fw_unreg_s,
    (void *)fw_reg_ow, (void *)fw_reg_oe, (void *)fw_unreg_o,
    (void *)fw_createsc_comp, (void *)fw_cflags,
    (void *)fw_by_luid, (void *)fw_warp, (void *)fw_chkfeat, (void *)fw_by_pref
};

static HRESULT wrap_factory(IUnknown *base, UINT flags, REFIID iid, void **out)
{
    fac_wrap *w;
    HRESULT hr;
    if (!out) return E_POINTER;
    *out = NULL;
    if (!base) return E_INVALIDARG;
    if (*(const void **)base == g_fac_vtbl) {
        return fw_qi((fac_wrap *)base, iid ? iid : &g_iid_fac0, out);
    }
    w = dx_zalloc(sizeof(*w));
    if (!w) return E_OUTOFMEMORY;
    w->vtbl = g_fac_vtbl;
    w->refs = 1;
    w->flags = flags;
    if (FAILED(base->lpVtbl->QueryInterface(base, &g_iid_fac0, (void **)&w->real))) {
        dx_free(w);
        return E_NOINTERFACE;
    }
    base->lpVtbl->QueryInterface(base, &g_iid_fac1, (void **)&w->real1);
    base->lpVtbl->QueryInterface(base, &g_iid_fac2, (void **)&w->real2);
    base->lpVtbl->QueryInterface(base, &g_iid_fac3, (void **)&w->real3);
    base->lpVtbl->QueryInterface(base, &g_iid_fac4, (void **)&w->real4);
    base->lpVtbl->QueryInterface(base, &g_iid_fac5, (void **)&w->real5);
    base->lpVtbl->QueryInterface(base, &g_iid_fac6, (void **)&w->real6);
    hr = fw_qi(w, iid ? iid : &g_iid_fac0, out);
    fw_release(w);
    return hr;
}

static HRESULT create_wrapped_factory(const char *proc, UINT flags, BOOL has_flags, REFIID riid, void **out)
{
    typedef HRESULT (WINAPI *f2_fn)(UINT, REFIID, void **);
    typedef HRESULT (WINAPI *f1_fn)(REFIID, void **);
    HMODULE d = get_dxgi();
    IUnknown *raw = NULL;
    HRESULT hr;
    if (!out) return VX_DXGI_ERROR_INVALID_CALL;
    *out = NULL;
    if (!d) return VX_DXGI_ERROR_UNSUPPORTED;
    if (vx_shim_off(VX_SHIM_NO_DXGI)) {
        if (has_flags) {
            f2_fn f2 = (f2_fn)(void *)GetProcAddress(d, "CreateDXGIFactory2");
            if (f2) return f2(flags, riid, out);
        }
        {
            f1_fn f1 = (f1_fn)(void *)GetProcAddress(d, proc);
            if (!f1) f1 = (f1_fn)(void *)GetProcAddress(d, "CreateDXGIFactory1");
            if (!f1) f1 = (f1_fn)(void *)GetProcAddress(d, "CreateDXGIFactory");
            return f1 ? f1(riid, out) : VX_DXGI_ERROR_UNSUPPORTED;
        }
    }
    if (has_flags) {
        f2_fn f2 = (f2_fn)(void *)GetProcAddress(d, "CreateDXGIFactory2");
        if (f2) {
            /* Win8.1 CreateDXGIFactory2 requires IID_IDXGIFactory2+ (rejects IID_IDXGIFactory)! */
            hr = f2(flags, &g_iid_fac2, (void **)&raw);
            if (FAILED(hr)) hr = f2(flags, &g_iid_fac1, (void **)&raw);
            if (SUCCEEDED(hr) && raw) {
                hr = wrap_factory(raw, flags, riid, out);
                raw->lpVtbl->Release(raw);
                return hr;
            }
        }
    }
    {
        /* Prefer CreateDXGIFactory1(IID_IDXGIFactory1) so DXGI 1.1/1.2+ interfaces
         * remain queryable on Win7+PU / Win8 / Win8.1 even when caller called CreateDXGIFactory. */
        f1_fn f1 = (f1_fn)(void *)GetProcAddress(d, "CreateDXGIFactory1");
        if (f1) {
            hr = f1(&g_iid_fac1, (void **)&raw);
            if (SUCCEEDED(hr) && raw) {
                hr = wrap_factory(raw, flags, riid, out);
                raw->lpVtbl->Release(raw);
                return hr;
            }
        }
        f1 = (f1_fn)(void *)GetProcAddress(d, proc);
        if (!f1) f1 = (f1_fn)(void *)GetProcAddress(d, "CreateDXGIFactory");
        if (!f1) return VX_DXGI_ERROR_UNSUPPORTED;
        hr = f1(&g_iid_fac0, (void **)&raw);
        if (FAILED(hr) || !raw) return hr;
        hr = wrap_factory(raw, flags, riid, out);
        raw->lpVtbl->Release(raw);
        return hr;
    }
}

VX_EXPORT HRESULT WINAPI vx_CreateDXGIFactory(REFIID riid, void **out)
{
    VX_TRACE("CreateDXGIFactory");
    return create_wrapped_factory("CreateDXGIFactory", 0, FALSE, riid, out);
}

VX_EXPORT HRESULT WINAPI vx_CreateDXGIFactory1(REFIID riid, void **out)
{
    VX_TRACE("CreateDXGIFactory1");
    return create_wrapped_factory("CreateDXGIFactory1", 0, FALSE, riid, out);
}

VX_EXPORT HRESULT WINAPI vx_CreateDXGIFactory2(UINT flags, REFIID riid, void **out)
{
    static volatile LONG dbg_tried;
    VX_TRACE("CreateDXGIFactory2");
    if (!out) return VX_DXGI_ERROR_INVALID_CALL;
    *out = NULL;
    if (flags & ~1u) return VX_DXGI_ERROR_INVALID_CALL;
    if ((flags & 1) && !InterlockedExchange(&dbg_tried, 1)) {
        WCHAR p[MAX_PATH];
        UINT n = GetSystemDirectoryW(p, MAX_PATH);
        if (n && n + 16 < MAX_PATH && !GetModuleHandleW(L"dxgidebug.dll")) {
            vx_wcscatn(p, L"\\dxgidebug.dll", MAX_PATH);
            LoadLibraryW(p);
        }
    }
    return create_wrapped_factory("CreateDXGIFactory1", flags, TRUE, riid, out);
}

VX_EXPORT HRESULT WINAPI vx_DXGIGetDebugInterface1(UINT flags, REFIID riid, void **out)
{
    typedef HRESULT (WINAPI *fn)(UINT, REFIID, void **);
    HMODULE d = get_dxgi();
    fn f = d ? (fn)(void *)GetProcAddress(d, "DXGIGetDebugInterface1") : NULL;
    if (f) return f(flags, riid, out);
    if (out) *out = NULL;
    return E_NOINTERFACE;
}

VX_EXPORT HRESULT WINAPI vx_DXGIDeclareAdapterRemovalSupport(void)
{
    VX_NATIVE_UPDATE(DXGI_DLL, DXGIDeclareAdapterRemovalSupport, HRESULT, (void), ());
    return S_OK;
}

/* Internal interop helpers used by d11vx.dll so D3D11CreateDevice ->
 * QueryInterface(IDXGIDevice) -> GetAdapter -> GetParent(IDXGIFactory2..6)
 * preserves dxvx wrappers end-to-end instead of bypassing dxvx.dll. */
VX_EXPORT IDXGIAdapter *WINAPI vx_VxDxgiUnwrapAdapter(IDXGIAdapter *a)
{
    if (a && *(const void **)a == g_adp_vtbl) return ((adp_wrap *)a)->real;
    return a;
}

VX_EXPORT HRESULT WINAPI vx_VxDxgiWrapAdapter(IDXGIAdapter *raw, REFIID iid, void **out)
{
    if (!raw || !out) return E_POINTER;
    if (*(const void **)raw == g_adp_vtbl)
        return ((IUnknown *)raw)->lpVtbl->QueryInterface((IUnknown *)raw, iid ? iid : &g_iid_adp0, out);
    return wrap_adapter(raw, iid ? iid : &g_iid_adp0, out);
}

VX_EXPORT HRESULT WINAPI vx_VxDxgiWrapSwapChain(IDXGISwapChain *raw, REFIID iid, void **out)
{
    if (!raw || !out) return E_POINTER;
    if (*(const void **)raw == g_sc_vtbl)
        return ((IUnknown *)raw)->lpVtbl->QueryInterface((IUnknown *)raw, iid ? iid : &g_iid_sc0, out);
    return wrap_swapchain(raw, NULL, NULL, NULL, NULL, FALSE, iid ? iid : &g_iid_sc0, out);
}
