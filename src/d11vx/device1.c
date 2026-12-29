/* ID3D11Device1 for Unity, where Direct3D is 11.0 (Vista; 7 without its Platform Update).
 *
 * Unity 6 asks its device for ID3D11Device1, does not look at the answer and calls CheckFeatureSupport on it when it
 * lists what the PC can do: a call through NULL, about ten seconds after the start.
 * It gets an object here whose 40 methods of ID3D11Device are the real device's own, called on the real device. So
 * CheckFeatureSupport(D3D11_OPTIONS) says what Direct3D 11.0 says to it (E_INVALIDARG): nothing of 11.1 is
 * claimed. The seven methods of 11.1 refuse. QueryInterface is the real device's as well: to COM it is one object.
 *
 * Only UnityPlayer.dll gets it. To other programs E_NOINTERFACE is how Direct3D 11.0 is recognised (d11vx.c). */
#include "../common/vx.h"
#include <objbase.h>
#include <d3d11.h>
#include "../common/vtable.h"
#include "device1.h"

static const GUID iid_device1 = { 0xa04bfb29, 0x08ef, 0x43d6, { 0xa4, 0x9c, 0xa9, 0xbd, 0xbd, 0xcb, 0xe6, 0x86 } };

typedef struct { void *const *vt; ID3D11Device *real; LONG refs; } device1;     /* (<real> second: the jumps below) */
typedef HRESULT (WINAPI *query_fn)(ID3D11Device *, REFIID, void **);

static HRESULT WINAPI d1_query(device1 *d, REFIID iid, void **out) { return d->real->lpVtbl->QueryInterface(d->real, iid, out); }
static ULONG WINAPI d1_addref(device1 *d) { return InterlockedIncrement(&d->refs); }
static ULONG WINAPI d1_release(device1 *d)
{
    LONG n = InterlockedDecrement(&d->refs);
    if (!n) {
        ID3D11Device *real = d->real;
        HeapFree(GetProcessHeap(), 0, d);
        real->lpVtbl->Release(real);
    }
    return n;
}

/* Method <n> of ID3D11Device: the same arguments, on the real device */
#ifdef _WIN64
#define PASS(n) static __attribute__((naked)) void d1_##n(void) { \
    __asm__("movq 8(%rcx), %rcx\n\tmovq (%rcx), %rax\n\tjmpq *(8*" #n ")(%rax)"); }
#else
#define PASS(n) static __attribute__((naked)) void d1_##n(void) { \
    __asm__("movl 4(%esp), %eax\n\tmovl 4(%eax), %eax\n\tmovl %eax, 4(%esp)\n\tmovl (%eax), %eax\n\tjmpl *(4*" #n ")(%eax)"); }
#endif
#define ALL(X) X(3) X(4) X(5) X(6) X(7) X(8) X(9) X(10) X(11) X(12) X(13) X(14) X(15) X(16) X(17) X(18) X(19) X(20) X(21) X(22) \
    X(23) X(24) X(25) X(26) X(27) X(28) X(29) X(30) X(31) X(32) X(33) X(34) X(35) X(36) X(37) X(38) X(39) X(40) X(41) X(42)
ALL(PASS)

/* What 11.1 added */
static void WINAPI d1_context1(device1 *d, void **out) { if (out) *out = NULL; }
static HRESULT WINAPI d1_deferred1(device1 *d, UINT flags, void **out) { if (out) *out = NULL; return E_NOTIMPL; }
static HRESULT WINAPI d1_state1(device1 *d, const void *desc, void **out) { if (out) *out = NULL; return E_NOTIMPL; }
static HRESULT WINAPI d1_ctxstate(device1 *d, UINT flags, const D3D_FEATURE_LEVEL *l, UINT n, UINT sdk, REFIID iid, D3D_FEATURE_LEVEL *got, void **out)
{
    if (out) *out = NULL;
    return E_NOTIMPL;
}
static HRESULT WINAPI d1_shared1(device1 *d, HANDLE h, REFIID iid, void **out) { if (out) *out = NULL; return E_NOTIMPL; }
static HRESULT WINAPI d1_sharedname(device1 *d, LPCWSTR name, DWORD access, REFIID iid, void **out) { if (out) *out = NULL; return E_NOTIMPL; }

#define ENTRY(n) (void *)d1_##n,
static void *const g_table[50] = {
    (void *)d1_query, (void *)d1_addref, (void *)d1_release, ALL(ENTRY)
    (void *)d1_context1, (void *)d1_deferred1, (void *)d1_state1 /* blend */, (void *)d1_state1 /* rasterizer */,
    (void *)d1_ctxstate, (void *)d1_shared1, (void *)d1_sharedname
};

/* The device classes met (hardware, WARP, with the debug layer): their tables, each with its own QueryInterface */
static struct { void *const *vt; query_fn query; } g_seen[4];
static LONG volatile g_nseen;
static SRWLOCK g_lock = SRWLOCK_INIT;

static BOOL from_unity(void *ret)
{
    HMODULE m = NULL, u = GetModuleHandleW(L"UnityPlayer.dll");
    return u && GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)ret, &m) && m == u;
}

static HRESULT WINAPI device_query(ID3D11Device *dev, REFIID iid, void **out)
{
    void *ret = __builtin_return_address(0);
    query_fn query = NULL;
    device1 *d;
    LONG i;
    HRESULT hr;
    for (i = 0; i < g_nseen && !query; i++) if (g_seen[i].vt == *(void *const **)dev) query = g_seen[i].query;
    if (!query) return E_NOINTERFACE;                /* (cannot be: this function is in no other table) */
    hr = query(dev, iid, out);
    if (hr != E_NOINTERFACE || !out || !IsEqualGUID(iid, &iid_device1) || !from_unity(ret)) return hr;
    if (!(d = HeapAlloc(GetProcessHeap(), 0, sizeof(*d)))) return hr;
    d->vt = g_table;
    d->real = dev;
    d->refs = 1;
    dev->lpVtbl->AddRef(dev);
    *out = d;
    VX_TRACE("Unity: ID3D11Device1 over Direct3D 11.0");
    return S_OK;
}

void device1_ready(ID3D11Device *dev)
{
    void *const *vt = *(void *const **)dev;
    IUnknown *own = NULL;
    LONG i;
    if (!GetModuleHandleW(L"UnityPlayer.dll")) return;
    if (SUCCEEDED(dev->lpVtbl->QueryInterface(dev, &iid_device1, (void **)&own)) && own) { own->lpVtbl->Release(own); return; }
    AcquireSRWLockExclusive(&g_lock);
    for (i = 0; i < g_nseen && g_seen[i].vt != vt; i++) ;
    if (i == g_nseen && i < (LONG)(sizeof(g_seen) / sizeof(g_seen[0])) && vt[0] != (void *)device_query) {
        g_seen[i].vt = vt;
        g_seen[i].query = (query_fn)vt[0];
        InterlockedIncrement(&g_nseen);              /* (known before the first call can come) */
        if (!vx_table_entry(&vt[0], (void *)device_query)) InterlockedDecrement(&g_nseen);
    }
    ReleaseSRWLockExclusive(&g_lock);
}
