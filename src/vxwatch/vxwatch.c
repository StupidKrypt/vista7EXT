/* vxwatch.exe - VistaExt's crash window.
 *
 *   vxwatch <process handle> <shared block handle>     (started by kernelvx)
 *
 * kernelvx starts this for the main process of a windowed program. It waits
 * for the program to end. A normal end: it ends too, silently. An end with a
 * crash code: it shows what happened, in Windows' own kind of dialog (a task
 * dialog, like "has stopped working"), and lets the user restart the program,
 * as it was or told another Windows version (saved for this user, so no
 * administrator rights are needed; it takes priority over the setting made in
 * the VistaExt window).
 *
 * One of these waits next to every windowed program VistaExt runs, so it needs
 * only kernel32 until there is something to show (build.sh: --delayload).
 *
 *   vxwatch /demo      shows the window with made-up details (tests)
 *   vxwatch /dump ...  a crash dump for the error reports (see dump.c) */
#include "../common/vx.h"
#include "dump.h"
#include "../common/crashcodes.h"
#include "../common/diag.h"
#include "../common/ui.h"
#include "../common/refusal.h"
#include "../common/private.h"
#include "../common/anticheat.h"
#include <shellapi.h>

static vx_watch *g_w;
static DWORD g_code, g_pid;
static HWND g_wnd;                      /* the dialog */
static WCHAR g_details[3000];

static const WCHAR *exe_name(void)
{
    const WCHAR *p = g_w->exe, *b = p;
    for (; *p; p++) if (*p == '\\') b = p + 1;
    return b;
}

/* the version a program is told, in words ("Custom" alone says nothing: its numbers) */
static const WCHAR *version_words(const vx_layer *l, WCHAR *buf)
{
    if (!l->ver) return L"this PC's own version";
    if (l->ver != &l->custom) return l->ver->label;
    wsprintfW(buf, L"Windows %u.%u.%u", l->ver->major, l->ver->minor, l->ver->build);
    return buf;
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
    vx_make_layer_ex(layer, 700, v, l.webview2, l.shims, l.args);
    if (RegCreateKeyExW(HKEY_CURRENT_USER, VX_REG_LAYERS, 0, NULL, 0, KEY_SET_VALUE | VX_REG_VIEW, NULL, &k, NULL)) return;
    RegSetValueExW(k, g_w->exe, 0, REG_SZ, (const BYTE *)layer, (DWORD)((vx_wcslen(layer) + 1) * sizeof(WCHAR)));
    RegCloseKey(k);
}

/* "Don't show this again" */
static void save_quiet(void)
{
    HKEY k;
    DWORD one = 1;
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
        ui_tell(g_wnd, TD_WARNING_ICON, L"The program could not be started again", L"Start it the way you usually do.");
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

/* (it is opened with this program's rights: only a folder where the reports are, whatever the answer says) */
static BOOL is_report(const WCHAR *d)
{
    WCHAR root[MAX_PATH + 40];
    const WCHAR *p;
    SIZE_T n;
    if (!vx_shared_folder(VX_FOLDER_PROGRAMDATA, root)) return FALSE;
    vx_wcscatn(root, L"\\VistaExt Diagnostics\\errors\\", MAX_PATH + 40);
    n = vx_wcslen(root);
    if (vx_wcsnicmp(d, root, n) || !d[n]) return FALSE;
    for (p = d + n; *p; p++) if (*p == '\\' || *p == '/') return FALSE;
    return (GetFileAttributesW(d) & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) == FILE_ATTRIBUTE_DIRECTORY;
}

static void open_report(void)
{
    WCHAR d[MAX_PATH];
    DWORD start = GetTickCount();
    while (GetTickCount() - start < 3000) {     /* (it is written a moment after the crash) */
        report_dir(d);
        if (d[0] && is_report(d) && (INT_PTR)ShellExecuteW(g_wnd, L"open", d, NULL, NULL, SW_SHOWNORMAL) > 32) return;
        Sleep(250);
    }
    ui_tell(g_wnd, TD_INFORMATION_ICON, L"There is no new report", L"VistaExt has several about this problem already. They are in the "
            L"menu of its icon next to the clock: Help, Open error reports.");
}

/* ---- the dialog --------------------------------------------------------------- */
/* the command line, without the passwords on it */
static const WCHAR *command(void)
{
    static WCHAR c[4096];
    vx_wcscpyn(c, g_w->cmdline, 4096);
    vx_private(c);
    return c;
}

/* its header asks for Windows 10: Chromium built that way stops itself when
 * told an older one (Spotify), so none is offered */
static BOOL made_for_10(void)
{
    BYTE b[1024];
    DWORD got = 0, at;
    WORD maj = 0;
    HANDLE f = CreateFileW(g_w->exe, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return FALSE;
    if (ReadFile(f, b, sizeof(b), &got, NULL) && got >= 64 && b[0] == 'M' && b[1] == 'Z') {
        at = *(const DWORD *)(b + 60);
        if (at < sizeof(b) && got >= at + 24 + 50) maj = *(const WORD *)(b + at + 24 + 48);      /* MajorSubsystemVersion, 32- and 64-bit */
    }
    CloseHandle(f);
    return maj >= 10;
}

/* what happened, in a few lines */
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
static void make_details(const WCHAR *body, const WCHAR *version)
{
    WCHAR crlf[2400], line[200], *d = crlf;
    g_details[0] = 0;
    vx_wcscatn(g_details, exe_name(), 3000);
    vx_wcscatn(g_details, L" has stopped working\r\nProgram: ", 3000);
    vx_wcscatn(g_details, g_w->exe, 3000);
    vx_wcscatn(g_details, L"\r\nCommand line: ", 3000);
    vx_wcscatn(g_details, command(), 2000);
    vx_wcscatn(g_details, L"\r\n", 3000);
    for (; *body && d < crlf + 2390; body++) {
        if (*body == '\n') *d++ = '\r';
        *d++ = *body;
    }
    *d = 0;
    vx_wcscatn(g_details, crlf, 3000);
    wsprintfW(line, L"\r\nWindows version told: %s\r\n", version);
    vx_wcscatn(g_details, line, 3000);
    vx_private(g_details);
}

enum { ID_RESTART = 100, ID_OTHER, ID_AGAIN, ID_VER = 200 /* + VER_REAL, + VER_PRESETS... */ };
enum { VER_REAL, VER_PRESETS };
static int g_choice;                    /* the version chosen on the second page, ID_VER + ... */

static void save_choice(void)
{
    int v = g_choice - ID_VER;
    if (v == VER_REAL) save_version(&vx_osver_real);
    else if (v >= VER_PRESETS && v < VER_PRESETS + vx_osver_count) save_version(&vx_osvers[v - VER_PRESETS]);
}

static HRESULT CALLBACK crash_proc(HWND dlg, UINT m, WPARAM wp, LPARAM lp, LONG_PTR data);

/* the second page: which version */
static void version_page(HWND dlg)
{
    static TASKDIALOGCONFIG c;
    static TASKDIALOG_BUTTON radio[17], again = { ID_AGAIN, L"&Restart the program" };
    static WCHAR names[16][80];
    const vx_osver *now;
    vx_layer l;
    int i, n = 0, at = -1, win10 = vx_osver_count - 2, pick;
    BOOL ten = made_for_10();
    vx_effective_layer(g_w->exe, &l);
    now = l.ver;
    for (i = 0; i < vx_osver_count; i++) if (now == &vx_osvers[i]) at = i;
    pick = vx_next_version(at, vx_osver_count, win10, ten);
    g_choice = ID_VER + VER_PRESETS + pick;
    for (i = vx_osver_count - 1; i >= (ten ? win10 : 0); i--) {
        vx_wcscpyn(names[i], vx_osvers[i].label, 60);
        if (now == &vx_osvers[i]) vx_wcscatn(names[i], L" (now)", 80);
        radio[n].nButtonID = ID_VER + VER_PRESETS + i;
        radio[n++].pszButtonText = names[i];
    }
    if (!ten) {
        radio[n].nButtonID = ID_VER + VER_REAL;
        radio[n++].pszButtonText = L"This PC's own version";
    }
    ui_task_init(&c, NULL, NULL, L"Which version of Windows should the program be told?",
                 L"Some programs take a way that works on this PC only if they believe it runs another Windows. "
                 L"The choice is kept for this program.");
    c.cRadioButtons = (UINT)n;
    c.pRadioButtons = radio;
    c.nDefaultRadioButton = g_choice;
    c.cButtons = 1;
    c.pButtons = &again;
    c.dwCommonButtons = TDCBF_CANCEL_BUTTON;
    c.pfCallback = crash_proc;
    SendMessageW(dlg, TDM_NAVIGATE_PAGE, 0, (LPARAM)&c);
}

static HRESULT CALLBACK crash_proc(HWND dlg, UINT m, WPARAM wp, LPARAM lp, LONG_PTR data)
{
    switch (m) {
    case TDN_CREATED:
        g_wnd = dlg;
        /* above the other windows, but not activated: the user may be typing
         * in one (Windows only lets the program in front take the keyboard) */
        SetWindowPos(dlg, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        if (GetForegroundWindow() != dlg) FlashWindow(dlg, TRUE);
        MessageBeep(MB_ICONERROR);
        break;
    case TDN_RADIO_BUTTON_CLICKED: g_choice = (int)wp; break;
    case TDN_HYPERLINK_CLICKED:
        if (!vx_wcsicmp((const WCHAR *)lp, L"copy")) copy_details();
        else open_report();
        break;
    case TDN_BUTTON_CLICKED:
        if (wp == ID_OTHER) { version_page(dlg); return S_FALSE; }            /* (it stays open) */
        break;
    }
    return S_OK;
}

/* how this window ended, into crash-details.log: one nobody saw can be told
 * from one that was closed at once */
static void note_window(int r, DWORD ms)
{
    WCHAR path[MAX_PATH + 40], t[200];
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", path, MAX_PATH);
    if (!n || n >= MAX_PATH || g_w->magic != VX_WATCH_MAGIC) return;             /* (/demo) */
    vx_wcscatn(path, L"\\VistaExt\\crash-details.log", MAX_PATH + 40);
    wsprintfW(t, L"  window:   %s %s after %u.%u s\r\n\r\n", exe_name(), !g_wnd ? L"could not be shown, gave up" : r == ID_RESTART ? L"restarted" :
              r == ID_AGAIN ? L"restarted with another version" : L"closed", ms / 1000, ms % 1000 / 100);
    vx_append_utf8(path, t);
}

static void show_window(void)
{
    static WCHAR head[MAX_PATH + 60], body[2400], quiet[MAX_PATH + 60], other[400], why[400], vw[40];
    static TASKDIALOG_BUTTON b[2];
    TASKDIALOGCONFIG c;
    const WCHAR *version;
    vx_layer l;
    BOOL checked = FALSE;
    WCHAR guard[64];
    DWORD t0;
    int r;
    vx_effective_layer(g_w->exe, &l);       /* the program's own version, or the global one */
    version = version_words(&l, vw);
    wsprintfW(head, L"%s has stopped working", exe_name());
    wsprintfW(quiet, L"&Don't show this again for %s", exe_name());
    wsprintfW(other, L"Restart it told &another version of Windows\nIt was told %s. Another one can help if it keeps stopping.", version);
    crash_text(body, 2400);
    make_details(body, version);
    b[0].nButtonID = ID_RESTART; b[0].pszButtonText = L"&Restart the program";
    b[1].nButtonID = ID_OTHER;   b[1].pszButtonText = other;
    wsprintfW(why, L"Reason: %s.", crash_words(g_code) ? crash_words(g_code) : L"unknown, it ended with an error code");
    ui_task_init(&c, NULL, TD_ERROR_ICON, head, why);
    c.dwFlags |= TDF_USE_COMMAND_LINKS | TDF_ENABLE_HYPERLINKS | TDF_EXPAND_FOOTER_AREA | TDF_CAN_BE_MINIMIZED;
#if VX_OS >= 602
    c.dwFlags |= TDF_NO_SET_FOREGROUND;         /* (from Windows 8) */
#endif
    c.cButtons = 2;
    if (g_w->code == (LONG)g_code && vx_in_anticheat(g_w->where, g_w->exe, guard)) {     /* (no other version helps there) */
        wsprintfW(why, L"It stopped in %s, a part of the game's anti-cheat. VistaExt does not change an anti-cheat: only the "
                       L"game's maker can make it run on this Windows.", guard);
        c.cButtons = 1;
    }
    c.pButtons = b;
    c.dwCommonButtons = TDCBF_CLOSE_BUTTON;
    c.nDefaultButton = IDCLOSE;
    c.pszVerificationText = quiet;
    c.pszExpandedInformation = body;
    c.pszCollapsedControlText = L"View problem details";
    c.pszExpandedControlText = L"Hide problem details";
    c.pszFooter = g_followed ? L"<a href=\"copy\">Copy the details</a>      <a href=\"report\">Open the error report</a>"
                             : L"<a href=\"copy\">Copy the details</a>";
    c.pfCallback = crash_proc;
    t0 = GetTickCount();
    r = ui_task(&c, &checked);
    note_window(r, GetTickCount() - t0);
    if (checked) save_quiet();
    if (r == ID_AGAIN) save_choice();
    if (r == ID_RESTART || r == ID_AGAIN) restart();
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
    WCHAR t[160], layer[600] = L"", path[MAX_PATH + 40], vw[40];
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
    vx_wcscatn(e, version_words(&l, vw), 7000);
    wsprintfW(t, L")\r\n  Windows:  %u.%u\r\n  command:  ", maj, min);
    vx_wcscatn(e, t, 7000);
    vx_wcscatn(e, command(), 6900);
    vx_wcscatn(e, L"\r\n\r\n", 7000);
    vx_append_utf8(path, e);
}

static ULONG_PTR num(const WCHAR *s)
{
    ULONG_PTR v = 0;
    while (*s >= '0' && *s <= '9') v = v * 10 + (ULONG_PTR)(*s++ - '0');
    return v;
}

/* (not CommandLineToArgvW: that would load shell32 for the whole wait) */
static int split_args(WCHAR *c, WCHAR **argv, int max)
{
    int n = 0;
    while (n < max) {
        while (*c == ' ' || *c == '\t') c++;
        if (!*c) break;
        if (*c == '"') {
            argv[n++] = ++c;
            while (*c && *c != '"') c++;
        } else {
            argv[n++] = c;
            while (*c && *c != ' ' && *c != '\t') c++;
        }
        if (*c) *c++ = 0;
    }
    return n;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, LPWSTR cl, int show)
{
    WCHAR *argv[10];
    int argc = split_args(cl, argv, 10);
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
    if (!GetExitCodeProcess(proc, &g_code) || !crash_code(g_code)) {
        UnmapViewOfFile(g_w);
        CloseHandle(proc);
        CloseHandle(sec);
        return 0;
    }
    CloseHandle(proc);
    CloseHandle(sec);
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
