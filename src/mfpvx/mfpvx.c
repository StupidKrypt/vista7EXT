/* mfpvx.dll - mfplat.dll companion for Windows Vista, 7, 8 and 8.1.
 *
 * Bridges newer Media Foundation Platform APIs onto older Windows:
 *   - All OSes (600, 601, 602):
 *       * MFStartup: forwards to System32 mfplat!MFStartup; on
 *         MF_E_BAD_STARTUP_VERSION (0xC00D36E3), retries with Win7's
 *         0x00020070 and Vista's 0x00010070 MF_VERSION.
 *       * MFTEnum2 (Win10+): forwards to MFTEnumEx (native on Win7/8,
 *         Vista fallback below).
 *   - Vista only (VX_OS < 601):
 *       * MFTEnumEx: wraps Vista's MFTEnum + MFTGetInfo + MFCreateAttributes
 *         and returns real IMFActivate COM objects (CoTaskMemAlloc array).
 *       * MFAllocateWorkQueueEx: forwards to MFAllocateWorkQueue.
 *   - Vista and Win7 (VX_OS < 602):
 *       * MFCreateDXGIDeviceManager / MFLockDXGIDeviceManager /
 *         MFUnlockDXGIDeviceManager: real IMFDXGIDeviceManager COM object
 *         holding an IUnknown * device, reset token, handle table with
 *         generation tracking, and CRITICAL_SECTION device lock.
 *       * MFCreateDXGISurfaceBuffer: clean E_NOTIMPL with *ppBuffer = NULL.
 *       * MFCreateMFByteStreamOnStreamEx: QIs IStream and forwards to
 *         MFCreateMFByteStreamOnStream (Win7's; on Vista stream.c).
 *       * MFAllocateSerialWorkQueue, MFPutWorkItem2, MFPutWorkItemEx2:
 *         work-queue shims over MFAllocateWorkQueue / MFPutWorkItem[Ex].
 *       * mf8.c: shared work queues, MMCSS, IStream over a byte stream,
 *         tracked samples; buffer2d.c: two-dimensional buffers, formats.
 *       * MFPutWaitingWorkItem, MFCancelWorkItem: items that wait for an event.
 *
 * Native exports already present on Vista/7/8 (forwarded by gen.py):
 *   - MFCreateAlignedMemoryBuffer (present on Vista, Win7, Win8)
 *   - MFAddPeriodicCallback       (present on Vista, Win7, Win8)
 */
#include "../common/vx.h"
#include <objbase.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mferror.h>

#ifndef MF_E_BAD_STARTUP_VERSION
#define MF_E_BAD_STARTUP_VERSION ((HRESULT)0xC00D36E3L)
#endif
#ifndef MF_E_DXGI_DEVICE_NOT_INITIALIZED
#define MF_E_DXGI_DEVICE_NOT_INITIALIZED ((HRESULT)0x80041000L)
#endif
#ifndef MF_E_DXGI_NEW_VIDEO_DEVICE
#define MF_E_DXGI_NEW_VIDEO_DEVICE ((HRESULT)0x80041001L)
#endif
#ifndef MF_E_DXGI_VIDEO_DEVICE_LOCKED
#define MF_E_DXGI_VIDEO_DEVICE_LOCKED ((HRESULT)0x80041002L)
#endif

#define MFP_VERSION_VISTA 0x00010070u
#define MFP_VERSION_WIN7  0x00020070u

/* Local GUID definitions (no -luuid dependency). */
static const GUID g_iid_unk =
    { 0x00000000, 0x0000, 0x0000, { 0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };

#if VX_OS < 602
static const GUID g_iid_istream =
    { 0x0000000c, 0x0000, 0x0000, { 0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
static const GUID g_iid_dxgi_devmgr =
    { 0xeb533d5d, 0x2db6, 0x40f8, { 0x97, 0xa9, 0x49, 0x46, 0x92, 0x01, 0x4f, 0x07 } };
#endif

#if VX_OS < 601
static const GUID g_iid_mfattrs =
    { 0x2cd2d921, 0xc447, 0x44a7, { 0xa1, 0x3c, 0x4a, 0xda, 0xbf, 0xc2, 0x47, 0xe3 } };
static const GUID g_iid_mfactivate =
    { 0x7fee9e9a, 0x4a89, 0x47a6, { 0x89, 0x9c, 0xb6, 0xa5, 0x3a, 0x70, 0xfb, 0x67 } };
static const GUID g_iid_mfshutdown =
    { 0x97ec2ea4, 0x0e42, 0x4937, { 0x97, 0xac, 0x9d, 0x6d, 0x32, 0x88, 0x24, 0xe1 } };

static const GUID g_attr_mft_category =
    { 0xceabba49, 0x506d, 0x4757, { 0xa6, 0xff, 0x66, 0xc1, 0x84, 0x98, 0x7e, 0x4e } };
static const GUID g_attr_mft_flags =
    { 0x9359bb7e, 0x6275, 0x46c4, { 0xa0, 0x25, 0x1c, 0x01, 0xe4, 0x5f, 0x1a, 0x86 } };
static const GUID g_attr_mft_friendly_name =
    { 0x314ffbae, 0x5b41, 0x4c95, { 0x9c, 0x19, 0x4e, 0x7d, 0x58, 0x6f, 0xac, 0xe3 } };
static const GUID g_attr_mft_input_types =
    { 0x4276c9b1, 0x759d, 0x4bf3, { 0x9c, 0xd0, 0x0d, 0x72, 0x3d, 0x13, 0x8f, 0x96 } };
static const GUID g_attr_mft_output_types =
    { 0x8eae8cf3, 0xa44f, 0x4306, { 0xba, 0x5c, 0xbf, 0x5d, 0xda, 0x24, 0x28, 0x18 } };
static const GUID g_attr_mft_clsid =
    { 0x6821c42b, 0x65a4, 0x4e82, { 0x99, 0xbc, 0x9a, 0x88, 0x20, 0x5e, 0xcd, 0x0c } };
#endif

static inline BOOL guid_eq(const GUID *a, const GUID *b)
{
    const UINT32 *p = (const UINT32 *)a;
    const UINT32 *q = (const UINT32 *)b;
    return p[0] == q[0] && p[1] == q[1] && p[2] == q[2] && p[3] == q[3];
}

static inline void *mfp_zalloc(SIZE_T n)
{
    return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n ? n : 1);
}

static inline void mfp_free(void *p)
{
    if (p) HeapFree(GetProcessHeap(), 0, p);
}

/* ---- Dynamic System32 mfplat.dll loader ---------------------------------- */

static HMODULE g_mfplat_mod;
static INIT_ONCE g_mfplat_once = INIT_ONCE_STATIC_INIT;

static BOOL CALLBACK load_mfplat_once(PINIT_ONCE once, PVOID param, PVOID *ctx)
{
    WCHAR path[MAX_PATH];
    UINT n = GetSystemDirectoryW(path, MAX_PATH);
    if (!n || n >= MAX_PATH - 12) return TRUE;
    if (path[n - 1] != L'\\') vx_wcscatn(path, L"\\", MAX_PATH);
    vx_wcscatn(path, L"mfplat.dll", MAX_PATH);
    g_mfplat_mod = LoadLibraryW(path);
    return TRUE;
}

static FARPROC mfplat_proc(const char *name)
{
    InitOnceExecuteOnce(&g_mfplat_once, load_mfplat_once, NULL, NULL);
    return g_mfplat_mod ? GetProcAddress(g_mfplat_mod, name) : NULL;
}

/* ---- 1. MFStartup (all OSes) --------------------------------------------- */

VX_EXPORT HRESULT WINAPI vx_MFStartup(ULONG Version, DWORD dwFlags)
{
    typedef HRESULT (WINAPI *fn_t)(ULONG, DWORD);
    static fn_t volatile p_startup;
    fn_t fn = p_startup;
    HRESULT hr;

    if (!fn) {
        fn = (fn_t)(void *)mfplat_proc("MFStartup");
        if (fn) p_startup = fn;
    }
    if (!fn) return E_NOTIMPL;

    hr = fn(Version, dwFlags);
    if (hr == MF_E_BAD_STARTUP_VERSION) {
        VX_TRACE("MFStartup: retrying with lower MF_VERSION");
        if (Version > MFP_VERSION_WIN7)
            hr = fn(MFP_VERSION_WIN7, dwFlags);
        if (hr == MF_E_BAD_STARTUP_VERSION && Version != MFP_VERSION_VISTA)
            hr = fn(MFP_VERSION_VISTA, dwFlags);
    }
    return hr;
}

/* ---- 2. MFTEnumEx (Vista only: Win7+ exports it natively) ---------------- */

#if VX_OS < 601

typedef struct {
    const IMFActivateVtbl *vtbl;
    LONG refs;
    CRITICAL_SECTION cs;
    CLSID clsid;
    IMFAttributes *attrs;
    IUnknown *obj;
} mft_activate;

static HRESULT STDMETHODCALLTYPE mfa_qi(IMFActivate *This, REFIID riid, void **ppv)
{
    mft_activate *a = (mft_activate *)This;
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    if (!riid) return E_INVALIDARG;
    if (guid_eq(riid, &g_iid_unk) || guid_eq(riid, &g_iid_mfattrs) || guid_eq(riid, &g_iid_mfactivate)) {
        InterlockedIncrement(&a->refs);
        *ppv = a;
        return S_OK;
    }
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE mfa_addref(IMFActivate *This)
{
    mft_activate *a = (mft_activate *)This;
    return (ULONG)InterlockedIncrement(&a->refs);
}

static ULONG STDMETHODCALLTYPE mfa_release(IMFActivate *This)
{
    mft_activate *a = (mft_activate *)This;
    LONG n = InterlockedDecrement(&a->refs);
    if (!n) {
        if (a->obj) a->obj->lpVtbl->Release(a->obj);
        if (a->attrs) a->attrs->lpVtbl->Release(a->attrs);
        DeleteCriticalSection(&a->cs);
        mfp_free(a);
    }
    return (ULONG)n;
}

/* IMFAttributes forwarding (slots 3..32) */
static HRESULT STDMETHODCALLTYPE mfa_get_item(IMFActivate *This, REFGUID k, PROPVARIANT *v)
    { IMFAttributes *s = ((mft_activate *)This)->attrs; return s->lpVtbl->GetItem(s, k, v); }
static HRESULT STDMETHODCALLTYPE mfa_get_item_type(IMFActivate *This, REFGUID k, MF_ATTRIBUTE_TYPE *t)
    { IMFAttributes *s = ((mft_activate *)This)->attrs; return s->lpVtbl->GetItemType(s, k, t); }
static HRESULT STDMETHODCALLTYPE mfa_compare_item(IMFActivate *This, REFGUID k, REFPROPVARIANT v, BOOL *r)
    { IMFAttributes *s = ((mft_activate *)This)->attrs; return s->lpVtbl->CompareItem(s, k, v, r); }
static HRESULT STDMETHODCALLTYPE mfa_compare(IMFActivate *This, IMFAttributes *t, MF_ATTRIBUTES_MATCH_TYPE m, BOOL *r)
    { IMFAttributes *s = ((mft_activate *)This)->attrs; return s->lpVtbl->Compare(s, t, m, r); }
static HRESULT STDMETHODCALLTYPE mfa_get_u32(IMFActivate *This, REFGUID k, UINT32 *v)
    { IMFAttributes *s = ((mft_activate *)This)->attrs; return s->lpVtbl->GetUINT32(s, k, v); }
static HRESULT STDMETHODCALLTYPE mfa_get_u64(IMFActivate *This, REFGUID k, UINT64 *v)
    { IMFAttributes *s = ((mft_activate *)This)->attrs; return s->lpVtbl->GetUINT64(s, k, v); }
static HRESULT STDMETHODCALLTYPE mfa_get_double(IMFActivate *This, REFGUID k, double *v)
    { IMFAttributes *s = ((mft_activate *)This)->attrs; return s->lpVtbl->GetDouble(s, k, v); }
static HRESULT STDMETHODCALLTYPE mfa_get_guid(IMFActivate *This, REFGUID k, GUID *v)
    { IMFAttributes *s = ((mft_activate *)This)->attrs; return s->lpVtbl->GetGUID(s, k, v); }
static HRESULT STDMETHODCALLTYPE mfa_get_str_len(IMFActivate *This, REFGUID k, UINT32 *n)
    { IMFAttributes *s = ((mft_activate *)This)->attrs; return s->lpVtbl->GetStringLength(s, k, n); }
static HRESULT STDMETHODCALLTYPE mfa_get_str(IMFActivate *This, REFGUID k, LPWSTR buf, UINT32 cap, UINT32 *n)
    { IMFAttributes *s = ((mft_activate *)This)->attrs; return s->lpVtbl->GetString(s, k, buf, cap, n); }
static HRESULT STDMETHODCALLTYPE mfa_get_alloc_str(IMFActivate *This, REFGUID k, LPWSTR *out, UINT32 *n)
    { IMFAttributes *s = ((mft_activate *)This)->attrs; return s->lpVtbl->GetAllocatedString(s, k, out, n); }
static HRESULT STDMETHODCALLTYPE mfa_get_blob_sz(IMFActivate *This, REFGUID k, UINT32 *n)
    { IMFAttributes *s = ((mft_activate *)This)->attrs; return s->lpVtbl->GetBlobSize(s, k, n); }
static HRESULT STDMETHODCALLTYPE mfa_get_blob(IMFActivate *This, REFGUID k, UINT8 *buf, UINT32 cap, UINT32 *n)
    { IMFAttributes *s = ((mft_activate *)This)->attrs; return s->lpVtbl->GetBlob(s, k, buf, cap, n); }
static HRESULT STDMETHODCALLTYPE mfa_get_alloc_blob(IMFActivate *This, REFGUID k, UINT8 **out, UINT32 *n)
    { IMFAttributes *s = ((mft_activate *)This)->attrs; return s->lpVtbl->GetAllocatedBlob(s, k, out, n); }
static HRESULT STDMETHODCALLTYPE mfa_get_unk(IMFActivate *This, REFGUID k, REFIID riid, LPVOID *ppv)
    { IMFAttributes *s = ((mft_activate *)This)->attrs; return s->lpVtbl->GetUnknown(s, k, riid, ppv); }
static HRESULT STDMETHODCALLTYPE mfa_set_item(IMFActivate *This, REFGUID k, REFPROPVARIANT v)
    { IMFAttributes *s = ((mft_activate *)This)->attrs; return s->lpVtbl->SetItem(s, k, v); }
static HRESULT STDMETHODCALLTYPE mfa_del_item(IMFActivate *This, REFGUID k)
    { IMFAttributes *s = ((mft_activate *)This)->attrs; return s->lpVtbl->DeleteItem(s, k); }
static HRESULT STDMETHODCALLTYPE mfa_del_all(IMFActivate *This)
    { IMFAttributes *s = ((mft_activate *)This)->attrs; return s->lpVtbl->DeleteAllItems(s); }
static HRESULT STDMETHODCALLTYPE mfa_set_u32(IMFActivate *This, REFGUID k, UINT32 v)
    { IMFAttributes *s = ((mft_activate *)This)->attrs; return s->lpVtbl->SetUINT32(s, k, v); }
static HRESULT STDMETHODCALLTYPE mfa_set_u64(IMFActivate *This, REFGUID k, UINT64 v)
    { IMFAttributes *s = ((mft_activate *)This)->attrs; return s->lpVtbl->SetUINT64(s, k, v); }
static HRESULT STDMETHODCALLTYPE mfa_set_double(IMFActivate *This, REFGUID k, double v)
    { IMFAttributes *s = ((mft_activate *)This)->attrs; return s->lpVtbl->SetDouble(s, k, v); }
static HRESULT STDMETHODCALLTYPE mfa_set_guid(IMFActivate *This, REFGUID k, REFGUID v)
    { IMFAttributes *s = ((mft_activate *)This)->attrs; return s->lpVtbl->SetGUID(s, k, v); }
static HRESULT STDMETHODCALLTYPE mfa_set_str(IMFActivate *This, REFGUID k, LPCWSTR v)
    { IMFAttributes *s = ((mft_activate *)This)->attrs; return s->lpVtbl->SetString(s, k, v); }
static HRESULT STDMETHODCALLTYPE mfa_set_blob(IMFActivate *This, REFGUID k, const UINT8 *buf, UINT32 n)
    { IMFAttributes *s = ((mft_activate *)This)->attrs; return s->lpVtbl->SetBlob(s, k, buf, n); }
static HRESULT STDMETHODCALLTYPE mfa_set_unk(IMFActivate *This, REFGUID k, IUnknown *u)
    { IMFAttributes *s = ((mft_activate *)This)->attrs; return s->lpVtbl->SetUnknown(s, k, u); }
static HRESULT STDMETHODCALLTYPE mfa_lock(IMFActivate *This)
    { IMFAttributes *s = ((mft_activate *)This)->attrs; return s->lpVtbl->LockStore(s); }
static HRESULT STDMETHODCALLTYPE mfa_unlock(IMFActivate *This)
    { IMFAttributes *s = ((mft_activate *)This)->attrs; return s->lpVtbl->UnlockStore(s); }
static HRESULT STDMETHODCALLTYPE mfa_get_count(IMFActivate *This, UINT32 *n)
    { IMFAttributes *s = ((mft_activate *)This)->attrs; return s->lpVtbl->GetCount(s, n); }
static HRESULT STDMETHODCALLTYPE mfa_get_by_idx(IMFActivate *This, UINT32 idx, GUID *k, PROPVARIANT *v)
    { IMFAttributes *s = ((mft_activate *)This)->attrs; return s->lpVtbl->GetItemByIndex(s, idx, k, v); }
static HRESULT STDMETHODCALLTYPE mfa_copy_all(IMFActivate *This, IMFAttributes *dst)
    { IMFAttributes *s = ((mft_activate *)This)->attrs; return s->lpVtbl->CopyAllItems(s, dst); }

/* IMFActivate methods (slots 33..35) */
static HRESULT STDMETHODCALLTYPE mfa_activate(IMFActivate *This, REFIID riid, void **ppv)
{
    mft_activate *a = (mft_activate *)This;
    IUnknown *cached = NULL;
    IUnknown *created = NULL;
    HRESULT hr;

    if (!ppv) return E_POINTER;
    *ppv = NULL;
    if (!riid) return E_INVALIDARG;

    EnterCriticalSection(&a->cs);
    if (a->obj) {
        cached = a->obj;
        cached->lpVtbl->AddRef(cached);
    }
    LeaveCriticalSection(&a->cs);

    if (cached) {
        hr = cached->lpVtbl->QueryInterface(cached, riid, ppv);
        cached->lpVtbl->Release(cached);
        return hr;
    }

    hr = CoCreateInstance(&a->clsid, NULL, CLSCTX_INPROC_SERVER, &g_iid_unk, (void **)&created);
    if (FAILED(hr) || !created) return hr;

    EnterCriticalSection(&a->cs);
    if (!a->obj) {
        a->obj = created;
        cached = created;
        cached->lpVtbl->AddRef(cached);
        created = NULL;
    } else {
        cached = a->obj;
        cached->lpVtbl->AddRef(cached);
    }
    LeaveCriticalSection(&a->cs);

    if (created) created->lpVtbl->Release(created);
    hr = cached->lpVtbl->QueryInterface(cached, riid, ppv);
    cached->lpVtbl->Release(cached);
    return hr;
}

static HRESULT STDMETHODCALLTYPE mfa_shutdown(IMFActivate *This)
{
    mft_activate *a = (mft_activate *)This;
    IUnknown *obj;
    IMFShutdown *sd = NULL;

    EnterCriticalSection(&a->cs);
    obj = a->obj;
    a->obj = NULL;
    LeaveCriticalSection(&a->cs);

    if (obj) {
        if (SUCCEEDED(obj->lpVtbl->QueryInterface(obj, &g_iid_mfshutdown, (void **)&sd)) && sd) {
            sd->lpVtbl->Shutdown(sd);
            sd->lpVtbl->Release(sd);
        }
        obj->lpVtbl->Release(obj);
    }
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE mfa_detach(IMFActivate *This)
{
    mft_activate *a = (mft_activate *)This;
    IUnknown *obj;

    EnterCriticalSection(&a->cs);
    obj = a->obj;
    a->obj = NULL;
    LeaveCriticalSection(&a->cs);

    if (obj) obj->lpVtbl->Release(obj);
    return S_OK;
}

static const IMFActivateVtbl g_mft_act_vtbl = {
    mfa_qi, mfa_addref, mfa_release,
    mfa_get_item, mfa_get_item_type, mfa_compare_item, mfa_compare,
    mfa_get_u32, mfa_get_u64, mfa_get_double, mfa_get_guid,
    mfa_get_str_len, mfa_get_str, mfa_get_alloc_str,
    mfa_get_blob_sz, mfa_get_blob, mfa_get_alloc_blob, mfa_get_unk,
    mfa_set_item, mfa_del_item, mfa_del_all,
    mfa_set_u32, mfa_set_u64, mfa_set_double, mfa_set_guid,
    mfa_set_str, mfa_set_blob, mfa_set_unk,
    mfa_lock, mfa_unlock, mfa_get_count, mfa_get_by_idx, mfa_copy_all,
    mfa_activate, mfa_shutdown, mfa_detach
};

static HRESULT make_mft_activate(const CLSID *clsid, const GUID *category, IMFActivate **out)
{
    typedef HRESULT (WINAPI *create_attr_t)(IMFAttributes **, UINT32);
    typedef HRESULT (WINAPI *mft_getinfo_t)(CLSID, WCHAR **, MFT_REGISTER_TYPE_INFO **, UINT32 *,
                                            MFT_REGISTER_TYPE_INFO **, UINT32 *, IMFAttributes **);
    create_attr_t p_create_attr = (create_attr_t)(void *)mfplat_proc("MFCreateAttributes");
    mft_getinfo_t p_getinfo = (mft_getinfo_t)(void *)mfplat_proc("MFTGetInfo");
    mft_activate *a;
    HRESULT hr;

    *out = NULL;
    if (!p_create_attr) return E_NOTIMPL;

    a = (mft_activate *)mfp_zalloc(sizeof(*a));
    if (!a) return E_OUTOFMEMORY;
    hr = p_create_attr(&a->attrs, 8);
    if (FAILED(hr) || !a->attrs) {
        mfp_free(a);
        return FAILED(hr) ? hr : E_OUTOFMEMORY;
    }

    a->vtbl = &g_mft_act_vtbl;
    a->refs = 1;
    vx_memcpy(&a->clsid, clsid, sizeof(CLSID));
    InitializeCriticalSection(&a->cs);

    if (p_getinfo) {
        WCHAR *name = NULL;
        MFT_REGISTER_TYPE_INFO *in_types = NULL, *out_types = NULL;
        UINT32 n_in = 0, n_out = 0;
        IMFAttributes *info_attrs = NULL;
        if (SUCCEEDED(p_getinfo(*clsid, &name, &in_types, &n_in, &out_types, &n_out, &info_attrs))) {
            if (info_attrs) {
                info_attrs->lpVtbl->CopyAllItems(info_attrs, a->attrs);
                info_attrs->lpVtbl->Release(info_attrs);
            }
            if (name) {
                a->attrs->lpVtbl->SetString(a->attrs, &g_attr_mft_friendly_name, name);
                CoTaskMemFree(name);
            }
            if (in_types) {
                if (n_in)
                    a->attrs->lpVtbl->SetBlob(a->attrs, &g_attr_mft_input_types,
                                              (const UINT8 *)in_types, n_in * (UINT32)sizeof(MFT_REGISTER_TYPE_INFO));
                CoTaskMemFree(in_types);
            }
            if (out_types) {
                if (n_out)
                    a->attrs->lpVtbl->SetBlob(a->attrs, &g_attr_mft_output_types,
                                              (const UINT8 *)out_types, n_out * (UINT32)sizeof(MFT_REGISTER_TYPE_INFO));
                CoTaskMemFree(out_types);
            }
        }
    }

    a->attrs->lpVtbl->SetGUID(a->attrs, &g_attr_mft_clsid, clsid);
    a->attrs->lpVtbl->SetGUID(a->attrs, &g_attr_mft_category, category);
    a->attrs->lpVtbl->SetUINT32(a->attrs, &g_attr_mft_flags, MFT_ENUM_FLAG_SYNCMFT);

    *out = (IMFActivate *)a;
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_MFTEnumEx(
    GUID guidCategory,
    UINT32 Flags,
    const MFT_REGISTER_TYPE_INFO *pInputType,
    const MFT_REGISTER_TYPE_INFO *pOutputType,
    IMFActivate ***pppMFTActivate,
    UINT32 *pcMFTActivate)
{
    typedef HRESULT (WINAPI *mft_enum_t)(GUID, UINT32, MFT_REGISTER_TYPE_INFO *,
                                         MFT_REGISTER_TYPE_INFO *, IMFAttributes *,
                                         CLSID **, UINT32 *);
    mft_enum_t p_enum;
    MFT_REGISTER_TYPE_INFO in_copy, out_copy;
    MFT_REGISTER_TYPE_INFO *p_in = NULL, *p_out = NULL;
    CLSID *clsids = NULL;
    UINT32 count = 0, i, out_count = 0;
    IMFActivate **arr;
    HRESULT hr;

    VX_TRACE("MFTEnumEx");
    if (!pppMFTActivate || !pcMFTActivate) return E_POINTER;
    *pppMFTActivate = NULL;
    *pcMFTActivate = 0;

    /* Vista only registers synchronous software MFTs. If the caller explicitly
     * requested only non-sync types (e.g. hardware/async), report 0 matches. */
    if ((Flags & MFT_ENUM_FLAG_ALL) != 0 && !(Flags & MFT_ENUM_FLAG_SYNCMFT))
        return S_OK;

    p_enum = (mft_enum_t)(void *)mfplat_proc("MFTEnum");
    if (!p_enum) return E_NOTIMPL;

    if (pInputType) {
        vx_memcpy(&in_copy, pInputType, sizeof(in_copy));
        p_in = &in_copy;
    }
    if (pOutputType) {
        vx_memcpy(&out_copy, pOutputType, sizeof(out_copy));
        p_out = &out_copy;
    }

    hr = p_enum(guidCategory, 0, p_in, p_out, NULL, &clsids, &count);
    if (FAILED(hr)) {
        if (clsids) CoTaskMemFree(clsids);
        return hr;
    }
    if (!count || !clsids) {
        if (clsids) CoTaskMemFree(clsids);
        return S_OK;
    }

    arr = (IMFActivate **)CoTaskMemAlloc(count * sizeof(IMFActivate *));
    if (!arr) {
        CoTaskMemFree(clsids);
        return E_OUTOFMEMORY;
    }

    for (i = 0; i < count; i++) {
        IMFActivate *act = NULL;
        hr = make_mft_activate(&clsids[i], &guidCategory, &act);
        if (SUCCEEDED(hr) && act) {
            arr[out_count++] = act;
        }
    }
    CoTaskMemFree(clsids);

    if (!out_count) {
        CoTaskMemFree(arr);
        return S_OK;
    }

    *pppMFTActivate = arr;
    *pcMFTActivate = out_count;
    return S_OK;
}

#endif /* VX_OS < 601 */

#if VX_OS < 602
/* Windows 8 added MF_MULTITHREADED_WORKQUEUE; 7 (and Vista with its update) refuses it. A standard
 * queue runs the same items, one after the other. */
VX_EXPORT HRESULT WINAPI vx_MFAllocateWorkQueueEx(MFASYNC_WORKQUEUE_TYPE WorkQueueType, DWORD *pdwWorkQueue)
{
    HRESULT (WINAPI *own)(MFASYNC_WORKQUEUE_TYPE, DWORD *) = (void *)vx_native(L"mfplat.dll", "MFAllocateWorkQueueEx");
    HRESULT (WINAPI *old)(DWORD *) = (void *)vx_native(L"mfplat.dll", "MFAllocateWorkQueue");
    HRESULT hr;
    VX_TRACE("MFAllocateWorkQueueEx");
    if (!pdwWorkQueue) return E_POINTER;
    if (own) {
        hr = own(WorkQueueType, pdwWorkQueue);
        return hr == E_INVALIDARG && WorkQueueType == MF_MULTITHREADED_WORKQUEUE ? own(MF_STANDARD_WORKQUEUE, pdwWorkQueue) : hr;
    }
    *pdwWorkQueue = 0;
    return old ? old(pdwWorkQueue) : E_NOTIMPL;
}
#endif

/* ---- MFTEnum2 (Win10+: absent on Vista, Win7, and Win8) ------------------ */

VX_EXPORT HRESULT WINAPI vx_MFTEnum2(
    GUID guidCategory,
    UINT32 Flags,
    const MFT_REGISTER_TYPE_INFO *pInputType,
    const MFT_REGISTER_TYPE_INFO *pOutputType,
    IMFAttributes *pAttributes,
    IMFActivate ***pppMFTActivate,
    UINT32 *pcMFTActivate)
{
    /* Mask Win10-only flags (UNTRUSTED_STOREMFT, SORTANDFILTER_APPROVED_ONLY=0xC0, etc.)
     * that Win7/8 MFTEnumEx rejects with E_INVALIDARG. Valid Win7 bits are 0x0000007F. */
    UINT32 safe_flags = Flags & 0x0000007Fu;
    VX_TRACE("MFTEnum2");
    (void)pAttributes;
#if VX_OS < 601
    return vx_MFTEnumEx(guidCategory, safe_flags, pInputType, pOutputType, pppMFTActivate, pcMFTActivate);
#else
    typedef HRESULT (WINAPI *fn_t)(GUID, UINT32, const MFT_REGISTER_TYPE_INFO *,
                                   const MFT_REGISTER_TYPE_INFO *, IMFActivate ***, UINT32 *);
    fn_t fn = (fn_t)(void *)mfplat_proc("MFTEnumEx");
    if (!fn) {
        if (pppMFTActivate) *pppMFTActivate = NULL;
        if (pcMFTActivate) *pcMFTActivate = 0;
        return E_NOTIMPL;
    }
    return fn(guidCategory, safe_flags, pInputType, pOutputType, pppMFTActivate, pcMFTActivate);
#endif
}

/* ---- 3..6. Win8+ APIs (Vista and Win7: VX_OS < 602) ---------------------- */

#if VX_OS < 602

/* ---- 3. IMFDXGIDeviceManager --------------------------------------------- */

#define DXGI_MGR_MAX_HANDLES 64

typedef struct {
    const IMFDXGIDeviceManagerVtbl *vtbl;
    LONG refs;
    CRITICAL_SECTION state_cs;
    CRITICAL_SECTION dev_cs;
    IUnknown *device;
    UINT reset_token;
    ULONG_PTR generation;
    ULONG_PTR next_handle;
    ULONG_PTR handle_ids[DXGI_MGR_MAX_HANDLES];
    ULONG_PTR handle_gen[DXGI_MGR_MAX_HANDLES];
    volatile DWORD lock_owner_tid;
    volatile LONG lock_count;
} dxgi_devmgr;

static int dxgi_find_handle(const dxgi_devmgr *m, HANDLE h)
{
    ULONG_PTR v = (ULONG_PTR)h;
    int i;
    if (!v) return -1;
    for (i = 0; i < DXGI_MGR_MAX_HANDLES; i++) {
        if (m->handle_ids[i] == v) return i;
    }
    return -1;
}

static HRESULT STDMETHODCALLTYPE dm_qi(IMFDXGIDeviceManager *This, REFIID riid, void **ppv)
{
    dxgi_devmgr *m = (dxgi_devmgr *)This;
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    if (!riid) return E_INVALIDARG;
    if (guid_eq(riid, &g_iid_unk) || guid_eq(riid, &g_iid_dxgi_devmgr)) {
        InterlockedIncrement(&m->refs);
        *ppv = m;
        return S_OK;
    }
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE dm_addref(IMFDXGIDeviceManager *This)
{
    dxgi_devmgr *m = (dxgi_devmgr *)This;
    return (ULONG)InterlockedIncrement(&m->refs);
}

static ULONG STDMETHODCALLTYPE dm_release(IMFDXGIDeviceManager *This)
{
    dxgi_devmgr *m = (dxgi_devmgr *)This;
    LONG n = InterlockedDecrement(&m->refs);
    if (!n) {
        if (m->device) m->device->lpVtbl->Release(m->device);
        DeleteCriticalSection(&m->dev_cs);
        DeleteCriticalSection(&m->state_cs);
        mfp_free(m);
    }
    return (ULONG)n;
}

static HRESULT STDMETHODCALLTYPE dm_close_handle(IMFDXGIDeviceManager *This, HANDLE hDevice)
{
    dxgi_devmgr *m = (dxgi_devmgr *)This;
    int idx;

    if (!hDevice) return E_HANDLE;
    EnterCriticalSection(&m->state_cs);
    idx = dxgi_find_handle(m, hDevice);
    if (idx < 0) {
        LeaveCriticalSection(&m->state_cs);
        return E_HANDLE;
    }
    m->handle_ids[idx] = 0;
    m->handle_gen[idx] = 0;
    LeaveCriticalSection(&m->state_cs);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE dm_get_video_service(IMFDXGIDeviceManager *This, HANDLE hDevice, REFIID riid, void **ppService)
{
    dxgi_devmgr *m = (dxgi_devmgr *)This;
    IUnknown *dev = NULL;
    int idx;
    HRESULT hr;

    if (!ppService) return E_POINTER;
    *ppService = NULL;
    if (!hDevice) return E_HANDLE;
    if (!riid) return E_INVALIDARG;

    EnterCriticalSection(&m->state_cs);
    idx = dxgi_find_handle(m, hDevice);
    if (idx < 0) {
        LeaveCriticalSection(&m->state_cs);
        return E_HANDLE;
    }
    if (!m->device) {
        LeaveCriticalSection(&m->state_cs);
        return MF_E_DXGI_DEVICE_NOT_INITIALIZED;
    }
    if (m->handle_gen[idx] != m->generation) {
        LeaveCriticalSection(&m->state_cs);
        return MF_E_DXGI_NEW_VIDEO_DEVICE;
    }
    dev = m->device;
    dev->lpVtbl->AddRef(dev);
    LeaveCriticalSection(&m->state_cs);

    hr = dev->lpVtbl->QueryInterface(dev, riid, ppService);
    dev->lpVtbl->Release(dev);
    return hr;
}

static HRESULT STDMETHODCALLTYPE dm_lock_device(IMFDXGIDeviceManager *This, HANDLE hDevice, REFIID riid, void **ppv, BOOL fBlock)
{
    dxgi_devmgr *m = (dxgi_devmgr *)This;
    IUnknown *dev = NULL;
    int idx;
    HRESULT hr;

    if (!ppv) return E_POINTER;
    *ppv = NULL;
    if (!hDevice) return E_HANDLE;
    if (!riid) return E_INVALIDARG;

    /* Pre-check before acquiring the device lock. */
    EnterCriticalSection(&m->state_cs);
    idx = dxgi_find_handle(m, hDevice);
    if (idx < 0) {
        LeaveCriticalSection(&m->state_cs);
        return E_HANDLE;
    }
    if (!m->device) {
        LeaveCriticalSection(&m->state_cs);
        return MF_E_DXGI_DEVICE_NOT_INITIALIZED;
    }
    if (m->handle_gen[idx] != m->generation) {
        LeaveCriticalSection(&m->state_cs);
        return MF_E_DXGI_NEW_VIDEO_DEVICE;
    }
    LeaveCriticalSection(&m->state_cs);

    if (fBlock) {
        EnterCriticalSection(&m->dev_cs);
    } else if (!TryEnterCriticalSection(&m->dev_cs)) {
        return MF_E_DXGI_VIDEO_DEVICE_LOCKED;
    }

    /* Re-validate under dev_cs + state_cs in case ResetDevice/Close raced. */
    EnterCriticalSection(&m->state_cs);
    idx = dxgi_find_handle(m, hDevice);
    if (idx < 0) {
        LeaveCriticalSection(&m->state_cs);
        LeaveCriticalSection(&m->dev_cs);
        return E_HANDLE;
    }
    if (!m->device) {
        LeaveCriticalSection(&m->state_cs);
        LeaveCriticalSection(&m->dev_cs);
        return MF_E_DXGI_DEVICE_NOT_INITIALIZED;
    }
    if (m->handle_gen[idx] != m->generation) {
        LeaveCriticalSection(&m->state_cs);
        LeaveCriticalSection(&m->dev_cs);
        return MF_E_DXGI_NEW_VIDEO_DEVICE;
    }
    dev = m->device;
    dev->lpVtbl->AddRef(dev);
    LeaveCriticalSection(&m->state_cs);

    hr = dev->lpVtbl->QueryInterface(dev, riid, ppv);
    dev->lpVtbl->Release(dev);
    if (FAILED(hr)) {
        LeaveCriticalSection(&m->dev_cs);
        return hr;
    }

    m->lock_owner_tid = GetCurrentThreadId();
    m->lock_count++;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE dm_open_handle(IMFDXGIDeviceManager *This, HANDLE *phDevice)
{
    dxgi_devmgr *m = (dxgi_devmgr *)This;
    int i;

    if (!phDevice) return E_POINTER;
    *phDevice = NULL;

    EnterCriticalSection(&m->state_cs);
    if (!m->device) {
        LeaveCriticalSection(&m->state_cs);
        return MF_E_DXGI_DEVICE_NOT_INITIALIZED;
    }
    for (i = 0; i < DXGI_MGR_MAX_HANDLES; i++) {
        if (!m->handle_ids[i]) {
            ULONG_PTR h = (m->next_handle++ << 4) | 1u;
            if (!h || h == (ULONG_PTR)INVALID_HANDLE_VALUE)
                h = (m->next_handle++ << 4) | 1u;
            m->handle_ids[i] = h;
            m->handle_gen[i] = m->generation;
            *phDevice = (HANDLE)h;
            LeaveCriticalSection(&m->state_cs);
            return S_OK;
        }
    }
    LeaveCriticalSection(&m->state_cs);
    return E_OUTOFMEMORY;
}

static HRESULT STDMETHODCALLTYPE dm_reset_device(IMFDXGIDeviceManager *This, IUnknown *pUnkDevice, UINT resetToken)
{
    dxgi_devmgr *m = (dxgi_devmgr *)This;
    IUnknown *old;

    if (!pUnkDevice || resetToken != m->reset_token) return E_INVALIDARG;

    EnterCriticalSection(&m->dev_cs);
    EnterCriticalSection(&m->state_cs);
    old = m->device;
    pUnkDevice->lpVtbl->AddRef(pUnkDevice);
    m->device = pUnkDevice;
    m->generation++;
    LeaveCriticalSection(&m->state_cs);
    LeaveCriticalSection(&m->dev_cs);

    if (old) old->lpVtbl->Release(old);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE dm_test_device(IMFDXGIDeviceManager *This, HANDLE hDevice)
{
    dxgi_devmgr *m = (dxgi_devmgr *)This;
    int idx;
    HRESULT hr = S_OK;

    if (!hDevice) return E_HANDLE;
    EnterCriticalSection(&m->state_cs);
    idx = dxgi_find_handle(m, hDevice);
    if (idx < 0) hr = E_HANDLE;
    else if (!m->device) hr = MF_E_DXGI_DEVICE_NOT_INITIALIZED;
    else if (m->handle_gen[idx] != m->generation) hr = MF_E_DXGI_NEW_VIDEO_DEVICE;
    LeaveCriticalSection(&m->state_cs);
    return hr;
}

static HRESULT STDMETHODCALLTYPE dm_unlock_device(IMFDXGIDeviceManager *This, HANDLE hDevice, BOOL fSaveState)
{
    dxgi_devmgr *m = (dxgi_devmgr *)This;
    int idx;
    (void)fSaveState;

    if (!hDevice) return E_HANDLE;
    if (m->lock_count <= 0 || m->lock_owner_tid != GetCurrentThreadId())
        return E_INVALIDARG;

    EnterCriticalSection(&m->state_cs);
    idx = dxgi_find_handle(m, hDevice);
    LeaveCriticalSection(&m->state_cs);
    if (idx < 0) return E_HANDLE;

    m->lock_count--;
    if (m->lock_count == 0) m->lock_owner_tid = 0;
    LeaveCriticalSection(&m->dev_cs);
    return S_OK;
}

static const IMFDXGIDeviceManagerVtbl g_dxgi_mgr_vtbl = {
    dm_qi,
    dm_addref,
    dm_release,
    dm_close_handle,
    dm_get_video_service,
    dm_lock_device,
    dm_open_handle,
    dm_reset_device,
    dm_test_device,
    dm_unlock_device
};

static volatile LONG g_dxgi_reset_seq = 1;

VX_EXPORT HRESULT WINAPI vx_MFCreateDXGIDeviceManager(UINT *resetToken, IMFDXGIDeviceManager **ppDeviceManager)
{
    dxgi_devmgr *m;
    UINT tok;

    VX_TRACE("MFCreateDXGIDeviceManager");
    if (!resetToken || !ppDeviceManager) return E_POINTER;
    *ppDeviceManager = NULL;

    m = (dxgi_devmgr *)mfp_zalloc(sizeof(*m));
    if (!m) return E_OUTOFMEMORY;

    tok = (UINT)InterlockedIncrement(&g_dxgi_reset_seq);
    if (!tok) tok = (UINT)InterlockedIncrement(&g_dxgi_reset_seq);

    m->vtbl = &g_dxgi_mgr_vtbl;
    m->refs = 1;
    m->reset_token = tok;
    m->next_handle = 1;
    InitializeCriticalSection(&m->state_cs);
    InitializeCriticalSection(&m->dev_cs);

    *resetToken = tok;
    *ppDeviceManager = (IMFDXGIDeviceManager *)m;
    return S_OK;
}

static INIT_ONCE g_shared_dm_once = INIT_ONCE_STATIC_INIT;
static CRITICAL_SECTION g_shared_dm_cs;
static IMFDXGIDeviceManager *g_shared_dm;
static UINT g_shared_dm_token;
static LONG g_shared_dm_locks;

static BOOL CALLBACK init_shared_dm_cs(PINIT_ONCE once, PVOID param, PVOID *ctx)
{
    InitializeCriticalSection(&g_shared_dm_cs);
    return TRUE;
}

VX_EXPORT HRESULT WINAPI vx_MFLockDXGIDeviceManager(UINT *pResetToken, IMFDXGIDeviceManager **ppManager)
{
    HRESULT hr = S_OK;

    VX_TRACE("MFLockDXGIDeviceManager");
    if (!ppManager) return E_POINTER;
    *ppManager = NULL;

    InitOnceExecuteOnce(&g_shared_dm_once, init_shared_dm_cs, NULL, NULL);
    EnterCriticalSection(&g_shared_dm_cs);
    if (!g_shared_dm) {
        hr = vx_MFCreateDXGIDeviceManager(&g_shared_dm_token, &g_shared_dm);
    }
    if (SUCCEEDED(hr) && g_shared_dm) {
        g_shared_dm_locks++;
        g_shared_dm->lpVtbl->AddRef(g_shared_dm);
        *ppManager = g_shared_dm;
        if (pResetToken) *pResetToken = g_shared_dm_token;
    }
    LeaveCriticalSection(&g_shared_dm_cs);
    return hr;
}

VX_EXPORT HRESULT WINAPI vx_MFUnlockDXGIDeviceManager(void)
{
    IMFDXGIDeviceManager *rel = NULL;

    VX_TRACE("MFUnlockDXGIDeviceManager");
    InitOnceExecuteOnce(&g_shared_dm_once, init_shared_dm_cs, NULL, NULL);
    EnterCriticalSection(&g_shared_dm_cs);
    if (g_shared_dm_locks > 0) {
        g_shared_dm_locks--;
        if (g_shared_dm_locks == 0 && g_shared_dm) {
            rel = g_shared_dm;
            g_shared_dm = NULL;
            g_shared_dm_token = 0;
        }
    }
    LeaveCriticalSection(&g_shared_dm_cs);
    if (rel) rel->lpVtbl->Release(rel);
    return S_OK;
}

/* ---- 4. MFCreateDXGISurfaceBuffer ---------------------------------------- */

VX_EXPORT HRESULT WINAPI vx_MFCreateDXGISurfaceBuffer(
    REFIID riid,
    IUnknown *punkSurface,
    UINT uSubresourceIndex,
    BOOL fBottomUpWhenLinear,
    IMFMediaBuffer **ppBuffer)
{
    VX_TRACE("MFCreateDXGISurfaceBuffer");
    if (!ppBuffer) return E_POINTER;
    *ppBuffer = NULL;
    if (!punkSurface) return E_INVALIDARG;
    return E_NOTIMPL;
}

/* ---- 5. MFCreateMFByteStreamOnStreamEx ----------------------------------- */

#if VX_OS < 601
HRESULT WINAPI vx_MFCreateMFByteStreamOnStream(IStream *from, IMFByteStream **out);
#endif

VX_EXPORT HRESULT WINAPI vx_MFCreateMFByteStreamOnStreamEx(IUnknown *punkStream, IMFByteStream **ppByteStream)
{
    typedef HRESULT (WINAPI *fn_t)(IStream *, IMFByteStream **);
    fn_t fn;
    IStream *stm = NULL;
    HRESULT hr;

    VX_TRACE("MFCreateMFByteStreamOnStreamEx");
    if (!ppByteStream) return E_POINTER;
    *ppByteStream = NULL;
    if (!punkStream) return E_INVALIDARG;

#if VX_OS < 601
    fn = vx_MFCreateMFByteStreamOnStream;    /* stream.c */
#else
    fn = (fn_t)(void *)mfplat_proc("MFCreateMFByteStreamOnStream");
    if (!fn) return E_NOTIMPL;
#endif

    hr = punkStream->lpVtbl->QueryInterface(punkStream, &g_iid_istream, (void **)&stm);
    if (FAILED(hr) || !stm) return FAILED(hr) ? hr : E_NOINTERFACE;

    hr = fn(stm, ppByteStream);
    stm->lpVtbl->Release(stm);
    return hr;
}

/* ---- 6. Win8 Work-Queue Shims -------------------------------------------- */

VX_EXPORT HRESULT WINAPI vx_MFAllocateSerialWorkQueue(DWORD dwWorkQueue, DWORD *pdwWorkQueue)
{
    typedef HRESULT (WINAPI *alloc_t)(DWORD *);
    alloc_t p_alloc = (alloc_t)(void *)mfplat_proc("MFAllocateWorkQueue");

    VX_TRACE("MFAllocateSerialWorkQueue");
    if (!pdwWorkQueue) return E_POINTER;
    *pdwWorkQueue = 0;
    if (!p_alloc) return E_NOTIMPL;
    return p_alloc(pdwWorkQueue);
}

/* The queue whose items run side by side is Windows 8's (Microsoft Learn: Work Queue and Threading Improvements); the
 * old mfplat.dll refuses its number, and the item would never run. */
static DWORD known_queue(DWORD q)
{
#if VX_OS < 602
    if (q == 5 /* MFASYNC_CALLBACK_QUEUE_MULTITHREADED */) return MFASYNC_CALLBACK_QUEUE_STANDARD;
#endif
    return q;
}

VX_EXPORT HRESULT WINAPI vx_MFPutWorkItem2(DWORD dwQueue, LONG Priority, IMFAsyncCallback *pCallback, IUnknown *pState)
{
    typedef HRESULT (WINAPI *fn_t)(DWORD, IMFAsyncCallback *, IUnknown *);
    fn_t fn = (fn_t)(void *)mfplat_proc("MFPutWorkItem");

    VX_TRACE("MFPutWorkItem2");
    if (!fn) return E_NOTIMPL;
    return fn(known_queue(dwQueue), pCallback, pState);
}

VX_EXPORT HRESULT WINAPI vx_MFPutWorkItemEx2(DWORD dwQueue, LONG Priority, IMFAsyncResult *pResult)
{
    typedef HRESULT (WINAPI *fn_t)(DWORD, IMFAsyncResult *);
    fn_t fn = (fn_t)(void *)mfplat_proc("MFPutWorkItemEx");

    VX_TRACE("MFPutWorkItemEx2");
    if (!fn) return E_NOTIMPL;
    return fn(known_queue(dwQueue), pResult);
}

/* MFPutWaitingWorkItem (Windows 8): an item that is put on its queue when an event is set.
 * Windows' thread pool waits for the event; then the item goes on the queue its callback
 * names (Microsoft Learn: IMFAsyncCallback::GetParameters decides). Measured on 8.1: an item
 * that is cancelled calls back once too, with MF_E_OPERATION_CANCELLED; MFCancelWorkItem on
 * one that has run already is MF_E_NOT_FOUND. Priorities: none here (as MFPutWorkItem2). */
typedef struct waiting { struct waiting *next; DWORD id; IMFAsyncResult *result; HANDLE event, wait; } waiting;
static struct { SRWLOCK lock; waiting *head; DWORD last; } g_waiting = { SRWLOCK_INIT };
#define WAITING_KEY 0x5658A5A500000000ULL           /* the upper half says that a key is one of these */

static waiting *take_waiting(DWORD id)
{
    waiting **pp, *w;
    AcquireSRWLockExclusive(&g_waiting.lock);
    for (pp = &g_waiting.head; (w = *pp) && w->id != id; pp = &w->next) ;
    if (w) *pp = w->next;
    ReleaseSRWLockExclusive(&g_waiting.lock);
    return w;
}

static HRESULT run_waiting(waiting *w)
{
    typedef HRESULT (WINAPI *fn_t)(DWORD, IMFAsyncResult *);
    fn_t fn = (fn_t)(void *)mfplat_proc("MFPutWorkItemEx");
    IMFAsyncCallback *cb = ((MFASYNCRESULT *)w->result)->pCallback;     /* (mfapi.h: every such object starts so) */
    DWORD flags = 0, queue = MFASYNC_CALLBACK_QUEUE_STANDARD;
    HRESULT hr;
    if (!cb || FAILED(cb->lpVtbl->GetParameters(cb, &flags, &queue)) || !queue) queue = MFASYNC_CALLBACK_QUEUE_STANDARD;
    hr = fn ? fn(known_queue(queue), w->result) : E_NOTIMPL;
    w->result->lpVtbl->Release(w->result);
    CloseHandle(w->event);
    HeapFree(GetProcessHeap(), 0, w);
    return hr;
}

static void CALLBACK event_set(void *id, BOOLEAN timeout)
{
    waiting *w = take_waiting((DWORD)(ULONG_PTR)id);
    if (!w) return;                                 /* cancelled at the same moment */
    UnregisterWaitEx(w->wait, NULL);                /* (from its own callback: must not wait for it) */
    run_waiting(w);
}

VX_EXPORT HRESULT WINAPI vx_MFPutWaitingWorkItem(HANDLE hEvent, LONG Priority, IMFAsyncResult *pResult, MFWORKITEM_KEY *pKey)
{
    waiting *w;
    DWORD id, e = 0;
    VX_TRACE("MFPutWaitingWorkItem");
    if (!pResult) return E_POINTER;
    if (!(w = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*w)))) return E_OUTOFMEMORY;
    if (!DuplicateHandle(GetCurrentProcess(), hEvent, GetCurrentProcess(), &w->event, 0, FALSE, DUPLICATE_SAME_ACCESS)) {
        e = GetLastError();
        HeapFree(GetProcessHeap(), 0, w);
        return HRESULT_FROM_WIN32(e);
    }
    w->result = pResult;
    pResult->lpVtbl->AddRef(pResult);
    /* under the lock: a callback that comes at once finds a finished record */
    AcquireSRWLockExclusive(&g_waiting.lock);
    id = w->id = ++g_waiting.last;
    if (RegisterWaitForSingleObject(&w->wait, w->event, event_set, (void *)(ULONG_PTR)id, INFINITE, WT_EXECUTEONLYONCE)) {
        w->next = g_waiting.head;
        g_waiting.head = w;
    } else e = GetLastError();
    ReleaseSRWLockExclusive(&g_waiting.lock);
    if (e) {
        pResult->lpVtbl->Release(pResult);
        CloseHandle(w->event);
        HeapFree(GetProcessHeap(), 0, w);
        return HRESULT_FROM_WIN32(e);
    }
    if (pKey) *pKey = WAITING_KEY | id;
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_MFCancelWorkItem(MFWORKITEM_KEY Key)
{
    typedef HRESULT (WINAPI *fn_t)(MFWORKITEM_KEY);
    fn_t fn;
    waiting *w;
    if ((Key & 0xFFFFFFFF00000000ULL) != WAITING_KEY) {
        fn = (fn_t)(void *)mfplat_proc("MFCancelWorkItem");
        return fn ? fn(Key) : E_NOTIMPL;
    }
    VX_TRACE("MFCancelWorkItem");
    if (!(w = take_waiting((DWORD)Key))) return MF_E_NOT_FOUND;
    UnregisterWaitEx(w->wait, INVALID_HANDLE_VALUE);        /* nobody waits for the event any more: its handle can go */
    w->result->lpVtbl->SetStatus(w->result, MF_E_OPERATION_CANCELLED);
    run_waiting(w);
    return S_OK;
}

#endif /* VX_OS < 602 */
