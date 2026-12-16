/* shcore.dll for Vista and 7, which have none: the DPI functions of Windows
 * 8.1. The stream and registry helpers are forwarded to shlwapi (see the
 * generated .def). On Windows 8.0, whose own shcore.dll lacks the DPI
 * functions, this adds them and forwards the rest to it. On 8.1 (same build)
 * Windows' own answer. */
#include "../common/vx.h"
#include "../common/dpi.h"

#if VX_OS >= 602
#define OWN(name, rettype, params, args) VX_NATIVE_UPDATE(L"shcore.dll", name, rettype, params, args)
#else
#define OWN(name, rettype, params, args) VX_TRACE(#name)
#endif

static volatile LONG g_dpi_awareness = -1; /* -1 unset; 0 unaware, 1 system, 2 pm, 3 pmv2 */

static int current_awareness(void)
{
    LONG v = g_dpi_awareness;
    if (v >= 0) return (int)v;
    return IsProcessDPIAware() ? 1 : 0;
}

VX_EXPORT HRESULT WINAPI vx_GetDpiForMonitor(HMONITOR m, int type, UINT *x, UINT *y)
{
    MONITORINFO mi;
    OWN(GetDpiForMonitor, HRESULT, (HMONITOR m, int type, UINT *x, UINT *y), (m, type, x, y));
    if (!x || !y || type < 0 || type > 2) return E_INVALIDARG;
    mi.cbSize = sizeof(mi);
    if (!m || !GetMonitorInfoW(m, &mi)) return E_INVALIDARG;
    *x = *y = current_awareness() == 0 ? 96 : system_dpi();
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_SetProcessDpiAwareness(int v)
{
    LONG prev;
    OWN(SetProcessDpiAwareness, HRESULT, (int v), (v));
    if (v < 0 || v > 2) return E_INVALIDARG;
    if (g_dpi_awareness >= 0) return E_ACCESSDENIED;
    if (IsProcessDPIAware() && v == 0) return E_ACCESSDENIED;
    prev = InterlockedCompareExchange(&g_dpi_awareness, v, -1);
    if (prev >= 0) return E_ACCESSDENIED;
    if (v) SetProcessDPIAware();
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_GetProcessDpiAwareness(HANDLE p, int *v)
{
    OWN(GetProcessDpiAwareness, HRESULT, (HANDLE p, int *v), (p, v));
    if (!v) return E_INVALIDARG;
    *v = current_awareness();
    return S_OK;
}

static int scale_factor(void)
{
    static const int f[] = { 100, 120, 125, 140, 150, 160, 175, 180, 200, 225, 250, 300, 350, 400, 450, 500 };
    int want = MulDiv(system_dpi(), 100, 96), best = 100, i;
    for (i = 0; i < 16; i++) {
        int d1 = f[i] - want, d2 = best - want;
        if ((d1 < 0 ? -d1 : d1) < (d2 < 0 ? -d2 : d2)) best = f[i];
    }
    return best;
}

VX_EXPORT HRESULT WINAPI vx_GetScaleFactorForMonitor(HMONITOR m, int *s)
{
    OWN(GetScaleFactorForMonitor, HRESULT, (HMONITOR m, int *s), (m, s));
    if (!s) return E_INVALIDARG;
    *s = scale_factor();
    return S_OK;
}
VX_EXPORT UINT WINAPI vx_GetDpiForShellUIComponent(int c)
{
    OWN(GetDpiForShellUIComponent, UINT, (int c), (c));
    return system_dpi();
}
VX_EXPORT HRESULT WINAPI vx_RegisterScaleChangeEvent(HANDLE ev, DWORD_PTR *cookie)
{
    OWN(RegisterScaleChangeEvent, HRESULT, (HANDLE ev, DWORD_PTR *cookie), (ev, cookie));
    if (cookie) *cookie = 0;
    return E_NOTIMPL;
}
VX_EXPORT HRESULT WINAPI vx_UnregisterScaleChangeEvent(DWORD_PTR cookie)
{
    OWN(UnregisterScaleChangeEvent, HRESULT, (DWORD_PTR cookie), (cookie));
    return E_NOTIMPL;
}
#if VX_OS < 602   /* Windows 8.0 has these (third_party/winexports/shcore.txt) */
VX_EXPORT int WINAPI vx_GetScaleFactorForDevice(int dev) { VX_TRACE("GetScaleFactorForDevice"); return scale_factor(); }
VX_EXPORT HRESULT WINAPI vx_RegisterScaleChangeNotifications(int dev, HWND h, UINT msg, DWORD *cookie) { VX_TRACE("RegisterScaleChangeNotifications"); if (cookie) *cookie = 0; return E_NOTIMPL; }
VX_EXPORT HRESULT WINAPI vx_RevokeScaleChangeNotifications(int dev, DWORD cookie) { VX_TRACE("RevokeScaleChangeNotifications"); return E_NOTIMPL; }
#endif
