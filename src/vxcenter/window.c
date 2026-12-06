/* window.c - VistaExt's window ("VistaExt" in the Start menu):
 *  - VistaExt on or off for the whole PC (also in Safe Mode, where the
 *    service does not run),
 *  - choose a program or folder, the Windows version it is told, and have it
 *    set up,
 *  - "More options": its other settings, what was found, and help.
 *
 * Made like a Control Panel page (Microsoft Learn, "Control Panels", "Layout",
 * "Fonts", "Color"): a white area with a main instruction, a grey one with
 * the buttons, links for what leads elsewhere. Fonts, colours and parts are
 * this Windows' own (ui.h). It runs without administrator rights; the buttons
 * with the shield ask for them. */
#include "center_int.h"
#include "../common/userrun.h"
#include "../common/change.h"
#include "../common/diag.h"
#include "../common/ui.h"
#include "../common/prereq.h"
#include <shobjidl.h>
#include <shellapi.h>

enum { IDC_PATH = 100, IDC_BROWSE, IDC_FOLDER, IDC_VER, IDC_WV2, IDC_CHROMIUM, IDC_ARGS, IDC_CHECK, IDC_APPLY, IDC_UNDO,
       IDC_RUN, IDC_CLOSE, IDC_LOG, IDC_STATUS, IDC_ONOFF, IDC_ONTITLE, IDC_ONTEXT, IDC_MORE, IDC_LINKS, IDC_HEADING };

#define WM_VX_DONE     (WM_APP + 1)     /* a job finished: lp = job */
#define WM_VX_SWITCHED (WM_APP + 2)     /* VistaExt was switched on or off: wp = CHANGE_... */

/* Sizes are the ones Windows' own dialogs use, in pixels at 96 dpi: 75 x 23
 * buttons, 7 between related things, 11 between others ("Layout"). */
#define WIN_W  560
#define MARGIN 20
#define COL2   136                      /* where the boxes start */
#define BTN_H  23
#define BAR_H  47                       /* the grey area */
#define RIGHT  (WIN_W - MARGIN)

static HWND g_wnd, g_log, g_bar;
static HWND g_focus;                    /* the control that had the keyboard when another window came to the front */
static ui_look g_look;
static volatile LONG g_busy;            /* a job or the switch runs on the worker thread */
static BOOL g_admin, g_more, g_isdir;
static WCHAR g_path[MAX_PATH];
static WCHAR g_custom[40];              /* the program's own version given by number ("VER:..."), if any */
static WCHAR g_loaded[MAX_PATH];        /* the program the settings shown are of */

static HWND item(int id) { return GetDlgItem(g_wnd, id); }
static BOOL is_on(void) { return vx_setting(L"Enabled", 1) != 0; }
static void update_controls(void);
static void show_more(BOOL on);

/* ---- what happened, with its icon ------------------------------------------ */
enum { ST_PLAIN, ST_INFO, ST_WARN, ST_BUSY };
static HICON g_sticon;
static int g_status_y;                  /* 96-dpi: where the line starts */

static void status(int kind, const WCHAR *s)
{
    RECT r;
    if (g_sticon) { DestroyIcon(g_sticon); g_sticon = NULL; }
    if (kind == ST_INFO || kind == ST_WARN) {
        SHSTOCKICONINFO si;
        si.cbSize = sizeof(si);
        if (SUCCEEDED(SHGetStockIconInfo(kind == ST_INFO ? SIID_INFO : SIID_WARNING, SHGSI_ICON | SHGSI_SMALLICON, &si))) g_sticon = si.hIcon;
    }
    {
        int x = g_sticon ? MARGIN + 24 : MARGIN;
        ui_move(item(IDC_STATUS), x, g_status_y, RIGHT - x, 48);
        ui_move(g_bar, x, g_status_y + 22, RIGHT - x, 13);
    }
    SetWindowTextW(item(IDC_STATUS), s);
    ShowWindow(g_bar, kind == ST_BUSY ? SW_SHOW : SW_HIDE);
    SendMessageW(g_bar, PBM_SETMARQUEE, kind == ST_BUSY, 30);
    SetRect(&r, 0, ui_px(g_status_y), ui_px(44), ui_px(g_status_y + 20));
    InvalidateRect(g_wnd, &r, TRUE);
    NotifyWinEvent(EVENT_OBJECT_NAMECHANGE, item(IDC_STATUS), OBJID_WINDOW, 0);      /* (a screen reader says it) */
}

static void log_line(void *ctx, const WCHAR *line)
{
    int n = GetWindowTextLengthW(g_log);
    SendMessageW(g_log, EM_SETSEL, n, n);
    SendMessageW(g_log, EM_REPLACESEL, FALSE, (LPARAM)line);
    SendMessageW(g_log, EM_REPLACESEL, FALSE, (LPARAM)L"\r\n");
}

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
    if (!vx_lookup_layer(probe, layer, 600)) vxp_recommend(g_path, layer, 600);
    vx_parse_layer(layer, &l);
    vx_wcscpyn(g_loaded, g_path, MAX_PATH);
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
            wsprintfW(t, L"Its own: %u.%u.%u", l.custom.major, l.custom.minor, l.custom.build);
            SendMessageW(cb, CB_ADDSTRING, 0, (LPARAM)t);
            sel = vx_osver_count + 2;
        }
        SendMessageW(cb, CB_SETCURSEL, sel, 0);
    }
    CheckDlgButton(g_wnd, IDC_WV2, l.webview2 ? BST_CHECKED : BST_UNCHECKED);
    {   /* split off the Chromium preset so it shows as the checkbox */
        WCHAR *a = l.args;
        SIZE_T cl = vx_wcslen(VXP_CHROMIUM_ARGS);
        BOOL chromium = !vx_wcsnicmp(a, VXP_CHROMIUM_ARGS, cl) && (a[cl] == 0 || a[cl] == ' ');
        CheckDlgButton(g_wnd, IDC_CHROMIUM, chromium ? BST_CHECKED : BST_UNCHECKED);
        if (chromium) { a += cl; while (*a == ' ') a++; }
        SetWindowTextW(item(IDC_ARGS), a);
    }
}

static void read_controls(WCHAR *layer, SIZE_T cch)
{
    WCHAR args[512], all[600], tok[40], csd[24];
    vx_osver cv;
    const vx_osver *v = NULL;
    int sel = (int)SendMessageW(item(IDC_VER), CB_GETCURSEL, 0, 0);
    GetWindowTextW(item(IDC_ARGS), args, 512);
    all[0] = 0;
    if (IsDlgButtonChecked(g_wnd, IDC_CHROMIUM)) vx_wcscatn(all, VXP_CHROMIUM_ARGS, 600);
    if (args[0]) { if (all[0]) vx_wcscatn(all, L" ", 600); vx_wcscatn(all, args, 600); }
    if (sel == 1) v = &vx_osver_real;
    else if (sel >= 2 && sel < vx_osver_count + 2) v = &vx_osvers[sel - 2];
    else if (sel == vx_osver_count + 2 && g_custom[0] && vx_parse_custom(g_custom, &cv, tok, 40, csd, 24)) v = &cv;
    vx_make_layer(layer, cch, v, IsDlgButtonChecked(g_wnd, IDC_WV2), all);
}

/* the program in the box: g_path, if there is one (the status line says why not) */
static BOOL take_path(void)
{
    WCHAR raw[MAX_PATH];
    DWORD a;
    SIZE_T n;
    GetWindowTextW(item(IDC_PATH), raw, MAX_PATH);
    n = vx_wcslen(raw);
    if (n > 1 && raw[0] == '"' && raw[n - 1] == '"') { raw[n - 1] = 0; memmove(raw, raw + 1, n * sizeof(WCHAR)); }
    if (!raw[0]) { status(ST_WARN, L"Choose a program first: click Browse, or drop it into this window."); return FALSE; }
    if (!vxp_full_path(raw, g_path) || (a = GetFileAttributesW(g_path)) == INVALID_FILE_ATTRIBUTES) {
        status(ST_WARN, L"There is no such program or folder. Click Browse to find it.");
        return FALSE;
    }
    g_isdir = (a & FILE_ATTRIBUTE_DIRECTORY) != 0;
    n = vx_wcslen(g_path);
    if (g_isdir && n > 3 && g_path[n - 1] == '\\') g_path[n - 1] = 0;
    update_controls();
    if (!g_isdir && vxp_wrong_bits(g_path)) {
        status(ST_WARN, L"This is a 64-bit program, and this Windows is 32-bit: it cannot run here, also not with VistaExt. "
                        L"Look for a 32-bit (x86) version of it.");
        return FALSE;
    }
    return TRUE;
}

/* ---- jobs, on a worker thread ------------------------------------------------
 * Looking at a large program (Chromium's DLLs have 200 MB and more) takes a
 * while: the window keeps answering, with its controls greyed. */
static DWORD WINAPI worker(LPVOID p)
{
    job *j = p;
    if (j->op == OP_CHECK || g_admin) job_do(j, log_line, NULL);
    else job_as_admin(j, g_wnd);
    if (!PostMessageW(g_wnd, WM_VX_DONE, 0, (LPARAM)j)) HeapFree(GetProcessHeap(), 0, j);
    return 0;
}

/* (grey: what cannot be used now - nothing that changes files while a job
 * runs, and no program settings while VistaExt is off: its DLLs are moved away
 * then, so every program would seem to need things VistaExt lacks) */
static void update_controls(void)
{
    static const int settings[] = { IDC_VER, IDC_WV2, IDC_CHROMIUM, IDC_ARGS, IDC_CHECK, IDC_APPLY, IDC_UNDO };
    static const int always[] = { IDC_PATH, IDC_BROWSE, IDC_FOLDER, IDC_ONOFF };
    BOOL idle = !g_busy, usable = idle && is_on();
    unsigned i;
    for (i = 0; i < sizeof(settings) / sizeof(settings[0]); i++) EnableWindow(item(settings[i]), usable);
    for (i = 0; i < sizeof(always) / sizeof(always[0]); i++) EnableWindow(item(always[i]), idle);
    EnableWindow(item(IDC_RUN), idle && g_path[0] && !g_isdir);
}

/* (a greyed control must not keep the keyboard) */
static void set_busy(BOOL on)
{
    static HWND focus;
    if (on) focus = GetFocus();
    g_busy = on;
    update_controls();
    if (on) SetFocus(item(IDC_CLOSE));
    else if (focus && IsWindowEnabled(focus) && GetFocus() == item(IDC_CLOSE)) SetFocus(focus);
}

static BOOL start_thread(LPTHREAD_START_ROUTINE f, void *p)
{
    HANDLE t = CreateThread(NULL, 0, f, p, 0, NULL);
    if (t) { CloseHandle(t); return TRUE; }
    set_busy(FALSE);
    status(ST_WARN, L"Windows could not start this. Close some programs and try again.");
    return FALSE;
}

static void start_job(int op)
{
    job *j;
    if (g_busy || !take_path()) return;
    if (!is_on()) { status(ST_INFO, L"VistaExt is off. Turn it on to set up programs."); return; }
    if (op == OP_APPLY && vxp_off_limits(g_path)) {
        status(ST_WARN, L"VistaExt does not change Windows' own folder or a whole drive. Choose the program's own folder.");
        return;
    }
    /* a path typed into the box: the settings shown are still the last
     * program's, and would be saved for this one */
    if (op == OP_APPLY && vx_wcsicmp(g_path, g_loaded)) {
        load_settings();
        status(ST_INFO, L"These are this program's settings. Change them if needed, then click Apply again.");
        return;
    }
    if (!(j = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*j)))) return;
    j->op = op;
    j->isdir = g_isdir;
    vx_wcscpyn(j->path, g_path, MAX_PATH);
    settings_key_path(j->key);
    if (op == OP_APPLY) read_controls(j->layer, 600);
    SetWindowTextW(g_log, L"");
    status(ST_BUSY, op == OP_CHECK ? L"Looking at the program..." : op == OP_APPLY ? L"Setting the program up..."
                                                                                   : L"Undoing it...");
    set_busy(TRUE);
    if (!start_thread(worker, j)) HeapFree(GetProcessHeap(), 0, j);
}

static void say_result(const job *j)
{
    WCHAR s[300];
    const vxp_stats *st = &j->st;
    BOOL dry = j->op == OP_CHECK;
    if (j->op == OP_UNDO) {
        if (j->failed) wsprintfW(s, L"Some files could not be put back. Close the program, then click Undo again.");
        else vx_wcscpyn(s, L"Undone: the program is as it was without VistaExt.", 300);
        status(j->failed ? ST_WARN : ST_INFO, s);
    } else if (st->failed)
        status(ST_WARN, dry ? L"A part of the program could not be read. It may be open: close it, then click Check again under More options."
                            : L"The program could not be set up completely. Close it, then click Apply again.");
    else if (st->unsupported) {
        wsprintfW(s, L"This program needs %d function(s) that VistaExt does not have. It may not start, or a part of it may "
                     L"not work. They are listed below.", st->unsupported);
        status(ST_WARN, s);
    } else if (dry)
        status(st->patched ? ST_INFO : ST_PLAIN, st->patched ? L"This program needs VistaExt. Click Apply to set it up."
                                                             : L"This program should run as it is. Click Apply only if it does not.");
    else status(ST_INFO, g_isdir ? L"Done. The programs in this folder should run now." : L"Done. The program should run now: click Run.");
    if ((st->failed || st->unsupported) && !g_more) show_more(TRUE);
}

static void job_done(job *j)
{
    set_busy(FALSE);
    if (j->cancelled) status(ST_PLAIN, L"Nothing was changed.");
    else {
        say_result(j);
        if (j->op == OP_UNDO) load_settings();
    }
    HeapFree(GetProcessHeap(), 0, j);
}

/* ---- choosing the program --------------------------------------------------- */
static void use_path(const WCHAR *p)
{
    SetWindowTextW(item(IDC_PATH), p);
    if (take_path()) {
        load_settings();
        if (is_on()) start_job(OP_CHECK);
        else status(ST_INFO, L"VistaExt is off. Turn it on to set up programs.");
    }
}

static void browse(BOOL folder)
{
    static const COMDLG_FILTERSPEC types[] = { { L"Programs", L"*.exe" }, { L"All files", L"*.*" } };
    IFileOpenDialog *d;
    IShellItem *it;
    WCHAR *p;
    DWORD opt;
    if (FAILED(CoCreateInstance(&CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER, &IID_IFileOpenDialog, (void **)&d))) return;
    d->lpVtbl->GetOptions(d, &opt);
    d->lpVtbl->SetOptions(d, opt | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST | (folder ? FOS_PICKFOLDERS : 0));
    d->lpVtbl->SetTitle(d, folder ? L"Choose the program's folder" : L"Choose a program");
    if (!folder) d->lpVtbl->SetFileTypes(d, 2, types);
    if (SUCCEEDED(d->lpVtbl->Show(d, g_wnd)) && SUCCEEDED(d->lpVtbl->GetResult(d, &it))) {
        if (SUCCEEDED(it->lpVtbl->GetDisplayName(it, SIGDN_FILESYSPATH, &p))) {
            use_path(p);
            CoTaskMemFree(p);
        }
        it->lpVtbl->Release(it);
    }
    d->lpVtbl->Release(d);
}

/* Run as administrator (the tray icon the installer started opens it so), the
 * window gets no messages from Explorer, which runs without: a file dropped on it
 * is not let in. These three carry it (WM_COPYGLOBALDATA is 0x49). Microsoft
 * Learn, ChangeWindowMessageFilterEx (7: this window only) and
 * ChangeWindowMessageFilter (Vista: the whole process). */
static void let_drops_in(HWND w)
{
    static const UINT msgs[] = { WM_DROPFILES, WM_COPYDATA, 0x0049 };
    HMODULE u = GetModuleHandleW(L"user32.dll");
    BOOL (WINAPI *ex)(HWND, UINT, DWORD, void *) = (BOOL (WINAPI *)(HWND, UINT, DWORD, void *))(void *)GetProcAddress(u, "ChangeWindowMessageFilterEx");
    BOOL (WINAPI *all)(UINT, DWORD) = (BOOL (WINAPI *)(UINT, DWORD))(void *)GetProcAddress(u, "ChangeWindowMessageFilter");
    unsigned i;
    for (i = 0; i < sizeof(msgs) / sizeof(msgs[0]); i++) {
        if (ex) ex(w, msgs[i], 1 /* MSGFLT_ALLOW */, NULL);
        else if (all) all(msgs[i], 1 /* MSGFLT_ADD */);
    }
}

/* a program, a folder or a shortcut dropped into the window */
static void dropped(HDROP h)
{
    WCHAR f[MAX_PATH], t[MAX_PATH], args[8], dir[MAX_PATH];
    if (!g_busy && DragQueryFileW(h, 0, f, MAX_PATH))
        use_path(ends_with_i(f, L".lnk") && read_shortcut(f, t, args, 8, dir) ? t : f);
    DragFinish(h);
}

/* As the signed-in user: this window may run as administrator (with User
 * Account Control off), and the program would then too. */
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
    if (!g_admin || !vx_run_as_user(g_path, NULL, dir)) ShellExecuteW(g_wnd, NULL, g_path, NULL, dir, SW_SHOWNORMAL);
}

/* ---- VistaExt on / off -------------------------------------------------------- */
static void show_onoff(void)
{
    BOOL on = is_on();
    RECT r;
    WCHAR t[200];
    vx_wcscpyn(t, on ? L"Programs made for newer versions of Windows can run on this PC."
                     : L"Windows works exactly as it does without VistaExt.", 200);
    if (vx_restart_state() > 0) vx_wcscatn(t, L" Restart Windows to finish the last change.", 200);
    SetWindowTextW(item(IDC_ONTITLE), on ? L"VistaExt is on" : L"VistaExt is off");
    SetWindowTextW(item(IDC_ONTEXT), t);
    SetWindowTextW(item(IDC_ONOFF), on ? L"&Turn off" : L"&Turn on");
    SetRect(&r, 0, 0, ui_px(64), ui_px(64));
    InvalidateRect(g_wnd, &r, TRUE);                  /* (the icon) */
    update_controls();
}

static DWORD WINAPI switch_worker(LPVOID p)
{
    BOOL on = p != NULL;
    PostMessageW(g_wnd, WM_VX_SWITCHED, vx_change(g_wnd, on ? L"ENABLE" : L"DISABLE", on ? L"/enable" : L"/disable"), 0);
    return 0;
}

static void run_switch(void)
{
    BOOL on = is_on();
    if (g_busy) return;
    if (on && !ui_ask(g_wnd, NULL, L"Turn VistaExt off?",
                      L"Windows then works exactly as it does without VistaExt: programs that need it do not start until you "
                      L"turn it on again. Your settings are kept.", L"&Turn off")) return;
    status(ST_BUSY, on ? L"Turning VistaExt off..." : L"Turning VistaExt on...");
    set_busy(TRUE);
    start_thread(switch_worker, on ? NULL : (LPVOID)1);
}

static void switched(int how)
{
    BOOL on = is_on();
    set_busy(FALSE);
    show_onoff();
    if (how == CHANGE_CANCELLED) status(ST_PLAIN, L"Nothing was changed.");
    else if (how == CHANGE_RUNNING) status(ST_INFO, L"This takes longer than usual and is still being done.");
    else if (how == CHANGE_FAILED)
        status(ST_WARN, L"VistaExt could not be switched completely. Restart Windows and try again (More options, View log has the details).");
    else if (vx_restart_state() > 0) status(ST_WARN, L"Some files were in use. Restart Windows to finish.");
    else status(ST_INFO, on ? L"VistaExt is on." : L"VistaExt is off. Programs that are running keep it until they are closed.");
}

/* ---- help --------------------------------------------------------------------- */
static void show_updates(void)
{
    static WCHAR list[6000];
    int n = prereq_list(list, 6000, TRUE);
    if (!n) {
        ui_tell(g_wnd, TD_INFORMATION_ICON, L"No updates are missing", L"This PC has the Microsoft updates VistaExt looks for.");
        return;
    }
    vx_wcscatn(list, L"\n\n" PREREQ_WHERE, 6000);
    ui_tell_links(g_wnd, TD_INFORMATION_ICON, n == 1 ? L"This PC lacks an update that many programs need"
                                               : L"This PC lacks updates that many programs need", list);
}

static void open_in_shared(const WCHAR *sub, const WCHAR *with, const WCHAR *none, const WCHAR *why)
{
    WCHAR f[MAX_PATH], arg[MAX_PATH + 4], exe[MAX_PATH];
    if (!vx_shared_folder(VX_FOLDER_PROGRAMDATA, f)) return;
    vx_wcscatn(f, sub, MAX_PATH);
    if (GetFileAttributesW(f) == INVALID_FILE_ATTRIBUTES) { ui_tell(g_wnd, TD_INFORMATION_ICON, none, why); return; }
    if (!with) { ShellExecuteW(g_wnd, L"open", f, NULL, NULL, SW_SHOWNORMAL); return; }
    wsprintfW(arg, L"\"%s\"", f);
    GetSystemDirectoryW(exe, MAX_PATH);
    vx_wcscatn(exe, with, MAX_PATH);
    if (!g_admin || !vx_run_as_user(exe, arg, NULL)) ShellExecuteW(g_wnd, NULL, exe, arg, NULL, SW_SHOWNORMAL);
}

/* vx-diagnostics.cmd makes a snapshot in the diagnostics folder (diag.h), as
 * administrator (it reads every user's logs), and opens the folder */
static void save_diagnostics(void)
{
    WCHAR script[MAX_PATH], sys[MAX_PATH], args[MAX_PATH + 20];
    vx_tool_path(L"vx-diagnostics.cmd", script);
    if (GetFileAttributesW(script) == INVALID_FILE_ATTRIBUTES) {
        ui_tell(g_wnd, TD_WARNING_ICON, L"The diagnostics cannot be saved", L"A file of VistaExt's is missing (vx-diagnostics.cmd). Install VistaExt again.");
        return;
    }
    GetSystemDirectoryW(sys, MAX_PATH);
    vx_wcscatn(sys, L"\\cmd.exe", MAX_PATH);
    wsprintfW(args, L"/c \"\"%s\"\"", script);
    if ((INT_PTR)ShellExecuteW(g_wnd, L"runas", sys, args, NULL, SW_SHOWNORMAL) > 32)
        status(ST_INFO, L"Saving the diagnostics: see the window that opened. Their folder opens when it is done.");
}

static void link_clicked(const WCHAR *id)
{
    if (!vx_wcsicmp(id, L"updates")) show_updates();
    else if (!vx_wcsicmp(id, L"reports"))
        open_in_shared(L"\\VistaExt Diagnostics\\errors", NULL, L"There are no error reports",
                       vx_setting(L"Reports", 1) ? L"Nothing VistaExt runs has gone wrong yet."
                                                 : L"Error reports are turned off in the menu of VistaExt's icon, next to the clock.");
    else if (!vx_wcsicmp(id, L"log"))
        open_in_shared(L"\\VistaExt\\VistaExt.log", L"\\notepad.exe", L"The log is empty", L"VistaExt has not changed anything yet.");
    else if (!vx_wcsicmp(id, L"diag")) save_diagnostics();
    else if (!vx_wcsicmp(id, L"check")) start_job(OP_CHECK);
}

/* the tray icon belongs to the signed-in user, not to an administrator */
static void ensure_tray(void)
{
    WCHAR exe[MAX_PATH];
    if (FindWindowW(L"VistaExtTray", NULL)) return;
    vx_tool_path(L"vxtray.exe", exe);
    if (GetFileAttributesW(exe) == INVALID_FILE_ATTRIBUTES) return;
    if (!g_admin || !vx_run_as_user(exe, NULL, NULL)) ShellExecuteW(NULL, NULL, exe, NULL, NULL, SW_SHOWNORMAL);
}

/* ---- the window ------------------------------------------------------------------ */
static HWND g_extra[12];                /* the controls under "More options" */
static int g_nextra, g_short, g_tall;   /* the height of the white area without and with them */
static BOOL g_building_extra;

static HWND add(const WCHAR *cls, const WCHAR *text, DWORD style, int x, int y, int w, int h, int id, DWORD ex)
{
    HWND c = ui_add(g_wnd, cls, text, (g_building_extra ? 0 : WS_VISIBLE) | style, ex, x, y, w, h, id, g_look.font);
    if (g_building_extra && g_nextra < (int)(sizeof(g_extra) / sizeof(g_extra[0]))) g_extra[g_nextra++] = c;
    return c;
}

static HWND button(const WCHAR *text, DWORD style, int x, int y, int w, int id, BOOL shield)
{
    HWND b = add(L"BUTTON", text, WS_TABSTOP | style, x, y, w, BTN_H, id, 0);
    if (shield && !g_admin) SendMessageW(b, BCM_SETSHIELD, 0, TRUE);
    return b;
}

/* each part adds its controls at y and returns where the next one starts */
static int build_switch(int y)
{
    SendMessageW(add(L"STATIC", L"", SS_NOPREFIX, MARGIN + 44, y - 3, 330, 24, IDC_ONTITLE, 0), WM_SETFONT, (WPARAM)g_look.head, 0);
    add(L"STATIC", L"", SS_NOPREFIX, MARGIN + 44, y + 23, 370, 32, IDC_ONTEXT, 0);
    button(L"", 0, RIGHT - 86, y + 4, 86, IDC_ONOFF, FALSE);      /* (the service does it: no question for an administrator) */
    return y + 66;
}

static int g_rule_x, g_rule_y;          /* the line after the heading */
#define HEADING L"Run a program made for newer Windows"

static int build_program(int y)
{
    HWND ver;
    int i;
    g_rule_x = MARGIN + ui_text_width(HEADING, g_look.font) + 8;
    add(L"STATIC", HEADING, SS_NOPREFIX, MARGIN, y, g_rule_x - MARGIN - 8, 16, IDC_HEADING, 0);
    g_rule_y = y + 8;
    y += 27;
    add(L"STATIC", L"&Program:", 0, MARGIN, y + 4, COL2 - MARGIN - 7, 16, -1, 0);
    add(L"EDIT", g_path, WS_TABSTOP | ES_AUTOHSCROLL, COL2, y, RIGHT - COL2 - 92, 23, IDC_PATH, WS_EX_CLIENTEDGE);
    button(L"&Browse...", 0, RIGHT - 85, y, 85, IDC_BROWSE, FALSE);
    y += 28;
    add(WC_LINK, L"<a id=\"folder\">Choose a whole folder instead</a>", WS_TABSTOP, COL2, y, RIGHT - COL2, 17, IDC_FOLDER, 0);
    y += 28;
    add(L"STATIC", L"&Windows version:", 0, MARGIN, y + 4, COL2 - MARGIN - 7, 16, -1, 0);
    ver = add(WC_COMBOBOXW, L"", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, COL2, y, RIGHT - COL2 - 92, 260, IDC_VER, 0);
    SendMessageW(ver, CB_ADDSTRING, 0, (LPARAM)L"The same as for all programs (recommended)");
    SendMessageW(ver, CB_ADDSTRING, 0, (LPARAM)L"This PC's own version");
    for (i = 0; i < vx_osver_count; i++) SendMessageW(ver, CB_ADDSTRING, 0, (LPARAM)vx_osvers[i].label);
    SendMessageW(ver, CB_SETCURSEL, 0, 0);
    y += 38;
    g_status_y = y;
    add(L"STATIC", L"", SS_NOPREFIX, MARGIN + 24, y, RIGHT - MARGIN - 24, 48, IDC_STATUS, 0);
    g_bar = add(PROGRESS_CLASSW, L"", PBS_MARQUEE, MARGIN + 24, y + 22, RIGHT - MARGIN - 24, 13, -1, 0);
    ShowWindow(g_bar, SW_HIDE);
    return y + 56;
}

static int build_more(int y)
{
    int room = ui_room(g_wnd) - (y + 100 + 32 + BAR_H), log = 112;
    if (room < log) log = room > 48 ? room : 48;       /* a low screen: the details get less */
    add(L"BUTTON", L"&Chromium program: turn its sandbox and graphics acceleration off", WS_TABSTOP | BS_AUTOCHECKBOX,
        MARGIN, y, RIGHT - MARGIN, 17, IDC_CHROMIUM, 0);
    add(L"BUTTON", L"&Uses Microsoft WebView2 (set it up first with vx-webview2-setup)", WS_TABSTOP | BS_AUTOCHECKBOX,
        MARGIN, y + 24, RIGHT - MARGIN, 17, IDC_WV2, 0);
    y += 52;
    add(L"STATIC", L"&Start-up options:", 0, MARGIN, y + 4, COL2 - MARGIN - 7, 16, -1, 0);
    add(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, COL2, y, RIGHT - COL2, 23, IDC_ARGS, WS_EX_CLIENTEDGE);
    y += 34;
    g_log = add(L"EDIT", L"", WS_TABSTOP | WS_VSCROLL | WS_HSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | ES_AUTOHSCROLL,
                MARGIN, y, RIGHT - MARGIN, log, IDC_LOG, WS_EX_CLIENTEDGE);
    SendMessageW(g_log, EM_SETLIMITTEXT, 0, 0);        /* no 32K cut-off for big folders */
    y += log + 10;
    add(WC_LINK, L"<a id=\"check\">Check again</a>      <a id=\"updates\">Missing updates</a>      <a id=\"reports\">Error reports</a>"
                 L"      <a id=\"log\">View log</a>      <a id=\"diag\">Save diagnostics</a>",
        WS_TABSTOP, MARGIN, y, RIGHT - MARGIN, 17, IDC_LINKS, 0);
    return y + 28;
}

/* the grey area; it moves down when "More options" opens */
static const struct { int id, x, w; } g_bottom[] = {
    { IDC_MORE, MARGIN, 130 }, { IDC_APPLY, RIGHT - 340, 80 }, { IDC_RUN, RIGHT - 253, 80 }, { IDC_UNDO, RIGHT - 166, 80 }, { IDC_CLOSE, RIGHT - 79, 79 },
};

static void place_buttons(void)
{
    unsigned i;
    int y = (g_more ? g_tall : g_short) + (BAR_H - BTN_H) / 2 + 1;
    for (i = 0; i < sizeof(g_bottom) / sizeof(g_bottom[0]); i++) ui_move(item(g_bottom[i].id), g_bottom[i].x, y, g_bottom[i].w, BTN_H);
}

static void show_more(BOOL on)
{
    int i;
    RECT a, w;
    g_more = on;
    SetWindowTextW(item(IDC_MORE), on ? L"Fewer &options" : L"More &options");
    place_buttons();
    /* it grows downwards and stays where it is, as long as it fits */
    GetWindowRect(g_wnd, &w);
    ui_work_area(&a);
    ui_fit_and_center(g_wnd, WIN_W, (on ? g_tall : g_short) + BAR_H);
    if (IsWindowVisible(g_wnd)) {
        RECT n;
        GetWindowRect(g_wnd, &n);
        if (w.top + (n.bottom - n.top) > a.bottom) w.top = a.bottom - (n.bottom - n.top);
        if (w.top < a.top) w.top = a.top;
        SetWindowPos(g_wnd, NULL, w.left, w.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    for (i = 0; i < g_nextra; i++) ShowWindow(g_extra[i], on ? SW_SHOW : SW_HIDE);
    InvalidateRect(g_wnd, NULL, TRUE);
}

static void build_ui(void)
{
    int y = build_switch(18);
    g_short = build_program(y);
    g_building_extra = TRUE;
    g_tall = build_more(g_short);
    g_building_extra = FALSE;
    /* (made last, so the Tab key comes to them last) */
    button(L"More &options", 0, 0, 0, 0, IDC_MORE, FALSE);
    button(L"&Apply", BS_DEFPUSHBUTTON, 0, 0, 0, IDC_APPLY, TRUE);
    button(L"&Run", 0, 0, 0, 0, IDC_RUN, FALSE);
    button(L"U&ndo", 0, 0, 0, 0, IDC_UNDO, TRUE);
    button(L"Close", 0, 0, 0, 0, IDC_CLOSE, FALSE);
    place_buttons();
    show_onoff();                       /* (needs all controls: it enables or greys them) */
}

static void paint(HDC dc)
{
    RECT r;
    ui_paint_panels(g_wnd, dc, &g_look, ui_px(g_more ? g_tall : g_short));
    ui_draw_icon(dc, is_on() ? 1 : 2, MARGIN, 18, 32);
    if (g_sticon) DrawIconEx(dc, ui_px(MARGIN), ui_px(g_status_y), g_sticon, 0, 0, 0, NULL, DI_NORMAL);
    /* the line after the heading, as in Control Panel */
    SetRect(&r, ui_px(g_rule_x), ui_px(g_rule_y), ui_px(RIGHT), ui_px(g_rule_y) + 1);
    FillRect(dc, &r, GetSysColorBrush(COLOR_3DLIGHT));
}

static LRESULT on_notify(const NMHDR *n)
{
    if (n->code == NM_CUSTOMDRAW && n->idFrom == IDC_MORE)
        return ui_draw_expando((NMCUSTOMDRAW *)n, &g_look, g_more, GetSysColorBrush(COLOR_BTNFACE));
    if ((n->code == NM_CLICK || n->code == NM_RETURN) && (n->idFrom == IDC_LINKS || n->idFrom == IDC_FOLDER) && !g_busy) {
        if (n->idFrom == IDC_FOLDER) browse(TRUE);
        else link_clicked(((const NMLINK *)n)->item.szID);
    }
    return 0;
}

static LRESULT on_command(int id)
{
    switch (id) {
    case IDC_BROWSE: browse(FALSE); break;
    case IDOK: case IDC_APPLY: start_job(OP_APPLY); break;
    case IDC_UNDO:
        if (!g_busy && take_path() &&
            ui_ask(g_wnd, NULL, L"Undo what VistaExt changed?", L"The program runs without VistaExt again: its settings here are removed, and "
                                                                L"VistaExt leaves it alone from now on.", L"&Undo")) start_job(OP_UNDO);
        break;
    case IDC_RUN: run_program(); break;
    case IDC_ONOFF: run_switch(); break;
    case IDC_MORE: show_more(!g_more); break;
    case IDC_CLOSE: case IDCANCEL: SendMessageW(g_wnd, WM_CLOSE, 0, 0); break;
    }
    return 0;
}

static LRESULT CALLBACK wndproc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_COMMAND: if (!HIWORD(wp)) return on_command(LOWORD(wp)); break;
    case WM_NOTIFY: return on_notify((const NMHDR *)lp);
    case WM_ERASEBKGND: paint((HDC)wp); return 1;
    case WM_CTLCOLORSTATIC:
        if ((HWND)lp == item(IDC_ONTITLE) || (HWND)lp == item(IDC_HEADING)) SetTextColor((HDC)wp, g_look.headcol);
        else SetTextColor((HDC)wp, GetSysColor(COLOR_WINDOWTEXT));
        SetBkColor((HDC)wp, GetSysColor(COLOR_WINDOW));
        return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
    case WM_CTLCOLORBTN: {              /* what is behind a button's round corners */
        int id = GetDlgCtrlID((HWND)lp);
        return (LRESULT)GetSysColorBrush(id == IDC_ONOFF || id == IDC_BROWSE ? COLOR_WINDOW : COLOR_BTNFACE);
    }
    case WM_THEMECHANGED: case WM_SYSCOLORCHANGE:
        ui_look_load(h, &g_look);
        SendMessageW(item(IDC_ONTITLE), WM_SETFONT, (WPARAM)g_look.head, TRUE);
        InvalidateRect(h, NULL, TRUE);
        break;
    case WM_ACTIVATE:                   /* the tray icon may have switched VistaExt on or off meanwhile */
        if (LOWORD(wp) == WA_INACTIVE) {
            HWND f = GetFocus();
            if (f && IsChild(h, f)) g_focus = f;
        } else if (!g_busy) show_onoff();
        break;
    case WM_SETFOCUS:                   /* as a dialog does: back to the control that had the keyboard */
        if (g_focus && IsWindowEnabled(g_focus) && IsWindowVisible(g_focus)) SetFocus(g_focus);
        else SetFocus(GetNextDlgTabItem(h, NULL, FALSE));
        return 0;
    case WM_DROPFILES: dropped((HDROP)wp); return 0;
    case WM_COPYDATA: return job_message((const COPYDATASTRUCT *)lp, log_line, NULL);
    case WM_VX_DONE: job_done((job *)lp); return 0;
    case WM_VX_SWITCHED: switched((int)wp); return 0;
    case WM_CLOSE:
        /* closing now would stop the worker in the middle of writing a file */
        if (g_busy) { MessageBeep(MB_ICONWARNING); return 0; }
        DestroyWindow(h);
        return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static void first_status(void)
{
    static WCHAR list[6000]; WCHAR m[160];
    int n = is_on() ? prereq_missing(list, 6000) : 0;
    if (n) {
        wsprintfW(m, n == 1 ? L"This PC lacks an update that many programs need. Click More options, then Missing updates."
                            : L"This PC lacks %d updates that many programs need. Click More options, then Missing updates.", n);
        status(ST_INFO, m);
    } else status(ST_PLAIN, L"Programs you install are set up by themselves. Use this if one does not start.");
}

int center_window(const WCHAR *path, int show)
{
    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_STANDARD_CLASSES | ICC_PROGRESS_CLASS | ICC_LINK_CLASS };
    HINSTANCE inst = GetModuleHandleW(NULL);
    WNDCLASSEXW wc;
    InitCommonControlsEx(&icc);
    g_admin = vx_is_elevated();
    vx_memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = wndproc;
    wc.hInstance = inst;
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.hIconSm = LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED);
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.lpszClassName = L"VistaExtCenter";
    RegisterClassExW(&wc);
    g_wnd = CreateWindowExW(WS_EX_CONTROLPARENT | WS_EX_ACCEPTFILES, wc.lpszClassName, L"VistaExt",
                            WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN, 0, 0, 0, 0, NULL, NULL, inst, NULL);
    if (!g_wnd) return 1;
    if (g_admin) let_drops_in(g_wnd);
    ui_look_load(g_wnd, &g_look);
    build_ui();
    ui_fit_and_center(g_wnd, WIN_W, g_short + BAR_H);
    ensure_tray();
    first_status();
    g_focus = item(IDC_PATH);
    ui_cues(g_wnd);
    ShowWindow(g_wnd, show);
    UpdateWindow(g_wnd);
    if (path && path[0]) use_path(path);
    ui_run(g_wnd);
    return 0;
}
