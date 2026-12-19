/* d11vx.dll - D3D11.1..11.4 companion for Windows Vista, 7, 8 and 8.1.
 *
 * Wraps D3D11CreateDevice / D3D11CreateDeviceAndSwapChain and returns
 * ID3D11Device5 / ID3D11DeviceContext4 wrappers over native D3D11:
 *   - Filters D3D_FEATURE_LEVEL_12_0+ (and auto-retries without 11_1 on D3D11.0
 *     when E_INVALIDARG is returned); strips VIDEO_SUPPORT on Vista; optional
 *     VX_WARP_FALLBACK=1 for headless/VM testing.
 *   - Exposes ID3D11Multithread on BOTH ID3D11Device and ID3D11DeviceContext
 *     (bridging context QI to ID3D10Multithread on the device).
 *   - Implements ID3D11DeviceContext1..4 helpers (CopySubresourceRegion1,
 *     UpdateSubresource1, DiscardView/Resource/1, ClearView, *SSetConstantBuffers1,
 *     Signal/Wait) and ID3D11Device5::CreateFence.
 *   - Downgrades D3D11_RESOURCE_MISC_SHARED_NTHANDLE (0x800) to SHARED (0x2)
 *     when ID3D11Device1 is absent and bridges OpenSharedResource1 -> OpenSharedResource.
 *   - Exports D3D11On12CreateDevice (DXGI_ERROR_UNSUPPORTED) and the WinRT
 *     interop stubs.
 */
#include "../common/vx.h"
#include <objbase.h>
#include <d3d11_4.h>

#define D3D11_DLL L"d3d11.dll"
#define VX_DXGI_ERROR_UNSUPPORTED ((HRESULT)0x887A0004L)

static const GUID g_iid_unk    = { 0x00000000, 0x0000, 0x0000, { 0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
static const GUID g_iid_child  = { 0x1841e5c8, 0x16b0, 0x489b, { 0xbc, 0xc8, 0x44, 0xcf, 0xb0, 0xd5, 0xde, 0xae } };
static const GUID g_iid_dev0   = { 0xdb6f6ddb, 0xac77, 0x4e88, { 0x82, 0x53, 0x81, 0x9d, 0xf9, 0xbb, 0xf1, 0x40 } };
static const GUID g_iid_dev1   = { 0xa04bfb29, 0x08ef, 0x43d6, { 0xa4, 0x9c, 0xa9, 0xbd, 0xbd, 0xcb, 0xe6, 0x86 } };
static const GUID g_iid_dev2   = { 0x9d06dffa, 0xd1e5, 0x4d07, { 0x83, 0xa8, 0x1b, 0xb1, 0x23, 0xf2, 0xf8, 0x41 } };
static const GUID g_iid_dev3   = { 0xa05c8c37, 0xd2c6, 0x4732, { 0xb3, 0xa0, 0x9c, 0xe0, 0xb0, 0xdc, 0x9a, 0xe6 } };
static const GUID g_iid_dev4   = { 0x8992ab71, 0x02e6, 0x4b8d, { 0xba, 0x48, 0xb0, 0x56, 0xdc, 0xda, 0x42, 0xc4 } };
static const GUID g_iid_dev5   = { 0x8ffde202, 0xa0e7, 0x45df, { 0x9e, 0x01, 0xe8, 0x37, 0x80, 0x1b, 0x5e, 0xa0 } };
static const GUID g_iid_ctx0   = { 0xc0bfa96c, 0xe089, 0x44fb, { 0x8e, 0xaf, 0x26, 0xf8, 0x79, 0x61, 0x90, 0xda } };
static const GUID g_iid_ctx1   = { 0xbb2c6faa, 0xb5fb, 0x4082, { 0x8e, 0x6b, 0x38, 0x8b, 0x8c, 0xfa, 0x90, 0xe1 } };
static const GUID g_iid_ctx2   = { 0x420d5b32, 0xb90c, 0x4da4, { 0xbe, 0xf0, 0x35, 0x9f, 0x6a, 0x24, 0xa8, 0x3a } };
static const GUID g_iid_ctx3   = { 0xb4e3c01d, 0xe79e, 0x4637, { 0x91, 0xb2, 0x51, 0x0e, 0x9f, 0x4c, 0x9b, 0x8f } };
static const GUID g_iid_ctx4   = { 0x917600da, 0xf58c, 0x4c33, { 0x98, 0xd8, 0x3e, 0x15, 0xb3, 0x90, 0xfa, 0x24 } };
static const GUID g_iid_mt     = { 0x9b7e4e00, 0x342c, 0x4106, { 0xa1, 0x9f, 0x4f, 0x27, 0x04, 0xf6, 0x89, 0xf0 } };
static const GUID g_iid_fence  = { 0xaffde9d1, 0x1df7, 0x4bb7, { 0x8a, 0x34, 0x0f, 0x46, 0x25, 0x1d, 0xab, 0x80 } };
static const GUID g_iid_rtv    = { 0xdfdba067, 0x0b8d, 0x4865, { 0x87, 0x5b, 0xd7, 0xb4, 0x51, 0x6c, 0xc1, 0x64 } };
static const GUID g_iid_dsv    = { 0x9fdac92a, 0x1876, 0x48c3, { 0xaf, 0xad, 0x25, 0xb9, 0x4f, 0x84, 0xa9, 0xb6 } };

#define D11_REL(o) do { if (o) { ((IUnknown *)(o))->lpVtbl->Release((IUnknown *)(o)); (o) = NULL; } } while (0)
static inline void *d11_zalloc(SIZE_T n) { return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n ? n : 1); }
static inline void d11_free(void *p) { if (p) HeapFree(GetProcessHeap(), 0, p); }

static HMODULE get_d3d11(void)
{
    static HMODULE volatile mod;
    HMODULE m = mod;
    if (!m) {
        m = GetModuleHandleW(D3D11_DLL);
        if (!m) m = LoadLibraryW(D3D11_DLL);
        if (m) mod = m;
    }
    return m;
}

typedef struct dev_wrap dev_wrap;
typedef struct ctx_wrap ctx_wrap;

struct dev_wrap {
    const void *const *vtbl;            /* real MUST stay 2nd for GO_ON */
    ID3D11Device *real;
    ID3D11Device1 *real1;
    ID3D11Device2 *real2;
    ID3D11Device3 *real3;
    ID3D11Device4 *real4;
    ID3D11Device5 *real5;
    LONG refs;
    /* Embedded secondary IDXGIDevice4 interface preserving COM IUnknown identity */
    const void *const *dxd_vtbl;
    IDXGIDevice *dxgi0;
    IDXGIDevice1 *dxgi1;
    IDXGIDevice2 *dxgi2;
    IDXGIDevice3 *dxgi3;
    IDXGIDevice4 *dxgi4;
    UINT max_lat;
};
_Static_assert(offsetof(dev_wrap, real) == sizeof(void *), "dev_wrap.real offset mismatch");

struct ctx_wrap {
    const void *const *vtbl;            /* real MUST stay 2nd for GO_ON */
    ID3D11DeviceContext *real;
    ID3D11DeviceContext1 *real1;
    ID3D11DeviceContext2 *real2;
    ID3D11DeviceContext3 *real3;
    ID3D11DeviceContext4 *real4;
    ID3D11Device *dev_real;
    LONG refs;
};
_Static_assert(offsetof(ctx_wrap, real) == sizeof(void *), "ctx_wrap.real offset mismatch");

static HRESULT wrap_dev(ID3D11Device *base, REFIID iid, void **out);
static HRESULT wrap_ctx(ID3D11DeviceContext *base, ID3D11Device *dev_real, REFIID iid, void **out);

/* ---- Fallback ID3D11Multithread (when device doesn't expose ID3D10Multithread) */
typedef struct {
    const void *const *vtbl;
    LONG refs;
    CRITICAL_SECTION cs;
    BOOL enabled;
} mt_wrap;

static HRESULT STDMETHODCALLTYPE mt_qi(mt_wrap *m, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!iid || (!IsEqualGUID(iid, &g_iid_unk) && !IsEqualGUID(iid, &g_iid_mt))) return E_NOINTERFACE;
    InterlockedIncrement(&m->refs);
    *out = m;
    return S_OK;
}
static ULONG STDMETHODCALLTYPE mt_addref(mt_wrap *m) { return (ULONG)InterlockedIncrement(&m->refs); }
static ULONG STDMETHODCALLTYPE mt_release(mt_wrap *m)
{
    LONG n = InterlockedDecrement(&m->refs);
    if (!n) { DeleteCriticalSection(&m->cs); d11_free(m); }
    return (ULONG)n;
}
static void STDMETHODCALLTYPE mt_enter(mt_wrap *m) { if (m->enabled) EnterCriticalSection(&m->cs); }
static void STDMETHODCALLTYPE mt_leave(mt_wrap *m) { if (m->enabled) LeaveCriticalSection(&m->cs); }
static BOOL STDMETHODCALLTYPE mt_set(mt_wrap *m, BOOL en) { BOOL prev = m->enabled; m->enabled = en; return prev; }
static BOOL STDMETHODCALLTYPE mt_get(mt_wrap *m) { return m->enabled; }

static const void *const g_mt_vtbl[7] = {
    (void *)mt_qi, (void *)mt_addref, (void *)mt_release,
    (void *)mt_enter, (void *)mt_leave, (void *)mt_set, (void *)mt_get
};

static HRESULT make_mt_fallback(void **out)
{
    mt_wrap *m = d11_zalloc(sizeof(*m));
    if (!m) return E_OUTOFMEMORY;
    m->vtbl = g_mt_vtbl;
    m->refs = 1;
    InitializeCriticalSection(&m->cs);
    *out = m;
    return S_OK;
}

/* ---- Emulated ID3D11Fence ------------------------------------------------- */
typedef struct {
    const void *const *vtbl;
    LONG refs;
    ID3D11Device *dev;
    volatile LONG64 completed;
    SRWLOCK lock;
    struct { UINT64 val; HANDLE ev; } waiters[32];
    UINT nwaiters;
} fence_wrap;

static const void *const g_fence_vtbl[10];

static HRESULT STDMETHODCALLTYPE fn_qi(fence_wrap *f, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!iid || (!IsEqualGUID(iid, &g_iid_unk) && !IsEqualGUID(iid, &g_iid_child) && !IsEqualGUID(iid, &g_iid_fence)))
        return E_NOINTERFACE;
    InterlockedIncrement(&f->refs);
    *out = f;
    return S_OK;
}
static ULONG STDMETHODCALLTYPE fn_addref(fence_wrap *f) { return (ULONG)InterlockedIncrement(&f->refs); }
static ULONG STDMETHODCALLTYPE fn_release(fence_wrap *f)
{
    LONG n = InterlockedDecrement(&f->refs);
    if (!n) { D11_REL(f->dev); d11_free(f); }
    return (ULONG)n;
}
static void STDMETHODCALLTYPE fn_getdev(fence_wrap *f, ID3D11Device **out)
{
    if (out) { *out = NULL; wrap_dev(f->dev, &g_iid_dev0, (void **)out); }
}
static HRESULT STDMETHODCALLTYPE fn_getpd(fence_wrap *f, REFGUID g, UINT *sz, void *d) { return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE fn_setpd(fence_wrap *f, REFGUID g, UINT sz, const void *d) { return S_OK; }
static HRESULT STDMETHODCALLTYPE fn_setpdi(fence_wrap *f, REFGUID g, const IUnknown *d) { return S_OK; }
static HRESULT STDMETHODCALLTYPE fn_mkshared(fence_wrap *f, const SECURITY_ATTRIBUTES *sa, DWORD acc, const WCHAR *nm, HANDLE *h)
{
    if (h) *h = NULL;
    return E_NOTIMPL;
}
static UINT64 STDMETHODCALLTYPE fn_completed(fence_wrap *f) { return (UINT64)__atomic_load_n(&f->completed, __ATOMIC_SEQ_CST); }
static HRESULT STDMETHODCALLTYPE fn_onevent(fence_wrap *f, UINT64 val, HANDLE ev)
{
    if (!ev) return S_OK;
    AcquireSRWLockExclusive(&f->lock);
    if ((UINT64)__atomic_load_n(&f->completed, __ATOMIC_SEQ_CST) >= val) {
        ReleaseSRWLockExclusive(&f->lock);
        SetEvent(ev);
        return S_OK;
    }
    if (f->nwaiters < 32) {
        f->waiters[f->nwaiters].val = val;
        f->waiters[f->nwaiters].ev = ev;
        f->nwaiters++;
        ReleaseSRWLockExclusive(&f->lock);
        return S_OK;
    }
    ReleaseSRWLockExclusive(&f->lock);
    return E_OUTOFMEMORY;
}

static const void *const g_fence_vtbl[10] = {
    (void *)fn_qi, (void *)fn_addref, (void *)fn_release,
    (void *)fn_getdev, (void *)fn_getpd, (void *)fn_setpd, (void *)fn_setpdi,
    (void *)fn_mkshared, (void *)fn_completed, (void *)fn_onevent
};

static void fence_signal_value(fence_wrap *f, UINT64 val)
{
    UINT i = 0;
    AcquireSRWLockExclusive(&f->lock);
    __atomic_store_n(&f->completed, (LONG64)val, __ATOMIC_SEQ_CST);
    while (i < f->nwaiters) {
        if (f->waiters[i].val <= val) {
            HANDLE ev = f->waiters[i].ev;
            f->waiters[i] = f->waiters[--f->nwaiters];
            SetEvent(ev);
        } else i++;
    }
    ReleaseSRWLockExclusive(&f->lock);
}

/* ---- Shared GO_ON trampoline macro ---------------------------------------- */
#ifdef _WIN64
#define GO_ON(n) __attribute__((naked)) static void go_on_##n(void) \
    { __asm__ volatile("movq 8(%%rcx), %%rcx\n\tmovq (%%rcx), %%rax\n\tjmpq *%c0(%%rax)" : : "i"((n) * 8)); }
#else
#define GO_ON(n) __attribute__((naked)) static void go_on_##n(void) \
    { __asm__ volatile("movl 4(%%esp), %%eax\n\tmovl 4(%%eax), %%eax\n\tmovl %%eax, 4(%%esp)\n\t" \
                       "movl (%%eax), %%ecx\n\tjmpl *%c0(%%ecx)" : : "i"((n) * 4)); }
#endif

GO_ON(4)   GO_ON(6)   GO_ON(7)   GO_ON(8)   GO_ON(9)   GO_ON(10)  GO_ON(11)  GO_ON(12)  GO_ON(13)  GO_ON(14)
GO_ON(15)  GO_ON(16)  GO_ON(17)  GO_ON(18)  GO_ON(19)  GO_ON(20)  GO_ON(21)  GO_ON(22)  GO_ON(23)  GO_ON(24)
GO_ON(25)  GO_ON(26)  GO_ON(27)  GO_ON(28)  GO_ON(29)  GO_ON(30)  GO_ON(31)  GO_ON(32)  GO_ON(33)  GO_ON(34)
GO_ON(35)  GO_ON(36)  GO_ON(37)  GO_ON(38)  GO_ON(39)  GO_ON(41)  GO_ON(42)  GO_ON(43)  GO_ON(44)  GO_ON(45)
GO_ON(46)  GO_ON(47)  GO_ON(48)  GO_ON(49)  GO_ON(50)  GO_ON(51)  GO_ON(52)  GO_ON(53)  GO_ON(54)  GO_ON(55)
GO_ON(56)  GO_ON(57)  GO_ON(58)  GO_ON(59)  GO_ON(60)  GO_ON(61)  GO_ON(62)  GO_ON(63)  GO_ON(64)  GO_ON(65)
GO_ON(66)  GO_ON(67)  GO_ON(68)  GO_ON(69)  GO_ON(70)  GO_ON(71)  GO_ON(72)  GO_ON(73)  GO_ON(74)  GO_ON(75)
GO_ON(76)  GO_ON(77)  GO_ON(78)  GO_ON(79)  GO_ON(80)  GO_ON(81)  GO_ON(82)  GO_ON(83)  GO_ON(84)  GO_ON(85)
GO_ON(86)  GO_ON(87)  GO_ON(88)  GO_ON(89)  GO_ON(90)  GO_ON(91)  GO_ON(92)  GO_ON(93)  GO_ON(94)  GO_ON(95)
GO_ON(96)  GO_ON(97)  GO_ON(98)  GO_ON(99)  GO_ON(100) GO_ON(101) GO_ON(102) GO_ON(103) GO_ON(104) GO_ON(105)
GO_ON(106) GO_ON(107) GO_ON(108) GO_ON(109) GO_ON(110) GO_ON(111) GO_ON(112) GO_ON(113) GO_ON(114)

/* ---- ID3D11DeviceContext4 wrapper ----------------------------------------- */
static HRESULT STDMETHODCALLTYPE cw_qi(ctx_wrap *w, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!iid) return E_INVALIDARG;
    if (IsEqualGUID(iid, &g_iid_unk) || IsEqualGUID(iid, &g_iid_child) ||
        IsEqualGUID(iid, &g_iid_ctx0) || IsEqualGUID(iid, &g_iid_ctx1) ||
        IsEqualGUID(iid, &g_iid_ctx2) || IsEqualGUID(iid, &g_iid_ctx3) ||
        IsEqualGUID(iid, &g_iid_ctx4)) {
        InterlockedIncrement(&w->refs);
        *out = w;
        return S_OK;
    }
    if (IsEqualGUID(iid, &g_iid_mt)) {
        if (SUCCEEDED(w->real->lpVtbl->QueryInterface(w->real, iid, out))) return S_OK;
        if (w->dev_real && SUCCEEDED(w->dev_real->lpVtbl->QueryInterface(w->dev_real, iid, out))) return S_OK;
        return make_mt_fallback(out);
    }
    return w->real->lpVtbl->QueryInterface(w->real, iid, out);
}
static ULONG STDMETHODCALLTYPE cw_addref(ctx_wrap *w) { return (ULONG)InterlockedIncrement(&w->refs); }
static ULONG STDMETHODCALLTYPE cw_release(ctx_wrap *w)
{
    LONG n = InterlockedDecrement(&w->refs);
    if (!n) {
        D11_REL(w->real4); D11_REL(w->real3); D11_REL(w->real2); D11_REL(w->real1);
        D11_REL(w->real); D11_REL(w->dev_real);
        d11_free(w);
    }
    return (ULONG)n;
}
static void STDMETHODCALLTYPE cw_getdev(ctx_wrap *w, ID3D11Device **out)
{
    if (!out) return;
    *out = NULL;
    if (w->dev_real) wrap_dev(w->dev_real, &g_iid_dev0, (void **)out);
}
/* ID3D11DeviceContext1 slots 115..133 */
static void STDMETHODCALLTYPE cw_copy_sub1(ctx_wrap *w, ID3D11Resource *dst, UINT dsub, UINT dx, UINT dy, UINT dz,
                                           ID3D11Resource *src, UINT ssub, const D3D11_BOX *box, UINT flags)
{
    if (w->real1) { w->real1->lpVtbl->CopySubresourceRegion1(w->real1, dst, dsub, dx, dy, dz, src, ssub, box, flags); return; }
    w->real->lpVtbl->CopySubresourceRegion(w->real, dst, dsub, dx, dy, dz, src, ssub, box);
}
static void STDMETHODCALLTYPE cw_upd_sub1(ctx_wrap *w, ID3D11Resource *dst, UINT dsub, const D3D11_BOX *box,
                                          const void *data, UINT rp, UINT dp, UINT flags)
{
    if (w->real1) { w->real1->lpVtbl->UpdateSubresource1(w->real1, dst, dsub, box, data, rp, dp, flags); return; }
    w->real->lpVtbl->UpdateSubresource(w->real, dst, dsub, box, data, rp, dp);
}
static void STDMETHODCALLTYPE cw_discard_res(ctx_wrap *w, ID3D11Resource *r)
    { if (w->real1) w->real1->lpVtbl->DiscardResource(w->real1, r); }
static void STDMETHODCALLTYPE cw_discard_view(ctx_wrap *w, ID3D11View *v)
    { if (w->real1) w->real1->lpVtbl->DiscardView(w->real1, v); }
#define SET_CB1(fn, base) \
static void STDMETHODCALLTYPE cw_##fn(ctx_wrap *w, UINT s, UINT n, ID3D11Buffer *const *b, const UINT *fc, const UINT *nc) \
    { if (w->real1) w->real1->lpVtbl->fn(w->real1, s, n, b, fc, nc); else w->real->lpVtbl->base(w->real, s, n, b); } \
static void STDMETHODCALLTYPE cw_get_##fn(ctx_wrap *w, UINT s, UINT n, ID3D11Buffer **b, UINT *fc, UINT *nc) \
    { if (w->real1) w->real1->lpVtbl->Get##fn##_stub /* placeholder */; }
#undef SET_CB1

static void STDMETHODCALLTYPE cw_vssetcb1(ctx_wrap *w, UINT s, UINT n, ID3D11Buffer *const *b, const UINT *fc, const UINT *nc)
    { if (w->real1) w->real1->lpVtbl->VSSetConstantBuffers1(w->real1, s, n, b, fc, nc); else w->real->lpVtbl->VSSetConstantBuffers(w->real, s, n, b); }
static void STDMETHODCALLTYPE cw_hssetcb1(ctx_wrap *w, UINT s, UINT n, ID3D11Buffer *const *b, const UINT *fc, const UINT *nc)
    { if (w->real1) w->real1->lpVtbl->HSSetConstantBuffers1(w->real1, s, n, b, fc, nc); else w->real->lpVtbl->HSSetConstantBuffers(w->real, s, n, b); }
static void STDMETHODCALLTYPE cw_dssetcb1(ctx_wrap *w, UINT s, UINT n, ID3D11Buffer *const *b, const UINT *fc, const UINT *nc)
    { if (w->real1) w->real1->lpVtbl->DSSetConstantBuffers1(w->real1, s, n, b, fc, nc); else w->real->lpVtbl->DSSetConstantBuffers(w->real, s, n, b); }
static void STDMETHODCALLTYPE cw_gssetcb1(ctx_wrap *w, UINT s, UINT n, ID3D11Buffer *const *b, const UINT *fc, const UINT *nc)
    { if (w->real1) w->real1->lpVtbl->GSSetConstantBuffers1(w->real1, s, n, b, fc, nc); else w->real->lpVtbl->GSSetConstantBuffers(w->real, s, n, b); }
static void STDMETHODCALLTYPE cw_pssetcb1(ctx_wrap *w, UINT s, UINT n, ID3D11Buffer *const *b, const UINT *fc, const UINT *nc)
    { if (w->real1) w->real1->lpVtbl->PSSetConstantBuffers1(w->real1, s, n, b, fc, nc); else w->real->lpVtbl->PSSetConstantBuffers(w->real, s, n, b); }
static void STDMETHODCALLTYPE cw_cssetcb1(ctx_wrap *w, UINT s, UINT n, ID3D11Buffer *const *b, const UINT *fc, const UINT *nc)
    { if (w->real1) w->real1->lpVtbl->CSSetConstantBuffers1(w->real1, s, n, b, fc, nc); else w->real->lpVtbl->CSSetConstantBuffers(w->real, s, n, b); }

static void STDMETHODCALLTYPE cw_vsgetcb1(ctx_wrap *w, UINT s, UINT n, ID3D11Buffer **b, UINT *fc, UINT *nc)
    { if (w->real1) w->real1->lpVtbl->VSGetConstantBuffers1(w->real1, s, n, b, fc, nc); else { if (fc) vx_memset(fc, 0, n*4); if (nc) vx_memset(nc, 0, n*4); w->real->lpVtbl->VSGetConstantBuffers(w->real, s, n, b); } }
static void STDMETHODCALLTYPE cw_hsgetcb1(ctx_wrap *w, UINT s, UINT n, ID3D11Buffer **b, UINT *fc, UINT *nc)
    { if (w->real1) w->real1->lpVtbl->HSGetConstantBuffers1(w->real1, s, n, b, fc, nc); else { if (fc) vx_memset(fc, 0, n*4); if (nc) vx_memset(nc, 0, n*4); w->real->lpVtbl->HSGetConstantBuffers(w->real, s, n, b); } }
static void STDMETHODCALLTYPE cw_dsgetcb1(ctx_wrap *w, UINT s, UINT n, ID3D11Buffer **b, UINT *fc, UINT *nc)
    { if (w->real1) w->real1->lpVtbl->DSGetConstantBuffers1(w->real1, s, n, b, fc, nc); else { if (fc) vx_memset(fc, 0, n*4); if (nc) vx_memset(nc, 0, n*4); w->real->lpVtbl->DSGetConstantBuffers(w->real, s, n, b); } }
static void STDMETHODCALLTYPE cw_gsgetcb1(ctx_wrap *w, UINT s, UINT n, ID3D11Buffer **b, UINT *fc, UINT *nc)
    { if (w->real1) w->real1->lpVtbl->GSGetConstantBuffers1(w->real1, s, n, b, fc, nc); else { if (fc) vx_memset(fc, 0, n*4); if (nc) vx_memset(nc, 0, n*4); w->real->lpVtbl->GSGetConstantBuffers(w->real, s, n, b); } }
static void STDMETHODCALLTYPE cw_psgetcb1(ctx_wrap *w, UINT s, UINT n, ID3D11Buffer **b, UINT *fc, UINT *nc)
    { if (w->real1) w->real1->lpVtbl->PSGetConstantBuffers1(w->real1, s, n, b, fc, nc); else { if (fc) vx_memset(fc, 0, n*4); if (nc) vx_memset(nc, 0, n*4); w->real->lpVtbl->PSGetConstantBuffers(w->real, s, n, b); } }
static void STDMETHODCALLTYPE cw_csgetcb1(ctx_wrap *w, UINT s, UINT n, ID3D11Buffer **b, UINT *fc, UINT *nc)
    { if (w->real1) w->real1->lpVtbl->CSGetConstantBuffers1(w->real1, s, n, b, fc, nc); else { if (fc) vx_memset(fc, 0, n*4); if (nc) vx_memset(nc, 0, n*4); w->real->lpVtbl->CSGetConstantBuffers(w->real, s, n, b); } }

static void STDMETHODCALLTYPE cw_swapstate(ctx_wrap *w, ID3DDeviceContextState *ns, ID3DDeviceContextState **ps)
{
    if (w->real1) { w->real1->lpVtbl->SwapDeviceContextState(w->real1, ns, ps); return; }
    if (ps) *ps = NULL;
}
static void STDMETHODCALLTYPE cw_clearview(ctx_wrap *w, ID3D11View *v, const FLOAT col[4], const D3D11_RECT *rc, UINT n)
{
    ID3D11RenderTargetView *rtv = NULL;
    ID3D11DepthStencilView *dsv = NULL;
    if (w->real1) { w->real1->lpVtbl->ClearView(w->real1, v, col, rc, n); return; }
    if (!v || !col) return;
    if (SUCCEEDED(v->lpVtbl->QueryInterface(v, &g_iid_rtv, (void **)&rtv)) && rtv) {
        w->real->lpVtbl->ClearRenderTargetView(w->real, rtv, col);
        D11_REL(rtv);
    } else if (SUCCEEDED(v->lpVtbl->QueryInterface(v, &g_iid_dsv, (void **)&dsv)) && dsv) {
        w->real->lpVtbl->ClearDepthStencilView(w->real, dsv, D3D11_CLEAR_DEPTH, col[0], 0);
        D11_REL(dsv);
    }
}
static void STDMETHODCALLTYPE cw_discard_v1(ctx_wrap *w, ID3D11View *v, const D3D11_RECT *rc, UINT n)
    { if (w->real1) w->real1->lpVtbl->DiscardView1(w->real1, v, rc, n); }
/* ID3D11DeviceContext2..4 slots 134..148 */
static HRESULT STDMETHODCALLTYPE cw_updtiles_m(ctx_wrap *w, ID3D11Resource *a, UINT b, const D3D11_TILED_RESOURCE_COORDINATE *c, const D3D11_TILE_REGION_SIZE *d, ID3D11Buffer *e, UINT f, const UINT *g, const UINT *h, const UINT *i, UINT j)
    { return w->real2 ? w->real2->lpVtbl->UpdateTileMappings(w->real2, a, b, c, d, e, f, g, h, i, j) : E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE cw_cpytiles_m(ctx_wrap *w, ID3D11Resource *a, const D3D11_TILED_RESOURCE_COORDINATE *b, ID3D11Resource *c, const D3D11_TILED_RESOURCE_COORDINATE *d, const D3D11_TILE_REGION_SIZE *e, UINT f)
    { return w->real2 ? w->real2->lpVtbl->CopyTileMappings(w->real2, a, b, c, d, e, f) : E_NOTIMPL; }
static void STDMETHODCALLTYPE cw_cpytiles(ctx_wrap *w, ID3D11Resource *a, const D3D11_TILED_RESOURCE_COORDINATE *b, const D3D11_TILE_REGION_SIZE *c, ID3D11Buffer *d, UINT64 e, UINT f)
    { if (w->real2) w->real2->lpVtbl->CopyTiles(w->real2, a, b, c, d, e, f); }
static void STDMETHODCALLTYPE cw_updtiles(ctx_wrap *w, ID3D11Resource *a, const D3D11_TILED_RESOURCE_COORDINATE *b, const D3D11_TILE_REGION_SIZE *c, const void *d, UINT e)
    { if (w->real2) w->real2->lpVtbl->UpdateTiles(w->real2, a, b, c, d, e); }
static HRESULT STDMETHODCALLTYPE cw_restile(ctx_wrap *w, ID3D11Buffer *a, UINT64 b)
    { return w->real2 ? w->real2->lpVtbl->ResizeTilePool(w->real2, a, b) : E_NOTIMPL; }
static void STDMETHODCALLTYPE cw_tbarrier(ctx_wrap *w, ID3D11DeviceChild *a, ID3D11DeviceChild *b)
    { if (w->real2) w->real2->lpVtbl->TiledResourceBarrier(w->real2, a, b); }
static BOOL STDMETHODCALLTYPE cw_isannot(ctx_wrap *w) { return w->real2 ? w->real2->lpVtbl->IsAnnotationEnabled(w->real2) : FALSE; }
static void STDMETHODCALLTYPE cw_setmark(ctx_wrap *w, const WCHAR *l, int d) { if (w->real2) w->real2->lpVtbl->SetMarkerInt(w->real2, l, d); }
static void STDMETHODCALLTYPE cw_begevt(ctx_wrap *w, const WCHAR *l, int d) { if (w->real2) w->real2->lpVtbl->BeginEventInt(w->real2, l, d); }
static void STDMETHODCALLTYPE cw_endevt(ctx_wrap *w) { if (w->real2) w->real2->lpVtbl->EndEvent(w->real2); }
static void STDMETHODCALLTYPE cw_flush1(ctx_wrap *w, D3D11_CONTEXT_TYPE t, HANDLE ev)
{
    if (w->real3) { w->real3->lpVtbl->Flush1(w->real3, t, ev); return; }
    w->real->lpVtbl->Flush(w->real);
    if (ev) SetEvent(ev);
}
static void STDMETHODCALLTYPE cw_sethwp(ctx_wrap *w, BOOL en) { if (w->real3) w->real3->lpVtbl->SetHardwareProtectionState(w->real3, en); }
static void STDMETHODCALLTYPE cw_gethwp(ctx_wrap *w, BOOL *en) { if (w->real3) w->real3->lpVtbl->GetHardwareProtectionState(w->real3, en); else if (en) *en = FALSE; }
static HRESULT STDMETHODCALLTYPE cw_signal(ctx_wrap *w, ID3D11Fence *fence, UINT64 val)
{
    if (w->real4) return w->real4->lpVtbl->Signal(w->real4, fence, val);
    if (!fence) return E_INVALIDARG;
    w->real->lpVtbl->Flush(w->real);
    if (*(const void **)fence == g_fence_vtbl) fence_signal_value((fence_wrap *)fence, val);
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE cw_wait(ctx_wrap *w, ID3D11Fence *fence, UINT64 val)
{
    if (w->real4) return w->real4->lpVtbl->Wait(w->real4, fence, val);
    return fence ? S_OK : E_INVALIDARG;
}

GO_ON(5) GO_ON(40)
#define GO_ON_30_39  (void *)go_on_30, (void *)go_on_31, (void *)go_on_32, (void *)go_on_33, (void *)go_on_34, (void *)go_on_35, (void *)go_on_36, (void *)go_on_37, (void *)go_on_38, (void *)go_on_39
static const void *const g_ctx_vtbl_full[149] = {
    (void *)cw_qi, (void *)cw_addref, (void *)cw_release,
    (void *)cw_getdev, (void *)go_on_4, (void *)go_on_5, (void *)go_on_6, (void *)go_on_7, (void *)go_on_8, (void *)go_on_9,
    (void *)go_on_10, (void *)go_on_11, (void *)go_on_12, (void *)go_on_13, (void *)go_on_14, (void *)go_on_15, (void *)go_on_16, (void *)go_on_17, (void *)go_on_18, (void *)go_on_19,
    (void *)go_on_20, (void *)go_on_21, (void *)go_on_22, (void *)go_on_23, (void *)go_on_24, (void *)go_on_25, (void *)go_on_26, (void *)go_on_27, (void *)go_on_28, (void *)go_on_29,
    GO_ON_30_39,
    (void *)go_on_40, (void *)go_on_41, (void *)go_on_42, (void *)go_on_43, (void *)go_on_44, (void *)go_on_45, (void *)go_on_46, (void *)go_on_47, (void *)go_on_48, (void *)go_on_49,
    (void *)go_on_50, (void *)go_on_51, (void *)go_on_52, (void *)go_on_53, (void *)go_on_54, (void *)go_on_55, (void *)go_on_56, (void *)go_on_57, (void *)go_on_58, (void *)go_on_59,
    (void *)go_on_60, (void *)go_on_61, (void *)go_on_62, (void *)go_on_63, (void *)go_on_64, (void *)go_on_65, (void *)go_on_66, (void *)go_on_67, (void *)go_on_68, (void *)go_on_69,
    (void *)go_on_70, (void *)go_on_71, (void *)go_on_72, (void *)go_on_73, (void *)go_on_74, (void *)go_on_75, (void *)go_on_76, (void *)go_on_77, (void *)go_on_78, (void *)go_on_79,
    (void *)go_on_80, (void *)go_on_81, (void *)go_on_82, (void *)go_on_83, (void *)go_on_84, (void *)go_on_85, (void *)go_on_86, (void *)go_on_87, (void *)go_on_88, (void *)go_on_89,
    (void *)go_on_90, (void *)go_on_91, (void *)go_on_92, (void *)go_on_93, (void *)go_on_94, (void *)go_on_95, (void *)go_on_96, (void *)go_on_97, (void *)go_on_98, (void *)go_on_99,
    (void *)go_on_100, (void *)go_on_101, (void *)go_on_102, (void *)go_on_103, (void *)go_on_104, (void *)go_on_105, (void *)go_on_106, (void *)go_on_107, (void *)go_on_108, (void *)go_on_109,
    (void *)go_on_110, (void *)go_on_111, (void *)go_on_112, (void *)go_on_113, (void *)go_on_114,
    (void *)cw_copy_sub1, (void *)cw_upd_sub1, (void *)cw_discard_res, (void *)cw_discard_view,
    (void *)cw_vssetcb1, (void *)cw_hssetcb1, (void *)cw_dssetcb1, (void *)cw_gssetcb1, (void *)cw_pssetcb1, (void *)cw_cssetcb1,
    (void *)cw_vsgetcb1, (void *)cw_hsgetcb1, (void *)cw_dsgetcb1, (void *)cw_gsgetcb1, (void *)cw_psgetcb1, (void *)cw_csgetcb1,
    (void *)cw_swapstate, (void *)cw_clearview, (void *)cw_discard_v1,
    (void *)cw_updtiles_m, (void *)cw_cpytiles_m, (void *)cw_cpytiles, (void *)cw_updtiles, (void *)cw_restile, (void *)cw_tbarrier,
    (void *)cw_isannot, (void *)cw_setmark, (void *)cw_begevt, (void *)cw_endevt,
    (void *)cw_flush1, (void *)cw_sethwp, (void *)cw_gethwp, (void *)cw_signal, (void *)cw_wait
};

static HRESULT wrap_ctx(ID3D11DeviceContext *base, ID3D11Device *dev_real, REFIID iid, void **out)
{
    ctx_wrap *w;
    HRESULT hr;
    if (!out) return E_POINTER;
    *out = NULL;
    if (!base) return E_INVALIDARG;
    if (*(const void **)base == g_ctx_vtbl_full) return cw_qi((ctx_wrap *)base, iid ? iid : &g_iid_ctx0, out);
    w = d11_zalloc(sizeof(*w));
    if (!w) return E_OUTOFMEMORY;
    w->vtbl = g_ctx_vtbl_full;
    w->refs = 1;
    (w->real = base)->lpVtbl->AddRef(base);
    if ((w->dev_real = dev_real)) dev_real->lpVtbl->AddRef(dev_real);
    base->lpVtbl->QueryInterface(base, &g_iid_ctx1, (void **)&w->real1);
    base->lpVtbl->QueryInterface(base, &g_iid_ctx2, (void **)&w->real2);
    base->lpVtbl->QueryInterface(base, &g_iid_ctx3, (void **)&w->real3);
    base->lpVtbl->QueryInterface(base, &g_iid_ctx4, (void **)&w->real4);
    hr = cw_qi(w, iid ? iid : &g_iid_ctx0, out);
    cw_release(w);
    return hr;
}

/* Interop with dxvx.dll so D3D11CreateDevice <-> IDXGIDevice::GetAdapter <->
 * IDXGIAdapter::GetParent(IDXGIFactory2..6) never bypasses dxvx wrappers. */
static HMODULE get_dxvx_mod(void)
{
    static volatile LONG st;
    static HMODULE mod;
    if (st != 2) {
        if (InterlockedCompareExchange(&st, 1, 0) == 0) {
            HMODULE m = GetModuleHandleW(L"dxvx.dll");
            if (!m) {
                WCHAR p[MAX_PATH];
                UINT n = GetSystemDirectoryW(p, MAX_PATH - 16);
                if (n && n < MAX_PATH - 16) {
                    p[n] = '\\';
                    vx_wcscpyn(p + n + 1, L"dxvx.dll", MAX_PATH - n - 1);
                    m = LoadLibraryExW(p, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
                }
            }
            mod = m;
            InterlockedExchange(&st, 2);
        } else {
            while (st != 2) Sleep(0);
        }
    }
    return mod;
}

static IDXGIAdapter *dxvx_unwrap_adapter(IDXGIAdapter *a)
{
    typedef IDXGIAdapter *(WINAPI *fn_t)(IDXGIAdapter *);
    HMODULE m;
    fn_t f;
    if (!a) return NULL;
    m = GetModuleHandleW(L"dxvx.dll");
    f = m ? (fn_t)(void *)GetProcAddress(m, "VxDxgiUnwrapAdapter") : NULL;
    return f ? f(a) : a;
}

static HRESULT dxvx_wrap_adapter(IDXGIAdapter *raw, IDXGIAdapter **out)
{
    typedef HRESULT (WINAPI *fn_t)(IDXGIAdapter *, REFIID, void **);
    HMODULE m = get_dxvx_mod();
    fn_t f = m ? (fn_t)(void *)GetProcAddress(m, "VxDxgiWrapAdapter") : NULL;
    if (f) return f(raw, NULL, (void **)out);
    raw->lpVtbl->AddRef(raw);
    *out = raw;
    return S_OK;
}

static void dxvx_wrap_swapchain_inplace(IDXGISwapChain **psc)
{
    typedef HRESULT (WINAPI *fn_t)(IDXGISwapChain *, REFIID, void **);
    HMODULE m;
    fn_t f;
    IDXGISwapChain *wrapped = NULL;
    if (!psc || !*psc) return;
    m = get_dxvx_mod();
    f = m ? (fn_t)(void *)GetProcAddress(m, "VxDxgiWrapSwapChain") : NULL;
    if (f && SUCCEEDED(f(*psc, NULL, (void **)&wrapped)) && wrapped) {
        (*psc)->lpVtbl->Release(*psc);
        *psc = wrapped;
    }
}

/* Embedded IDXGIDevice..IDXGIDevice4 interface on dev_wrap so GetAdapter()
 * and GetParent(IDXGIAdapter) return dxvx-wrapped adapters while preserving
 * strict COM IUnknown identity with ID3D11Device. */
static const GUID g_iid_dxgiobj  = { 0xaec22fb8, 0x76f3, 0x4639, { 0x9b, 0xe0, 0x28, 0xeb, 0x43, 0xa6, 0x7a, 0x2e } };
static const GUID g_iid_dxgi_dev0 = { 0x54ec77fa, 0x1377, 0x44e6, { 0x8c, 0x32, 0x88, 0xfd, 0x5f, 0x44, 0xc8, 0x4c } };
static const GUID g_iid_dxgi_dev1 = { 0x77db970f, 0x6276, 0x48ba, { 0xba, 0x28, 0x07, 0x01, 0x43, 0xb4, 0x39, 0x2c } };
static const GUID g_iid_dxgi_dev2 = { 0x05008617, 0xfbfd, 0x4051, { 0xa7, 0x90, 0x14, 0x48, 0x84, 0xb4, 0xf6, 0xa9 } };
static const GUID g_iid_dxgi_dev3 = { 0x6007896c, 0x3244, 0x4afd, { 0xbf, 0x18, 0xa6, 0xd3, 0xbe, 0xda, 0x50, 0x23 } };
static const GUID g_iid_dxgi_dev4 = { 0x95b4f95f, 0xd8da, 0x4ca4, { 0x9e, 0xe6, 0x3b, 0x76, 0xd5, 0x96, 0x8a, 0x10 } };

static HRESULT STDMETHODCALLTYPE dw_qi(dev_wrap *w, REFIID iid, void **out);
static ULONG STDMETHODCALLTYPE dw_addref(dev_wrap *w);
static ULONG STDMETHODCALLTYPE dw_release(dev_wrap *w);
static const void *const g_dxd_vtbl[21];

static dev_wrap *dxd_owner(void *self)
{
    return (dev_wrap *)((BYTE *)self - offsetof(dev_wrap, dxd_vtbl));
}

static BOOL is_dxgi_dev_iid(REFIID iid)
{
    return IsEqualGUID(iid, &g_iid_dxgiobj) ||
           IsEqualGUID(iid, &g_iid_dxgi_dev0) || IsEqualGUID(iid, &g_iid_dxgi_dev1) ||
           IsEqualGUID(iid, &g_iid_dxgi_dev2) || IsEqualGUID(iid, &g_iid_dxgi_dev3) ||
           IsEqualGUID(iid, &g_iid_dxgi_dev4);
}

static HRESULT STDMETHODCALLTYPE dxd_qi(void *self, REFIID iid, void **out)
{
    dev_wrap *w = dxd_owner(self);
    return dw_qi(w, iid, out);
}
static ULONG STDMETHODCALLTYPE dxd_addref(void *self) { return dw_addref(dxd_owner(self)); }
static ULONG STDMETHODCALLTYPE dxd_release(void *self) { return dw_release(dxd_owner(self)); }
static HRESULT STDMETHODCALLTYPE dxd_setpriv(void *self, REFGUID g, UINT sz, const void *p)
    { dev_wrap *w = dxd_owner(self); return w->dxgi0->lpVtbl->SetPrivateData(w->dxgi0, g, sz, p); }
static HRESULT STDMETHODCALLTYPE dxd_setprivif(void *self, REFGUID g, const IUnknown *p)
    { dev_wrap *w = dxd_owner(self); return w->dxgi0->lpVtbl->SetPrivateDataInterface(w->dxgi0, g, p); }
static HRESULT STDMETHODCALLTYPE dxd_getpriv(void *self, REFGUID g, UINT *sz, void *p)
    { dev_wrap *w = dxd_owner(self); return w->dxgi0->lpVtbl->GetPrivateData(w->dxgi0, g, sz, p); }
static HRESULT STDMETHODCALLTYPE dxd_getpar(void *self, REFIID iid, void **out)
{
    dev_wrap *w = dxd_owner(self);
    IDXGIAdapter *raw = NULL;
    HRESULT hr = w->dxgi0->lpVtbl->GetAdapter(w->dxgi0, &raw);
    if (SUCCEEDED(hr) && raw) {
        IDXGIAdapter *wa = NULL;
        if (SUCCEEDED(dxvx_wrap_adapter(raw, &wa)) && wa) {
            hr = wa->lpVtbl->QueryInterface(wa, iid, out);
            wa->lpVtbl->Release(wa);
            raw->lpVtbl->Release(raw);
            if (SUCCEEDED(hr)) return hr;
        } else {
            raw->lpVtbl->Release(raw);
        }
    }
    return w->dxgi0->lpVtbl->GetParent(w->dxgi0, iid, out);
}
static HRESULT STDMETHODCALLTYPE dxd_getadp(void *self, IDXGIAdapter **out)
{
    dev_wrap *w = dxd_owner(self);
    IDXGIAdapter *raw = NULL;
    HRESULT hr;
    if (!out) return E_POINTER;
    *out = NULL;
    hr = w->dxgi0->lpVtbl->GetAdapter(w->dxgi0, &raw);
    if (FAILED(hr) || !raw) return hr;
    hr = dxvx_wrap_adapter(raw, out);
    raw->lpVtbl->Release(raw);
    return hr;
}
static HRESULT STDMETHODCALLTYPE dxd_createsurf(void *self, const DXGI_SURFACE_DESC *d, UINT n, DXGI_USAGE u, const DXGI_SHARED_RESOURCE *sr, IDXGISurface **s)
    { dev_wrap *w = dxd_owner(self); return w->dxgi0->lpVtbl->CreateSurface(w->dxgi0, d, n, u, sr, s); }
static HRESULT STDMETHODCALLTYPE dxd_queryres(void *self, IUnknown *const *r, DXGI_RESIDENCY *s, UINT n)
    { dev_wrap *w = dxd_owner(self); return w->dxgi0->lpVtbl->QueryResourceResidency(w->dxgi0, r, s, n); }
static HRESULT STDMETHODCALLTYPE dxd_setprio(void *self, INT p)
    { dev_wrap *w = dxd_owner(self); return w->dxgi0->lpVtbl->SetGPUThreadPriority(w->dxgi0, p); }
static HRESULT STDMETHODCALLTYPE dxd_getprio(void *self, INT *p)
    { dev_wrap *w = dxd_owner(self); return w->dxgi0->lpVtbl->GetGPUThreadPriority(w->dxgi0, p); }
/* IDXGIDevice1 */
static HRESULT STDMETHODCALLTYPE dxd_setmaxlat(void *self, UINT lat)
{
    dev_wrap *w = dxd_owner(self);
    if (w->dxgi1) return w->dxgi1->lpVtbl->SetMaximumFrameLatency(w->dxgi1, lat);
    if (lat > 16) return E_INVALIDARG;
    w->max_lat = lat ? lat : 3;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE dxd_getmaxlat(void *self, UINT *lat)
{
    dev_wrap *w = dxd_owner(self);
    if (w->dxgi1) return w->dxgi1->lpVtbl->GetMaximumFrameLatency(w->dxgi1, lat);
    if (!lat) return E_POINTER;
    *lat = w->max_lat ? w->max_lat : 3;
    return S_OK;
}
/* IDXGIDevice2 */
static HRESULT STDMETHODCALLTYPE dxd_offer(void *self, UINT n, IDXGIResource *const *res, DXGI_OFFER_RESOURCE_PRIORITY p)
{
    dev_wrap *w = dxd_owner(self);
    if (w->dxgi2) return w->dxgi2->lpVtbl->OfferResources(w->dxgi2, n, res, p);
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE dxd_reclaim(void *self, UINT n, IDXGIResource *const *res, BOOL *disc)
{
    dev_wrap *w = dxd_owner(self);
    UINT i;
    if (w->dxgi2) return w->dxgi2->lpVtbl->ReclaimResources(w->dxgi2, n, res, disc);
    if (disc) for (i = 0; i < n; i++) disc[i] = FALSE;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE dxd_enqev(void *self, HANDLE ev)
{
    dev_wrap *w = dxd_owner(self);
    if (w->dxgi2) return w->dxgi2->lpVtbl->EnqueueSetEvent(w->dxgi2, ev);
    if (!ev) return E_INVALIDARG;
    SetEvent(ev);
    return S_OK;
}
/* IDXGIDevice3 */
static void STDMETHODCALLTYPE dxd_trim(void *self)
{
    dev_wrap *w = dxd_owner(self);
    if (w->dxgi3) w->dxgi3->lpVtbl->Trim(w->dxgi3);
}
/* IDXGIDevice4 */
static HRESULT STDMETHODCALLTYPE dxd_offer1(void *self, UINT n, IDXGIResource *const *res, DXGI_OFFER_RESOURCE_PRIORITY p, UINT fl)
{
    dev_wrap *w = dxd_owner(self);
    if (w->dxgi4) return w->dxgi4->lpVtbl->OfferResources1(w->dxgi4, n, res, p, fl);
    if (w->dxgi2) return w->dxgi2->lpVtbl->OfferResources(w->dxgi2, n, res, p);
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE dxd_reclaim1(void *self, UINT n, IDXGIResource *const *res, DXGI_RECLAIM_RESOURCE_RESULTS *res_out)
{
    dev_wrap *w = dxd_owner(self);
    UINT i;
    if (w->dxgi4) return w->dxgi4->lpVtbl->ReclaimResources1(w->dxgi4, n, res, res_out);
    if (w->dxgi2) {
        BOOL tmp[16], *disc = n <= 16 ? tmp : (BOOL *)d11_zalloc(n * sizeof(BOOL));
        HRESULT hr;
        if (!disc) return E_OUTOFMEMORY;
        hr = w->dxgi2->lpVtbl->ReclaimResources(w->dxgi2, n, res, disc);
        if (SUCCEEDED(hr) && res_out) {
            for (i = 0; i < n; i++) res_out[i] = disc[i] ? DXGI_RECLAIM_RESOURCE_RESULT_DISCARDED : DXGI_RECLAIM_RESOURCE_RESULT_OK;
        }
        if (disc != tmp) d11_free(disc);
        return hr;
    }
    if (res_out) for (i = 0; i < n; i++) res_out[i] = DXGI_RECLAIM_RESOURCE_RESULT_OK;
    return S_OK;
}

static const void *const g_dxd_vtbl[21] = {
    (void *)dxd_qi, (void *)dxd_addref, (void *)dxd_release,
    (void *)dxd_setpriv, (void *)dxd_setprivif, (void *)dxd_getpriv, (void *)dxd_getpar,
    (void *)dxd_getadp, (void *)dxd_createsurf, (void *)dxd_queryres, (void *)dxd_setprio, (void *)dxd_getprio,
    (void *)dxd_setmaxlat, (void *)dxd_getmaxlat,
    (void *)dxd_offer, (void *)dxd_reclaim, (void *)dxd_enqev,
    (void *)dxd_trim,
    (void *)dxd_offer1, (void *)dxd_reclaim1,
    NULL
};

/* ---- ID3D11Device5 wrapper ------------------------------------------------ */
static HRESULT STDMETHODCALLTYPE dw_qi(dev_wrap *w, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!iid) return E_INVALIDARG;
    if (IsEqualGUID(iid, &g_iid_unk) || IsEqualGUID(iid, &g_iid_dev0) ||
        IsEqualGUID(iid, &g_iid_dev1) || IsEqualGUID(iid, &g_iid_dev2) ||
        IsEqualGUID(iid, &g_iid_dev3) || IsEqualGUID(iid, &g_iid_dev4) ||
        IsEqualGUID(iid, &g_iid_dev5)) {
        InterlockedIncrement(&w->refs);
        *out = w;
        return S_OK;
    }
    if (w->dxgi0 && is_dxgi_dev_iid(iid)) {
        InterlockedIncrement(&w->refs);
        *out = &w->dxd_vtbl;
        return S_OK;
    }
    if (IsEqualGUID(iid, &g_iid_mt)) {
        if (SUCCEEDED(w->real->lpVtbl->QueryInterface(w->real, iid, out))) return S_OK;
        return make_mt_fallback(out);
    }
    return w->real->lpVtbl->QueryInterface(w->real, iid, out);
}
static ULONG STDMETHODCALLTYPE dw_addref(dev_wrap *w) { return (ULONG)InterlockedIncrement(&w->refs); }
static ULONG STDMETHODCALLTYPE dw_release(dev_wrap *w)
{
    LONG n = InterlockedDecrement(&w->refs);
    if (!n) {
        D11_REL(w->dxgi4); D11_REL(w->dxgi3); D11_REL(w->dxgi2);
        D11_REL(w->dxgi1); D11_REL(w->dxgi0);
        D11_REL(w->real5); D11_REL(w->real4); D11_REL(w->real3);
        D11_REL(w->real2); D11_REL(w->real1); D11_REL(w->real);
        d11_free(w);
    }
    return (ULONG)n;
}
static HRESULT STDMETHODCALLTYPE dw_tex2d(dev_wrap *w, const D3D11_TEXTURE2D_DESC *desc, const D3D11_SUBRESOURCE_DATA *init, ID3D11Texture2D **out)
{
    D3D11_TEXTURE2D_DESC copy;
    if (desc && !w->real1 && (desc->MiscFlags & D3D11_RESOURCE_MISC_SHARED_NTHANDLE)) {
        copy = *desc;
        copy.MiscFlags = (copy.MiscFlags & ~D3D11_RESOURCE_MISC_SHARED_NTHANDLE) | D3D11_RESOURCE_MISC_SHARED;
        desc = &copy;
    }
    return w->real->lpVtbl->CreateTexture2D(w->real, desc, init, out);
}
static void STDMETHODCALLTYPE dw_imm(dev_wrap *w, ID3D11DeviceContext **out)
{
    ID3D11DeviceContext *raw = NULL;
    if (!out) return;
    *out = NULL;
    w->real->lpVtbl->GetImmediateContext(w->real, &raw);
    if (raw) { wrap_ctx(raw, w->real, &g_iid_ctx0, (void **)out); D11_REL(raw); }
}
/* ID3D11Device1..5 slots 43..68 */
static void STDMETHODCALLTYPE dw_imm1(dev_wrap *w, ID3D11DeviceContext1 **out)
{
    ID3D11DeviceContext *raw = NULL;
    if (!out) return;
    *out = NULL;
    w->real->lpVtbl->GetImmediateContext(w->real, &raw);
    if (raw) { wrap_ctx(raw, w->real, &g_iid_ctx1, (void **)out); D11_REL(raw); }
}
static HRESULT STDMETHODCALLTYPE dw_def1(dev_wrap *w, UINT fl, ID3D11DeviceContext1 **out)
{
    ID3D11DeviceContext *raw = NULL;
    HRESULT hr;
    if (!out) return E_POINTER;
    *out = NULL;
    hr = w->real->lpVtbl->CreateDeferredContext(w->real, fl, &raw);
    if (SUCCEEDED(hr) && raw) { hr = wrap_ctx(raw, w->real, &g_iid_ctx1, (void **)out); D11_REL(raw); }
    return hr;
}
static HRESULT STDMETHODCALLTYPE dw_blend1(dev_wrap *w, const D3D11_BLEND_DESC1 *d, ID3D11BlendState1 **out)
{
    D3D11_BLEND_DESC d0;
    UINT i;
    if (w->real1) return w->real1->lpVtbl->CreateBlendState1(w->real1, d, out);
    if (!d || !out) return E_INVALIDARG;
    d0.AlphaToCoverageEnable = d->AlphaToCoverageEnable;
    d0.IndependentBlendEnable = d->IndependentBlendEnable;
    for (i = 0; i < 8; i++) {
        d0.RenderTarget[i].BlendEnable = d->RenderTarget[i].BlendEnable;
        d0.RenderTarget[i].SrcBlend = d->RenderTarget[i].SrcBlend;
        d0.RenderTarget[i].DestBlend = d->RenderTarget[i].DestBlend;
        d0.RenderTarget[i].BlendOp = d->RenderTarget[i].BlendOp;
        d0.RenderTarget[i].SrcBlendAlpha = d->RenderTarget[i].SrcBlendAlpha;
        d0.RenderTarget[i].DestBlendAlpha = d->RenderTarget[i].DestBlendAlpha;
        d0.RenderTarget[i].BlendOpAlpha = d->RenderTarget[i].BlendOpAlpha;
        d0.RenderTarget[i].RenderTargetWriteMask = d->RenderTarget[i].RenderTargetWriteMask;
    }
    return w->real->lpVtbl->CreateBlendState(w->real, &d0, (ID3D11BlendState **)out);
}
static HRESULT STDMETHODCALLTYPE dw_rast1(dev_wrap *w, const D3D11_RASTERIZER_DESC1 *d, ID3D11RasterizerState1 **out)
{
    D3D11_RASTERIZER_DESC d0;
    if (w->real1) return w->real1->lpVtbl->CreateRasterizerState1(w->real1, d, out);
    if (!d || !out) return E_INVALIDARG;
    d0.FillMode = d->FillMode; d0.CullMode = d->CullMode;
    d0.FrontCounterClockwise = d->FrontCounterClockwise; d0.DepthBias = d->DepthBias;
    d0.DepthBiasClamp = d->DepthBiasClamp; d0.SlopeScaledDepthBias = d->SlopeScaledDepthBias;
    d0.DepthClipEnable = d->DepthClipEnable; d0.ScissorEnable = d->ScissorEnable;
    d0.MultisampleEnable = d->MultisampleEnable; d0.AntialiasedLineEnable = d->AntialiasedLineEnable;
    return w->real->lpVtbl->CreateRasterizerState(w->real, &d0, (ID3D11RasterizerState **)out);
}
static HRESULT STDMETHODCALLTYPE dw_ctxstate(dev_wrap *w, UINT fl, const D3D_FEATURE_LEVEL *lvls, UINT n, UINT sdk,
                                            REFIID emu, D3D_FEATURE_LEVEL *chosen, ID3DDeviceContextState **out)
{
    if (w->real1) return w->real1->lpVtbl->CreateDeviceContextState(w->real1, fl, lvls, n, sdk, emu, chosen, out);
    if (out) *out = NULL;
    return E_NOTIMPL;
}
static HRESULT STDMETHODCALLTYPE dw_openshared1(dev_wrap *w, HANDLE h, REFIID iid, void **out)
{
    if (w->real1) return w->real1->lpVtbl->OpenSharedResource1(w->real1, h, iid, out);
    return w->real->lpVtbl->OpenSharedResource(w->real, h, iid, out);
}
static HRESULT STDMETHODCALLTYPE dw_opensharedname(dev_wrap *w, LPCWSTR name, DWORD acc, REFIID iid, void **out)
{
    if (w->real1) return w->real1->lpVtbl->OpenSharedResourceByName(w->real1, name, acc, iid, out);
    if (out) *out = NULL;
    return E_NOTIMPL;
}
static void STDMETHODCALLTYPE dw_imm2(dev_wrap *w, ID3D11DeviceContext2 **out)
{
    ID3D11DeviceContext *raw = NULL;
    if (!out) return;
    *out = NULL;
    w->real->lpVtbl->GetImmediateContext(w->real, &raw);
    if (raw) { wrap_ctx(raw, w->real, &g_iid_ctx2, (void **)out); D11_REL(raw); }
}
static HRESULT STDMETHODCALLTYPE dw_def2(dev_wrap *w, UINT fl, ID3D11DeviceContext2 **out)
{
    ID3D11DeviceContext *raw = NULL;
    HRESULT hr;
    if (!out) return E_POINTER;
    *out = NULL;
    hr = w->real->lpVtbl->CreateDeferredContext(w->real, fl, &raw);
    if (SUCCEEDED(hr) && raw) { hr = wrap_ctx(raw, w->real, &g_iid_ctx2, (void **)out); D11_REL(raw); }
    return hr;
}
static void STDMETHODCALLTYPE dw_tiling(dev_wrap *w, ID3D11Resource *r, UINT *tc, D3D11_PACKED_MIP_DESC *mp, D3D11_TILE_SHAPE *ts, UINT *stc, UINT fst, D3D11_SUBRESOURCE_TILING *st)
{
    if (w->real2) { w->real2->lpVtbl->GetResourceTiling(w->real2, r, tc, mp, ts, stc, fst, st); return; }
    if (tc) *tc = 0;
    if (stc) *stc = 0;
}
static HRESULT STDMETHODCALLTYPE dw_msql1(dev_wrap *w, DXGI_FORMAT fmt, UINT sc, UINT fl, UINT *ql)
{
    if (w->real2) return w->real2->lpVtbl->CheckMultisampleQualityLevels1(w->real2, fmt, sc, fl, ql);
    return w->real->lpVtbl->CheckMultisampleQualityLevels(w->real, fmt, sc, ql);
}
static HRESULT STDMETHODCALLTYPE dw_tex2d1(dev_wrap *w, const D3D11_TEXTURE2D_DESC1 *d, const D3D11_SUBRESOURCE_DATA *init, ID3D11Texture2D1 **out)
{
    D3D11_TEXTURE2D_DESC d0;
    if (w->real3) return w->real3->lpVtbl->CreateTexture2D1(w->real3, d, init, out);
    if (!d || !out) return E_INVALIDARG;
    vx_memcpy(&d0, d, sizeof(d0));
    return dw_tex2d(w, &d0, init, (ID3D11Texture2D **)out);
}
static HRESULT STDMETHODCALLTYPE dw_tex3d1(dev_wrap *w, const D3D11_TEXTURE3D_DESC1 *d, const D3D11_SUBRESOURCE_DATA *init, ID3D11Texture3D1 **out)
{
    D3D11_TEXTURE3D_DESC d0;
    if (w->real3) return w->real3->lpVtbl->CreateTexture3D1(w->real3, d, init, out);
    if (!d || !out) return E_INVALIDARG;
    vx_memcpy(&d0, d, sizeof(d0));
    return w->real->lpVtbl->CreateTexture3D(w->real, &d0, init, (ID3D11Texture3D **)out);
}
static HRESULT STDMETHODCALLTYPE dw_rast2(dev_wrap *w, const D3D11_RASTERIZER_DESC2 *d, ID3D11RasterizerState2 **out)
{
    D3D11_RASTERIZER_DESC1 d1;
    if (w->real3) return w->real3->lpVtbl->CreateRasterizerState2(w->real3, d, out);
    if (!d || !out) return E_INVALIDARG;
    vx_memcpy(&d1, d, sizeof(d1));
    return dw_rast1(w, &d1, (ID3D11RasterizerState1 **)out);
}
static HRESULT STDMETHODCALLTYPE dw_srv1(dev_wrap *w, ID3D11Resource *r, const D3D11_SHADER_RESOURCE_VIEW_DESC1 *d, ID3D11ShaderResourceView1 **out)
{
    if (w->real3) return w->real3->lpVtbl->CreateShaderResourceView1(w->real3, r, d, out);
    return w->real->lpVtbl->CreateShaderResourceView(w->real, r, (const D3D11_SHADER_RESOURCE_VIEW_DESC *)d, (ID3D11ShaderResourceView **)out);
}
static HRESULT STDMETHODCALLTYPE dw_uav1(dev_wrap *w, ID3D11Resource *r, const D3D11_UNORDERED_ACCESS_VIEW_DESC1 *d, ID3D11UnorderedAccessView1 **out)
{
    if (w->real3) return w->real3->lpVtbl->CreateUnorderedAccessView1(w->real3, r, d, out);
    return w->real->lpVtbl->CreateUnorderedAccessView(w->real, r, (const D3D11_UNORDERED_ACCESS_VIEW_DESC *)d, (ID3D11UnorderedAccessView **)out);
}
static HRESULT STDMETHODCALLTYPE dw_rtv1(dev_wrap *w, ID3D11Resource *r, const D3D11_RENDER_TARGET_VIEW_DESC1 *d, ID3D11RenderTargetView1 **out)
{
    if (w->real3) return w->real3->lpVtbl->CreateRenderTargetView1(w->real3, r, d, out);
    return w->real->lpVtbl->CreateRenderTargetView(w->real, r, (const D3D11_RENDER_TARGET_VIEW_DESC *)d, (ID3D11RenderTargetView **)out);
}
static HRESULT STDMETHODCALLTYPE dw_qry1(dev_wrap *w, const D3D11_QUERY_DESC1 *d, ID3D11Query1 **out)
{
    D3D11_QUERY_DESC d0;
    if (w->real3) return w->real3->lpVtbl->CreateQuery1(w->real3, d, out);
    if (!d || !out) return E_INVALIDARG;
    d0.Query = d->Query; d0.MiscFlags = d->MiscFlags;
    return w->real->lpVtbl->CreateQuery(w->real, &d0, (ID3D11Query **)out);
}
static void STDMETHODCALLTYPE dw_imm3(dev_wrap *w, ID3D11DeviceContext3 **out)
{
    ID3D11DeviceContext *raw = NULL;
    if (!out) return;
    *out = NULL;
    w->real->lpVtbl->GetImmediateContext(w->real, &raw);
    if (raw) { wrap_ctx(raw, w->real, &g_iid_ctx3, (void **)out); D11_REL(raw); }
}
static HRESULT STDMETHODCALLTYPE dw_def3(dev_wrap *w, UINT fl, ID3D11DeviceContext3 **out)
{
    ID3D11DeviceContext *raw = NULL;
    HRESULT hr;
    if (!out) return E_POINTER;
    *out = NULL;
    hr = w->real->lpVtbl->CreateDeferredContext(w->real, fl, &raw);
    if (SUCCEEDED(hr) && raw) { hr = wrap_ctx(raw, w->real, &g_iid_ctx3, (void **)out); D11_REL(raw); }
    return hr;
}
static void STDMETHODCALLTYPE dw_wsub(dev_wrap *w, ID3D11Resource *r, UINT sub, const D3D11_BOX *b, const void *d, UINT rp, UINT dp)
    { if (w->real3) w->real3->lpVtbl->WriteToSubresource(w->real3, r, sub, b, d, rp, dp); }
static void STDMETHODCALLTYPE dw_rsub(dev_wrap *w, void *d, UINT rp, UINT dp, ID3D11Resource *r, UINT sub, const D3D11_BOX *b)
    { if (w->real3) w->real3->lpVtbl->ReadFromSubresource(w->real3, d, rp, dp, r, sub, b); }
static HRESULT STDMETHODCALLTYPE dw_reg_dr(dev_wrap *w, HANDLE ev, DWORD *ck)
{
    if (w->real4) return w->real4->lpVtbl->RegisterDeviceRemovedEvent(w->real4, ev, ck);
    if (ck) *ck = 1;
    return S_OK;
}
static void STDMETHODCALLTYPE dw_unreg_dr(dev_wrap *w, DWORD ck)
    { if (w->real4) w->real4->lpVtbl->UnregisterDeviceRemoved(w->real4, ck); }
static HRESULT STDMETHODCALLTYPE dw_openfence(dev_wrap *w, HANDLE h, REFIID iid, void **out)
{
    if (w->real5) return w->real5->lpVtbl->OpenSharedFence(w->real5, h, iid, out);
    if (out) *out = NULL;
    return E_NOTIMPL;
}
static HRESULT STDMETHODCALLTYPE dw_mkfence(dev_wrap *w, UINT64 init, D3D11_FENCE_FLAG fl, REFIID iid, void **out)
{
    fence_wrap *f;
    HRESULT hr;
    if (w->real5) return w->real5->lpVtbl->CreateFence(w->real5, init, fl, iid, out);
    if (!out) return E_POINTER;
    *out = NULL;
    f = d11_zalloc(sizeof(*f));
    if (!f) return E_OUTOFMEMORY;
    f->vtbl = g_fence_vtbl;
    f->refs = 1;
    (f->dev = w->real)->lpVtbl->AddRef(w->real);
    f->completed = (LONG64)init;
    InitializeSRWLock(&f->lock);
    hr = fn_qi(f, iid ? iid : &g_iid_fence, out);
    fn_release(f);
    return hr;
}

GO_ON(3)
static const void *const g_dev_vtbl_full[69] = {
    (void *)dw_qi, (void *)dw_addref, (void *)dw_release,
    (void *)go_on_3, (void *)go_on_4, (void *)dw_tex2d, (void *)go_on_6, (void *)go_on_7, (void *)go_on_8, (void *)go_on_9,
    (void *)go_on_10, (void *)go_on_11, (void *)go_on_12, (void *)go_on_13, (void *)go_on_14, (void *)go_on_15, (void *)go_on_16, (void *)go_on_17, (void *)go_on_18, (void *)go_on_19,
    (void *)go_on_20, (void *)go_on_21, (void *)go_on_22, (void *)go_on_23, (void *)go_on_24, (void *)go_on_25, (void *)go_on_26, (void *)go_on_27, (void *)go_on_28, (void *)go_on_29,
    (void *)go_on_30, (void *)go_on_31, (void *)go_on_32, (void *)go_on_33, (void *)go_on_34, (void *)go_on_35, (void *)go_on_36, (void *)go_on_37, (void *)go_on_38, (void *)go_on_39,
    (void *)dw_imm, (void *)go_on_41, (void *)go_on_42,
    (void *)dw_imm1, (void *)dw_def1, (void *)dw_blend1, (void *)dw_rast1, (void *)dw_ctxstate, (void *)dw_openshared1, (void *)dw_opensharedname,
    (void *)dw_imm2, (void *)dw_def2, (void *)dw_tiling, (void *)dw_msql1,
    (void *)dw_tex2d1, (void *)dw_tex3d1, (void *)dw_rast2, (void *)dw_srv1, (void *)dw_uav1, (void *)dw_rtv1, (void *)dw_qry1,
    (void *)dw_imm3, (void *)dw_def3, (void *)dw_wsub, (void *)dw_rsub,
    (void *)dw_reg_dr, (void *)dw_unreg_dr, (void *)dw_openfence, (void *)dw_mkfence
};

static HRESULT wrap_dev(ID3D11Device *base, REFIID iid, void **out)
{
    dev_wrap *w;
    HRESULT hr;
    if (!out) return E_POINTER;
    *out = NULL;
    if (!base) return E_INVALIDARG;
    if (*(const void **)base == g_dev_vtbl_full) return dw_qi((dev_wrap *)base, iid ? iid : &g_iid_dev0, out);
    w = d11_zalloc(sizeof(*w));
    if (!w) return E_OUTOFMEMORY;
    w->vtbl = g_dev_vtbl_full;
    w->dxd_vtbl = g_dxd_vtbl;
    w->max_lat = 3;
    w->refs = 1;
    (w->real = base)->lpVtbl->AddRef(base);
    base->lpVtbl->QueryInterface(base, &g_iid_dev1, (void **)&w->real1);
    base->lpVtbl->QueryInterface(base, &g_iid_dev2, (void **)&w->real2);
    base->lpVtbl->QueryInterface(base, &g_iid_dev3, (void **)&w->real3);
    base->lpVtbl->QueryInterface(base, &g_iid_dev4, (void **)&w->real4);
    base->lpVtbl->QueryInterface(base, &g_iid_dev5, (void **)&w->real5);
    base->lpVtbl->QueryInterface(base, &g_iid_dxgi_dev0, (void **)&w->dxgi0);
    base->lpVtbl->QueryInterface(base, &g_iid_dxgi_dev1, (void **)&w->dxgi1);
    base->lpVtbl->QueryInterface(base, &g_iid_dxgi_dev2, (void **)&w->dxgi2);
    base->lpVtbl->QueryInterface(base, &g_iid_dxgi_dev3, (void **)&w->dxgi3);
    base->lpVtbl->QueryInterface(base, &g_iid_dxgi_dev4, (void **)&w->dxgi4);
    hr = dw_qi(w, iid ? iid : &g_iid_dev0, out);
    dw_release(w);
    return hr;
}

/* Internal interop helper used by dxvx.dll so native dxgi.dll receives the real
 * underlying ID3D11Device/IDXGIDevice instead of our COM wrappers. */
VX_EXPORT IUnknown *WINAPI vx_VxD3D11UnwrapDevice(IUnknown *u)
{
    if (!u) return NULL;
    if (*(const void **)u == g_dev_vtbl_full) return (IUnknown *)((dev_wrap *)u)->real;
    if (*(const void **)u == g_dxd_vtbl) return (IUnknown *)dxd_owner(u)->real;
    return u;
}

/* ---- D3D11CreateDevice / D3D11CreateDeviceAndSwapChain ---------------------- */
static UINT sanitize_levels(const D3D_FEATURE_LEVEL *in, UINT n, D3D_FEATURE_LEVEL *out, UINT cap, UINT max_lvl)
{
    UINT i, k = 0;
    for (i = 0; i < n && k < cap; i++) {
        if ((UINT)in[i] <= max_lvl) out[k++] = in[i];
    }
    return k;
}

static BOOL warp_fallback_enabled(void)
{
    WCHAR v[8] = {0};
    DWORD n = GetEnvironmentVariableW(L"VX_WARP_FALLBACK", v, 8);
    return n > 0 && !(n == 1 && v[0] == L'0');
}

VX_EXPORT HRESULT WINAPI vx_D3D11CreateDevice(IDXGIAdapter *adp, D3D_DRIVER_TYPE drv, HMODULE sw, UINT flags,
                                              const D3D_FEATURE_LEVEL *lvls, UINT nlvls, UINT sdk,
                                              ID3D11Device **dev_out, D3D_FEATURE_LEVEL *fl_out, ID3D11DeviceContext **ctx_out)
{
    D3D_FEATURE_LEVEL buf[16], buf110[16];
    const D3D_FEATURE_LEVEL *use_lvls = lvls;
    UINT use_n = nlvls, use_flags = flags;
    IDXGIAdapter *raw_adp = dxvx_unwrap_adapter(adp);
    ID3D11Device *raw_dev = NULL;
    ID3D11DeviceContext *raw_ctx = NULL;
    HRESULT hr;
    if (vx_shim_off(VX_SHIM_NO_DXGI))
        return D3D11CreateDevice(raw_adp, drv, sw, flags, lvls, nlvls, sdk, dev_out, fl_out, ctx_out);
#if VX_OS < 601
    use_flags &= ~(0x800u | 0x400u | 0x100u); /* VIDEO_SUPPORT | DEBUGGABLE | DISABLE_GPU_TIMEOUT */
#endif
    if (lvls && nlvls) {
        UINT k = sanitize_levels(lvls, nlvls > 16 ? 16 : nlvls, buf, 16, 0xb100u /* 11_1 */);
        if (k) { use_lvls = buf; use_n = k; }
    }
    hr = D3D11CreateDevice(raw_adp, drv, sw, use_flags, use_lvls, use_n, sdk,
                           dev_out ? &raw_dev : NULL, fl_out, ctx_out ? &raw_ctx : NULL);
#if VX_OS < 602
    /* Win7 SP1 without KB2670838 rejects VIDEO_SUPPORT / DEBUGGABLE / DISABLE_GPU_TIMEOUT. */
    if ((hr == E_INVALIDARG || hr == VX_DXGI_ERROR_UNSUPPORTED) && (use_flags & 0xD00u)) {
        use_flags &= ~0xD00u;
        hr = D3D11CreateDevice(raw_adp, drv, sw, use_flags, use_lvls, use_n, sdk,
                               dev_out ? &raw_dev : NULL, fl_out, ctx_out ? &raw_ctx : NULL);
    }
#endif
    if (hr == E_INVALIDARG && use_lvls && use_n) {
        UINT k = sanitize_levels(use_lvls, use_n, buf110, 16, 0xb000u /* 11_0 */);
        if (k && k < use_n) {
            use_lvls = buf110; use_n = k;
            hr = D3D11CreateDevice(raw_adp, drv, sw, use_flags, use_lvls, use_n, sdk,
                                   dev_out ? &raw_dev : NULL, fl_out, ctx_out ? &raw_ctx : NULL);
        }
    }
    if ((hr == VX_DXGI_ERROR_UNSUPPORTED || hr == E_FAIL) &&
        (drv == D3D_DRIVER_TYPE_HARDWARE || (raw_adp && drv == D3D_DRIVER_TYPE_UNKNOWN)) && warp_fallback_enabled()) {
        hr = D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_WARP, NULL, use_flags, use_lvls, use_n, sdk,
                               dev_out ? &raw_dev : NULL, fl_out, ctx_out ? &raw_ctx : NULL);
    }
    if (FAILED(hr)) {
        D11_REL(raw_dev); D11_REL(raw_ctx);
        if (dev_out) *dev_out = NULL;
        if (ctx_out) *ctx_out = NULL;
        return hr;
    }
    if (dev_out) {
        if (raw_dev) {
            if (FAILED(wrap_dev(raw_dev, &g_iid_dev0, (void **)dev_out))) *dev_out = raw_dev;
            else D11_REL(raw_dev);
        } else *dev_out = NULL;
    }
    if (ctx_out) {
        if (raw_ctx) {
            ID3D11Device *dr = (dev_out && *dev_out && *(const void **)*dev_out == g_dev_vtbl_full) ? ((dev_wrap *)*dev_out)->real : NULL;
            ID3D11Device *got_dr = NULL;
            if (!dr) { raw_ctx->lpVtbl->GetDevice(raw_ctx, &got_dr); dr = got_dr; }
            if (FAILED(wrap_ctx(raw_ctx, dr, &g_iid_ctx0, (void **)ctx_out))) *ctx_out = raw_ctx;
            else D11_REL(raw_ctx);
            D11_REL(got_dr);
        } else *ctx_out = NULL;
    }
    return hr;
}

VX_EXPORT HRESULT WINAPI vx_D3D11CreateDeviceAndSwapChain(IDXGIAdapter *adp, D3D_DRIVER_TYPE drv, HMODULE sw, UINT flags,
                                                          const D3D_FEATURE_LEVEL *lvls, UINT nlvls, UINT sdk,
                                                          const DXGI_SWAP_CHAIN_DESC *sc_desc, IDXGISwapChain **sc_out,
                                                          ID3D11Device **dev_out, D3D_FEATURE_LEVEL *fl_out, ID3D11DeviceContext **ctx_out)
{
    DXGI_SWAP_CHAIN_DESC sc_copy;
    const DXGI_SWAP_CHAIN_DESC *use_sc = sc_desc;
    D3D_FEATURE_LEVEL buf[16], buf110[16];
    const D3D_FEATURE_LEVEL *use_lvls = lvls;
    UINT use_n = nlvls, use_flags = flags;
    IDXGIAdapter *raw_adp = dxvx_unwrap_adapter(adp);
    ID3D11Device *raw_dev = NULL;
    ID3D11DeviceContext *raw_ctx = NULL;
    HRESULT hr;
    if (vx_shim_off(VX_SHIM_NO_DXGI))
        return D3D11CreateDeviceAndSwapChain(raw_adp, drv, sw, flags, lvls, nlvls, sdk, sc_desc, sc_out, dev_out, fl_out, ctx_out);
#if VX_OS < 601
    use_flags &= ~(0x800u | 0x400u | 0x100u);
#endif
    if (sc_desc) {
        sc_copy = *sc_desc;
        if ((int)sc_copy.SwapEffect == 4 /* FLIP_DISCARD */) sc_copy.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
#if VX_OS < 602
        if ((int)sc_copy.SwapEffect == 3 /* FLIP_SEQUENTIAL */) sc_copy.SwapEffect = DXGI_SWAP_EFFECT_SEQUENTIAL;
#endif
        sc_copy.Flags &= ~0x240u; /* WAITABLE_OBJECT | ALLOW_TEARING */
        use_sc = &sc_copy;
    }
    if (lvls && nlvls) {
        UINT k = sanitize_levels(lvls, nlvls > 16 ? 16 : nlvls, buf, 16, 0xb100u);
        if (k) { use_lvls = buf; use_n = k; }
    }
    hr = D3D11CreateDeviceAndSwapChain(raw_adp, drv, sw, use_flags, use_lvls, use_n, sdk, use_sc, sc_out,
                                       dev_out ? &raw_dev : NULL, fl_out, ctx_out ? &raw_ctx : NULL);
#if VX_OS < 602
    if ((hr == E_INVALIDARG || hr == VX_DXGI_ERROR_UNSUPPORTED) && (use_flags & 0xD00u)) {
        use_flags &= ~0xD00u;
        hr = D3D11CreateDeviceAndSwapChain(raw_adp, drv, sw, use_flags, use_lvls, use_n, sdk, use_sc, sc_out,
                                           dev_out ? &raw_dev : NULL, fl_out, ctx_out ? &raw_ctx : NULL);
    }
#endif
    if (hr == E_INVALIDARG && use_lvls && use_n) {
        UINT k = sanitize_levels(use_lvls, use_n, buf110, 16, 0xb000u);
        if (k && k < use_n) {
            use_lvls = buf110; use_n = k;
            hr = D3D11CreateDeviceAndSwapChain(raw_adp, drv, sw, use_flags, use_lvls, use_n, sdk, use_sc, sc_out,
                                               dev_out ? &raw_dev : NULL, fl_out, ctx_out ? &raw_ctx : NULL);
        }
    }
    if ((hr == VX_DXGI_ERROR_UNSUPPORTED || hr == E_FAIL) &&
        (drv == D3D_DRIVER_TYPE_HARDWARE || (raw_adp && drv == D3D_DRIVER_TYPE_UNKNOWN)) && warp_fallback_enabled()) {
        hr = D3D11CreateDeviceAndSwapChain(NULL, D3D_DRIVER_TYPE_WARP, NULL, use_flags, use_lvls, use_n, sdk, use_sc, sc_out,
                                           dev_out ? &raw_dev : NULL, fl_out, ctx_out ? &raw_ctx : NULL);
    }
    if (FAILED(hr)) {
        D11_REL(raw_dev); D11_REL(raw_ctx);
        if (dev_out) *dev_out = NULL;
        if (ctx_out) *ctx_out = NULL;
        return hr;
    }
    dxvx_wrap_swapchain_inplace(sc_out);
    if (dev_out) {
        if (raw_dev) {
            if (FAILED(wrap_dev(raw_dev, &g_iid_dev0, (void **)dev_out))) *dev_out = raw_dev;
            else D11_REL(raw_dev);
        } else *dev_out = NULL;
    }
    if (ctx_out) {
        if (raw_ctx) {
            ID3D11Device *dr = (dev_out && *dev_out && *(const void **)*dev_out == g_dev_vtbl_full) ? ((dev_wrap *)*dev_out)->real : NULL;
            ID3D11Device *got_dr = NULL;
            if (!dr) { raw_ctx->lpVtbl->GetDevice(raw_ctx, &got_dr); dr = got_dr; }
            if (FAILED(wrap_ctx(raw_ctx, dr, &g_iid_ctx0, (void **)ctx_out))) *ctx_out = raw_ctx;
            else D11_REL(raw_ctx);
            D11_REL(got_dr);
        } else *ctx_out = NULL;
    }
    return hr;
}

VX_EXPORT HRESULT WINAPI vx_D3D11On12CreateDevice(IUnknown *d12, UINT flags, const D3D_FEATURE_LEVEL *lvls, UINT nlvls,
                                                  IUnknown *const *queues, UINT nqueues, UINT nodemask,
                                                  ID3D11Device **dev, ID3D11DeviceContext **ctx, D3D_FEATURE_LEVEL *fl)
{
    if (dev) *dev = NULL;
    if (ctx) *ctx = NULL;
    VX_TRACE("D3D11On12CreateDevice");
    return VX_DXGI_ERROR_UNSUPPORTED;
}

VX_EXPORT HRESULT WINAPI vx_CreateDirect3D11DeviceFromDXGIDevice(void *dxgi, void **out)
{
    VX_NATIVE_UPDATE(D3D11_DLL, CreateDirect3D11DeviceFromDXGIDevice, HRESULT, (void *dxgi, void **out), (dxgi, out));
    if (!out) return E_POINTER;
    *out = NULL;
    return dxgi ? E_NOTIMPL : E_INVALIDARG;
}

VX_EXPORT HRESULT WINAPI vx_CreateDirect3D11SurfaceFromDXGISurface(void *dxgi, void **out)
{
    VX_NATIVE_UPDATE(D3D11_DLL, CreateDirect3D11SurfaceFromDXGISurface, HRESULT, (void *dxgi, void **out), (dxgi, out));
    if (!out) return E_POINTER;
    *out = NULL;
    return dxgi ? E_NOTIMPL : E_INVALIDARG;
}

BOOL WINAPI DllMainCRTStartup(HINSTANCE h, DWORD r, LPVOID p)
{
    if (r == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(h);
        vx_pin((void *)DllMainCRTStartup);
    }
    return TRUE;
}
