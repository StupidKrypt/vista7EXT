/* mmdvx.dll - mmdevapi companion for Windows Vista and 7: Windows 8's
 * ActivateAudioInterfaceAsync. Everything else mmdevapi has is forwarded.
 *
 * Microsoft Learn (ActivateAudioInterfaceAsync, IActivateAudioInterface-
 * AsyncOperation): the device is named by a device interface path - the
 * default speakers or microphone by DEVINTERFACE_AUDIO_RENDER / _CAPTURE as a
 * string, or one device by its path (\\?\SWD#MMDEVAPI#<endpoint id>#{...});
 * the interface asked for is activated on that device (IMMDevice::Activate,
 * which Vista has), and the completion handler is told on another thread,
 * where GetActivateResult gives the result: an HRESULT and the interface.
 * The call itself only says whether the request was taken.
 * Discord's discord_media_core.dll imports it (Discord "Phoenix" on a real
 * Vista PC: "The procedure entry point ActivateAudioInterfaceAsync could not
 * be located in the dynamic link library mmdevapi.dll"). Windows 10's
 * process loopback ("VAD\Process_Loopback") is no device here: it fails
 * through the handler, as an unknown device does. */
#include "../common/vx.h"
#include <objbase.h>
#include <mmdeviceapi.h>
#include "../common/audioconv.h"

/* (written out: the uuid library of the build has none of these) */
static const GUID k_clsid_enum = { 0xbcde0395, 0xe52f, 0x467c, { 0x8e, 0x3d, 0xc4, 0x57, 0x92, 0x91, 0x69, 0x2e } };
static const GUID k_iid_enum = { 0xa95664d2, 0x9614, 0x4f35, { 0xa7, 0x46, 0xde, 0x8d, 0xb6, 0x36, 0x17, 0xe6 } };
static const GUID k_iid_op = { 0x72a22d78, 0xcde4, 0x431d, { 0xb8, 0xcc, 0x84, 0x3a, 0x71, 0x19, 0x9b, 0x6d } };
static const GUID k_iid_unknown = { 0x00000000, 0x0000, 0x0000, { 0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
static const GUID k_iid_agile = { 0x94ea2b94, 0xe9cc, 0x49e0, { 0xc0, 0xff, 0xee, 0x64, 0xca, 0x8f, 0x5b, 0x90 } };

#define VX_E_ILLEGAL_METHOD_CALL ((HRESULT)0x8000000EL)

typedef struct {
    IActivateAudioInterfaceAsyncOperation iface;
    LONG ref;
    LONG done;                      /* the result is there */
    HRESULT hr;
    IUnknown *result;
    IActivateAudioInterfaceCompletionHandler *handler;
    GUID iid;
    PROPVARIANT params;
    BOOL has_params;
    WCHAR path[1];                  /* (as long as it needs) */
} aa_op;

static HRESULT STDMETHODCALLTYPE op_qi(IActivateAudioInterfaceAsyncOperation *t, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    if (IsEqualGUID(iid, &k_iid_unknown) || IsEqualGUID(iid, &k_iid_op) || IsEqualGUID(iid, &k_iid_agile)) {
        *out = t;
        t->lpVtbl->AddRef(t);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE op_addref(IActivateAudioInterfaceAsyncOperation *t)
{
    return (ULONG)InterlockedIncrement(&((aa_op *)t)->ref);
}

static ULONG STDMETHODCALLTYPE op_release(IActivateAudioInterfaceAsyncOperation *t)
{
    aa_op *o = (aa_op *)t;
    LONG r = InterlockedDecrement(&o->ref);
    if (!r) {
        if (o->result) o->result->lpVtbl->Release(o->result);
        if (o->handler) o->handler->lpVtbl->Release(o->handler);
        if (o->has_params) PropVariantClear(&o->params);
        HeapFree(GetProcessHeap(), 0, o);
    }
    return (ULONG)r;
}

static HRESULT STDMETHODCALLTYPE op_result(IActivateAudioInterfaceAsyncOperation *t, HRESULT *hr, IUnknown **iface)
{
    aa_op *o = (aa_op *)t;
    if (!hr || !iface) return E_POINTER;
    *iface = NULL;
    if (!o->done) return VX_E_ILLEGAL_METHOD_CALL;          /* not finished yet */
    *hr = o->hr;
    if (SUCCEEDED(o->hr) && o->result) {
        o->result->lpVtbl->AddRef(o->result);
        *iface = o->result;
    }
    return S_OK;
}

static IActivateAudioInterfaceAsyncOperationVtbl op_vtbl = { op_qi, op_addref, op_release, op_result };

static BOOL same_ci(const WCHAR *a, const WCHAR *b) { return !vx_wcsicmp(a, b); }

/* the endpoint id in "\\?\SWD#MMDEVAPI#<id>#{interface class}", into id */
static BOOL endpoint_of(const WCHAR *path, WCHAR *id, SIZE_T cch)
{
    static const WCHAR pre[] = L"\\\\?\\SWD#MMDEVAPI#";
    SIZE_T i, n = sizeof(pre) / sizeof(WCHAR) - 1;
    for (i = 0; i < n; i++) {
        WCHAR c = path[i], p = pre[i];
        if (c >= 'a' && c <= 'z') c -= 32;
        if (p >= 'a' && p <= 'z') p -= 32;
        if (c != p) return FALSE;
    }
    path += n;
    for (i = 0; path[i] && path[i] != '#' && i + 1 < cch; i++) id[i] = path[i];
    id[i] = 0;
    return i > 0;
}

static HRESULT activate(aa_op *o)
{
    IMMDeviceEnumerator *en = NULL;
    IMMDevice *dev = NULL;
    WCHAR id[512];
    HRESULT hr = CoCreateInstance(&k_clsid_enum, NULL, CLSCTX_INPROC_SERVER, &k_iid_enum, (void **)&en);
    if (FAILED(hr)) return hr;
    if (same_ci(o->path, L"{E6327CAD-DCEC-4949-AE8A-991E976A79D2}"))           /* DEVINTERFACE_AUDIO_RENDER */
        hr = en->lpVtbl->GetDefaultAudioEndpoint(en, eRender, eConsole, &dev);
    else if (same_ci(o->path, L"{2EEF81BE-33FA-4800-9670-1CD474972C3F}"))      /* DEVINTERFACE_AUDIO_CAPTURE */
        hr = en->lpVtbl->GetDefaultAudioEndpoint(en, eCapture, eConsole, &dev);
    else if (endpoint_of(o->path, id, sizeof(id) / sizeof(id[0])))
        hr = en->lpVtbl->GetDevice(en, id, &dev);
    else
        hr = en->lpVtbl->GetDevice(en, o->path, &dev);                         /* an endpoint id itself */
    if (SUCCEEDED(hr) && !dev) hr = E_FAIL;
    if (SUCCEEDED(hr)) {
        void *out = NULL;
        hr = dev->lpVtbl->Activate(dev, &o->iid, CLSCTX_ALL, o->has_params ? &o->params : NULL, &out);
        if (SUCCEEDED(hr) && !out) hr = E_FAIL;
#if VX_OS < 601
        {   /* (IAudioClient: also for a rate of the program's own) */
            static const GUID k_client = { 0x1cb9ad4c, 0xdbfa, 0x4c32, { 0xb1, 0x78, 0xc2, 0xf5, 0x68, 0xa7, 0x03, 0xb2 } };
            if (SUCCEEDED(hr) && IsEqualGUID(&o->iid, &k_client)) out = vx_audio_client(dev, (IUnknown *)out);
        }
#endif
        if (SUCCEEDED(hr)) o->result = (IUnknown *)out;
    }
    if (dev) dev->lpVtbl->Release(dev);
    en->lpVtbl->Release(en);
    return hr;
}

static DWORD WINAPI worker(LPVOID p)
{
    aa_op *o = (aa_op *)p;
    HMODULE self = NULL;
    HRESULT co = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    /* (this DLL stays loaded until the handler has been told) */
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (LPCWSTR)(void *)worker, &self);
    o->hr = activate(o);
    InterlockedExchange(&o->done, 1);
    o->handler->lpVtbl->ActivateCompleted(o->handler, &o->iface);
    op_release(&o->iface);
    if (SUCCEEDED(co)) CoUninitialize();
    if (self) FreeLibraryAndExitThread(self, 0);
    return 0;
}

VX_EXPORT HRESULT WINAPI vx_ActivateAudioInterfaceAsync(LPCWSTR path, REFIID iid, PROPVARIANT *params,
                                                        IActivateAudioInterfaceCompletionHandler *handler,
                                                        IActivateAudioInterfaceAsyncOperation **operation)
{
    aa_op *o;
    SIZE_T n;
    HANDLE t;
    VX_TRACE("ActivateAudioInterfaceAsync");
    if (operation) *operation = NULL;
    if (!path || !path[0] || !iid || !handler || !operation) return E_INVALIDARG;
    n = vx_wcslen(path);
    if (n > 32767) return E_INVALIDARG;
    o = (aa_op *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(aa_op) + n * sizeof(WCHAR));
    if (!o) return E_OUTOFMEMORY;
    o->iface.lpVtbl = &op_vtbl;
    o->ref = 2;                                     /* the caller's, the worker's */
    o->iid = *iid;
    vx_wcscpyn(o->path, path, n + 1);
    if (params && SUCCEEDED(PropVariantCopy(&o->params, params))) o->has_params = TRUE;
    else if (params) { HeapFree(GetProcessHeap(), 0, o); return E_INVALIDARG; }
    handler->lpVtbl->AddRef(handler);
    o->handler = handler;
    if (!(t = CreateThread(NULL, 0, worker, o, 0, NULL))) {
        o->ref = 1;
        op_release(&o->iface);
        return HRESULT_FROM_WIN32(GetLastError());
    }
    CloseHandle(t);
    *operation = &o->iface;
    return S_OK;
}
