/* shcore.dll for Vista and 7, which have none: the DPI functions of Windows
 * 8.1. The stream and registry helpers are forwarded to shlwapi (see the
 * generated .def). On Windows 8.0, whose own shcore.dll lacks the DPI
 * functions, this adds them and forwards the rest to it. On 8.1 (same build)
 * Windows' own answer. */
#include "../common/vx.h"
#include <unknwn.h>
#include "../common/dpi.h"

#if VX_OS >= 602
#define OWN(name, rettype, params, args) VX_NATIVE_UPDATE(L"shcore.dll", name, rettype, params, args)
#else
#define OWN(name, rettype, params, args) VX_TRACE(#name)
#endif

/* The process's DPI awareness is kept in one place, uservx (user32's functions set it
 * too: SetProcessDpiAwarenessContext). A user32 function by its companion: */
static FARPROC uvx_sym(const char *name)
{
    HMODULE u = GetModuleHandleW(L"uservx.dll");
    if (!u) u = LoadLibraryW(L"uservx.dll");
    return u ? GetProcAddress(u, name) : NULL;
}

static BOOL get_awareness(HANDLE p, int *v)
{
    BOOL (WINAPI *get)(HANDLE, int *) = (BOOL (WINAPI *)(HANDLE, int *))(void *)uvx_sym("GetProcessDpiAwarenessInternal");
    if (get) return get(p, v);
    *v = IsProcessDPIAware() ? 1 : 0;
    return TRUE;
}

static int current_awareness(void)
{
    int v;
    return get_awareness(GetCurrentProcess(), &v) ? v : 0;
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
    BOOL (WINAPI *set)(int);
    OWN(SetProcessDpiAwareness, HRESULT, (int v), (v));
    if (v < 0 || v > 2) return E_INVALIDARG;
    if ((set = (BOOL (WINAPI *)(int))(void *)uvx_sym("SetProcessDpiAwarenessInternal")))
        return set(v) ? S_OK : HRESULT_FROM_WIN32(GetLastError());
    if (IsProcessDPIAware() && v == 0) return E_ACCESSDENIED;
    if (v) SetProcessDPIAware();
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_GetProcessDpiAwareness(HANDLE p, int *v)
{
    OWN(GetProcessDpiAwareness, HRESULT, (HANDLE p, int *v), (p, v));
    if (!v) return E_INVALIDARG;
    return get_awareness(p ? p : GetCurrentProcess(), v) ? S_OK : HRESULT_FROM_WIN32(GetLastError());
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

VX_EXPORT HRESULT WINAPI vx_CreateStreamOverRandomAccessStream(IUnknown *ras, REFIID riid, void **ppv)
{
    VX_TRACE("CreateStreamOverRandomAccessStream");
    (void)ras; (void)riid;
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    return E_NOTIMPL;
}
#endif

/* Windows 10 feature-staging APIs imported directly from shcore.dll by Firefox,
 * Thunderbird, Edge, and Windows App SDK (delegate to kernelvx/staging.c). */
static FARPROC kvx_sym(const char *name)
{
    HMODULE k = GetModuleHandleW(L"kernelvx.dll");
    if (!k) k = LoadLibraryW(L"kernelvx.dll");
    return k ? GetProcAddress(k, name) : NULL;
}

VX_EXPORT int WINAPI vx_GetFeatureEnabledState(UINT32 id, int ct)
{
    typedef int (WINAPI *fn_t)(UINT32, int);
    fn_t f = (fn_t)(void *)kvx_sym("GetFeatureEnabledState");
    return f ? f(id, ct) : 0;
}
VX_EXPORT UINT32 WINAPI vx_GetFeatureVariant(UINT32 id, int ct, UINT32 *payload, BOOL *has_payload)
{
    typedef UINT32 (WINAPI *fn_t)(UINT32, int, UINT32 *, BOOL *);
    fn_t f = (fn_t)(void *)kvx_sym("GetFeatureVariant");
    if (f) return f(id, ct, payload, has_payload);
    if (payload) *payload = 0;
    if (has_payload) *has_payload = FALSE;
    return 0;
}
VX_EXPORT void WINAPI vx_RecordFeatureUsage(UINT32 id, UINT32 kind, UINT32 count, const char *ctx)
{
    typedef void (WINAPI *fn_t)(UINT32, UINT32, UINT32, const char *);
    fn_t f = (fn_t)(void *)kvx_sym("RecordFeatureUsage");
    if (f) f(id, kind, count, ctx);
}
VX_EXPORT void WINAPI vx_RecordFeatureError(UINT32 id, const void *err)
{
    typedef void (WINAPI *fn_t)(UINT32, const void *);
    fn_t f = (fn_t)(void *)kvx_sym("RecordFeatureError");
    if (f) f(id, err);
}
VX_EXPORT void WINAPI vx_SubscribeFeatureStateChangeNotification(PVOID *sub, PVOID cb, PVOID ctx)
{
    typedef void (WINAPI *fn_t)(PVOID *, PVOID, PVOID);
    fn_t f = (fn_t)(void *)kvx_sym("SubscribeFeatureStateChangeNotification");
    if (f) f(sub, cb, ctx);
    else if (sub) *sub = NULL;
}
VX_EXPORT void WINAPI vx_UnsubscribeFeatureStateChangeNotification(PVOID sub)
{
    typedef void (WINAPI *fn_t)(PVOID);
    fn_t f = (fn_t)(void *)kvx_sym("UnsubscribeFeatureStateChangeNotification");
    if (f) f(sub);
}

#if VX_OS < 602
/* the object that keeps the process alive: shell32's SHSetInstanceExplorer, renamed */
VX_EXPORT void WINAPI vx_SetProcessReference(IUnknown *unk)
{
    void (WINAPI *p)(IUnknown *) = (void *)vx_native(L"shell32.dll", "SHSetInstanceExplorer");
    VX_TRACE("SetProcessReference");
    if (p) p(unk);
}
VX_EXPORT HRESULT WINAPI vx_GetProcessReference(IUnknown **unk)
{
    HRESULT (WINAPI *p)(IUnknown **) = (void *)vx_native(L"shell32.dll", "SHGetInstanceExplorer");
    VX_TRACE("GetProcessReference");
    if (!unk) return E_POINTER;
    *unk = NULL;
    return p ? p(unk) : E_FAIL;
}
#endif
