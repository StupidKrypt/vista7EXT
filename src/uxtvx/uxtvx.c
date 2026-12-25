/* uxtvx.dll - uxtheme companion for Windows Vista, 7 and 8.
 *
 * Adds OpenThemeDataForDpi (Windows 10 1703, uxtheme.h), imported by modern
 * Chromium, Electron, Qt 6, and WinUI/desktop apps. Forwards to System32's
 * uxtheme!OpenThemeData; Windows 10 dark-mode ordinal probes (#104, #132-#139)
 * are already safely intercepted in kernelvx/modules.c so Vista/7/8's own
 * exports at those ordinals are preserved intact. */
#include "../common/vx.h"
#include <uxtheme.h>

static HMODULE g_ux;
static INIT_ONCE g_ux_once = INIT_ONCE_STATIC_INIT;

static BOOL CALLBACK load_ux(PINIT_ONCE once, PVOID p, PVOID *ctx)
{
    WCHAR path[MAX_PATH];
    UINT n = GetSystemDirectoryW(path, MAX_PATH);
    if (n && n < MAX_PATH - 16) {
        vx_wcscatn(path, L"\\uxtheme.dll", MAX_PATH);
        g_ux = LoadLibraryW(path);
    }
    return TRUE;
}

static FARPROC ux_proc(const char *name)
{
    InitOnceExecuteOnce(&g_ux_once, load_ux, NULL, NULL);
    return g_ux ? GetProcAddress(g_ux, name) : NULL;
}

VX_EXPORT HTHEME WINAPI vx_OpenThemeDataForDpi(HWND hwnd, LPCWSTR cls, UINT dpi)
{
    typedef HTHEME (WINAPI *open_dpi_fn)(HWND, LPCWSTR, UINT);
    typedef HTHEME (WINAPI *open_fn)(HWND, LPCWSTR);
    static open_dpi_fn volatile p_dpi;
    static open_fn volatile p_open;
    static volatile LONG looked;
    if (!looked) {
        p_dpi = (open_dpi_fn)(void *)ux_proc("OpenThemeDataForDpi");
        p_open = (open_fn)(void *)ux_proc("OpenThemeData");
        looked = 1;
    }
    if (p_dpi) return p_dpi(hwnd, cls, dpi);
    VX_TRACE("OpenThemeDataForDpi -> OpenThemeData");
    return p_open ? p_open(hwnd, cls) : NULL;
}

#if VX_OS < 601
/* Windows 7 panning feedback APIs (missing on Vista). */
VX_EXPORT BOOL WINAPI vx_BeginPanningFeedback(HWND hwnd) { (void)hwnd; return FALSE; }
VX_EXPORT BOOL WINAPI vx_UpdatePanningFeedback(HWND hwnd, LONG x, LONG y, BOOL inertia) { (void)hwnd; (void)x; (void)y; (void)inertia; return FALSE; }
VX_EXPORT BOOL WINAPI vx_EndPanningFeedback(HWND hwnd, BOOL animate) { (void)hwnd; (void)animate; return FALSE; }
#endif

#if VX_OS < 602
/* Animations are part of a visual style since Windows 8. A style of Vista or 7 has none
 * under any number: "not found". */
static HRESULT no_animation(HTHEME theme, DWORD *size)
{
    if (!theme) return E_HANDLE;
    if (size) *size = 0;
    return HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
}
VX_EXPORT HRESULT WINAPI vx_GetThemeAnimationProperty(HTHEME theme, int story, int target, int prop, void *out, DWORD cb, DWORD *size) { VX_TRACE("GetThemeAnimationProperty"); return no_animation(theme, size); }
VX_EXPORT HRESULT WINAPI vx_GetThemeAnimationTransform(HTHEME theme, int story, int target, DWORD index, void *out, DWORD cb, DWORD *size) { VX_TRACE("GetThemeAnimationTransform"); return no_animation(theme, size); }
VX_EXPORT HRESULT WINAPI vx_GetThemeTimingFunction(HTHEME theme, int which, void *out, DWORD cb, DWORD *size) { VX_TRACE("GetThemeTimingFunction"); return no_animation(theme, size); }
#endif
