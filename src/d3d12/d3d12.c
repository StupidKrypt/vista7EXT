/* d3d12.dll for Windows Vista, 7 and 8, which have no Direct3D 12 (it came
 * with Windows 10). Programs built with Direct3D 12 support often import it
 * directly (Qt's rendering layer: OBS); without the DLL they cannot start at
 * all. By default every function fails cleanly (DXGI_ERROR_UNSUPPORTED) so the
 * program uses Direct3D 11 instead.
 *
 * Optional delegation: if VX_D3D12_BACKEND points to a user-supplied D3D12
 * translation DLL (e.g. D3D12On7 or vkd3d-proton's d3d12.dll), calls are
 * forwarded to it.
 * Export numbers: third_party/winexports/d3d12.ord (#101, #102, ...). */
#include "../common/vx.h"
#include <objbase.h>

#define VX_DXGI_ERROR_UNSUPPORTED ((HRESULT)0x887A0004L)

static volatile LONG g_be_state;
static HMODULE volatile g_be_mod;

static FARPROC backend(const char *name)
{
    if (g_be_state != 2) {
        if (InterlockedCompareExchange(&g_be_state, 1, 0) == 0) {
            WCHAR path[MAX_PATH];
            HMODULE m = NULL, self = NULL;
            DWORD n = GetEnvironmentVariableW(L"VX_D3D12_BACKEND", path, MAX_PATH);
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               (LPCWSTR)(void *)backend, &self);
            if (n && n < MAX_PATH && !(n == 1 && path[0] == L'0')) {
                m = LoadLibraryW(path);
                if (m && m == self) { FreeLibrary(m); m = NULL; }
            }
            g_be_mod = m;
            InterlockedExchange(&g_be_state, 2);
        } else {
            while (g_be_state != 2) Sleep(0);
        }
    }
    return g_be_mod ? GetProcAddress(g_be_mod, name) : NULL;
}

static HRESULT none(void **a, void **b)
{
    if (a) *a = NULL;
    if (b) *b = NULL;
    VX_TRACE("Direct3D 12 asked for: not on this Windows");
    return VX_DXGI_ERROR_UNSUPPORTED;
}

VX_EXPORT HRESULT WINAPI vx_D3D12CreateDevice(IUnknown *adapter, int level, REFIID riid, void **dev)
{
    typedef HRESULT (WINAPI *fn)(IUnknown *, int, REFIID, void **);
    fn f = (fn)(void *)backend("D3D12CreateDevice");
    return f ? f(adapter, level, riid, dev) : none(dev, NULL);
}

VX_EXPORT HRESULT WINAPI vx_D3D12GetDebugInterface(REFIID riid, void **dbg)
{
    typedef HRESULT (WINAPI *fn)(REFIID, void **);
    fn f = (fn)(void *)backend("D3D12GetDebugInterface");
    return f ? f(riid, dbg) : none(dbg, NULL);
}

VX_EXPORT HRESULT WINAPI vx_D3D12GetInterface(REFCLSID clsid, REFIID riid, void **out)
{
    typedef HRESULT (WINAPI *fn)(REFCLSID, REFIID, void **);
    fn f = (fn)(void *)backend("D3D12GetInterface");
    return f ? f(clsid, riid, out) : none(out, NULL);
}

VX_EXPORT HRESULT WINAPI vx_D3D12EnableExperimentalFeatures(UINT n, const IID *ids, void *cfg, UINT *sizes)
{
    typedef HRESULT (WINAPI *fn)(UINT, const IID *, void *, UINT *);
    fn f = (fn)(void *)backend("D3D12EnableExperimentalFeatures");
    return f ? f(n, ids, cfg, sizes) : VX_DXGI_ERROR_UNSUPPORTED;
}

VX_EXPORT HRESULT WINAPI vx_D3D12SerializeRootSignature(const void *desc, int ver, void **blob, void **err)
{
    typedef HRESULT (WINAPI *fn)(const void *, int, void **, void **);
    fn f = (fn)(void *)backend("D3D12SerializeRootSignature");
    return f ? f(desc, ver, blob, err) : none(blob, err);
}

VX_EXPORT HRESULT WINAPI vx_D3D12SerializeVersionedRootSignature(const void *desc, void **blob, void **err)
{
    typedef HRESULT (WINAPI *fn)(const void *, void **, void **);
    fn f = (fn)(void *)backend("D3D12SerializeVersionedRootSignature");
    return f ? f(desc, blob, err) : none(blob, err);
}

VX_EXPORT HRESULT WINAPI vx_D3D12CreateRootSignatureDeserializer(const void *data, SIZE_T size, REFIID riid, void **out)
{
    typedef HRESULT (WINAPI *fn)(const void *, SIZE_T, REFIID, void **);
    fn f = (fn)(void *)backend("D3D12CreateRootSignatureDeserializer");
    return f ? f(data, size, riid, out) : none(out, NULL);
}

VX_EXPORT HRESULT WINAPI vx_D3D12CreateVersionedRootSignatureDeserializer(const void *data, SIZE_T size, REFIID riid, void **out)
{
    typedef HRESULT (WINAPI *fn)(const void *, SIZE_T, REFIID, void **);
    fn f = (fn)(void *)backend("D3D12CreateVersionedRootSignatureDeserializer");
    return f ? f(data, size, riid, out) : none(out, NULL);
}

VX_EXPORT HANDLE WINAPI vx_D3D12PIXEventsReplaceBlock(BOOL get_version) { return NULL; }
VX_EXPORT HANDLE WINAPI vx_D3D12PIXGetThreadInfo(void) { return NULL; }
VX_EXPORT HRESULT WINAPI vx_D3D12PIXNotifyWakeFromFenceSignal(HANDLE ev) { return S_OK; }
VX_EXPORT HRESULT WINAPI vx_D3D12PIXReportCounter(HANDLE h, UINT64 id, UINT64 val) { return S_OK; }
