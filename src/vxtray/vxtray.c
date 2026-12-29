/* vxtray.exe - VistaExt's icon in the notification area: the only part of
 * VistaExt the user sees while it works. Everything else runs hidden (the
 * service, vxload inside programs).
 *
 * A click opens a small window with the state (flyout.c), a right click the
 * menu:
 *   - VistaExt on / off for the whole system (asks the service; switching
 *     off puts Windows back as it is without VistaExt, no restart needed
 *     unless a changed program is running - then it says so)
 *   - the Windows version programs are told: presets with their real
 *     numbers, this Windows' own version, or a custom version
 *   - automatic error reports, on or off (the service makes them:
 *     vxauto/reports.c). A new one is shown as a tip; a click on it opens its
 *     folder
 *   - copying what is saved about problems to a USB drive or a folder, by
 *     itself (copydiag.c)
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
#include "../common/change.h"
#include "../common/steamsvc.h"
#include <windowsx.h>
#include <shellapi.h>
#include <shlobj.h>
#include <dbt.h>

#define WM_TRAY      (WM_APP + 1)
#define WM_CHANGED   (WM_APP + 2)   /* a change finished (worker thread): wp = CHANGE_..., lp = the request */
#define WM_STEAM     (WM_APP + 4)   /* Steam's service failed: ask_steam */
#define ID_RETRY     1
#define VX_REG_TRAY  L"SOFTWARE\\VistaExt\\Tray"     /* HKCU: this user's choices */

static HINSTANCE g_inst;
static HWND g_wnd;
static UINT g_taskbar_created;
static NOTIFYICONDATAW g_nid;
static tray_state g_s = { TRUE };
static BOOL g_added;
static int g_retries;
static WCHAR g_report[MAX_PATH];        /* the folder a click on the tip now shown opens */
static WCHAR g_again[MAX_PATH];         /* or the program it starts */
static const WCHAR *TITLE = L"VistaExt";
static void ask_steam(void);

/* ---- state (read from the registry: anyone may read it) ---------------------- */
static void describe(const WCHAR *tok, WCHAR *out, SIZE_T cch)
{
    const vx_osver *v = vx_find_osver(tok);
    vx_osver cv;
    WCHAR t[40], csd[24];
    if (!tok[0] || (v && v == &vx_osver_real)) { vx_wcscpyn(out, L"this PC's own version", cch); return; }
    if (v) { vx_wcscpyn(out, v->label, cch); return; }
    if (vx_parse_custom(tok, &cv, t, 40, csd, 24)) {
        wsprintfW(out, L"custom version %u.%u.%u", cv.major, cv.minor, cv.build);
        if (cv.spmajor) { WCHAR sp[24]; wsprintfW(sp, L" SP%u", cv.spmajor); vx_wcscatn(out, sp, cch); }
        return;
    }
    vx_wcscpyn(out, tok, cch);
}

static BOOL setups(void) { return vx_setting(L"Setups", 0) != 0; }
static BOOL reports(void) { return vx_setting(L"Reports", 1) != 0; }
static BOOL autoreg(void) { return vx_setting(L"Auto", 1) != 0; }

static void read_state(void)
{
    WCHAR v[64];
    g_s.on = vx_setting(L"Enabled", 1) != 0;
    if (!vx_global_version(v, 64)) v[0] = 0;
    vx_wcscpyn(g_s.ver, v[0] ? v : L"REAL", 40);
    describe(v, g_s.label, 80);
    g_s.restart = vx_restart_state() > 0;
    {
        HKEY k;
        g_s.waiting = 0;
        if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_ROOT L"\\RestoreLater", 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) {
            RegQueryInfoKeyW(k, NULL, NULL, NULL, NULL, NULL, NULL, &g_s.waiting, NULL, NULL, NULL, NULL);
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
    g_nid.uFlags = NIF_ICON | NIF_TIP | NIF_SHOWTIP | NIF_MESSAGE;
    g_nid.uCallbackMessage = WM_TRAY;
    g_nid.hIcon = (HICON)LoadImageW(g_inst, MAKEINTRESOURCEW(g_s.on ? 1 : 2), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                                    GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR);
    if (g_s.on) {
        vx_wcscpyn(tip, L"VistaExt - on\nPrograms are told ", 128);
        vx_wcscatn(tip, g_s.label, 128);
    } else vx_wcscpyn(tip, L"VistaExt - off", 128);
    if (g_s.restart) vx_wcscatn(tip, L"\nRestart Windows to finish", 128);
    else if (!g_s.on && g_s.waiting) vx_wcscatn(tip, L"\nWaiting for changed programs to close", 128);
    vx_wcscpyn(g_nid.szTip, tip, sizeof(g_nid.szTip) / sizeof(WCHAR));
    if (add || !g_added) {
        /* (a busy Explorer can add it and still not answer in time: then it is there) */
        g_added = Shell_NotifyIconW(NIM_ADD, &g_nid) || Shell_NotifyIconW(NIM_MODIFY, &g_nid);
        g_nid.uVersion = NOTIFYICON_VERSION_4;          /* (the keyboard works, and every message says where the icon is) */
        Shell_NotifyIconW(NIM_SETVERSION, &g_nid);
    } else Shell_NotifyIconW(NIM_MODIFY, &g_nid);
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
static void say_setups(void)
{
    balloon(L"Setup programs", setups() ? L"Setup programs you download are told the chosen Windows version too "
                                          L"(except Microsoft's runtimes and updates, and driver packages)."
                                        : L"Setup programs now see this Windows' real version, unless they cannot run "
                                          L"on it without VistaExt.", NIIF_INFO);
}

static void say_autoreg(void)
{
    balloon(L"Auto-register installed apps", autoreg() ? L"On: newly installed programs are added to VistaExt automatically."
                                                       : L"Off: new programs are not added automatically. Use VistaExt to add them manually.",
            NIIF_INFO);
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
                 L"were told until you restart them.", g_s.label);
    balloon(L"Windows version changed", m, NIIF_INFO);
}

static void say_on_off(void)
{
    WCHAR m[256];
    if (g_s.on) {
        balloon(L"VistaExt is on", L"Programs made for newer Windows start again with VistaExt.", NIIF_INFO);
    } else if (g_s.restart) {
        balloon(L"VistaExt is off", L"Some of VistaExt's files were in use. Restart Windows to finish.", NIIF_WARNING);
    } else if (g_s.waiting) {
        wsprintfW(m, L"Windows works as it does without VistaExt. %u program(s) VistaExt changed are running: each "
                     L"is put back as soon as you close it.", g_s.waiting);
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
    flyout_update(&g_s);
    switch (how) {
    case CHANGE_CANCELLED:                      /* the user said no to the UAC prompt: nothing to explain */
        return;
    case CHANGE_RUNNING:
        balloon(TITLE, L"The change is taking longer than usual and is still being made.", NIIF_INFO);
        return;
    case CHANGE_FAILED:
        ui_tell(NULL, TD_WARNING_ICON, L"VistaExt could not make the change",
                L"Try again. If it still fails, restart Windows, or choose Help, View log in the icon's menu to see what went wrong.");
        return;
    }
    if (!vx_wcsnicmp(req, L"SETUPS", 6)) say_setups();
    else if (!vx_wcsnicmp(req, L"REPORTS", 7)) say_reports();
    else if (!vx_wcsnicmp(req, L"AUTO", 4)) say_autoreg();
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
    int how = vx_change(g_wnd, c->req, c->args);
    if (!PostMessageW(g_wnd, WM_CHANGED, (WPARAM)how, (LPARAM)c)) HeapFree(GetProcessHeap(), 0, c);
    return 0;
}

static void change(const WCHAR *req, const WCHAR *args)
{
    change_req *c;
    HANDLE t;
    /* one at a time (the custom version's dialog may have been open while
     * the menu started another change) */
    if (g_s.busy) { balloon(TITLE, L"Still making the last change. Try again when it is done.", NIIF_INFO); return; }
    if (!(c = HeapAlloc(GetProcessHeap(), 0, sizeof(*c)))) return;
    vx_wcscpyn(c->req, req, 64);
    vx_wcscpyn(c->args, args, 64);
    g_s.busy = TRUE;
    if ((t = CreateThread(NULL, 0, change_thread, c, 0, NULL))) { CloseHandle(t); return; }
    g_s.busy = FALSE;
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
    BOOL custom = !vx_wcsnicmp(g_s.ver, L"VER:", 4);
    WCHAR line[160];
    int i;
    for (i = 0; i < vx_osver_count; i++) {
        const vx_osver *v = &vx_osvers[i];
        wsprintfW(line, L"%s\t%u.%u.%u", v->label, v->major, v->minor, v->build);
        add_item(m, 0, IDM_VER0 + i, line);
        if (!vx_wcsicmp(g_s.ver, v->token)) mark(m, IDM_VER0 + i);
    }
    add_line(m);
    add_item(m, 0, IDM_REAL, L"This PC's own version");
    if (!vx_wcsicmp(g_s.ver, L"REAL")) mark(m, IDM_REAL);
    if (custom) wsprintfW(line, L"Custom: %s...", g_s.ver + 4);
    else vx_wcscpyn(line, L"Custom...", 160);
    add_item(m, 0, IDM_CUSTOM, line);
    if (custom) mark(m, IDM_CUSTOM);
    add_line(m);
    add_item(m, setups() ? MF_CHECKED : 0, IDM_SETUPS, L"Tell &setup programs too");
    return m;
}

/* (the state itself is in the tip and in the window a click opens) */
static HMENU main_menu(void)
{
    HMENU m = CreatePopupMenu(), help;
    add_item(m, 0, IDM_CENTER, L"&Open VistaExt");
    SetMenuDefaultItem(m, IDM_CENTER, FALSE);
    add_line(m);
    add_item(m, 0, IDM_TOGGLE, g_s.on ? L"&Turn off" : L"&Turn on");
    AppendMenuW(m, MF_POPUP | (g_s.on ? 0 : MF_GRAYED), (UINT_PTR)version_menu(), L"Windows &version told to programs");
    add_line(m);
    add_item(m, autoreg() ? MF_CHECKED : 0, IDM_AUTOREG, L"Auto-re&gister new programs");
    add_item(m, reports() ? MF_CHECKED : 0, IDM_REPORTS, L"Automatic error &reports");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)copy_menu(), L"&Copy diagnostics automatically");
    add_item(m, autostart_on() ? MF_CHECKED : 0, IDM_AUTO, L"Show this icon when &Windows starts");
    help = CreatePopupMenu();
    add_item(help, 0, IDM_OPENREP, L"Open error &reports");
    add_item(help, 0, IDM_LOG, L"View &log");
    add_item(help, 0, IDM_DIAG, L"Save &diagnostics");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)help, L"H&elp");
    add_line(m);
    add_item(m, 0, IDM_EXIT, L"&Hide this icon");
    return m;
}

static void toggle(void)
{
    if (g_s.on && !ui_ask(NULL, NULL, L"Turn VistaExt off?",
                          L"Windows then works exactly as it does without VistaExt: programs that need it do not start until you "
                          L"turn it on again. Your settings are kept.", L"&Turn off")) return;
    change(g_s.on ? L"DISABLE" : L"ENABLE", g_s.on ? L"/disable" : L"/enable");
}

static void open_center(void)
{
    WCHAR exe[MAX_PATH];
    vx_tool_path(L"vxcenter.exe", exe);
    ShellExecuteW(g_wnd, NULL, exe, NULL, NULL, SW_SHOWNORMAL);
}

static void open_log(void)
{
    WCHAR log[MAX_PATH], arg[MAX_PATH + 4], exe[MAX_PATH];
    if (!vx_shared_folder(VX_FOLDER_PROGRAMDATA, log)) return;
    vx_wcscatn(log, L"\\VistaExt\\VistaExt.log", MAX_PATH);
    if (GetFileAttributesW(log) == INVALID_FILE_ATTRIBUTES) {
        ui_tell(NULL, TD_INFORMATION_ICON, L"The log is empty", L"VistaExt has not changed anything yet.");
        return;
    }
    wsprintfW(arg, L"\"%s\"", log);
    GetSystemDirectoryW(exe, MAX_PATH);
    vx_wcscatn(exe, L"\\notepad.exe", MAX_PATH);
    ShellExecuteW(g_wnd, NULL, exe, arg, NULL, SW_SHOWNORMAL);
}

/* vx-diagnostics.cmd, as administrator (it reads every user's logs) */
static void save_diagnostics(void)
{
    WCHAR script[MAX_PATH], cmd[MAX_PATH], args[MAX_PATH + 20];
    vx_tool_path(L"vx-diagnostics.cmd", script);
    if (GetFileAttributesW(script) == INVALID_FILE_ATTRIBUTES) {
        ui_tell(NULL, TD_WARNING_ICON, L"The diagnostics cannot be saved",
                L"A file of VistaExt's is missing (vx-diagnostics.cmd). Install VistaExt again.");
        return;
    }
    GetSystemDirectoryW(cmd, MAX_PATH);
    vx_wcscatn(cmd, L"\\cmd.exe", MAX_PATH);
    wsprintfW(args, L"/c \"\"%s\"\"", script);
    ShellExecuteW(g_wnd, L"runas", cmd, args, NULL, SW_SHOWNORMAL);
}

static void open_folder(const WCHAR *dir)
{
    if ((INT_PTR)ShellExecuteW(g_wnd, L"open", dir, NULL, NULL, SW_SHOWNORMAL) <= 32)
        ui_tell(NULL, TD_INFORMATION_ICON, L"This report is not there any more", L"VistaExt keeps the newest ones only.");
}

static void open_reports(void)
{
    WCHAR d[MAX_PATH];
    if (!vx_shared_folder(VX_FOLDER_PROGRAMDATA, d)) return;
    vx_wcscatn(d, L"\\VistaExt Diagnostics\\errors", MAX_PATH);
    if (GetFileAttributesW(d) == INVALID_FILE_ATTRIBUTES)
        ui_tell(NULL, TD_INFORMATION_ICON, L"There are no error reports",
                reports() ? L"Nothing VistaExt runs has gone wrong yet." : L"They are turned off in this icon's menu.");
    else open_folder(d);
}

static void menu_command(int cmd)
{
    switch (cmd) {
    case IDM_TOGGLE: toggle(); break;
    case IDM_REAL:   set_version(L"REAL"); break;
    case IDM_CUSTOM: {
        static BOOL open;               /* (one dialog: the icon still answers while it is there) */
        WCHAR tok[40];
        if (open) break;
        open = TRUE;
        if (custom_version(NULL, g_s.ver, tok)) set_version(tok);
        open = FALSE;
        break;
    }
    case IDM_SETUPS: change(setups() ? L"SETUPS 0" : L"SETUPS 1", setups() ? L"/setups 0" : L"/setups 1"); break;
    case IDM_AUTOREG: change(autoreg() ? L"AUTO 0" : L"AUTO 1", autoreg() ? L"/auto 0" : L"/auto 1"); break;
    case IDM_REPORTS: change(reports() ? L"REPORTS 0" : L"REPORTS 1", reports() ? L"/reports 0" : L"/reports 1"); break;
    case IDM_OPENREP: open_reports(); break;
    case IDM_CENTER: open_center(); break;
    case IDM_LOG:    open_log(); break;
    case IDM_DIAG:   save_diagnostics(); break;
    case IDM_AUTO:   set_autostart(!autostart_on()); break;
    case IDM_EXIT:   DestroyWindow(g_wnd); break;
    default:
        if (copy_command(cmd)) break;
        if (cmd >= IDM_VER0 && cmd < IDM_VER0 + vx_osver_count) set_version(vx_osvers[cmd - IDM_VER0].token);
    }
}

static void show_menu(int x, int y)
{
    HMENU m;
    int cmd;
    if (g_s.busy) { balloon(TITLE, L"Still making the last change...", NIIF_INFO); return; }
    flyout_close();
    read_state();
    m = main_menu();
    SetForegroundWindow(g_wnd);                 /* so that a click elsewhere closes the menu */
    cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY | (GetSystemMetrics(SM_MENUDROPALIGNMENT) ? TPM_RIGHTALIGN : 0),
                         x, y, 0, g_wnd, NULL);
    PostMessageW(g_wnd, WM_NULL, 0, 0);
    DestroyMenu(m);                             /* (with its submenus) */
    menu_command(cmd);
}

static void show_flyout(int x, int y)
{
    RECT r;
    SetRect(&r, x, y, x + 1, y + 1);
    {                                           /* (7 and later: where exactly the icon is) */
        HRESULT (WINAPI *where)(const NOTIFYICONIDENTIFIER *, RECT *) =
            (HRESULT (WINAPI *)(const NOTIFYICONIDENTIFIER *, RECT *))(void *)GetProcAddress(GetModuleHandleW(L"shell32.dll"), "Shell_NotifyIconGetRect");
        NOTIFYICONIDENTIFIER id;
        RECT icon;
        vx_memset(&id, 0, sizeof(id));
        id.cbSize = sizeof(id);
        id.hWnd = g_wnd;
        id.uID = 1;
        if (where && SUCCEEDED(where(&id, &icon)) && icon.right > icon.left) r = icon;
    }
    read_state();
    flyout_toggle(g_wnd, &g_s, &r);
}

/* what the icon tells (version 4: the event in the low word, its place in wp) */
static void on_icon(WPARAM wp, LPARAM lp)
{
    int x = GET_X_LPARAM(wp), y = GET_Y_LPARAM(wp);
    switch (LOWORD(lp)) {
    case NIN_SELECT: case NIN_KEYSELECT: show_flyout(x, y); break;
    case WM_CONTEXTMENU: show_menu(x, y); break;
    case NIN_BALLOONUSERCLICK:
        if (g_again[0]) { start_program(g_again, NULL, NULL); g_again[0] = 0; }
        else if (g_report[0]) open_folder(g_report);
        break;
    }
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
        on_icon(wp, lp);
        return 0;
    case WM_STEAM:
        ask_steam();
        return 0;
    case WM_COMMAND:                               /* (the flyout) */
        menu_command(LOWORD(wp));
        return 0;
    case WM_CHANGED:
        g_s.busy = FALSE;
        changed((int)wp, ((change_req *)lp)->req);
        HeapFree(GetProcessHeap(), 0, (void *)lp);
        return 0;
    case WM_COPIED: {
        WCHAR text[256];
        BOOL bad;
        if (copy_done(lp, text, 256, &bad)) balloon(L"Diagnostics", text, bad ? NIIF_WARNING : NIIF_INFO);
        return 0;
    }
    case WM_DEVICECHANGE:                          /* a drive was plugged in */
        if (wp == DBT_DEVICEARRIVAL && lp && ((DEV_BROADCAST_HDR *)lp)->dbch_devicetype == DBT_DEVTYP_VOLUME) copy_arrived();
        return TRUE;
    case WM_TIMER:
        if (wp == ID_COPY) { copy_timer(); return 0; }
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

/* Steam's service failed (steamsvc.h): asked once, and again only after "Yes" did not go through */
static BOOL steam_folder(WCHAR *dir)
{
    DWORD n = GetEnvironmentVariableW(L"CommonProgramFiles(x86)", dir, MAX_PATH - 10);
    if (!n || n >= MAX_PATH - 10) n = GetEnvironmentVariableW(L"CommonProgramFiles", dir, MAX_PATH - 10);
    if (!n || n >= MAX_PATH - 10) return FALSE;
    vx_wcscatn(dir, L"\\Steam", MAX_PATH);
    return GetFileAttributesW(dir) != INVALID_FILE_ATTRIBUTES;
}

/* above Steam's own window, which covers the middle of the screen; the button that changes nothing is the default */
static HRESULT CALLBACK on_top(HWND h, UINT n, WPARAM wp, LPARAM lp, LONG_PTR ref)
{
    (void)wp; (void)lp; (void)ref;
    if (n == TDN_CREATED) SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    return S_OK;
}

static BOOL ask_on_top(const WCHAR *point, const WCHAR *text, const WCHAR *yes)
{
    TASKDIALOGCONFIG c;
    TASKDIALOG_BUTTON b;
    b.nButtonID = 100;
    b.pszButtonText = yes;
    ui_task_init(&c, NULL, TD_WARNING_ICON, point, text);
    c.cButtons = 1;
    c.pButtons = &b;
    c.dwCommonButtons = TDCBF_CANCEL_BUTTON;
    c.nDefaultButton = IDCANCEL;
    c.pfCallback = on_top;
    return ui_task(&c, NULL) == 100;
}

static void ask_steam(void)
{
    static BOOL asking, yes;
    static DWORD at;                           /* when it was allowed */
    WCHAR dir[MAX_PATH], probe[MAX_PATH + 20], layer[600], exe[MAX_PATH], args[MAX_PATH + 40];
    DWORD no = 0, cb = sizeof(no), type;
    HKEY k;
    if (asking || !steam_folder(dir)) return;
    /* a failure from while the question was open: the answer is being saved */
    if (yes && GetTickCount() - at < 30000) return;
    vx_wcscpyn(probe, dir, MAX_PATH);
    vx_wcscatn(probe, L"\\SteamService.exe", MAX_PATH + 20);
    if (vx_lookup_layer(probe, layer, 600)) return;                    /* VistaExt runs it already */
    if (!RegOpenKeyExW(HKEY_CURRENT_USER, VX_REG_TRAY, 0, KEY_QUERY_VALUE, &k)) {
        if (RegQueryValueExW(k, L"NoSteamService", NULL, &type, (BYTE *)&no, &cb) || type != REG_DWORD) no = 0;
        RegCloseKey(k);
    }
    if (no) return;
    asking = TRUE;
    if (ask_on_top(L"Let VistaExt run Steam's service?",
               L"\"Steam Client Service has stopped working\": Steam's service needs a function this Windows does not have. "
               L"VistaExt can add it, and the message stops.\n\n"
               L"Valve's anti-cheat (VAC) runs in this service. VistaExt changes no file of it, hides nothing, and tells it this Windows' "
               L"real version, but nobody knows how VAC treats it: a ban cannot be ruled out. If you say yes, stay away from games "
               L"protected by VAC, or use an account you can afford to lose.\n\n"
               L"Without it, Steam itself still starts. You can take it back in VistaExt's window (the folder \"Common Files\\Steam\").",
               L"&Run it with VistaExt")) {
        vx_tool_path(L"vxctl.exe", exe);
        wsprintfW(args, L"add \"%s\" --ver REAL", dir);
        if ((INT_PTR)ShellExecuteW(g_wnd, L"runas", exe, args, NULL, SW_HIDE) > 32) {
            yes = TRUE;
            at = GetTickCount();
            balloon(L"Steam's service", L"VistaExt runs it from now on. Close Steam (Steam menu, Exit) and start it again.", NIIF_INFO);
        }
    } else if (!RegCreateKeyExW(HKEY_CURRENT_USER, VX_REG_TRAY, 0, NULL, 0, KEY_SET_VALUE, NULL, &k, NULL)) {
        no = 1;
        RegSetValueExW(k, L"NoSteamService", 0, REG_DWORD, (const BYTE *)&no, sizeof(no));
        RegCloseKey(k);
    }
    asking = FALSE;
}

/* only what comes while the icon runs is shown (show FALSE: what is there
 * already counts as seen):
 *   Hint     a program VistaExt left alone failed for something this Windows
 *            lacks (events.c, hint_missing)
 *   Report   a new error report (reports.c, tell_user), for the user of the
 *            session the program ran in */
static void service_tips(BOOL show)
{
    static DWORD hint, report, steam;
    WCHAR t[400], dir[MAX_PATH], again[MAX_PATH], tip[256];
    DWORD id, session;
    id = service_tip(L"Hint", L"HintId", t, 400);
    if (id && id != hint && show && t[0]) balloon(L"A program could not run", t, NIIF_WARNING);
    hint = id;
    id = vx_setting(VX_STEAM_ID, 0);
    if (id && id != steam && show) PostMessageW(g_wnd, WM_STEAM, 0, 0);
    steam = id;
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
    if (argv && argc > 1 && !vx_wcsicmp(argv[1], L"/start")) return start_file();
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
    copy_init(g_wnd);
    if (!g_added && FindWindowW(L"Shell_TrayWnd", NULL)) SetTimer(g_wnd, ID_RETRY, 2000, NULL);
    for (i = 1; argv && i < argc; i++) {        /* tests: open one at once, for a picture */
        int menu = !vx_wcsicmp(argv[i], L"/showmenu");
        if (menu || !vx_wcsicmp(argv[i], L"/showflyout")) {
            RECT a;
            ui_work_area(&a);
            PostMessageW(g_wnd, WM_TRAY, MAKEWPARAM(a.right - 60, a.bottom), menu ? WM_CONTEXTMENU : NIN_SELECT);
        }
    }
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
    HANDLE evs[2], news;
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
        if ((news = copy_watch())) {               /* new diagnostics to copy (last in the list) */
            HANDLE all[3];
            all[0] = evs[0]; all[1] = evs[1];
            all[nev] = news;
            w = MsgWaitForMultipleObjects(nev + 1, all, FALSE, INFINITE, QS_ALLINPUT);
            if (w == WAIT_OBJECT_0 + nev) { copy_changed(); continue; }
        } else
        w = MsgWaitForMultipleObjects(nev, evs, FALSE, INFINITE, QS_ALLINPUT);
        if (nev && w < WAIT_OBJECT_0 + nev) {
            BOOL on = g_s.on, rs = g_s.restart;
            DWORD wt = g_s.waiting;
            WCHAR v[40];
            if (w == WAIT_OBJECT_0) {
                armed = FALSE;
                later_armed = FALSE;          /* RestoreLater may have been made or removed: opened again */
            } else later_armed = FALSE;
            vx_wcscpyn(v, g_s.ver, 40);
            read_state();
            if (on != g_s.on || rs != g_s.restart || wt != g_s.waiting || vx_wcsicmp(v, g_s.ver)) update_icon(FALSE);
            flyout_update(&g_s);
            service_tips(TRUE);
            continue;
        }
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) return 0;
            if (flyout_message(&msg)) continue;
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
