/* vxtray.exe - VistaExt's icon in the notification area: the only part of
 * VistaExt the user sees while it works. Everything else runs hidden (the
 * service, vxload inside programs).
 *
 * Its menu (left or right click):
 *   - VistaExt on / off for the whole system (asks the service; switching
 *     off puts Windows back as it is without VistaExt, no restart needed
 *     unless a changed program is running - then it says so)
 *   - the Windows version programs are told: presets with their real
 *     numbers, this Windows' own version, or a custom version
 *   - automatic error reports, on or off (the service makes them:
 *     vxauto/reports.c). A new one is shown as a tip; a click on it opens its
 *     folder
 *   - the VistaExt window (settings), the reports, the log, diagnostics,
 *     "Show this icon when Windows starts", and hiding it
 *
 * It runs as the signed-in user. Changes go through VistaExt's service
 * (\\.\pipe\VistaExt), which accepts them from administrators; for a
 * standard user, or if the service is not running, vxauto.exe is started
 * with administrator rights instead (a UAC prompt).
 *
 *   vxtray.exe              show the icon (one per user session)
 *   vxtray.exe /autostart   the same, unless this user turned "Show this
 *                           icon when Windows starts" off (the Run entry passes this)
 *   vxtray.exe /run <program> [arguments]   "Open with VistaExt" (run.c) */
#include "vxtray_int.h"
#include "../common/diag.h"
#include "../common/ui.h"
#include <shellapi.h>
#include <shlobj.h>

#define WM_TRAY      (WM_APP + 1)
#define WM_CHANGED   (WM_APP + 2)   /* a change finished (worker thread): wp = CHANGE_..., lp = the request */
#define ID_RETRY     1
#define IDM_TOGGLE   100
#define IDM_REAL     101
#define IDM_CUSTOM   102
#define IDM_CENTER   103
#define IDM_LOG      104
#define IDM_AUTO     105
#define IDM_EXIT     106
#define IDM_SETUPS   107
#define IDM_DIAG     108
#define IDM_REPORTS  109
#define IDM_OPENREP  110
#define IDM_VER0     200            /* + index into vx_osvers */
#define VX_REG_TRAY  L"SOFTWARE\\VistaExt\\Tray"     /* HKCU: this user's choices */

static HINSTANCE g_inst;
static HWND g_wnd;
static UINT g_taskbar_created;
static NOTIFYICONDATAW g_nid;
static BOOL g_on = TRUE, g_restart, g_added;
static DWORD g_waiting;       /* switched off while changed programs ran: put back once closed */
static BOOL g_busy;           /* a change is being made (by the worker thread) */
static int g_retries;
static WCHAR g_ver[40], g_label[80];
static WCHAR g_report[MAX_PATH];        /* the folder a click on the tip now shown opens */
static WCHAR g_again[MAX_PATH];         /* or the program it starts */
static const WCHAR *TITLE = L"VistaExt";

/* ---- state (read from the registry: anyone may read it) ---------------------- */
static void describe(const WCHAR *tok, WCHAR *out, SIZE_T cch)
{
    const vx_osver *v = vx_find_osver(tok);
    vx_osver cv;
    WCHAR t[40], csd[24];
    if (!tok[0] || (v && v == &vx_osver_real)) { vx_wcscpyn(out, L"this Windows' own version", cch); return; }
    if (v) { wsprintfW(out, L"%s (%u.%u.%u)", v->label, v->major, v->minor, v->build); return; }
    if (vx_parse_custom(tok, &cv, t, 40, csd, 24)) {
        wsprintfW(out, L"custom version %u.%u.%u", cv.major, cv.minor, cv.build);
        if (cv.spmajor) { WCHAR sp[24]; wsprintfW(sp, L" SP%u", cv.spmajor); vx_wcscatn(out, sp, cch); }
        return;
    }
    vx_wcscpyn(out, tok, cch);
}

static BOOL setups(void) { return vx_setting(L"Setups", 0) != 0; }
static BOOL reports(void) { return vx_setting(L"Reports", 1) != 0; }

static void read_state(void)
{
    WCHAR v[64];
    g_on = vx_setting(L"Enabled", 1) != 0;
    if (!vx_global_version(v, 64)) v[0] = 0;
    vx_wcscpyn(g_ver, v[0] ? v : L"REAL", 40);
    describe(v, g_label, 80);
    g_restart = vx_restart_state() > 0;
    {
        HKEY k;
        g_waiting = 0;
        if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_ROOT L"\\RestoreLater", 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) {
            RegQueryInfoKeyW(k, NULL, NULL, NULL, NULL, NULL, NULL, &g_waiting, NULL, NULL, NULL, NULL);
            RegCloseKey(k);
        }
    }
}

/* ---- the icon ---------------------------------------------------------------- */
static void update_icon(BOOL add)
{
    WCHAR tip[128];
    g_nid.cbSize = sizeof(g_nid);       /* Vista's size: balloons, and its own icon sizes */
    g_nid.hWnd = g_wnd;
    g_nid.uID = 1;
    g_nid.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE;
    g_nid.uCallbackMessage = WM_TRAY;
    g_nid.hIcon = (HICON)LoadImageW(g_inst, MAKEINTRESOURCEW(g_on ? 1 : 2), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                                    GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR);
    if (g_on) wsprintfW(tip, L"VistaExt is on\nPrograms are told: %s", g_label);
    else wsprintfW(tip, L"VistaExt is off\n(Windows works as it does without it)");
    if (g_restart) vx_wcscatn(tip, L"\nRestart Windows to finish", 128);
    else if (!g_on && g_waiting) vx_wcscatn(tip, L"\nWaiting for changed programs to close", 128);
    vx_wcscpyn(g_nid.szTip, tip, sizeof(g_nid.szTip) / sizeof(WCHAR));
    if (add || !g_added) g_added = Shell_NotifyIconW(NIM_ADD, &g_nid);
    else Shell_NotifyIconW(NIM_MODIFY, &g_nid);
    if (g_nid.hIcon) DestroyIcon(g_nid.hIcon);
    g_nid.hIcon = NULL;
}

static void balloon(const WCHAR *title, const WCHAR *text, DWORD icon)
{
    g_report[0] = g_again[0] = 0;
    g_nid.uFlags = NIF_INFO;
    vx_wcscpyn(g_nid.szInfoTitle, title, sizeof(g_nid.szInfoTitle) / sizeof(WCHAR));
    vx_wcscpyn(g_nid.szInfo, text, sizeof(g_nid.szInfo) / sizeof(WCHAR));
    g_nid.dwInfoFlags = icon;
    Shell_NotifyIconW(NIM_MODIFY, &g_nid);
}

/* ---- changing things ---------------------------------------------------------- */
void tool_path(const WCHAR *exe, WCHAR *out)
{
    SIZE_T n;
    GetModuleFileNameW(NULL, out, MAX_PATH);
    n = vx_wcslen(out);
    while (n && out[n - 1] != '\\') n--;
    out[n] = 0;
    vx_wcscatn(out, exe, MAX_PATH);
}

/* a switch can take minutes (the service puts back every program it changed) */
#define CHANGE_TIMEOUT 600000

/* ask the service; FALSE: it is not there, or says no (then: as administrator) */
static BOOL ask_service(const WCHAR *req, WCHAR *rep, DWORD cch)
{
    if (!vx_pipe_call(req, rep, cch, CHANGE_TIMEOUT, FALSE)) return FALSE;
    return vx_wcsnicmp(rep, L"error=", 6) != 0;
}

/* how a change ended */
enum { CHANGE_FAILED, CHANGE_DONE, CHANGE_CANCELLED, CHANGE_RUNNING };

/* vxauto.exe <args> with administrator rights (a UAC prompt) */
static int run_elevated(const WCHAR *args)
{
    SHELLEXECUTEINFOW se;
    WCHAR exe[MAX_PATH];
    DWORD code = 1, wait;
    tool_path(L"vxauto.exe", exe);
    vx_memset(&se, 0, sizeof(se));
    se.cbSize = sizeof(se);
    se.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI;
    se.hwnd = g_wnd;
    se.lpVerb = L"runas";
    se.lpFile = exe;
    se.lpParameters = args;
    se.nShow = SW_HIDE;
    if (!ShellExecuteExW(&se)) return GetLastError() == ERROR_CANCELLED ? CHANGE_CANCELLED : CHANGE_FAILED;
    if (!se.hProcess) return CHANGE_FAILED;
    wait = WaitForSingleObject(se.hProcess, CHANGE_TIMEOUT);
    GetExitCodeProcess(se.hProcess, &code);
    CloseHandle(se.hProcess);
    if (wait == WAIT_TIMEOUT) return CHANGE_RUNNING;
    return code == 0 || code == 3 ? CHANGE_DONE : CHANGE_FAILED;          /* 3: done, restart needed */
}

static void say_setups(void)
{
    balloon(L"Setup programs", setups() ? L"Setup programs you download are told the chosen Windows version too "
                                          L"(except Microsoft's own and driver packages)."
                                        : L"Setup programs now see this Windows' real version, unless they cannot run "
                                          L"on it without VistaExt.", NIIF_INFO);
}

static void say_reports(void)
{
    balloon(L"Automatic error reports", reports() ? L"On: when a setup or program VistaExt runs goes wrong, what is needed to find out "
                                                    L"why is saved on this PC. Nothing is sent."
                                                  : L"Off: nothing is recorded any more. Reports that are there are kept.", NIIF_INFO);
}

static void say_version(void)
{
    WCHAR m[256];
    wsprintfW(m, L"Programs you start from now on are told %s. Programs that are running keep what they "
                 L"were told until you restart them.", g_label);
    balloon(L"Windows version changed", m, NIIF_INFO);
}

static void say_on_off(void)
{
    WCHAR m[256];
    if (g_on) {
        balloon(L"VistaExt is on", L"Programs made for newer Windows start again with VistaExt.", NIIF_INFO);
    } else if (g_restart) {
        balloon(L"VistaExt is off", L"Some of VistaExt's files were in use. Restart Windows to finish.", NIIF_WARNING);
    } else if (g_waiting) {
        wsprintfW(m, L"Windows works as it does without VistaExt. %u program(s) VistaExt changed are running: each "
                     L"is put back as soon as you close it.", g_waiting);
        balloon(L"VistaExt is off", m, NIIF_INFO);
    } else {
        balloon(L"VistaExt is off", L"Windows works as it does without VistaExt. Programs that are running keep it "
                                    L"until you close them.", NIIF_INFO);
    }
}

/* a change ended: show the new state and tell the user */
static void changed(int how, const WCHAR *req)
{
    read_state();
    update_icon(FALSE);
    switch (how) {
    case CHANGE_CANCELLED:                      /* the user said no to the UAC prompt: nothing to explain */
        return;
    case CHANGE_RUNNING:
        balloon(TITLE, L"The change is taking longer than usual and is still being made.", NIIF_INFO);
        return;
    case CHANGE_FAILED:
        MessageBoxW(g_wnd, L"VistaExt could not make the change.\n\nTry again. If it still fails, restart Windows, or "
                           L"choose \"View log\" in this icon's menu to see what went wrong.", TITLE, MB_ICONWARNING);
        return;
    }
    if (!vx_wcsnicmp(req, L"SETUPS", 6)) say_setups();
    else if (!vx_wcsnicmp(req, L"REPORTS", 7)) say_reports();
    else if (!vx_wcsnicmp(req, L"SETVER", 6)) say_version();
    else say_on_off();
}

/* A switch can take a while (the service waits for files; a UAC prompt
 * waits for the user), so it is made in its own thread: the icon's window
 * keeps answering meanwhile (Windows and other programs send messages to
 * every window, and wait for a hung one). */
typedef struct { WCHAR req[64], args[64]; } change_req;

static DWORD WINAPI change_thread(LPVOID p)
{
    change_req *c = p;
    WCHAR rep[512];
    int how = ask_service(c->req, rep, 512) ? CHANGE_DONE : run_elevated(c->args);
    if (!PostMessageW(g_wnd, WM_CHANGED, (WPARAM)how, (LPARAM)c)) HeapFree(GetProcessHeap(), 0, c);
    return 0;
}

static void change(const WCHAR *req, const WCHAR *args)
{
    change_req *c = HeapAlloc(GetProcessHeap(), 0, sizeof(*c));
    HANDLE t;
    if (!c) return;
    vx_wcscpyn(c->req, req, 64);
    vx_wcscpyn(c->args, args, 64);
    g_busy = TRUE;
    if ((t = CreateThread(NULL, 0, change_thread, c, 0, NULL))) { CloseHandle(t); return; }
    g_busy = FALSE;
    HeapFree(GetProcessHeap(), 0, c);
    changed(CHANGE_FAILED, req);
}

static void set_version(const WCHAR *tok)
{
    WCHAR req[64], args[64];
    wsprintfW(req, L"SETVER %s", tok);
    wsprintfW(args, L"/setver %s", tok);
    change(req, args);
}

/* ---- custom version dialog -------------------------------------------------------- */
static HWND g_dlg, g_ed[4];

/* "OK": TRUE if the numbers were good (the dialog closes then) */
static BOOL take_custom(HWND dlg)
{
    WCHAR f[4][8], typed[48], tok[40], csd[24];
    vx_osver v;
    int i;
    for (i = 0; i < 4; i++) GetWindowTextW(g_ed[i], f[i], 8);
    wsprintfW(typed, L"VER:%s.%s.%s.%s", f[0], f[1], f[2], f[3][0] ? f[3] : L"0");
    if (!vx_parse_custom(typed, &v, tok, 40, csd, 24)) {
        MessageBoxW(dlg, L"Please enter numbers: major 5-99, minor 0-99, build 0-65535, service pack 0-9.\n\n"
                         L"Examples: Windows 10 22H2 = 10.0.19045, Windows 11 24H2 = 10.0.26100, "
                         L"Windows 8.1 = 6.3.9600.", TITLE, MB_ICONWARNING);
        return FALSE;
    }
    set_version(tok);
    return TRUE;
}

static LRESULT CALLBACK dlg_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_COMMAND:
        if (LOWORD(wp) == IDCANCEL || (LOWORD(wp) == IDOK && take_custom(h))) DestroyWindow(h);
        return 0;
    case WM_CLOSE: DestroyWindow(h); return 0;
    case WM_DESTROY: g_dlg = NULL; return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

/* the numbers the dialog starts with: the version in use, else Windows 10 */
static void custom_start(WCHAR num[4][8])
{
    const vx_osver *v = vx_find_osver(g_ver);
    vx_osver own;
    WCHAR tok[40], csd[24];
    if (!v || v == &vx_osver_real) v = vx_parse_custom(g_ver, &own, tok, 40, csd, 24) ? &own : vx_find_osver(L"WIN10");
    wsprintfW(num[0], L"%u", v->major);
    wsprintfW(num[1], L"%u", v->minor);
    wsprintfW(num[2], L"%u", v->build);
    wsprintfW(num[3], L"%u", v->spmajor);
}

static void custom_dialog(void)
{
    static const WCHAR *names[4] = { L"Major", L"Minor", L"Build", L"Service pack" };
    static const WCHAR *intro = L"The Windows version programs are told, as numbers. For experts: a version a program "
                                L"does not expect can make it take paths this Windows does not support.";
    const int W = 410, PAD = 16, COL = 95, BTN_W = 80;
    WNDCLASSW wc;
    WCHAR num[4][8];
    HFONT font;
    MSG msg;
    int i, y = PAD, h;
    if (g_dlg) { SetForegroundWindow(g_dlg); return; }
    vx_memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = dlg_proc;
    wc.hInstance = g_inst;
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.hbrBackground = GetSysColorBrush(COLOR_BTNFACE);
    wc.lpszClassName = L"VistaExtCustomVersion";
    wc.hIcon = LoadIconW(g_inst, MAKEINTRESOURCEW(1));
    RegisterClassW(&wc);
    g_dlg = CreateWindowExW(WS_EX_DLGMODALFRAME | WS_EX_TOPMOST, wc.lpszClassName, L"VistaExt - custom Windows version",
                            WS_POPUP | WS_CAPTION | WS_SYSMENU, 0, 0, 0, 0, g_wnd, NULL, g_inst, NULL);
    if (!g_dlg) return;
    font = ui_font(100, FALSE);

    h = ui_text_height(intro, font, W - 2 * PAD);
    ui_add(g_dlg, L"STATIC", intro, WS_VISIBLE, 0, PAD, y, W - 2 * PAD, h, -1, font);
    y += h + 12;
    custom_start(num);
    for (i = 0; i < 4; i++) {
        ui_add(g_dlg, L"STATIC", names[i], WS_VISIBLE, 0, PAD + i * COL, y, COL - 5, 18, -1, font);
        g_ed[i] = ui_add(g_dlg, L"EDIT", num[i], WS_VISIBLE | WS_TABSTOP | ES_NUMBER, WS_EX_CLIENTEDGE,
                         PAD + i * COL, y + 20, COL - 15, 23, -1, font);
    }
    y += 60;
    ui_add(g_dlg, L"BUTTON", L"OK", WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, 0, W - PAD - 2 * BTN_W - 10, y, BTN_W, 26, IDOK, font);
    ui_add(g_dlg, L"BUTTON", L"Cancel", WS_VISIBLE | WS_TABSTOP, 0, W - PAD - BTN_W, y, BTN_W, 26, IDCANCEL, font);
    ui_fit_and_center(g_dlg, W, y + 26 + PAD);
    ShowWindow(g_dlg, SW_SHOW);
    SetForegroundWindow(g_dlg);
    SetFocus(g_ed[2]);
    /* (not ui_run: closing the dialog must not end the tray icon) */
    while (g_dlg && GetMessageW(&msg, NULL, 0, 0)) {
        if (!IsDialogMessageW(g_dlg, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    }
    DeleteObject(font);
}

/* ---- "Show this icon when Windows starts" (this user's choice; the Run entry is the installer's) - */
static BOOL autostart_on(void)
{
    HKEY k;
    DWORD v = 1, cb = sizeof(v), type;
    if (!RegOpenKeyExW(HKEY_CURRENT_USER, VX_REG_TRAY, 0, KEY_QUERY_VALUE, &k)) {
        if (RegQueryValueExW(k, L"Autostart", NULL, &type, (BYTE *)&v, &cb) || type != REG_DWORD) v = 1;
        RegCloseKey(k);
    }
    return v != 0;
}

static void set_autostart(BOOL on)
{
    HKEY k;
    DWORD v = on;
    if (!RegCreateKeyExW(HKEY_CURRENT_USER, VX_REG_TRAY, 0, NULL, 0, KEY_SET_VALUE, NULL, &k, NULL)) {
        RegSetValueExW(k, L"Autostart", 0, REG_DWORD, (const BYTE *)&v, sizeof(v));
        RegCloseKey(k);
    }
}

/* ---- the menu ------------------------------------------------------------------------ */
static void add_item(HMENU m, UINT flags, UINT_PTR id, const WCHAR *text) { AppendMenuW(m, MF_STRING | flags, id, text); }
static void add_line(HMENU m) { AppendMenuW(m, MF_SEPARATOR, 0, NULL); }
static void mark(HMENU m, UINT id) { CheckMenuRadioItem(m, id, id, id, MF_BYCOMMAND); }

/* "Windows version told to programs" */
static HMENU version_menu(void)
{
    HMENU m = CreatePopupMenu();
    BOOL custom = !vx_wcsnicmp(g_ver, L"VER:", 4);
    WCHAR line[160];
    int i;
    for (i = 0; i < vx_osver_count; i++) {
        const vx_osver *v = &vx_osvers[i];
        wsprintfW(line, L"%s\t%u.%u.%u", v->label, v->major, v->minor, v->build);
        add_item(m, 0, IDM_VER0 + i, line);
        if (!vx_wcsicmp(g_ver, v->token)) mark(m, IDM_VER0 + i);
    }
    add_line(m);
    add_item(m, 0, IDM_REAL, L"This Windows' own version (no change)");
    if (!vx_wcsicmp(g_ver, L"REAL")) mark(m, IDM_REAL);
    if (custom) wsprintfW(line, L"Custom: %s...", g_ver + 4);
    else vx_wcscpyn(line, L"Custom...", 160);
    add_item(m, 0, IDM_CUSTOM, line);
    if (custom) mark(m, IDM_CUSTOM);
    add_line(m);
    add_item(m, setups() ? MF_CHECKED : 0, IDM_SETUPS, L"Tell &setup programs too (not Microsoft's or drivers)");
    return m;
}

static HMENU main_menu(void)
{
    HMENU m = CreatePopupMenu(), help;
    WCHAR line[160];
    /* the state, in words */
    if (g_on) wsprintfW(line, L"VistaExt is on - programs are told %s", g_label);
    else vx_wcscpyn(line, L"VistaExt is off", 160);
    add_item(m, MF_GRAYED, 0, line);
    if (g_restart) add_item(m, MF_GRAYED, 0, L"Restart Windows to finish the last change");
    else if (!g_on && g_waiting) {
        wsprintfW(line, L"%u changed program(s) are put back when closed", g_waiting);
        add_item(m, MF_GRAYED, 0, line);
    }
    add_line(m);
    add_item(m, 0, IDM_TOGGLE, g_on ? L"&Turn VistaExt off" : L"&Turn VistaExt on");
    AppendMenuW(m, MF_POPUP | (g_on ? 0 : MF_GRAYED), (UINT_PTR)version_menu(), L"Windows &version told to programs");
    add_item(m, 0, IDM_CENTER, L"&Open VistaExt...");
    add_line(m);
    add_item(m, reports() ? MF_CHECKED : 0, IDM_REPORTS, L"Automatic error &reports");
    help = CreatePopupMenu();
    add_item(help, 0, IDM_OPENREP, L"Open error &reports");
    add_item(help, 0, IDM_LOG, L"View &log");
    add_item(help, 0, IDM_DIAG, L"Save &diagnostics...");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)help, L"H&elp");
    add_item(m, autostart_on() ? MF_CHECKED : 0, IDM_AUTO, L"Show this icon when &Windows starts");
    add_line(m);
    add_item(m, 0, IDM_EXIT, L"&Hide this icon (VistaExt keeps working)");
    return m;
}

static void toggle(void)
{
    if (g_on && MessageBoxW(g_wnd, L"Turn VistaExt off?\n\nWindows then works exactly as it does without VistaExt: "
                                   L"programs that need it will not start until you turn it on again. Your settings "
                                   L"are kept.", TITLE, MB_YESNO | MB_ICONQUESTION | MB_SETFOREGROUND) != IDYES)
        return;
    change(g_on ? L"DISABLE" : L"ENABLE", g_on ? L"/disable" : L"/enable");
}

static void open_center(void)
{
    WCHAR exe[MAX_PATH];
    tool_path(L"vxcenter.exe", exe);
    ShellExecuteW(g_wnd, NULL, exe, NULL, NULL, SW_SHOWNORMAL);
}

static void open_log(void)
{
    WCHAR log[MAX_PATH], arg[MAX_PATH + 4];
    if (!vx_shared_folder(VX_FOLDER_PROGRAMDATA, log)) return;
    vx_wcscatn(log, L"\\VistaExt\\VistaExt.log", MAX_PATH);
    if (GetFileAttributesW(log) == INVALID_FILE_ATTRIBUTES) {
        MessageBoxW(g_wnd, L"Nothing has been logged yet.", TITLE, MB_ICONINFORMATION);
        return;
    }
    wsprintfW(arg, L"\"%s\"", log);
    ShellExecuteW(g_wnd, NULL, L"notepad.exe", arg, NULL, SW_SHOWNORMAL);
}

/* vx-diagnostics.cmd, as administrator (it reads every user's logs) */
static void save_diagnostics(void)
{
    WCHAR script[MAX_PATH], cmd[MAX_PATH], args[MAX_PATH + 20];
    tool_path(L"vx-diagnostics.cmd", script);
    GetSystemDirectoryW(cmd, MAX_PATH);
    vx_wcscatn(cmd, L"\\cmd.exe", MAX_PATH);
    wsprintfW(args, L"/c \"\"%s\"\"", script);
    ShellExecuteW(g_wnd, L"runas", cmd, args, NULL, SW_SHOWNORMAL);
}

static void open_folder(const WCHAR *dir)
{
    if ((INT_PTR)ShellExecuteW(g_wnd, L"open", dir, NULL, NULL, SW_SHOWNORMAL) <= 32)
        MessageBoxW(g_wnd, L"This report is not there any more.", TITLE, MB_ICONINFORMATION);
}

static void open_reports(void)
{
    WCHAR d[MAX_PATH];
    if (!vx_shared_folder(VX_FOLDER_PROGRAMDATA, d)) return;
    vx_wcscatn(d, L"\\VistaExt Diagnostics\\errors", MAX_PATH);
    if (GetFileAttributesW(d) == INVALID_FILE_ATTRIBUTES)
        MessageBoxW(g_wnd, reports() ? L"There are no error reports: nothing VistaExt runs has gone wrong yet."
                                     : L"There are no error reports. They are turned off in this icon's menu.", TITLE, MB_ICONINFORMATION);
    else open_folder(d);
}

static void menu_command(int cmd)
{
    switch (cmd) {
    case IDM_TOGGLE: toggle(); break;
    case IDM_REAL:   set_version(L"REAL"); break;
    case IDM_CUSTOM: custom_dialog(); break;
    case IDM_SETUPS: change(setups() ? L"SETUPS 0" : L"SETUPS 1", setups() ? L"/setups 0" : L"/setups 1"); break;
    case IDM_REPORTS: change(reports() ? L"REPORTS 0" : L"REPORTS 1", reports() ? L"/reports 0" : L"/reports 1"); break;
    case IDM_OPENREP: open_reports(); break;
    case IDM_CENTER: open_center(); break;
    case IDM_LOG:    open_log(); break;
    case IDM_DIAG:   save_diagnostics(); break;
    case IDM_AUTO:   set_autostart(!autostart_on()); break;
    case IDM_EXIT:   DestroyWindow(g_wnd); break;
    default:
        if (cmd >= IDM_VER0 && cmd < IDM_VER0 + vx_osver_count) set_version(vx_osvers[cmd - IDM_VER0].token);
    }
}

static void show_menu(void)
{
    HMENU m;
    POINT pt;
    int cmd;
    if (g_busy) { balloon(TITLE, L"Still making the last change...", NIIF_INFO); return; }
    read_state();
    m = main_menu();
    GetCursorPos(&pt);
    SetForegroundWindow(g_wnd);                 /* so that a click elsewhere closes the menu */
    cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, pt.x, pt.y, 0, g_wnd, NULL);
    PostMessageW(g_wnd, WM_NULL, 0, 0);
    DestroyMenu(m);                             /* (with its submenu) */
    menu_command(cmd);
}

static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == g_taskbar_created && m) {             /* Explorer (re)started its notification area */
        g_added = FALSE;
        update_icon(TRUE);
        return 0;
    }
    switch (m) {
    case WM_TRAY:
        if (lp == WM_LBUTTONUP || lp == WM_RBUTTONUP || lp == WM_CONTEXTMENU) show_menu();
        else if (lp == NIN_BALLOONUSERCLICK && g_again[0]) { start_program(g_again, NULL, NULL); g_again[0] = 0; }
        else if (lp == NIN_BALLOONUSERCLICK && g_report[0]) open_folder(g_report);
        return 0;
    case WM_CHANGED:
        g_busy = FALSE;
        changed((int)wp, ((change_req *)lp)->req);
        HeapFree(GetProcessHeap(), 0, (void *)lp);
        return 0;
    case WM_TIMER:
        /* The taskbar was there but did not answer in time (Explorer is
         * busy right after logon on a slow PC; Shell_NotifyIcon then fails
         * although the notification area exists, and no TaskbarCreated
         * follows). Tried again every 2 s, 30 times at most. If there is no
         * taskbar yet, TaskbarCreated says when there is. */
        update_icon(TRUE);
        if (g_added || ++g_retries >= 30 || !FindWindowW(L"Shell_TrayWnd", NULL)) KillTimer(h, ID_RETRY);
        return 0;
    case WM_DESTROY:
        Shell_NotifyIconW(NIM_DELETE, &g_nid);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

/* ---- tips from the service --------------------------------------------------------- */
/* a text and its number under HKLM\SOFTWARE\VistaExt; 0: none */
static DWORD service_tip(const WCHAR *name, const WCHAR *id_name, WCHAR *text, DWORD cch)
{
    HKEY k;
    DWORD id = vx_setting(id_name, 0), cb = (cch - 1) * sizeof(WCHAR), type;
    text[0] = 0;
    if (!id || RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_ROOT, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) return 0;
    if (RegQueryValueExW(k, name, NULL, &type, (BYTE *)text, &cb) || type != REG_SZ) cb = 0;
    text[cb / sizeof(WCHAR)] = 0;
    RegCloseKey(k);
    return id;
}

/* only what comes while the icon runs is shown (show FALSE: what is there
 * already counts as seen):
 *   Hint     a program VistaExt left alone failed for something this Windows
 *            lacks (events.c, hint_missing)
 *   Report   a new error report (reports.c, tell_user), for the user of the
 *            session the program ran in */
static void service_tips(BOOL show)
{
    static DWORD hint, report;
    WCHAR t[400], dir[MAX_PATH], again[MAX_PATH], tip[256];
    DWORD id, session;
    id = service_tip(L"Hint", L"HintId", t, 400);
    if (id && id != hint && show && t[0]) balloon(L"A program could not run", t, NIIF_WARNING);
    hint = id;
    id = service_tip(L"Report", L"ReportId", t, 400);
    if (id && id != report && show && t[0] && ProcessIdToSessionId(GetCurrentProcessId(), &session) &&
        session == vx_setting(L"ReportSession", 0xFFFFFFFF)) {
        vx_wcscpyn(tip, t, 200);
        service_tip(L"ReportRun", L"ReportId", again, MAX_PATH);
        vx_wcscatn(tip, again[0] ? L"\nClick here to start it again." : L"\nClick here to open the error report.", 256);
        balloon(again[0] ? L"Start it again" : L"A program went wrong", tip, again[0] ? NIIF_INFO : NIIF_WARNING);
        service_tip(L"ReportDir", L"ReportId", dir, MAX_PATH);
        vx_wcscpyn(g_report, dir, MAX_PATH);
        vx_wcscpyn(g_again, again, MAX_PATH);
    }
    report = id;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, LPWSTR cl, int show)
{
    WNDCLASSW wc;
    MSG msg;
    int argc = 0, i;
    WCHAR **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    HANDLE one, ev = NULL;
    HKEY key = NULL;
    BOOL armed = FALSE;
    g_inst = inst;
    if (argv && argc > 1 && !vx_wcsicmp(argv[1], L"/run")) return run_with_vistaext();
    for (i = 1; argv && i < argc; i++)
        if (!vx_wcsicmp(argv[i], L"/autostart") && !autostart_on()) return 0;
    /* one icon per user session */
    one = CreateMutexW(NULL, FALSE, L"Local\\VistaExtTray");
    if (one && GetLastError() == ERROR_ALREADY_EXISTS) return 0;
    g_taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");
    vx_memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = wndproc;
    wc.hInstance = inst;
    wc.lpszClassName = L"VistaExtTray";
    RegisterClassW(&wc);
    g_wnd = CreateWindowExW(0, wc.lpszClassName, TITLE, 0, 0, 0, 0, 0, NULL, NULL, inst, NULL);
    if (!g_wnd) return 1;
    read_state();
    update_icon(TRUE);
    service_tips(FALSE);
    watch_messages();
    if (!g_added && FindWindowW(L"Shell_TrayWnd", NULL)) SetTimer(g_wnd, ID_RETRY, 2000, NULL);
    for (i = 1; argv && i < argc; i++)          /* tests: open the menu at once, for a picture */
        if (!vx_wcsicmp(argv[i], L"/showmenu")) PostMessageW(g_wnd, WM_TRAY, 1, WM_RBUTTONUP);
    /* Sleeps until a message comes or VistaExt's settings change (switched
     * on or off, another version, a restart needed: by this icon, VistaExt
     * Center, the command line or the service). No polling. */
    /* Only VistaExt's own values (on/off, version, restart, the tip) and the
     * list of programs put back when closed (RestoreLater) wake it - not every
     * registration the service writes below HKLM\SOFTWARE\VistaExt. The
     * key's subkeys appearing or going (RestoreLater made, removed) count too. */
    if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_ROOT, 0, KEY_NOTIFY | VX_REG_VIEW, &key))
        ev = CreateEventW(NULL, FALSE, FALSE, NULL);
    {
    HANDLE evs[2];
    HKEY later = NULL;
    BOOL later_armed = FALSE;
    evs[0] = ev;
    evs[1] = ev ? CreateEventW(NULL, FALSE, FALSE, NULL) : NULL;
    for (;;) {
        DWORD w, nev;
        if (ev && !armed)
            armed = !RegNotifyChangeKeyValue(key, FALSE, REG_NOTIFY_CHANGE_LAST_SET | REG_NOTIFY_CHANGE_NAME, ev, TRUE);
        if (evs[1] && !later_armed) {
            if (later) { RegCloseKey(later); later = NULL; }
            if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_ROOT L"\\RestoreLater", 0, KEY_NOTIFY | VX_REG_VIEW, &later))
                later_armed = !RegNotifyChangeKeyValue(later, FALSE, REG_NOTIFY_CHANGE_LAST_SET | REG_NOTIFY_CHANGE_NAME,
                                                       evs[1], TRUE);
        }
        nev = !armed ? 0 : later_armed ? 2 : 1;
        w = MsgWaitForMultipleObjects(nev, evs, FALSE, INFINITE, QS_ALLINPUT);
        if (nev && w < WAIT_OBJECT_0 + nev) {
            BOOL on = g_on, rs = g_restart;
            DWORD wt = g_waiting;
            WCHAR v[40];
            if (w == WAIT_OBJECT_0) {
                armed = FALSE;
                later_armed = FALSE;          /* RestoreLater may have been made or removed: opened again */
            } else later_armed = FALSE;
            vx_wcscpyn(v, g_ver, 40);
            read_state();
            if (on != g_on || rs != g_restart || wt != g_waiting || vx_wcsicmp(v, g_ver)) update_icon(FALSE);
            service_tips(TRUE);
            continue;
        }
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) return 0;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    }
}

void WinMainCRTStartup(void)
{
    ExitProcess((UINT)wWinMain(GetModuleHandleW(NULL), NULL, GetCommandLineW(), SW_SHOWDEFAULT));
}
