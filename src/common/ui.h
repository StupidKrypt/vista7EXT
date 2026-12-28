/* ui.h - what VistaExt's windows share: sizes, fonts, controls.
 *
 * Every position and size is given for a screen at 96 dpi (100%) and scaled
 * here, so a window looks the same at 125% or 150%. Text heights are measured
 * (ui_text_height), so a text never runs into what is below it. */
#ifndef VX_UI_H
#define VX_UI_H
#include "vx.h"
#include "dpi.h"
#include <commctrl.h>
#include <uxtheme.h>
#include <vsstyle.h>
#include <vssym32.h>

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

/* the width of a line of text, in 96-dpi pixels */
static int ui_text_width(const WCHAR *text, HFONT font)
{
    HDC dc = GetDC(NULL);
    RECT r = { 0, 0, 0, 0 };
    HGDIOBJ old = SelectObject(dc, font);
    DrawTextW(dc, text, -1, &r, DT_CALCRECT | DT_SINGLELINE);
    SelectObject(dc, old);
    ReleaseDC(NULL, dc);
    return MulDiv(r.right, 96, (int)system_dpi()) + 2;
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

/* as Windows' dialogs: the underlined letters and the focus frame show once
 * the keyboard is used (if the window was opened with the mouse) */
static void ui_cues(HWND wnd) { SendMessageW(wnd, WM_CHANGEUISTATE, MAKEWPARAM(UIS_INITIALIZE, 0), 0); }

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

/* ---- the look of this Windows ------------------------------------------------
 * Fonts, colours and the parts of a window come from the visual style in use,
 * the same places Windows' own dialogs take them from ("Aero Style Classes,
 * Parts, and States", Microsoft Learn): so a window looks like Vista on Vista,
 * like 8 on 8, and follows high contrast and the classic style by itself. */
typedef struct {
    HTHEME task, text;          /* TASKDIALOG, TEXTSTYLE; NULL: the classic style */
    HFONT  font, head;          /* 9 point; the main instruction (12 point) */
    COLORREF headcol;           /* its colour: blue, or the window text's */
} ui_look;

static void ui_look_free(ui_look *l)
{
    if (l->task) CloseThemeData(l->task);
    if (l->text) CloseThemeData(l->text);
    if (l->head) DeleteObject(l->head);
    l->task = l->text = NULL;
    l->head = NULL;
}

/* (also when the visual style changes: WM_THEMECHANGED) */
static void ui_look_load(HWND wnd, ui_look *l)
{
    LOGFONTW lf;
    ui_look_free(l);
    if (!l->font) l->font = ui_font(100, FALSE);
    l->task = OpenThemeData(wnd, L"TASKDIALOG");
    l->text = OpenThemeData(wnd, L"TEXTSTYLE");
    l->headcol = GetSysColor(COLOR_WINDOWTEXT);
    if (l->text) GetThemeColor(l->text, TEXT_MAININSTRUCTION, 0, TMT_TEXTCOLOR, &l->headcol);
    if (l->text && SUCCEEDED(GetThemeFont(l->text, NULL, TEXT_MAININSTRUCTION, 0, TMT_FONT, &lf))) l->head = CreateFontIndirectW(&lf);
    if (!l->head) l->head = ui_font(133, FALSE);
}

/* this program's icon number <id>, <size> x <size> (96-dpi pixels), at x, y */
static void ui_draw_icon(HDC dc, int id, int x, int y, int size)
{
    HICON ic = (HICON)LoadImageW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(id), IMAGE_ICON, ui_px(size), ui_px(size), LR_DEFAULTCOLOR);
    if (!ic) return;
    DrawIconEx(dc, ui_px(x), ui_px(y), ic, ui_px(size), ui_px(size), 0, NULL, DI_NORMAL);
    DestroyIcon(ic);
}

/* the window's white area, and below <y> (pixels) the grey one with the buttons */
static void ui_paint_panels(HWND wnd, HDC dc, const ui_look *l, int y)
{
    RECT all, r;
    GetClientRect(wnd, &all);
    r = all;
    r.bottom = y;
    FillRect(dc, &r, GetSysColorBrush(COLOR_WINDOW));
    r.top = y;
    r.bottom = all.bottom;
    if (!l->task || FAILED(DrawThemeBackground(l->task, dc, TDLG_SECONDARYPANEL, 0, &r, NULL))) {
        FillRect(dc, &r, GetSysColorBrush(COLOR_BTNFACE));
        DrawEdge(dc, &r, EDGE_ETCHED, BF_TOP);
    }
}

/* A button that opens and closes a part of the window, as in Windows' own
 * dialogs ("Show details"): an ordinary button, drawn as the arrow and its
 * text (NM_CUSTOMDRAW, which themed buttons send). */
static LRESULT ui_draw_expando(NMCUSTOMDRAW *cd, const ui_look *l, BOOL open, HBRUSH back)
{
    BOOL hot = (cd->uItemState & CDIS_HOT) != 0, down = (cd->uItemState & CDIS_SELECTED) != 0;
    RECT r = cd->rc, a;
    SIZE sz = { 0, 0 };
    WCHAR text[80];
    HGDIOBJ old;
    int state = (open ? TDLGEBS_EXPANDEDNORMAL : TDLGEBS_NORMAL) + (down ? 2 : hot ? 1 : 0);
    if (cd->dwDrawStage != CDDS_PREPAINT) return CDRF_DODEFAULT;
    FillRect(cd->hdc, &r, back);
    if (!l->task || FAILED(GetThemePartSize(l->task, cd->hdc, TDLG_EXPANDOBUTTON, state, NULL, TS_TRUE, &sz)))
        sz.cx = sz.cy = GetSystemMetrics(SM_CXMENUCHECK);
    a.left = r.left;
    a.top = r.top + (r.bottom - r.top - sz.cy) / 2;
    a.right = a.left + sz.cx;
    a.bottom = a.top + sz.cy;
    if (l->task) DrawThemeBackground(l->task, cd->hdc, TDLG_EXPANDOBUTTON, state, &a, NULL);
    else DrawFrameControl(cd->hdc, &a, DFC_SCROLL, (open ? DFCS_SCROLLUP : DFCS_SCROLLDOWN) | (down ? DFCS_PUSHED : 0));
    GetWindowTextW(cd->hdr.hwndFrom, text, 80);
    r.left = a.right + ui_px(6);
    old = SelectObject(cd->hdc, l->font);
    SetBkMode(cd->hdc, TRANSPARENT);
    SetTextColor(cd->hdc, GetSysColor(COLOR_WINDOWTEXT));
    DrawTextW(cd->hdc, text, -1, &r, DT_SINGLELINE | DT_VCENTER | (cd->uItemState & CDIS_SHOWKEYBOARDCUES ? 0 : DT_HIDEPREFIX));
    if ((cd->uItemState & CDIS_FOCUS) && !(SendMessageW(cd->hdr.hwndFrom, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS)) {
        DrawTextW(cd->hdc, text, -1, &r, DT_SINGLELINE | DT_CALCRECT);
        InflateRect(&r, 2, 1);
        OffsetRect(&r, 0, (cd->rc.bottom - cd->rc.top - (r.bottom - r.top)) / 2);
        DrawFocusRect(cd->hdc, &r);
    }
    SelectObject(cd->hdc, old);
    return CDRF_SKIPDEFAULT;
}

/* ---- questions and messages ----------------------------------------------------
 * Windows' task dialog (Vista and later): the point in large blue letters,
 * the explanation below, buttons that say what they do. comctl32 is loaded
 * when one is shown: the tray icon has no other use for it. */
static int ui_task(const TASKDIALOGCONFIG *c, BOOL *checked)
{
    static HRESULT (WINAPI *show)(const TASKDIALOGCONFIG *, int *, int *, BOOL *);
    int button = 0;
    if (!show) {
        HMODULE m = LoadLibraryW(L"comctl32.dll");             /* version 6: the program's manifest */
        show = m ? (HRESULT (WINAPI *)(const TASKDIALOGCONFIG *, int *, int *, BOOL *))(void *)GetProcAddress(m, "TaskDialogIndirect") : NULL;
    }
    if (show && SUCCEEDED(show(c, &button, NULL, checked))) return button;
    {   /* only with a damaged Windows: a plain box with the same words */
        static WCHAR t[3000];
        BOOL ask = c->cButtons > 0;
        t[0] = 0;
        if (c->pszMainInstruction) vx_wcscpyn(t, c->pszMainInstruction, 3000);
        if (c->pszContent) { vx_wcscatn(t, L"\n\n", 3000); vx_wcscatn(t, c->pszContent, 3000); }
        button = MessageBoxW(c->hwndParent, t, c->pszWindowTitle, ask ? MB_OKCANCEL : MB_OK);
        return ask && button == IDOK ? c->pButtons[0].nButtonID : button;
    }
}

static void ui_task_init(TASKDIALOGCONFIG *c, HWND owner, const WCHAR *icon, const WCHAR *point, const WCHAR *text)
{
    vx_memset(c, 0, sizeof(*c));
    c->cbSize = sizeof(*c);
    c->hwndParent = owner && IsWindowVisible(owner) ? owner : NULL;
    c->hInstance = GetModuleHandleW(NULL);
    c->dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | (c->hwndParent ? TDF_POSITION_RELATIVE_TO_WINDOW : 0);
    c->pszWindowTitle = L"VistaExt";
    c->pszMainIcon = icon;
    c->pszMainInstruction = point;
    c->pszContent = text;
}

/* for a question that comes from no window of VistaExt's: above the others */
static HRESULT CALLBACK vx_on_top(HWND h, UINT n, WPARAM wp, LPARAM lp, LONG_PTR ref)
{
    (void)wp; (void)lp; (void)ref;
    if (n == TDN_CREATED) { SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW); SetForegroundWindow(h); }
    return S_OK;
}

/* icon: TD_INFORMATION_ICON, TD_WARNING_ICON, TD_ERROR_ICON or NULL */
static void ui_tell(HWND owner, const WCHAR *icon, const WCHAR *point, const WCHAR *text)
{
    TASKDIALOGCONFIG c;
    ui_task_init(&c, owner, icon, point, text);
    c.dwCommonButtons = TDCBF_CLOSE_BUTTON;
    ui_task(&c, NULL);
}

/* the same, with <a href="..."> links in text that open in the browser */
#include <shellapi.h>
#include "toolpath.h"
/* "vistaext:runtimes": no page, but Microsoft's runtimes for Vista (prereq.h), fetched in a window that
 * stays until a key is pressed; as administrator, which Windows asks about */
static void ui_get_runtimes(HWND h)
{
    WCHAR ctl[MAX_PATH], cmd[MAX_PATH], arg[MAX_PATH + 40];
    if (!tool_path(L"vxctl.exe", ctl) || !GetSystemDirectoryW(cmd, MAX_PATH - 10)) return;
    vx_wcscatn(cmd, L"\\cmd.exe", MAX_PATH);
    wsprintfW(arg, L"/c \"\"%s\" runtimes get & pause\"", ctl);
    ShellExecuteW(h, L"runas", cmd, arg, NULL, SW_SHOWNORMAL);
}
static HRESULT CALLBACK ui_link_cb(HWND h, UINT msg, WPARAM wp, LPARAM lp, LONG_PTR ref)
{
    if (msg == TDN_HYPERLINK_CLICKED && lp) {
        if (!vx_wcscmp((LPCWSTR)lp, L"vistaext:runtimes")) ui_get_runtimes(h);
        else ShellExecuteW(h, L"open", (LPCWSTR)lp, NULL, NULL, SW_SHOWNORMAL);
    }
    return S_OK;
}

static void ui_tell_links(HWND owner, const WCHAR *icon, const WCHAR *point, const WCHAR *text)
{
    TASKDIALOGCONFIG c;
    ui_task_init(&c, owner, icon, point, text);
    c.dwFlags |= TDF_ENABLE_HYPERLINKS;
    c.pfCallback = ui_link_cb;
    c.dwCommonButtons = TDCBF_CLOSE_BUTTON;
    ui_task(&c, NULL);
}

/* <yes>: what the button does ("Turn off"); the other one is Cancel */
static BOOL ui_ask(HWND owner, const WCHAR *icon, const WCHAR *point, const WCHAR *text, const WCHAR *yes)
{
    TASKDIALOGCONFIG c;
    TASKDIALOG_BUTTON b;
    b.nButtonID = 100;
    b.pszButtonText = yes;
    ui_task_init(&c, owner, icon, point, text);
    c.cButtons = 1;
    c.pButtons = &b;
    c.dwCommonButtons = TDCBF_CANCEL_BUTTON;
    return ui_task(&c, NULL) == 100;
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
