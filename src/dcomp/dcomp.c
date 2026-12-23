/* dcvx.dll - dcomp.dll (DirectComposition) for Vista, 7, 8 and 8.1.
 *
 * - Vista and 7 have none. DCompositionCreateDevice gives VistaExt's own device
 *   of version 1, which shows one composition swap chain per window (tree.c).
 * - 8 and 8.1 have one: DCompositionCreateDevice and DCompositionCreateSurfaceHandle
 *   are Windows' own, on 8.1 DCompositionCreateDevice2 as well.
 * - The interfaces of newer Windows (IDCompositionDesktopDevice with
 *   IDCompositionDevice3 behind it, which Chromium wants) are refused with
 *   E_ACCESSDENIED: denied() says why with that.
 * - Windows 10's and 11's compositor clock, statistics and mouse wheel functions. */
#include "../common/vx.h"
#include <objbase.h>
#include <dcomp.h>
#if VX_OS < 602
#include "tree.h"
#endif

#ifndef VX_DXGI_ERROR_UNSUPPORTED
#define VX_DXGI_ERROR_UNSUPPORTED ((HRESULT)0x887A0004L)
#endif

static const GUID g_dc_iid_unk    = { 0x00000000, 0x0000, 0x0000, { 0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
static const GUID g_dc_iid_dev1   = { 0xc37ea93a, 0xe7aa, 0x450d, { 0xb1, 0x6f, 0x97, 0x46, 0xcb, 0x04, 0x07, 0xf3 } };

static HRESULT none(void **out)
{
    if (out) *out = NULL;
    VX_TRACE("DirectComposition asked for: not on this Windows");
    return VX_DXGI_ERROR_UNSUPPORTED;
}

/* A device of a version this Windows does not have. E_ACCESSDENIED is what a program
 * gets on newer Windows where DirectComposition cannot be used, as in a service
 * (dcomp.dll turns the kernel's STATUS_ACCESS_DENIED into it), so programs can
 * take it: Chromium goes on without DirectComposition, and from version 159
 * ends its GPU process on every other error (ui/gl/direct_composition_support.cc,
 * TryInitializeDirectComposition). */
static HRESULT denied(void **out)
{
    if (out) *out = NULL;
    VX_TRACE("a newer DirectComposition device asked for: not on this Windows (E_ACCESSDENIED)");
    return E_ACCESSDENIED;
}

/* version 1, which every Windows has now: its own, or VistaExt's */
static HRESULT device1(IUnknown *rendering, REFIID iid, void **dev)
{
#if VX_OS < 602
    return tree_device(rendering, iid, dev);
#else
    typedef HRESULT (WINAPI *fn_t)(IUnknown *, REFIID, void **);
    fn_t fn = (fn_t)(void *)vx_native(L"dcomp.dll", "DCompositionCreateDevice");
    IUnknown *dxgi = NULL;
    HRESULT hr;
    /* (the newer functions take any DirectX device, this one only an IDXGIDevice) */
    static const GUID iid_dxgi = { 0x54ec77fa, 0x1377, 0x44e6, { 0x8c, 0x32, 0x88, 0xfd, 0x5f, 0x44, 0xc8, 0x4c } };
    if (!fn) return none(dev);
    if (rendering && FAILED(rendering->lpVtbl->QueryInterface(rendering, &iid_dxgi, (void **)&dxgi))) return none(dev);
    hr = fn(dxgi, iid, dev);
    if (dxgi) dxgi->lpVtbl->Release(dxgi);
    return hr;
#endif
}
static BOOL version1(REFIID iid) { return IsEqualGUID(iid, &g_dc_iid_unk) || IsEqualGUID(iid, &g_dc_iid_dev1); }

#if VX_OS < 602
VX_EXPORT HRESULT WINAPI vx_DCompositionCreateDevice(IUnknown *dxgi, REFIID iid, void **dev)
{
    if (!dev) return E_INVALIDARG;
    *dev = NULL;
    return version1(iid) ? device1(dxgi, iid, dev) : E_NOINTERFACE;       /* (as Windows 8.0 answers) */
}

VX_EXPORT HRESULT WINAPI vx_DCompositionCreateSurfaceHandle(DWORD access, SECURITY_ATTRIBUTES *sa, HANDLE *h)
{
    return none((void **)h);
}
#endif

VX_EXPORT HRESULT WINAPI vx_DCompositionCreateDevice2(IUnknown *rendering, REFIID iid, void **dev)
{
#if VX_OS >= 602
    VX_NATIVE_UPDATE(L"dcomp.dll", DCompositionCreateDevice2, HRESULT, (IUnknown *r, REFIID i, void **d), (rendering, iid, dev));
#endif
    if (!dev) return E_INVALIDARG;
    return version1(iid) ? device1(rendering, iid, dev) : denied(dev);
}

/* (8.1's IDCompositionDesktopDevice is not given out here: who calls this function has
 * IDCompositionDevice3 behind it on every Windows that has the function, and
 * 8.1 has not) */
VX_EXPORT HRESULT WINAPI vx_DCompositionCreateDevice3(IUnknown *rendering, REFIID iid, void **dev)
{
#if VX_OS >= 602
    VX_NATIVE_UPDATE(L"dcomp.dll", DCompositionCreateDevice3, HRESULT, (IUnknown *r, REFIID i, void **d), (rendering, iid, dev));
#endif
    if (!dev) return E_INVALIDARG;
    return version1(iid) ? device1(rendering, iid, dev) : denied(dev);
}

VX_EXPORT HRESULT WINAPI vx_DCompositionAttachMouseWheelToHwnd(IUnknown *visual, HWND w, BOOL on)
{
#if VX_OS >= 602
    VX_NATIVE_UPDATE(L"dcomp.dll", DCompositionAttachMouseWheelToHwnd, HRESULT, (IUnknown *v, HWND h, BOOL b), (visual, w, on));
#endif
    return none(NULL);
}

VX_EXPORT HRESULT WINAPI vx_DCompositionAttachMouseDragToHwnd(IUnknown *visual, HWND w, BOOL on)
{
#if VX_OS >= 602
    VX_NATIVE_UPDATE(L"dcomp.dll", DCompositionAttachMouseDragToHwnd, HRESULT, (IUnknown *v, HWND h, BOOL b), (visual, w, on));
#endif
    return none(NULL);
}

VX_EXPORT HRESULT WINAPI vx_DCompositionCreateSynchronizationObject(PVOID *sync)
{
    VX_TRACE("DCompositionCreateSynchronizationObject");
    return none(sync);
}

VX_EXPORT DWORD WINAPI vx_DCompositionWaitForCompositorClock(UINT count, const HANDLE *handles, DWORD timeout)
{
    DWORD cap = timeout < 16 ? timeout : 16;
    VX_TRACE("DCompositionWaitForCompositorClock");
    if (count && !handles) { SetLastError(ERROR_INVALID_PARAMETER); return WAIT_FAILED; }
    if (!count || !handles) { Sleep(cap); return timeout < 16 ? WAIT_TIMEOUT : WAIT_OBJECT_0; }
    {
        DWORD r = WaitForMultipleObjects(count, handles, FALSE, cap);
        if (r == WAIT_TIMEOUT) return timeout < 16 ? WAIT_TIMEOUT : (WAIT_OBJECT_0 + count);
        return r;
    }
}

VX_EXPORT HRESULT WINAPI vx_DCompositionGetFrameId(int type, ULONGLONG *id)
{
    VX_TRACE("DCompositionGetFrameId");
    if (!id) return E_POINTER;
    *id = 0;
    return VX_DXGI_ERROR_UNSUPPORTED;
}

VX_EXPORT HRESULT WINAPI vx_DCompositionGetStatistics(ULONGLONG id, PVOID stats, UINT max_t, PVOID targets, UINT *actual)
{
    VX_TRACE("DCompositionGetStatistics");
    if (actual) *actual = 0;
    return VX_DXGI_ERROR_UNSUPPORTED;
}

VX_EXPORT HRESULT WINAPI vx_DCompositionGetTargetStatistics(ULONGLONG id, const PVOID target, PVOID stats)
{
    VX_TRACE("DCompositionGetTargetStatistics");
    return VX_DXGI_ERROR_UNSUPPORTED;
}

VX_EXPORT HRESULT WINAPI vx_DCompositionBoostCompositorClock(BOOL boost)
{
    VX_TRACE("DCompositionBoostCompositorClock");
    return S_OK;
}
