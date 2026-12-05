/* dwmvx.dll - dwmapi companion for Windows Vista: three functions of Windows 7's.
 *
 * They give the taskbar pictures of a program's own tabs. Vista's taskbar has no
 * such thing, so they say what Windows 7 says without Aero, and programs do
 * without. (Qt's "Windows extras" import them: without them the EA app and others
 * do not start.)
 *
 * Microsoft Learn: DwmInvalidateIconicBitmaps, DwmSetIconicThumbnail,
 * DwmSetIconicLivePreviewBitmap. */
#include "../common/vx.h"

#ifndef DWM_E_COMPOSITIONDISABLED
#define DWM_E_COMPOSITIONDISABLED ((HRESULT)0x80263001L)
#endif

VX_EXPORT HRESULT WINAPI vx_DwmInvalidateIconicBitmaps(HWND w)
{
    VX_TRACE("DwmInvalidateIconicBitmaps");
    return IsWindow(w) ? DWM_E_COMPOSITIONDISABLED : E_INVALIDARG;
}

VX_EXPORT HRESULT WINAPI vx_DwmSetIconicThumbnail(HWND w, HBITMAP bmp, DWORD flags)
{
    VX_TRACE("DwmSetIconicThumbnail");
    return IsWindow(w) ? DWM_E_COMPOSITIONDISABLED : E_INVALIDARG;
}

VX_EXPORT HRESULT WINAPI vx_DwmSetIconicLivePreviewBitmap(HWND w, HBITMAP bmp, POINT *client, DWORD flags)
{
    VX_TRACE("DwmSetIconicLivePreviewBitmap");
    return IsWindow(w) ? DWM_E_COMPOSITIONDISABLED : E_INVALIDARG;
}
