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
    static HMODULE volatile mod;
    HMODULE m = mod;
    if (!m) {
        m = GetModuleHandleW(L"dwmapi.dll");
        if (!m) m = LoadLibraryW(L"dwmapi.dll");
        if (m) mod = m;
    }
    return m;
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
    return attr == 13 || attr == 14 || attr == 19 || attr == 20 || (attr >= 33 && attr <= 38);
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
        VX_TRACE("DwmSetWindowAttribute: absorbed modern attr");
        if (attr == 13 && pv && cb >= sizeof(BOOL))
            ShowWindowAsync(w, *(const BOOL *)pv ? SW_HIDE : SW_SHOWNA);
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
        if (attr == 14 && cb >= sizeof(DWORD)) *(DWORD *)pv = IsWindowVisible(w) ? 0 : 1;
        else if (attr == 37 && cb >= sizeof(UINT)) *(UINT *)pv = (UINT)GetSystemMetrics(SM_CXSIZEFRAME);
        VX_TRACE("DwmGetWindowAttribute: emulated modern attr");
        return S_OK;
    }
    return hr;
}
