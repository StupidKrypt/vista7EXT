/* VistaExt (vxcenter.exe) - the window the Start menu's "VistaExt" opens:
 *  - VistaExt on or off for the whole system (the compatibility layer; also
 *    in Safe Mode, where the service does not run),
 *  - pick a program (or folder), choose which Windows version it should see,
 *    and make it run on Vista / 7 / 8,
 *  - it starts the tray icon (as the signed-in user) if it is not running.
 * Also sets up the Explorer right-click entries and the Start menu folder
 * (/register, /unregister). */
#include "../vxpatch/patchlib.h"
#include "../common/userrun.h"
#include "../common/diag.h"
#include "../common/ui.h"
#include "../common/prereq.h"
#include "../common/setupkind.h"
#include <commctrl.h>
#include <commdlg.h>
#include <shlobj.h>
#include <shellapi.h>
#include <objbase.h>
#include <exdisp.h>
#include <shldisp.h>
#include <servprov.h>
#include <shlguid.h>

enum { IDC_PATH = 100, IDC_BROWSE, IDC_BROWSEDIR, IDC_VER, IDC_WV2, IDC_CHROMIUM, IDC_ARGS,
       IDC_CHECK, IDC_APPLY, IDC_UNDO, IDC_RUN, IDC_CLOSE, IDC_LOG, IDC_STATUS, IDC_ONOFF, IDC_ONTEXT, IDC_DIAG,
       IDC_MORE, IDC_UPDATES, IDC_VIEWLOG };

#define CHROMIUM_ARGS VXP_CHROMIUM_ARGS

#define WM_VX_DONE (WM_APP + 1)
#define WM_VX_SWITCHED (WM_APP + 2)   /* the on/off switch finished: wp = it worked, lp = restart needed */

static HWND g_wnd, g_log;
static volatile LONG g_busy;    /* a check/apply/undo runs on the worker thread */
static HFONT g_font;
static WCHAR g_path[MAX_PATH];
static WCHAR g_custom[40];    /* the program's own version given by number ("VER:..."), if any */
static BOOL g_isdir;

static HWND item(int id) { return GetDlgItem(g_wnd, id); }
static BOOL is_on(void) { return vx_setting(L"Enabled", 1) != 0; }
static void update_controls(void);
static void show_more(BOOL on);
static BOOL g_more;             /* "More" is open */

/* ---- log pane ------------------------------------------------------------ */
static void log_line(void *ctx, const WCHAR *line)
{
    int n = GetWindowTextLengthW(g_log);
    SendMessageW(g_log, EM_SETSEL, n, n);
    SendMessageW(g_log, EM_REPLACESEL, FALSE, (LPARAM)line);
    SendMessageW(g_log, EM_REPLACESEL, FALSE, (LPARAM)L"\r\n");
}

static void log_clear(void) { SetWindowTextW(g_log, L""); }

static void status(const WCHAR *s) { SetWindowTextW(item(IDC_STATUS), s); }

/* ---- settings <-> controls ------------------------------------------------ */
static void settings_key_path(WCHAR *out)
{
    vx_wcscpyn(out, g_path, MAX_PATH);
    if (g_isdir) {
        SIZE_T n = vx_wcslen(out);
        if (n && out[n - 1] != '\\') vx_wcscatn(out, L"\\", MAX_PATH);
    }
}

static void load_settings(void)
{
    WCHAR key[MAX_PATH], probe[MAX_PATH + 4], layer[600] = L"";
    vx_layer l;
    int i, sel = 0;
    settings_key_path(key);
    vx_wcscpyn(probe, key, MAX_PATH);
    if (g_isdir) vx_wcscatn(probe, L"x", MAX_PATH + 4);   /* lookup walks up to the folder */
    if (!vx_lookup_layer(probe, layer, 600) && vxp_recommend(g_path, layer, 600) | (layer[0] != 0))
        status(L"Recommended settings for this program are selected. Click Apply.");
    vx_parse_layer(layer, &l);
    /* 0: the global setting, 1: the real version, then the presets, then
     * (only if this program has one) its own version given by number */
    {
        HWND cb = item(IDC_VER);
        while (SendMessageW(cb, CB_GETCOUNT, 0, 0) > vx_osver_count + 2) SendMessageW(cb, CB_DELETESTRING, vx_osver_count + 2, 0);
        g_custom[0] = 0;
        if (l.real) sel = 1;
        for (i = 0; i < vx_osver_count; i++) if (l.ver == &vx_osvers[i]) sel = i + 2;
        if (l.ver == &l.custom) {
            WCHAR t[80];
            vx_wcscpyn(g_custom, l.customtok, 40);
            wsprintfW(t, L"Custom: %u.%u.%u", l.custom.major, l.custom.minor, l.custom.build);
            SendMessageW(cb, CB_ADDSTRING, 0, (LPARAM)t);
            sel = vx_osver_count + 2;
        }
        SendMessageW(cb, CB_SETCURSEL, sel, 0);
    }
    CheckDlgButton(g_wnd, IDC_WV2, l.webview2 ? BST_CHECKED : BST_UNCHECKED);
    {
        /* split off the Chromium preset so it shows as the checkbox */
        WCHAR *a = l.args;
        SIZE_T cl = vx_wcslen(CHROMIUM_ARGS);
        BOOL chromium = !vx_wcsnicmp(a, CHROMIUM_ARGS, cl) && (a[cl] == 0 || a[cl] == ' ');
        CheckDlgButton(g_wnd, IDC_CHROMIUM, chromium ? BST_CHECKED : BST_UNCHECKED);
        if (chromium) { a += cl; while (*a == ' ') a++; }
        SetWindowTextW(item(IDC_ARGS), a);
    }
}

static void read_controls(WCHAR *layer, SIZE_T cch)
{
    WCHAR args[512], all[600];
    int sel = (int)SendMessageW(item(IDC_VER), CB_GETCURSEL, 0, 0);
    GetWindowTextW(item(IDC_ARGS), args, 512);
    all[0] = 0;
    if (IsDlgButtonChecked(g_wnd, IDC_CHROMIUM)) vx_wcscatn(all, CHROMIUM_ARGS, 600);
    if (args[0]) { if (all[0]) vx_wcscatn(all, L" ", 600); vx_wcscatn(all, args, 600); }
    {
        vx_osver cv;
        WCHAR tok[40], csd[24];
        const vx_osver *v = NULL;
        if (sel == 1) v = &vx_osver_real;
        else if (sel >= 2 && sel < vx_osver_count + 2) v = &vx_osvers[sel - 2];
        else if (sel == vx_osver_count + 2 && g_custom[0] && vx_parse_custom(g_custom, &cv, tok, 40, csd, 24)) v = &cv;
        vx_make_layer(layer, cch, v, IsDlgButtonChecked(g_wnd, IDC_WV2), all);
    }
}

/* a 64-bit program on 32-bit Windows: nothing can make it run */
static BOOL too_new_for_32bit(const WCHAR *path)
{
    HANDLE h;
    DWORD got, pe;
    BYTE b[4];
    WORD machine = 0;
    if (sizeof(void *) == 8) return FALSE;                  /* (this window is 32-bit only on 32-bit Windows) */
    h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return FALSE;
    if (SetFilePointer(h, 0x3C, NULL, FILE_BEGIN) == 0x3C && ReadFile(h, &pe, 4, &got, NULL) && got == 4 && pe < 0x10000000 &&
        SetFilePointer(h, (LONG)pe, NULL, FILE_BEGIN) == pe && ReadFile(h, b, 4, &got, NULL) && got == 4 &&
        b[0] == 'P' && b[1] == 'E' && !b[2] && !b[3])
        if (!ReadFile(h, &machine, 2, &got, NULL) || got != 2) machine = 0;
    CloseHandle(h);
    return machine == 0x8664 /* x64 */ || machine == 0xAA64 /* ARM64 */;
}

static BOOL take_path(void)
{
    WCHAR raw[MAX_PATH];
    DWORD a;
    SIZE_T n;
    GetWindowTextW(item(IDC_PATH), raw, MAX_PATH);
    n = vx_wcslen(raw);
    if (n > 1 && raw[0] == '"' && raw[n - 1] == '"') { raw[n - 1] = 0; memmove(raw, raw + 1, n * sizeof(WCHAR)); }
    if (!raw[0] || !GetFullPathNameW(raw, MAX_PATH, g_path, NULL) ||
        (a = GetFileAttributesW(g_path)) == INVALID_FILE_ATTRIBUTES) {
        status(L"Choose a program (.exe) or a folder first: click Program... or Folder...");
        return FALSE;
    }
    g_isdir = (a & FILE_ATTRIBUTE_DIRECTORY) != 0;
    n = vx_wcslen(g_path);
    if (g_isdir && n > 3 && g_path[n - 1] == '\\') g_path[n - 1] = 0;
    update_controls();
    if (!g_isdir && too_new_for_32bit(g_path)) {
        status(L"This is a 64-bit program, and this Windows is 32-bit: it cannot run here, also not with VistaExt. "
               L"Look for a 32-bit (x86) version of it.");
        return FALSE;
    }
    return TRUE;
}

static void summarize(const vxp_stats *st, BOOL dry)
{
    WCHAR s[300];
    if (st->failed)
        wsprintfW(s, L"%d file(s) could not be changed. Close the program, then try again.", st->failed);
    else if (st->unsupported)
        wsprintfW(s, L"This program needs %d function(s) that VistaExt does not have. It may not start, "
                     L"or a part of it may not work. They are listed below.", st->unsupported);
    else if (st->patched)
        wsprintfW(s, dry ? L"Ready: %d file(s) will be adjusted when you click Apply."
                         : L"Done: %d file(s) adjusted. The program should now run.", st->patched);
    else
        wsprintfW(s, dry ? L"No changes needed for this Windows version." : L"Settings saved. The program should now run.");
    status(s);
    if ((st->failed || st->unsupported) && !g_more) show_more(TRUE);
}

/* ---- work on a worker thread ----------------------------------------------
 * Checking or patching a large program (Chromium-based apps have 100+ MB
 * DLLs) takes a while; the window stays responsive meanwhile, and its
 * controls are disabled so only one job runs at a time. */
enum { OP_CHECK, OP_APPLY, OP_UNDO };
typedef struct {
    int op;
    BOOL isdir;
    WCHAR path[MAX_PATH], key[MAX_PATH], layer[600];
    vxp_stats st;
    int restored, failed;
} work;

static DWORD WINAPI worker(LPVOID p)
{
    work *w = p;
    LONG r;
    if (w->op != OP_CHECK) vxp_work_begin(INFINITE);        /* (the service may be at work) */
    switch (w->op) {
    case OP_CHECK:
        if (w->isdir) vxp_process_dir(w->path, VXP_DRYRUN, log_line, NULL, &w->st);
        else vxp_process_file(w->path, VXP_DRYRUN, log_line, NULL, &w->st);
        break;
    case OP_APPLY: {
        DWORD flags = vxp_flags_for_layer(w->layer);  /* settings need VistaExt loaded */
        flags |= vxp_mode_for(w->path) | VXP_USER;   /* the user's choice: kept as it is */
        if ((flags & VXP_MEMORY) && !w->isdir && vxp_folder_needs(w->path)) flags |= VXP_REGALL;
        if (w->isdir) vxp_process_dir(w->path, flags, log_line, NULL, &w->st);
        else vxp_process_file(w->path, flags, log_line, NULL, &w->st);
        if ((r = vx_choose_layer(w->key, w->layer))) {
            WCHAR m[120];
            wsprintfW(m, L"Could not save the settings (error %d).", (int)r);
            log_line(NULL, m);
            w->st.failed++;
        } else if (w->layer[0]) {
            WCHAR m[700];
            wsprintfW(m, L"Settings saved: %s", w->layer);
            log_line(NULL, m);
        }
        break;
    }
    case OP_UNDO:
        if (w->isdir) w->restored = vxp_restore_dir(w->path, log_line, NULL, &w->failed);
        else if ((w->restored = vxp_restore_file(w->path, log_line, NULL)) < 0) { w->restored = 0; w->failed = 1; }
        vx_choose_layer(w->key, L"OFF");     /* the service leaves it alone from now on */
        break;
    }
    if (w->op != OP_CHECK) vxp_work_end();
    PostMessageW(g_wnd, WM_VX_DONE, 0, (LPARAM)w);
    return 0;
}

/* What can be used now: nothing that changes files while a job runs, and no
 * program settings while VistaExt is off (its DLLs are moved away then, so
 * every program would seem to need things VistaExt lacks). */
static void update_controls(void)
{
    static const int settings[] = { IDC_VER, IDC_WV2, IDC_CHROMIUM, IDC_ARGS, IDC_CHECK, IDC_APPLY, IDC_UNDO };
    static const int always[] = { IDC_PATH, IDC_BROWSE, IDC_BROWSEDIR, IDC_ONOFF };
    BOOL idle = !g_busy, usable = idle && is_on();
    unsigned i;
    for (i = 0; i < sizeof(settings) / sizeof(settings[0]); i++) EnableWindow(item(settings[i]), usable);
    for (i = 0; i < sizeof(always) / sizeof(always[0]); i++) EnableWindow(item(always[i]), idle);
    EnableWindow(item(IDC_RUN), idle && !g_isdir);
}

static void set_busy(BOOL on)
{
    g_busy = on;
    update_controls();
}

static void start_work(int op)
{
    work *w;
    HANDLE t;
    if (g_busy || !take_path()) return;
    if (!is_on()) { status(L"VistaExt is off. Turn it on to set up programs."); return; }
    if (op == OP_APPLY && vxp_off_limits(g_path)) {
        status(L"VistaExt does not change Windows' own folder or a whole drive. Choose the program's own folder.");
        return;
    }
    if (!(w = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*w)))) return;
    w->op = op;
    w->isdir = g_isdir;
    vx_wcscpyn(w->path, g_path, MAX_PATH);
    settings_key_path(w->key);
    if (op == OP_APPLY) read_controls(w->layer, 600);
    log_clear();
    status(op == OP_CHECK ? L"Checking..." : op == OP_APPLY ? L"Making the changes..." : L"Putting the original files back...");
    set_busy(TRUE);
    if (!(t = CreateThread(NULL, 0, worker, w, 0, NULL))) {
        set_busy(FALSE);
        HeapFree(GetProcessHeap(), 0, w);
        status(L"Windows could not start this. Close some programs and try again.");
        return;
    }
    CloseHandle(t);
}

static void work_done(work *w)
{
    WCHAR m[160];
    set_busy(FALSE);
    switch (w->op) {
    case OP_CHECK: summarize(&w->st, TRUE); break;
    case OP_APPLY: summarize(&w->st, FALSE); break;
    case OP_UNDO:
        if (w->failed) wsprintfW(m, L"%d file(s) restored, %d could not be: close the program and click Undo changes again.", w->restored, w->failed);
        else wsprintfW(m, L"Undone: %d file(s) restored and the settings removed.", w->restored);
        status(m);
        load_settings();
        break;
    }
    HeapFree(GetProcessHeap(), 0, w);
}

static void run_check(void) { start_work(OP_CHECK); }
static void run_apply(void) { start_work(OP_APPLY); }
static void run_undo(void) { start_work(OP_UNDO); }

/* ---- starting the program as the normal user ------------------------------
 * This window runs as administrator, and a program it started directly
 * would too (no sandbox in browsers, no drag and drop from Explorer). Ask
 * Explorer, which runs as the user, to start it instead. */

static void run_program(void)
{
    WCHAR dir[MAX_PATH];
    SIZE_T n;
    if (g_busy || !take_path() || g_isdir) return;
    vx_wcscpyn(dir, g_path, MAX_PATH);
    n = vx_wcslen(dir);
    while (n && dir[n - 1] != '\\') n--;
    if (n > 3) n--;                                   /* drop the backslash, but keep "C:\\" */
    dir[n] = 0;
    if (!vx_run_as_user(g_path, NULL, dir)) ShellExecuteW(g_wnd, NULL, g_path, NULL, dir, SW_SHOWNORMAL);
}

static void browse_file(void)
{
    OPENFILENAMEW ofn;
    WCHAR f[MAX_PATH] = L"";
    vx_memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_wnd;
    ofn.lpstrFilter = L"Programs (*.exe)\0*.exe\0All files\0*.*\0";
    ofn.lpstrFile = f;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY;
    if (GetOpenFileNameW(&ofn)) {
        SetWindowTextW(item(IDC_PATH), f);
        if (take_path()) { load_settings(); run_check(); }
    }
}

static void browse_dir(void)
{
    BROWSEINFOW bi;
    PIDLIST_ABSOLUTE pidl;
    WCHAR f[MAX_PATH];
    vx_memset(&bi, 0, sizeof(bi));
    bi.hwndOwner = g_wnd;
    bi.lpszTitle = L"Choose the folder of the program. Every program in it gets the same settings.";
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    if ((pidl = SHBrowseForFolderW(&bi))) {
        if (SHGetPathFromIDListW(pidl, f)) {
            SetWindowTextW(item(IDC_PATH), f);
            if (take_path()) { load_settings(); run_check(); }
        }
        CoTaskMemFree(pidl);
    }
}

/* ---- VistaExt on / off --------------------------------------------------------
 * The same switch as the tray icon's: asks VistaExt's service, and where it
 * is not running (Safe Mode, or installed without it) runs
 * "vxauto.exe /disable" or "/enable" itself (this window already runs as
 * administrator). On a worker thread: switching moves files and puts patched
 * programs back, which takes a few seconds. */
static void tool_path(const WCHAR *exe, WCHAR *out)
{
    SIZE_T n;
    GetModuleFileNameW(NULL, out, MAX_PATH);
    n = vx_wcslen(out);
    while (n && out[n - 1] != '\\') n--;
    out[n] = 0;
    vx_wcscatn(out, exe, MAX_PATH);
}

static void show_onoff(void)
{
    BOOL on = is_on(), rs = vx_restart_state() > 0;
    WCHAR t[200];
    wsprintfW(t, on ? L"VistaExt is ON: programs made for newer Windows can run on this PC.%s"
                    : L"VistaExt is OFF: Windows works exactly as it does without VistaExt.%s",
              rs ? L" Restart Windows to finish the last change." : L"");
    SetWindowTextW(item(IDC_ONTEXT), t);
    SetWindowTextW(item(IDC_ONOFF), on ? L"Turn off" : L"Turn on");
    update_controls();
}

static DWORD WINAPI switch_worker(LPVOID p)
{
    BOOL on = p != NULL, ok = FALSE, restart = FALSE;
    WCHAR rep[512], exe[MAX_PATH], cmd[MAX_PATH + 32];
    const WCHAR *req = on ? L"ENABLE" : L"DISABLE";
    if (vx_pipe_call(req, rep, 512, 600000, FALSE))       /* a switch can take minutes */
        ok = vx_wcsnicmp(rep, L"error=", 6) != 0;
    if (!ok) {                                 /* no service: do it here */
        STARTUPINFOW si;
        PROCESS_INFORMATION pi;
        DWORD code = 1;
        tool_path(L"vxauto.exe", exe);
        wsprintfW(cmd, L"\"%s\" %s", exe, on ? L"/enable" : L"/disable");
        vx_memset(&si, 0, sizeof(si));
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        if (CreateProcessW(exe, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
            WaitForSingleObject(pi.hProcess, 300000);
            GetExitCodeProcess(pi.hProcess, &code);
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
        ok = code == 0 || code == 3;          /* 3: done, Windows must restart to finish */
        restart = code == 3;
    }
    PostMessageW(g_wnd, WM_VX_SWITCHED, ok, restart);
    return 0;
}

static void run_switch(void)
{
    BOOL on = is_on();
    HANDLE t;
    if (g_busy) return;
    if (on && MessageBoxW(g_wnd, L"Turn VistaExt off?\n\nWindows then works exactly as it does without VistaExt: "
                                 L"programs that need it will not start until you turn it on again. Your settings "
                                 L"are kept.", L"VistaExt", MB_YESNO | MB_ICONQUESTION) != IDYES)
        return;
    set_busy(TRUE);
    status(on ? L"Turning VistaExt off..." : L"Turning VistaExt on...");
    if (!(t = CreateThread(NULL, 0, switch_worker, on ? NULL : (LPVOID)1, 0, NULL))) {
        set_busy(FALSE);
        status(L"Windows could not start this. Close some programs and try again.");
        return;
    }
    CloseHandle(t);
}

static void switched(BOOL ok, BOOL restart)
{
    BOOL on = is_on();
    set_busy(FALSE);
    show_onoff();
    if (!ok) status(L"VistaExt could not be switched completely. Restart Windows and try again (More > View log has the details).");
    else if (restart || vx_restart_state() > 0) status(L"Done. Some files were in use: restart Windows to finish.");
    else status(on ? L"VistaExt is on." : L"VistaExt is off. Programs that are running keep it until they are closed.");
}

/* "Save diagnostics": vx-diagnostics.cmd makes a snapshot in the diagnostics
 * folder (src/common/diag.h) and opens the folder; its window shows the
 * progress. This window runs as administrator, so the script does too. */
static void save_diagnostics(void)
{
    WCHAR script[MAX_PATH], sys[MAX_PATH], args[MAX_PATH + 20];
    tool_path(L"vx-diagnostics.cmd", script);
    if (GetFileAttributesW(script) == INVALID_FILE_ATTRIBUTES) {
        MessageBoxW(g_wnd, L"vx-diagnostics.cmd is missing from VistaExt's folder. Install VistaExt again.", L"VistaExt",
                    MB_ICONWARNING);
        return;
    }
    GetSystemDirectoryW(sys, MAX_PATH);
    vx_wcscatn(sys, L"\\cmd.exe", MAX_PATH);
    wsprintfW(args, L"/c \"\"%s\"\"", script);
    if ((INT_PTR)ShellExecuteW(g_wnd, NULL, sys, args, NULL, SW_SHOWNORMAL) <= 32)
        MessageBoxW(g_wnd, L"The diagnostics could not be started.", L"VistaExt", MB_ICONWARNING);
    else status(L"Saving diagnostics: see the window that opened. The folder opens when it is done.");
}

/* the tray icon belongs to the signed-in user: started through Explorer, not
 * as administrator like this window */
static void ensure_tray(void)
{
    WCHAR exe[MAX_PATH];
    if (FindWindowW(L"VistaExtTray", NULL)) return;
    tool_path(L"vxtray.exe", exe);
    if (GetFileAttributesW(exe) == INVALID_FILE_ATTRIBUTES) return;
    vx_run_as_user(exe, NULL, NULL);
}

/* ---- window -------------------------------------------------------------- */
#define WIN_W 588
#define PAD   12
#define ROW_W (WIN_W - 2 * PAD)

/* The window has what most people need; "More" opens the rest below it: the
 * program's other settings, the details of the last check, and help. */
static HWND g_extra[16];        /* the controls under "More" */
static int g_nextra;
static BOOL g_building_extra;
static int g_short, g_tall;     /* the window's height without and with them */

static HWND add(const WCHAR *cls, const WCHAR *text, DWORD style, int x, int y, int w, int h, int id, DWORD ex)
{
    HWND c = ui_add(g_wnd, cls, text, (g_building_extra ? 0 : WS_VISIBLE) | style, ex, x, y, w, h, id, g_font);
    if (g_building_extra && g_nextra < (int)(sizeof(g_extra) / sizeof(g_extra[0]))) g_extra[g_nextra++] = c;
    return c;
}

static void show_more(BOOL on)
{
    int i;
    g_more = on;
    for (i = 0; i < g_nextra; i++) ShowWindow(g_extra[i], on ? SW_SHOW : SW_HIDE);
    SetWindowTextW(item(IDC_MORE), on ? L"Less" : L"More...");
    ui_fit_and_center(g_wnd, WIN_W, on ? g_tall : g_short);
}

/* each part adds its controls at y and returns where the next part starts */
static int build_switch(int y)
{
    add(L"BUTTON", L"VistaExt for the whole PC", BS_GROUPBOX, PAD, y, ROW_W, 60, -1, 0);
    add(L"STATIC", L"", SS_LEFT, 24, y + 18, 420, 38, IDC_ONTEXT, 0);
    add(L"BUTTON", L"", WS_TABSTOP, 466, y + 20, 100, 26, IDC_ONOFF, 0);
    return y + 72;
}

static int build_program(int y)
{
    HWND ver;
    int i;
    add(L"STATIC", L"Program or folder:", 0, PAD, y + 3, 166, 18, -1, 0);
    add(L"EDIT", g_path, WS_TABSTOP | ES_AUTOHSCROLL, 180, y, 250, 23, IDC_PATH, WS_EX_CLIENTEDGE);
    add(L"BUTTON", L"Program...", WS_TABSTOP, 436, y - 1, 70, 25, IDC_BROWSE, 0);
    add(L"BUTTON", L"Folder...", WS_TABSTOP, 510, y - 1, 66, 25, IDC_BROWSEDIR, 0);
    y += 32;
    add(L"STATIC", L"Windows version it is told:", 0, PAD, y + 3, 166, 18, -1, 0);
    ver = add(WC_COMBOBOXW, L"", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 180, y, 250, 200, IDC_VER, 0);
    SendMessageW(ver, CB_ADDSTRING, 0, (LPARAM)L"Same as all programs (tray icon)");
    SendMessageW(ver, CB_ADDSTRING, 0, (LPARAM)L"This Windows' own version (no change)");
    for (i = 0; i < vx_osver_count; i++) SendMessageW(ver, CB_ADDSTRING, 0, (LPARAM)vx_osvers[i].label);
    SendMessageW(ver, CB_SETCURSEL, 0, 0);
    return y + 38;
}

static int build_buttons(int y)
{
    add(L"BUTTON", L"Apply", WS_TABSTOP | BS_DEFPUSHBUTTON, PAD, y, 90, 28, IDC_APPLY, 0);
    add(L"BUTTON", L"Run program", WS_TABSTOP, 108, y, 100, 28, IDC_RUN, 0);
    add(L"BUTTON", L"Undo changes", WS_TABSTOP, 214, y, 110, 28, IDC_UNDO, 0);
    add(L"BUTTON", L"More...", WS_TABSTOP, 386, y, 90, 28, IDC_MORE, 0);
    add(L"BUTTON", L"Close", WS_TABSTOP, 482, y, 94, 28, IDC_CLOSE, 0);
    y += 38;
    add(L"STATIC", L"Choose the program that does not start, then click Apply.", SS_LEFT | SS_NOPREFIX, PAD, y, ROW_W, 36,
        IDC_STATUS, 0);
    return y + 42;
}

static int build_more(int y)
{
    int room = ui_room(g_wnd) - (y + 112 + 36 + 8), log = 150;
    if (room < log) log = room > 48 ? room : 48;       /* a low screen: the details get less */
    add(L"BUTTON", L"More settings for this program", BS_GROUPBOX, PAD, y, ROW_W, 104, -1, 0);
    add(L"BUTTON", L"Browser or Electron app (Chromium): turn off its sandbox and GPU use",
        WS_TABSTOP | BS_AUTOCHECKBOX, 24, y + 20, 540, 20, IDC_CHROMIUM, 0);
    add(L"BUTTON", L"Uses Microsoft WebView2 (set it up first with vx-webview2-setup)",
        WS_TABSTOP | BS_AUTOCHECKBOX, 24, y + 44, 540, 20, IDC_WV2, 0);
    add(L"STATIC", L"Extra start-up options:", 0, 24, y + 73, 152, 18, -1, 0);
    add(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, 180, y + 70, 384, 23, IDC_ARGS, WS_EX_CLIENTEDGE);
    y += 112;
    g_log = add(L"EDIT", L"", WS_TABSTOP | WS_VSCROLL | WS_HSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | ES_AUTOHSCROLL,
                PAD, y, ROW_W, log, IDC_LOG, WS_EX_CLIENTEDGE);
    SendMessageW(g_log, EM_SETLIMITTEXT, 0, 0);   /* no 32K cut-off for big folders */
    y += log + 8;
    add(L"BUTTON", L"Check again", WS_TABSTOP, PAD, y, 100, 26, IDC_CHECK, 0);
    add(L"BUTTON", L"Missing updates...", WS_TABSTOP, 218, y, 124, 26, IDC_UPDATES, 0);
    add(L"BUTTON", L"View log", WS_TABSTOP, 348, y, 90, 26, IDC_VIEWLOG, 0);
    add(L"BUTTON", L"Save diagnostics...", WS_TABSTOP, 444, y, 132, 26, IDC_DIAG, 0);
    return y + 36;
}

static void build_ui(void)
{
    int y = build_switch(PAD);
    y = build_program(y);
    g_short = build_buttons(y);
    g_building_extra = TRUE;
    g_tall = build_more(g_short);
    g_building_extra = FALSE;
    show_onoff();                       /* (needs all controls: it enables or greys them) */
}

/* Microsoft updates this PC lacks (prereq.h) */
static void show_updates(void)
{
    WCHAR list[1600], m[2200];
    if (!prereq_missing(list, 1600)) {
        MessageBoxW(g_wnd, L"This PC has the Microsoft updates VistaExt looks for.", L"VistaExt", MB_ICONINFORMATION);
        return;
    }
    vx_wcscpyn(m, L"Many programs need these updates from Microsoft, which this PC does not have:\n\n", 2200);
    vx_wcscatn(m, list, 2200);
    vx_wcscatn(m, L"\n\n" PREREQ_WHERE, 2200);
    MessageBoxW(g_wnd, m, L"VistaExt", MB_ICONINFORMATION);
}

static void view_log(void)
{
    WCHAR log[MAX_PATH], arg[MAX_PATH + 4], exe[MAX_PATH];
    if (!vx_shared_folder(VX_FOLDER_PROGRAMDATA, log)) return;
    vx_wcscatn(log, L"\\VistaExt\\VistaExt.log", MAX_PATH);
    if (GetFileAttributesW(log) == INVALID_FILE_ATTRIBUTES) {
        MessageBoxW(g_wnd, L"Nothing has been logged yet.", L"VistaExt", MB_ICONINFORMATION);
        return;
    }
    wsprintfW(arg, L"\"%s\"", log);
    GetSystemDirectoryW(exe, MAX_PATH);
    vx_wcscatn(exe, L"\\notepad.exe", MAX_PATH);
    if (!vx_run_as_user(exe, arg, NULL)) ShellExecuteW(g_wnd, NULL, exe, arg, NULL, SW_SHOWNORMAL);
}

static LRESULT CALLBACK wndproc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDC_BROWSE: browse_file(); return 0;
        case IDC_BROWSEDIR: browse_dir(); return 0;
        case IDC_CHECK: run_check(); return 0;
        case IDC_APPLY: run_apply(); return 0;
        case IDC_UNDO:
            if (!g_busy && MessageBoxW(h, L"Put back the original files and remove the VistaExt settings?", L"VistaExt",
                            MB_YESNO | MB_ICONQUESTION) == IDYES) run_undo();
            return 0;
        case IDC_RUN: run_program(); return 0;
        case IDC_ONOFF: run_switch(); return 0;
        case IDC_DIAG: save_diagnostics(); return 0;
        case IDC_MORE: show_more(!g_more); return 0;
        case IDC_UPDATES: show_updates(); return 0;
        case IDC_VIEWLOG: view_log(); return 0;
        case IDC_CLOSE: case IDCANCEL: SendMessageW(h, WM_CLOSE, 0, 0); return 0;
        case IDOK: run_apply(); return 0;
        }
        break;
    case WM_ACTIVATE:                   /* the tray icon may have switched VistaExt on or off meanwhile */
        if (LOWORD(wp) != WA_INACTIVE) show_onoff();
        break;
    case WM_CTLCOLORSTATIC:
        if ((HWND)lp == g_log) return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
        break;
    case WM_VX_DONE: work_done((work *)lp); return 0;
    case WM_VX_SWITCHED: switched((BOOL)wp, (BOOL)lp); return 0;
    case WM_CLOSE:
        /* closing now would stop the worker in the middle of writing a file */
        if (g_busy) { status(L"Please wait: VistaExt is still working on the files."); return 0; }
        DestroyWindow(h);
        return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

/* ---- Explorer integration ------------------------------------------------ */
/* Start menu (all users): a folder "VistaExt" with two entries - VistaExt
 * (this window: the on/off switch, also in Safe Mode, and the settings; it
 * starts the tray icon) and its uninstaller. Earlier versions put their
 * shortcuts straight into Programs: those are removed. */
static const WCHAR *g_old_links[] = {
    L"VistaExt Center.lnk", L"VistaExt tray icon.lnk", L"Turn off VistaExt (also in Safe Mode).lnk",
};
#define SM_FOLDER L"VistaExt"

static void link_path(const WCHAR *sub, const WCHAR *name, WCHAR *out)
{
    out[0] = 0;
    vx_shared_folder(VX_FOLDER_COMMON_PROGRAMS, out);
    if (sub) { vx_wcscatn(out, L"\\", MAX_PATH); vx_wcscatn(out, sub, MAX_PATH); }
    if (name) { vx_wcscatn(out, L"\\", MAX_PATH); vx_wcscatn(out, name, MAX_PATH); }
}

static void make_link(const WCHAR *lnk, const WCHAR *target, const WCHAR *args, const WCHAR *desc, const WCHAR *icon)
{
    IShellLinkW *sl;
    IPersistFile *pf;
    if (FAILED(CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void **)&sl))) return;
    sl->lpVtbl->SetPath(sl, target);
    sl->lpVtbl->SetArguments(sl, args);
    sl->lpVtbl->SetDescription(sl, desc);
    if (icon) sl->lpVtbl->SetIconLocation(sl, icon, 0);
    if (SUCCEEDED(sl->lpVtbl->QueryInterface(sl, &IID_IPersistFile, (void **)&pf))) {
        pf->lpVtbl->Save(pf, lnk, TRUE);
        pf->lpVtbl->Release(pf);
    }
    sl->lpVtbl->Release(sl);
}

/* the Explorer entries and .msi double-click (patchlib, shared with the
 * on/off switch: added only while VistaExt is on, so an update over a
 * switched-off VistaExt leaves it off), and the Start menu folder */
static int do_register(BOOL on)
{
    WCHAR exe[MAX_PATH], dir[MAX_PATH], lnk[MAX_PATH], target[MAX_PATH], sys[MAX_PATH], args[MAX_PATH + 40];
    SIZE_T n;
    unsigned i;
    GetModuleFileNameW(NULL, exe, MAX_PATH);
    vx_wcscpyn(dir, exe, MAX_PATH);
    n = vx_wcslen(dir);
    while (n && dir[n - 1] != '\\') n--;
    dir[n] = 0;
    vxp_shell_entries(on && vx_setting(L"Enabled", 1) != 0, dir);
    for (i = 0; i < sizeof(g_old_links) / sizeof(g_old_links[0]); i++) {
        link_path(NULL, g_old_links[i], lnk);
        DeleteFileW(lnk);
    }
    link_path(SM_FOLDER, L"VistaExt.lnk", lnk);
    DeleteFileW(lnk);
    link_path(SM_FOLDER, L"Uninstall VistaExt.lnk", lnk);
    DeleteFileW(lnk);
    link_path(SM_FOLDER, NULL, lnk);
    if (!on) { RemoveDirectoryW(lnk); return 0; }
    CreateDirectoryW(lnk, NULL);
    link_path(SM_FOLDER, L"VistaExt.lnk", lnk);
    make_link(lnk, exe, L"", L"Turn VistaExt on or off, and set up programs made for newer Windows", NULL);
    /* the uninstaller: VistaExtSetup.exe (it asks for administrator rights
     * itself), or uninstall.cmd where VistaExt was installed without it */
    vx_wcscpyn(target, dir, MAX_PATH);
    vx_wcscatn(target, L"VistaExtSetup.exe", MAX_PATH);
    link_path(SM_FOLDER, L"Uninstall VistaExt.lnk", lnk);
    if (GetFileAttributesW(target) != INVALID_FILE_ATTRIBUTES)
        make_link(lnk, target, L"/uninstall", L"Remove VistaExt from this PC", target);
    else {
        vx_wcscpyn(target, dir, MAX_PATH);
        vx_wcscatn(target, L"uninstall.cmd", MAX_PATH);
        GetSystemDirectoryW(sys, MAX_PATH);
        vx_wcscatn(sys, L"\\cmd.exe", MAX_PATH);
        wsprintfW(args, L"/c \"\"%s\"\"", target);
        if (GetFileAttributesW(target) != INVALID_FILE_ATTRIBUTES) {
            IShellLinkW *sl;
            make_link(lnk, sys, args, L"Remove VistaExt from this PC (run as administrator)", exe);
            /* uninstall.cmd needs administrator rights: "Run as administrator" */
            if (SUCCEEDED(CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void **)&sl))) {
                IPersistFile *pf;
                IShellLinkDataList *dl;
                if (SUCCEEDED(sl->lpVtbl->QueryInterface(sl, &IID_IPersistFile, (void **)&pf))) {
                    if (SUCCEEDED(pf->lpVtbl->Load(pf, lnk, STGM_READWRITE)) &&
                        SUCCEEDED(sl->lpVtbl->QueryInterface(sl, &IID_IShellLinkDataList, (void **)&dl))) {
                        DWORD f = 0;
                        dl->lpVtbl->GetFlags(dl, &f);
                        dl->lpVtbl->SetFlags(dl, f | SLDF_RUNAS_USER);
                        dl->lpVtbl->Release(dl);
                        pf->lpVtbl->Save(pf, lnk, TRUE);
                    }
                    pf->lpVtbl->Release(pf);
                }
                sl->lpVtbl->Release(sl);
            }
        }
    }
    return 0;
}

/* "Open with VistaExt" (Explorer's right-click menu, on a
 * program or a shortcut to one): the program's saved settings or the
 * recommended ones, patch or register it, then start it - as the signed-in
 * user, through Explorer, like a double-click (this runs as administrator;
 * a program that needs administrator rights asks for them itself). A
 * shortcut is followed: its program, arguments and folder. */
/* A shortcut made by Windows Installer ("advertised": Office and many others)
 * has no path in it, only the product and component; Windows Installer knows
 * where that is. (MsiGetShortcutTarget, MsiGetComponentPath) */
static BOOL installer_target(const WCHAR *lnk, WCHAR *target)
{
    WCHAR product[39], feature[39], component[39], path[MAX_PATH], dll[MAX_PATH];
    DWORD n = MAX_PATH;
    HMODULE m;
    BOOL ok = FALSE;
    UINT (WINAPI *shortcut)(LPCWSTR, LPWSTR, LPWSTR, LPWSTR);
    int (WINAPI *where)(LPCWSTR, LPCWSTR, LPWSTR, DWORD *);
    GetSystemDirectoryW(dll, MAX_PATH);
    vx_wcscatn(dll, L"\\msi.dll", MAX_PATH);
    if (!(m = LoadLibraryW(dll))) return FALSE;
    shortcut = (UINT (WINAPI *)(LPCWSTR, LPWSTR, LPWSTR, LPWSTR))(void *)GetProcAddress(m, "MsiGetShortcutTargetW");
    where = (int (WINAPI *)(LPCWSTR, LPCWSTR, LPWSTR, DWORD *))(void *)GetProcAddress(m, "MsiGetComponentPathW");
    if (shortcut && where && !shortcut(lnk, product, feature, component) &&
        where(product, component, path, &n) == 3 /* INSTALLSTATE_LOCAL */ && path[0]) {
        vx_wcscpyn(target, path, MAX_PATH);
        ok = TRUE;
    }
    FreeLibrary(m);
    return ok;
}

static BOOL read_shortcut(const WCHAR *lnk, WCHAR *target, WCHAR *args, int cargs, WCHAR *dir)
{
    IShellLinkW *sl;
    IPersistFile *pf;
    BOOL ok = FALSE;
    target[0] = args[0] = dir[0] = 0;
    if (FAILED(CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void **)&sl))) return FALSE;
    if (SUCCEEDED(sl->lpVtbl->QueryInterface(sl, &IID_IPersistFile, (void **)&pf))) {
        if (SUCCEEDED(pf->lpVtbl->Load(pf, lnk, STGM_READ))) {
            ok = sl->lpVtbl->GetPath(sl, target, MAX_PATH, NULL, 0) == S_OK && target[0];
            sl->lpVtbl->GetArguments(sl, args, cargs);
            sl->lpVtbl->GetWorkingDirectory(sl, dir, MAX_PATH);
        }
        pf->lpVtbl->Release(pf);
    }
    sl->lpVtbl->Release(sl);
    if (installer_target(lnk, target)) ok = TRUE;
    return ok;
}

static BOOL ends_with_i(const WCHAR *s, const WCHAR *end)
{
    SIZE_T n = vx_wcslen(s), e = vx_wcslen(end);
    return n >= e && !vx_wcsicmp(s + n - e, end);
}

static int do_run(const WCHAR *file)
{
    WCHAR layer[600], full[MAX_PATH], dir[MAX_PATH], m[MAX_PATH + 400], args[1024];
    vxp_stats st = { 0 };
    DWORD flags = 0;
    SIZE_T n;
    vx_layer l;
    BOOL saved;
    int r;
    if (!GetFullPathNameW(file, MAX_PATH, full, NULL)) return 2;
    args[0] = dir[0] = 0;
    if (ends_with_i(full, L".lnk")) {
        WCHAR lnk[MAX_PATH];
        vx_wcscpyn(lnk, full, MAX_PATH);
        if (!read_shortcut(lnk, full, args, 1024, dir)) {
            wsprintfW(m, L"%s\n\nThis shortcut does not lead to a file on this PC.", lnk);
            MessageBoxW(NULL, m, L"VistaExt", MB_ICONWARNING);
            return 2;
        }
    }
    if (!ends_with_i(full, L".exe") || GetFileAttributesW(full) == INVALID_FILE_ATTRIBUTES) {
        wsprintfW(m, L"%s\n\nThis is not a program (.exe), so VistaExt cannot open it.", full);
        MessageBoxW(NULL, m, L"VistaExt", MB_ICONINFORMATION);
        return 2;
    }
    if (too_new_for_32bit(full)) {
        wsprintfW(m, L"%s\n\nThis is a 64-bit program, and this Windows is 32-bit: it cannot run here, also not with "
                     L"VistaExt.\n\nLook for a 32-bit (x86) version of it.", full);
        MessageBoxW(NULL, m, L"VistaExt", MB_ICONWARNING);
        return 2;
    }
    if (!is_on()) {
        MessageBoxW(NULL, L"VistaExt is off. Turn it on first: open VistaExt from the Start menu and click \"Turn on\".",
                    L"VistaExt", MB_ICONINFORMATION);
        return 2;
    }
    if (vxp_off_limits(full)) {
        wsprintfW(m, L"%s\n\nThis program belongs to Windows. VistaExt does not change those.", full);
        MessageBoxW(NULL, m, L"VistaExt", MB_ICONINFORMATION);
        return 2;
    }
    /* its own setting, or its folder's; "undone" does not count any more: the
     * user has just asked for VistaExt */
    saved = vx_lookup_layer(full, layer, 600);
    if (saved) {
        vx_parse_layer(layer, &l);
        if (l.off) saved = FALSE;
    }
    if (!saved) vxp_recommend(full, layer, 600);
    flags |= vxp_flags_for_layer(layer);
    /* a setup that refuses this Windows: the helpers it starts are told the
     * version too */
    if (is_setup(full)) flags |= VXP_SETUP;
    flags |= vxp_mode_for(full);          /* in memory: works for setups on a CD too */
    /* asked for by name: registered even if nothing seems missing (the
     * program may need its settings, or a DLL it loads later) */
    if (flags & VXP_MEMORY) flags |= VXP_REGALL | VXP_USER;
    vxp_work_begin(INFINITE);
    r = vxp_process_file(full, flags | VXP_QUIET, NULL, NULL, &st);
    if (r >= 0 && !saved) vx_choose_layer(full, layer);
    vxp_work_end();
    if (r < 0) {
        wsprintfW(m, L"%s\n\nVistaExt could not set this program up. It is probably running, or on a CD or a write-protected "
                     L"disk.\n\nClose it, or copy it to this PC, and try again. It now starts without VistaExt.", full);
        MessageBoxW(NULL, m, L"VistaExt", MB_ICONWARNING);
    }
    if (!dir[0]) {
        vx_wcscpyn(dir, full, MAX_PATH);
        n = vx_wcslen(dir);
        while (n && dir[n - 1] != '\\') n--;
        if (n > 3) n--;
        dir[n] = 0;
    }
    if (vx_run_as_user(full, args, dir)) return 0;
    /* no Explorer to ask (another shell): started from here */
    return (INT_PTR)ShellExecuteW(NULL, NULL, full, args[0] ? args : NULL, dir, SW_SHOWNORMAL) > 32 ? 0 : 1;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, LPWSTR cmdline, int show)
{
    WNDCLASSEXW wc;
    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_STANDARD_CLASSES };
    int argc = 0;
    WCHAR **argv = CommandLineToArgvW(GetCommandLineW(), &argc);

    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    if (argc > 1 && !vx_wcsicmp(argv[1], L"/register")) return do_register(TRUE);
    if (argc > 1 && !vx_wcsicmp(argv[1], L"/unregister")) return do_register(FALSE);
    if (argc > 2 && !vx_wcsicmp(argv[1], L"/run")) return do_run(argv[2]);
    if (argc > 1) vx_wcscpyn(g_path, argv[argc - 1], MAX_PATH);

    InitCommonControlsEx(&icc);
    g_font = ui_font(100, FALSE);

    vx_memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = wndproc;
    wc.hInstance = inst;
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.hbrBackground = GetSysColorBrush(COLOR_BTNFACE);
    wc.lpszClassName = L"VistaExtCenter";
    RegisterClassExW(&wc);

    g_wnd = CreateWindowExW(WS_EX_CONTROLPARENT, wc.lpszClassName, L"VistaExt",
                            WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, 0, 0, 0, 0, NULL, NULL, inst, NULL);
    if (!g_wnd) return 1;
    build_ui();
    ui_fit_and_center(g_wnd, WIN_W, g_short);
    ensure_tray();
    if (g_path[0] && take_path()) { load_settings(); run_check(); }
    else if (is_on()) {
        WCHAR list[1600], m[160];
        int n = prereq_missing(list, 1600);
        if (n) {
            wsprintfW(m, L"This PC lacks %d Microsoft update(s) many programs need: click More, then Missing updates.", n);
            status(m);
        }
    }
    ShowWindow(g_wnd, show);
    UpdateWindow(g_wnd);
    ui_run(g_wnd);
    return 0;
}

void WinMainCRTStartup(void)
{
    STARTUPINFOW si;
    si.cb = sizeof(si);
    GetStartupInfoW(&si);
    ExitProcess((UINT)wWinMain(GetModuleHandleW(NULL), NULL, GetCommandLineW(),
                               si.dwFlags & STARTF_USESHOWWINDOW ? si.wShowWindow : SW_SHOWDEFAULT));
}
