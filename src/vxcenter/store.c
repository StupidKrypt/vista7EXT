/* store.c - "Get a Store app": search, choose, install. vxstore.exe asks the internet (src/vxstore/vxstore.c says what and
 * how); this shows its answers, and opens what it downloaded like "Open with VistaExt".
 *
 * vxstore.exe runs beside the window and is read by a thread, line by line; "Stop" ends it. Nothing is downloaded before
 * the user has read what it is, by whom and from where. */
#include "center_int.h"
#include "../common/userrun.h"
#include "../common/change.h"
#include "../common/ui.h"
#include "../vxstore/store.h"
#include <shellapi.h>

enum { IDC_WORDS = 200, IDC_SEARCH, IDC_FOUND, IDC_ABOUT, IDC_STATE, IDC_PROGRESS, IDC_INSTALL, IDC_SHUT, IDC_HEAD, IDC_SITE };
#define WM_ST_LINE (WM_APP + 1)          /* lp: a line of vxstore's, to be freed */
#define WM_ST_END  (WM_APP + 2)          /* wp: its exit code */
#define NOT_STARTED 0xFFFF
#define W 620
#define M 18
#define R (W - M)
#define BAR 45

enum { DO_NOTHING, DO_SEARCH, DO_SHOW, DO_GET };
typedef struct { WCHAR ref[140], how[8], version[64]; } found;
static HWND g_st, g_rows;
static ui_look g_stlook;
static int g_line, g_doing, g_nfound;       /* g_line: where the grey bar begins */
static found g_found[80];
static BOOL g_open, g_stop;
static HANDLE g_thread, g_child;
static CRITICAL_SECTION g_guard;            /* g_child, between the thread and "Stop" */
static WCHAR g_part[MAX_PATH + 8], g_file[MAX_PATH], g_note[200];
static WCHAR g_name[128], g_maker[128], g_ver[64], g_kind[16], g_host[256], g_inner[MAX_PATH];

static HWND part(int id) { return GetDlgItem(g_st, id); }
static void state(const WCHAR *s)
{
    SetWindowTextW(part(IDC_STATE), s);
    NotifyWinEvent(EVENT_OBJECT_NAMECHANGE, part(IDC_STATE), OBJID_WINDOW, 0);
}

/* ---- vxstore.exe --------------------------------------------------------------------- */
static void post_line(const char *s, DWORD n)
{
    WCHAR *w = HeapAlloc(GetProcessHeap(), 0, ((SIZE_T)n + 1) * sizeof(WCHAR));
    int k;
    if (!w) return;
    k = n ? MultiByteToWideChar(CP_UTF8, 0, s, (int)n, w, (int)n) : 0;
    w[k > 0 ? k : 0] = 0;
    if (!PostMessageW(g_st, WM_ST_LINE, 0, (LPARAM)w)) HeapFree(GetProcessHeap(), 0, w);
}

static DWORD WINAPI store_thread(void *arg)
{
    WCHAR *cmd = arg, exe[MAX_PATH];
    static char buf[8192];
    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    HANDLE rd = NULL, wr = NULL;
    DWORD code = NOT_STARTED, have = 0, got, i, from;
    BOOL ran = FALSE;
    vx_tool_path(L"vxstore.exe", exe);
    /* for secvx's TLS (the service sees to that when it starts, own_programs(); here if it has not yet) */
    if (GetFileAttributesW(exe) != INVALID_FILE_ATTRIBUTES && !vxp_memory_registered(exe)) vxp_open_with(exe, FALSE);
    if (CreatePipe(&rd, &wr, &sa, 0)) {
        SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
        vx_memset(&si, 0, sizeof(si));
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdOutput = si.hStdError = wr;
        EnterCriticalSection(&g_guard);
        if (!g_stop && (ran = CreateProcessW(exe, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) != 0) g_child = pi.hProcess;
        LeaveCriticalSection(&g_guard);
        CloseHandle(wr);
        while (ran && ReadFile(rd, buf + have, sizeof(buf) - have, &got, NULL) && got) {
            have += got;
            for (from = i = 0; i < have; i++) {
                if (buf[i] != '\n') continue;
                post_line(buf + from, i - from - (i > from && buf[i - 1] == '\r'));
                from = i + 1;
            }
            if (!from && have == sizeof(buf)) from = have;          /* (no line of vxstore's is that long) */
            MoveMemory(buf, buf + from, have - from);
            have -= from;
        }
        CloseHandle(rd);
    }
    if (ran) {
        WaitForSingleObject(pi.hProcess, INFINITE);
        if (!GetExitCodeProcess(pi.hProcess, &code)) code = ST_NO_ANSWER;
        EnterCriticalSection(&g_guard);
        g_child = NULL;
        LeaveCriticalSection(&g_guard);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    HeapFree(GetProcessHeap(), 0, cmd);
    PostMessageW(g_st, WM_ST_END, code, 0);
    return 0;
}

static void controls(void)
{
    BOOL busy = g_doing != DO_NOTHING;
    int row = (int)SendMessageW(g_rows, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_SELECTED);
    HWND f = GetFocus();
    BOOL can = busy || (row >= 0 && row < g_nfound && vx_wcscmp(g_found[row].how, L"only"));
    SetWindowTextW(part(IDC_INSTALL), busy ? L"&Stop" : L"&Install...");
    EnableWindow(part(IDC_INSTALL), can);
    EnableWindow(part(IDC_SEARCH), !busy);
    EnableWindow(part(IDC_WORDS), !busy);
    EnableWindow(g_rows, !busy);
    if (!f || !IsWindowEnabled(f)) SetFocus(part(busy ? IDC_INSTALL : g_nfound ? IDC_FOUND : IDC_WORDS));
}

static void stop(void)
{
    EnterCriticalSection(&g_guard);
    g_stop = TRUE;
    if (g_child) TerminateProcess(g_child, 1);
    LeaveCriticalSection(&g_guard);
}

static void bar(BOOL show, BOOL moves)
{
    HWND b = part(IDC_PROGRESS);
    SetWindowLongW(b, GWL_STYLE, (GetWindowLongW(b, GWL_STYLE) & ~PBS_MARQUEE) | (moves ? PBS_MARQUEE : 0));
    SendMessageW(b, PBM_SETMARQUEE, moves, 30);
    ShowWindow(b, show ? SW_SHOW : SW_HIDE);
}

/* vxstore <what> "<of>" */
static void ask_store(int doing, const WCHAR *what, const WCHAR *of)
{
    SIZE_T n = 0, back = 0;
    WCHAR *cmd = HeapAlloc(GetProcessHeap(), 0, 1600 * sizeof(WCHAR));
    if (!cmd) return;
    wsprintfW(cmd, L"vxstore %s \"", what);
    for (n = vx_wcslen(cmd); *of && n < 1500; of++) {        /* quotes, and backslashes before one, as CommandLineToArgvW reads them */
        if (*of == '"') { for (back++; back; back--) cmd[n++] = '\\'; }
        else back = *of == '\\' ? back + 1 : 0;
        cmd[n++] = *of;
        if (*of == '"') back = 0;
    }
    for (; back; back--) cmd[n++] = '\\';
    cmd[n++] = '"';
    cmd[n] = 0;
    g_stop = FALSE;
    g_part[0] = g_file[0] = g_note[0] = 0;
    if (g_thread) { WaitForSingleObject(g_thread, INFINITE); CloseHandle(g_thread); }
    if (!(g_thread = CreateThread(NULL, 0, store_thread, cmd, 0, NULL))) { HeapFree(GetProcessHeap(), 0, cmd); return; }
    g_doing = doing;
    bar(TRUE, TRUE);
    controls();
}

/* ---- searching ------------------------------------------------------------------------ */
static void about_choice(void)
{
    int row = (int)SendMessageW(g_rows, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_SELECTED);
    const WCHAR *h = row >= 0 && row < g_nfound ? g_found[row].how : L"", *t = L"";
    if (!vx_wcscmp(h, L"store")) t = L"The Store names its maker's own installer. VistaExt downloads it from there.";
    else if (!vx_wcscmp(h, L"maker")) t = L"The Store's own version needs Windows 10 or newer. Its maker also offers this program as an ordinary download: VistaExt gets that one.";
    else if (!vx_wcscmp(h, L"list")) t = L"Not from the Store, but from Microsoft's public list of programs. VistaExt downloads it from its maker.";
    else if (!vx_wcscmp(h, L"only")) t = L"Only the Store has this app, and it needs Windows 10 or newer. VistaExt cannot install it. Its maker's website may have another version.";
    SetWindowTextW(part(IDC_ABOUT), t);
}

static void search_now(void)
{
    WCHAR w[500];
    GetWindowTextW(part(IDC_WORDS), w, 500);
    if (g_doing || !w[0]) return;
    SendMessageW(g_rows, LVM_DELETEALLITEMS, 0, 0);
    g_nfound = 0;
    about_choice();
    state(L"Searching...");
    ask_store(DO_SEARCH, L"search", w);
}

static void cell_text(int row, int col, WCHAR *t)
{
    LVITEMW it;
    vx_memset(&it, 0, sizeof(it));
    it.mask = LVIF_TEXT;
    it.iItem = row; it.iSubItem = col;
    it.pszText = t;
    if (!col) SendMessageW(g_rows, LVM_INSERTITEMW, 0, (LPARAM)&it);
    else SendMessageW(g_rows, LVM_SETITEMTEXTW, row, (LPARAM)&it);
}

/* APP <ref> <how> <name> <maker> <version> */
static void add_found(WCHAR *f[6])
{
    found *a = &g_found[g_nfound];
    if (g_nfound == (int)(sizeof(g_found) / sizeof(g_found[0]))) return;
    vx_wcscpyn(a->ref, f[1], 140);
    vx_wcscpyn(a->how, f[2], 8);
    vx_wcscpyn(a->version, f[5], 64);
    cell_text(g_nfound, 0, f[3]);
    cell_text(g_nfound, 1, f[4]);
    cell_text(g_nfound, 2, f[5]);
    cell_text(g_nfound, 3, !vx_wcscmp(f[2], L"only") ? L"Cannot be installed" : !vx_wcscmp(f[2], L"list") ? L"Not from the Store" : L"Can be installed");
    g_nfound++;
}

/* ---- a line, and the end ----------------------------------------------------------------- */
static DWORD number(const WCHAR *s) { DWORD v = 0; while (*s >= '0' && *s <= '9') v = v * 10 + (DWORD)(*s++ - '0'); return v; }

static void take_line(WCHAR *l)
{
    static const struct { const WCHAR *key; WCHAR *to; int cch; } keep[] = {
        { L"NAME", g_name, 128 }, { L"MAKER", g_maker, 128 }, { L"VERSION", g_ver, 64 }, { L"KIND", g_kind, 16 }, { L"HOST", g_host, 256 },
        { L"INNER", g_inner, MAX_PATH }, { L"PART", g_part, MAX_PATH + 8 }, { L"FILE", g_file, MAX_PATH }, { L"NOTE", g_note, 200 },
    };
    WCHAR *f[6] = { l, L"", L"", L"", L"", L"" }, t[200];
    unsigned i;
    int n = 1;
    for (; *l; l++) if (*l == '\t' && n < 6) { *l = 0; f[n++] = l + 1; }
    if (g_stop) { if (!vx_wcscmp(f[0], L"PART")) vx_wcscpyn(g_part, f[1], MAX_PATH + 8); return; }
    if (!vx_wcscmp(f[0], L"APP")) { add_found(f); return; }
    if (!vx_wcscmp(f[0], L"PROGRESS")) {
        DWORD have = number(f[1]), of = number(f[2]);
        if (of) {
            bar(TRUE, FALSE);
            SendMessageW(part(IDC_PROGRESS), PBM_SETPOS, (WPARAM)MulDiv(1000, (int)(have >> 4), (int)(of >> 4) ? (int)(of >> 4) : 1), 0);
            wsprintfW(t, L"Downloading: %u of %u MB", (have + 512) >> 10, (of + 512) >> 10);
        } else wsprintfW(t, L"Downloading: %u MB", (have + 512) >> 10);
        state(t);
        return;
    }
    for (i = 0; i < sizeof(keep) / sizeof(keep[0]); i++) if (!vx_wcscmp(f[0], keep[i].key)) vx_wcscpyn(keep[i].to, f[1], keep[i].cch);
}

static void say_why(DWORD code)
{
    const WCHAR *point = L"The program could not be downloaded", *why;
    state(L"");
    switch (code) {
    case ST_NOTHING: why = L"It is no longer offered. Search again."; break;
    case ST_NO_ANSWER: why = L"The server did not answer, or no longer has the file. Check that this PC is online, then try again."; break;
    case ST_NOT_IT:
        why = L"What arrived is not the file that was published: its checksum is different. It was deleted.\n\nSometimes a maker has just "
              L"replaced the file, and the list follows a day later."; break;
    case ST_NONE_FOR_PC: point = L"There is no version for this PC"; why = L"Its maker offers it only for other kinds of processors, or only as a 64-bit program. If the list has another entry of the same maker, try that one."; break;
    case ST_NOT_WRITTEN: why = L"The file could not be saved in your Downloads folder. Is the disk full?"; break;
    case ST_ONLY_STORE: point = L"Only the Store has this app"; why = L"It needs Windows 10 or newer."; break;
    default:
        why = L"VistaExt's own program for it, vxstore.exe, could not be started. An antivirus program may have removed or blocked it: "
              L"installing VistaExt again puts it back.";
    }
    ui_tell(g_st, TD_WARNING_ICON, point, why);
}

/* What a download opens comes in front of this window. When the question before it closes, this window is in front again and
 * Windows opens the setup behind it: AllowSetForegroundWindow ends with the next key or click, letting go of Alt is enough. The
 * window in front may hand that on itself: each new window of a program started since then, once. */
#define TIMER_FRONT 7
#define FRONT_MS 180000
static DWORD g_opened;                                       /* when a download was opened */
static DWORD g_before[256];                                  /* the programs that had windows by then (not their start times: a clock may be set back) */
static int g_nbefore;
static HWND g_shown[16];                                     /* brought to the front already */
static int g_nshown;
static BOOL is_before(DWORD pid)
{
    int i;
    for (i = 0; i < g_nbefore; i++) if (g_before[i] == pid) return TRUE;
    return FALSE;
}
static BOOL CALLBACK before_cb(HWND w, LPARAM lp)
{
    DWORD pid = 0;
    (void)lp;
    GetWindowThreadProcessId(w, &pid);
    if (!is_before(pid)) g_before[g_nbefore++] = pid;
    return g_nbefore < (int)ARRAYSIZE(g_before);
}
static BOOL CALLBACK new_cb(HWND w, LPARAM lp)
{
    DWORD pid = 0;
    int i;
    if (!IsWindowVisible(w) || IsIconic(w) || (GetWindowLongW(w, GWL_STYLE) & WS_CAPTION) != WS_CAPTION || (GetWindowLongW(w, GWL_EXSTYLE) & WS_EX_NOACTIVATE)) return TRUE;
    for (i = 0; i < g_nshown; i++) if (g_shown[i] == w) return TRUE;
    GetWindowThreadProcessId(w, &pid);
    if (is_before(pid)) return TRUE;
    *(HWND *)lp = w;
    return FALSE;
}
static void bring_new(void)
{
    HWND w = NULL;
    DWORD pid = 0;
    if (GetTickCount() - g_opened > FRONT_MS || g_nshown == ARRAYSIZE(g_shown)) { KillTimer(g_st, TIMER_FRONT); return; }
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    if (pid != GetCurrentProcessId()) return;                /* something else is in front already: leave it */
    EnumWindows(new_cb, (LPARAM)&w);
    if (w) { g_shown[g_nshown++] = w; SetForegroundWindow(w); }
}

static BOOL start_file(const WCHAR *file, const WCHAR *args)
{
    g_nbefore = 0;
    EnumWindows(before_cb, 0);
    if (g_nbefore == ARRAYSIZE(g_before)) g_nbefore = 0;
    g_opened = GetTickCount();
    g_nshown = 0;
    if (g_nbefore) SetTimer(g_st, TIMER_FRONT, 300, NULL);        /* (more programs than fit: Windows decides) */
    AllowSetForegroundWindow(ASFW_ANY);                      /* Windows' question about it, and its setup, open in front of this window */
    if (vx_is_elevated() && vx_run_as_user(file, args, NULL)) return TRUE;
    return (INT_PTR)ShellExecuteW(g_st, NULL, file, args, NULL, SW_SHOWNORMAL) > 32;
}

static void open_download(void)
{
    WCHAR tray[MAX_PATH], arg[MAX_PATH + 20], t[MAX_PATH + 80];
    const WCHAR *name = g_file, *p;
    BOOL ok;
    for (p = g_file; *p; p++) if (*p == '\\') name = p + 1;
    if (!vx_wcscmp(g_kind, L"zip")) {
        GetWindowsDirectoryW(tray, MAX_PATH - 20);
        vx_wcscatn(tray, L"\\explorer.exe", MAX_PATH);
        wsprintfW(arg, L"/select,\"%s\"", g_file);
        ok = start_file(tray, arg);
        wsprintfW(t, L"Downloaded. Unpack %.80s, then start %.100s in it.", name, g_inner[0] ? g_inner : L"the program");
    } else {
        ok = FALSE;
        vx_tool_path(L"vxtray.exe", tray);
        wsprintfW(arg, L"/run \"%s\"", g_file);
        if ((!vx_wcscmp(g_kind, L"setup") || !vx_wcscmp(g_kind, L"portable")) && vx_setting(L"Enabled", 1) && GetFileAttributesW(tray) != INVALID_FILE_ATTRIBUTES)
            ok = start_file(tray, arg);
#if VX_OS == 600
        else if (GetFileAttributesW(tray) != INVALID_FILE_ATTRIBUTES) {      /* (Vista's own question fails: vxtray/marked.c) */
            wsprintfW(arg, L"/start \"%s\"", g_file);
            ok = start_file(tray, arg);
        }
#endif
        if (!ok) ok = start_file(g_file, NULL);              /* (.msi, .msix: VistaExt's msifix opens them) */
        wsprintfW(t, ok ? L"Opened %.120s. Follow its steps. The file stays in your Downloads folder." : L"%.120s is in your Downloads folder, but could not be opened.", name);
    }
    state(t);
}

static BOOL sure(void)
{
    static WCHAR point[260], text[1500];
    BOOL alone = !vx_wcscmp(g_kind, L"portable"), zip = !vx_wcscmp(g_kind, L"zip");
    wsprintfW(point, alone || zip ? L"Download %.100s %.60s?" : L"Install %.100s %.60s?", g_name, g_ver);
    if (!g_ver[0]) point[vx_wcslen(point) - 2] = '?', point[vx_wcslen(point) - 1] = 0;
    wsprintfW(text, L"Made by %.100s. VistaExt downloads it from %.120s into your Downloads folder, checks that it is the published file, and %s\n\n"
                    L"It was made for newer versions of Windows. VistaExt helps it run here, but cannot promise that it does. "
                    L"Its maker's licence terms apply.",
              g_maker[0] ? g_maker : L"an unnamed maker", g_host, zip ? L"shows you where it is." : alone ? L"starts it. It needs no installation." : L"opens it.");
    return ui_ask(g_st, NULL, point, text, zip ? L"&Download" : alone ? L"&Download and start" : L"&Download and install");
}

static void ended(DWORD code)
{
    int was = g_doing, row;
    WCHAR t[160];
    g_doing = DO_NOTHING;
    bar(FALSE, FALSE);
    if (g_stop && g_part[0]) DeleteFileW(g_part);
    if (!g_open) return;
    controls();
    if (g_stop) { state(L"Stopped."); return; }
    row = (int)SendMessageW(g_rows, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_SELECTED);
    if (was == DO_SEARCH) {
        if (code == ST_OK) {
            LVITEMW it;
            vx_memset(&it, 0, sizeof(it));
            it.state = it.stateMask = LVIS_SELECTED | LVIS_FOCUSED;
            SendMessageW(g_rows, LVM_SETITEMSTATE, 0, (LPARAM)&it);
            wsprintfW(t, g_nfound == 1 ? L"1 program found." : L"%d programs found.", g_nfound);
            if (g_note[0]) { vx_wcscatn(t, L" ", 160); vx_wcscatn(t, g_note, 160); }
            state(t);
            SetFocus(g_rows);
            controls();
        } else if (code == ST_NOTHING) state(L"Nothing found. Try fewer words, or only the program's name.");
        else if (code == ST_NO_ANSWER) state(L"The Store did not answer. Check that this PC is online, then try again.");
        else say_why(code);
        if (code) SetFocus(part(IDC_WORDS));
    } else if (code) say_why(code);
    else if (was == DO_SHOW) {
        state(L"");
        if (row >= 0 && sure()) { state(L"Downloading..."); ask_store(DO_GET, L"get", g_found[row].ref); }
    } else open_download();
}

static void install(void)
{
    int row = (int)SendMessageW(g_rows, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_SELECTED);
    if (g_doing) { stop(); state(L"Stopping..."); return; }
    if (row < 0 || row >= g_nfound || !vx_wcscmp(g_found[row].how, L"only")) return;
    g_name[0] = g_maker[0] = g_ver[0] = g_kind[0] = g_host[0] = g_inner[0] = 0;
    state(L"Looking for the installer...");
    ask_store(DO_SHOW, L"show", g_found[row].ref);
}

/* ---- the window ------------------------------------------------------------------------------ */
static void build(void)
{
    static const struct { const WCHAR *t; int w; } cols[] = { { L"Name", 214 }, { L"Maker", 142 }, { L"Version", 80 }, { L"", 124 } };
    static const WCHAR hint[] = L"Type the program's name, or paste a link from apps.microsoft.com. No Microsoft account is needed.";
    HFONT f = g_stlook.font;
    unsigned i;
    int y = 14, h;
    SendMessageW(ui_add(g_st, L"STATIC", L"Get an app from the Microsoft Store", WS_VISIBLE | SS_NOPREFIX, 0, M, y, R - M, 22, IDC_HEAD, f), WM_SETFONT, (WPARAM)g_stlook.head, 0);
    y += 26;
    h = ui_text_height(hint, f, R - M);
    ui_add(g_st, L"STATIC", hint, WS_VISIBLE | SS_NOPREFIX, 0, M, y, R - M, h, -1, f);
    y += h + 8;
    SendMessageW(ui_add(g_st, L"EDIT", L"", WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL, WS_EX_CLIENTEDGE, M, y, R - M - 88, 23, IDC_WORDS, f), EM_LIMITTEXT, 480, 0);
    ui_add(g_st, L"BUTTON", L"Searc&h", WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, 0, R - 80, y, 80, 23, IDC_SEARCH, f);
    y += 32;
    g_rows = ui_add(g_st, WC_LISTVIEWW, L"", WS_VISIBLE | WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, WS_EX_CLIENTEDGE,
                    M, y, R - M, 206, IDC_FOUND, f);
    SendMessageW(g_rows, LVM_SETEXTENDEDLISTVIEWSTYLE, 0, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
    SetWindowTheme(g_rows, L"Explorer", NULL);
    for (i = 0; i < sizeof(cols) / sizeof(cols[0]); i++) {
        LVCOLUMNW c;
        vx_memset(&c, 0, sizeof(c));
        c.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
        c.cx = ui_px(cols[i].w);
        c.pszText = (WCHAR *)cols[i].t;
        c.iSubItem = (int)i;
        SendMessageW(g_rows, LVM_INSERTCOLUMNW, i, (LPARAM)&c);
    }
    y += 213;
    h = ui_text_height(L"x\nx", f, R - M);
    ui_add(g_st, L"STATIC", L"", WS_VISIBLE | SS_NOPREFIX, 0, M, y, R - M, h, IDC_ABOUT, f);
    y += h + 6;
    ui_add(g_st, L"STATIC", L"", WS_VISIBLE | SS_NOPREFIX | SS_ENDELLIPSIS, 0, M, y, R - M, 16, IDC_STATE, f);
    y += 20;
    SendMessageW(ui_add(g_st, PROGRESS_CLASSW, L"", 0, 0, M, y, R - M, 12, IDC_PROGRESS, f), PBM_SETRANGE32, 0, 1000);
    y += 20;
    g_line = y;
    ui_add(g_st, L"BUTTON", L"&Install...", WS_VISIBLE | WS_TABSTOP | WS_DISABLED, 0, R - 180, y + (BAR - 23) / 2 + 1, 92, 23, IDC_INSTALL, f);
    ui_add(g_st, L"BUTTON", L"Close", WS_VISIBLE | WS_TABSTOP, 0, R - 80, y + (BAR - 23) / 2 + 1, 80, 23, IDC_SHUT, f);
    ui_fit_and_center(g_st, W, g_line + BAR);
}

static LRESULT CALLBACK store_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDOK: if (GetFocus() == part(IDC_FOUND)) install(); else search_now(); break;
        case IDC_SEARCH: search_now(); break;
        case IDC_INSTALL: install(); break;
        case IDC_SHUT: case IDCANCEL: SendMessageW(h, WM_CLOSE, 0, 0); break;
        }
        return 0;
    case WM_NOTIFY: {
        const NMHDR *n = (const NMHDR *)lp;
        if (n->idFrom == IDC_FOUND && n->code == LVN_ITEMCHANGED) { about_choice(); controls(); }
        else if (n->idFrom == IDC_FOUND && n->code == NM_DBLCLK && !g_doing) install();
        return 0;
    }
    case WM_ST_LINE: take_line((WCHAR *)lp); HeapFree(GetProcessHeap(), 0, (void *)lp); return 0;
    case WM_ST_END: ended((DWORD)wp); return 0;
    case WM_TIMER:
        if (wp == TIMER_FRONT) { bring_new(); return 0; }
        break;
    case WM_ERASEBKGND: ui_paint_panels(h, (HDC)wp, &g_stlook, ui_px(g_line)); return 1;
    case WM_CTLCOLORSTATIC:
        SetTextColor((HDC)wp, (HWND)lp == part(IDC_HEAD) ? g_stlook.headcol : GetSysColor(COLOR_WINDOWTEXT));
        SetBkColor((HDC)wp, GetSysColor(COLOR_WINDOW));
        return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
    case WM_CTLCOLORBTN:
        return (LRESULT)GetSysColorBrush((HWND)lp == part(IDC_SEARCH) ? COLOR_WINDOW : COLOR_BTNFACE);
    case WM_THEMECHANGED: case WM_SYSCOLORCHANGE:
        ui_look_load(h, &g_stlook);
        SendMessageW(part(IDC_HEAD), WM_SETFONT, (WPARAM)g_stlook.head, TRUE);
        InvalidateRect(h, NULL, TRUE);
        break;
    case WM_CLOSE: g_open = FALSE; return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

/* stays until it is closed; <owner> waits meanwhile. words: searched for at once */
void store_window(HWND owner, const WCHAR *words)
{
    HINSTANCE inst = GetModuleHandleW(NULL);
    WNDCLASSEXW wc;
    MSG m;
    BOOL quit = FALSE;
    if (g_open) return;
    vx_memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = store_proc;
    wc.hInstance = inst;
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.lpszClassName = L"VistaExtStore";
    RegisterClassExW(&wc);
    InitializeCriticalSection(&g_guard);
    g_nfound = 0; g_doing = DO_NOTHING;
    g_st = CreateWindowExW(WS_EX_CONTROLPARENT | WS_EX_DLGMODALFRAME, wc.lpszClassName, L"Get a Store app - VistaExt", WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN,
                           0, 0, 0, 0, owner, NULL, inst, NULL);
    if (!g_st) { DeleteCriticalSection(&g_guard); return; }
    ui_look_load(g_st, &g_stlook);
    build();
    ui_cues(g_st);
    g_open = TRUE;
    if (owner) EnableWindow(owner, FALSE);
    ShowWindow(g_st, SW_SHOW);
    SetFocus(part(IDC_WORDS));
    if (words && *words) { SetWindowTextW(part(IDC_WORDS), words); search_now(); }
    while (g_open) {
        if (GetMessageW(&m, NULL, 0, 0) <= 0) { quit = TRUE; g_open = FALSE; break; }
        if (IsDialogMessageW(g_st, &m)) continue;
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    if (g_thread) {                                          /* its last lines are still read: the name of a file to delete is in them */
        stop();
        WaitForSingleObject(g_thread, INFINITE);
        CloseHandle(g_thread);
        g_thread = NULL;
        while (PeekMessageW(&m, g_st, WM_ST_LINE, WM_ST_END, PM_REMOVE)) DispatchMessageW(&m);
    }
    if (owner) { EnableWindow(owner, TRUE); SetActiveWindow(owner); }
    DestroyWindow(g_st);
    g_st = NULL;
    ui_look_free(&g_stlook);
    if (g_stlook.font) { DeleteObject(g_stlook.font); g_stlook.font = NULL; }
    DeleteCriticalSection(&g_guard);
    if (quit) PostQuitMessage((int)m.wParam);
}
