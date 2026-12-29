/* d11vx.dll - what newer programs expect of d3d11.dll, on Windows Vista, 7, 8 and 8.1.
 *
 * Making a device: feature levels and flags this Windows does not know are left out, step by step, when
 * Windows refuses the call because of them. What the program gets is Windows' own device and context, and the
 * level Windows reports.
 *
 * Nothing is wrapped and no newer interface is invented (one exception, for Unity alone: device1.c). A device is compared: ANGLE refuses a texture whose
 * GetDevice is not the device it was given (Renderer11::getD3DTextureInfo), Chromium ends its GPU
 * process then (d3d_image_backing.cc), and drivers' own libraries (NVAPI, NVENC) take only the real one.
 * And ID3D11Device1..5 / ID3D11DeviceContext1..4 are how a program asks what it may use. Where
 * Windows says E_NOINTERFACE there is no constant buffer offset, no fence, no NT handle to be
 * had, and programs have another way for that: Windows 7 and 8 gave them the same answer.
 * (ID3D11Multithread is ID3D10Multithread: Windows has it, on device and context, from Direct3D 11.1 on.)
 *
 * The DXGI objects a device leads to (IDXGIDevice::GetAdapter -> IDXGIAdapter::GetParent) are Windows' own
 * too; dxvx.dll adds to them what is new (src/dxvx/dxvx.c). */
#include "../common/vx.h"
#include <objbase.h>
#include <d3d11.h>
#include "device1.h"

#define D3D11_DLL L"d3d11.dll"
#define VX_DXGI_ERROR_NOT_FOUND   ((HRESULT)0x887A0002L)
#define VX_DXGI_ERROR_UNSUPPORTED ((HRESULT)0x887A0004L)

/* A function of dxvx.dll, which gives dxgi.dll its additions, whether the program has asked it for a factory or not */
static FARPROC of_dxvx(const char *name)
{
    static HMODULE volatile mod;
    if (!mod) {
        WCHAR p[MAX_PATH];
        UINT n = GetSystemDirectoryW(p, MAX_PATH - 16);
        HMODULE m = GetModuleHandleW(L"dxvx.dll");
        if (!m && n && n < MAX_PATH - 16) {
            p[n] = '\\';
            vx_wcscpyn(p + n + 1, L"dxvx.dll", MAX_PATH - n - 1);
            m = LoadLibraryExW(p, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
        }
        mod = m;                                    /* (dxvx.dll stays loaded) */
    }
    return mod ? GetProcAddress(mod, name) : NULL;
}
static void dxgi_ready(void)
{
    static void (WINAPI * volatile f)(void);
    if (!f) f = (void (WINAPI *)(void))(void *)of_dxvx("VxDxgiReady");
    if (f) f();
}

/* The one place that finds Direct3D 11's own functions (a backend would be put in here). */
static PFN_D3D11_CREATE_DEVICE_AND_SWAP_CHAIN d3d11_fn(void) { return D3D11CreateDeviceAndSwapChain; }

/* A graphics card without a driver of its own: from Windows 8 on Direct3D 11 works there too, in software
 * (WARP), so programs do not expect a PC without any. Vista and 7 have WARP and give it only to who asks for it.
 * Here D3D_DRIVER_TYPE_HARDWARE gets it as well, but only where no card gives a device, whatever the
 * feature level: a card that is too old for what the program asks says so, as on every Windows. An adapter
 * the program chose is never replaced. (src/dxvx, soft_adapter: the list of adapters of such a PC.)
 * VX_WARP_FALLBACK=1: whenever the card's device fails, 0: never. */
static BOOL software_instead(HRESULT hr, D3D_DRIVER_TYPE drv)
{
    WCHAR v[8] = {0};
    DWORD n = GetEnvironmentVariableW(L"VX_WARP_FALLBACK", v, 8);
    BOOL asked = n > 0 && v[0] != L'0';
    if ((hr != VX_DXGI_ERROR_UNSUPPORTED && hr != VX_DXGI_ERROR_NOT_FOUND) || drv != D3D_DRIVER_TYPE_HARDWARE || (n && !asked)) return FALSE;
#if VX_OS < 602
    if (!asked) {
        static const D3D_FEATURE_LEVEL any[] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0,
                                                 D3D_FEATURE_LEVEL_9_3, D3D_FEATURE_LEVEL_9_2, D3D_FEATURE_LEVEL_9_1 };
        asked = FAILED(d3d11_fn()(NULL, drv, NULL, 0, any, sizeof(any) / sizeof(any[0]), D3D11_SDK_VERSION, NULL, NULL, NULL, NULL, NULL));
    }
#endif
    if (asked) VX_TRACE("no Direct3D driver: Direct3D 11 in software (WARP)");
    return asked;
}

/* Flags of Direct3D 11.1. 11.0 does not know them (E_FAIL, measured on Vista and 7). DEBUGGABLE and
 * DISABLE_GPU_TIMEOUT change nothing a program sees; for VIDEO_SUPPORT it asks the device
 * (ID3D11VideoDevice), which answers for itself. */
#define NEWER_FLAGS (D3D11_CREATE_DEVICE_DEBUGGABLE | D3D11_CREATE_DEVICE_DISABLE_GPU_TIMEOUT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT)

/* the levels up to <top>, in the program's order; how many */
static UINT levels_to(const D3D_FEATURE_LEVEL *in, UINT n, D3D_FEATURE_LEVEL *out, UINT top)
{
    UINT i, k = 0;
    for (i = 0; i < n; i++) if ((UINT)in[i] <= top) out[k++] = in[i];
    return k;
}

VX_EXPORT HRESULT WINAPI vx_D3D11CreateDeviceAndSwapChain(IDXGIAdapter *adp, D3D_DRIVER_TYPE drv, HMODULE sw, UINT flags,
                                                          const D3D_FEATURE_LEVEL *lvls, UINT nlvls, UINT sdk,
                                                          const DXGI_SWAP_CHAIN_DESC *desc, IDXGISwapChain **sc,
                                                          ID3D11Device **dev, D3D_FEATURE_LEVEL *got, ID3D11DeviceContext **ctx)
{
    D3D_FEATURE_LEVEL buf[16];
    IDXGIAdapter *soft = NULL;
    UINT k;
    HRESULT hr;
    if (!vx_shim_off(VX_SHIM_NO_DXGI)) dxgi_ready();
    /* (a swap chain of the newer kinds: d3d11.dll makes it with IDXGIFactory::CreateSwapChain, src/dxvx) */
    for (;;) {
        hr = d3d11_fn()(adp, drv, sw, flags, lvls, nlvls, sdk, desc, sc, dev, got, ctx);
        if (SUCCEEDED(hr) || vx_shim_off(VX_SHIM_NO_DXGI)) break;
        /* "If you provide a D3D_FEATURE_LEVEL array that contains D3D_FEATURE_LEVEL_11_1 on a computer that doesn't
         * have the Direct3D 11.1 runtime installed, this function immediately fails with E_INVALIDARG";
         * the same for 12_0 and later before Windows 10 */
        if (hr == E_INVALIDARG && lvls && nlvls <= 16) {
            k = levels_to(lvls, nlvls, buf, D3D_FEATURE_LEVEL_11_1);
            if (k == nlvls) k = levels_to(lvls, nlvls, buf, D3D_FEATURE_LEVEL_11_0);
            if (k && k < nlvls) { lvls = buf; nlvls = k; continue; }
        }
#if VX_OS < 602
        if ((flags & NEWER_FLAGS) && (hr == E_FAIL || hr == E_INVALIDARG || hr == VX_DXGI_ERROR_UNSUPPORTED)) {
            VX_TRACE("D3D11CreateDevice: without the flags of Direct3D 11.1");
            flags &= ~NEWER_FLAGS;
            continue;
        }
#endif
        if (software_instead(hr, drv)) {
            HRESULT (WINAPI *software)(IDXGIAdapter **) = (HRESULT (WINAPI *)(IDXGIAdapter **))(void *)of_dxvx("VxDxgiSoftware");
            drv = D3D_DRIVER_TYPE_WARP;
            if (software && SUCCEEDED(software(&soft)) && soft) { adp = soft; drv = D3D_DRIVER_TYPE_UNKNOWN; }
            continue;
        }
        break;
    }
    if (soft) soft->lpVtbl->Release(soft);
#if VX_OS < 602
    if (SUCCEEDED(hr) && dev && *dev && !vx_shim_off(VX_SHIM_NO_DXGI)) device1_ready(*dev);
#endif
    return hr;
}

VX_EXPORT HRESULT WINAPI vx_D3D11CreateDevice(IDXGIAdapter *adp, D3D_DRIVER_TYPE drv, HMODULE sw, UINT flags,
                                              const D3D_FEATURE_LEVEL *lvls, UINT nlvls, UINT sdk,
                                              ID3D11Device **dev, D3D_FEATURE_LEVEL *got, ID3D11DeviceContext **ctx)
{
    return vx_D3D11CreateDeviceAndSwapChain(adp, drv, sw, flags, lvls, nlvls, sdk, NULL, NULL, dev, got, ctx);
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
