/* dcomp.dll for Windows Vista and 7, which have no DirectComposition (it came
 * with Windows 8). Programs with a page in WebView2 or windows of their own
 * drawing import it directly (Zoom); without the DLL they cannot start at all.
 * Every function here fails cleanly, as they do when the desktop is not
 * composed: no device, so the program draws without it. Nothing is pretended.
 * Microsoft Learn, "DirectComposition functions" (dcomp.h). */
#include "../common/vx.h"
#include <objbase.h>

static HRESULT none(void **out)
{
    if (out) *out = NULL;
    VX_TRACE("DirectComposition asked for: not on this Windows");
    return (HRESULT)0x887A0004L;                /* DXGI_ERROR_UNSUPPORTED */
}

VX_EXPORT HRESULT WINAPI vx_DCompositionCreateDevice(IUnknown *dxgi, REFIID iid, void **dev) { return none(dev); }
VX_EXPORT HRESULT WINAPI vx_DCompositionCreateDevice2(IUnknown *rendering, REFIID iid, void **dev) { return none(dev); }
VX_EXPORT HRESULT WINAPI vx_DCompositionCreateDevice3(IUnknown *rendering, REFIID iid, void **dev) { return none(dev); }
VX_EXPORT HRESULT WINAPI vx_DCompositionCreateSurfaceHandle(DWORD access, SECURITY_ATTRIBUTES *sa, HANDLE *h) { return none((void **)h); }
VX_EXPORT HRESULT WINAPI vx_DCompositionAttachMouseWheelToHwnd(IUnknown *visual, HWND w, BOOL on) { return none(NULL); }
VX_EXPORT HRESULT WINAPI vx_DCompositionAttachMouseDragToHwnd(IUnknown *visual, HWND w, BOOL on) { return none(NULL); }

BOOL WINAPI DllMainCRTStartup(HINSTANCE h, DWORD r, LPVOID p)
{
    if (r == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(h);
        vx_pin((void *)DllMainCRTStartup);
    }
    return TRUE;
}
