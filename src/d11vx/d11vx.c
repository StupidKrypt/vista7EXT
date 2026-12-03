/* d11vx.dll - d3d11 companion for Windows Vista, 7 and 8. Added, from newer
 * Windows: CreateDirect3D11DeviceFromDXGIDevice and
 * CreateDirect3D11SurfaceFromDXGISurface. They wrap a Direct3D 11 object for
 * Windows.Graphics.Capture and other Windows Runtime parts that none of these
 * Windows has, so they say "not implemented"; a program that gets that far
 * then uses its other way. But it loads: Discord's voice module imports the
 * first. Microsoft Learn: windows.graphics.directx.direct3d11.interop.h (an
 * HRESULT error code on failure). Everything else is forwarded to d3d11.
 *
 * Vista has d3d11.dll only with its Platform Update. Without it this DLL must
 * be missing too (a program that looks for Direct3D 11 takes another way
 * then): it imports d3d11 itself, so it does not load either. */
#include "../common/vx.h"

#define D3D11 L"d3d11.dll"

HRESULT WINAPI D3D11CreateDevice(void *, int, HMODULE, UINT, const void *, UINT, UINT, void **, void *, void **);
void *const vx_needs_d3d11[] __attribute__((used)) = { (void *)D3D11CreateDevice };

VX_EXPORT HRESULT WINAPI vx_CreateDirect3D11DeviceFromDXGIDevice(void *dxgi, void **out)
{
    VX_NATIVE_UPDATE(D3D11, CreateDirect3D11DeviceFromDXGIDevice, HRESULT, (void *dxgi, void **out), (dxgi, out));
    if (!out) return E_POINTER;
    *out = NULL;
    return dxgi ? E_NOTIMPL : E_INVALIDARG;
}

VX_EXPORT HRESULT WINAPI vx_CreateDirect3D11SurfaceFromDXGISurface(void *dxgi, void **out)
{
    VX_NATIVE_UPDATE(D3D11, CreateDirect3D11SurfaceFromDXGISurface, HRESULT, (void *dxgi, void **out), (dxgi, out));
    if (!out) return E_POINTER;
    *out = NULL;
    return dxgi ? E_NOTIMPL : E_INVALIDARG;
}

BOOL WINAPI DllMainCRTStartup(HINSTANCE h, DWORD r, LPVOID p)
{
    if (r == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(h);
        vx_pin((void *)DllMainCRTStartup);
        (void)*(void *const volatile *)vx_needs_d3d11;      /* keeps the import above */
    }
    return TRUE;
}
