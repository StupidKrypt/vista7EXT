/* reports.c - automatic error reports: following programs, and deciding
 * whether one has gone wrong.
 *
 * Followed are the programs VistaExt runs or watches - setups above all - and
 * what they start. Each says so when it starts (vxload; kernelvx for a
 * program whose file was changed), and names the programs it starts that
 * will not say so themselves. The service opens the process before it
 * answers, so it always learns how it ended, also when it ended at once.
 *
 * Requests (the pipe, vxauto.c). Who asks is taken from the pipe itself,
 * never from the request, and a request about another program is checked
 * (its child; its own session):
 *   RUNS <kind> <command line>     I have started (w watched only, s setup,
 *                                  m any other program)
 *   CHILD <pid> <command line>     I have started this one
 *   BLOCK <section handle>         my notes are here (vx_watch, common/vx.h)
 *   CRASH <thread> <pointers>      nothing caught this exception: the answer
 *                                  comes when the dump is made
 *   WINDOW <pid>                   the crash window, shown for this program:
 *                                  where its report is
 *   TRACKED <pid>                  the tray icon: is this one followed?
 *   DIALOG <pid> <text>            the tray icon: a message box it shows
 *   SAYSOLD <pid> <text>           the tray icon: a program not followed says
 *                                  this Windows is too old (said_too_old)
 *   MSIFAIL <code> <log>|<package> msifix: a package was not installed
 *
 * A report is made (reportfile.c) when a program
 *   - crashes, or cannot start because a DLL or a function is missing,
 *   - is a setup and ends with an error code,
 *   - has windows and ends with an error code within 10 seconds.
 * Switched off with HKLM\SOFTWARE\VistaExt "Reports" = 0 (tray icon): then
 * nothing is followed and nothing is written. Nothing is ever sent. */
#include "reports.h"
#include "../common/setupkind.h"
#include "../common/refusal.h"
#include "../common/private.h"
#include "../common/diag.h"
#include <winternl.h>
#include <stdarg.h>
#include <wtsapi32.h>

#define SETTLE_MS 1500          /* after its end: the event log, the window, a last message box */
#define CLOSING_MS 10000        /* ... and for 0xC0000142: is Windows signing the user out? (desktop_closing) */
#define DLL_INIT_FAILED 0xC0000142
#define DLL_INIT_FAILED_LOGOFF 0xC000026B
#define KEEP_MS   60000         /* an ended program stays in the picture this long */
#define MAX_PROCS 1024
#define PER_HOUR  3             /* reports for the same program and code */

static CRITICAL_SECTION g_rcs;  /* the list, and every proc's fields until it is judged */
static proc *g_procs;
static int g_nprocs;
static HANDLE g_rev;            /* something ended or came (auto-reset) */

BOOL reports_on(void) { return vx_setting(L"Reports", 1) != 0; }

/* ---- small things ---------------------------------------------------------- */
void t_add(text *t, const WCHAR *s)
{
    SIZE_T l = vx_wcslen(s);
    if (t->n + l + 1 > t->cap) {
        SIZE_T nc = (t->n + l + 1) * 2 + 1000;
        WCHAR *np = t->p ? HeapReAlloc(GetProcessHeap(), 0, t->p, nc * sizeof(WCHAR)) : HeapAlloc(GetProcessHeap(), 0, nc * sizeof(WCHAR));
        if (!np) return;
        t->p = np;
        t->cap = nc;
    }
    vx_memcpy(t->p + t->n, s, (l + 1) * sizeof(WCHAR));
    t->n += l;
}

void t_f(text *t, const WCHAR *fmt, ...)
{
    WCHAR b[1100];
    va_list ap;
    va_start(ap, fmt);
    wvsprintfW(b, fmt, ap);
    va_end(ap);
    t_add(t, b);
}

void t_free(text *t)
{
    if (t->p) HeapFree(GetProcessHeap(), 0, t->p);
    t->p = NULL;
    t->n = t->cap = 0;
}

ULONGLONG now_ft(void)
{
    FILETIME f;
    GetSystemTimeAsFileTime(&f);
    return ((ULONGLONG)f.dwHighDateTime << 32) | f.dwLowDateTime;
}

/* local time; form: six %u (year, month, day, hour, minute, second) */
void time_text(ULONGLONG ft, WCHAR *out, const WCHAR *form)
{
    FILETIME u, l;
    SYSTEMTIME s;
    u.dwLowDateTime = (DWORD)ft;
    u.dwHighDateTime = (DWORD)(ft >> 32);
    if (!FileTimeToLocalFileTime(&u, &l) || !FileTimeToSystemTime(&l, &s)) { out[0] = 0; return; }
    wsprintfW(out, form, s.wYear, s.wMonth, s.wDay, s.wHour, s.wMinute, s.wSecond);
}

static ULONG_PTR number(const WCHAR **s)
{
    ULONG_PTR v = 0;
    while (**s >= '0' && **s <= '9') v = v * 10 + (ULONG_PTR)(*(*s)++ - '0');
    if (**s == ' ') (*s)++;
    return v;
}

/* a line in programs.log: what ran and how it ended, without command lines
 * (every user can read that file) */
static void note(const proc *p, const WCHAR *what)
{
    text t = { NULL, 0, 0 };
    WCHAR when[24];
    time_text(p->ended ? p->ended_at : p->started, when, L"%04u-%02u-%02u %02u:%02u:%02u");
    t_f(&t, L"%s  %s  ", when, what);
    t_add(&t, p->exe);
    if (p->ended) t_f(&t, L"  exit code %d (0x%08X) after %u s", p->code, p->code, (DWORD)((p->ended_at - p->started) / 10000000));
    if (p->dir[0]) { t_add(&t, L"  report: "); t_add(&t, base_name(p->dir)); }
    t_add(&t, L"\r\n");
    if (t.p) vx_diag_append(L"programs.log", t.p);
    t_free(&t);
}

/* ---- the list (under g_rcs) -------------------------------------------------- */
/* followed, and its end not yet looked at. (While the service holds a handle
 * to a process, Windows gives its number to no other.) */
static proc *find(DWORD pid)
{
    proc *p;
    for (p = g_procs; p && (p->pid != pid || p->judged); p = p->next) ;
    return p;
}

static proc *root_of_tree(proc *p) { while (p->parent) p = p->parent; return p; }

static BOOL same_program(const proc *a, const proc *b) { return !vx_wcsicmp(a->exe, b->exe); }

/* a sandboxed process' own token (a browser's renderer) is too weak to start
 * a helper program with, so its parent's is taken. A copy: the parent may be
 * dropped from the list meanwhile. */
HANDLE starting_token(const proc *p)
{
    HANDLE r = NULL;
    EnterCriticalSection(&g_rcs);
    for (; p && !r; p = p->parent) {
        BYTE b[128];
        DWORD n, rid = 0;
        if (!p->token) continue;
        if (GetTokenInformation(p->token, TokenIntegrityLevel, b, sizeof(b), &n)) {
            PSID sid = ((TOKEN_MANDATORY_LABEL *)b)->Label.Sid;
            rid = *GetSidSubAuthority(sid, *GetSidSubAuthorityCount(sid) - 1);
        }
        if (rid >= SECURITY_MANDATORY_MEDIUM_RID && !IsTokenRestricted(p->token) &&
            !DuplicateHandle(GetCurrentProcess(), p->token, GetCurrentProcess(), &r, 0, FALSE, DUPLICATE_SAME_ACCESS)) r = NULL;
    }
    LeaveCriticalSection(&g_rcs);
    return r;
}

static VOID CALLBACK on_end(PVOID ctx, BOOLEAN timed_out)
{
    proc *p = ctx;
    p->tend = GetTickCount();
    InterlockedExchange(&p->ended, 1);
    SetEvent(g_rev);
}

static void free_proc(proc *p)           /* (not in the list any more) */
{
    if (p->wait) UnregisterWaitEx(p->wait, INVALID_HANDLE_VALUE);      /* waits for on_end */
    if (p->block) UnmapViewOfFile(p->block);
    if (p->token) CloseHandle(p->token);
    if (p->h) CloseHandle(p->h);
    HeapFree(GetProcessHeap(), 0, p);
}

static DWORD parent_pid(HANDLE h)
{
    PROCESS_BASIC_INFORMATION b;
    if (NtQueryInformationProcess(h, ProcessBasicInformation, &b, sizeof(b), NULL) < 0) return 0;
    return (DWORD)(ULONG_PTR)b.Reserved3;                /* InheritedFromUniqueProcessId */
}

/* opens a process; parent: it must have been started by that one (0: any) */
static proc *open_proc(DWORD pid, DWORD parent)
{
    proc *p = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*p));
    FILETIME c, e, k, u;
    DWORD n = MAX_PATH;
    if (!p) return NULL;
    p->pid = pid;
    p->h = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | PROCESS_DUP_HANDLE, FALSE, pid);
    if (!p->h || (parent && parent_pid(p->h) != parent) || !QueryFullProcessImageNameW(p->h, 0, p->exe, &n)) { free_proc(p); return NULL; }
    vx_real_path(p->exe, p->exe);
    ProcessIdToSessionId(pid, &p->session);
    p->started = GetProcessTimes(p->h, &c, &e, &k, &u) ? ((ULONGLONG)c.dwHighDateTime << 32) | c.dwLowDateTime : now_ft();
    if (!OpenProcessToken(p->h, TOKEN_QUERY | TOKEN_DUPLICATE | TOKEN_ASSIGN_PRIMARY | TOKEN_IMPERSONATE, &p->token)) p->token = NULL;
    if (p->token && ImpersonateLoggedOnUser(p->token)) {
        pe_kind(p->exe, &p->gui, &p->is64);
        RevertToSelf();
    }
    return p;
}

/* A program a setup started is registered like a setup, so that what it
 * starts is looked at too. For the reports only a real one is (its end code
 * says whether it worked): by what it is, or unpacked to a "Temp" folder -
 * not the program that was just installed. */
static WCHAR setup_kind(const proc *p)
{
    WCHAR kind = 's';
    if (!contains_ci(p->exe, L"temp\\") && p->token && ImpersonateLoggedOnUser(p->token)) {
        if (!is_setup(p->exe)) kind = 'm';
        RevertToSelf();
    }
    return kind;
}

/* follow this process from now on */
static void follow(DWORD pid, WCHAR kind, const WCHAR *cmd, DWORD parent)
{
    proc *p, *q;
    DWORD pp;
    EnterCriticalSection(&g_rcs);
    if ((p = find(pid))) {                        /* named by its parent before, and now by itself */
        p->users++;
        LeaveCriticalSection(&g_rcs);
        if (kind == 's') kind = setup_kind(p);
        EnterCriticalSection(&g_rcs);
        if (kind != 'c') p->kind = kind;
        p->users--;
        LeaveCriticalSection(&g_rcs);
        return;
    }
    LeaveCriticalSection(&g_rcs);
    if (!(p = open_proc(pid, parent))) return;
    if (kind == 'c' && !vx_wcsicmp(base_name(p->exe), L"vxwatch.exe")) { free_proc(p); return; }      /* VistaExt's crash window */
    p->kind = kind == 's' ? setup_kind(p) : kind;
    vx_wcscpyn(p->cmd, cmd, sizeof(p->cmd) / sizeof(WCHAR));
    pp = parent_pid(p->h);
    EnterCriticalSection(&g_rcs);
    if (g_nprocs >= MAX_PROCS || find(pid)) { LeaveCriticalSection(&g_rcs); free_proc(p); return; }
    for (q = g_procs; q; q = q->next)             /* (one that ended keeps its number here: see find) */
        if (q->pid == pp && q->started <= p->started) { p->parent = q; break; }
    p->next = g_procs;
    g_procs = p;
    g_nprocs++;
    if (!RegisterWaitForSingleObject(&p->wait, p->h, on_end, p, INFINITE, WT_EXECUTEONLYONCE)) p->wait = NULL;
    LeaveCriticalSection(&g_rcs);
    SetEvent(g_rev);                              /* (its line in programs.log: the program does not wait for it) */
}

/* ---- the notes kernelvx keeps --------------------------------------------------- */
/* The handle is the program's word: what it names is made sure of first. A
 * section in the page file, committed, is always readable here; one over a
 * file of the program's choosing could make this process wait or fault. */
typedef struct { PVOID base; ULONG attributes; LARGE_INTEGER size; } section_basic;

static void take_block(proc *p, HANDLE theirs)
{
    LONG (WINAPI *query)(HANDLE, int, PVOID, ULONG, PULONG) =
        (LONG (WINAPI *)(HANDLE, int, PVOID, ULONG, PULONG))(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQuerySection");
    section_basic b;
    HANDLE sec;
    if (p->block || !query || !DuplicateHandle(p->h, theirs, GetCurrentProcess(), &sec, SECTION_MAP_READ | SECTION_QUERY, FALSE, 0)) return;
    if (query(sec, 0, &b, sizeof(b), NULL) >= 0 && (b.attributes & SEC_COMMIT) && !(b.attributes & (SEC_FILE | SEC_IMAGE)) &&
        b.size.QuadPart >= (LONGLONG)sizeof(vx_watch)) {
        p->block = MapViewOfFile(sec, FILE_MAP_READ, 0, 0, sizeof(vx_watch));
        if (p->block && p->block->magic != VX_WATCH_MAGIC) { UnmapViewOfFile(p->block); p->block = NULL; }
    }
    CloseHandle(sec);
}

/* ---- not too many ---------------------------------------------------------------- */
static BOOL allowed(const WCHAR *exe, DWORD code)
{
    static struct { WCHAR exe[MAX_PATH]; DWORD code, when; } seen[64];
    static int next;
    int i, n = 0;
    DWORD now = GetTickCount();
    BOOL ok;
    EnterCriticalSection(&g_rcs);
    for (i = 0; i < 64; i++)
        if (seen[i].when && now - seen[i].when < 3600000 && seen[i].code == code && !vx_wcsicmp(seen[i].exe, exe)) n++;
    if ((ok = n < PER_HOUR)) {
        vx_wcscpyn(seen[next].exe, exe, MAX_PATH);
        seen[next].code = code;
        seen[next].when = now ? now : 1;
        next = (next + 1) % 64;
    }
    LeaveCriticalSection(&g_rcs);
    return ok;
}

/* ---- Windows' own words (its event log, events.c) ---------------------------------- */
static struct { WCHAR app[80]; ULONGLONG when; WCHAR t[1500]; } g_events[24];
static int g_nextevent;

static void events_of(const proc *p, text *t)
{
    const WCHAR *b = base_name(p->exe);
    int i;
    EnterCriticalSection(&g_rcs);
    for (i = 0; i < 24; i++) {
        int k = (g_nextevent + i) % 24;
        if (!g_events[k].when || g_events[k].when + 20000000 < p->started) continue;
        if (g_events[k].app[0] ? vx_wcsicmp(g_events[k].app, b) : !IS_SETUP(p)) continue;
        t_add(t, g_events[k].t);
    }
    LeaveCriticalSection(&g_rcs);
}

/* the tray icon shows it (these values wake it) and opens the folder on a click */
static void tell_user(const WCHAR *dir, DWORD session, const WCHAR *again, const WCHAR *sentence)
{
    HKEY k;
    DWORD id = GetTickCount() | 1;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, VX_REG_ROOT, 0, NULL, 0, KEY_SET_VALUE | VX_REG_VIEW, NULL, &k, NULL)) return;
    RegSetValueExW(k, L"Report", 0, REG_SZ, (const BYTE *)sentence, (DWORD)((vx_wcslen(sentence) + 1) * sizeof(WCHAR)));
    RegSetValueExW(k, L"ReportDir", 0, REG_SZ, (const BYTE *)dir, (DWORD)((vx_wcslen(dir) + 1) * sizeof(WCHAR)));
    RegSetValueExW(k, L"ReportRun", 0, REG_SZ, (const BYTE *)again, (DWORD)((vx_wcslen(again) + 1) * sizeof(WCHAR)));
    RegSetValueExW(k, L"ReportSession", 0, REG_DWORD, (const BYTE *)&session, sizeof(session));
    RegSetValueExW(k, L"ReportId", 0, REG_DWORD, (const BYTE *)&id, sizeof(id));
    RegCloseKey(k);
}

/* a program that could not start at all: no process to follow */
static void without_process(const WCHAR *path, int why, DWORD code, const WCHAR *events)
{
    proc *p;
    WCHAR sentence[400];
    if (!allowed(path, code) || !(p = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*p)))) return;
    p->kind = 'p';
    p->code = code;
    p->started = p->ended_at = now_ft();
    p->session = WTSGetActiveConsoleSessionId();
    WTSQueryUserToken(p->session, &p->token);
    vx_wcscpyn(p->exe, path, MAX_PATH);
    if (p->token && ImpersonateLoggedOnUser(p->token)) {
        pe_kind(p->exe, &p->gui, &p->is64);
        RevertToSelf();
    }
    if (report_folder(p)) {
        report_write(p, why, NULL, events, sentence, 400);
        p->ended = 1;
        note(p, L"FAILED   ");
        tell_user(p->dir, p->session, L"", sentence);
        report_tidy();
    }
    free_proc(p);
}

void reports_event(const WCHAR *app, const WCHAR *path, const WCHAR *t, BOOL cannot_start)
{
    WCHAR dir[MAX_PATH] = L"";
    BOOL known = FALSE;
    proc *p;
    if (!reports_on()) return;
    EnterCriticalSection(&g_rcs);
    vx_wcscpyn(g_events[g_nextevent].app, app, 80);
    vx_wcscpyn(g_events[g_nextevent].t, t, 1500);
    g_events[g_nextevent].when = now_ft();
    g_nextevent = (g_nextevent + 1) % 24;
    for (p = g_procs; p; p = p->next) {
        if (app[0] ? vx_wcsicmp(base_name(p->exe), app) : !IS_SETUP(p)) continue;
        known = TRUE;
        if (p->judged && p->dir[0] && !dir[0]) vx_wcscpyn(dir, p->dir, MAX_PATH);      /* its report is written: added to it */
    }
    LeaveCriticalSection(&g_rcs);
    if (dir[0]) {
        report_append(dir, L"\r\nWindows' error log, a moment later\r\n");
        report_append(dir, t);
    } else if (!known && cannot_start && path[0]) {
        DWORD code = 0xC0000135;
        const WCHAR *s;
        for (s = t; *s; s++)
            if (!vx_wcsnicmp(s, L"Entry Point Not Found", 21) || !vx_wcsnicmp(s, L"could not be located", 20)) {
                code = 0xC0000139;
                break;
            }
        without_process(path, WHY_NO_START, code, t);
    }
}

/* ---- the end of a program ------------------------------------------------------------ */
static const WCHAR *kind_words(const proc *p)
{
    switch (p->kind) {
    case 'w': return L"setup, watched only";
    case 's': return L"setup, run with VistaExt";
    case 'm': return L"run with VistaExt";
    case 'p': return L"changed by an earlier VistaExt";
    case 'i': return L"Windows Installer package";
    }
    return L"not changed by VistaExt";
}

/* (under g_rcs) the programs of p's tree, those it started below it */
static void tree_text(const proc *top, const proc *mark, int depth, text *t)
{
    const proc *q;
    WCHAR w[24];
    int i;
    if (depth > 12) return;
    time_text(top->started, w, L"%04u-%02u-%02u %02u:%02u:%02u");
    t_add(t, w + 10);                             /* " 14:03:59" */
    for (i = 0; i < depth; i++) t_add(t, L"    ");
    t_add(t, top == mark ? L"> " : L"  ");
    t_add(t, base_name(top->exe));
    t_f(t, L"  (%s; process %u", kind_words(top), top->pid);
    if (top->ended) {
        DWORD code = top->code;
        if (!top->judged && top->h) GetExitCodeProcess(top->h, &code);
        t_f(t, L"; ended with %d, 0x%08X)", code, code);
    } else t_add(t, L"; still running)");
    t_add(t, L"\r\n");
    for (i = 0; i < depth; i++) t_add(t, L"    ");
    t_add(t, L"               ");
    if (top->cmd[0]) t_command(t, top->cmd);
    else t_add(t, top->exe);
    t_add(t, L"\r\n");
    for (q = g_procs; q; q = q->next) if (q->parent == top) tree_text(q, mark, depth + 1, t);
}

/* how a setup ends when nothing is wrong: done, a restart is needed, another
 * version started instead, the user cancelled; and ends that say nothing
 * (Ctrl+C, the user signs out) */
static BOOL quiet_code(DWORD c)
{
    return c == 0 || c == 3010 || c == 1641 || c == 1602 || c == 1223 || c == 0xC000013A || c == 0x40010004 || c == 0x4001000B;
}

/* Chromium's setup (Chrome, Brave, Edge, ...) ends with its InstallStatus, and
 * many of those are not errors: 73 is CREATE_SHORTCUTS_SUCCESS, which Brave's
 * setup gave on every install (2026-12-05). The values are fixed
 * (chrome/installer/util/util_constants.h: "values must not change"); these
 * are the successes and the outcomes that are no failure (already installed,
 * a newer one there, the user cancelled an uninstall). Its mini installer
 * unpacks it as ...\CR_xxxxx.tmp\setup.exe (Edge's: EDGEMITMP_xxxxx.tmp);
 * the installed copy, ...\Application\<version>\Installer\setup.exe, then
 * clears old versions (--delete-old-versions: 62, DELETE_OLD_VERSIONS_SUCCESS,
 * reported as an error on 7, 2026-12-05). */
static BOOL chromium_setup_fine(const proc *p)
{
    static const BYTE fine[] = { 1, 2, 3, 4, 5, 6, 17, 18, 19, 21, 23, 26, 27, 29, 30, 55, 61, 62, 65, 67, 69, 72, 73, 75, 78, 80, 82 };
    const WCHAR *b = base_name(p->exe);
    UINT i;
    BOOL unpacked, installed;
    if (vx_wcsicmp(b, L"setup.exe") || b - p->exe < 11) return FALSE;
    unpacked = (contains_ci(p->exe, L"\\CR_") || contains_ci(p->exe, L"\\EDGEMITMP_")) && !vx_wcsnicmp(b - 5, L".tmp\\", 5);
    installed = contains_ci(p->exe, L"\\Application\\") && !vx_wcsnicmp(b - 11, L"\\Installer\\", 11);
    if (!unpacked && !installed) return FALSE;
    for (i = 0; i < sizeof(fine); i++) if (p->code == fine[i]) return TRUE;
    return FALSE;
}

/* A message that refuses this Windows, and which Windows it asks for:
 * ../common/refusal.h (the tray icon reads other programs' boxes with it). */
static BOOL refuses_windows(const WCHAR *t, BOOL *sure) { return vx_refusal_windows(t, sure); }
static int asks_for(const WCHAR *t) { return vx_refusal_asks(t); }

/* It opened a web page: the browser is its child, with the address. A browser
 * that takes the address by DDE has none on its command line (Internet
 * Explorer on Vista: "iexplore.exe -nohome"), so a browser started by a setup
 * counts too, its address unknown. */
static BOOL has_address(const proc *q) { return contains_ci(q->cmd, L"http://") || contains_ci(q->cmd, L"https://"); }
static BOOL opens_page(const proc *q)
{
    static const WCHAR *const browsers[] = { L"iexplore.exe", L"msedge.exe", L"chrome.exe", L"firefox.exe", L"brave.exe",
                                             L"opera.exe", L"vivaldi.exe", L"palemoon.exe", L"basilisk.exe", L"supermium.exe" };
    const WCHAR *b = base_name(q->exe);
    UINT i;
    if (has_address(q)) return TRUE;
    for (i = 0; i < sizeof(browsers) / sizeof(browsers[0]); i++) if (!vx_wcsicmp(b, browsers[i])) return TRUE;
    return FALSE;
}

/* A setup can also refuse this Windows without words: Firefox's shows a box
 * with nothing but a caption and buttons (its text is missing), opens
 * mozilla.org/firefox/system-requirements and ends with code 0 (measured on
 * Vista, 7 and 8). So: it started nothing but web pages, and one of them is
 * about requirements, in any language - or, the address unknown, its box had
 * no words. Its exit code does not count then. The box's Cancel opens no page
 * and ends the setup with code 2 (Windows 7, 2026-12-05): a box without
 * words, nothing started and an error at the end is the same refusal.
 * (under g_rcs) */
static BOOL refused_without_words(const proc *p)
{
    const proc *q;
    BOOL page = FALSE, about = FALSE;
    for (q = g_procs; q; q = q->next) {
        if (q->parent != p) continue;
        if (!opens_page(q)) return FALSE;          /* it went on */
        page = TRUE;
        if (has_address(q) && contains_ci(q->cmd, L"requirements")) about = TRUE;
    }
    return about || (p->wordless && (page || (p->ended && p->code && !quiet_code(p->code))));
}

/* (under g_rcs) */
/* A program that could not start because Windows is signing its user out or
 * shutting down: Windows starts no new program on a desktop that is closing
 * (its user32 cannot start: 0xC0000142). EA's app started its helpers some
 * 20 times in the second before every shutdown, each a report (Vista,
 * 2026-12-05). Neither the program's fault nor VistaExt's. Such an end is
 * judged CLOSING_MS late, when the sign-out or the service's stop is known. */
static BOOL desktop_closing(const proc *p)
{
    /* 0xC000026B (STATUS_DLL_INIT_FAILED_LOGOFF, "the window station is
     * shutting down") says so itself: Steam's web helper and GeForce
     * Experience ended with it some 80 times while a real Windows 7 PC was
     * signing out, each written down as a failure (2026-12-11) */
    const proc *q;
    if (p->code == DLL_INIT_FAILED_LOGOFF ||
        (p->code == DLL_INIT_FAILED && (stopping() || signed_out_lately(p->session)))) return TRUE;
    /* and what stopped because of that: Steam's web helper ends itself
     * ("GPU process isn't usable. Goodbye.", 0x80000003) when its GPU helper
     * cannot be started again for that reason, in the same second */
    if (!p->code || p->code == STILL_ACTIVE) return FALSE;
    for (q = g_procs; q; q = q->next)
        if (q != p && q->ended && q->code == DLL_INIT_FAILED_LOGOFF && q->session == p->session &&
            (LONG)(p->tend - q->tend) < 5000 && (LONG)(q->tend - p->tend) < 5000) return TRUE;
    return FALSE;
}

static int why_report(const proc *p)
{
    const proc *q;
    if (desktop_closing(p)) return WHY_NONE;
    /* its own last filter dealt with the exception (some copy protections
     * work that way): it went on, and ended well much later */
    if (p->crashed && !p->code && p->tend - p->tcrash > 10000) return WHY_NONE;
    if (p->crashed || crash_code(p->code)) {
        /* Windows' own tools only appear in the tree of what started them */
        if (p->kind == 'c' && vx_in_windows(p->exe, vx_wcslen(p->exe))) return WHY_NONE;
        return crash_at_start(p->code) && !p->crashed ? WHY_NO_START : WHY_CRASH;
    }
    if (p->refused) return WHY_SETUP;
    if (quiet_code(p->code) || chromium_setup_fine(p)) return WHY_NONE;
    if (IS_SETUP(p)) return WHY_SETUP;
    if ((p->kind != 'm' && p->kind != 'p') || !p->gui || p->ended_at - p->started > 100000000ULL) return WHY_NONE;
    /* a second start of a program that is running hands over to the first
     * and ends, often with a code of its own; a helper's end is its program's
     * business */
    for (q = g_procs; q; q = q->next) if (q != p && same_program(p, q) && (!q->ended || q == p->parent)) return WHY_NONE;
    return WHY_EARLY;
}

/* (under g_rcs) a setup fails because a program it started failed: that
 * one's report, if it is fresh */
static const proc *failed_child(const proc *p)
{
    const proc *q, *r;
    for (q = g_procs; q; q = q->next) {
        if (q == p || !q->dir[0] || !q->judged || p->tend - q->tend > 60000) continue;
        for (r = q->parent; r && r != p; r = r->parent) ;
        if (r) return q;
    }
    return NULL;
}

/* a DLL or function was missing: at start, or one that is loaded on demand
 * (the Visual C++ delay-load helper's own exceptions), or LoadLibrary's error
 * passed on by a setup whose window is a DLL of its own (WiX: the EA app's) */
static BOOL lacks_something(DWORD code)
{
    return code == 0xC0000135 || code == 0xC0000139 || code == 0xC06D007E || code == 0xC06D007F ||
           code == 0x8007007E || code == 0x8007007F;
}

/* The one the user started: WiX's setups run a copy of themselves, of the same
 * name, from a temporary folder, and Inno Setup's a second half (.tmp). It is
 * that one that fails or refuses. (under g_rcs) */
static const proc *first_copy(const proc *p)
{
    while (p->parent && p->parent->kind == 'w' && vxp_same_setup(p->parent->exe, p->exe)) p = p->parent;
    return p;
}

/* p is judged already (nobody changes it any more) */
static BOOL is_go_exe(const WCHAR *path)
{
    static const char sig[] = "\xff Go buildinf:";
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    BYTE buf[2048 + 16];
    DWORD got = 0, total = 0;
    BOOL found = FALSE;
    if (f == INVALID_HANDLE_VALUE) return FALSE;
    vx_memset(buf, 0, sizeof(buf));
    while (!found && total < 2 * 1024 * 1024 && ReadFile(f, buf + 16, 2048, &got, NULL) && got) {
        DWORD i, j;
        for (i = 0; i < got; i++) {
            for (j = 0; j < sizeof(sig) - 1 && buf[i + j] == (BYTE)sig[j]; j++) ;
            if (j == sizeof(sig) - 1) { found = TRUE; break; }
        }
        vx_memcpy(buf, buf + got, 16);
        total += got;
    }
    CloseHandle(f);
    return found;
}

static void judge(proc *p)
{
    text tree = { NULL, 0, 0 }, ev = { NULL, 0, 0 };
    WCHAR sentence[400] = L"", line[400], first[MAX_PATH];
    const proc *child = NULL, *q;
    BOOL helper, probe, setup_done = IS_SETUP(p), main_one, quiet_quit = FALSE, older;
    int why, need;
    EnterCriticalSection(&g_rcs);
    if (p->kind == 'w' && refuses_windows(p->said, &p->refused) && !quiet_code(p->code)) p->refused = TRUE;
    /* (it started something other than a web page: it went on after that message) */
    for (q = g_procs; q && p->refused; q = q->next) if (q->parent == p && !opens_page(q)) p->refused = FALSE;
    if (p->kind == 'w' && (refused_without_words(p) || (p->ended && vx_code_refuses(p->code)))) p->refused = TRUE;
    /* It said it needs Windows 10 or 11 and ended within ten minutes, having
     * started nothing but web pages: told that Windows from now on
     * (tell_newer), also when VistaExt runs it already, told an older one. */
    need = (p->kind == 'm' || p->kind == 's' || p->kind == 'w') && p->said[0] && p->ended_at - p->started < 6000000000ULL ?
           asks_for(p->said) : 0;
    older = (p->kind == 'm' || p->kind == 's') && p->said[0] && p->ended_at - p->started < 6000000000ULL && vx_refusal_older(p->said);
    for (q = g_procs; q && (need || older); q = q->next) if (q->parent == p && !opens_page(q)) need = 0, older = FALSE;
    if (older) need = 0;
    /* Without a word: told the real Windows, it read the version and closed
     * at once (refusal.h, vx_closed_over_version). Told a newer one, too. */
    if (!need && p->kind == 'm' && p->ended && p->block) {
        BOOL other = FALSE;
        for (q = g_procs; q; q = q->next) if (q->parent == p && !opens_page(q)) other = TRUE;
        if (vx_closed_over_version(p->gui, p->block->version_read != 0, p->said[0] != 0, other, p->ended_at - p->started, p->code))
            need = VX_ASKS_NEWER, quiet_quit = TRUE;
    }
    why = reports_on() ? why_report(p) : WHY_NONE;
    helper = p->parent && same_program(p, p->parent);
    main_one = p->kind != 'c' && !helper;
    /* something a program tries in its first seconds, and goes on without
     * (Steam's gldriverquery.exe lacks Steam's own SDL2.dll): the report is
     * enough. What a launcher starts later is what the user wanted. */
    probe = why == WHY_NO_START && p->parent && !p->parent->ended && !IS_SETUP(p->parent) &&
            p->started - p->parent->started < 15 * 10000000ULL;
    if (why == WHY_SETUP && (child = failed_child(p))) vx_wcscpyn(p->dir, child->dir, MAX_PATH);
    if (why != WHY_NONE && !child) tree_text(root_of_tree(p), p, 1, &tree);
    vx_wcscpyn(first, first_copy(p)->exe, MAX_PATH);
    if (setup_done)
        for (q = g_procs; q; q = q->next)
            if (IS_SETUP(q) && !q->ended && root_of_tree((proc *)q) == root_of_tree(p)) setup_done = FALSE;
    LeaveCriticalSection(&g_rcs);

    if (p->kind == 'w' && !p->refused && p->ended && p->code == 2 && !p->said[0] &&
        p->ended_at - p->started < 50000000ULL) {
        BOOL imp = p->token && ImpersonateLoggedOnUser(p->token);
        if (is_go_exe(p->exe)) {
            p->refused = TRUE;
            why = WHY_SETUP;
        }
        if (imp) RevertToSelf();
    }
    if (setup_done) folders_due_now();            /* the user starts what it installed next */
    if (p->kind != 'w' && main_one && reports_on() &&
        ((older && tell_real(first, p->token)) || (need && tell_newer(first, p->token, need, IS_SETUP(p))))) {
        if (older)
            wsprintfW(sentence, L"%.60s is made for older Windows. VistaExt tells it this PC's own version now: start it again.", base_name(first));
        else if (quiet_quit)
            wsprintfW(sentence, L"%.60s closed right after asking which Windows this is. VistaExt tells it a newer one now: start it again.",
                      base_name(first));
        else if (need == VX_ASKS_NEWER)
            wsprintfW(sentence, L"%.60s said this Windows is too old. VistaExt tells it a newer one now: start it again.", base_name(first));
        else
            wsprintfW(sentence, L"%.60s asked for Windows %d. VistaExt tells it Windows %d now.", base_name(first), need, need);
        tell_user(L"", p->session, first, sentence);
        EnterCriticalSection(&g_rcs);
        report_drop(p);
        LeaveCriticalSection(&g_rcs);
        note(p, L"ended    ");
        t_free(&tree);
        return;
    }
    /* gone since: it was the last thing of a program being uninstalled */
    if (why == WHY_EARLY && GetFileAttributesW(p->exe) == INVALID_FILE_ATTRIBUTES &&
        (GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND)) why = WHY_NONE;
    if (why == WHY_NONE) {
        t_free(&tree);
        EnterCriticalSection(&g_rcs);
        report_drop(p);
        LeaveCriticalSection(&g_rcs);
        if (main_one && reports_on()) note(p, L"ended    ");
        return;
    }
    if (child) {                                  /* the same failure, seen from above */
        wsprintfW(line, L"\r\nThen %.100s, which had started it, ended too, with code %d (0x%08X).\r\n", base_name(p->exe), p->code, p->code);
        report_append(p->dir, line);
        note(p, L"FAILED   ");
        return;
    }
    /* (its dump is there already, or there were too many of these) */
    if (p->dir[0] || (!p->over && allowed(p->exe, p->code) && report_folder(p))) {
        events_of(p, &ev);
        if (p->kind == 'w' && (p->refused || lacks_something(p->code))) p->again = set_up_after_all(first, p->token, p->refused);
        if (p->again && p->refused && need) tell_newer(first, p->token, need, TRUE);     /* the Windows it named */
        report_write(p, why, tree.p, ev.p, sentence, 400);
        if (p->again) wsprintfW(sentence, p->refused ? L"%.60s refused this Windows. VistaExt tells it a newer one now."
                                                     : L"%.60s needs VistaExt after all. It is set up now.", base_name(first));
        logf(L"%s: ended with code %d (0x%08X); report: %s", p->exe, p->code, p->code, p->dir);
        /* said to the user, unless they know (the crash window; a setup they
         * probably cancelled) or it is only a helper of a running program */
        if (!p->window && !helper && !probe && why != WHY_EARLY &&
            !(why == WHY_SETUP && !p->refused && !p->said[0] && (p->code == 1 || p->code == 2 || p->code == 5)))
            tell_user(p->dir, p->session, p->again ? first : L"", sentence);
        report_tidy();
    }
    note(p, L"FAILED   ");
    t_free(&tree);
    t_free(&ev);
}

/* what is no longer needed for anybody's tree */
static void prune(void)
{
    proc **pp, *p, *q, *gone = NULL;
    DWORD now = GetTickCount();
    EnterCriticalSection(&g_rcs);
    for (pp = &g_procs; (p = *pp); ) {
        proc *top = root_of_tree(p);
        /* a running setup's earlier helpers are worth knowing; a browser's
         * ended tabs are not */
        BOOL keep = !p->judged || p->users || now - p->tend < KEEP_MS || (!top->judged && IS_SETUP(top) && g_nprocs < MAX_PROCS / 2);
        if (keep) { pp = &p->next; continue; }
        *pp = p->next;
        g_nprocs--;
        for (q = g_procs; q; q = q->next) if (q->parent == p) q->parent = p->parent;
        p->next = gone;
        gone = p;
    }
    LeaveCriticalSection(&g_rcs);
    while ((p = gone)) { gone = p->next; free_proc(p); }
}

static DWORD WINAPI reports_thread(LPVOID unused)
{
    HANDLE hs[2];
    DWORD wait = INFINITE;
    hs[0] = g_stop; hs[1] = g_rev;
    while (WaitForMultipleObjects(2, hs, FALSE, wait) != WAIT_OBJECT_0) {
        proc *p, *due;
        do {                                      /* one at a time: the list changes meanwhile */
            BOOL fresh = FALSE;
            DWORD now = GetTickCount();
            wait = INFINITE;
            due = NULL;
            EnterCriticalSection(&g_rcs);
            for (p = g_procs; p && !due; p = p->next) {
                if (!p->noted && p->kind != 'c' && !(p->parent && same_program(p, p->parent))) { due = p; fresh = TRUE; }
                else if (p->ended && !p->judged) {
                    DWORD code = 0, settle = GetExitCodeProcess(p->h, &code) && code == DLL_INIT_FAILED ? CLOSING_MS : SETTLE_MS;
                    DWORD gone = (LONG)(now - p->tend) < 0 ? 0 : now - p->tend;      /* (it may have ended since <now> was read) */
                    DWORD left = gone >= settle ? (p->users ? 500 : 0) : settle - gone;
                    if (!left) due = p;
                    else if (left < wait) wait = left;
                } else if (p->judged && wait > KEEP_MS) wait = KEEP_MS;      /* (prune looks again) */
            }
            if (due) {
                due->users++;
                due->noted = TRUE;
                if (!fresh) {
                    FILETIME c, e, k, u;
                    due->judged = TRUE;
                    if (!GetExitCodeProcess(due->h, &due->code)) due->code = 0;
                    due->ended_at = GetProcessTimes(due->h, &c, &e, &k, &u) && (e.dwHighDateTime || e.dwLowDateTime)
                                        ? ((ULONGLONG)e.dwHighDateTime << 32) | e.dwLowDateTime : now_ft();
                    if (due->ended_at < due->started) due->ended_at = due->started;
                }
            }
            LeaveCriticalSection(&g_rcs);
            if (due) {
                if (!fresh) judge(due);
                else if (reports_on()) {
                    WCHAR when[24];
                    text t = { NULL, 0, 0 };
                    time_text(due->started, when, L"%04u-%02u-%02u %02u:%02u:%02u");
                    t_f(&t, L"%s  started    ", when);
                    t_add(&t, due->exe);
                    t_f(&t, L"  (%s)\r\n", kind_words(due));
                    if (t.p) vx_diag_append(L"programs.log", t.p);
                    t_free(&t);
                }
                EnterCriticalSection(&g_rcs);
                due->users--;
                LeaveCriticalSection(&g_rcs);
            }
        } while (due && WaitForSingleObject(g_stop, 0) != WAIT_OBJECT_0);
        prune();
    }
    return 0;
}

/* once: what older versions wrote still has names, and passwords, in it */
void reports_clean(void)
{
    WCHAR d[MAX_PATH];
    WCHAR readme[MAX_PATH + 20];
    DWORD one = 1;
    HKEY k;
    int failed = 0, n = 0;
    if (vx_setting(L"ReportsClean", 0)) return;
    if (g_logpath[0]) vx_private_file(g_logpath);                        /* (before it is opened) */
    if (vx_diag_dir(d)) {
        n = vx_private_folder(d, &failed);
        wsprintfW(readme, L"%s\\README.txt", d);                          /* (made again, with today's words) */
        DeleteFileW(readme);
    }
    logf(L"private data removed from %d earlier report(s) and log(s), %d could not be changed", n, failed);
    if (!failed && !RegCreateKeyExW(HKEY_LOCAL_MACHINE, VX_REG_ROOT, 0, NULL, 0, KEY_SET_VALUE | VX_REG_VIEW, NULL, &k, NULL)) {
        RegSetValueExW(k, L"ReportsClean", 0, REG_DWORD, (const BYTE *)&one, sizeof(one));
        RegCloseKey(k);
    }
}

static HANDLE g_rthread;

void reports_start(void)
{
    InitializeCriticalSection(&g_rcs);
    g_rev = CreateEventW(NULL, FALSE, FALSE, NULL);
    if ((g_rthread = CreateThread(NULL, 0, reports_thread, NULL, 0, NULL)))
        SetThreadPriority(g_rthread, THREAD_PRIORITY_BELOW_NORMAL);
}

void reports_stop(void)
{
    BOOL joined = TRUE;
    if (g_rev) SetEvent(g_rev);
    if (g_rthread) {
        joined = WaitForSingleObject(g_rthread, 5000) == WAIT_OBJECT_0;
        CloseHandle(g_rthread);
        g_rthread = NULL;
    }
    if (joined && g_rev) { CloseHandle(g_rev); g_rev = NULL; }
}

/* ---- the requests ----------------------------------------------------------------------- */
/* the file and session of who asks; FALSE: cannot be told */
static BOOL client_of(HANDLE pipe, DWORD *pid, WCHAR *exe)
{
    ULONG id = 0;
    HANDLE h;
    DWORD n = MAX_PATH;
    BOOL ok;
    exe[0] = 0;
    if (!GetNamedPipeClientProcessId(pipe, &id) || !(h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, id))) return FALSE;
    ok = QueryFullProcessImageNameW(h, 0, exe, &n);
    if (ok) vx_real_path(exe, exe);
    CloseHandle(h);
    *pid = id;
    return ok;
}

/* asked by one of VistaExt's own programs, in the session of <about> */
static BOOL own_tool(const WCHAR *exe, const WCHAR *name, DWORD client, DWORD session)
{
    WCHAR d[MAX_PATH];
    DWORD s;
    if (vx_wcsicmp(base_name(exe), name) || !ProcessIdToSessionId(client, &s) || s != session) return FALSE;
    tool_dir(d);
    if (under(exe, d)) return TRUE;
    return vx_in_windows(exe, vx_wcslen(exe));            /* vxwatch: System32, SysWOW64 */
}

static void crash_request(DWORD client, const WCHAR *arg)
{
    DWORD tid = (DWORD)number(&arg), code;
    ULONG_PTR ep = number(&arg);
    proc *p;
    EnterCriticalSection(&g_rcs);
    if ((p = find(client)) && (p->crashed || p->ended)) p = NULL;         /* once */
    if (p) { p->crashed = TRUE; p->users++; }
    LeaveCriticalSection(&g_rcs);
    if (!p) return;
    code = p->block ? (DWORD)p->block->code : 0;
    if (allowed(p->exe, code)) {
        if (report_folder(p)) report_dump(p, tid, ep);
    } else p->over = TRUE;
    EnterCriticalSection(&g_rcs);
    p->users--;
    p->tcrash = GetTickCount();
    LeaveCriticalSection(&g_rcs);
    SetEvent(g_rev);
}

/* msifix: Windows Installer ended with an error; it wrote a log */
static void package_failed(DWORD client, const WCHAR *arg)
{
    DWORD code = (DWORD)number(&arg);
    WCHAR sentence[400], log[MAX_PATH];
    text ev = { NULL, 0, 0 };
    proc *p;
    SIZE_T n = 0;
    while (arg[n] && arg[n] != '|') n++;
    if (!arg[n] || n >= MAX_PATH || !(p = open_proc(client, 0))) return;
    vx_wcscpyn(log, arg, n + 1);
    p->kind = 'i';
    p->code = code;
    p->ended = 1;
    p->ended_at = now_ft();
    vx_wcscpyn(p->exe, arg + n + 1, MAX_PATH);
    vx_wcscpyn(p->cmd, arg + n + 1, 900);
    vx_wcscpyn(p->log, log, MAX_PATH);
    if (allowed(p->exe, code) && report_folder(p)) {
        events_of(p, &ev);
        report_write(p, WHY_SETUP, NULL, ev.p, sentence, 400);
        note(p, L"FAILED   ");                      /* (msifix tells the user) */
        t_free(&ev);
        report_tidy();
    }
    free_proc(p);
}

/* the tray icon saw Windows refuse a program (messages.c) */
static void refused_by_windows(const WCHAR *path, DWORD session)
{
    WCHAR sentence[200];
    HANDLE user = NULL;
    if (!WTSQueryUserToken(session, &user)) return;
    if (set_up_failed(path, user)) {
        wsprintfW(sentence, L"%.60s needs a newer Windows. VistaExt has set it up now.", base_name(path));
        tell_user(L"", session, path, sentence);
    }
    CloseHandle(user);
}

/* A program said this Windows is too old (its words: refusal.h). From now on
 * it is told the Windows it asked for, or the version VistaExt reports
 * (tell_newer). Not Windows' own programs. TRUE: set up. */
BOOL said_too_old(const WCHAR *exe, const WCHAR *text, HANDLE user)
{
    int need = vx_refusal_asks(text);
    BOOL older = vx_refusal_older(text);
    if ((!need && !older) || !vxp_is_program(exe) || vx_in_windows(exe, vx_wcslen(exe))) return FALSE;
    if (older) return tell_real(exe, user);
    return tell_newer(exe, user, need, FALSE);
}

/* The tray icon saw a box of a program VistaExt does not follow, whose words
 * refuse this Windows (SAYSOLD). It counts once the program has closed: a
 * program that only warns and goes on is left as it is. Waited for on a
 * thread of its own, at most two minutes from the box. */
typedef struct { HANDLE h; DWORD session; WCHAR exe[MAX_PATH], text[1024]; } too_old;

static DWORD WINAPI too_old_wait(void *arg)
{
    too_old *t = arg;
    WCHAR sentence[200];
    HANDLE user = NULL;
    if (WaitForSingleObject(t->h, 2 * 60 * 1000) == WAIT_OBJECT_0 && WTSQueryUserToken(t->session, &user)) {
        if (said_too_old(t->exe, t->text, user)) {
            wsprintfW(sentence, L"%.60s said this Windows is too old. VistaExt tells it a newer one now: start it again.", base_name(t->exe));
            tell_user(L"", t->session, t->exe, sentence);
        }
        CloseHandle(user);
    }
    CloseHandle(t->h);
    HeapFree(GetProcessHeap(), 0, t);
    return 0;
}

static BOOL saysold(const WCHAR *arg, DWORD tray_session)
{
    DWORD pid = (DWORD)number(&arg), session = 0, n = MAX_PATH;
    too_old *t;
    HANDLE th;
    if (*arg == ' ') arg++;
    if (!pid || !vx_refusal_asks(arg) || !ProcessIdToSessionId(pid, &session) || session != tray_session) return FALSE;
    if (!(t = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*t)))) return FALSE;
    t->session = session;
    vx_wcscpyn(t->text, arg, 1024);
    if (!(t->h = OpenProcess(SYNCHRONIZE | 0x1000 /* PROCESS_QUERY_LIMITED_INFORMATION */, FALSE, pid)) ||
        !QueryFullProcessImageNameW(t->h, 0, t->exe, &n) || vx_in_windows(t->exe, vx_wcslen(t->exe)) ||
        !(th = CreateThread(NULL, 0, too_old_wait, t, 0, NULL))) {
        if (t->h) CloseHandle(t->h);
        HeapFree(GetProcessHeap(), 0, t);
        return FALSE;
    }
    CloseHandle(th);
    logf(L"%s: its box says this Windows is too old; VistaExt looks again when it has closed", t->exe);
    return TRUE;
}

BOOL reports_request(HANDLE pipe, const WCHAR *req, const WCHAR *arg, WCHAR *rep, SIZE_T cch)
{
    static const WCHAR *const names[] = { L"RUNS", L"CHILD", L"BLOCK", L"CRASH", L"WINDOW", L"TRACKED", L"DIALOG", L"REFUSED", L"MSIFAIL",
                                          L"SAYSOLD" };
    enum { RUNS, CHILD, BLOCK, CRASH, WINDOW, TRACKED, DIALOG, REFUSED, MSIFAIL, SAYSOLD };
    WCHAR exe[MAX_PATH];
    DWORD client, pid;
    proc *p;
    int i;
    for (i = 0; i < (int)(sizeof(names) / sizeof(names[0])) && vx_wcsicmp(req, names[i]); i++) ;
    if (i == sizeof(names) / sizeof(names[0])) return FALSE;
    vx_wcscpyn(rep, L"0\n", cch);
    if (!reports_on() || !client_of(pipe, &client, exe)) return TRUE;
    switch (i) {
    case RUNS:
        if (arg[0] && arg[1] == ' ' && (arg[0] == 'w' || arg[0] == 's' || arg[0] == 'm' || arg[0] == 'p') && client_runs_with_vistaext(pipe))
            follow(client, arg[0], arg + 2, 0);
        break;
    case CHILD:
        EnterCriticalSection(&g_rcs);
        p = find(client);
        LeaveCriticalSection(&g_rcs);
        pid = (DWORD)number(&arg);
        if (p && pid) follow(pid, 'c', arg, client);
        break;
    case BLOCK:
        EnterCriticalSection(&g_rcs);
        if ((p = find(client))) take_block(p, (HANDLE)number(&arg));
        LeaveCriticalSection(&g_rcs);
        break;
    case CRASH:
        crash_request(client, arg);
        break;
    case WINDOW: case TRACKED: case DIALOG:
        pid = (DWORD)number(&arg);
        EnterCriticalSection(&g_rcs);
        for (p = g_procs; p && p->pid != pid; p = p->next) ;              /* (the window asks after its end, too) */
        if (p && own_tool(exe, i == WINDOW ? L"vxwatch.exe" : L"vxtray.exe", client, p->session)) {
            if (i == WINDOW) { p->window = TRUE; wsprintfW(rep, L"report=%s\n", p->dir); }
            else {
                vx_wcscpyn(rep, L"1\n", cch);
                if (i == DIALOG && !p->judged) {
                    /* "<caption>\n<texts><buttons>", the buttons as " [OK]" */
                    const WCHAR *t = arg;
                    while (*t && *t != '\n') t++;
                    if (*t) t++;
                    if (!*t || (t[0] == ' ' && t[1] == '[')) p->wordless = TRUE;
                    vx_wcscatn(p->said, arg, 2000);
                    vx_wcscatn(p->said, L"\n\n", 2000);
                }
            }
        }
        LeaveCriticalSection(&g_rcs);
        break;
    case REFUSED:
        if (ProcessIdToSessionId(client, &pid) && own_tool(exe, L"vxtray.exe", client, pid)) refused_by_windows(arg, pid);
        break;
    case MSIFAIL:
        if (ProcessIdToSessionId(client, &pid) && own_tool(exe, L"msifix.exe", client, pid)) package_failed(client, arg);
        break;
    case SAYSOLD:
        if (ProcessIdToSessionId(client, &pid) && own_tool(exe, L"vxtray.exe", client, pid) && saysold(arg, pid))
            vx_wcscpyn(rep, L"1\n", cch);
        break;
    }
    return TRUE;
}
