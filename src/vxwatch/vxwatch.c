/* vxwatch.exe - VistaExt's crash window.
 *
 *   vxwatch <process handle> <shared block handle>     (started by kernelvx)
 *
 * kernelvx starts this for the main process of a windowed program. It waits
 * for the program to end. A normal end: it ends too, silently. An end with a
 * crash code: it shows what happened in a few lines and lets the user restart
 * the program, as it was or told another Windows version (saved for this user,
 * so no administrator rights are needed; it takes priority over the setting
 * made in the VistaExt window).
 *
 *   vxwatch /demo      shows the window with made-up details (tests)
 *   vxwatch /dump ...  a crash dump for the error reports (see dump.c) */
#include "../common/vx.h"
#include "dump.h"
#include "../common/crashcodes.h"
#include "../common/diag.h"
#include "../common/ui.h"
#include <shellapi.h>

static vx_watch *g_w;
static DWORD g_code, g_pid;
static HWND g_wnd, g_combo, g_check, g_close;
static WCHAR g_details[3000];

enum { ID_RESTART = 100, ID_COPY, ID_REPORT, ID_CLOSE, ID_COMBO, ID_CHECK };

static const WCHAR *exe_name(void)
{
    const WCHAR *p = g_w->exe, *b = p;
    for (; *p; p++) if (*p == '\\') b = p + 1;
    return b;
}

/* ---- actions --------------------------------------------------------------- */
/* the version this program is told from now on: this user's own setting, so
 * no administrator rights are needed. Its other settings stay as they are. */
static void save_version(const vx_osver *v)
{
    WCHAR layer[700];
    vx_layer l;
    HKEY k;
    vx_effective_layer(g_w->exe, &l);
    vx_make_layer(layer, 700, v, l.webview2, l.args);
    if (RegCreateKeyExW(HKEY_CURRENT_USER, VX_REG_LAYERS, 0, NULL, 0, KEY_SET_VALUE | VX_REG_VIEW, NULL, &k, NULL)) return;
    RegSetValueExW(k, g_w->exe, 0, REG_SZ, (const BYTE *)layer, (DWORD)((vx_wcslen(layer) + 1) * sizeof(WCHAR)));
    RegCloseKey(k);
}

/* The list of versions: "keep", this Windows' own, then the presets. Only a
 * choice other than "keep" changes a setting. */
enum { VER_KEEP, VER_REAL, VER_PRESETS };

static void fill_versions(const WCHAR *current)
{
    WCHAR keep[160];
    int i;
    wsprintfW(keep, L"Keep the current one (%s)", current);
    SendMessageW(g_combo, CB_ADDSTRING, 0, (LPARAM)keep);
    SendMessageW(g_combo, CB_ADDSTRING, 0, (LPARAM)L"This Windows' own version");
    for (i = 0; i < vx_osver_count; i++) SendMessageW(g_combo, CB_ADDSTRING, 0, (LPARAM)vx_osvers[i].label);
    SendMessageW(g_combo, CB_SETCURSEL, VER_KEEP, 0);
}

static void save_choice(void)
{
    int sel = (int)SendMessageW(g_combo, CB_GETCURSEL, 0, 0);
    if (sel == VER_REAL) save_version(&vx_osver_real);
    else if (sel >= VER_PRESETS && sel < VER_PRESETS + vx_osver_count) save_version(&vx_osvers[sel - VER_PRESETS]);
}

static void save_quiet(void)
{
    HKEY k;
    DWORD one = 1;
    if (SendMessageW(g_check, BM_GETCHECK, 0, 0) != BST_CHECKED) return;
    if (!RegCreateKeyExW(HKEY_CURRENT_USER, VX_REG_NOCRASHWND, 0, NULL, 0, KEY_SET_VALUE, NULL, &k, NULL)) {
        RegSetValueExW(k, g_w->exe, 0, REG_DWORD, (const BYTE *)&one, sizeof(one));
        RegCloseKey(k);
    }
}

static void restart(void)
{
    SHELLEXECUTEINFOW se;
    const WCHAR *a = g_w->cmdline;
    /* the arguments: the command line after the program's own name */
    if (*a == '"') { a++; while (*a && *a != '"') a++; if (*a) a++; }
    else while (*a && *a != ' ' && *a != '\t') a++;
    while (*a == ' ' || *a == '\t') a++;
    vx_memset(&se, 0, sizeof(se));
    se.cbSize = sizeof(se);
    se.fMask = SEE_MASK_NOASYNC;
    se.lpFile = g_w->exe;
    se.lpParameters = *a ? a : NULL;
    se.lpDirectory = g_w->cwd[0] ? g_w->cwd : NULL;
    se.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&se))
        MessageBoxW(g_wnd, L"The program could not be started again. Start it the way you usually do.", L"VistaExt", MB_ICONWARNING);
}

static void copy_details(void)
{
    HGLOBAL h;
    SIZE_T n = (vx_wcslen(g_details) + 1) * sizeof(WCHAR);
    if (!OpenClipboard(g_wnd)) return;
    EmptyClipboard();
    if ((h = GlobalAlloc(GMEM_MOVEABLE, n))) {
        vx_memcpy(GlobalLock(h), g_details, n);
        GlobalUnlock(h);
        SetClipboardData(CF_UNICODETEXT, h);
    }
    CloseClipboard();
}

/* VistaExt's service makes a report of the crash (vxauto/reports.c): its
 * folder, "" while there is none. Asking also tells the service that this
 * window is shown, so that the tray icon does not say the same again. */
static BOOL g_followed;
static void report_dir(WCHAR *out)
{
    WCHAR req[40] = L"WINDOW ", rep[MAX_PATH + 20], *e;
    out[0] = 0;
    vx_cat_num(req, 40, g_pid);
    if (!g_pid || !vx_pipe_call(req, rep, MAX_PATH + 20, 3000, FALSE) || vx_wcsnicmp(rep, L"report=", 7)) return;
    g_followed = TRUE;
    for (e = rep; *e && *e != '\n'; e++) ;
    *e = 0;
    vx_wcscpyn(out, rep + 7, MAX_PATH);
}

static void open_report(void)
{
    WCHAR d[MAX_PATH];
    int i;
    for (i = 0; i < 12; i++) {                  /* (it is written a moment after the crash) */
        report_dir(d);
        if (d[0] && (INT_PTR)ShellExecuteW(g_wnd, L"open", d, NULL, NULL, SW_SHOWNORMAL) > 32) return;
        Sleep(250);
    }
    MessageBoxW(g_wnd, L"There is no new report: VistaExt has several about this problem already.\n\nThe icon next to the clock "
                       L"has them: \"Help\", \"Open error reports\".", L"VistaExt", MB_ICONINFORMATION);
}

/* ---- window ---------------------------------------------------------------- */
static LRESULT CALLBACK wndproc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case ID_RESTART: save_quiet(); save_choice(); restart(); DestroyWindow(h); return 0;
        case ID_COPY: copy_details(); return 0;
        case ID_REPORT: open_report(); return 0;
        case ID_CLOSE: case IDCANCEL: save_quiet(); DestroyWindow(h); return 0;
        }
        break;
    case WM_SETFOCUS:                   /* (activated: the keyboard starts on "Close") */
        if (g_close) SetFocus(g_close);
        return 0;
    case WM_CTLCOLORSTATIC:
        SetBkMode((HDC)wp, TRANSPARENT);
        return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
    case WM_CLOSE: save_quiet(); DestroyWindow(h); return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

#define CRASH_FRAME   (WS_POPUP | WS_CAPTION | WS_SYSMENU)
#define CRASH_FRAMEEX (WS_EX_DLGMODALFRAME | WS_EX_TOPMOST)

/* what happened, in a few lines; also the start of "Copy details" */
static void crash_text(WCHAR *body, SIZE_T cch)
{
    WCHAR line[700];
    const WCHAR *what = crash_words(g_code);
    wsprintfW(body, L"Error 0x%08X: %s.", g_code, what ? what : L"it ended with an error code");
    if (g_w->code == (LONG)g_code && g_w->where[0]) {
        wsprintfW(line, L"\nWhere: %s", g_w->where);
        vx_wcscatn(body, line, cch);
    }
    if (g_w->message[0]) {
        wsprintfW(line, L"\nIts last message: %s", g_w->message);
        vx_wcscatn(body, line, cch);
    }
}

/* the text "Copy details" puts on the clipboard (lines end with CR LF) */
static void make_details(const WCHAR *head, const WCHAR *body, const WCHAR *version)
{
    WCHAR crlf[2400], line[200], *d = crlf;
    wsprintfW(g_details, L"%s\r\nProgram: %s\r\nCommand line: %s\r\n", head, g_w->exe, g_w->cmdline);
    for (; *body && d < crlf + 2390; body++) {
        if (*body == '\n') *d++ = '\r';
        *d++ = *body;
    }
    *d = 0;
    vx_wcscatn(g_details, crlf, 3000);
    wsprintfW(line, L"\r\nWindows version told: %s\r\n", version);
    vx_wcscatn(g_details, line, 3000);
}

static HWND add(const WCHAR *cls, const WCHAR *text, DWORD style, int x, int y, int w, int h, int id, HFONT font)
{
    return ui_add(g_wnd, cls, text, WS_VISIBLE | style, 0, x, y, w, h, id, font);
}

static void create_window(void)
{
    WNDCLASSW wc;
    WCHAR title[MAX_PATH + 40];
    vx_memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = wndproc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
    wc.lpszClassName = L"VistaExtCrash";
    wc.hIcon = LoadIconW(NULL, (LPCWSTR)IDI_ERROR);
    RegisterClassW(&wc);
    wsprintfW(title, L"%s - VistaExt", exe_name());
    g_wnd = CreateWindowExW(CRASH_FRAMEEX, wc.lpszClassName, title, CRASH_FRAME, 0, 0, 0, 0, NULL, NULL, wc.hInstance, NULL);
}

static void show_window(void)
{
    const int W = 500, PAD = 16, GAP = 8;
    const int X = PAD + 48, TW = W - X - PAD;           /* the text column, right of the icon */
    const int BTN_H = 26, BTN_W = 100;
    const WCHAR *ask = L"If it keeps stopping, restart it told another Windows version:";
    HFONT font = ui_font(100, FALSE), big = ui_font(125, TRUE);
    WCHAR head[MAX_PATH + 60], body[2400], quiet[MAX_PATH + 60];
    const WCHAR *version;
    vx_layer l;
    HWND icon;
    int y = PAD, h;

    vx_effective_layer(g_w->exe, &l);       /* the program's own version, or the global one */
    version = l.ver ? l.ver->label : L"this Windows' own";
    wsprintfW(head, L"%s stopped unexpectedly", exe_name());
    crash_text(body, 2400);
    make_details(head, body, version);

    create_window();
    if (!g_wnd) return;
    icon = add(L"STATIC", NULL, SS_ICON, PAD, y, 32, 32, 0, font);
    SendMessageW(icon, STM_SETICON, (WPARAM)LoadIconW(NULL, (LPCWSTR)IDI_ERROR), 0);

    h = ui_text_height(head, big, TW);
    add(L"STATIC", head, SS_NOPREFIX, X, y, TW, h, 0, big);
    y += h + GAP;
    ui_break_words(body, 2400, font, TW);               /* (after make_details: the copied text stays whole) */
    h = ui_text_height(body, font, TW);
    add(L"STATIC", body, SS_NOPREFIX, X, y, TW, h, 0, font);
    y += h + 2 * GAP;

    h = ui_text_height(ask, font, TW);
    add(L"STATIC", ask, SS_NOPREFIX, X, y, TW, h, 0, font);
    y += h + GAP / 2;
    g_combo = add(L"COMBOBOX", NULL, CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, X, y, TW, 300, ID_COMBO, font);
    fill_versions(version);
    y += 26 + GAP;
    wsprintfW(quiet, L"Don't show this again for %s", exe_name());
    g_check = add(L"BUTTON", quiet, BS_AUTOCHECKBOX | WS_TABSTOP, X, y, TW, 20, ID_CHECK, font);
    y += 20 + 2 * GAP;

    /* buttons, from the right; "Close" is the one the keyboard starts on */
    g_close = add(L"BUTTON", L"Close", BS_DEFPUSHBUTTON | WS_TABSTOP, W - PAD - BTN_W, y, BTN_W, BTN_H, ID_CLOSE, font);
    add(L"BUTTON", L"Copy details", WS_TABSTOP, W - PAD - 2 * BTN_W - GAP, y, BTN_W, BTN_H, ID_COPY, font);
    if (g_followed) add(L"BUTTON", L"Open report", WS_TABSTOP, W - PAD - 3 * BTN_W - 2 * GAP, y, BTN_W, BTN_H, ID_REPORT, font);
    add(L"BUTTON", L"Restart", WS_TABSTOP, W - PAD - (g_followed ? 4 : 3) * BTN_W - (g_followed ? 3 : 2) * GAP, y, BTN_W, BTN_H,
        ID_RESTART, font);
    y += BTN_H + PAD;

    ui_fit_and_center(g_wnd, W, y);
    /* on top, but not activated: the user may be typing in another window */
    ShowWindow(g_wnd, SW_SHOWNOACTIVATE);
    FlashWindow(g_wnd, TRUE);
    MessageBeep(MB_ICONERROR);
    ui_run(g_wnd);
}

/* Every crash is also written to %LOCALAPPDATA%\VistaExt\crashes.log (one
 * line each, UTF-8, started afresh above 256 KB): the window can be closed
 * or turned off, and support needs the details later. */
static void log_crash(void)
{
    WCHAR path[MAX_PATH + 40], line[1200];
    char u8[3600];
    SYSTEMTIME st;
    HANDLE f;
    DWORD n, w, len;
    const WCHAR *d = crash_words(g_code);
    if (!(n = GetEnvironmentVariableW(L"LOCALAPPDATA", path, MAX_PATH)) || n >= MAX_PATH) return;
    vx_wcscatn(path, L"\\VistaExt", MAX_PATH + 40);
    CreateDirectoryW(path, NULL);
    vx_wcscatn(path, L"\\crashes.log", MAX_PATH + 40);
    GetLocalTime(&st);
    wsprintfW(line, L"%04u-%02u-%02u %02u:%02u:%02u  %s  exit 0x%08X (%s)  at %s  %s\r\n",
              st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, g_w->exe, g_code,
              d ? d : L"stopped with an error", g_w->where[0] ? g_w->where : L"?", g_w->message);
    len = (DWORD)WideCharToMultiByte(CP_UTF8, 0, line, -1, u8, sizeof(u8), NULL, NULL);
    if (!len) return;
    f = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    if (GetFileSize(f, NULL) > 256 * 1024) {           /* start afresh */
        CloseHandle(f);
        f = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, 0, NULL);
        if (f == INVALID_HANDLE_VALUE) return;
    }
    WriteFile(f, u8, len - 1, &w, NULL);
    CloseHandle(f);
}

/* The same crash with more of what support needs: crash-details.log next
 * to crashes.log, in this user's own %LOCALAPPDATA%\VistaExt ("Save
 * diagnostics" copies it into the diagnostics folder, see diag.h). Built
 * piece by piece (wsprintf stops at 1024 characters; the message and the
 * command line can be longer). */
static void diag_crash(void)
{
    static WCHAR e[7000];
    WCHAR t[160], layer[600] = L"", path[MAX_PATH + 40];
    DWORD maj = 0, min = 0, n;
    SYSTEMTIME st;
    vx_layer l;
    const WCHAR *d = crash_words(g_code);
    if (!(n = GetEnvironmentVariableW(L"LOCALAPPDATA", path, MAX_PATH)) || n >= MAX_PATH) return;
    vx_wcscatn(path, L"\\VistaExt", MAX_PATH + 40);
    CreateDirectoryW(path, NULL);
    vx_wcscatn(path, L"\\crash-details.log", MAX_PATH + 40);
    vx_lookup_layer(g_w->exe, layer, 600);
    vx_effective_layer(g_w->exe, &l);
    vx_real_version(&maj, &min);
    GetLocalTime(&st);
    wsprintfW(e, L"%04u-%02u-%02u %02u:%02u:%02u  crash of a program VistaExt runs\r\n  program:  ",
              st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    vx_wcscatn(e, g_w->exe, 7000);
    wsprintfW(t, L"\r\n  exit:     0x%08X (", g_code);
    vx_wcscatn(e, t, 7000);
    vx_wcscatn(e, d ? d : L"stopped with an error", 7000);
    vx_wcscatn(e, L")\r\n  where:    ", 7000);
    vx_wcscatn(e, g_w->where[0] ? g_w->where : L"?", 7000);
    vx_wcscatn(e, L"\r\n  message:  ", 7000);
    vx_wcscatn(e, g_w->message[0] ? g_w->message : L"(none)", 7000);
    vx_wcscatn(e, L"\r\n  settings: ", 7000);
    vx_wcscatn(e, layer[0] ? layer : L"(the global ones)", 7000);
    vx_wcscatn(e, L" (Windows version told: ", 7000);
    vx_wcscatn(e, l.ver ? l.ver->label : L"this Windows' own", 7000);
    wsprintfW(t, L")\r\n  Windows:  %u.%u\r\n  command:  ", maj, min);
    vx_wcscatn(e, t, 7000);
    vx_wcscatn(e, g_w->cmdline, 6900);
    vx_wcscatn(e, L"\r\n\r\n", 7000);
    vx_append_utf8(path, e);
}

static ULONG_PTR num(const WCHAR *s)
{
    ULONG_PTR v = 0;
    while (*s >= '0' && *s <= '9') v = v * 10 + (ULONG_PTR)(*s++ - '0');
    return v;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, LPWSTR cl, int show)
{
    int argc = 0;
    WCHAR **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    HANDLE proc, sec;
    if (argc >= 2 && !vx_wcsicmp(argv[1], L"/demo")) {
        static vx_watch demo;
        g_w = &demo;
        g_code = 0x80000003;
        vx_wcscpyn(demo.exe, argc >= 3 ? argv[2] : L"C:\\Program Files\\Example\\example.exe", MAX_PATH);
        vx_wcscpyn(demo.cmdline, L"\"example.exe\"", 4096);
        demo.code = (LONG)g_code;
        vx_wcscpyn(demo.where, L"chrome.dll+0xc355254", 128);
        vx_wcscpyn(demo.message, L"[2448:2912:1118/181213.363:FATAL:gpu_data_manager_impl_private.cc:385] GPU process isn't usable. Goodbye.", 400);
        g_followed = TRUE;
        show_window();
        return 0;
    }
    if (argc >= 8 && !vx_wcsicmp(argv[1], L"/dump"))
        return make_dump((HANDLE)num(argv[2]), (DWORD)num(argv[3]), (DWORD)num(argv[4]), num(argv[5]), (HANDLE)num(argv[6]),
                         (HANDLE)num(argv[7]));
    if (argc < 3) return 2;
    proc = (HANDLE)num(argv[1]);
    sec = (HANDLE)num(argv[2]);
    if (!(g_w = MapViewOfFile(sec, FILE_MAP_READ, 0, 0, sizeof(vx_watch))) || g_w->magic != VX_WATCH_MAGIC) return 3;
    g_pid = GetProcessId(proc);
    WaitForSingleObject(proc, INFINITE);
    if (!GetExitCodeProcess(proc, &g_code) || !crash_code(g_code)) return 0;
    {   /* The block was written by the program that just crashed - perhaps
         * by the very bug that crashed it. Work on a copy whose texts are
         * certain to end inside their fields. */
        static vx_watch copy;
        vx_memcpy(&copy, g_w, sizeof(copy));
        g_code = crash_really(g_code, (DWORD)copy.code);
        copy.where[sizeof(copy.where) / sizeof(WCHAR) - 1] = 0;
        copy.message[sizeof(copy.message) / sizeof(WCHAR) - 1] = 0;
        copy.exe[MAX_PATH - 1] = 0;
        copy.cwd[MAX_PATH - 1] = 0;
        copy.cmdline[sizeof(copy.cmdline) / sizeof(WCHAR) - 1] = 0;
        UnmapViewOfFile(g_w);
        g_w = &copy;
    }
    log_crash();
    diag_crash();
    {   /* tests: VX_WATCH_TEST_CHOICE=<WIN10...> answers the window at once */
        WCHAR t[32];
        if (GetEnvironmentVariableW(L"VX_WATCH_TEST_CHOICE", t, 32)) {
            save_version(vx_find_osver(t));
            SetEnvironmentVariableW(L"VX_WATCH_TEST_CHOICE", NULL);
            restart();
            return 0;
        }
    }
    {
        WCHAR d[MAX_PATH];
        report_dir(d);
    }
    show_window();
    return 0;
}

void WinMainCRTStartup(void)
{
    ExitProcess((UINT)wWinMain(GetModuleHandleW(NULL), NULL, GetCommandLineW(), SW_SHOWDEFAULT));
}
