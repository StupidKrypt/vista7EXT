/* dwmvx.dll - dwmapi companion for Windows Vista, 7, 8 and 8.1.
 *
 * - Vista: adds Windows 7's iconic thumbnail/preview APIs returning
 *   DWM_E_COMPOSITIONDISABLED cleanly (validated against HWND and HBITMAP).
 * - Vista, 7, 8, 8.1: wraps DwmSetWindowAttribute and DwmGetWindowAttribute
 *   so Windows 10/11 attributes (DWMWA_CLOAK, DWMWA_USE_IMMERSIVE_DARK_MODE 19/20,
 *   DWMWA_WINDOW_CORNER_PREFERENCE 33, BORDER/CAPTION/TEXT colors 34-36,
 *   VISIBLE_FRAME_BORDER_THICKNESS 37, SYSTEMBACKDROP_TYPE 38) succeed instead
 *   of failing with E_INVALIDARG / E_NOTIMPL. */
#include "../common/vx.h"
#include <dwmapi.h>

#ifndef DWM_E_COMPOSITIONDISABLED
#define DWM_E_COMPOSITIONDISABLED ((HRESULT)0x80263001L)
#endif

static HMODULE real_dwmapi(void)
{
    static volatile LONG state;
    static HMODULE mod;
    if (state != 2) {
        if (InterlockedCompareExchange(&state, 1, 0) == 0) {
            WCHAR p[MAX_PATH];
            UINT n = GetSystemDirectoryW(p, MAX_PATH - 16);
            HMODULE m = GetModuleHandleW(L"dwmapi.dll");
            if (!m && n && n < MAX_PATH - 16) {
                p[n] = '\\';
                vx_wcscpyn(p + n + 1, L"dwmapi.dll", MAX_PATH - n - 1);
                m = LoadLibraryExW(p, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
            }
            mod = m;
            InterlockedExchange(&state, 2);
        } else {
            while (state != 2) Sleep(0);
        }
    }
    return mod;
}

#if VX_OS < 601
VX_EXPORT HRESULT WINAPI vx_DwmInvalidateIconicBitmaps(HWND w)
{
    VX_TRACE("DwmInvalidateIconicBitmaps");
    return IsWindow(w) ? DWM_E_COMPOSITIONDISABLED : E_INVALIDARG;
}

VX_EXPORT HRESULT WINAPI vx_DwmSetIconicThumbnail(HWND w, HBITMAP bmp, DWORD flags)
{
    VX_TRACE("DwmSetIconicThumbnail");
    if (!IsWindow(w) || !bmp || (flags & ~1U)) return E_INVALIDARG;
    return DWM_E_COMPOSITIONDISABLED;
}

VX_EXPORT HRESULT WINAPI vx_DwmSetIconicLivePreviewBitmap(HWND w, HBITMAP bmp, POINT *client, DWORD flags)
{
    VX_TRACE("DwmSetIconicLivePreviewBitmap");
    if (!IsWindow(w) || !bmp || (flags & ~1U)) return E_INVALIDARG;
    return DWM_E_COMPOSITIONDISABLED;
}
#endif

static BOOL is_modern_dwm_attr(DWORD attr)
{
    return (attr >= 13 && attr <= 17) || attr == 19 || attr == 20 || (attr >= 33 && attr <= 38) || attr == 1029;
}

VX_EXPORT HRESULT WINAPI vx_DwmSetWindowAttribute(HWND w, DWORD attr, LPCVOID pv, DWORD cb)
{
    typedef HRESULT (WINAPI *fn_t)(HWND, DWORD, LPCVOID, DWORD);
    HMODULE m = real_dwmapi();
    fn_t fn = m ? (fn_t)GetProcAddress(m, "DwmSetWindowAttribute") : NULL;
    HRESULT hr;
    if (!IsWindow(w)) return E_HANDLE;
    if (!pv && cb) return E_INVALIDARG;
    hr = fn ? fn(w, attr, pv, cb) : E_NOTIMPL;
    if (FAILED(hr) && is_modern_dwm_attr(attr)) {
        /* Absorb Win8+/10+ cosmetic/cloaking attributes without mutating WS_VISIBLE
         * (ShowWindowAsync on DWMWA_CLOAK stalls Chromium/Electron/Qt rendering). */
        VX_TRACE("DwmSetWindowAttribute: absorbed modern attr");
        return S_OK;
    }
    return hr;
}

VX_EXPORT HRESULT WINAPI vx_DwmGetWindowAttribute(HWND w, DWORD attr, PVOID pv, DWORD cb)
{
    typedef HRESULT (WINAPI *fn_t)(HWND, DWORD, PVOID, DWORD);
    HMODULE m = real_dwmapi();
    fn_t fn = m ? (fn_t)GetProcAddress(m, "DwmGetWindowAttribute") : NULL;
    HRESULT hr;
    if (!IsWindow(w)) return E_HANDLE;
    if (!pv || !cb) return E_INVALIDARG;
    hr = fn ? fn(w, attr, pv, cb) : E_NOTIMPL;
    if (FAILED(hr) && is_modern_dwm_attr(attr)) {
        ZeroMemory(pv, cb);
        /* Ordinary hidden windows are NOT cloaked (DWMWA_CLOAKED = 0); reporting 1 breaks Electron/OBS/Qt. */
        if (attr == 37 && cb >= sizeof(UINT)) *(UINT *)pv = (UINT)GetSystemMetrics(SM_CXSIZEFRAME);
        VX_TRACE("DwmGetWindowAttribute: emulated modern attr");
        return S_OK;
    }
    return hr;
}
