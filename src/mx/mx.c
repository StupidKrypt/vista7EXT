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
