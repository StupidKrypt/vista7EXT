/* dxvx.dll - what newer programs expect of dxgi.dll, on Windows Vista, 7, 8 and 8.1.
 *
 * A program gets Windows' own factory, adapters, outputs and swap chains, never a wrapper round one.
 * Objects of DXGI and Direct3D are handed back by one another (IDXGIDevice::GetAdapter,
 * IDXGIAdapter::GetParent, IDXGISwapChain::GetDevice, ID3D11DeviceChild::GetDevice), are given to
 * other DLLs (Direct2D, DirectComposition, Media Foundation, NVAPI), and are compared: a wrapper is
 * never the object the rest of Windows knows. What is new is added to the objects themselves:
 *   - An interface Windows lacks (IDXGIFactory2..6, IDXGISwapChain1..4) is one more interface of the
 *     same object, reached through its own QueryInterface (hook.c), whichever way the program came to it.
 *   - IDXGIFactory::CreateSwapChain & co. take what newer Windows takes (the flip model, a waitable
 *     object, tearing): Windows is asked first, then for the nearest thing it has (next_way).
 *   - IDXGISwapChain's Present, ResizeBuffers and GetDesc go with that (swapchain.c, frames.c).
 * For this, entries of dxgi.dll's vtables point here, in this process only. Classes have their own private
 * methods right behind the public ones (Vista's swap chain has 23, five more than IDXGISwapChain),
 * so a table cannot simply be made longer.
 *
 *   - Vista and 7 list no adapter on a PC without a graphics driver: there the software one (soft_adapter).
 *
 * An interface is offered when every method of it can do, or refuse, what Microsoft documents, and when having it
 * is better for a program than the E_NOINTERFACE that Windows 7, 8 and the first Windows 10 gave it. So:
 *   IDXGIFactory2..6  yes: programs stop without them (gpui needs 6, everything newer 2), and "no tearing" is
 *                     an answer of IDXGIFactory5's own.
 *   IDXGIFactory7     no: all it adds is an event for adapters that come and go, which nothing here can signal.
 *                     Programs then ask IsCurrent, which works.
 *   IDXGIAdapter3, 4  no: QueryVideoMemoryInfo is the budget the video memory manager of WDDM 2.0 gives a
 *                     process. An invented one makes an engine throw out textures, or never do so; without the
 *                     interface it goes by DXGI_ADAPTER_DESC (Unreal Engine, Chromium, Godot).
 *   IDXGIOutput1..6   no: nothing can duplicate the desktop here. OBS, given IDXGIOutput5, no longer tries
 *                     IDXGIOutput1, which 8 and 8.1 have.
 *   Direct3D 11.1 to 11.4: src/d11vx. */
#include "dxvx_int.h"
#include "compchain.h"

#define DXGI_DLL L"dxgi.dll"

const GUID dx_iid_fac0 = { 0x7b7166ec, 0x21c7, 0x44ae, { 0xb2, 0x1a, 0xc9, 0xae, 0x32, 0x1a, 0xe3, 0x69 } };
static const GUID g_fac[] = {   /* IDXGIFactory1 .. 6 */
    { 0x770aae78, 0xf26f, 0x4dba, { 0xa8, 0x29, 0x25, 0x3c, 0x83, 0xd1, 0xb3, 0x87 } },
    { 0x50c83a1c, 0xe072, 0x4c48, { 0x87, 0xb0, 0x36, 0x30, 0xfa, 0x36, 0xa6, 0xd0 } },
    { 0x25483823, 0xcd46, 0x4c7d, { 0x86, 0xca, 0x47, 0xaa, 0x95, 0xb8, 0x37, 0xbd } },
    { 0x1bc6ea02, 0xef36, 0x464f, { 0xbf, 0x0c, 0x21, 0xca, 0x39, 0xe5, 0x16, 0x8a } },
    { 0x7632e1f5, 0xee65, 0x4dca, { 0x87, 0xfd, 0x84, 0xcd, 0x75, 0xf8, 0x83, 0x8d } },
    { 0xc1b6694f, 0xff09, 0x44a9, { 0xb0, 0x3c, 0x77, 0x90, 0x0a, 0x0a, 0x1d, 0x17 } },
};
static const GUID g_iid_adp0 = { 0x2411e7e1, 0x12ac, 0x4ccf, { 0xbd, 0x14, 0x97, 0x98, 0xe8, 0x53, 0x4d, 0xc0 } };
static const GUID g_iid_adp1 = { 0x29038f61, 0x3839, 0x4626, { 0x91, 0xfd, 0x08, 0x68, 0x79, 0x01, 0x1a, 0x05 } };
#if VX_OS < 602
static const GUID g_iid_adp2 = { 0x0aa1ae0a, 0xfa0e, 0x4b84, { 0x86, 0x44, 0xe0, 0x5f, 0xf8, 0xe5, 0xac, 0xb5 } };
static const GUID g_iid_ddev = { 0x54ec77fa, 0x1377, 0x44e6, { 0x8c, 0x32, 0x88, 0xfd, 0x5f, 0x44, 0xc8, 0x4c } };  /* IDXGIDevice */
#endif
static const GUID g_iid_sc1  = { 0x790a45f7, 0x0d42, 0x4876, { 0x98, 0x3a, 0x0a, 0x55, 0xcf, 0xe6, 0xf4, 0xaa } };

/* (stays loaded: its tables are changed) */
static HMODULE get_dxgi(void)
{
    static HMODULE volatile mod;
    HMODULE m = mod, pin;
    if (m) return m;
    m = GetModuleHandleW(DXGI_DLL);
    if (!m) m = dx_system(DXGI_DLL);
    if (m) GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (LPCWSTR)m, &pin);
    return mod = m;
}

/* ---- The factory ---------------------------------------------------------- */
typedef struct {
    dx_tear t;
    /* Windows' own, NULL where it has none; no references (they are the same object) */
    IDXGIFactory1 *f1;
    IDXGIFactory2 *f2;
    IDXGIFactory3 *f3;
} factory;
#define REAL(f) ((IDXGIFactory *)(f)->t.real)
static const void *const g_fac_vt[30];

static HRESULT STDMETHODCALLTYPE fac_qi(IUnknown *me, REFIID iid, void **out);

static void *own(void *real, void *hook, const GUID *iid)
{
    IUnknown *u = NULL;
    if (FAILED(((dx_qi_fn)dx_was(real, hook))(real, iid, (void **)&u)) || !u) return NULL;
    u->lpVtbl->Release(u);
    return u;
}
static void fac_init(dx_tear *t)
{
    factory *f = (factory *)t;
    t->vt = g_fac_vt;
    f->f1 = own(t->real, (void *)fac_qi, &g_fac[0]);
    f->f2 = own(t->real, (void *)fac_qi, &g_fac[1]);
    f->f3 = own(t->real, (void *)fac_qi, &g_fac[2]);
}
static HRESULT STDMETHODCALLTYPE fac_qi(IUnknown *me, REFIID iid, void **out)
{
    dx_qi_fn was = (dx_qi_fn)dx_was(me, (void *)fac_qi);
    HRESULT hr = was(me, iid, out);
    IUnknown *f = NULL;
    void *t;
    if (hr != E_NOINTERFACE || !out || !dx_one_of(iid, g_fac, 6) || FAILED(was(me, &dx_iid_fac0, (void **)&f))) return hr;
    if (!(t = dx_tear_of(f, sizeof(factory), fac_init))) { f->lpVtbl->Release(f); return E_OUTOFMEMORY; }
    *out = t;                                       /* (the reference just taken is this one's) */
    return S_OK;
}

DX_GO_ON(3) DX_GO_ON(4) DX_GO_ON(5) DX_GO_ON(6) DX_GO_ON(7) DX_GO_ON(8) DX_GO_ON(9) DX_GO_ON(10) DX_GO_ON(11)

static HRESULT STDMETHODCALLTYPE f_enum1(factory *f, UINT i, IDXGIAdapter1 **out)
{
    IDXGIAdapter *a = NULL;
    HRESULT hr;
    if (f->f1) return f->f1->lpVtbl->EnumAdapters1(f->f1, i, out);
    if (!out) return DXE_INVALID_CALL;
    *out = NULL;
    hr = REAL(f)->lpVtbl->EnumAdapters(REAL(f), i, &a);
    if (FAILED(hr)) return hr;
    hr = a->lpVtbl->QueryInterface(a, &g_iid_adp1, (void **)out);
    a->lpVtbl->Release(a);
    return hr;
}
/* DXGI 1.0 does not know; adapters come and go with a restart of the program there */
static BOOL STDMETHODCALLTYPE f_current(factory *f) { return f->f1 ? f->f1->lpVtbl->IsCurrent(f->f1) : TRUE; }
static BOOL STDMETHODCALLTYPE f_stereo(factory *f) { return f->f2 ? f->f2->lpVtbl->IsWindowedStereoEnabled(f->f2) : FALSE; }

/* ---- A PC without a graphics driver ("Standard VGA Graphics Adapter", a virtual machine, a remote session) ----
 * Windows 8 and later list Microsoft's software adapter there (WARP, "Microsoft Basic Render Driver"), so
 * programs take it that there is an adapter; OBS Studio, for one, ends when EnumAdapters has none. Vista and 7 have
 * WARP too (d3d10warp.dll, with Direct3D 11) and list nothing. So where their list is empty, and only there,
 * it has the software adapter, made by the same factory: devices on it and their swap chains work with
 * the program's own factory (measured on both). It keeps the name and the numbers Windows gives it, "Software
 * Adapter" 0:0. Windows leaves out that it is software, and counts its LUID up each time one
 * is made (1:0, 2:0 ...), so that the same adapter is never found again: sa_desc puts both right. */
static BOOL is_software(const DXGI_ADAPTER_DESC *d)
    { return (d->VendorId == 0x1414 && d->DeviceId == 0x8c) || (!d->VendorId && !d->DeviceId); }    /* (Windows 8's and later, Vista's and 7's) */

#if VX_OS < 602
static void sa_right(HRESULT hr, DXGI_ADAPTER_DESC *d)
{
    if (FAILED(hr) || !d || d->VendorId || d->DeviceId) return;
    d->AdapterLuid.LowPart = 0;                     /* (a card's LUID has the high part 0) */
    d->AdapterLuid.HighPart = 1;
}
typedef HRESULT (STDMETHODCALLTYPE *adesc_fn)(IDXGIAdapter *, void *);
static HRESULT STDMETHODCALLTYPE sa_desc(IDXGIAdapter *me, DXGI_ADAPTER_DESC *d)
{
    HRESULT hr = ((adesc_fn)dx_was(me, (void *)sa_desc))(me, d);
    sa_right(hr, d);
    return hr;
}
static HRESULT STDMETHODCALLTYPE sa_desc1(IDXGIAdapter *me, DXGI_ADAPTER_DESC1 *d)
{
    HRESULT hr = ((adesc_fn)dx_was(me, (void *)sa_desc1))(me, d);
    sa_right(hr, (DXGI_ADAPTER_DESC *)d);
    if (SUCCEEDED(hr) && d && is_software((DXGI_ADAPTER_DESC *)d)) d->Flags |= DXGI_ADAPTER_FLAG_SOFTWARE;
    return hr;
}
static HRESULT STDMETHODCALLTYPE sa_desc2(IDXGIAdapter *me, DXGI_ADAPTER_DESC2 *d)
{
    HRESULT hr = ((adesc_fn)dx_was(me, (void *)sa_desc2))(me, d);
    sa_right(hr, (DXGI_ADAPTER_DESC *)d);           /* (the beginning of all three is the same) */
    if (SUCCEEDED(hr) && d && is_software((DXGI_ADAPTER_DESC *)d)) d->Flags |= DXGI_ADAPTER_FLAG_SOFTWARE;
    return hr;
}
static HRESULT soft_adapter(IDXGIFactory *f, IDXGIAdapter **out)
{
    static HMODULE volatile warp;                   /* (stays loaded: the adapters are made of it) */
    IDXGIAdapter *a = NULL;
    IUnknown *n;
    HRESULT hr;
    if (!warp) warp = dx_system(L"d3d10warp.dll");
    if (!warp) return DXE_NOT_FOUND;
    hr = f->lpVtbl->CreateSoftwareAdapter(f, warp, &a);
    if (FAILED(hr) || !a) return DXE_NOT_FOUND;
    dx_hook(a, 8, (void *)sa_desc);
    if (SUCCEEDED(a->lpVtbl->QueryInterface(a, &g_iid_adp1, (void **)&n))) { dx_hook(n, 10, (void *)sa_desc1); n->lpVtbl->Release(n); }
    if (SUCCEEDED(a->lpVtbl->QueryInterface(a, &g_iid_adp2, (void **)&n))) { dx_hook(n, 11, (void *)sa_desc2); n->lpVtbl->Release(n); }
    *out = a;
    return S_OK;
}

typedef HRESULT (STDMETHODCALLTYPE *enum_fn)(IDXGIFactory *, UINT, void **);
static BOOL g_no_card;                              /* (ready) */
static HRESULT STDMETHODCALLTYPE fac_enum(IDXGIFactory *me, UINT i, IDXGIAdapter **out)
{
    HRESULT hr = ((enum_fn)dx_was(me, (void *)fac_enum))(me, i, (void **)out);
    if (hr != DXE_NOT_FOUND || i || !out) return hr;
    VX_TRACE("no graphics driver: the list of adapters has the software one");
    return soft_adapter(me, out);
}
static HRESULT STDMETHODCALLTYPE fac_enum1(IDXGIFactory1 *me, UINT i, IDXGIAdapter1 **out)
{
    HRESULT hr = ((enum_fn)dx_was(me, (void *)fac_enum1))((IDXGIFactory *)me, i, (void **)out);
    IDXGIAdapter *a;
    if (hr != DXE_NOT_FOUND || i || !out) return hr;
    VX_TRACE("no graphics driver: the list of adapters has the software one");
    if (FAILED(hr = soft_adapter((IDXGIFactory *)me, &a))) return hr;
    hr = a->lpVtbl->QueryInterface(a, &g_iid_adp1, (void **)out);
    a->lpVtbl->Release(a);
    return hr;
}
#endif

static BOOL no_card(void)
{
#if VX_OS < 602
    return g_no_card;
#else
    return FALSE;
#endif
}

/* ---- Swap chains newer than this Windows ---- */
typedef struct { UINT asked, effect, flags; DXGI_SCALING scaling; } way;
static BOOL is_flip(UINT effect) { return effect == DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL || effect == DXGI_SWAP_EFFECT_FLIP_DISCARD; }

/* What newer Windows itself refuses for the flip model, Windows 10's formats included ("DXGI flip model",
 * "For best performance, use DXGI flip model"): refused here too, since copying would allow it. */
static BOOL flip_rules(UINT count, const DXGI_SAMPLE_DESC *s, DXGI_FORMAT f)
{
    return count >= 2 && count <= 16 && s->Count <= 1 &&
           (f == DXGI_FORMAT_R16G16B16A16_FLOAT || f == DXGI_FORMAT_B8G8R8A8_UNORM || f == DXGI_FORMAT_R8G8B8A8_UNORM ||
            f == DXGI_FORMAT_R10G10B10A2_UNORM);
}

/* The nearest thing to what was refused; FALSE when there is nothing left (then the refusal stands).
 *   tearing       a program must ask IDXGIFactory5 first, which says no; without it, no tearing
 *   FLIP_DISCARD  (Windows 10) -> FLIP_SEQUENTIAL (8): promises more, the pictures stay
 *   waitable      (8.1) made here (frames.c)
 *   flip          -> copying, with the same promise about the pictures. On 7 always: the dxgi.dll of KB2670838
 *                 takes FLIP_SEQUENTIAL (seen on 7 without a driver), but "if you use FLIP_SEQUENTIAL
 *                 on Windows 7 or earlier, device creation fails" (DXGI flip model): nobody tested drivers with it
 * must_flip: for DirectComposition, which shows nothing else. */
static BOOL next_way(way *w, BOOL must_flip)
{
    if (!is_flip(w->effect)) return FALSE;
    if (w->flags & FL_TEARING) { w->flags &= ~FL_TEARING; return TRUE; }
#if VX_OS >= 602
    if (w->effect == DXGI_SWAP_EFFECT_FLIP_DISCARD) { w->effect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL; return TRUE; }
    if (w->flags & FL_WAITABLE) { w->flags &= ~FL_WAITABLE; return TRUE; }
#endif
    if (must_flip) return FALSE;
    VX_TRACE("swap chain: the flip model is not there, copying");
    w->effect = w->asked == DXGI_SWAP_EFFECT_FLIP_DISCARD ? DXGI_SWAP_EFFECT_DISCARD : DXGI_SWAP_EFFECT_SEQUENTIAL;
    w->flags &= ~FL_WAITABLE;
    w->scaling = DXGI_SCALING_STRETCH;              /* the only one for copying (DXGI_SCALING) */
    return TRUE;
}
static void first_way(way *w, UINT effect, UINT flags, DXGI_SCALING scaling)
{
    w->asked = w->effect = effect;
    w->flags = flags;
    w->scaling = scaling;
#if VX_OS < 602
    while (is_flip(w->effect) && next_way(w, FALSE)) ;
#endif
}
/* the answers for "not like that"; others (no memory, device lost, the window is taken) stand */
static BOOL refused(HRESULT hr) { return hr == DXE_INVALID_CALL || hr == DXE_UNSUPPORTED || hr == E_INVALIDARG || hr == E_NOTIMPL; }

static HRESULT made(HRESULT hr, IDXGISwapChain **sc, UINT flags, const way *w)
{
    if (FAILED(hr) || !sc || !*sc) return hr;
    hr = dx_chain_made(*sc, flags & ~w->flags, is_flip(w->asked) && !is_flip(w->effect) ? w->asked : 0, no_card());
    if (FAILED(hr)) DX_REL(*sc);
    return hr;
}

#if VX_OS < 602
/* Vista's CreateSwapChain takes only a device whose adapter came from this very factory
 * (DXGI_ERROR_INVALID_CALL); from KB2670838 on the chain is simply made by, and has as its parent, the
 * factory of the device (measured). Programs written since then mix them. The device's factory, NULL when it is <me>: */
static IDXGIFactory *devices_own(IUnknown *dev, IDXGIFactory *me)
{
    IDXGIDevice *dd = NULL;
    IDXGIAdapter *a = NULL;
    IDXGIFactory *f = NULL;
    if (!dev || FAILED(dev->lpVtbl->QueryInterface(dev, &g_iid_ddev, (void **)&dd)) || !dd) return NULL;
    if (SUCCEEDED(dd->lpVtbl->GetAdapter(dd, &a)) && a) a->lpVtbl->GetParent(a, &dx_iid_fac0, (void **)&f);
    DX_REL(a);
    DX_REL(dd);
    if (f == me) DX_REL(f);
    return f;
}
#endif

typedef HRESULT (STDMETHODCALLTYPE *create_fn)(IDXGIFactory *, IUnknown *, DXGI_SWAP_CHAIN_DESC *, IDXGISwapChain **);
static HRESULT STDMETHODCALLTYPE fac_create(IDXGIFactory *me, IUnknown *dev, DXGI_SWAP_CHAIN_DESC *desc, IDXGISwapChain **out)
{
    create_fn was = (create_fn)dx_was(me, (void *)fac_create);
    DXGI_SWAP_CHAIN_DESC d;
    way w;
    HRESULT hr;
    if (!desc || !out) return was(me, dev, desc, out);
    if (is_flip(desc->SwapEffect) && !flip_rules(desc->BufferCount, &desc->SampleDesc, desc->BufferDesc.Format)) return DXE_INVALID_CALL;
    first_way(&w, desc->SwapEffect, desc->Flags, DXGI_SCALING_STRETCH);
    do {
        d = *desc;
        d.SwapEffect = w.effect;
        d.Flags = w.flags;
        hr = was(me, dev, &d, out);
    } while (refused(hr) && next_way(&w, FALSE));
#if VX_OS < 602
    if (hr == DXE_INVALID_CALL) {
        IDXGIFactory *f = devices_own(dev, me);
        if (f) {
            hr = f->lpVtbl->CreateSwapChain(f, dev, desc, out);     /* = fac_create, once more */
            f->lpVtbl->Release(f);
            return hr;
        }
    }
#endif
    return made(hr, out, desc->Flags, &w);
}

typedef HRESULT (STDMETHODCALLTYPE *hwnd_fn)(IDXGIFactory2 *, IUnknown *, HWND, const DXGI_SWAP_CHAIN_DESC1 *,
                                             const DXGI_SWAP_CHAIN_FULLSCREEN_DESC *, IDXGIOutput *, IDXGISwapChain1 **);
static HRESULT STDMETHODCALLTYPE fac_hwnd(IDXGIFactory2 *me, IUnknown *dev, HWND wnd, const DXGI_SWAP_CHAIN_DESC1 *desc,
                                          const DXGI_SWAP_CHAIN_FULLSCREEN_DESC *full, IDXGIOutput *only, IDXGISwapChain1 **out)
{
    hwnd_fn was = (hwnd_fn)dx_was(me, (void *)fac_hwnd);
    DXGI_SWAP_CHAIN_DESC1 d;
    way w;
    HRESULT hr;
    if (!desc || !out) return was(me, dev, wnd, desc, full, only, out);
    if (is_flip(desc->SwapEffect) && !flip_rules(desc->BufferCount, &desc->SampleDesc, desc->Format)) return DXE_INVALID_CALL;
    first_way(&w, desc->SwapEffect, desc->Flags, desc->Scaling);
    do {
        d = *desc;
        d.SwapEffect = w.effect;
        d.Flags = w.flags;
        d.Scaling = w.scaling;
        hr = was(me, dev, wnd, &d, full, only, out);
    } while (refused(hr) && next_way(&w, FALSE));
    return made(hr, (IDXGISwapChain **)out, desc->Flags, &w);
}

#if VX_OS < 602
/* Vista and 7 have no DirectComposition: a chain of VistaExt's own, for its dcomp.dll (compchain.c). What a chain
 * of dxgi.dll gets above (IDXGISwapChain2..4, the waitable object) it gets in the same way. */
static HRESULT comp_here(IDXGIFactory *f, IUnknown *dev, const DXGI_SWAP_CHAIN_DESC1 *desc, IDXGIOutput *only, IDXGISwapChain1 **out)
{
    DXGI_SWAP_CHAIN_DESC1 d = *desc;
    HRESULT hr;
    if (only) return DXE_UNSUPPORTED;
    d.Flags &= ~(FL_WAITABLE | FL_TEARING);
    hr = comp_chain_create(f, dev, &d, out);
    if (SUCCEEDED(hr) && FAILED(hr = dx_chain_made((IDXGISwapChain *)*out, desc->Flags & ~d.Flags, 0, FALSE))) DX_REL(*out);
    return hr;
}
#endif

typedef HRESULT (STDMETHODCALLTYPE *comp_fn)(IDXGIFactory2 *, IUnknown *, const DXGI_SWAP_CHAIN_DESC1 *, IDXGIOutput *, IDXGISwapChain1 **);
static HRESULT STDMETHODCALLTYPE fac_comp(IDXGIFactory2 *me, IUnknown *dev, const DXGI_SWAP_CHAIN_DESC1 *desc, IDXGIOutput *only, IDXGISwapChain1 **out)
{
    comp_fn was = (comp_fn)dx_was(me, (void *)fac_comp);
    DXGI_SWAP_CHAIN_DESC1 d;
    way w;
    HRESULT hr;
    if (!desc || !out) return was(me, dev, desc, only, out);
#if VX_OS < 602
    /* (7 with KB2670838 always answers DXGI_ERROR_UNSUPPORTED) */
    *out = NULL;
    return comp_here((IDXGIFactory *)me, dev, desc, only, out);
#endif
    w.asked = w.effect = desc->SwapEffect;
    w.flags = desc->Flags;
    w.scaling = desc->Scaling;
    do {
        d = *desc;
        d.SwapEffect = w.effect;
        d.Flags = w.flags;
        hr = was(me, dev, &d, only, out);
    } while (refused(hr) && next_way(&w, TRUE));
    return made(hr, (IDXGISwapChain **)out, desc->Flags, &w);
}

/* IDXGIFactory2 where Windows has none (Vista, and 7 without KB2670838). What cannot be is refused as the
 * dxgi.dll of KB2670838 refuses it on Windows 7: DXGI_ERROR_UNSUPPORTED ("Platform Update for Windows 7"). */
static HRESULT STDMETHODCALLTYPE f_hwnd(factory *f, IUnknown *dev, HWND wnd, const DXGI_SWAP_CHAIN_DESC1 *d1,
                                        const DXGI_SWAP_CHAIN_FULLSCREEN_DESC *full, IDXGIOutput *only, IDXGISwapChain1 **out)
{
    DXGI_SWAP_CHAIN_DESC d;
    IDXGISwapChain *sc = NULL;
    HRESULT hr;
    if (f->f2) return f->f2->lpVtbl->CreateSwapChainForHwnd(f->f2, dev, wnd, d1, full, only, out);
    if (!out) return DXE_INVALID_CALL;
    *out = NULL;
    /* a window's chain has no alpha; scaling NONE is for the flip model only; there is no stereo */
    if (!dev || !wnd || !d1 || d1->Stereo || (UINT)d1->Scaling > DXGI_SCALING_ASPECT_RATIO_STRETCH ||
        (d1->Scaling == DXGI_SCALING_NONE && !is_flip(d1->SwapEffect)) ||
        (d1->AlphaMode != DXGI_ALPHA_MODE_UNSPECIFIED && d1->AlphaMode != DXGI_ALPHA_MODE_IGNORE)) return DXE_INVALID_CALL;
    if (only) return DXE_UNSUPPORTED;               /* (DXGI 1.1 cannot keep a picture off the other screens) */
    vx_memset(&d, 0, sizeof(d));
    d.BufferDesc.Width = d1->Width;
    d.BufferDesc.Height = d1->Height;
    d.BufferDesc.Format = d1->Format;
    d.Windowed = TRUE;
    if (full) {
        d.BufferDesc.RefreshRate = full->RefreshRate;
        d.BufferDesc.ScanlineOrdering = full->ScanlineOrdering;
        d.BufferDesc.Scaling = full->Scaling;
        d.Windowed = full->Windowed;
    }
    d.SampleDesc = d1->SampleDesc;
    d.BufferUsage = d1->BufferUsage;
    d.BufferCount = d1->BufferCount;
    d.OutputWindow = wnd;
    d.SwapEffect = d1->SwapEffect;
    d.Flags = d1->Flags;
    hr = REAL(f)->lpVtbl->CreateSwapChain(REAL(f), dev, &d, &sc);      /* = fac_create */
    if (FAILED(hr) || !sc) return hr;
    hr = sc->lpVtbl->QueryInterface(sc, &g_iid_sc1, (void **)out);
    sc->lpVtbl->Release(sc);
    return hr;
}
static HRESULT STDMETHODCALLTYPE f_corewnd(factory *f, IUnknown *dev, IUnknown *wnd, const DXGI_SWAP_CHAIN_DESC1 *d, IDXGIOutput *only, IDXGISwapChain1 **out)
{
    if (f->f2) return f->f2->lpVtbl->CreateSwapChainForCoreWindow(f->f2, dev, wnd, d, only, out);
    if (out) *out = NULL;
    return DXE_UNSUPPORTED;
}
static HRESULT STDMETHODCALLTYPE f_shared_luid(factory *f, HANDLE h, LUID *luid)
    { return f->f2 ? f->f2->lpVtbl->GetSharedResourceAdapterLuid(f->f2, h, luid) : DXE_UNSUPPORTED; }
#define NOTIFY(name, what, method) \
static HRESULT STDMETHODCALLTYPE name(factory *f, what, UINT msg, DWORD *cookie) \
    { return f->f2 ? f->f2->lpVtbl->method(f->f2, h, msg, cookie) : DXE_UNSUPPORTED; }
NOTIFY(f_stereo_wnd, HWND h, RegisterStereoStatusWindow)
NOTIFY(f_occl_wnd,   HWND h, RegisterOcclusionStatusWindow)
static HRESULT STDMETHODCALLTYPE f_stereo_ev(factory *f, HANDLE h, DWORD *cookie)
    { return f->f2 ? f->f2->lpVtbl->RegisterStereoStatusEvent(f->f2, h, cookie) : DXE_UNSUPPORTED; }
static HRESULT STDMETHODCALLTYPE f_occl_ev(factory *f, HANDLE h, DWORD *cookie)
    { return f->f2 ? f->f2->lpVtbl->RegisterOcclusionStatusEvent(f->f2, h, cookie) : DXE_UNSUPPORTED; }
static void STDMETHODCALLTYPE f_stereo_un(factory *f, DWORD cookie) { if (f->f2) f->f2->lpVtbl->UnregisterStereoStatus(f->f2, cookie); }
static void STDMETHODCALLTYPE f_occl_un(factory *f, DWORD cookie) { if (f->f2) f->f2->lpVtbl->UnregisterOcclusionStatus(f->f2, cookie); }
static HRESULT STDMETHODCALLTYPE f_comp(factory *f, IUnknown *dev, const DXGI_SWAP_CHAIN_DESC1 *d, IDXGIOutput *only, IDXGISwapChain1 **out)
{
    if (f->f2) return f->f2->lpVtbl->CreateSwapChainForComposition(f->f2, dev, d, only, out);
    if (out) *out = NULL;
#if VX_OS < 602
    if (d && out) return comp_here(REAL(f), dev, d, only, out);
#endif
    return DXE_INVALID_CALL;
}
/* IDXGIFactory3: a factory of an older Windows was made with none of the flags */
static UINT STDMETHODCALLTYPE f_flags(factory *f) { return f->f3 ? f->f3->lpVtbl->GetCreationFlags(f->f3) : 0; }

/* ---- IDXGIFactory4..6: finding adapters ---- */
static HRESULT hand_out(IDXGIAdapter *a, REFIID iid, void **out)
{
    HRESULT hr = a->lpVtbl->QueryInterface(a, iid, out);
    a->lpVtbl->Release(a);
    return hr;
}
static HRESULT STDMETHODCALLTYPE f_by_luid(factory *f, LUID luid, REFIID iid, void **out)
{
    IDXGIAdapter *a;
    DXGI_ADAPTER_DESC d;
    UINT i;
    if (!out) return DXE_INVALID_CALL;
    *out = NULL;
    for (i = 0; SUCCEEDED(REAL(f)->lpVtbl->EnumAdapters(REAL(f), i, &a)); i++) {
        if (SUCCEEDED(a->lpVtbl->GetDesc(a, &d)) && d.AdapterLuid.LowPart == luid.LowPart && d.AdapterLuid.HighPart == luid.HighPart)
            return hand_out(a, iid, out);
        a->lpVtbl->Release(a);
    }
    return DXE_NOT_FOUND;
}
static HRESULT STDMETHODCALLTYPE f_warp(factory *f, REFIID iid, void **out)
{
    IDXGIAdapter *a = NULL;
    DXGI_ADAPTER_DESC d;
    UINT i;
    if (!out) return DXE_INVALID_CALL;
    *out = NULL;
    /* 8 and 8.1 list it last, always (without a graphics driver also first, there with the screen) */
    for (i = 0; SUCCEEDED(REAL(f)->lpVtbl->EnumAdapters(REAL(f), i, &a)); i++) a->lpVtbl->Release(a);
    while (i-- > 0 && SUCCEEDED(REAL(f)->lpVtbl->EnumAdapters(REAL(f), i, &a))) {
        if (SUCCEEDED(a->lpVtbl->GetDesc(a, &d)) && is_software(&d)) return hand_out(a, iid, out);
        a->lpVtbl->Release(a);
    }
#if VX_OS < 602
    if (SUCCEEDED(soft_adapter(REAL(f), &a))) return hand_out(a, iid, out);
#endif
    return DXE_NOT_FOUND;
}
/* the one feature there is: tearing. It needs Windows 10's flip model. */
static HRESULT STDMETHODCALLTYPE f_feature(factory *f, DXGI_FEATURE what, void *data, UINT size)
{
    if (what != DXGI_FEATURE_PRESENT_ALLOW_TEARING || !data || size != sizeof(BOOL)) return DXE_INVALID_CALL;
    *(BOOL *)data = FALSE;
    return S_OK;
}
/* Which adapter saves power is not known here; a laptop's own one has less memory. Software comes last. */
static HRESULT STDMETHODCALLTYPE f_by_pref(factory *f, UINT idx, DXGI_GPU_PREFERENCE pref, REFIID iid, void **out)
{
    struct { IDXGIAdapter *a; SIZE_T mem; BOOL sw; } list[16], x;
    DXGI_ADAPTER_DESC d;
    UINT n, i, j;
    HRESULT hr;
    if (!out) return DXE_INVALID_CALL;
    *out = NULL;
    for (n = 0; n < 16 && SUCCEEDED(REAL(f)->lpVtbl->EnumAdapters(REAL(f), n, &list[n].a)); n++) {
        BOOL ok = SUCCEEDED(list[n].a->lpVtbl->GetDesc(list[n].a, &d));
        list[n].mem = ok ? d.DedicatedVideoMemory : 0;
        list[n].sw = ok && is_software(&d);
    }
    if (pref == DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE || pref == DXGI_GPU_PREFERENCE_MINIMUM_POWER)
        for (i = 1; i < n; i++)
            for (j = i; j > 0 && (list[j].sw != list[j - 1].sw ? list[j - 1].sw :
                                  pref == DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE ? list[j].mem > list[j - 1].mem : list[j].mem < list[j - 1].mem); j--)
                { x = list[j]; list[j] = list[j - 1]; list[j - 1] = x; }
    hr = idx < n ? list[idx].a->lpVtbl->QueryInterface(list[idx].a, iid, out) : DXE_NOT_FOUND;
    for (i = 0; i < n; i++) list[i].a->lpVtbl->Release(list[i].a);
    return hr;
}

static const void *const g_fac_vt[30] = {
    (void *)dx_tear_qi, (void *)dx_tear_addref, (void *)dx_tear_release,
    (void *)go_on_3, (void *)go_on_4, (void *)go_on_5, (void *)go_on_6,                 /* IDXGIObject */
    (void *)go_on_7, (void *)go_on_8, (void *)go_on_9, (void *)go_on_10, (void *)go_on_11,   /* EnumAdapters .. CreateSoftwareAdapter */
    (void *)f_enum1, (void *)f_current,
    (void *)f_stereo, (void *)f_hwnd, (void *)f_corewnd, (void *)f_shared_luid,
    (void *)f_stereo_wnd, (void *)f_stereo_ev, (void *)f_stereo_un,
    (void *)f_occl_wnd, (void *)f_occl_ev, (void *)f_occl_un, (void *)f_comp,
    (void *)f_flags,
    (void *)f_by_luid, (void *)f_warp, (void *)f_feature, (void *)f_by_pref
};

/* ---- IDXGIAdapter1 on DXGI 1.0 (Vista without KB971512) ------------------- */
static HRESULT STDMETHODCALLTYPE a_desc1(dx_tear *t, DXGI_ADAPTER_DESC1 *d)
{
    HRESULT hr;
    if (!d) return E_INVALIDARG;
    hr = ((IDXGIAdapter *)t->real)->lpVtbl->GetDesc((IDXGIAdapter *)t->real, (DXGI_ADAPTER_DESC *)d);
    if (SUCCEEDED(hr)) d->Flags = is_software((DXGI_ADAPTER_DESC *)d) ? DXGI_ADAPTER_FLAG_SOFTWARE : 0;
    return hr;
}
static const void *const g_adp_vt[11] = {
    (void *)dx_tear_qi, (void *)dx_tear_addref, (void *)dx_tear_release,
    (void *)go_on_3, (void *)go_on_4, (void *)go_on_5, (void *)go_on_6, (void *)go_on_7, (void *)go_on_8, (void *)go_on_9,
    (void *)a_desc1
};
static void adp_init(dx_tear *t) { t->vt = g_adp_vt; }
static HRESULT STDMETHODCALLTYPE adp_qi(IUnknown *me, REFIID iid, void **out)
{
    dx_qi_fn was = (dx_qi_fn)dx_was(me, (void *)adp_qi);
    HRESULT hr = was(me, iid, out);
    IUnknown *a = NULL;
    void *t;
    if (hr != E_NOINTERFACE || !out || !dx_one_of(iid, &g_iid_adp1, 1) || FAILED(was(me, &g_iid_adp0, (void **)&a))) return hr;
    if (!(t = dx_tear_of(a, sizeof(dx_tear), adp_init))) { a->lpVtbl->Release(a); return E_OUTOFMEMORY; }
    *out = t;
    return S_OK;
}

/* ---- Making factories ----------------------------------------------------- */
typedef HRESULT (WINAPI *mk1_fn)(REFIID, void **);
typedef HRESULT (WINAPI *mk2_fn)(UINT, REFIID, void **);

/* Windows' best factory. (1.1 also for a program that asks CreateDXGIFactory: one of 1.0 stays one of 1.0,
 * and the newer interfaces cannot be added to it.) */
static HRESULT make(const char *name, UINT flags, REFIID iid, void **out)
{
    HMODULE d = get_dxgi();
    mk2_fn f2 = d && !name ? (mk2_fn)(void *)GetProcAddress(d, "CreateDXGIFactory2") : NULL;
    mk1_fn f1 = NULL;
    if (f2) return f2(flags, iid, out);
    if (d && name) f1 = (mk1_fn)(void *)GetProcAddress(d, name);
    if (d && !f1) f1 = (mk1_fn)(void *)GetProcAddress(d, "CreateDXGIFactory1");
    if (d && !f1) f1 = (mk1_fn)(void *)GetProcAddress(d, "CreateDXGIFactory");
    return f1 ? f1(iid, out) : DXE_UNSUPPORTED;
}

/* The classes of dxgi.dll get their entries once, from a factory made for it. */
static BOOL CALLBACK ready(PINIT_ONCE once, PVOID param, PVOID *ctx)
{
    IDXGIFactory *f = NULL;
    IDXGIFactory2 *f2;
    IDXGIAdapter *a = NULL;
    void *a1;
    HRESULT hr;
    if (FAILED(make("CreateDXGIFactory1", 0, &dx_iid_fac0, (void **)&f)) || !f) return TRUE;
    f2 = NULL;
    if (SUCCEEDED(f->lpVtbl->QueryInterface(f, &g_fac[1], (void **)&f2)) && f2) {
        dx_hook(f2, 15, (void *)fac_hwnd);
        dx_hook(f2, 24, (void *)fac_comp);
        f2->lpVtbl->Release(f2);
    }
    hr = f->lpVtbl->EnumAdapters(f, 0, &a);
    if (SUCCEEDED(hr) && a) {
        if (SUCCEEDED(a->lpVtbl->QueryInterface(a, &g_iid_adp1, &a1))) a->lpVtbl->Release(a);
        else dx_hook_qi(a, (void *)adp_qi);
        DX_REL(a);
    }
#if VX_OS < 602
    if (SUCCEEDED(f->lpVtbl->QueryInterface(f, &g_fac[0], &a1))) {
        dx_hook(a1, 12, (void *)fac_enum1);
        ((IUnknown *)a1)->lpVtbl->Release((IUnknown *)a1);
    }
    g_no_card = hr == DXE_NOT_FOUND;
    dx_hook(f, 7, (void *)fac_enum);
#endif
    dx_hook(f, 10, (void *)fac_create);
    dx_hook_qi(f, (void *)fac_qi);
    f->lpVtbl->Release(f);
    return TRUE;
}

/* For d11vx.dll: a program that starts with D3D11CreateDevice comes to the factory through the device. */
VX_EXPORT void WINAPI vx_VxDxgiReady(void)
{
    static INIT_ONCE once = INIT_ONCE_STATIC_INIT;
    if (!vx_shim_off(VX_SHIM_NO_DXGI)) InitOnceExecuteOnce(&once, ready, NULL, NULL);
}

/* For d11vx.dll: the software adapter of a new factory (a device on it is one the program's DXGI knows) */
VX_EXPORT HRESULT WINAPI vx_VxDxgiSoftware(IDXGIAdapter **out)
{
    HRESULT hr = DXE_NOT_FOUND;
#if VX_OS < 602
    IDXGIFactory *f = NULL;
    vx_VxDxgiReady();
    if (SUCCEEDED(hr = make("CreateDXGIFactory1", 0, &dx_iid_fac0, (void **)&f))) {
        hr = soft_adapter(f, out);
        f->lpVtbl->Release(f);                      /* (the adapter holds it) */
    }
#endif
    return hr;
}

static HRESULT factory_for(const char *name, UINT flags, REFIID iid, void **out)
{
    IUnknown *f = NULL;
    HRESULT hr;
    if (!out) return DXE_INVALID_CALL;
    *out = NULL;
    vx_VxDxgiReady();
    hr = make(name, flags, iid, out);
    if (hr != E_NOINTERFACE || vx_shim_off(VX_SHIM_NO_DXGI)) return hr;
    /* an interface Windows lacks: from the object. (8.1's CreateDXGIFactory2 makes nothing below IDXGIFactory2.) */
    hr = make(name, flags, name ? &dx_iid_fac0 : &g_fac[1], (void **)&f);
    if (hr == E_NOINTERFACE) hr = make(name, flags, &dx_iid_fac0, (void **)&f);
    if (FAILED(hr) || !f) return hr;
    hr = f->lpVtbl->QueryInterface(f, iid, out);
    f->lpVtbl->Release(f);
    return hr;
}

VX_EXPORT HRESULT WINAPI vx_CreateDXGIFactory(REFIID iid, void **out)
{
    VX_TRACE("CreateDXGIFactory");
    return factory_for(vx_shim_off(VX_SHIM_NO_DXGI) ? "CreateDXGIFactory" : "CreateDXGIFactory1", 0, iid, out);
}

VX_EXPORT HRESULT WINAPI vx_CreateDXGIFactory1(REFIID iid, void **out)
{
    VX_TRACE("CreateDXGIFactory1");
    return factory_for("CreateDXGIFactory1", 0, iid, out);
}

VX_EXPORT HRESULT WINAPI vx_CreateDXGIFactory2(UINT flags, REFIID iid, void **out)
{
    static volatile LONG tried;
    VX_TRACE("CreateDXGIFactory2");
    if (!out) return DXE_INVALID_CALL;
    *out = NULL;
    if (flags & ~DXGI_CREATE_FACTORY_DEBUG) return DXE_INVALID_CALL;
    if ((flags & DXGI_CREATE_FACTORY_DEBUG) && !InterlockedExchange(&tried, 1)) dx_system(L"dxgidebug.dll");
    return factory_for(NULL, flags, iid, out);
}

VX_EXPORT HRESULT WINAPI vx_DXGIGetDebugInterface1(UINT flags, REFIID iid, void **out)
{
    HMODULE d = get_dxgi();
    mk2_fn f = d ? (mk2_fn)(void *)GetProcAddress(d, "DXGIGetDebugInterface1") : NULL;
    if (f) return f(flags, iid, out);
    if (out) *out = NULL;
    return E_NOINTERFACE;
}

VX_EXPORT HRESULT WINAPI vx_DXGIDeclareAdapterRemovalSupport(void)
{
    VX_NATIVE_UPDATE(DXGI_DLL, DXGIDeclareAdapterRemovalSupport, HRESULT, (void), ());
    return S_OK;
}

/* "Disables v-blank virtualization": before Windows 11's dynamic refresh rate every program
 * sees the screen's own rate, which is what the caller wants. */
VX_EXPORT HRESULT WINAPI vx_DXGIDisableVBlankVirtualization(void) { VX_TRACE("DXGIDisableVBlankVirtualization"); return S_OK; }
