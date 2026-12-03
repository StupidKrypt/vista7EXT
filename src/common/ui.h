/* ui.h - what VistaExt's windows share: sizes, fonts, controls.
 *
 * Every position and size is given for a screen at 96 dpi (100%) and scaled
 * here, so a window looks the same at 125% or 150%. Text heights are measured
 * (ui_text_height), so a text never runs into what is below it. */
#ifndef VX_UI_H
#define VX_UI_H
#include "vx.h"
#include "dpi.h"

/* 96-dpi pixels -> this screen's pixels */
static int ui_px(int v) { return MulDiv(v, (int)system_dpi(), 96); }

/* Windows' message font, at <percent> of its size */
static HFONT ui_font(int percent, BOOL bold)
{
    NONCLIENTMETRICSW ncm;
    vx_memset(&ncm, 0, sizeof(ncm));
    ncm.cbSize = sizeof(ncm);
    SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0);
    ncm.lfMessageFont.lfHeight = MulDiv(ncm.lfMessageFont.lfHeight, percent, 100);
    if (bold) ncm.lfMessageFont.lfWeight = FW_BOLD;
    return CreateFontIndirectW(&ncm.lfMessageFont);
}

/* the height <text> needs in <width>; both in 96-dpi pixels */
static int ui_text_height(const WCHAR *text, HFONT font, int width)
{
    HDC dc = GetDC(NULL);
    RECT r = { 0, 0, ui_px(width), 0 };
    HGDIOBJ old = SelectObject(dc, font);
    DrawTextW(dc, text, -1, &r, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
    SelectObject(dc, old);
    ReleaseDC(NULL, dc);
    return MulDiv(r.bottom, 96, (int)system_dpi()) + 1;          /* (+1: never rounded down) */
}

/* Windows breaks a text between words only, so a longer word (a path, a
 * program's own message) would be cut at the edge: a line break goes into it
 * where <width> (96-dpi pixels) ends. <text> has room for cch characters. */
static void ui_break_words(WCHAR *text, int cch, HFONT font, int width)
{
    HDC dc = GetDC(NULL);
    HGDIOBJ old = SelectObject(dc, font);
    int i = 0, l, n, fit, len = (int)vx_wcslen(text);
    SIZE sz;
    while (text[i]) {
        for (l = 0; text[i + l] && text[i + l] != ' ' && text[i + l] != '\n'; l++) ;
        while (l > 1 && len + 1 < cch) {
            fit = l;
            if (!GetTextExtentExPointW(dc, text + i, l, ui_px(width), &fit, NULL, &sz) || fit >= l) break;
            if (fit < 1) fit = 1;
            for (n = len; n >= i + fit; n--) text[n + 1] = text[n];
            text[i + fit] = '\n';
            len++;
            i += fit + 1;
            l -= fit;
        }
        i += l;
        if (text[i]) i++;
    }
    SelectObject(dc, old);
    ReleaseDC(NULL, dc);
}

static HWND ui_add(HWND parent, const WCHAR *cls, const WCHAR *text, DWORD style, DWORD exstyle,
                   int x, int y, int w, int h, int id, HFONT font)
{
    HWND c = CreateWindowExW(exstyle, cls, text, WS_CHILD | style, ui_px(x), ui_px(y), ui_px(w), ui_px(h),
                             parent, (HMENU)(INT_PTR)id, GetModuleHandleW(NULL), NULL);
    SendMessageW(c, WM_SETFONT, (WPARAM)font, TRUE);
    return c;
}

static void ui_move(HWND c, int x, int y, int w, int h)
{
    SetWindowPos(c, NULL, ui_px(x), ui_px(y), ui_px(w), ui_px(h), SWP_NOZORDER | SWP_NOACTIVATE);
}

/* the screen without the taskbar */
static void ui_work_area(RECT *r)
{
    if (SystemParametersInfoW(SPI_GETWORKAREA, 0, r, 0) && r->bottom > r->top) return;
    SetRect(r, 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN));
}

/* the height a window's inside can have on this screen (96-dpi pixels) */
static int ui_room(HWND wnd)
{
    RECT a, r = { 0, 0, 100, 100 };
    ui_work_area(&a);
    AdjustWindowRectEx(&r, (DWORD)GetWindowLongW(wnd, GWL_STYLE), FALSE, (DWORD)GetWindowLongW(wnd, GWL_EXSTYLE));
    return MulDiv(a.bottom - a.top - (r.bottom - r.top - 100), 96, (int)system_dpi());
}

/* gives a window room for w x h (96-dpi pixels) inside its frame, and puts it
 * in the middle of the screen; its title bar is always on the screen */
static void ui_fit_and_center(HWND wnd, int w, int h)
{
    RECT a, r = { 0, 0, ui_px(w), ui_px(h) };
    AdjustWindowRectEx(&r, (DWORD)GetWindowLongW(wnd, GWL_STYLE), FALSE, (DWORD)GetWindowLongW(wnd, GWL_EXSTYLE));
    w = r.right - r.left;
    h = r.bottom - r.top;
    ui_work_area(&a);
    SetWindowPos(wnd, NULL, a.left + (a.right - a.left - w) / 2, a.bottom - a.top > h ? a.top + (a.bottom - a.top - h) / 2 : a.top,
                 w, h, SWP_NOZORDER | SWP_NOACTIVATE);
}

/* messages until the window is gone (Tab, Enter and Esc work as in a dialog) */
static void ui_run(HWND wnd)
{
    MSG m;
    while (GetMessageW(&m, NULL, 0, 0) > 0) {
        if (IsDialogMessageW(wnd, &m)) continue;
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
}
#endif
