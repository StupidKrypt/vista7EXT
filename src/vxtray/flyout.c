/* flyout.c - the small window a click on VistaExt's icon opens: on or off,
 * the version programs are told, and the way to the rest.
 *
 * Like those of the battery, network and volume icons ("Notification Area",
 * Microsoft Learn): a frame without a title, next to the icon, closed by a
 * click elsewhere or Esc; the visual style's FLYOUT parts. It exists only
 * while it is open. */
#include "vxtray_int.h"
#include "../common/ui.h"

enum { IDC_HEAD = 100, IDC_INFO, IDC_LINK, IDC_SWITCH, IDC_REPORTS };
#define W      292
#define PAD    14
#define LINK_H 39                           /* the area with the link */
#define GAP    8                            /* to the taskbar */

static HWND g_fly, g_owner;
static HTHEME g_theme;
static ui_look g_look;
static tray_state g_s;
static int g_body;                          /* the height of the white part (96-dpi pixels) */
static DWORD g_closed;                      /* when it was closed last */
static RECT g_icon;

static void info_text(WCHAR *t, SIZE_T cch)
{
    if (g_s.busy) vx_wcscpyn(t, L"The change is being made...", cch);
    else if (g_s.on) {
        vx_wcscpyn(t, L"Programs are told ", cch);
        vx_wcscatn(t, g_s.label, cch);
        vx_wcscatn(t, L".", cch);
    } else vx_wcscpyn(t, L"Windows works as it does without it.", cch);
    if (g_s.restart) vx_wcscatn(t, L"\nRestart Windows to finish the last change.", cch);
    else if (!g_s.on && g_s.waiting) vx_wcscatn(t, L"\nPrograms that are running are put back when you close them.", cch);
}

/* in the middle above (or next to) the icon, on the part of the screen the taskbar leaves */
static void place(int h)
{
    MONITORINFO mi = { sizeof(mi) };
    RECT r = { 0, 0, ui_px(W), ui_px(h) };
    int w, x, y, gap = ui_px(GAP);
    AdjustWindowRectEx(&r, (DWORD)GetWindowLongW(g_fly, GWL_STYLE), FALSE, (DWORD)GetWindowLongW(g_fly, GWL_EXSTYLE));
    w = r.right - r.left;
    h = r.bottom - r.top;
    if (!GetMonitorInfoW(MonitorFromRect(&g_icon, MONITOR_DEFAULTTONEAREST), &mi)) ui_work_area(&mi.rcWork);
    x = (g_icon.left + g_icon.right - w) / 2;
    y = (g_icon.top + g_icon.bottom - h) / 2;
    if (x > mi.rcWork.right - w - gap) x = mi.rcWork.right - w - gap;
    if (x < mi.rcWork.left + gap) x = mi.rcWork.left + gap;
    if (y > mi.rcWork.bottom - h - gap) y = mi.rcWork.bottom - h - gap;
    if (y < mi.rcWork.top + gap) y = mi.rcWork.top + gap;
    SetWindowPos(g_fly, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE);
}

static void fill(void)
{
    WCHAR t[300];
    int y, h;
    SetDlgItemTextW(g_fly, IDC_HEAD, g_s.on ? L"VistaExt is on" : L"VistaExt is off");
    info_text(t, 300);
    h = ui_text_height(t, g_look.font, W - PAD - 58);
    SetDlgItemTextW(g_fly, IDC_INFO, t);
    ui_move(GetDlgItem(g_fly, IDC_INFO), 58, PAD + 23, W - PAD - 58, h);
    y = PAD + 23 + h + 12;
    SetDlgItemTextW(g_fly, IDC_SWITCH, g_s.on ? L"&Turn off" : L"&Turn on");
    EnableWindow(GetDlgItem(g_fly, IDC_SWITCH), !g_s.busy);
    ui_move(GetDlgItem(g_fly, IDC_SWITCH), 58, y, 86, 23);
    ui_move(GetDlgItem(g_fly, IDC_REPORTS), 156, y + 4, W - PAD - 156, 17);
    g_body = y + 23 + PAD;
    ui_move(GetDlgItem(g_fly, IDC_LINK), W / 2 - 45, g_body + 11, 90, 17);
    place(g_body + LINK_H);
    InvalidateRect(g_fly, NULL, TRUE);
}

static void paint(HDC dc)
{
    RECT r, all;
    GetClientRect(g_fly, &all);
    r = all;
    r.bottom = ui_px(g_body);
    FillRect(dc, &r, GetSysColorBrush(COLOR_WINDOW));
    r.top = r.bottom;
    r.bottom = all.bottom;
    if (!g_theme || FAILED(DrawThemeBackground(g_theme, dc, FLYOUT_LINKAREA, 0, &r, NULL))) FillRect(dc, &r, GetSysColorBrush(COLOR_BTNFACE));
    ui_draw_icon(dc, g_s.on ? 1 : 2, PAD, PAD, 32);
}

static void choose(int cmd)
{
    flyout_close();
    PostMessageW(g_owner, WM_COMMAND, (WPARAM)cmd, 0);
}

static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_COMMAND:
        if (LOWORD(wp) == IDC_SWITCH) choose(IDM_TOGGLE);
        else if (LOWORD(wp) == IDCANCEL) flyout_close();
        return 0;
    case WM_NOTIFY:
        if (((NMHDR *)lp)->code == NM_CLICK || ((NMHDR *)lp)->code == NM_RETURN) {
            if (((NMHDR *)lp)->idFrom == IDC_LINK) choose(IDM_CENTER);
            else if (((NMHDR *)lp)->idFrom == IDC_REPORTS) choose(IDM_OPENREP);
        }
        return 0;
    case WM_ERASEBKGND: paint((HDC)wp); return 1;
    case WM_CTLCOLORSTATIC: {
        int id = GetDlgCtrlID((HWND)lp);
        if (id == IDC_LINK) {               /* on the visual style's own background */
            SetBkMode((HDC)wp, TRANSPARENT);
            if (g_theme && SUCCEEDED(DrawThemeParentBackground((HWND)lp, (HDC)wp, NULL))) return (LRESULT)GetStockObject(NULL_BRUSH);
            return (LRESULT)GetSysColorBrush(COLOR_BTNFACE);
        }
        SetTextColor((HDC)wp, id == IDC_HEAD ? g_look.headcol : GetSysColor(COLOR_WINDOWTEXT));
        SetBkColor((HDC)wp, GetSysColor(COLOR_WINDOW));
        return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
    }
    case WM_CTLCOLORBTN: return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
    case WM_NCHITTEST: {                    /* the frame is only there to be seen: not to be pulled */
        LRESULT r = DefWindowProcW(h, m, wp, lp);
        return r == HTCLIENT ? r : HTBORDER;
    }
    case WM_ACTIVATE: if (LOWORD(wp) == WA_INACTIVE) PostMessageW(h, WM_CLOSE, 0, 0); break;
    case WM_CLOSE: flyout_close(); return 0;
    case WM_THEMECHANGED: PostMessageW(h, WM_CLOSE, 0, 0); break;
    }
    return DefWindowProcW(h, m, wp, lp);
}

void flyout_close(void)
{
    HWND f = g_fly;
    if (!f) return;
    g_fly = NULL;                           /* (it is told that it is no longer active) */
    g_closed = GetTickCount();
    DestroyWindow(f);
    if (g_theme) { CloseThemeData(g_theme); g_theme = NULL; }
    ui_look_free(&g_look);
    DeleteObject(g_look.font);
    g_look.font = NULL;
}

void flyout_update(const tray_state *s)
{
    if (!g_fly) return;
    g_s = *s;
    fill();
}

BOOL flyout_message(MSG *m) { return g_fly && IsDialogMessageW(g_fly, m); }

void flyout_toggle(HWND owner, const tray_state *s, const RECT *icon)
{
    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_STANDARD_CLASSES | ICC_LINK_CLASS };
    HINSTANCE inst = GetModuleHandleW(NULL);
    WNDCLASSW wc;
    /* a click on the icon while it is open closes it: by taking the focus away,
     * before the click itself is told */
    if (g_fly || GetTickCount() - g_closed < 250) { flyout_close(); return; }
    InitCommonControlsEx(&icc);
    vx_memset(&wc, 0, sizeof(wc));
    wc.style = CS_DROPSHADOW;
    wc.lpfnWndProc = proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.lpszClassName = L"VistaExtFlyout";
    RegisterClassW(&wc);
    g_owner = owner;
    g_s = *s;
    g_icon = *icon;
    g_fly = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_CONTROLPARENT, wc.lpszClassName, L"VistaExt",
                            WS_POPUP | WS_THICKFRAME | WS_CLIPCHILDREN, 0, 0, 0, 0, NULL, NULL, inst, NULL);
    if (!g_fly) return;
    ui_look_load(g_fly, &g_look);
    g_theme = OpenThemeData(g_fly, L"FLYOUT");
    ui_add(g_fly, L"STATIC", L"", WS_VISIBLE | SS_NOPREFIX, 0, 58, PAD - 4, W - PAD - 58, 24, IDC_HEAD, g_look.head);
    ui_add(g_fly, L"STATIC", L"", WS_VISIBLE | SS_NOPREFIX, 0, 0, 0, 0, 0, IDC_INFO, g_look.font);
    ui_add(g_fly, L"BUTTON", L"", WS_VISIBLE | WS_TABSTOP, 0, 0, 0, 0, 0, IDC_SWITCH, g_look.font);
    ui_add(g_fly, WC_LINK, L"<a>Error reports</a>", WS_VISIBLE | WS_TABSTOP, 0, 0, 0, 0, 0, IDC_REPORTS, g_look.font);
    ui_add(g_fly, WC_LINK, L"<a>Open VistaExt</a>", WS_VISIBLE | WS_TABSTOP | LWS_TRANSPARENT, 0, 0, 0, 0, 0, IDC_LINK, g_look.font);
    fill();
    ui_cues(g_fly);
    ShowWindow(g_fly, SW_SHOW);
    SetForegroundWindow(g_fly);
    SetFocus(GetDlgItem(g_fly, IDC_SWITCH));
}
