/* mx.dll - mf.dll companion for Windows Vista, 7, and 8/8.1.
 *
 * Named mx.dll (2 chars) so PE import tables referencing mf.dll can be
 * patched in-place. Real mf.dll is loaded dynamically from System32 on first
 * use via InitOnceExecuteOnce.
 *
 * Native mf.dll export coverage (verified against Vista SP2, Win7 SP1, Win8):
 *   - MFGetService:                     Vista, Win7, Win8 (wrapped safely here)
 *   - MFCreateDeviceSource:             Win7, Win8        (emulated on < 601)
 *   - MFCreateDeviceSourceActivate:     Win7, Win8        (emulated on < 601)
 *   - MFEnumDeviceSources:              Win7, Win8        (emulated on < 601)
 *   - MFCreateProtectedEnvironmentAccess: Win8            (emulated on < 602)
 *   - MFCreateTranscodeProfile, MFTranscodeGetAudioOutputAvailableTypes:
 *                                       Win7, Win8        (own ones on < 601)
 *   - MFCreateTranscodeTopology, MFCreateAggregateSource, mfplay's
 *     MFPCreateMediaPlayer:             Win7, Win8        (refused on < 601)
 *   - MFCreateMediaEngineClassFactory:  none              (provided on all OS)
 */
#include "../common/vx.h"
#include <objbase.h>
#include <mfidl.h>
#include <mferror.h>

#define MF_DLL L"mf.dll"

#ifndef MF_E_NOT_FOUND
#define MF_E_NOT_FOUND ((HRESULT)0xC00D36D5L)
#endif

#ifndef __IMFProtectedEnvironmentAccess_FWD_DEFINED__
#define __IMFProtectedEnvironmentAccess_FWD_DEFINED__
typedef struct IMFProtectedEnvironmentAccess IMFProtectedEnvironmentAccess;
#endif

/* CLSID_MFMediaEngineClassFactory {b44392da-499b-446b-a4cb-005fead0e6d5} */
static const GUID g_clsid_media_engine_cf = {
    0xb44392da, 0x499b, 0x446b, { 0xa4, 0xcb, 0x00, 0x5f, 0xea, 0xd0, 0xe6, 0xd5 }
};

/* IID_IMFGetService {fa993888-4383-415a-a930-dd472a8cf6f7} */
static const GUID g_iid_mfgetservice = {
    0xfa993888, 0x4383, 0x415a, { 0xa9, 0x30, 0xdd, 0x47, 0x2a, 0x8c, 0xf6, 0xf7 }
};

typedef HRESULT (WINAPI *pfn_MFGetService)(
    IUnknown *punkObject, REFGUID guidService, REFIID riid, LPVOID *ppvObject);

static HMODULE g_mf_mod;
static pfn_MFGetService g_real_MFGetService;
static INIT_ONCE g_mf_once = INIT_ONCE_STATIC_INIT;

static BOOL CALLBACK load_mf_once(PINIT_ONCE once, PVOID param, PVOID *ctx)
{
    WCHAR path[MAX_PATH + 16];
    UINT n = GetSystemDirectoryW(path, MAX_PATH);
    if (!n || n >= MAX_PATH) return TRUE;
    if (path[n - 1] != L'\\') {
        path[n++] = L'\\';
        path[n] = 0;
    }
    vx_wcscatn(path, MF_DLL, MAX_PATH + 16);
    g_mf_mod = LoadLibraryW(path);
    if (g_mf_mod) {
        g_real_MFGetService = (pfn_MFGetService)(void *)GetProcAddress(g_mf_mod, "MFGetService");
    }
    return TRUE;
}

static HMODULE get_real_mf(void)
{
    InitOnceExecuteOnce(&g_mf_once, load_mf_once, NULL, NULL);
    return g_mf_mod;
}

/* Not exported by mf.dll on Vista, Win7, or Win8/8.1 (COM class in Win8+). */
VX_EXPORT HRESULT WINAPI vx_MFCreateMediaEngineClassFactory(REFIID riid, void **ppv)
{
    if (!ppv) return E_POINTER;
    *ppv = NULL;
#if VX_OS >= 602
    if (get_real_mf()) {
        VX_NATIVE_UPDATE(MF_DLL, MFCreateMediaEngineClassFactory, HRESULT,
                         (REFIID, void **), (riid, ppv));
    } else {
        VX_TRACE("MFCreateMediaEngineClassFactory");
    }
    if (riid) {
        HRESULT hr = CoCreateInstance(&g_clsid_media_engine_cf, NULL,
                                      CLSCTX_INPROC_SERVER, riid, ppv);
        if (SUCCEEDED(hr)) return hr;
        *ppv = NULL;
        if (hr == E_NOINTERFACE) return E_NOINTERFACE;
    }
#else
    VX_TRACE("MFCreateMediaEngineClassFactory");
#endif
    return CLASS_E_CLASSNOTAVAILABLE;
}

#if VX_OS < 602
/* Added in Windows 8 mf.dll; Win8+ builds forward directly to native mf.dll. */
VX_EXPORT HRESULT WINAPI vx_MFCreateProtectedEnvironmentAccess(
    IMFProtectedEnvironmentAccess **ppAccess)
{
    VX_TRACE("MFCreateProtectedEnvironmentAccess");
    if (!ppAccess) return E_POINTER;
    *ppAccess = NULL;
    return E_NOTIMPL;
}
#endif

#if VX_OS < 601
/* Capture device source APIs added in Windows 7 mf.dll; Win7+ forward natively. */
VX_EXPORT HRESULT WINAPI vx_MFCreateDeviceSource(
    IMFAttributes *pAttributes, IMFMediaSource **ppSource)
{
    VX_TRACE("MFCreateDeviceSource");
    if (!ppSource) return E_POINTER;
    *ppSource = NULL;
    return MF_E_NOT_FOUND;
}

VX_EXPORT HRESULT WINAPI vx_MFCreateDeviceSourceActivate(
    IMFAttributes *pAttributes, IMFActivate **ppActivate)
{
    VX_TRACE("MFCreateDeviceSourceActivate");
    if (!ppActivate) return E_POINTER;
    *ppActivate = NULL;
    return MF_E_NOT_FOUND;
}

VX_EXPORT HRESULT WINAPI vx_MFEnumDeviceSources(
    IMFAttributes *pAttributes, IMFActivate ***pppSourceActivate, UINT32 *pcSourceActivate)
{
    VX_TRACE("MFEnumDeviceSources");
    if (pppSourceActivate) *pppSourceActivate = NULL;
    if (pcSourceActivate) *pcSourceActivate = 0;
    if (!pppSourceActivate || !pcSourceActivate) return E_POINTER;
    return S_OK;
}
/* ---- Windows 7's transcode profile, for Vista ------------------------------------------
 * Zoom's and Shotcut's DLLs import these, so without them they do not load at all. The
 * profile is a real one (three sets of attributes, kept by reference, as Windows 7 does);
 * the list of audio formats comes from Vista's own encoders. What needs Windows 7's writer
 * for .mp4 files or its player says so with an error. */
typedef struct tprofile tprofile;
typedef struct {
    HRESULT (WINAPI *QueryInterface)(tprofile *, REFIID, void **);
    ULONG (WINAPI *AddRef)(tprofile *);
    ULONG (WINAPI *Release)(tprofile *);
    HRESULT (WINAPI *SetAudioAttributes)(tprofile *, IMFAttributes *);
    HRESULT (WINAPI *GetAudioAttributes)(tprofile *, IMFAttributes **);
    HRESULT (WINAPI *SetVideoAttributes)(tprofile *, IMFAttributes *);
    HRESULT (WINAPI *GetVideoAttributes)(tprofile *, IMFAttributes **);
    HRESULT (WINAPI *SetContainerAttributes)(tprofile *, IMFAttributes *);
    HRESULT (WINAPI *GetContainerAttributes)(tprofile *, IMFAttributes **);
} tprofile_vtbl;
struct tprofile { const tprofile_vtbl *v; LONG refs; SRWLOCK lock; IMFAttributes *a[3]; };

static const GUID g_iid_tprofile = { 0x4adfdba3, 0x7ab0, 0x4953, { 0xa6, 0x2b, 0x46, 0x1e, 0x7f, 0xf3, 0xda, 0x1e } };
static const GUID g_iid_unknown  = { 0, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };

static BOOL same_guid(const GUID *a, const GUID *b)
{
    const DWORD *x = (const DWORD *)a, *y = (const DWORD *)b;
    return x[0] == y[0] && x[1] == y[1] && x[2] == y[2] && x[3] == y[3];
}

static HRESULT WINAPI tp_qi(tprofile *p, REFIID riid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!riid) return E_INVALIDARG;
    if (!same_guid(riid, &g_iid_unknown) && !same_guid(riid, &g_iid_tprofile)) return E_NOINTERFACE;
    InterlockedIncrement(&p->refs);
    *out = p;
    return S_OK;
}

static ULONG WINAPI tp_addref(tprofile *p) { return (ULONG)InterlockedIncrement(&p->refs); }

static ULONG WINAPI tp_release(tprofile *p)
{
    LONG n = InterlockedDecrement(&p->refs);
    unsigned i;
    if (n) return (ULONG)n;
    for (i = 0; i < 3; i++) if (p->a[i]) p->a[i]->lpVtbl->Release(p->a[i]);
    HeapFree(GetProcessHeap(), 0, p);
    return 0;
}

static HRESULT tp_set(tprofile *p, unsigned i, IMFAttributes *a)
{
    IMFAttributes *old;
    if (a) a->lpVtbl->AddRef(a);
    AcquireSRWLockExclusive(&p->lock);
    old = p->a[i];
    p->a[i] = a;
    ReleaseSRWLockExclusive(&p->lock);
    if (old) old->lpVtbl->Release(old);
    return S_OK;
}

static HRESULT tp_get(tprofile *p, unsigned i, IMFAttributes **out)
{
    if (!out) return E_POINTER;
    AcquireSRWLockShared(&p->lock);
    *out = p->a[i];                                 /* (none set: S_OK and NULL, as on Windows 7) */
    if (*out) (*out)->lpVtbl->AddRef(*out);
    ReleaseSRWLockShared(&p->lock);
    return S_OK;
}

static HRESULT WINAPI tp_set0(tprofile *p, IMFAttributes *a)  { return tp_set(p, 0, a); }
static HRESULT WINAPI tp_get0(tprofile *p, IMFAttributes **a) { return tp_get(p, 0, a); }
static HRESULT WINAPI tp_set1(tprofile *p, IMFAttributes *a)  { return tp_set(p, 1, a); }
static HRESULT WINAPI tp_get1(tprofile *p, IMFAttributes **a) { return tp_get(p, 1, a); }
static HRESULT WINAPI tp_set2(tprofile *p, IMFAttributes *a)  { return tp_set(p, 2, a); }
static HRESULT WINAPI tp_get2(tprofile *p, IMFAttributes **a) { return tp_get(p, 2, a); }

static const tprofile_vtbl g_tprofile_vtbl = {
    tp_qi, tp_addref, tp_release, tp_set0, tp_get0, tp_set1, tp_get1, tp_set2, tp_get2
};

VX_EXPORT HRESULT WINAPI vx_MFCreateTranscodeProfile(void **out)
{
    tprofile *p;
    VX_TRACE("MFCreateTranscodeProfile");
    if (!out) return E_POINTER;
    *out = NULL;
    p = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*p));
    if (!p) return E_OUTOFMEMORY;
    p->v = &g_tprofile_vtbl;
    p->refs = 1;
    InitializeSRWLock(&p->lock);
    *out = p;
    return S_OK;
}

/* the formats one encoder offers, added to the list */
static HRESULT add_types(IMFTransform *t, const GUID *subtype, IMFCollection *list)
{
    static const GUID k_subtype = { 0xf7e34c9a, 0x42e8, 0x4714, { 0xb7, 0x4b, 0xcb, 0x29, 0xd7, 0x2c, 0x35, 0xe5 } };
    HRESULT hr = S_OK;
    DWORD i;
    for (i = 0; SUCCEEDED(hr) && i < 10000; i++) {
        IMFMediaType *m = NULL;
        GUID g;
        if (FAILED(t->lpVtbl->GetOutputAvailableType(t, 0, i, &m)) || !m) break;
        if (SUCCEEDED(m->lpVtbl->GetGUID(m, &k_subtype, &g)) && same_guid(&g, subtype))
            hr = list->lpVtbl->AddElement(list, (IUnknown *)m);
        m->lpVtbl->Release(m);
    }
    return hr;
}

VX_EXPORT HRESULT WINAPI vx_MFTranscodeGetAudioOutputAvailableTypes(REFGUID subtype, DWORD flags,
                                                                    IMFAttributes *config, IMFCollection **out)
{
    static const GUID k_encoders = { 0x91c64bd0, 0xf91e, 0x4d8c, { 0x92, 0x76, 0xdb, 0x24, 0x82, 0x79, 0xd9, 0x75 } };
    static const GUID k_audio = { 0x73647561, 0, 0x10, { 0x80, 0, 0, 0xaa, 0, 0x38, 0x9b, 0x71 } };
    static const GUID k_transform = { 0xbf94c121, 0x5b05, 0x4e6f, { 0x80, 0, 0xba, 0x59, 0x89, 0x61, 0x41, 0x4d } };
    HRESULT (WINAPI *enumerate)(GUID, UINT32, MFT_REGISTER_TYPE_INFO *, MFT_REGISTER_TYPE_INFO *, IMFAttributes *, CLSID **, UINT32 *);
    HRESULT (WINAPI *collection)(IMFCollection **);
    HMODULE plat = LoadLibraryW(L"mfplat.dll");
    MFT_REGISTER_TYPE_INFO want;
    IMFCollection *list = NULL;
    CLSID *ids = NULL;
    UINT32 n = 0, i;
    DWORD found = 0;
    HRESULT hr;
    VX_TRACE("MFTranscodeGetAudioOutputAvailableTypes");
    (void)config;                                   /* (chooses among encoders with a field of use: Vista has none) */
    if (!out) return E_POINTER;
    *out = NULL;
    if (!subtype) return E_POINTER;
    enumerate = plat ? (void *)GetProcAddress(plat, "MFTEnum") : NULL;
    collection = plat ? (void *)GetProcAddress(plat, "MFCreateCollection") : NULL;
    if (!enumerate || !collection) return E_NOTIMPL;
    if ((flags & 0x3F) && !(flags & 1)) return MF_E_NOT_FOUND;      /* Vista has synchronous encoders only */
    want.guidMajorType = k_audio;
    want.guidSubtype = *subtype;
    hr = enumerate(k_encoders, 0, NULL, &want, NULL, &ids, &n);
    if (SUCCEEDED(hr)) hr = collection(&list);
    for (i = 0; SUCCEEDED(hr) && i < n; i++) {
        IMFTransform *t = NULL;
        if (FAILED(CoCreateInstance(&ids[i], NULL, CLSCTX_INPROC_SERVER, &k_transform, (void **)&t)) || !t) continue;
        hr = add_types(t, subtype, list);
        t->lpVtbl->Release(t);
    }
    if (ids) CoTaskMemFree(ids);
    if (SUCCEEDED(hr)) hr = list->lpVtbl->GetElementCount(list, &found);
    if (SUCCEEDED(hr) && !found) hr = MF_E_NOT_FOUND;
    if (FAILED(hr)) { if (list) list->lpVtbl->Release(list); return hr; }
    *out = list;
    return S_OK;
}

/* These need parts of Windows 7 that Vista has not (the .mp4 writer, the encoders for it, the
 * player). */
VX_EXPORT HRESULT WINAPI vx_MFCreateTranscodeTopology(IMFMediaSource *source, PCWSTR file, void *profile, IMFTopology **out)
{
    VX_TRACE("MFCreateTranscodeTopology");
    (void)source; (void)file; (void)profile;
    if (!out) return E_POINTER;
    *out = NULL;
    return E_NOTIMPL;
}

VX_EXPORT HRESULT WINAPI vx_MFCreateAggregateSource(IMFCollection *sources, IMFMediaSource **out)
{
    VX_TRACE("MFCreateAggregateSource");
    (void)sources;
    if (!out) return E_POINTER;
    *out = NULL;
    return E_NOTIMPL;
}

/* mfplay.dll, which Vista has not at all (companions.h) */
VX_EXPORT HRESULT WINAPI vx_MFPCreateMediaPlayer(PCWSTR url, BOOL start, DWORD options, void *callback, HWND wnd, void **out)
{
    VX_TRACE("MFPCreateMediaPlayer");
    (void)url; (void)start; (void)options; (void)callback; (void)wnd;
    if (out) *out = NULL;                           /* (it may be NULL) */
    return E_NOTIMPL;
}
#endif

/* Safe wrapper around real mf!MFGetService guarding NULL punkObject/ppvObject. */
VX_EXPORT HRESULT WINAPI vx_MFGetService(
    IUnknown *punkObject, REFGUID guidService, REFIID riid, LPVOID *ppvObject)
{
    VX_TRACE("MFGetService");
    if (!ppvObject) return E_POINTER;
    *ppvObject = NULL;
    if (!punkObject) return E_POINTER;
    if (!guidService || !riid) return E_INVALIDARG;

    get_real_mf();
    if (g_real_MFGetService)
        return g_real_MFGetService(punkObject, guidService, riid, ppvObject);

    /* Fallback if System32 mf.dll is unavailable (e.g. Windows N without MFP). */
    {
        IMFGetService *gs = NULL;
        HRESULT hr = punkObject->lpVtbl->QueryInterface(
            punkObject, &g_iid_mfgetservice, (void **)&gs);
        if (FAILED(hr) || !gs) return FAILED(hr) ? hr : E_NOINTERFACE;
        hr = gs->lpVtbl->GetService(gs, guidService, riid, ppvObject);
        gs->lpVtbl->Release(gs);
        return hr;
    }
}
