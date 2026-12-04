/* vxauto - VistaExt's background service ("VistaExt service"): makes newly
 * installed or updated programs compatible without any user step, and is
 * where the on/off switch and the global Windows version are changed.
 *
 *   vxauto /install      create and start the service (setup does this)
 *   vxauto /uninstall    stop and remove it
 *   vxauto /remove       remove VistaExt from Windows (uninstall.cmd runs it)
 *   vxauto /scan         make every installed program compatible now
 *   vxauto /enable       switch VistaExt on       } also work without the
 *   vxauto /disable      switch VistaExt off      } service, e.g. in Safe
 *   vxauto /status       show the state           } Mode (as administrator)
 *   vxauto /setver <v>   the Windows version programs are told: WIN7, WIN8,
 *                        WIN81, WIN10, WIN11, REAL, or VER:10.0.26100[.sp]
 *   vxauto /setups 0|1   setup programs that run as they are are told the
 *                        chosen version too (1, the default) or not
 *   vxauto /reports 0|1  automatic error reports (1, the default) or none
 *   vxauto /prepare <exe>  what a starting program asks (tests)
 *   vxauto /pipe <request> a request to the running service, as the tray
 *                        icon sends it (STATUS, ENABLE, DISABLE, SETVER <v>,
 *                        SETUPS 0|1, REPORTS 0|1, OPENWITH <program>); those
 *                        of the error reports are listed in reports.c
 *   vxauto /service      (run by the service manager)
 *
 * Programs: it watches Program Files, Program Files (x86) and every user's
 * AppData\Local and AppData\Roaming. When .exe/.dll files in a program's
 * folder change, it waits until the installer or updater has been quiet for
 * 20 s (after 3 s it already sets up the new programs that certainly need it:
 * an installer's last page offers to start one), then gives the folder the recommended settings (unless the user saved
 * some) and patches what needs it - exactly what the VistaExt window's Apply
 * does. When a program is removed, what VistaExt kept for it is removed too.
 *
 * Setup programs: a single .exe that appears in a user's Downloads or
 * Desktop, in their Temp folder, or in Internet Explorer's download cache is
 * looked at 2 s after it was written. If it cannot run on this Windows
 * without VistaExt (it needs functions this Windows lacks, or its header asks
 * for a newer Windows), it is registered for the in-memory mode, so that a
 * double-click starts it like on the Windows it was made for. Programs that
 * run as they are are left alone. A program VistaExt runs asks the service
 * (named pipe \\.\pipe\VistaExt, "PREPARE") before it starts another one, so
 * a setup's own helper programs, unpacked a moment before, get the same.
 *
 * Switch: "off" takes VistaExt out of Windows without a restart: Image File
 * Execution Options of registered programs are removed, patched files are
 * put back, the Explorer entries and the .msi handler go, and VistaExt's DLLs
 * move from System32/SysWOW64 into a subfolder (VistaExt.off) where no
 * program finds them. Programs already running keep what they loaded until
 * they are closed. "on" reverses each step. Each step can be repeated, and
 * the service finishes an interrupted switch when it starts.
 *
 * Safety: Windows' own folders and VistaExt's are skipped; a name Windows
 * has a program of is never registered; game folders and anti-cheat systems
 * are left alone; a file that is patched more than 3 times in an hour (a
 * self-repairing program putting its original back) is left alone;
 * HKLM\SOFTWARE\VistaExt\Auto = 0 turns the automatic part off. Every change
 * is logged to %ProgramData%\VistaExt\VistaExt.log. */
#include "vxauto_int.h"
#include "../common/console.h"
#include <shlobj.h>
#include <knownfolders.h>
#include <wtsapi32.h>
#include <userenv.h>
#include <sddl.h>
#include <stdarg.h>
#include <wincrypt.h>
#include "../common/setupkind.h"
#include <wintrust.h>
#include <tlhelp32.h>
#include <mscat.h>
#ifndef WTS_SESSION_LOGON
#define WTS_SESSION_LOGON 5           /* winuser.h; missing from the Wine headers we build with */
#endif

#define SVC_NAME L"VistaExtAuto"
#define PIPE_NAME L"\\\\.\\pipe\\VistaExt"
#define QUIET_MS 20000
#define EARLY_MS 3000         /* an early look at the new programs (early_look) */
#define EARLY_TRIES 5
#define LOOSE_MS 2000         /* a single file: written completely 2 s ago */
#define GONE_MS 30000         /* removed, and not back after 30 s (an update replacing it) */
/* lists grow as needed; these limits only stop a runaway (each is logged) */
#define MAXPEND 4096
#define MAXFILES 4096
#define WATCH_GROUP 63        /* folders per watcher thread (WaitForMultipleObjects: 64 handles) */
#ifndef THREAD_MODE_BACKGROUND_BEGIN
#define THREAD_MODE_BACKGROUND_BEGIN 0x00010000   /* Vista+ */
#endif

static SERVICE_STATUS_HANDLE g_ssh;
static SERVICE_STATUS g_ss;
HANDLE g_stop;
static CRITICAL_SECTION g_cs, g_logcs;
WCHAR g_logpath[MAX_PATH];

/* looks: early looks so far, the last one at the change of "looked"; saved:
 * hash of the settings it saved, 0 for none */
typedef struct { WCHAR dir[MAX_PATH]; DWORD last; int tries, looks; DWORD looked, saved; } pending;
static pending *g_pend;
static int g_npend, g_cpend;

/* a watched folder. local: in a user's profile (work there as that user);
 * loose: single setup files, not program folders. Each is allocated once and
 * never moves (watchers and queued files keep pointers to it). */
typedef struct {
    WCHAR path[MAX_PATH], profile[MAX_PATH];
    BOOL local, loose;
    volatile LONG dead;       /* no longer watched (removed, or its disk is gone) */
    HANDLE dir, ev;           /* the watcher's: folder handle, completion event */
    OVERLAPPED ov;
    DWORD *buf;
} root;
#define MAXROOTS 4096
static root *g_roots[MAXROOTS];   /* never reallocated: other threads read it while sign-ins add to it */
static volatile LONG g_nroots;
static int g_nwatched;

/* single files: new ones to look at, removed ones to forget */
typedef struct { WCHAR path[MAX_PATH]; DWORD last; BOOL gone; int tries; const root *r; } pfile;
static pfile *g_files;
static int g_nfiles, g_cfiles;

static HANDLE g_work;         /* something was queued (auto-reset) */
static HANDLE g_logon;        /* a user signed in: watch their folders (auto-reset) */

/* make room for one more item in a growable list (under g_cs); FALSE at the limit */
static BOOL grow(void **list, int n, int *cap, SIZE_T item, int limit, const WCHAR *what)
{
    void *nl;
    int nc;
    if (n < *cap) return TRUE;
    if (n >= limit) {
        static LONG said;
        if (!InterlockedExchange(&said, 1))
            logf(L"more than %d %s waiting at once; the rest are looked at when the service starts next", limit, what);
        return FALSE;
    }
    nc = *cap ? *cap * 2 : 32;
    nl = *list ? HeapReAlloc(GetProcessHeap(), 0, *list, nc * item) : HeapAlloc(GetProcessHeap(), 0, nc * item);
    if (!nl) return FALSE;
    *list = nl;
    *cap = nc;
    return TRUE;
}

/* ---- log ------------------------------------------------------------------ */
/* Users can create files in ProgramData: a file that is a link (its content
 * is another file's) is not VistaExt's log and is never written to. */
static HANDLE open_log(DWORD access, DWORD how)
{
    BY_HANDLE_FILE_INFORMATION fi;
    HANDLE h = CreateFileW(g_logpath, access, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, how, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (h == INVALID_HANDLE_VALUE) return h;
    if (GetFileInformationByHandle(h, &fi) && fi.nNumberOfLinks == 1 && !(fi.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
        return h;
    CloseHandle(h);
    return INVALID_HANDLE_VALUE;
}

/* The log stays open (opened as the service, appending), so a line costs
 * one write, not an open, a write and a close with an impersonation round
 * trip; it is opened again when it is started afresh (above 4 MB) or a write
 * fails (removed, disk trouble). */
static HANDLE g_logh = INVALID_HANDLE_VALUE;

void logw(const WCHAR *line)
{
    char buf[4400];                                   /* a line of 1400 characters in UTF-8 fits */
    SYSTEMTIME t;
    int n;
    DWORD put, hi = 0;
    int tries;
    EnterCriticalSection(&g_logcs);
    GetLocalTime(&t);
    n = wsprintfA(buf, "%04u-%02u-%02u %02u:%02u:%02u ", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    n += WideCharToMultiByte(CP_UTF8, 0, line, -1, buf + n, (int)sizeof(buf) - n - 3, NULL, NULL) - 1;
    if (n > 0) { buf[n++] = '\r'; buf[n++] = '\n'; }
    for (tries = 0; tries < 2 && n > 0; tries++) {
        if (g_logh == INVALID_HANDLE_VALUE) {
            HANDLE imp = vxp_unimpersonate();          /* the log is written as the service */
            g_logh = open_log(FILE_APPEND_DATA | FILE_READ_ATTRIBUTES, OPEN_ALWAYS);
            if (g_logh != INVALID_HANDLE_VALUE && GetFileSize(g_logh, &hi) > 4 * 1024 * 1024) {     /* keep it small */
                CloseHandle(g_logh);
                g_logh = open_log(GENERIC_WRITE | FILE_READ_ATTRIBUTES, OPEN_EXISTING);
                if (g_logh != INVALID_HANDLE_VALUE) {
                    SetEndOfFile(g_logh);              /* (at its start: empties it) */
                    CloseHandle(g_logh);
                    g_logh = open_log(FILE_APPEND_DATA | FILE_READ_ATTRIBUTES, OPEN_ALWAYS);
                }
            }
            vxp_reimpersonate(imp);
            if (g_logh == INVALID_HANDLE_VALUE) break;
        }
        if (WriteFile(g_logh, buf, (DWORD)n, &put, NULL) && put == (DWORD)n) {
            if (GetFileSize(g_logh, &hi) > 4 * 1024 * 1024 || hi) { CloseHandle(g_logh); g_logh = INVALID_HANDLE_VALUE; }
            break;
        }
        CloseHandle(g_logh);                          /* failed: opened afresh once */
        g_logh = INVALID_HANDLE_VALUE;
    }
    LeaveCriticalSection(&g_logcs);
}

/* the end of a piece of work: the log is closed, so that it can be copied
 * (Save diagnostics) while the service waits for the next */
static void log_close(void)
{
    EnterCriticalSection(&g_logcs);
    if (g_logh != INVALID_HANDLE_VALUE) { CloseHandle(g_logh); g_logh = INVALID_HANDLE_VALUE; }
    LeaveCriticalSection(&g_logcs);
}

static void log_cb(void *ctx, const WCHAR *line) { logw(line); }

void logf(const WCHAR *fmt, ...)
{
    WCHAR b[1100];
    va_list ap;
    va_start(ap, fmt);
    wvsprintfW(b, fmt, ap);
    va_end(ap);
    logw(b);
}

/* one line in the diagnostics folder's decisions.log (and VistaExt.log) */
void decided(const WCHAR *fmt, ...)
{
    WCHAR m[1400], e[1500];
    SYSTEMTIME st;
    va_list ap;
    va_start(ap, fmt);
    wvsprintfW(m, fmt, ap);
    va_end(ap);
    logw(m);
    GetLocalTime(&st);
    wsprintfW(e, L"%04u-%02u-%02u %02u:%02u:%02u  %s\r\n", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute,
              st.wSecond, m);
    {   /* as the service, also while working for a user */
        HANDLE imp = vxp_unimpersonate();
        vx_diag_append(L"decisions.log", e);
        vxp_reimpersonate(imp);
    }
}

static BOOL auto_on(void) { return vx_setting(L"Auto", 1) && vxp_enabled(); }

static void new_file(const WCHAR *path, const root *r);
static BOOL still_written(const WCHAR *path);
static void reg_failed(LONG e, const WCHAR *key, const WCHAR *name);
#define VX_REG_LATER VX_REG_ROOT L"\\RestoreLater"   /* patched, running when switched off */
static int list_count(const WCHAR *key);
static void review_if_due(void);
static int restore_later(void);
static void lock(void) { vxp_work_begin(INFINITE); }
static void unlock(void) { vxp_work_end(); }

/* the service is asked to stop: long work ends at the next program */
static BOOL stopping(void) { return g_stop && WaitForSingleObject(g_stop, 0) == WAIT_OBJECT_0; }

/* Changes one program (process_file), unless VistaExt was switched off since
 * the work began: its DLLs are moved away then. The lock is held for this one
 * program only, so that a program about to start does not wait for a scan. */
static int change_program(const WCHAR *path, DWORD flags, vxp_stats *st)
{
    int r = 0;
    lock();
    if (vxp_enabled()) r = vxp_process_file(path, flags, log_cb, NULL, st);
    unlock();
    return r;
}

/* ---- which folder is "the program" ---------------------------------------- */
static BOOL skip_name(const WCHAR *n, BOOL local)
{
    static const WCHAR *pf[] = { L"Windows Defender", L"Windows Mail", L"Windows Media Player", L"Windows NT",
        L"Windows Photo Viewer", L"Windows Portable Devices", L"Windows Sidebar", L"Windows Journal",
        L"Windows Calendar", L"Windows Collaboration", L"Windows Photo Gallery", L"Internet Explorer",
        L"Common Files", L"MSBuild", L"Reference Assemblies", L"Uninstall Information", L"Microsoft.NET",
        L"Movie Maker", L"DVD Maker", L"Microsoft Games", L"VistaExt", L"Windows Mail", L"Windows Security" };
    static const WCHAR *lo[] = { L"Temp", L"Microsoft", L"VirtualStore", L"Packages", L"CrashDumps",
        L"Downloaded Installations", L"VistaExt", L"SquirrelTemp" };
    const WCHAR **l = local ? lo : pf;
    int i, c = local ? (int)(sizeof(lo) / sizeof(lo[0])) : (int)(sizeof(pf) / sizeof(pf[0]));
    for (i = 0; i < c; i++) if (!vx_wcsicmp(n, l[i])) return TRUE;
    return FALSE;
}

/* the program folder for a changed file: <root>\<name>, or under
 * AppData\Local\Programs: <root>\Programs\<name>. FALSE if skipped. */
static BOOL app_folder(const root *r, const WCHAR *rel, WCHAR *out)
{
    WCHAR first[MAX_PATH];
    SIZE_T i = 0, n;
    while (rel[i] && rel[i] != '\\') { first[i] = rel[i]; i++; }
    first[i] = 0;
    if (!rel[i] || skip_name(first, r->local)) return FALSE;          /* a file in the root itself */
    vx_wcscpyn(out, r->path, MAX_PATH);
    vx_wcscatn(out, L"\\", MAX_PATH);
    if (r->local && !vx_wcsicmp(first, L"Programs")) {
        const WCHAR *s = rel + i + 1;
        n = 0;
        while (s[n] && s[n] != '\\') n++;
        if (!s[n]) return FALSE;
        vx_wcscatn(out, L"Programs\\", MAX_PATH);
        vx_wcscpyn(first, s, n + 1 < MAX_PATH ? n + 1 : MAX_PATH);
    }
    vx_wcscatn(out, first, MAX_PATH);
    return TRUE;
}

static BOOL is_pe_name(const WCHAR *p, SIZE_T n)
{
    return n > 4 && (!vx_wcsnicmp(p + n - 4, L".exe", 4) || !vx_wcsnicmp(p + n - 4, L".dll", 4));
}

static void queue_at(const WCHAR *dir, DWORD when, int tries)
{
    int i;
    EnterCriticalSection(&g_cs);
    for (i = 0; i < g_npend; i++)
        if (!vx_wcsicmp(g_pend[i].dir, dir)) { g_pend[i].last = when; break; }
    if (i == g_npend && grow((void **)&g_pend, g_npend, &g_cpend, sizeof(pending), MAXPEND, L"program folders")) {
        vx_wcscpyn(g_pend[g_npend].dir, dir, MAX_PATH);
        g_pend[g_npend].last = when;
        g_pend[g_npend].tries = tries;
        g_pend[g_npend].looks = 0;
        g_pend[g_npend].looked = when - 1;
        g_pend[g_npend].saved = 0;
        g_npend++;
    }
    LeaveCriticalSection(&g_cs);
    if (g_work) SetEvent(g_work);
}

static void queue(const WCHAR *dir) { queue_at(dir, GetTickCount(), 0); }

/* ---- loop protection: count patches per file ------------------------------ */
#define MAXHIST 512
static struct { WCHAR path[MAX_PATH]; DWORD first; int n; } g_hist[MAXHIST];
static int g_nhist;

static BOOL too_often(const WCHAR *path)
{
    int i;
    for (i = 0; i < g_nhist; i++)
        if (!vx_wcsicmp(g_hist[i].path, path)) return g_hist[i].n >= 3 && GetTickCount() - g_hist[i].first <= 3600 * 1000;
    return FALSE;
}

/* the program was really changed */
static void count_change(const WCHAR *path)
{
    int i;
    DWORD now = GetTickCount();
    for (i = 0; i < g_nhist; i++) {
        if (vx_wcsicmp(g_hist[i].path, path)) continue;
        if (now - g_hist[i].first > 3600 * 1000) { g_hist[i].first = now; g_hist[i].n = 0; }
        g_hist[i].n++;
        return;
    }
    i = g_nhist < MAXHIST ? g_nhist++ : (int)(now % MAXHIST);
    vx_wcscpyn(g_hist[i].path, path, MAX_PATH);
    g_hist[i].first = now;
    g_hist[i].n = 1;
}

typedef struct { DWORD flags; int failed; } walkctx;

/* "OFF" saved for this file or folder (or a folder above it) */
static BOOL is_off(const WCHAR *path, BOOL dir)
{
    WCHAR p[MAX_PATH + 4], layer[600];
    vx_layer l;
    vx_wcscpyn(p, path, MAX_PATH);
    if (dir) vx_wcscatn(p, L"\\x", MAX_PATH + 4);
    if (!vx_lookup_layer(p, layer, 600)) return FALSE;
    vx_parse_layer(layer, &l);
    return l.off;
}

/* Games are never changed automatically: a game launcher's folder holds its
 * games too (Steam\steamapps), and a changed game file can look like
 * cheating to an anti-cheat system (and get the account banned). The user
 * can still choose to do it in the VistaExt window. */
static BOOL exists_in(const WCHAR *dir, const WCHAR *name)
{
    WCHAR p[MAX_PATH];
    vx_wcscpyn(p, dir, MAX_PATH);
    vx_wcscatn(p, L"\\", MAX_PATH);
    vx_wcscatn(p, name, MAX_PATH);
    return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES;
}

static BOOL is_game_dir(const WCHAR *dir, const WCHAR *name)
{
    static const WCHAR *names[] = { L"steamapps", L"SteamLibrary", L"EasyAntiCheat", L"BattlEye", L"EasyAntiCheat_EOS" };
    static const WCHAR *marks[] = { L"EasyAntiCheat", L"BattlEye", L"EasyAntiCheat_x64.dll", L"EasyAntiCheat_x86.dll",
        L"BEClient_x64.dll", L"BEClient.dll", L"EasyAntiCheat_EOS_Setup.exe", L"start_protected_game.exe",
        L".egstore" /* a game installed by Epic Games */ };
    int i;
    for (i = 0; i < (int)(sizeof(names) / sizeof(names[0])); i++) if (name && !vx_wcsicmp(name, names[i])) return TRUE;
    for (i = 0; i < (int)(sizeof(marks) / sizeof(marks[0])); i++) if (exists_in(dir, marks[i])) return TRUE;
    return FALSE;
}

static int process_files(const WCHAR *dir, walkctx *w, int depth)
{
    WCHAR pat[MAX_PATH], full[MAX_PATH];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    int n = 0;
    if (depth > 12) return 0;
    if (is_game_dir(dir, NULL)) {
        WCHAR m[MAX_PATH + 100];
        wsprintfW(m, L"%s: a game (or a folder with an anti-cheat); not changed automatically", dir);
        logw(m);
        return 0;
    }
    vx_wcscpyn(pat, dir, MAX_PATH);
    vx_wcscatn(pat, L"\\*", MAX_PATH);
    if ((h = FindFirstFileW(pat, &fd)) == INVALID_HANDLE_VALUE) return 0;
    do {
        SIZE_T l = vx_wcslen(fd.cFileName);
        if (fd.cFileName[0] == '.' && (!fd.cFileName[1] || (fd.cFileName[1] == '.' && !fd.cFileName[2]))) continue;
        vx_wcscpyn(full, dir, MAX_PATH);
        vx_wcscatn(full, L"\\", MAX_PATH);
        vx_wcscatn(full, fd.cFileName, MAX_PATH);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && !is_game_dir(full, fd.cFileName))
                n += process_files(full, w, depth + 1);
            else if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
                WCHAR m[MAX_PATH + 100];
                wsprintfW(m, L"%s: games or anti-cheat; not changed automatically", full);
                logw(m);
            }
        } else if (is_pe_name(fd.cFileName, l)) {
            vxp_stats st = { 0 };
            DWORD f = w->flags;
            int r;
            if (!vx_wcsnicmp(fd.cFileName + l - 4, L".dll", 4)) f &= ~VXP_FORCE;
            if (is_off(full, FALSE)) continue;
            r = vxp_process_file(full, f | VXP_DRYRUN | VXP_QUIET, NULL, NULL, &st);
            if (r != 1) continue;
            if (too_often(full)) {
                WCHAR m[MAX_PATH + 100];
                wsprintfW(m, L"%s: keeps being put back by the program itself; left alone", full);
                logw(m);
                continue;
            }
            vx_memset(&st, 0, sizeof(st));
            r = change_program(full, f | VXP_QUIET, &st);
            if (r < 0) w->failed++;
            else n++;
            if (r > 0) count_change(full);
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return n;
}

/* ---- users' own folders ----------------------------------------------------
 * A user can write in their AppData\Local, so the service (SYSTEM) must not
 * work there with its own rights: a planted link could make it write a file
 * the user may not change. Files there are read and written as that user,
 * who must be logged on (that is when they install programs anyway). */
static const root *root_of(const WCHAR *dir)
{
    int i;
    for (i = 0; i < g_nroots; i++) {
        SIZE_T n = vx_wcslen(g_roots[i]->path);
        if (!vx_wcsnicmp(dir, g_roots[i]->path, n) && dir[n] == '\\') return g_roots[i];
    }
    return NULL;
}

/* the command line (not the service) cannot ask for a signed-in user's token
 * (that needs SYSTEM's privilege): a folder of the user running it is done
 * with that user's own token; another user's is left to the service */
static HANDLE own_token_for(const root *r)
{
    HANDLE t;
    WCHAR prof[MAX_PATH];
    DWORD cch = MAX_PATH;
    SIZE_T plen = vx_wcslen(r->profile);
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY | TOKEN_IMPERSONATE | TOKEN_DUPLICATE, &t)) return NULL;
    if (GetUserProfileDirectoryW(t, prof, &cch) && vx_wcslen(prof) == plen && !vx_wcsnicmp(prof, r->profile, plen)) return t;
    CloseHandle(t);
    return NULL;
}

static HANDLE user_token(const root *r)        /* NULL: that user is not logged on */
{
    WTS_SESSION_INFOW *s = NULL;
    DWORD n = 0, i;
    HANDLE tok = NULL;
    SIZE_T plen = vx_wcslen(r->profile);
    if (!plen) return NULL;
    if (!g_ssh) return own_token_for(r);
    if (!WTSEnumerateSessionsW(WTS_CURRENT_SERVER_HANDLE, 0, 1, &s, &n)) return NULL;
    for (i = 0; i < n && !tok; i++) {
        HANDLE t;
        WCHAR prof[MAX_PATH];
        DWORD cch = MAX_PATH;
        if (!WTSQueryUserToken(s[i].SessionId, &t)) continue;
        if (GetUserProfileDirectoryW(t, prof, &cch) && vx_wcslen(prof) == plen && !vx_wcsnicmp(prof, r->profile, plen))
            tok = t;
        else
            CloseHandle(t);
    }
    WTSFreeMemory(s);
    return tok;
}

static BOOL is_link(const WCHAR *p)
{
    DWORD a = GetFileAttributesW(p);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_REPARSE_POINT);
}

static BOOL make_compatible_as(const WCHAR *dir, HANDLE user, BOOL early, DWORD *saved);

/* make one program folder compatible; FALSE: try again later (file in use,
 * or the owner of the folder is not logged on). early, saved: see
 * make_compatible_as */
static BOOL make_compatible(const WCHAR *dir, BOOL early, DWORD *saved)
{
    const root *r = root_of(dir);
    HANDLE tok = NULL;
    BOOL ok;
    WCHAR m[MAX_PATH + 100];
    if (early && (is_link(dir) || (r && r->local && !g_ssh))) return TRUE;
    if (is_link(dir)) {                         /* a junction: points somewhere else */
        wsprintfW(m, L"%s: is a link to another folder; left alone", dir);
        logw(m);
        return TRUE;
    }
    if (r && r->local) {
        if (!(tok = user_token(r))) {
            if (early) return TRUE;
            wsprintfW(m, g_ssh ? L"%s: its user is not logged on; tried again later"
                               : L"%s: another user's folder; VistaExt's service looks at it", dir);
            logw(m);
            return FALSE;
        }
    }
    ok = make_compatible_as(dir, tok, early, saved);
    if (tok) CloseHandle(tok);
    return ok;
}

/* The programs (.exe) under a folder that cannot start on this Windows by
 * themselves (vxp_runs_natively). Game and anti-cheat folders and links are
 * left out, as in process_files. */
static BOOL version_told(void);
typedef struct { WCHAR (*p)[MAX_PATH]; int n, cap, native; BOOL busy, early; WCHAR uninst[MAX_PATH]; } exelist;

/* An uninstaller made with NSIS, on Vista. The ones electron-builder makes
 * refuse Vista ("Windows 7 and above is required": its check64BitAndSetRegView
 * runs in the uninstaller too), so a program VistaExt runs could neither be
 * removed nor update itself: its new setup starts the old uninstaller first.
 * That sentence is packed and cannot be looked for. Names: "Uninstall X.exe",
 * "old-uninstaller.exe", and the copy NSIS starts from the temporary folder
 * (Un_A.exe; Au_.exe before NSIS 3). */
static BOOL nsis_uninstaller(const WCHAR *path)
{
    static const char *const mark[] = { "Nullsoft" };
    const WCHAR *b = base_name(path);
    return VX_KUSER_NT_MINOR < 1 && (contains_ci(b, L"uninst") || !vx_wcsnicmp(b, L"Un_", 3) || !vx_wcsnicmp(b, L"Au_", 3)) &&
           manifest_has(path, mark, 1);
}

/* Will this reason (vxp_runs_natively) still hold when the installer has put
 * all its files there? Yes, if the header asks for a newer Windows or if the
 * function is missing in a DLL that always comes from Windows' own folder (a
 * "known DLL": Microsoft Learn, "Dynamic-link library search order"); any
 * other DLL can still arrive with the program. */
static BOOL final_reason(const WCHAR *why)
{
    static const WCHAR *const known[] = { L"kernel32.dll!", L"user32.dll!", L"gdi32.dll!", L"advapi32.dll!", L"shell32.dll!",
                                          L"ole32.dll!", L"oleaut32.dll!", L"ws2_32.dll!", L"ntdll.dll!", L"its header asks for" };
    unsigned i;
    for (; *why; why++)
        if (why[0] == ':' && why[1] == ' ')
            for (i = 0; i < sizeof(known) / sizeof(known[0]); i++)
                if (!vx_wcsnicmp(why + 2, known[i], vx_wcslen(known[i]))) return TRUE;
    return FALSE;
}

static void collect_exes(const WCHAR *dir, exelist *l, int depth)
{
    BOOL native;
    WCHAR pat[MAX_PATH], full[MAX_PATH], why[400];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    if (depth > 6 || is_game_dir(dir, NULL)) return;
    vx_wcscpyn(pat, dir, MAX_PATH);
    vx_wcscatn(pat, L"\\*", MAX_PATH);
    if ((h = FindFirstFileW(pat, &fd)) == INVALID_HANDLE_VALUE) return;
    do {
        SIZE_T n = vx_wcslen(fd.cFileName);
        if (fd.cFileName[0] == '.' && (!fd.cFileName[1] || (fd.cFileName[1] == '.' && !fd.cFileName[2]))) continue;
        vx_wcscpyn(full, dir, MAX_PATH);
        vx_wcscatn(full, L"\\", MAX_PATH);
        vx_wcscatn(full, fd.cFileName, MAX_PATH);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && !is_game_dir(full, fd.cFileName))
                collect_exes(full, l, depth + 1);
            continue;
        }
        if (n < 5 || vx_wcsicmp(fd.cFileName + n - 4, L".exe") || is_off(full, FALSE)) continue;
        if (still_written(full)) { l->busy = TRUE; continue; }
        /* (set up already; but an update puts a new file in its place, whose
         * header asks for the newer Windows again) */
        native = vxp_runs_natively(full, why, 400);
        if (l->early && vxp_memory_registered(full) && (native || !contains_ci(why, L"its header asks for"))) continue;
        if (native) {
            l->native++;
            if (!l->early && !l->uninst[0] && !vxp_memory_registered(full) && nsis_uninstaller(full)) vx_wcscpyn(l->uninst, full, MAX_PATH);
            continue;
        }
        if (l->early && !final_reason(why)) continue;
        if (!grow((void **)&l->p, l->n, &l->cap, sizeof(*l->p), 4096, L"programs")) continue;
        vx_wcscpyn(l->p[l->n++], full, MAX_PATH);
        if (!vxp_memory_registered(full)) decided(L"%s: cannot start on this Windows by itself (%s)", full, why);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

/* A program deeper in the folder can need settings the whole does not: Steam
 * is none, but its bin\cef\...\steamwebhelper.exe is Chromium. They are
 * saved for the folder that program is in. Returns the patch flags. */
static DWORD own_folder_settings(const WCHAR *exe)
{
    WCHAR layer[600], key[MAX_PATH + 2];
    HANDLE imp;
    if (vx_lookup_layer(exe, layer, 600)) return vxp_flags_for_layer(layer);
    if (!vxp_recommend(exe, layer, 600) || !layer[0]) return 0;
    file_dir(exe, key);
    vx_wcscatn(key, L"\\", MAX_PATH + 2);
    imp = vxp_unimpersonate();
    if (vx_set_layer(key, layer) == 0) decided(L"%s: settings %s", key, layer);
    vxp_reimpersonate(imp);
    return vxp_flags_for_layer(layer);
}

static DWORD text_hash(const WCHAR *t)
{
    DWORD h = 2166136261u;                                   /* FNV-1a */
    for (; *t; t++) h = (h ^ *t) * 16777619u;
    return h ? h : 1;
}

/* file work as "user" (if not NULL); settings are saved as the service.
 * early: the installer may not be finished; only programs that certainly need
 * VistaExt whatever else arrives (final_reason), and nothing is logged about
 * the others. *saved: the settings an early look has saved (text_hash), which
 * the full look finds out again, with all the files there.
 * Only programs that cannot start on this Windows by themselves are set up:
 * a program that can is never changed automatically, whatever else is in
 * its folder (DLLs it loads on demand, optional parts made for newer
 * Windows) - a working program must not change because VistaExt is on. */
static BOOL make_compatible_as(const WCHAR *dir, HANDLE user, BOOL early, DWORD *saved)
{
    WCHAR layer[600], key[MAX_PATH + 2], probe[MAX_PATH + 4], m[MAX_PATH + 700];
    vx_layer l;
    walkctx w = { 0, 0 };
    exelist ex = { NULL, 0, 0, 0, FALSE, early, L"" };
    int n = 0, i;
    BOOL ok = TRUE, own;
    if (GetFileAttributesW(dir) == INVALID_FILE_ATTRIBUTES) return TRUE;
    if (is_off(dir, TRUE)) return TRUE;            /* the user undid VistaExt here */
    if (user && !ImpersonateLoggedOnUser(user)) return FALSE;
    collect_exes(dir, &ex, 0);
    if (!ex.n) {
        ok = !ex.busy;                               /* still being written: again in a minute */
        if (ex.native && ok && !early) decided(L"%s: its programs run on this Windows by themselves; left as they are", dir);
        goto done;
    }
    vx_wcscpyn(key, dir, MAX_PATH);
    vx_wcscatn(key, L"\\", MAX_PATH + 2);
    vx_wcscpyn(probe, key, MAX_PATH + 4);
    vx_wcscatn(probe, L"x", MAX_PATH + 4);
    layer[0] = 0;
    /* nothing saved by the user: the recommended settings */
    own = vx_lookup_layer(probe, layer, 600);
    if (own && *saved && text_hash(layer) == *saved) {
        WCHAR all[600] = L"";
        if (vxp_recommend(dir, all, 600) && all[0] && vx_wcsicmp(all, layer)) { vx_wcscpyn(layer, all, 600); own = FALSE; }
    } else if (!own) vxp_recommend(dir, layer, 600);
    vx_parse_layer(layer, &l);
    w.flags |= vxp_flags_for_layer(layer) | vxp_mode_for(dir);
    if (early && !(w.flags & VXP_MEMORY)) goto done;         /* files are changed only once they are all there */
    if (!own && layer[0]) {
        HANDLE imp = vxp_unimpersonate();
        if (vx_set_layer(key, layer) == 0) {
            decided(L"%s: settings %s", dir, layer);
            if (early) *saved = text_hash(layer);
        }
        vxp_reimpersonate(imp);
    }
    if (w.flags & VXP_MEMORY) {
        /* in memory: each program that needs it is registered (its DLLs are
         * switched while it loads); programs next to it that run by
         * themselves are not */
        for (i = 0; i < ex.n; i++) {
            vxp_stats st = { 0 };
            BOOL was = vxp_memory_registered(ex.p[i]);
            DWORD flags = w.flags;
            int r;
            if (stopping()) { w.failed++; break; }          /* the rest at the next start */
            if (!layer[0] && !early) flags |= own_folder_settings(ex.p[i]);
            r = change_program(ex.p[i], flags | VXP_REGALL | VXP_QUIET, &st);
            if (r < 0) w.failed++;
            else if (r > 0) {
                n++;
                if (!was) decided(L"%s: set up for VistaExt (in memory)", ex.p[i]);
            }
        }
        if (ex.uninst[0] && !w.failed && version_told()) {
            vxp_stats st = { 0 };
            if (change_program(ex.uninst, VXP_MEMORY | VXP_QUIET | VXP_FORCE | VXP_REGALL | VXP_SETUP, &st) < 0) w.failed++;
            else decided(L"%s: removes a program VistaExt runs; it is told the chosen Windows version", ex.uninst);
        }
    } else n = process_files(dir, &w, 0);          /* file mode: every file that needs a change */
    if (n) { wsprintfW(m, L"%s: %d file(s) made compatible", dir, n); logw(m); }
    ok = w.failed == 0 && !ex.busy;
done:
    if (ex.p) HeapFree(GetProcessHeap(), 0, ex.p);
    if (user) RevertToSelf();
    vxp_cache_flush();                  /* the next folder reads its DLLs as they are then */
    return ok;
}

/* "<pre><name>\x.exe" (a probe path for app_folder), bounded: FALSE if a
 * folder name is too long for it (NTFS allows 255 characters) */
static BOOL probe_rel(WCHAR *rel, const WCHAR *pre, const WCHAR *name)
{
    if (vx_wcslen(pre) + vx_wcslen(name) + 7 >= MAX_PATH) return FALSE;
    vx_wcscpyn(rel, pre, MAX_PATH);
    vx_wcscatn(rel, name, MAX_PATH);
    vx_wcscatn(rel, L"\\x.exe", MAX_PATH);
    return TRUE;
}

/* ---- folders that changed a lot at once ------------------------------------- */
static BOOL recent(const FILETIME *a, const FILETIME *b, ULONGLONG now)
{
    ULONGLONG x = ((ULONGLONG)a->dwHighDateTime << 32) | a->dwLowDateTime;
    ULONGLONG y = ((ULONGLONG)b->dwHighDateTime << 32) | b->dwLowDateTime;
    ULONGLONG hour = 3600ULL * 10000000ULL;
    return x + hour > now || y + hour > now;
}

/* Too many changes at once (a big install): Windows says only "overflow",
 * not what changed. Every program folder of this root that was created or
 * changed in the last hour is checked instead. */
static void queue_recent(const root *r)
{
    WCHAR pat[MAX_PATH], rel[MAX_PATH], app[MAX_PATH];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    FILETIME nowft;
    ULONGLONG now;
    int n = 0;
    GetSystemTimeAsFileTime(&nowft);
    now = ((ULONGLONG)nowft.dwHighDateTime << 32) | nowft.dwLowDateTime;
    vx_wcscpyn(pat, r->path, MAX_PATH);
    vx_wcscatn(pat, L"\\*", MAX_PATH);
    if ((h = FindFirstFileW(pat, &fd)) == INVALID_HANDLE_VALUE) return;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == '.' ||
            (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) continue;
        if (r->local && !vx_wcsicmp(fd.cFileName, L"Programs")) {
            WIN32_FIND_DATAW f2;
            HANDLE h2;
            WCHAR pat2[MAX_PATH];
            vx_wcscpyn(pat2, r->path, MAX_PATH);
            vx_wcscatn(pat2, L"\\Programs\\*", MAX_PATH);
            if ((h2 = FindFirstFileW(pat2, &f2)) != INVALID_HANDLE_VALUE) {
                do {
                    if (!(f2.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || f2.cFileName[0] == '.' ||
                        !recent(&f2.ftCreationTime, &f2.ftLastWriteTime, now)) continue;
                    if (probe_rel(rel, L"Programs\\", f2.cFileName) && app_folder(r, rel, app)) { queue(app); n++; }
                } while (FindNextFileW(h2, &f2));
                FindClose(h2);
            }
            continue;
        }
        if (!recent(&fd.ftCreationTime, &fd.ftLastWriteTime, now)) continue;
        if (probe_rel(rel, L"", fd.cFileName) && app_folder(r, rel, app)) { queue(app); n++; }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    logf(L"many changes at once in %s; %d recently changed folder(s) will be checked", r->path, n);
}

/* a single file to look at (new) or to forget (removed); the latest event
 * for a path wins */
static void queue_file(const WCHAR *path, const root *r, BOOL gone)
{
    int i;
    EnterCriticalSection(&g_cs);
    for (i = 0; i < g_nfiles; i++)
        if (!vx_wcsicmp(g_files[i].path, path)) break;
    if (i == g_nfiles) {
        if (!grow((void **)&g_files, g_nfiles, &g_cfiles, sizeof(pfile), MAXFILES, L"new or removed files")) {
            LeaveCriticalSection(&g_cs);
            return;
        }
        vx_wcscpyn(g_files[i].path, path, MAX_PATH);
        g_nfiles++;
    }
    g_files[i].last = GetTickCount();
    g_files[i].gone = gone;
    g_files[i].tries = 0;
    g_files[i].r = r;
    LeaveCriticalSection(&g_cs);
    SetEvent(g_work);
}

/* one whose turn it was, but not yet (unless something new is known about it) */
static void file_again(const pfile *f)
{
    int i;
    EnterCriticalSection(&g_cs);
    for (i = 0; i < g_nfiles && vx_wcsicmp(g_files[i].path, f->path); i++) ;
    if (i == g_nfiles && grow((void **)&g_files, g_nfiles, &g_cfiles, sizeof(pfile), MAXFILES, L"new or removed files"))
        g_files[g_nfiles++] = *f;
    LeaveCriticalSection(&g_cs);
}

/* places in a user's AppData\Local where setups run from: Temp (a setup's
 * own unpacked helpers, a downloader's real installer) and Internet
 * Explorer's download cache ("Run" starts the file from there) */
static BOOL loose_place(const root *r, const WCHAR *rel)
{
    static const WCHAR *pl[] = { L"Temp\\", L"Microsoft\\Windows\\Temporary Internet Files\\" };
    unsigned i;
    if (!r->local) return FALSE;
    for (i = 0; i < sizeof(pl) / sizeof(pl[0]); i++) if (!vx_wcsnicmp(rel, pl[i], vx_wcslen(pl[i]))) return TRUE;
    return FALSE;
}

/* ---- watching ----------------------------------------------------------------
 * One thread watches up to 63 folders (overlapped reads, one event each).
 * 64 KB per folder: a bigger burst only means "overflow", which is handled
 * (queue_recent). Only names and last-write times are watched: a size change
 * comes with a write anyway, and browsers' cache files would otherwise wake
 * the service with every write. */
#define WATCH_BUF (64 * 1024)
#define WATCH_WHAT (FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE)

/* A folder moved into place as a whole (some setups unpack next to the target
 * and rename): Windows reports the folder only, not its files. Near the top
 * only (Vendor\Program), and not empty: programs make folders all the time. */
static BOOL moved_in(const WCHAR *full, const WCHAR *rel)
{
    WCHAR pat[MAX_PATH];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    BOOL any = FALSE;
    int depth = 0;
    for (; *rel; rel++) if (*rel == '\\') depth++;
    if (depth > 2) return FALSE;
    vx_wcscpyn(pat, full, MAX_PATH);
    vx_wcscatn(pat, L"\\*", MAX_PATH);
    if ((h = FindFirstFileW(pat, &fd)) == INVALID_HANDLE_VALUE) return FALSE;     /* a file, or gone */
    do any = vx_wcsicmp(fd.cFileName, L".") && vx_wcsicmp(fd.cFileName, L"..");
    while (!any && FindNextFileW(h, &fd));
    FindClose(h);
    return any;
}

static BOOL watch_start(root *r)
{
    vx_memset(&r->ov, 0, sizeof(r->ov));
    r->ov.hEvent = r->ev;
    return ReadDirectoryChangesW(r->dir, r->buf, WATCH_BUF, TRUE, WATCH_WHAT, NULL, &r->ov, NULL);
}

static void watch_handle(root *r, DWORD got)
{
    FILE_NOTIFY_INFORMATION *fi = (FILE_NOTIFY_INFORMATION *)r->buf;
    if (!got) { if (!r->loose) queue_recent(r); return; }                 /* overflow */
    for (;;) {
        WCHAR rel[MAX_PATH], app[MAX_PATH];
        SIZE_T n = fi->FileNameLength / sizeof(WCHAR);
        BOOL removed = fi->Action == FILE_ACTION_REMOVED || fi->Action == FILE_ACTION_RENAMED_OLD_NAME;
        BOOL appeared = fi->Action == FILE_ACTION_ADDED || fi->Action == FILE_ACTION_RENAMED_NEW_NAME;
        WCHAR full[MAX_PATH];
        if (n >= MAX_PATH) n = MAX_PATH - 1;
        vx_memcpy(rel, fi->FileName, n * sizeof(WCHAR));
        rel[n] = 0;
        vx_wcscpyn(full, r->path, MAX_PATH);
        vx_wcscatn(full, L"\\", MAX_PATH);
        vx_wcscatn(full, rel, MAX_PATH);
        if (appeared && !r->loose && !loose_place(r, rel) && !is_pe_name(rel, n) && n + 3 < MAX_PATH) {
            WCHAR inside[MAX_PATH];
            vx_wcscpyn(inside, rel, MAX_PATH);
            vx_wcscatn(inside, L"\\x", MAX_PATH);          /* (app_folder wants a file in it) */
            if (app_folder(r, inside, app) && moved_in(full, rel)) queue(app);
        }
        if (is_pe_name(rel, n)) {
            if (removed) queue_file(full, r, TRUE);               /* uninstalled? */
            else if (r->loose || loose_place(r, rel)) {
                if (!vx_wcsnicmp(rel + n - 4, L".exe", 4)) queue_file(full, r, FALSE);
            } else if (app_folder(r, rel, app))
                queue(app);
        }
        if (!fi->NextEntryOffset) break;
        fi = (FILE_NOTIFY_INFORMATION *)((BYTE *)fi + fi->NextEntryOffset);
    }
}

typedef struct { int from, to; } watch_group;

/* no longer watched: its handles go, and it is watched again when it is found
 * again (add_root; the entry itself stays, other threads point to it) */
static void watch_end(root *r)
{
    if (r->dir != INVALID_HANDLE_VALUE) CloseHandle(r->dir);
    if (r->ev) CloseHandle(r->ev);
    if (r->buf) HeapFree(GetProcessHeap(), 0, r->buf);
    r->dir = INVALID_HANDLE_VALUE;
    r->ev = NULL;
    r->buf = NULL;
    InterlockedExchange(&r->dead, 1);
}

static DWORD WINAPI watcher(LPVOID p)
{
    watch_group *g = p;
    HANDLE hs[WATCH_GROUP + 1];
    root *rs[WATCH_GROUP];
    int i, n = 0;
    hs[0] = g_stop;
    for (i = g->from; i < g->to; i++) {
        root *r = g_roots[i];
        r->dir = CreateFileW(r->path, FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                             OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, NULL);
        r->ev = CreateEventW(NULL, TRUE, FALSE, NULL);
        r->buf = HeapAlloc(GetProcessHeap(), 0, WATCH_BUF);
        if (r->dir == INVALID_HANDLE_VALUE || !r->ev || !r->buf || !watch_start(r)) {
            logf(L"%s: cannot be watched (error %u)", r->path, GetLastError());
            watch_end(r);
            continue;
        }
        rs[n] = r;
        hs[++n] = r->ev;
    }
    HeapFree(GetProcessHeap(), 0, g);
    while (n) {
        DWORD w = WaitForMultipleObjects(n + 1, hs, FALSE, INFINITE), got;
        DWORD k;
        root *r;
        if (w == WAIT_OBJECT_0) break;                                  /* stop */
        if (w > WAIT_OBJECT_0 + (DWORD)n) {                             /* a wait error: say so */
            logf(L"folder watching stopped for %d folder(s) (wait error %u); they are looked at again at the next start",
                 n, GetLastError());
            break;
        }
        k = w - WAIT_OBJECT_0 - 1;
        r = rs[k];
        if (GetOverlappedResult(r->dir, &r->ov, &got, FALSE)) watch_handle(r, got);
        ResetEvent(r->ev);
        if (!watch_start(r)) {                        /* the folder is gone: stop watching it */
            logf(L"%s: no longer watched (error %u)", r->path, GetLastError());
            watch_end(r);
            for (i = (int)k; i < n - 1; i++) { rs[i] = rs[i + 1]; hs[i + 1] = hs[i + 2]; }
            n--;
        }
    }
    for (i = 0; i < n; i++) CancelIo(rs[i]->dir);
    return 0;
}

/* watch the folders added since the last call (a thread per 63) */
static void watch_new(HANDLE *th, int *nth, int maxth)
{
    while (g_nwatched < g_nroots && *nth < maxth) {
        watch_group *g = HeapAlloc(GetProcessHeap(), 0, sizeof(*g));
        if (!g) return;
        g->from = g_nwatched;
        g->to = g_nroots - g_nwatched > WATCH_GROUP ? g_nwatched + WATCH_GROUP : g_nroots;
        g_nwatched = g->to;
        if ((th[*nth] = CreateThread(NULL, 0, watcher, g, 0, NULL))) (*nth)++;
        else HeapFree(GetProcessHeap(), 0, g);
    }
}

static void add_root(const WCHAR *p, const WCHAR *profile, BOOL loose)
{
    root *r;
    int i;
    if (!p[0] || GetFileAttributesW(p) == INVALID_FILE_ATTRIBUTES) return;
    for (i = 0; i < g_nroots; i++) if (!g_roots[i]->dead && !vx_wcsicmp(g_roots[i]->path, p)) return;  /* already watched */
    if (g_nroots >= MAXROOTS || !(r = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*r)))) return;
    vx_wcscpyn(r->path, p, MAX_PATH);
    vx_wcscpyn(r->profile, profile ? profile : L"", MAX_PATH);
    r->local = profile != NULL;
    r->loose = loose;
    r->dir = INVALID_HANDLE_VALUE;
    g_roots[g_nroots] = r;
    InterlockedIncrement(&g_nroots);          /* after the entry is complete (a full barrier) */
}

/* a profile's folders: programs installed per user (AppData\Local and
 * \Roaming) and where setups land (Downloads, Desktop). "token": the user is
 * signed in, so their real folders are known (they may be moved elsewhere);
 * otherwise the standard places in the profile. */
static void add_profile(const WCHAR *prof, HANDLE token)
{
    static const struct { const GUID *id; const WCHAR *sub; BOOL loose; } f[] = {
        { &FOLDERID_LocalAppData, L"\\AppData\\Local", FALSE },
        { &FOLDERID_RoamingAppData, L"\\AppData\\Roaming", FALSE },
        { &FOLDERID_Downloads, L"\\Downloads", TRUE },
        { &FOLDERID_Desktop, L"\\Desktop", TRUE },
    };
    unsigned i;
    for (i = 0; i < sizeof(f) / sizeof(f[0]); i++) {
        WCHAR p[MAX_PATH], *kp = NULL;
        p[0] = 0;
        if (token && SUCCEEDED(SHGetKnownFolderPath(f[i].id, 0, token, &kp)) && kp) vx_wcscpyn(p, kp, MAX_PATH);
        if (kp) CoTaskMemFree(kp);
        if (!p[0]) { vx_wcscpyn(p, prof, MAX_PATH); vx_wcscatn(p, f[i].sub, MAX_PATH); }
        add_root(p, prof, f[i].loose);
        if (!i && auto_on() && vxp_default_mode() == VXP_MEMORY && GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES)
            vxp_expect_squirrel(p);
    }
}

/* Program Files, and every user profile Windows knows (its ProfileList, so a
 * profile folder elsewhere than C:\Users is found too). System accounts
 * (S-1-5-18/19/20) have no programs of their own. */
static void find_roots(void)
{
    WCHAR p[MAX_PATH], sid[200];
    HKEY pl;
    DWORD i;
    if (GetEnvironmentVariableW(L"ProgramFiles", p, MAX_PATH)) add_root(p, NULL, FALSE);
    if (GetEnvironmentVariableW(L"ProgramFiles(x86)", p, MAX_PATH)) add_root(p, NULL, FALSE);
    if (GetEnvironmentVariableW(L"ProgramW6432", p, MAX_PATH)) add_root(p, NULL, FALSE);
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\ProfileList", 0,
                      KEY_READ | VX_REG_VIEW, &pl)) return;
    for (i = 0; ; i++) {
        DWORD n = 200, cb, type;
        WCHAR raw[MAX_PATH], prof[MAX_PATH];
        HKEY k;
        if (RegEnumKeyExW(pl, i, sid, &n, NULL, NULL, NULL, NULL)) break;
        if (vx_wcsnicmp(sid, L"S-1-5-21-", 9)) continue;                  /* only real users */
        if (RegOpenKeyExW(pl, sid, 0, KEY_QUERY_VALUE, &k)) continue;
        cb = sizeof(raw) - sizeof(WCHAR);
        if (!RegQueryValueExW(k, L"ProfileImagePath", NULL, &type, (BYTE *)raw, &cb) &&
            (type == REG_EXPAND_SZ || type == REG_SZ)) {
            raw[cb / sizeof(WCHAR)] = 0;
            if (ExpandEnvironmentStringsW(raw, prof, MAX_PATH) && GetFileAttributesW(prof) != INVALID_FILE_ATTRIBUTES)
                add_profile(prof, NULL);
        }
        RegCloseKey(k);
    }
    RegCloseKey(pl);
}

/* every signed-in user: their real folders (moved Downloads, a new profile) */
static void find_session_roots(void)
{
    WTS_SESSION_INFOW *ss = NULL;
    DWORD n = 0, i;
    if (!WTSEnumerateSessionsW(WTS_CURRENT_SERVER_HANDLE, 0, 1, &ss, &n)) return;
    for (i = 0; i < n; i++) {
        HANDLE t;
        WCHAR prof[MAX_PATH];
        DWORD cch = MAX_PATH;
        if (!WTSQueryUserToken(ss[i].SessionId, &t)) continue;
        if (GetUserProfileDirectoryW(t, prof, &cch)) add_profile(prof, t);
        CloseHandle(t);
    }
    WTSFreeMemory(ss);
}

/* every program folder in every root (first start, and /scan) */
static void scan_all(void)
{
    DWORD none = 0;
    int i;
    logw(L"scanning installed programs");
    for (i = 0; i < g_nroots; i++) {
        WCHAR pat[MAX_PATH], rel[MAX_PATH], app[MAX_PATH];
        WIN32_FIND_DATAW fd;
        HANDLE h;
        if (g_roots[i]->loose) {                 /* setups downloaded before VistaExt was installed */
            vx_wcscpyn(pat, g_roots[i]->path, MAX_PATH);
            vx_wcscatn(pat, L"\\*.exe", MAX_PATH);
            if ((h = FindFirstFileW(pat, &fd)) == INVALID_HANDLE_VALUE) continue;
            do {
                if (fd.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) continue;
                vx_wcscpyn(rel, g_roots[i]->path, MAX_PATH);
                vx_wcscatn(rel, L"\\", MAX_PATH);
                vx_wcscatn(rel, fd.cFileName, MAX_PATH);
                new_file(rel, g_roots[i]);
            } while (FindNextFileW(h, &fd) && (!g_stop || WaitForSingleObject(g_stop, 0) != WAIT_OBJECT_0));
            FindClose(h);
            continue;
        }
        vx_wcscpyn(pat, g_roots[i]->path, MAX_PATH);
        vx_wcscatn(pat, L"\\*", MAX_PATH);
        if ((h = FindFirstFileW(pat, &fd)) == INVALID_HANDLE_VALUE) continue;
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == '.' ||
                (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) continue;
            if (g_roots[i]->local && !vx_wcsicmp(fd.cFileName, L"Programs")) {
                WIN32_FIND_DATAW f2;
                HANDLE h2;
                WCHAR pat2[MAX_PATH];
                vx_wcscpyn(pat2, g_roots[i]->path, MAX_PATH);
                vx_wcscatn(pat2, L"\\Programs\\*", MAX_PATH);
                if ((h2 = FindFirstFileW(pat2, &f2)) != INVALID_HANDLE_VALUE) {
                    do {
                        if (!(f2.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || f2.cFileName[0] == '.') continue;
                        if (probe_rel(rel, L"Programs\\", f2.cFileName) && app_folder(g_roots[i], rel, app)) make_compatible(app, FALSE, &none);
                    } while (FindNextFileW(h2, &f2) && WaitForSingleObject(g_stop, 0) != WAIT_OBJECT_0);
                    FindClose(h2);
                }
                continue;
            }
            if (probe_rel(rel, L"", fd.cFileName) && app_folder(g_roots[i], rel, app)) make_compatible(app, FALSE, &none);
        } while (FindNextFileW(h, &fd) && (!g_stop || WaitForSingleObject(g_stop, 0) != WAIT_OBJECT_0));
        FindClose(h);
    }
    logw(L"scan finished");
}

/* is an early look at this folder still to come? (under g_cs) */
static BOOL look_waits(const pending *p)
{
    return !p->tries && p->looks < EARLY_TRIES && p->looked != p->last;
}

/* milliseconds until the next queued item is due; INFINITE if none */
static DWORD next_due(BOOL later)
{
    DWORD now = GetTickCount(), best = INFINITE;
    int i;
    EnterCriticalSection(&g_cs);
    for (i = 0; i < g_nfiles; i++) {
        LONG left = (LONG)(g_files[i].last + (g_files[i].gone ? GONE_MS : LOOSE_MS) - now);
        DWORD d = left > 0 ? (DWORD)left : 0;
        if (d < best) best = d;
    }
    for (i = 0; i < g_npend; i++) {
        LONG left = (LONG)(g_pend[i].last + (look_waits(&g_pend[i]) ? EARLY_MS : QUIET_MS) - now);   /* signed: "last" may be in the future (a retry) */
        DWORD d = left > 0 ? (DWORD)left : 0;
        if (d < best) best = d;
    }
    LeaveCriticalSection(&g_cs);
    if (later && best > 10000) best = 10000;
    return best;
}

/* Is this program still being written - downloaded, unpacked? Then it is left
 * alone: half a file tells nothing about the program, and mapping it can get
 * in its writer's way.
 * Windows reports the changes of a file when they reach the disk, so "nothing
 * has changed for a while" alone does not tell. Opened with everything
 * shared, its header says how long it will be (sections and signature); once
 * it is, it must not be open for writing any more. */
static BOOL still_written(const WCHAR *path)
{
    BYTE b[4096];
    DWORD got = 0, nt, end = 0, i, n, o;
    LARGE_INTEGER size;
    BOOL ok;
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_SHARING_VIOLATION;
    ok = GetFileSizeEx(f, &size) && ReadFile(f, b, sizeof(b), &got, NULL);
    CloseHandle(f);
    if (!ok) return FALSE;
    if (got < 0x40) return TRUE;                              /* only just begun */
    if (b[0] != 'M' || b[1] != 'Z') return b[0] == 0;         /* (reserved, but not filled yet) */
    nt = *(DWORD *)(b + 0x3C);
    if (got < sizeof(b) && nt < sizeof(b) && nt + 24 + 240 > got) return TRUE;
    if (nt < sizeof(b) - 24 - 240 && *(DWORD *)(b + nt) == IMAGE_NT_SIGNATURE) {
        n = *(WORD *)(b + nt + 6);
        o = nt + 24 + *(WORD *)(b + nt + 20);
        for (i = 0; i < n && o + 40 <= got; i++, o += 40) {
            DWORD e = *(DWORD *)(b + o + 20) + *(DWORD *)(b + o + 16);          /* raw data: where + how much */
            if (*(DWORD *)(b + o + 16) && e > end) end = e;
        }
        o = nt + 24 + (*(WORD *)(b + nt + 24) == IMAGE_NT_OPTIONAL_HDR64_MAGIC ? 112 : 96) + IMAGE_DIRECTORY_ENTRY_SECURITY * 8;
        if (*(DWORD *)(b + o) && *(DWORD *)(b + o) + *(DWORD *)(b + o + 4) > end) end = *(DWORD *)(b + o) + *(DWORD *)(b + o + 4);
        if ((ULONGLONG)size.QuadPart < end) return TRUE;
    }
    f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_SHARING_VIOLATION;
    CloseHandle(f);
    return FALSE;
}

/* single files whose time has come: new setups (2 s after they were
 * written), removed programs (30 s after, so that an update replacing a
 * file does not count as removed) */
static void do_due_files(void)
{
    BOOL forgot = FALSE;
    for (;;) {
        pfile f;
        BOOL got = FALSE;
        int i;
        EnterCriticalSection(&g_cs);
        for (i = 0; i < g_nfiles; i++)
            if ((LONG)(GetTickCount() - g_files[i].last) >= (g_files[i].gone ? GONE_MS : LOOSE_MS)) {
                f = g_files[i];
                g_files[i] = g_files[--g_nfiles];
                got = TRUE;
                break;
            }
        LeaveCriticalSection(&g_cs);
        if (!got) break;
        if (f.gone) {
            if (GetFileAttributesW(f.path) == INVALID_FILE_ATTRIBUTES) {
                lock();
                if (vxp_forget(f.path, log_cb, NULL)) forgot = TRUE;
                unlock();
            }
        } else if (f.tries < 360 && auto_on() && !is_link(f.path) && still_written(f.path)) {      /* again in 2 s, later 5 s, for half an hour */
            f.last = GetTickCount() + (f.tries++ < 30 ? 0 : 5000 - LOOSE_MS);
            file_again(&f);
        } else new_file(f.path, f.r);
    }
    if (forgot) { lock(); vxp_cleanup_missing(log_cb, NULL); unlock(); }
}

/* Program folders quiet for 3 s: an installer has probably finished, and its
 * last page offers to start the program - often through Explorer (NSIS'
 * StdUtils, as Steam's setup does), where VistaExt cannot look at it first. So
 * the new programs that certainly need VistaExt are set up now. The folder
 * stays in the queue for the full look.
 * now: a setup is about to start something through Explorer and waits ("LOOK",
 * see ask_before_explorer in vxload.c); electron-builder's "one-click" setups
 * do that as soon as the files are there (Signal's). */
static void early_look(BOOL now)
{
    for (;;) {
        WCHAR dir[MAX_PATH];
        DWORD saved = 0;
        int i;
        EnterCriticalSection(&g_cs);
        for (i = 0; i < g_npend; i++)
            if (look_waits(&g_pend[i]) && (now || (LONG)(GetTickCount() - g_pend[i].last) >= EARLY_MS)) break;
        if (i < g_npend) {
            vx_wcscpyn(dir, g_pend[i].dir, MAX_PATH);
            saved = g_pend[i].saved;
            g_pend[i].looks++;
            g_pend[i].looked = g_pend[i].last;
        } else dir[0] = 0;
        LeaveCriticalSection(&g_cs);
        if (!dir[0]) return;
        if (!auto_on()) continue;
        make_compatible(dir, TRUE, &saved);
        EnterCriticalSection(&g_cs);
        for (i = 0; i < g_npend; i++) if (!vx_wcsicmp(g_pend[i].dir, dir)) { g_pend[i].saved = saved; break; }
        LeaveCriticalSection(&g_cs);
    }
}

/* Is a program of this name in a folder still waiting for its look? Then that
 * look comes now. */
BOOL program_waits(const WCHAR *name)
{
    WCHAR p[MAX_PATH];
    BOOL r = FALSE;
    int i;
    EnterCriticalSection(&g_cs);
    for (i = 0; i < g_npend && !r; i++) {
        if (vx_wcslen(g_pend[i].dir) + vx_wcslen(name) + 2 > MAX_PATH) continue;
        vx_wcscpyn(p, g_pend[i].dir, MAX_PATH);
        vx_wcscatn(p, L"\\", MAX_PATH);
        vx_wcscatn(p, name, MAX_PATH);
        if (GetFileAttributesW(p) == INVALID_FILE_ATTRIBUTES) continue;
        g_pend[i].last = GetTickCount() - QUIET_MS;
        r = TRUE;
    }
    LeaveCriticalSection(&g_cs);
    if (r) SetEvent(g_work);
    return r;
}

/* program folders quiet for 20 s: made compatible; one with a file in use
 * (the program runs) is tried again a minute later, 10 times at most */
static void do_due_folders(void)
{
    for (;;) {
        WCHAR dir[MAX_PATH];
        DWORD saved = 0;
        int i, tries = 0;
        BOOL found = FALSE;
        EnterCriticalSection(&g_cs);
        for (i = 0; i < g_npend; i++)
            if ((LONG)(GetTickCount() - g_pend[i].last) >= QUIET_MS) {
                vx_wcscpyn(dir, g_pend[i].dir, MAX_PATH);
                tries = g_pend[i].tries;
                saved = g_pend[i].saved;
                g_pend[i] = g_pend[--g_npend];
                found = TRUE;
                break;
            }
        LeaveCriticalSection(&g_cs);
        if (!found) return;
        if (!auto_on()) continue;
        if (!make_compatible(dir, FALSE, &saved)) {
            if (tries < 10) queue_at(dir, GetTickCount() + 40000, tries + 1);
            else logf(L"%s: still in use after 10 tries; left until it changes again", dir);
        }
    }
}

static DWORD WINAPI worker(LPVOID p)
{
    HKEY k;
    DWORD v = 0, cb = sizeof(v), type;
    BOOL scanned = FALSE;
    /* below-normal CPU priority, but normal disk priority: "background mode"
     * made Vista take minutes per big program while anything else used the
     * disk, and the user usually starts the program right after installing */
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_ROOT, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) {
        scanned = !RegQueryValueExW(k, L"AutoScanned", NULL, &type, (BYTE *)&v, &cb) && v;
        RegCloseKey(k);
    }
    if (!scanned && auto_on()) {
        scan_all();
        log_close();
        if (!stopping() && auto_on() &&             /* (cut short: scanned again at the next start) */
            !RegCreateKeyExW(HKEY_LOCAL_MACHINE, VX_REG_ROOT, 0, NULL, 0, KEY_SET_VALUE | VX_REG_VIEW, NULL, &k, NULL)) {
            v = 1;
            RegSetValueExW(k, L"AutoScanned", 0, REG_DWORD, (const BYTE *)&v, sizeof(v));
            RegCloseKey(k);
        }
    }
    /* Sleep until something is due: a queued item's time, something newly
     * queued (g_work), or a change of VistaExt's settings (switched off from
     * the command line). Nothing queued, nothing to wait for: no wake-ups. */
    {
        HKEY rk = NULL;
        HANDLE regev = CreateEventW(NULL, FALSE, FALSE, NULL), hs[3];
        DWORD last_later = GetTickCount() - 10000;
        /* VistaExt's own settings only (the key's values): not every
         * registration the service writes below it, which would wake it again */
        RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_ROOT, 0, KEY_NOTIFY | VX_REG_VIEW, &rk);
        if (rk && regev) RegNotifyChangeKeyValue(rk, FALSE, REG_NOTIFY_CHANGE_LAST_SET, regev, TRUE);
        hs[0] = g_stop; hs[1] = g_work; hs[2] = regev;
        for (;;) {
            /* switched off while changed programs ran: they are put back once
             * closed. Windows has no event for "this file is no longer in
             * use", so while one waits it is tried every 10 s (only then). */
            BOOL later = !vxp_enabled() && list_count(VX_REG_LATER) > 0;
            DWORD w = WaitForMultipleObjects(regev ? 3 : 2, hs, FALSE, next_due(later));
            if (w == WAIT_OBJECT_0 || w == WAIT_FAILED) break;
            if (w == WAIT_OBJECT_0 + 2 && rk)
                RegNotifyChangeKeyValue(rk, FALSE, REG_NOTIFY_CHANGE_LAST_SET, regev, TRUE);
            do_due_files();
            if (later && GetTickCount() - last_later >= 9000) {
                last_later = GetTickCount();
                lock(); restore_later(); unlock();
            }
            do_due_folders();
            early_look(FALSE);
            log_close();
        }
        if (rk) RegCloseKey(rk);
        if (regev) CloseHandle(regev);
    }
    return 0;
}

/* a setup has ended (vxauto_int.h): the folders still being written to by
 * something else get two more quiet seconds each time */
#define AFTER_SETUP_MS 2000
void folders_due_now(void)
{
    DWORD now = GetTickCount();
    int i;
    EnterCriticalSection(&g_cs);
    for (i = 0; i < g_npend; i++)
        if (!g_pend[i].tries && (LONG)(now - g_pend[i].last) >= 0 && now - g_pend[i].last < QUIET_MS - AFTER_SETUP_MS)
            g_pend[i].last = now - (QUIET_MS - AFTER_SETUP_MS);
    LeaveCriticalSection(&g_cs);
    SetEvent(g_work);
}

/* ---- a single program: a setup in Downloads, or a program about to start --- */
void file_dir(const WCHAR *path, WCHAR *dir)
{
    SIZE_T n;
    vx_wcscpyn(dir, path, MAX_PATH);
    n = vx_wcslen(dir);
    while (n && dir[n - 1] != '\\') n--;
    if (n) dir[n - 1] = 0;
}

const WCHAR *base_name(const WCHAR *p)
{
    const WCHAR *b = p;
    for (; *p; p++) if (*p == '\\' || *p == '/') b = p + 1;
    return b;
}

BOOL under(const WCHAR *path, const WCHAR *dir)
{
    SIZE_T n = vx_wcslen(dir);
    return n && !vx_wcsnicmp(path, dir, n) && (path[n] == '\\' || dir[n - 1] == '\\');
}

/* Windows' folder, and VistaExt's own */
static BOOL system_place(const WCHAR *path)
{
    WCHAR w[MAX_PATH], me[MAX_PATH];
    if (GetWindowsDirectoryW(w, MAX_PATH) && under(path, w)) {
        /* except Windows\Temp: the Temp folder of programs that run as
         * SYSTEM, where installers for every user unpack their helpers -
         * never Windows' own programs */
        vx_wcscatn(w, L"\\Temp", MAX_PATH);
        return !under(path, w);
    }
    GetModuleFileNameW(NULL, me, MAX_PATH);
    file_dir(me, w);
    return under(path, w);
}

/* ---- setup programs ------------------------------------------------------------
 * Some setups run on this Windows as they are but refuse it ("requires
 * Windows 10"). Like Windows' own installer detection, VistaExt recognises
 * setup programs (name, version information, installer engine) and lets
 * them see the chosen Windows version too - but never Microsoft's own
 * (runtimes, updates: they choose what to install by the real Windows) and
 * never driver packages. A setup told another version that tries to install
 * a driver Windows loads while starting is stopped (advapivx), so a driver
 * made for another Windows cannot keep this one from starting.
 * Off by default ("Setups" = 1 turns it on, tray icon menu): a setup that
 * runs on this Windows is left exactly as it is, unless the user asks. */
static BOOL version_told(void)
{
    WCHAR g[64];
    vx_layer l;
    if (!vx_global_version(g, 64)) return FALSE;
    vx_parse_layer(g, &l);
    return l.ver != NULL;                     /* "this Windows' own version": nothing to tell */
}
static BOOL setups_on(void) { return vx_setting(L"Setups", 0) && version_told(); }

/* a program's own signature: the PKCS#7 block the header's security
 * directory points at (a file offset). Only the headers and that block are
 * read - Windows' own CryptQueryObject on the file reads all of it, a minute
 * for a 200 MB setup on a slow disk. NULL: not signed this way. */
static BYTE *signature_block(const WCHAR *path, DWORD *len)
{
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    BYTE hdr[1024], *blob = NULL;
    DWORD got = 0, size, nt, off = 0, cb = 0;
    if (f == INVALID_HANDLE_VALUE) return NULL;
    size = GetFileSize(f, NULL);
    if (ReadFile(f, hdr, sizeof(hdr), &got, NULL) && got >= 0x40 && hdr[0] == 'M' && hdr[1] == 'Z' &&
        (nt = *(DWORD *)(hdr + 0x3C)) <= got - 0x100 && *(DWORD *)(hdr + nt) == IMAGE_NT_SIGNATURE) {
        WORD magic = *(WORD *)(hdr + nt + 24);
        /* DataDirectory[4] (security): after the optional header's fixed part */
        DWORD dd = nt + 24 + (magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC ? 112 : 96) + 4 * 8;
        if (dd + 8 <= got) { off = *(DWORD *)(hdr + dd); cb = *(DWORD *)(hdr + dd + 4); }
    }
    /* a WIN_CERTIFICATE: length, revision, type 2 (PKCS#7 signed data), the block */
    if (off && cb > 8 && cb <= (4u << 20) && off < size && cb <= size - off && (blob = HeapAlloc(GetProcessHeap(), 0, cb))) {
        if (SetFilePointer(f, (LONG)off, NULL, FILE_BEGIN) != off || !ReadFile(f, blob, cb, &got, NULL) || got != cb ||
            *(WORD *)(blob + 6) != WIN_CERT_TYPE_PKCS_SIGNED_DATA || *(DWORD *)blob < 8 || *(DWORD *)blob > cb) {
            HeapFree(GetProcessHeap(), 0, blob);
            blob = NULL;
        } else *len = *(DWORD *)blob;
    }
    CloseHandle(f);
    return blob;
}

/* the organization in a file's own (embedded) signature: 1 Microsoft,
 * 0 someone else, -1 not signed this way. The file is not hashed. */
static int embedded_by_microsoft(const WCHAR *path)
{
    HCERTSTORE store = NULL;
    HCRYPTMSG msg = NULL;
    DWORD enc = 0, ct, ft, n = 0, len = 0;
    CERT_BLOB cb;
    BYTE *blob = signature_block(path, &len);
    int r = 0;
    if (!blob) return -1;
    cb.cbData = len - 8;
    cb.pbData = blob + 8;
    if (!CryptQueryObject(CERT_QUERY_OBJECT_BLOB, &cb, CERT_QUERY_CONTENT_FLAG_PKCS7_SIGNED, CERT_QUERY_FORMAT_FLAG_BINARY,
                          0, &enc, &ct, &ft, &store, &msg, NULL)) {
        HeapFree(GetProcessHeap(), 0, blob);
        return -1;
    }
    HeapFree(GetProcessHeap(), 0, blob);
    if (CryptMsgGetParam(msg, CMSG_SIGNER_INFO_PARAM, 0, NULL, &n) && n) {
        CMSG_SIGNER_INFO *si = HeapAlloc(GetProcessHeap(), 0, n);
        if (si && CryptMsgGetParam(msg, CMSG_SIGNER_INFO_PARAM, 0, si, &n)) {
            CERT_INFO cinfo;
            PCCERT_CONTEXT c;
            vx_memset(&cinfo, 0, sizeof(cinfo));
            cinfo.Issuer = si->Issuer;
            cinfo.SerialNumber = si->SerialNumber;
            if ((c = CertFindCertificateInStore(store, enc, 0, CERT_FIND_SUBJECT_CERT, &cinfo, NULL))) {
                WCHAR org[256] = L"";
                CertGetNameStringW(c, CERT_NAME_ATTR_TYPE, 0, (void *)szOID_ORGANIZATION_NAME, org, 256);
                r = contains_ci(org, L"Microsoft");
                CertFreeCertificateContext(c);
            }
        }
        if (si) HeapFree(GetProcessHeap(), 0, si);
    }
    if (store) CertCloseStore(store, 0);
    if (msg) CryptMsgClose(msg);
    return r;
}

/* signed by Microsoft: its own signature names Microsoft, or (no signature
 * of its own) Windows' catalogs list it. The signature is looked at first:
 * the catalog lookup hashes the whole file. */
static BOOL by_microsoft(const WCHAR *path)
{
    HCATADMIN ca;
    BOOL r = FALSE;
    int e = embedded_by_microsoft(path);
    if (e >= 0) return e == 1;
    if (CryptCATAdminAcquireContext(&ca, NULL, 0)) {
        HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
        if (f != INVALID_HANDLE_VALUE) {
            BYTE hash[64];
            DWORD hl = sizeof(hash);
            /* read once in 1 MB pieces first (one buffer, reused), so that
             * Windows' hash takes the file from the cache: on a slow disk its
             * own smaller reads take several times as long */
            BYTE *buf = HeapAlloc(GetProcessHeap(), 0, 1 << 20);
            DWORD got;
            if (buf) {
                while (ReadFile(f, buf, 1 << 20, &got, NULL) && got) ;
                HeapFree(GetProcessHeap(), 0, buf);
                SetFilePointer(f, 0, NULL, FILE_BEGIN);
            }
            if (CryptCATAdminCalcHashFromFileHandle(f, &hl, hash, 0)) {
                HCATINFO ci = CryptCATAdminEnumCatalogFromHash(ca, hash, hl, 0, NULL);
                if (ci) { r = TRUE; CryptCATAdminReleaseCatalogContext(ca, ci, 0); }
            }
            CloseHandle(f);
        }
        CryptCATAdminReleaseContext(ca, 0);
    }
    return r;
}

/* written in the last hour (part of what a setup is installing right now).
 * Setups often give what they unpack the times it has in their archive
 * (Discord's Update.exe: weeks old), the creation time too; NTFS's own time
 * of the last change (ChangeTime) is not among those SetFileTime sets. */
static BOOL recent_file(const WCHAR *path)
{
    FILE_BASIC_INFO b;
    FILETIME now;
    ULONGLONG t, c;
    BOOL ok;
    HANDLE f = CreateFileW(path, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return FALSE;
    ok = GetFileInformationByHandleEx(f, FileBasicInfo, &b, sizeof(b));
    CloseHandle(f);
    if (!ok) return FALSE;
    GetSystemTimeAsFileTime(&now);
    t = ((ULONGLONG)now.dwHighDateTime << 32) | now.dwLowDateTime;
    c = (ULONGLONG)b.CreationTime.QuadPart;
    if ((ULONGLONG)b.LastWriteTime.QuadPart > c) c = (ULONGLONG)b.LastWriteTime.QuadPart;
    if ((ULONGLONG)b.ChangeTime.QuadPart > c) c = (ULONGLONG)b.ChangeTime.QuadPart;         /* (0 on FAT) */
    return c + 3600ULL * 10000000ULL > t;
}

/* 1: VistaExt runs it (now, or already), 0: it runs as it is, -1: refused.
 * from: who is about to start it: FROM_SETUP, a setup VistaExt runs or watches;
 * FROM_ITSELF, a setup it runs, which unpacked a copy or its second half (WiX, Inno);
 * FROM_PROGRAM, any other program it runs; waited_for: that one waits for the
 * answer (PREPARE) */
enum { FROM_NONE, FROM_SETUP, FROM_ITSELF, FROM_PROGRAM };
/* a step of looking at a program that took long (a slow disk, a huge file):
 * logged, so that the log says where the time went */
static void slow_step(const WCHAR *path, const WCHAR *step, DWORD since)
{
    DWORD ms = GetTickCount() - since;
    if (ms >= 2000) logf(L"%s: %s took %u ms", path, step, ms);
}

static int handle_single_(const WCHAR *path, const WCHAR *why, int from, BOOL waited_for);

/* Programs found to run by themselves (and no setup), by path, size and
 * time: programs VistaExt runs ask before every program they start (a
 * browser's helpers, a launcher's), and the answer for the same file stays
 * the same. 256 kept; a changed file is looked at again. */
#define NATIVE_SEEN 256
static struct { WCHAR path[MAX_PATH]; ULONGLONG stamp; } g_native[NATIVE_SEEN];
static int g_nnative, g_native_next;
static CRITICAL_SECTION g_nativecs;
static volatile LONG g_nativeinit;

static ULONGLONG file_stamp(const WCHAR *p)
{
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!GetFileAttributesExW(p, GetFileExInfoStandard, &a)) return 0;
    return (((ULONGLONG)a.ftLastWriteTime.dwHighDateTime << 32) | a.ftLastWriteTime.dwLowDateTime) ^
           ((ULONGLONG)a.nFileSizeLow * 0x9E3779B97F4A7C15ULL) ^ a.nFileSizeHigh;
}

/* the program's, and its folder's: an update that replaces a DLL next to the
 * program changes the folder */
static ULONGLONG program_stamp(const WCHAR *p)
{
    WCHAR dir[MAX_PATH];
    ULONGLONG s = file_stamp(p);
    if (!s) return 0;
    file_dir(p, dir);
    return s * 3 + file_stamp(dir);
}

static void native_lock(void)
{
    if (g_nativeinit != 2) {
        if (InterlockedCompareExchange(&g_nativeinit, 1, 0) == 0) {
            InitializeCriticalSection(&g_nativecs);
            InterlockedExchange(&g_nativeinit, 2);
        } else while (g_nativeinit != 2) SwitchToThread();
    }
    EnterCriticalSection(&g_nativecs);
}

static BOOL known_native(const WCHAR *path)
{
    ULONGLONG st = program_stamp(path);
    int i;
    BOOL r = FALSE;
    if (!st) return FALSE;
    native_lock();
    for (i = 0; i < g_nnative && !r; i++) r = g_native[i].stamp == st && !vx_wcsicmp(g_native[i].path, path);
    LeaveCriticalSection(&g_nativecs);
    return r;
}

static void remember_native(const WCHAR *path)
{
    ULONGLONG st = program_stamp(path);
    if (!st || vx_wcslen(path) >= MAX_PATH) return;
    native_lock();
    vx_wcscpyn(g_native[g_native_next].path, path, MAX_PATH);
    g_native[g_native_next].stamp = st;
    g_native_next = (g_native_next + 1) % NATIVE_SEEN;
    if (g_nnative < NATIVE_SEEN) g_nnative++;
    LeaveCriticalSection(&g_nativecs);
}

static int handle_single(const WCHAR *path, const WCHAR *why, int from, BOOL waited_for)
{
    WCHAR full[MAX_PATH];
    int r = vxp_full_path(path, full) ? handle_single_(full, why, from, waited_for) : 0;
    vxp_cache_flush();                  /* nothing kept from one program to the next */
    return r;
}

static int handle_single_(const WCHAR *path, const WCHAR *why, int from, BOOL waited_for)
{
    BOOL from_setup = from == FROM_SETUP || from == FROM_ITSELF;
    WCHAR dir[MAX_PATH], layer[600];
    vxp_stats st = { 0 };
    SIZE_T n = vx_wcslen(path);
    DWORD a = GetFileAttributesW(path), flags;
    BOOL own, need, setup = FALSE, dll_problem = FALSE, watch_only = FALSE;
    int r;
    if (n < 8 || path[1] != ':' || path[2] != '\\' || !vxp_is_program(path)) return 0;
    if (a == INVALID_FILE_ATTRIBUTES || (a & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) return 0;
    if (system_place(path) || is_off(path, FALSE)) return 0;
    if (vxp_memory_registered(path)) {
        vxp_renew_start(path, FALSE);                  /* (an update may have brought a file made for a newer Windows) */
        return 1;
    }
    /* looked at before, unchanged: runs by itself (a setup's fresh helper is
     * watched all the same, whoever asked about it before) */
    if (known_native(path) && !(from_setup && recent_file(path))) return 0;
    file_dir(path, dir);
    /* can it run on this Windows by itself? Then it is left exactly as it
     * is: the program, the DLLs it loads at start, its header - not DLLs it
     * loads on demand, which programs check for first */
    {
        WCHAR miss[400];
        DWORD t = GetTickCount();
        need = !vxp_runs_natively(path, miss, 400);
        if (need) {
            /* and VistaExt has something for it (not: a C runtime that is
             * not installed): the program itself, or a DLL of its own that it
             * loads at start ("<file>: ..." names that DLL) */
            const WCHAR *fp = base_name(path);
            SIZE_T fl = vx_wcslen(fp);
            dll_problem = vx_wcsnicmp(miss, fp, fl) || miss[fl] != ':';
            need = dll_problem || vxp_process_file(path, VXP_DRYRUN | VXP_QUIET, NULL, NULL, &st) == 1;
            decided(need ? L"%s (%s): cannot start on this Windows by itself (%s)"
                         : L"%s (%s): cannot start on this Windows by itself (%s), and VistaExt has nothing for it",
                    path, why, miss);
        }
        slow_step(path, L"checking its imports", t);
    }
    if (!need) {
        /* A setup that runs by itself often unpacks and starts a helper that
         * does not (Discord's: its setup runs on Vista with KB2533623, the
         * Update.exe it unpacks needs Windows 7's functions). VistaExt can
         * only look at that helper before it starts if it sees the setup
         * start it, so a recognised setup - one the user downloaded, or a
         * new helper of a setup - is registered to watch: nothing of it is
         * changed (vxload rewrites nothing, tells no version, loads no
         * kernelvx), only each program it starts is looked at first: one
         * that cannot run by itself is set up, one that can is watched the
         * same way. With "setup programs are told it too" on, it is told the
         * chosen version instead (and then runs with VistaExt). */
        DWORD t = GetTickCount();
        BOOL su = from_setup ? recent_file(path) : is_setup(path), ms;
        WCHAR says[200];
        slow_step(path, L"recognising a setup", t);
        if (!su) {
            if (from_setup) logf(L"%s (%s): runs on this Windows by itself; started as it is", path, why);
            remember_native(path);
            return 0;
        }
        t = GetTickCount();
        ms = by_microsoft(path);
        slow_step(path, L"checking its signature", t);
        if (ms) {
            logf(L"%s (%s): Microsoft's own setup: it sees this Windows' real version", path, why);
            return 0;
        }
        if (looks_like_driver(path)) {
            logf(L"%s (%s): a driver package: it sees this Windows' real version", path, why);
            return 0;
        }
        setup = TRUE;
        /* (a program's own update: the program is told the version, so what it
         * downloads for itself is made for that one. Signal's refused. The same
         * for what a setup that is told it unpacked of itself.) */
        watch_only = !setups_on() && !((from == FROM_PROGRAM || from == FROM_ITSELF) && version_told());
        /* it would start, only to say that it needs Windows 10 (Spotify's) */
        t = GetTickCount();
        if (watch_only && vxp_asks_for_ten(path, says, 200)) {
            decided(L"%s (%s): starts on this Windows, but is made to say \"%s\"", path, why, says);
            watch_only = FALSE;
        }
        slow_step(path, L"looking for what it says", t);
    }
    if (is_game_dir(dir, NULL)) {
        logf(L"%s (%s): a game or anti-cheat folder; not changed automatically", path, why);
        return 0;
    }
    if (vxp_windows_name(base_name(path))) {
        logf(L"%s (%s): Windows has a program of the same name; left alone", path, why);
        return -1;
    }
    own = vx_lookup_layer(path, layer, 600);
    if (watch_only) {
        layer[0] = 0;
        own = TRUE;                                          /* no setting saved */
        flags = VXP_MEMORY | VXP_QUIET | VXP_REGALL | VXP_WATCH;
    } else {
        if (!own) vxp_recommend(path, layer, 600);
        flags = vxp_flags_for_layer(layer) | VXP_MEMORY | VXP_QUIET;
    }
    if (setup && !watch_only) flags |= VXP_FORCE;          /* registered although nothing is missing */
    if (dll_problem) flags |= VXP_REGALL;                  /* its DLL is what needs VistaExt: register the program */
    if (!watch_only && (setup || from_setup || is_setup(path))) flags |= VXP_SETUP;
    vx_memset(&st, 0, sizeof(st));
    if (watch_only) decided(L"%s (%s): a setup program that runs by itself; watched (not changed), so that what it starts "
                            L"is looked at first", path, why);
    else if (setup) decided(L"%s (%s): a setup program; it is told the chosen Windows version", path, why);
    else logf(L"%s (%s): cannot run on this Windows by itself; made compatible", path, why);
    /* a program is waiting to start this one: if a switch or a scan holds
     * the lock, it starts as it is rather than waiting for them */
    if (!vxp_work_begin(waited_for ? 5000 : INFINITE)) {
        logf(L"%s: VistaExt was busy (switching or scanning); it starts as it is this time", path);
        return 0;
    }
    if (!vxp_enabled()) { unlock(); return 0; }             /* switched off while it was looked at */
    {
        DWORD t = GetTickCount();
        r = vxp_process_file(path, flags, log_cb, NULL, &st);
        slow_step(path, L"registering it", t);
    }
    unlock();
    if (r >= 0 && !own && layer[0]) {
        HANDLE imp = vxp_unimpersonate();
        LONG e = vx_set_layer(path, layer);
        vxp_reimpersonate(imp);
        reg_failed(e, VX_REG_LAYERS, path);
    }
    return r < 0 ? -1 : 1;
}

/* a new single file, looked at as its user */
static void new_file(const WCHAR *path, const root *r)
{
    HANDLE tok = NULL;
    if (!auto_on() || is_link(path)) return;
    if (r && r->local) {
        if (!(tok = user_token(r))) return;          /* not logged on: looked at when the scan runs */
        if (!ImpersonateLoggedOnUser(tok)) { CloseHandle(tok); return; }
    }
    handle_single(path, L"new file", FROM_NONE, FALSE);
    if (tok) { RevertToSelf(); CloseHandle(tok); }
}

/* ---- the on/off switch --------------------------------------------------------
 * VistaExt's files in System32/SysWOW64 (listed in installed.txt) move into
 * a subfolder "VistaExt.off" of the same folder (same disk, so a file a
 * running program has loaded can be moved too), and back. */
#define VX_REG_REPATCH VX_REG_ROOT L"\\Repatch"

void tool_dir(WCHAR *out)
{
    WCHAR me[MAX_PATH];
    GetModuleFileNameW(NULL, me, MAX_PATH);
    file_dir(me, out);
}

static BOOL has_marker(const WCHAR *path)
{
    static const char mark[] = "VistaExt-owned-file";
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL), m;
    const BYTE *d;
    DWORD size, i, ml = sizeof(mark) - 1;
    BOOL r = FALSE;
    if (f == INVALID_HANDLE_VALUE) return FALSE;
    size = GetFileSize(f, NULL);
    if (size != INVALID_FILE_SIZE && size > ml && (m = CreateFileMappingW(f, NULL, PAGE_READONLY, 0, 0, NULL))) {
        if ((d = MapViewOfFile(m, FILE_MAP_READ, 0, 0, 0))) {
            for (i = 0; i + ml <= size && !r; i++) if (d[i] == 'V' && !memcmp(d + i, mark, ml)) r = TRUE;
            UnmapViewOfFile(d);
        }
        CloseHandle(m);
    }
    CloseHandle(f);
    return r;
}

static void off_name(const WCHAR *path, WCHAR *out)
{
    WCHAR dir[MAX_PATH];
    file_dir(path, dir);
    wsprintfW(out, L"%s\\VistaExt.off\\%s", dir, base_name(path));
}

typedef struct { int moved, kept, busy, reboot; } switch_stats;

/* every line of installed.txt (paths of the files VistaExt added to Windows).
 * install.cmd writes it with "echo", in the console's code page (OEM), and
 * reads it with "for /f" and findstr, which cannot read UTF-16: so it stays
 * in that code page and is read as such. The paths are under
 * the Windows folder. */
static WCHAR *installed_list(void)
{
    WCHAR p[MAX_PATH + 20], *w;
    HANDLE f;
    DWORD size, got = 0, i, o = 0;
    char *b;
    tool_dir(p);
    vx_wcscatn(p, L"\\installed.txt", MAX_PATH + 20);
    f = CreateFileW(p, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return NULL;
    size = GetFileSize(f, NULL);
    b = HeapAlloc(GetProcessHeap(), 0, size + 1);
    w = HeapAlloc(GetProcessHeap(), 0, (size + 2) * sizeof(WCHAR));
    if (!b || !w || !ReadFile(f, b, size, &got, NULL)) got = 0;
    CloseHandle(f);
    if (b) {
        int n = MultiByteToWideChar(CP_OEMCP, 0, b, (int)got, w, (int)size + 1);
        HeapFree(GetProcessHeap(), 0, b);
        if (n < 0) n = 0;
        /* lines -> "a\0b\0\0" */
        for (i = 0; i < (DWORD)n; i++) {
            if (w[i] == '\r') continue;
            w[o++] = w[i] == '\n' ? 0 : w[i];
            if (w[i] == '\n' && (o == 1 || !w[o - 2])) o--;          /* empty line */
        }
    }
    if (!w) return NULL;
    if (o && w[o - 1]) w[o++] = 0;
    w[o] = 0;
    return w;
}

/* ---- what Windows was told to do at the next restart --------------------------
 * A file in use is moved (switched off) or deleted (removed) when Windows
 * restarts. If VistaExt is switched or installed again before that restart,
 * Windows would then take away files that count again: those orders are
 * withdrawn. MoveFileEx keeps them in PendingFileRenameOperations (documented
 * there): pairs of "\??\<file>" and "" (delete) or "!\??\<new name>" (move).
 * Everybody else's stay exactly as they are. */
static BOOL old_copy(const WCHAR *f)
{
    for (f = base_name(f); *f; f++) if (!vx_wcsnicmp(f, L".vxold", 6)) return TRUE;
    return FALSE;
}

static BOOL pending_is_ours(const WCHAR *f, BOOL move, BOOL on, const WCHAR *list, const WCHAR *vx, const WCHAR *data)
{
    WCHAR off[MAX_PATH + 20];
    const WCHAR *p;
    for (p = list; p && *p; p += vx_wcslen(p) + 1) {
        if (!vx_wcsicmp(f, p)) return TRUE;
        if (on) continue;                                     /* (then those in VistaExt.off are leftovers) */
        off_name(p, off);
        if (!vx_wcsicmp(f, off)) return TRUE;
    }
    if (move || old_copy(f)) return FALSE;       /* (old copies may go) */
    return !vx_wcsicmp(f, vx) || under(f, vx) || (data[0] && (!vx_wcsicmp(f, data) || under(f, data)));
}

static void withdraw_pending(const WCHAR *list, BOOL on)
{
    static const WCHAR key[] = L"SYSTEM\\CurrentControlSet\\Control\\Session Manager";
    static const WCHAR *const names[] = { L"PendingFileRenameOperations", L"PendingFileRenameOperations2" };
    WCHAR vx[MAX_PATH], data[MAX_PATH + 40], *b;
    DWORD cb, type, n, i, o, e, a, t;
    unsigned k;
    HKEY h;
    tool_dir(vx);
    if (vx_shared_folder(VX_FOLDER_PROGRAMDATA, data)) vx_wcscatn(data, L"\\VistaExt", MAX_PATH + 40);
    else data[0] = 0;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, key, 0, KEY_QUERY_VALUE | KEY_SET_VALUE, &h)) return;
    for (k = 0; k < sizeof(names) / sizeof(names[0]); k++) {
        cb = 0;
        if (RegQueryValueExW(h, names[k], NULL, &type, NULL, &cb) || type != REG_MULTI_SZ || cb < 4) continue;
        if (!(b = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, cb + 3 * sizeof(WCHAR)))) continue;
        if (!RegQueryValueExW(h, names[k], NULL, &type, (BYTE *)b, &cb)) {
            n = cb / sizeof(WCHAR);
            for (i = o = 0; i < n && b[i]; i = e) {
                const WCHAR *f = b + i;
                BOOL move;
                t = i + (DWORD)vx_wcslen(f) + 1;              /* the new name, "" to delete */
                if (t >= n) { e = n; }
                else e = t + (DWORD)vx_wcslen(b + t) + 1;
                move = t < n && b[t];
                if (!vx_wcsnicmp(f, L"\\??\\", 4) && (!move || on) && pending_is_ours(f + 4, move, on, list, vx, data)) {
                    logf(L"%s: no longer %s when Windows restarts", f + 4, move ? L"moved" : L"deleted");
                    continue;
                }
                for (a = i; a < e; a++) b[o++] = b[a];
            }
            if (!o) RegDeleteValueW(h, names[k]);
            else if (o < i) {
                b[o++] = 0;
                RegSetValueExW(h, names[k], 0, REG_MULTI_SZ, (const BYTE *)b, o * sizeof(WCHAR));
            }
        }
        HeapFree(GetProcessHeap(), 0, b);
    }
    RegCloseKey(h);
}

static void move_system_files(BOOL on, switch_stats *ss)
{
    WCHAR *list = installed_list(), *p, off[MAX_PATH + 20], dir[MAX_PATH + 20];
    DWORD e;
    if (!list) { logw(L"installed.txt not found: VistaExt's system files left where they are"); return; }
    withdraw_pending(list, on);
    for (p = list; *p; p += vx_wcslen(p) + 1) {
        off_name(p, off);
        if (!on) {
            if (GetFileAttributesW(p) == INVALID_FILE_ATTRIBUTES) continue;
            if (!has_marker(p)) { ss->kept++; continue; }             /* Windows' own now: never moved */
            file_dir(off, dir);
            CreateDirectoryW(dir, NULL);
            if (MoveFileExW(p, off, MOVEFILE_REPLACE_EXISTING)) { ss->moved++; continue; }
            e = GetLastError();
            if (MoveFileExW(p, off, MOVEFILE_REPLACE_EXISTING | MOVEFILE_DELAY_UNTIL_REBOOT)) {
                logf(L"%s: in use; moved when Windows restarts (error %u)", p, e);
                ss->reboot++;
            } else { logf(L"%s: could not be moved (error %u)", p, GetLastError()); ss->busy++; }
        } else {
            if (GetFileAttributesW(off) == INVALID_FILE_ATTRIBUTES) continue;
            if (GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES) {
                /* already back, or Windows has its own file of that name now */
                if (!has_marker(p)) logf(L"%s: Windows has its own file of this name now; VistaExt's is not put back", p);
                else DeleteFileW(off);
                ss->kept++;
                continue;
            }
            if (MoveFileExW(off, p, 0)) ss->moved++;
            else { logf(L"%s: could not be put back (error %u)", p, GetLastError()); ss->busy++; }
        }
    }
    /* the holding folders, once empty */
    for (p = list; *p; p += vx_wcslen(p) + 1) {
        off_name(p, off);
        file_dir(off, dir);
        if (on) RemoveDirectoryW(dir);
    }
    HeapFree(GetProcessHeap(), 0, list);
}

/* VistaExt's own registry entries: a failure is logged (the change it was
 * part of is then incomplete; the log says which) */
static void reg_failed(LONG e, const WCHAR *key, const WCHAR *name)
{
    if (e) logf(L"could not write %s\\%s (error %d)", key, name && name[0] ? name : L"(default)", (int)e);
}

void set_dword(const WCHAR *name, DWORD v)
{
    HKEY k;
    LONG e = RegCreateKeyExW(HKEY_LOCAL_MACHINE, VX_REG_ROOT, 0, NULL, 0, KEY_SET_VALUE | VX_REG_VIEW, NULL, &k, NULL);
    if (!e) {
        e = RegSetValueExW(k, name, 0, REG_DWORD, (const BYTE *)&v, sizeof(v));
        RegCloseKey(k);
    }
    reg_failed(e, VX_REG_ROOT, name);
}

/* "a restart is needed": the time it was asked for, cleared once Windows has
 * started since */
static void need_restart(void)
{
    HKEY k;
    FILETIME t;
    LONG e;
    GetSystemTimeAsFileTime(&t);
    e = RegCreateKeyExW(HKEY_LOCAL_MACHINE, VX_REG_ROOT, 0, NULL, 0, KEY_SET_VALUE | VX_REG_VIEW, NULL, &k, NULL);
    if (!e) {
        e = RegSetValueExW(k, L"RestartNeeded", 0, REG_QWORD, (const BYTE *)&t, sizeof(t));
        RegCloseKey(k);
    }
    reg_failed(e, VX_REG_ROOT, L"RestartNeeded");
}

static BOOL restart_needed(void)
{
    int r = vx_restart_state();
    HKEY k;
    if (r < 0 && !RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_ROOT, 0, KEY_SET_VALUE | VX_REG_VIEW, &k)) {
        RegDeleteValueW(k, L"RestartNeeded");                 /* Windows has restarted since */
        RegCloseKey(k);
    }
    return r > 0;
}

static void list_set_data(const WCHAR *key, const WCHAR *path, BOOL add, const WCHAR *data)
{
    HKEY k;
    LONG e = RegCreateKeyExW(HKEY_LOCAL_MACHINE, key, 0, NULL, 0, KEY_SET_VALUE | VX_REG_VIEW, NULL, &k, NULL);
    if (!e) {
        if (add) e = RegSetValueExW(k, path, 0, REG_SZ, (const BYTE *)data, (DWORD)((vx_wcslen(data) + 1) * sizeof(WCHAR)));
        else if ((e = RegDeleteValueW(k, path)) == ERROR_FILE_NOT_FOUND) e = 0;    /* not listed: nothing to remove */
        RegCloseKey(k);
    }
    reg_failed(e, key, path);
}

#define list_set(key, p, add) list_set_data(key, p, add, L"")
/* a file the switch put back; "memory": it was registered for the
 * in-memory mode too (and patched on disk only for its header) */
#define repatch_list(p, add) list_set(VX_REG_REPATCH, p, add)
static void repatch_add(const WCHAR *p, BOOL memory) { list_set_data(VX_REG_REPATCH, p, TRUE, memory ? L"memory" : L"file"); }

static BOOL repatch_memory(const WCHAR *p)
{
    HKEY k;
    WCHAR d[16] = L"";
    DWORD cb = sizeof(d) - sizeof(WCHAR), type;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_REPATCH, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) return FALSE;
    if (RegQueryValueExW(k, p, NULL, &type, (BYTE *)d, &cb) || type != REG_SZ) d[0] = 0;
    RegCloseKey(k);
    return !vx_wcsicmp(d, L"memory");
}

/* a list's entries as "a\0b\0\0": the files VistaExt patched, those the
 * switch put back (to patch again when switched on), or those it could not
 * put back yet. The buffer grows as needed: every entry is listed, however
 * many there are (a cut-off list would leave programs patched while VistaExt
 * says it is off). NULL: out of memory (logged). */
WCHAR *list_entries(const WCHAR *key)
{
    HKEY k;
    WCHAR name[MAX_PATH + 8], *buf;
    DWORD n, idx, used = 0, cap = 16 * 1024;
    LONG e;
    if (!(buf = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, cap * sizeof(WCHAR)))) goto oom;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, key, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) return buf;
    for (idx = 0; ; idx++) {
        DWORD l;
        n = MAX_PATH + 8;
        if ((e = RegEnumValueW(k, idx, name, &n, NULL, NULL, NULL, NULL))) {
            if (e == ERROR_MORE_DATA) continue;            /* not a path VistaExt wrote: skip it */
            break;
        }
        l = (DWORD)vx_wcslen(name);
        if (used + l + 2 >= cap) {
            WCHAR *nb = HeapReAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, buf, cap * 2 * sizeof(WCHAR));
            if (!nb) { RegCloseKey(k); HeapFree(GetProcessHeap(), 0, buf); goto oom; }
            buf = nb;
            cap *= 2;
        }
        vx_memcpy(buf + used, name, (l + 1) * sizeof(WCHAR));
        used += l + 1;
        buf[used] = 0;
    }
    RegCloseKey(k);
    return buf;
oom:
    logf(L"%s: not enough memory to list its entries; nothing changed for them", key);
    return NULL;
}
#define repatch_entries() list_entries(VX_REG_REPATCH)

static int list_count(const WCHAR *key)
{
    HKEY k;
    DWORD n = 0;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, key, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) return 0;
    if (RegQueryInfoKeyW(k, NULL, NULL, NULL, NULL, NULL, NULL, &n, NULL, NULL, NULL, NULL)) n = 0;
    RegCloseKey(k);
    return (int)n;
}

/* switched off, a patched program was running: put it back once it is closed */
static int restore_later(void)
{
    WCHAR *list, *p;
    int left = 0;
    if (!(list = list_entries(VX_REG_LATER))) return 0;
    for (p = list; *p; p += vx_wcslen(p) + 1) {
        BOOL mem = vxp_memory_registered(p);
        int r = vxp_restore_file(p, log_cb, NULL);
        if (r > 0) { repatch_add(p, mem); logf(L"%s: closed, so its original is back now", p); }
        if (r >= 0) list_set(VX_REG_LATER, p, FALSE);
        else left++;
    }
    HeapFree(GetProcessHeap(), 0, list);
    return left;
}

/* turn VistaExt on or off; returns TRUE if a restart is needed to finish */
static BOOL do_switch(BOOL on, BOOL quiet_if_done)
{
    switch_stats fs = { 0 };
    WCHAR dir[MAX_PATH + 2], *list, *p;
    int progs, files = 0, later = 0;
    lock();
    tool_dir(dir);
    vx_wcscatn(dir, L"\\", MAX_PATH + 2);
    if (!quiet_if_done) logw(on ? L"switching VistaExt on" : L"switching VistaExt off");
    if (!on) {
        set_dword(L"Enabled", 0);                   /* first: nothing new gets VistaExt from here on */
        progs = vxp_memory_switch(FALSE, quiet_if_done ? NULL : log_cb, NULL);
        /* patched files: put back now, or as soon as a running one is closed */
        if ((list = list_entries(VX_REG_PATCHED_LIST))) {
            for (p = list; *p; p += vx_wcslen(p) + 1) {
                BOOL mem = vxp_memory_registered(p);
                int r = vxp_restore_file(p, log_cb, NULL);
                if (r > 0) { repatch_add(p, mem); files++; continue; }
                if (r < 0) {
                    logf(L"%s: running; its original is put back as soon as it is closed", p);
                    list_set(VX_REG_LATER, p, TRUE);
                    later++;
                } else vxp_unlist_patched(p);
            }
            HeapFree(GetProcessHeap(), 0, list);
        }
        vxp_shell_entries(FALSE, dir);
        move_system_files(FALSE, &fs);
    } else {
        /* still patched (they were running all along): nothing to put back */
        RegDeleteKeyExW(HKEY_LOCAL_MACHINE, VX_REG_LATER, VX_REG_VIEW, 0);
        move_system_files(TRUE, &fs);
        vxp_shell_entries(TRUE, dir);
        set_dword(L"Enabled", 1);                   /* before re-patching: registrations write their IFEO again */
        progs = vxp_memory_switch(TRUE, quiet_if_done ? NULL : log_cb, NULL);
        if ((list = repatch_entries())) {
            for (p = list; *p; p += vx_wcslen(p) + 1) {
                WCHAR layer[600];
                vxp_stats st = { 0 };
                DWORD flags;
                if (GetFileAttributesW(p) == INVALID_FILE_ATTRIBUTES) { repatch_list(p, FALSE); continue; }
                layer[0] = 0;
                if (!vx_lookup_layer(p, layer, 600)) vxp_recommend(p, layer, 600);
                /* the way it was done before: file mode, or in memory (+ header) */
                flags = vxp_flags_for_layer(layer) | (repatch_memory(p) ? VXP_MEMORY : 0) | VXP_QUIET;
                if ((flags & VXP_MEMORY) && vxp_folder_needs(p)) flags |= VXP_REGALL;
                if (vxp_process_file(p, flags, log_cb, NULL, &st) >= 0) { repatch_list(p, FALSE); files++; }
                else later++;
            }
            HeapFree(GetProcessHeap(), 0, list);
        }
    }
    if (!quiet_if_done || fs.moved || files || later)
        logf(L"VistaExt is %s: %d system file(s) moved %s, %d left (Windows' own or in use), %d program(s) %s, "
             L"%d patched file(s) %s%s",
             on ? L"on" : L"off", fs.moved, on ? L"back into place" : L"aside (VistaExt.off)", fs.kept + fs.busy, progs,
             on ? L"redirected again" : L"no longer redirected", files, on ? L"patched again" : L"put back",
             fs.reboot ? L"; Windows must restart to finish" : later ? L"; running ones follow when closed" : L"");
    if (fs.reboot) need_restart();
    if (on) review_if_due();
    unlock();
    return fs.reboot || restart_needed();
}

/* ---- looking again at what was set up earlier ------------------------------
 * The rules of this version are stricter than those of earlier ones: a
 * program that runs on this Windows by itself is never changed (earlier
 * versions set up a whole folder when any file in it - even a DLL loaded on
 * demand - lacked something). And VistaExt's DLLs that Windows lacks have
 * names of their own now, so files patched on disk by an earlier version may
 * name DLLs that are gone. So, once per set of rules ("Reviewed"):
 *  - registrations and patched files of programs that run by themselves are
 *    taken back (not those the user chose: right-click, VistaExt's window);
 *  - other patched files are patched again from their originals.
 * A file in use is left for the next time (the service tries again when it
 * starts). Runs after an update (install.cmd), when switched on, and at
 * service start until it has been done completely. */
/* 3 (1.3.1): a setup told the version while that is off is only watched;
 * programs whose own DLLs (loaded by name) need VistaExt count as not
 * running by themselves - 1.3's review put some back, so every program
 * folder is looked at again (AutoScanned is cleared) */
#define VX_REVIEW_RULES 3

/* the data of a program's in-memory registration ("", "user", "setup",
 * "watch"); FALSE: not registered */
static BOOL memory_data(const WCHAR *path, WCHAR *data, DWORD cch)
{
    HKEY k;
    DWORD cb = (cch - 1) * sizeof(WCHAR), type;
    BOOL r = FALSE;
    data[0] = 0;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_ROOT L"\\Memory", 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) return FALSE;
    if (!RegQueryValueExW(k, path, NULL, &type, (BYTE *)data, &cb) && type == REG_SZ) {
        data[cb / sizeof(WCHAR)] = 0;
        r = TRUE;
    } else data[0] = 0;
    RegCloseKey(k);
    return r;
}

/* registered as a setup program (data "setup" or "watch", see handle_single) */
static BOOL is_setup_registration(const WCHAR *path)
{
    WCHAR data[16];
    return memory_data(path, data, 16) && (!vx_wcsicmp(data, L"setup") || !vx_wcsicmp(data, L"watch"));
}

static BOOL dir_programs_native(const WCHAR *file)
{
    WCHAR dir[MAX_PATH], pat[MAX_PATH], full[MAX_PATH];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    int seen = 0;
    BOOL all = TRUE;
    file_dir(file, dir);
    vx_wcscpyn(pat, dir, MAX_PATH);
    vx_wcscatn(pat, L"\\*.exe", MAX_PATH);
    if ((h = FindFirstFileW(pat, &fd)) == INVALID_HANDLE_VALUE) return FALSE;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        vx_wcscpyn(full, dir, MAX_PATH);
        vx_wcscatn(full, L"\\", MAX_PATH);
        vx_wcscatn(full, fd.cFileName, MAX_PATH);
        seen++;
        if (!vxp_runs_natively(full, NULL, 0)) { all = FALSE; break; }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return seen && all;
}

static BOOL is_exe_path(const WCHAR *p)
{
    SIZE_T n = vx_wcslen(p);
    return n > 4 && !vx_wcsicmp(p + n - 4, L".exe");
}

/* ---- diagnostics report (vxauto /report <file>, from vx-diagnostics.cmd) ------
 * Every program VistaExt runs or patched, with: who chose it, its settings,
 * whether it would start on this Windows by itself (and if not, why), and
 * what VistaExt's check finds for it now. */
static HANDLE g_rep;

static void rep_line(void *ctx, const WCHAR *line)
{
    char u8[4400];
    DWORD w;
    int n = WideCharToMultiByte(CP_UTF8, 0, line, -1, u8, sizeof(u8) - 3, NULL, NULL);
    if (n <= 0 || g_rep == INVALID_HANDLE_VALUE) return;
    u8[n - 1] = '\r'; u8[n] = '\n';
    WriteFile(g_rep, u8, (DWORD)n + 1, &w, NULL);
}

static void rep_f(const WCHAR *fmt, ...)
{
    WCHAR m[2200];
    va_list ap;
    va_start(ap, fmt);
    wvsprintfW(m, fmt, ap);
    va_end(ap);
    rep_line(NULL, m);
}

static int diag_report(const WCHAR *file)
{
    static const WCHAR *keys[] = { VX_REG_ROOT L"\\Memory", VX_REG_ROOT L"\\Patched", VX_REG_ROOT L"\\Repatch" };
    static const WCHAR *what[] = { L"in memory", L"patched on disk", L"put back while switched off (patched again when on)" };
    unsigned k;
    DWORD w;
    g_rep = CreateFileW(file, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, 0, NULL);
    if (g_rep == INVALID_HANDLE_VALUE) return 2;
    WriteFile(g_rep, "\xEF\xBB\xBF", 3, &w, NULL);
    rep_f(L"VistaExt is %s. Programs it runs or changed, and what it finds for them now.", vxp_enabled() ? L"on" : L"off");
    rep_f(L"");
    for (k = 0; k < 3; k++) {
        WCHAR *list = list_entries(keys[k]), *p;
        if (!list) continue;
        for (p = list; *p; p += vx_wcslen(p) + 1) {
            WCHAR why[400], layer[600] = L"";
            vxp_stats st = { 0 };
            BOOL ex = GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES;
            rep_f(L"%s", p);
            rep_f(L"  how: %s%s", what[k], k == 0 && vxp_user_registered(p) ? L", chosen by the user" :
                                         k == 0 && is_setup_registration(p) ? L", a setup (or watched: nothing of it changed)" : L"");
            if (!ex) { rep_f(L"  the file is gone"); rep_f(L""); continue; }
            vx_lookup_layer(p, layer, 600);
            rep_f(L"  settings: %s", layer[0] ? layer : L"(none of its own: the global ones)");
            if (is_exe_path(p)) {
                if (vxp_runs_natively(p, why, 400)) rep_f(L"  without VistaExt: it would start (nothing it needs at start is missing)");
                else rep_f(L"  without VistaExt: it would not start (%s)", why);
            }
            rep_f(L"  VistaExt's check now:");
            vxp_process_file(p, VXP_DRYRUN, rep_line, NULL, &st);
            rep_f(L"");
        }
        HeapFree(GetProcessHeap(), 0, list);
    }
    CloseHandle(g_rep);
    return 0;
}

/* ---- old copies an update set aside (vxauto /tidy, run by install.cmd) -------
 * install.cmd renames a file a running program has loaded to <name>.vxoldN
 * and puts the new one in its place. Here every such copy is deleted, or,
 * while a program still has it loaded, deleted when Windows restarts
 * (MoveFileEx's delay-until-reboot, as Windows Installer does it). Only
 * files with VistaExt's marker are touched. Returns how many wait for the
 * restart. */
static int tidy_dir(const WCHAR *dir)
{
    WCHAR pat[MAX_PATH], f[MAX_PATH];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    int later = 0;
    vx_wcscpyn(pat, dir, MAX_PATH);
    vx_wcscatn(pat, L"\\*.vxold*", MAX_PATH);
    if ((h = FindFirstFileW(pat, &fd)) == INVALID_HANDLE_VALUE) return 0;
    do {
        if (fd.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) continue;
        vx_wcscpyn(f, dir, MAX_PATH);
        vx_wcscatn(f, L"\\", MAX_PATH);
        vx_wcscatn(f, fd.cFileName, MAX_PATH);
        if (!has_marker(f)) continue;
        if (DeleteFileW(f)) { logf(L"%s: old copy deleted", f); continue; }
        if (MoveFileExW(f, NULL, MOVEFILE_DELAY_UNTIL_REBOOT)) { logf(L"%s: in use; deleted when Windows restarts", f); later++; }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return later;
}

static int tidy(void)
{
    WCHAR win[MAX_PATH], d[MAX_PATH + 40], vx[MAX_PATH], *list;
    static const WCHAR *sub[] = { L"\\System32", L"\\SysWOW64", L"\\System32\\VistaExt.off", L"\\SysWOW64\\VistaExt.off" };
    unsigned i;
    int later = 0;
    GetWindowsDirectoryW(win, MAX_PATH);
    for (i = 0; i < sizeof(sub) / sizeof(sub[0]); i++) {
        vx_wcscpyn(d, win, MAX_PATH + 40);
        vx_wcscatn(d, sub[i], MAX_PATH + 40);
        later += tidy_dir(d);
    }
    tool_dir(vx);
    later += tidy_dir(vx);
    list = installed_list();
    withdraw_pending(list, vx_setting(L"Enabled", 1) != 0);
    if (list) HeapFree(GetProcessHeap(), 0, list);
    return later;
}

static int review(void)
{
    WCHAR *list, *p, why[400], data[16];
    int undone = 0, refreshed = 0, busy = 0, watched = 0, r;
    DWORD was = vx_setting(L"Reviewed", 0);
    lock();
    logw(L"looking again at the programs set up earlier (this version's rules)");
    if ((list = list_entries(VX_REG_ROOT L"\\Memory"))) {
        for (p = list; *p; p += vx_wcslen(p) + 1) {
            if (stopping()) { busy++; break; }
            if (GetFileAttributesW(p) == INVALID_FILE_ATTRIBUTES || vxp_user_registered(p)) continue;
            if (memory_data(p, data, 16) && !vx_wcsicmp(data, L"setup")) {
                /* a setup told the version (1.2 did that by default): with
                 * that off, one that runs by itself is only watched. Since
                 * then they are there for a reason: it refused this Windows
                 * as it was (set_up_after_all), or the user chose it. */
                vxp_stats st = { 0 };
                if (was >= 3 || setups_on() || !vxp_runs_natively(p, why, 400)) continue;
                if ((r = vxp_restore_file(p, log_cb, NULL)) < 0) { busy++; continue; }
                if (vxp_process_file(p, VXP_MEMORY | VXP_QUIET | VXP_REGALL | VXP_WATCH, log_cb, NULL, &st) < 0) busy++;
                else {
                    decided(L"%s: a setup that runs by itself; now only watched (it sees this Windows' real version)", p);
                    watched++;
                }
                continue;
            }
            if (is_setup_registration(p)) continue;   /* watched on purpose */
            if (!vxp_runs_natively(p, why, 400)) continue;
            if ((r = vxp_restore_file(p, log_cb, NULL)) < 0) { busy++; continue; }
            decided(L"%s: runs on this Windows by itself; VistaExt no longer changes it", p);
            undone++;
        }
        HeapFree(GetProcessHeap(), 0, list);
    }
    if ((list = list_entries(VX_REG_PATCHED_LIST))) {
        for (p = list; *p; p += vx_wcslen(p) + 1) {
            BOOL native, user;
            DWORD mode;
            WCHAR layer[600];
            vxp_stats st = { 0 };
            if (stopping()) { busy++; break; }
            if (GetFileAttributesW(p) == INVALID_FILE_ATTRIBUTES) continue;
            /* redirected in memory: only its header was changed on disk, which
             * names no DLL. Nothing to renew (and the list above was asked
             * whether it needs VistaExt at all). Up to 1.4 such a program was
             * patched on disk here instead: without its DLLs, which only the
             * in-memory mode covers, it did not start any more. */
            if (vxp_memory_registered(p)) continue;
            /* the user's own choice is never taken back, only renewed */
            user = vxp_user_registered(p);              /* (restoring removes the entry) */
            native = !user && (is_exe_path(p) ? vxp_runs_natively(p, why, 400) : dir_programs_native(p));
            if ((r = vxp_restore_file(p, log_cb, NULL)) < 0) { busy++; continue; }
            if (native) {
                decided(L"%s: runs on this Windows by itself; its original is back", p);
                undone++;
                continue;
            }
            /* patched again, with this version's DLL names (and only the
             * settings saved for it: nothing more than before) */
            layer[0] = 0;
            vx_lookup_layer(p, layer, 600);
            /* (a program goes to the mode used now: that also repairs what 1.4 did) */
            mode = is_exe_path(p) && (vxp_mode_for(p) & VXP_MEMORY) ? VXP_MEMORY | VXP_REGALL : 0;
            if (vxp_process_file(p, vxp_flags_for_layer(layer) | VXP_QUIET | mode | (user ? VXP_USER : 0), log_cb, NULL, &st) < 0)
                busy++;
            else refreshed++;
        }
        HeapFree(GetProcessHeap(), 0, list);
    }
    if (!busy) {
        set_dword(L"Reviewed", VX_REVIEW_RULES);
        /* the check found too little before 3 (not the DLLs a program
         * loads by name): every program folder is looked at again */
        if (was < 3) set_dword(L"AutoScanned", 0);
    }
    logf(L"looked again: %d program(s) put back (they run by themselves), %d setup(s) now only watched, "
         L"%d patched file(s) renewed, %d in use (next time)", undone, watched, refreshed, busy);
    unlock();
    return busy;
}

static void review_if_due(void)
{
    if (vxp_enabled() && vx_setting(L"Reviewed", 0) < VX_REVIEW_RULES) review();
}

/* at start: finish a switch that was interrupted (power cut, crash) */
static void reconcile(void)
{
    WCHAR *list = repatch_entries();
    BOOL pending = list && list[0];
    if (list) HeapFree(GetProcessHeap(), 0, list);
    if (!vxp_enabled()) do_switch(FALSE, TRUE);
    else if (pending) do_switch(TRUE, TRUE);
    else {
        /* any file still aside? */
        WCHAR *l = installed_list(), *p, off[MAX_PATH + 20];
        BOOL aside = FALSE;
        for (p = l; l && *p && !aside; p += vx_wcslen(p) + 1) {
            off_name(p, off);
            aside = GetFileAttributesW(off) != INVALID_FILE_ATTRIBUTES;
        }
        if (l) HeapFree(GetProcessHeap(), 0, l);
        if (aside) do_switch(TRUE, TRUE);
    }
}

/* ---- the global Windows version -------------------------------------------------- */
static BOOL valid_version(const WCHAR *tok, const WCHAR **label, WCHAR *norm, SIZE_T cch)
{
    const vx_osver *v = vx_find_osver(tok);
    vx_osver cv;
    WCHAR t[40], csd[24];
    if (v) { *label = v->label; vx_wcscpyn(norm, v->token, cch); return TRUE; }
    if (vx_parse_custom(tok, &cv, t, 40, csd, 24)) { *label = L"Custom"; vx_wcscpyn(norm, t, cch); return TRUE; }
    return FALSE;
}

static int set_version(const WCHAR *tok)
{
    const WCHAR *label;
    WCHAR norm[40], *list, *p;
    HKEY k;
    LONG r;
    if (!valid_version(tok, &label, norm, 40)) return ERROR_INVALID_PARAMETER;
    lock();
    r = RegCreateKeyExW(HKEY_LOCAL_MACHINE, VX_REG_ROOT, 0, NULL, 0, KEY_SET_VALUE | VX_REG_VIEW, NULL, &k, NULL);
    if (!r) {
        r = RegSetValueExW(k, VX_REG_GLOBALVER, 0, REG_SZ, (const BYTE *)norm, (DWORD)((vx_wcslen(norm) + 1) * sizeof(WCHAR)));
        RegCloseKey(k);
    }
    if (!r) {
        logf(L"programs VistaExt runs are now told: %s (%s); programs with their own setting keep it", label, norm);
        /* programs patched on disk (file mode) may need versvx now */
        if (vxp_enabled() && (list = list_entries(VX_REG_PATCHED_LIST))) {
            for (p = list; *p; p += vx_wcslen(p) + 1) {
                WCHAR layer[600] = L"";
                vxp_stats st = { 0 };
                if (!vx_lookup_layer(p, layer, 600)) vxp_recommend(p, layer, 600);
                if (!(vxp_mode_for(p) & VXP_MEMORY))
                    vxp_process_file(p, vxp_flags_for_layer(layer) | VXP_QUIET, log_cb, NULL, &st);
            }
            HeapFree(GetProcessHeap(), 0, list);
        }
    }
    unlock();
    return (int)r;
}

static void set_reports(BOOL on)
{
    set_dword(L"Reports", on);
    logw(on ? L"automatic error reports are on" : L"automatic error reports are off");
}

/* "Open with VistaExt" (vxtray /run): sets the program up; the tray program
 * then starts it. Its files are changed with the rights of who asks, except
 * in folders only administrators can write to (Program Files), where the
 * service does it, as for every program installed there. */
static int open_with(HANDLE pipe, const WCHAR *given)
{
    WCHAR path[MAX_PATH];
    const root *r;
    BOOL setup;
    int code;
    if (!given[0] || given[1] != ':' || given[2] != '\\') return VXP_OPEN_NOT_PROGRAM;
    if (!ImpersonateNamedPipeClient(pipe)) return VXP_OPEN_FAILED;
    if (!vxp_full_path(given, path)) { RevertToSelf(); return VXP_OPEN_NOT_PROGRAM; }
    r = root_of(path);
    setup = is_setup(path);
    if (r && !r->local) RevertToSelf();
    code = vxp_open_with(path, setup);
    RevertToSelf();
    vxp_cache_flush();
    if (code == VXP_OPEN_READY) decided(L"%s: opened with VistaExt by the user%s", path, setup ? L" (a setup)" : L"");
    else if (code == VXP_OPEN_FAILED) logf(L"%s: could not be set up for \"Open with VistaExt\"", path);
    return code;
}

/* A setup that starts by itself and was only watched, but then stopped for
 * want of a DLL or function it loads later (Spotify's on Windows 7: Windows
 * 8's api-ms-win-core-winrt), or refused this Windows (refused; Microsoft's
 * own never: they choose by the real one what to install): from now on it
 * runs with VistaExt. As its user. */
BOOL set_up_after_all(const WCHAR *path, HANDLE user, BOOL refused)
{
    int code = VXP_OPEN_FAILED;
    if (!user || !vxp_enabled() || is_off(path, FALSE) || !ImpersonateLoggedOnUser(user)) return FALSE;
    if (!refused || !by_microsoft(path)) code = vxp_open_with(path, TRUE);
    RevertToSelf();
    vxp_cache_flush();
    if (code == VXP_OPEN_READY) decided(L"%s: %s; runs with VistaExt from now on", path,
                                           refused ? L"refused this Windows" : L"stopped because this Windows lacks something it loads");
    return code == VXP_OPEN_READY;
}

/* A program VistaExt did not know, and Windows could not start (events.c).
 * TRUE: it is set up now. */
BOOL set_up_failed(const WCHAR *path, HANDLE user)
{
    int r;
    if (!user || !vxp_enabled() || !auto_on() || !ImpersonateLoggedOnUser(user)) return FALSE;
    r = handle_single(path, L"Windows could not start it", FROM_NONE, FALSE);
    RevertToSelf();
    return r == 1;
}

/* One that starts by itself, but whose own DLL Windows' loader could not load
 * later. Never Microsoft's own, a game's or an anti-cheat's. */
BOOL set_up_by_loader(const WCHAR *path, HANDLE user)
{
    WCHAR dir[MAX_PATH];
    int code = VXP_OPEN_FAILED;
    if (!user || !vxp_enabled() || !auto_on() || is_off(path, FALSE) || system_place(path) || !ImpersonateLoggedOnUser(user)) return FALSE;
    file_dir(path, dir);
    if (!is_game_dir(dir, NULL) && !by_microsoft(path)) code = vxp_open_with(path, FALSE);
    RevertToSelf();
    vxp_cache_flush();
    if (code == VXP_OPEN_READY) decided(L"%s: a DLL it loads later needs what this Windows lacks; runs with VistaExt from now on", path);
    return code == VXP_OPEN_READY;
}

static void status_text(WCHAR *out, SIZE_T cch)
{
    WCHAR v[64] = L"", norm[40] = L"";
    const WCHAR *label = L"This Windows' own version";
    if (vx_global_version(v, 64)) valid_version(v, &label, norm, 40);
    DWORD su = vx_setting(L"Setups", 0);
    wsprintfW(out, L"enabled=%d\nversion=%s\nlabel=%s\nsetups=%d\nreports=%d\nrestart=%d\nwaiting=%d\n",
              vxp_enabled() ? 1 : 0, norm[0] ? norm : L"REAL", label, su ? 1 : 0, reports_on() ? 1 : 0, restart_needed() ? 1 : 0, list_count(VX_REG_LATER));
}

/* ---- the pipe: the tray icon, and programs about to start another ------------- */
static BOOL client_is_admin(HANDLE pipe)
{
    HANDLE tok = NULL;
    BYTE ubuf[256];
    TOKEN_GROUPS *g = NULL;
    DWORD got = 0, i;
    BOOL r = FALSE;
    SID_IDENTIFIER_AUTHORITY nt = { SECURITY_NT_AUTHORITY };
    PSID admins = NULL, system = NULL;
    if (!ImpersonateNamedPipeClient(pipe)) return FALSE;
    if (!OpenThreadToken(GetCurrentThread(), TOKEN_QUERY, TRUE, &tok)) tok = NULL;
    RevertToSelf();
    if (!tok) { logf(L"a change was asked for, but who asked could not be checked (error %u)", GetLastError()); return FALSE; }
    AllocateAndInitializeSid(&nt, 2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_ADMINS, 0, 0, 0, 0, 0, 0, &admins);
    AllocateAndInitializeSid(&nt, 1, SECURITY_LOCAL_SYSTEM_RID, 0, 0, 0, 0, 0, 0, 0, &system);
    /* an administrator, also while UAC runs their programs without the
     * rights (the group is then "deny only"): VistaExt's own switch, like a
     * driver's tray tool. The group list is as long as it is (a domain user
     * can be in hundreds): asked for its size first. */
    GetTokenInformation(tok, TokenGroups, NULL, 0, &got);
    if (admins && got && (g = HeapAlloc(GetProcessHeap(), 0, got)) && GetTokenInformation(tok, TokenGroups, g, got, &got))
        for (i = 0; i < g->GroupCount && !r; i++)
            if (EqualSid(g->Groups[i].Sid, admins) && (g->Groups[i].Attributes & (SE_GROUP_ENABLED | SE_GROUP_USE_FOR_DENY_ONLY)))
                r = TRUE;
    if (g) HeapFree(GetProcessHeap(), 0, g);
    if (!r && system && GetTokenInformation(tok, TokenUser, ubuf, sizeof(ubuf), &got)) r = EqualSid(((TOKEN_USER *)ubuf)->User.Sid, system);
    if (admins) FreeSid(admins);
    if (system) FreeSid(system);
    CloseHandle(tok);
    return r;
}

/* Is the program asking one VistaExt runs - registered for the in-memory
 * mode (also to be watched), or with a file of its folder patched? Only those
 * ask before a program they start (kernelvx, vxload, shellvx), so only those
 * may make the service set one up: anyone else could otherwise have any
 * program set up for every user of this PC. */
static BOOL client_is(HANDLE pipe, const WCHAR *copy, BOOL *itself, BOOL *told)
{
    ULONG pid = 0;
    HANDLE p;
    WCHAR img[MAX_PATH], dir[MAX_PATH], *list, *e;
    DWORD n = MAX_PATH;
    BOOL ok = FALSE;
    if (!GetNamedPipeClientProcessId(pipe, &pid) || !(p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)))
        return FALSE;
    if (QueryFullProcessImageNameW(p, 0, img, &n)) {
        GetLongPathNameW(img, img, MAX_PATH);
        ok = vxp_memory_registered(img);
        *told = ok && vxp_memory_setup(img);                   /* a setup that is told the version */
        *itself = *told && copy && vxp_same_setup(img, copy);
        if (!ok && (list = list_entries(VX_REG_PATCHED_LIST))) {
            SIZE_T dl;
            file_dir(img, dir);
            dl = vx_wcslen(dir);
            for (e = list; *e && !ok; e += vx_wcslen(e) + 1)
                ok = !vx_wcsnicmp(e, dir, dl) && e[dl] == '\\';
            HeapFree(GetProcessHeap(), 0, list);
        }
    }
    CloseHandle(p);
    return ok;
}

BOOL client_runs_with_vistaext(HANDLE pipe)
{
    BOOL itself = FALSE, told = FALSE;
    return client_is(pipe, NULL, &itself, &told);
}

static void handle_request(HANDLE pipe, WCHAR *req, WCHAR *rep, SIZE_T cch)
{
    WCHAR *arg = req;
    while (*arg && *arg != ' ') arg++;
    if (*arg) *arg++ = 0;
    if (!vx_wcsicmp(req, L"STATUS")) { status_text(rep, cch); return; }
    if (!vx_wcsicmp(req, L"PREPARE")) {
        /* "PREPARE [setup ]<path>": "setup" when the program asking was
         * registered as a setup program */
        int r = 0;
        BOOL from_setup = !vx_wcsnicmp(arg, L"setup ", 6), itself = FALSE, told = FALSE, ours;
        if (from_setup) arg += 6;
        ours = client_is(pipe, arg, &itself, &told);
        if (!ours && !client_is_admin(pipe)) {
            logf(L"%s: asked about by a program VistaExt does not run; not looked at", arg);
            wsprintfW(rep, L"0\n");
            return;
        }
        if (vxp_enabled() && auto_on() && ImpersonateNamedPipeClient(pipe)) {
            itself = itself || (told && nsis_uninstaller(arg));     /* (its file is opened as who asks) */
            r = handle_single(arg, from_setup ? L"started by a setup" : L"about to start",
                              itself ? FROM_ITSELF : from_setup ? FROM_SETUP : ours ? FROM_PROGRAM : FROM_NONE, TRUE);
            RevertToSelf();
        }
        wsprintfW(rep, L"%d\n", r);
        return;
    }
    if (!vx_wcsicmp(req, L"LOOK")) {
        if (vxp_enabled() && auto_on() && client_runs_with_vistaext(pipe)) early_look(TRUE);
        wsprintfW(rep, L"0\n");
        return;
    }
    if (reports_request(pipe, req, arg, rep, cch)) return;
    if (!vx_wcsicmp(req, L"ENABLE") || !vx_wcsicmp(req, L"DISABLE") || !vx_wcsicmp(req, L"SETVER") ||
        !vx_wcsicmp(req, L"SETUPS") || !vx_wcsicmp(req, L"REPORTS") || !vx_wcsicmp(req, L"OPENWITH")) {
        if (!client_is_admin(pipe)) { vx_wcscpyn(rep, L"error=only an administrator can change this\n", cch); return; }
        if (!vx_wcsicmp(req, L"OPENWITH")) { wsprintfW(rep, L"open=%d\n", open_with(pipe, arg)); return; }
        if (!vx_wcsicmp(req, L"REPORTS")) set_reports(arg[0] == '1');
        else if (!vx_wcsicmp(req, L"SETUPS")) {
            set_dword(L"Setups", arg[0] == '1');
            logf(arg[0] == '1' ? L"setup programs are told the chosen Windows version too"
                               : L"setup programs see the real Windows version unless they need VistaExt");
        } else if (!vx_wcsicmp(req, L"SETVER")) {
            int r = set_version(arg);
            if (r) { wsprintfW(rep, L"error=not a version VistaExt knows: %s\n", arg); return; }
        } else
            do_switch(!vx_wcsicmp(req, L"ENABLE"), FALSE);
        status_text(rep, cch);
        return;
    }
    vx_wcscpyn(rep, L"error=unknown request\n", cch);
}

/* the pipe is opened for overlapped I/O (so that the service can stop while
 * waiting for a client); each read and write waits for itself, 10 s at most */
static BOOL pipe_io(HANDLE h, void *buf, DWORD len, DWORD *done, BOOL write)
{
    OVERLAPPED ov;
    BOOL ok;
    vx_memset(&ov, 0, sizeof(ov));
    if (!(ov.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL))) return FALSE;
    ok = write ? WriteFile(h, buf, len, NULL, &ov) : ReadFile(h, buf, len, NULL, &ov);
    if (!ok && GetLastError() == ERROR_IO_PENDING) {
        if (WaitForSingleObject(ov.hEvent, 10000) != WAIT_OBJECT_0) CancelIo(h);
        ok = GetOverlappedResult(h, &ov, done, TRUE);
    } else if (ok) ok = GetOverlappedResult(h, &ov, done, TRUE);
    CloseHandle(ov.hEvent);
    return ok;
}

static volatile LONG g_clients;      /* requests being served (64 at most) */

static DWORD WINAPI pipe_client(LPVOID p)
{
    HANDLE h = p;
    WCHAR req[1024], rep[1024];
    DWORD got = 0, put;
    if (pipe_io(h, req, sizeof(req) - sizeof(WCHAR), &got, FALSE) && got >= sizeof(WCHAR)) {
        req[got / sizeof(WCHAR)] = 0;
        rep[0] = 0;
        handle_request(h, req, rep, 1024);
        log_close();
        /* the answer is thrown away when the pipe is disconnected, so the
         * client gets 10 s to read it and close its end (the read then ends);
         * FlushFileBuffers would wait for ever for one that never reads */
        if (pipe_io(h, rep, (DWORD)((vx_wcslen(rep) + 1) * sizeof(WCHAR)), &put, TRUE))
            pipe_io(h, req, sizeof(req), &got, FALSE);
    }
    DisconnectNamedPipe(h);
    CloseHandle(h);
    InterlockedDecrement(&g_clients);
    return 0;
}

/* Several instances wait for a client at the same time, so that programs
 * starting at the same moment (a browser's helpers) need not wait for the
 * next one to be made. */
#define LISTENING 4
typedef struct { HANDLE pipe; OVERLAPPED ov; BOOL waiting; } listener;

/* each request on its own thread: a switch takes a moment, and programs that
 * are starting must not wait behind it */
static void serve(HANDLE h)
{
    HANDLE th = NULL;
    if (InterlockedIncrement(&g_clients) <= 64) th = CreateThread(NULL, 0, pipe_client, h, 0, NULL);
    if (th) { CloseHandle(th); return; }
    DisconnectNamedPipe(h);
    CloseHandle(h);
    InterlockedDecrement(&g_clients);
}

/* a new instance, waiting; FALSE: none can be made now */
static BOOL listen_again(listener *l, SECURITY_ATTRIBUTES *sa, BOOL first)
{
    for (;;) {
        l->pipe = CreateNamedPipeW(PIPE_NAME, PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | (first ? FILE_FLAG_FIRST_PIPE_INSTANCE : 0),
                                   PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | 0x8 /* reject remote */,
                                   PIPE_UNLIMITED_INSTANCES, 2048, 2048, 0, sa);
        if (l->pipe == INVALID_HANDLE_VALUE) return FALSE;
        ResetEvent(l->ov.hEvent);
        if (!ConnectNamedPipe(l->pipe, &l->ov)) {
            DWORD e = GetLastError();
            if (e == ERROR_IO_PENDING) return l->waiting = TRUE;
            if (e != ERROR_PIPE_CONNECTED) { CloseHandle(l->pipe); return FALSE; }
        }
        serve(l->pipe);                              /* a client was there already */
        first = FALSE;
    }
}

static DWORD WINAPI pipe_server(LPVOID unused)
{
    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, FALSE };
    listener l[LISTENING];
    HANDLE hs[LISTENING + 1];
    BOOL first = TRUE, said = FALSE;
    DWORD w, x;
    int i;
    /* owned by SYSTEM (clients check that before they send anything, see
     * src/common/pipeclient.c); SYSTEM and administrators; any signed-in
     * user may ask (the requests check who is asking) */
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"O:SYD:(A;;GA;;;SY)(A;;GA;;;BA)(A;;GRGW;;;AU)", SDDL_REVISION_1,
                                                              &sa.lpSecurityDescriptor, NULL)) return 0;
    vx_memset(l, 0, sizeof(l));
    hs[LISTENING] = g_stop;
    for (i = 0; i < LISTENING; i++) if (!(hs[i] = l[i].ov.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL))) return 0;
    do {
        BOOL all = TRUE;
        for (i = 0; i < LISTENING; i++) {
            if (l[i].waiting) continue;
            /* the first instance must be the first of that name: one that is
             * there already is not VistaExt's (the clients refuse it anyway) */
            if (listen_again(&l[i], &sa, first)) { first = FALSE; continue; }
            ResetEvent(hs[i]);
            all = FALSE;
            if (first) {
                if (!said) logf(L"another program holds VistaExt's pipe name (error %u); tried again every second", GetLastError());
                said = TRUE;
                break;
            }
        }
        w = WaitForMultipleObjects(LISTENING + 1, hs, FALSE, all ? INFINITE : 1000);
        if (w < WAIT_OBJECT_0 + LISTENING) {
            i = (int)(w - WAIT_OBJECT_0);
            ResetEvent(hs[i]);
            l[i].waiting = FALSE;
            if (GetOverlappedResult(l[i].pipe, &l[i].ov, &x, FALSE)) serve(l[i].pipe);
            else CloseHandle(l[i].pipe);
        }
    } while (w != WAIT_OBJECT_0 + LISTENING && w != WAIT_FAILED);
    for (i = 0; i < LISTENING; i++) {
        if (l[i].waiting) {
            CancelIo(l[i].pipe);
            GetOverlappedResult(l[i].pipe, &l[i].ov, &x, TRUE);
            CloseHandle(l[i].pipe);
        }
        CloseHandle(hs[i]);
    }
    LocalFree(sa.lpSecurityDescriptor);
    return 0;
}

/* ---- service plumbing ----------------------------------------------------- */
#define STOP_HINT 30000        /* at least one sign of life in this time while stopping */

static void report(DWORD state)
{
    static volatile LONG step;
    BOOL pending = state == SERVICE_START_PENDING || state == SERVICE_STOP_PENDING;
    g_ss.dwCheckPoint = pending ? (DWORD)InterlockedIncrement(&step) : 0;
    g_ss.dwWaitHint = pending ? STOP_HINT : 0;
    g_ss.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
    g_ss.dwCurrentState = state;
    g_ss.dwControlsAccepted = state == SERVICE_RUNNING ? SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN |
                                                         SERVICE_ACCEPT_SESSIONCHANGE : 0;
    SetServiceStatus(g_ssh, &g_ss);
}

static DWORD WINAPI handler(DWORD ctl, DWORD type, LPVOID data, LPVOID ctx)
{
    if (ctl == SERVICE_CONTROL_STOP || ctl == SERVICE_CONTROL_SHUTDOWN) {
        report(SERVICE_STOP_PENDING);
        SetEvent(g_stop);
    }
    if (ctl == SERVICE_CONTROL_SESSIONCHANGE && type == WTS_SESSION_LOGON && g_logon) SetEvent(g_logon);
    if (ctl == SERVICE_CONTROL_INTERROGATE) SetServiceStatus(g_ssh, &g_ss);
    return NO_ERROR;
}

static void init_common(void)
{
    WCHAR d[MAX_PATH];
    InitializeCriticalSection(&g_cs);
    InitializeCriticalSection(&g_logcs);
    if (!vx_shared_folder(VX_FOLDER_PROGRAMDATA, d)) GetWindowsDirectoryW(d, MAX_PATH);
    vx_wcscatn(d, L"\\VistaExt", MAX_PATH);
    CreateDirectoryW(d, NULL);
    vx_wcscpyn(g_logpath, d, MAX_PATH);
    /* msifix keeps its packages here, in a folder of their own for each user:
     * made by the service, so that no user owns the folder itself */
    vx_wcscatn(d, L"\\Packages", MAX_PATH);
    CreateDirectoryW(d, NULL);
    vx_wcscatn(g_logpath, L"\\VistaExt.log", MAX_PATH);
    find_roots();
}

static void WINAPI svc_main(DWORD argc, LPWSTR *argv)
{
    HANDLE th[64], hs[2];
    int nth = 0, i;
    /* HKEY_CURRENT_USER is the user the service works for at the moment, not
     * the first one it was asked for (their own settings count) */
    RegDisablePredefinedCache();
    g_ssh = RegisterServiceCtrlHandlerExW(SVC_NAME, handler, NULL);
    if (!g_ssh) return;
    report(SERVICE_START_PENDING);
    g_stop = CreateEventW(NULL, TRUE, FALSE, NULL);
    g_work = CreateEventW(NULL, FALSE, FALSE, NULL);
    g_logon = CreateEventW(NULL, FALSE, FALSE, NULL);
    init_common();
    report(SERVICE_RUNNING);
    logf(L"service started (VistaExt is %s)", vxp_enabled() ? L"on" : L"off");
    reconcile();                                    /* finish an interrupted switch */
    review_if_due();                                /* after an update: this version's rules */
    lock();
    vxp_cleanup_missing(log_cb, NULL);              /* programs removed while it was not running */
    unlock();
    reports_start();
    if ((th[nth] = CreateThread(NULL, 0, pipe_server, NULL, 0, NULL))) nth++;
    if ((th[nth] = CreateThread(NULL, 0, event_watch, NULL, 0, NULL))) nth++;   /* diagnostics */
    find_session_roots();                           /* signed-in users' real folders */
    watch_new(th, &nth, 62);
    if ((th[nth] = CreateThread(NULL, 0, worker, NULL, 0, NULL))) nth++;
    hs[0] = g_stop; hs[1] = g_logon;
    /* a user signed in: their real folders (a new profile, a moved Downloads) */
    while (WaitForMultipleObjects(2, hs, FALSE, INFINITE) == WAIT_OBJECT_0 + 1) {
        find_session_roots();
        watch_new(th, &nth, 63);
    }
    /* a program being changed is finished first, however long a slow disk
     * takes; everything else stops at once */
    for (i = 0; nth && i < 20 && WaitForMultipleObjects(nth, th, TRUE, STOP_HINT / 3) == WAIT_TIMEOUT; i++)
        report(SERVICE_STOP_PENDING);
    logw(L"service stopped");
    report(SERVICE_STOPPED);
}

static int install_service(BOOL on)
{
    SC_HANDLE m = OpenSCManagerW(NULL, NULL, SC_MANAGER_ALL_ACCESS), s;
    WCHAR exe[MAX_PATH + 2], cmd[MAX_PATH + 32];
    SERVICE_STATUS st;
    DWORD err;
    if (!m) { con_print(L"Cannot open the service manager (error %u). Run as administrator.\r\n", GetLastError()); return 2; }
    if (!on) {
        if ((s = OpenServiceW(m, SVC_NAME, SERVICE_ALL_ACCESS))) {
            int i;
            ControlService(s, SERVICE_CONTROL_STOP, &st);
            for (i = 0; i < 60 && QueryServiceStatus(s, &st) && st.dwCurrentState != SERVICE_STOPPED; i++) Sleep(500);
            DeleteService(s);
            CloseServiceHandle(s);
        }
        CloseServiceHandle(m);
        con_print(L"The VistaExt service is removed.\r\n");
        return 0;
    }
    GetModuleFileNameW(NULL, exe, MAX_PATH);
    wsprintfW(cmd, L"\"%s\" /service", exe);
    s = CreateServiceW(m, SVC_NAME, L"VistaExt service", SERVICE_ALL_ACCESS, SERVICE_WIN32_OWN_PROCESS,
                       SERVICE_AUTO_START, SERVICE_ERROR_NORMAL, cmd, NULL, NULL, NULL, NULL, NULL);
    if (!s && GetLastError() == ERROR_SERVICE_EXISTS && (s = OpenServiceW(m, SVC_NAME, SERVICE_ALL_ACCESS)))
        ChangeServiceConfigW(s, SERVICE_NO_CHANGE, SERVICE_AUTO_START, SERVICE_NO_CHANGE, cmd, NULL, NULL, NULL, NULL, NULL,
                             L"VistaExt service");          /* (an earlier version's path or name) */
    if (!s) {
        err = GetLastError();
        con_print(err == ERROR_SERVICE_MARKED_FOR_DELETE
                      ? L"The old VistaExt service is still being removed. Close the Services window, restart Windows and install again.\r\n"
                      : L"The VistaExt service could not be created (error %u).\r\n", err);
        CloseServiceHandle(m);
        return 2;
    }
    {
        SERVICE_DESCRIPTIONW d = { L"Makes newly installed and updated programs run on this Windows (VistaExt)." };
        /* NOT a delayed start: programs started right after signing in need
         * it (a setup's helpers are looked at before they start; the tray
         * icon's switch; programs installed in the first minutes), and its
         * own start is small (measured: running in 10-70 ms, 4 MB, no work
         * until something changes). Turned off explicitly, for an update
         * over a build that had it on. */
        SERVICE_DELAYED_AUTO_START_INFO dl = { FALSE };
        ChangeServiceConfig2W(s, SERVICE_CONFIG_DESCRIPTION, &d);
        ChangeServiceConfig2W(s, SERVICE_CONFIG_DELAYED_AUTO_START_INFO, &dl);
    }
    {
        /* After a crash: started again after 10 s, then after a minute, then
         * not any more that day - a file that makes it crash is met again at
         * each start. (The last action repeats: so it must be "none".) */
        SC_ACTION again[3] = { { SC_ACTION_RESTART, 10000 }, { SC_ACTION_RESTART, 60000 }, { SC_ACTION_NONE, 0 } };
        SERVICE_FAILURE_ACTIONSW fa = { 24 * 3600, NULL, NULL, 3, again };
        ChangeServiceConfig2W(s, SERVICE_CONFIG_FAILURE_ACTIONS, &fa);
    }
    err = StartServiceW(s, 0, NULL) ? 0 : GetLastError();
    CloseServiceHandle(s);
    CloseServiceHandle(m);
    if (err && err != ERROR_SERVICE_ALREADY_RUNNING) {
        con_print(L"The VistaExt service is installed but did not start (error %u). Restart Windows.\r\n", err);
        return 3;
    }
    con_print(L"The VistaExt service is installed and running.\r\n");
    return 0;
}

static BOOL is_elevated(void)
{
    SID_IDENTIFIER_AUTHORITY nt = { SECURITY_NT_AUTHORITY };
    PSID admins = NULL;
    BOOL r = FALSE;
    if (AllocateAndInitializeSid(&nt, 2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_ADMINS, 0, 0, 0, 0, 0, 0, &admins)) {
        if (!CheckTokenMembership(NULL, admins, &r)) r = FALSE;
        FreeSid(admins);
    }
    return r;
}

static int print_status(void)
{
    WCHAR st[512];
    status_text(st, 512);
    con_write(st);
    return 0;
}

/* ---- removing VistaExt (vxauto /remove, run by uninstall.cmd) ------------------
 * In this order, so that it can stop without harm and be run again:
 *  1. the service stops (it would make the programs compatible again);
 *  2. every program VistaExt changed is put back. If one cannot be (it is
 *     running), nothing is removed: those programs need VistaExt's DLLs;
 *  3. the Explorer entries, the shortcuts, VistaExt's running windows, its
 *     settings (also those of every user signed in now);
 *  4. the files installed.txt lists, but only those that are still
 *     VistaExt's (marker): one that Windows Update has replaced since stays;
 *  5. logs and tools. This program and uninstall.cmd are deleted by
 *     uninstall.cmd, when this one has ended.
 * Files still in use stay for another run after a restart, and so do
 * installed.txt, this program and uninstall.cmd. The setup program reads the
 * lines printed here (src/setup/vxsetup.c: log_line, delete_logged_at_restart).
 * Returns 0: removed; 3: some files are in use; 1: nothing removed. */
static BOOL gone(const WCHAR *p)                      /* deletes a file; TRUE if it is not there (any more) */
{
    if (DeleteFileW(p) || GetFileAttributesW(p) == INVALID_FILE_ATTRIBUTES) return TRUE;
    SetFileAttributesW(p, FILE_ATTRIBUTE_NORMAL);     /* (read-only) */
    return DeleteFileW(p);
}

static int remove_file(const WCHAR *p)
{
    if (gone(p)) return 0;
    con_print(L"  still in use: %s\r\n", p);
    return 1;
}

static void join(WCHAR *out, const WCHAR *dir, const WCHAR *name)      /* out: MAX_PATH + 40 */
{
    vx_wcscpyn(out, dir, MAX_PATH + 40);
    vx_wcscatn(out, L"\\", MAX_PATH + 40);
    vx_wcscatn(out, name, MAX_PATH + 40);
}

/* dir's files of that pattern; with <all>, also its folders and dir itself
 * (a link is deleted, never followed) */
static int remove_in(const WCHAR *dir, const WCHAR *pattern, BOOL all)
{
    WCHAR *f = HeapAlloc(GetProcessHeap(), 0, (MAX_PATH + 40) * sizeof(WCHAR));
    WIN32_FIND_DATAW fd;
    HANDLE h;
    int left = 0;
    if (!f) return 1;
    join(f, dir, pattern);
    if ((h = FindFirstFileW(f, &fd)) != INVALID_HANDLE_VALUE) {
        do {
            if (!vx_wcsicmp(fd.cFileName, L".") || !vx_wcsicmp(fd.cFileName, L"..")) continue;
            join(f, dir, fd.cFileName);
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) left += remove_file(f);
            else if (!all) continue;
            else if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) RemoveDirectoryW(f);
            else left += remove_in(f, L"*", TRUE);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    if (all) RemoveDirectoryW(dir);
    HeapFree(GetProcessHeap(), 0, f);
    return left;
}

/* ends VistaExt's own windows, in every session: a program of one of these
 * names that runs from VistaExt's or Windows' folder */
static void end_windows(const WCHAR *vx)
{
    static const WCHAR *const names[] = { L"vxtray.exe", L"vxcenter.exe", L"vxwatch.exe" };
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0), p;
    PROCESSENTRY32W pe;
    WCHAR win[MAX_PATH], path[MAX_PATH];
    HWND tray;
    unsigned i;
    if (snap == INVALID_HANDLE_VALUE) return;
    GetWindowsDirectoryW(win, MAX_PATH);
    /* the tray program is asked first (this session's; others cannot be):
     * killed, it leaves its icon in the notification area */
    if ((tray = FindWindowW(L"VistaExtTray", NULL))) {
        PostMessageW(tray, WM_CLOSE, 0, 0);
        for (i = 0; i < 30 && IsWindow(tray); i++) Sleep(100);
    }
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) do {
        DWORD n = MAX_PATH;
        for (i = 0; i < sizeof(names) / sizeof(names[0]) && vx_wcsicmp(pe.szExeFile, names[i]); i++) ;
        if (i == sizeof(names) / sizeof(names[0])) continue;
        if (!(p = OpenProcess(PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, pe.th32ProcessID))) continue;
        if (QueryFullProcessImageNameW(p, 0, path, &n)) {
            GetLongPathNameW(path, path, MAX_PATH);    /* (started through a short path, C:\PROGRA~1) */
            if ((under(path, vx) || under(path, win)) && TerminateProcess(p, 1))
                WaitForSingleObject(p, 5000);          /* its file can be deleted only then */
        }
        CloseHandle(p);
    } while (Process32NextW(snap, &pe));
    CloseHandle(snap);
}

static void run_and_wait(WCHAR *cmd)
{
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    vx_memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    if (!CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) return;
    CloseHandle(pi.hThread);
    WaitForSingleObject(pi.hProcess, 60000);
    CloseHandle(pi.hProcess);
}

static void remove_settings(void)
{
    static const WCHAR uninst[] = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall";
    WCHAR sid[200];
    HKEY k;
    DWORD i, n;
    if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_SET_VALUE | VX_REG_VIEW, &k)) {
        RegDeleteValueW(k, L"VistaExt");
        RegCloseKey(k);
    }
    if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE", 0, KEY_ALL_ACCESS | VX_REG_VIEW, &k)) {
        RegDeleteTreeW(k, L"VistaExt");
        RegCloseKey(k);
    }
    if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, uninst, 0, KEY_ALL_ACCESS | VX_REG_VIEW, &k)) {
        RegDeleteTreeW(k, L"VistaExt");
        RegCloseKey(k);
    }
    for (i = 0; n = 200, !RegEnumKeyExW(HKEY_USERS, i, sid, &n, NULL, NULL, NULL, NULL); i++) {
        if (RegOpenKeyExW(HKEY_USERS, sid, 0, DELETE | KEY_READ | KEY_SET_VALUE, &k)) continue;
        RegDeleteTreeW(k, L"Software\\VistaExt");
        RegCloseKey(k);
    }
}

/* VistaExt.log, and each user's crash logs (AppData\Local\VistaExt) */
static void remove_logs(void)
{
    WCHAR d[MAX_PATH + 40], f[MAX_PATH + 40], users[MAX_PATH];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    PWSTR up = NULL;
    if (vx_shared_folder(VX_FOLDER_PROGRAMDATA, users)) {
        join(d, users, L"VistaExt");
        join(f, d, L"VistaExt.log"); gone(f);
        join(f, d, L"auto.log"); gone(f);             /* (an earlier version's) */
        join(f, d, L"Packages"); RemoveDirectoryW(f); /* empty unless msifix kept a package: Windows needs those for repairs */
    }
    if (SHGetKnownFolderPath(&FOLDERID_UserProfiles, 0, NULL, &up)) return;
    vx_wcscpyn(users, up, MAX_PATH);
    CoTaskMemFree(up);
    join(f, users, L"*");
    if ((h = FindFirstFileW(f, &fd)) == INVALID_HANDLE_VALUE) return;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ||
            fd.cFileName[0] == '.' || vx_wcslen(users) + vx_wcslen(fd.cFileName) > MAX_PATH - 40) continue;
        join(d, users, fd.cFileName);
        vx_wcscatn(d, L"\\AppData\\Local\\VistaExt", MAX_PATH + 40);
        if (GetFileAttributesW(d) == INVALID_FILE_ATTRIBUTES || is_link(d)) continue;
        join(f, d, L"crashes.log"); gone(f);
        join(f, d, L"crash-details.log"); gone(f);
        RemoveDirectoryW(d);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

static int remove_all(void)
{
    static const WCHAR *const tools[] = { L"vxcenter.exe", L"vxpatch.exe", L"msifix.exe", L"vxtray.exe", L"vxrun.exe", L"vxrunc.exe", L"vx-webview2-setup.cmd",
                                          L"vx-diagnostics.cmd", L"README.txt", L"installed.new" };
    static const WCHAR *const sys[] = { L"System32", L"SysWOW64", L"System32\\VistaExt.off", L"SysWOW64\\VistaExt.off" };
    WCHAR vx[MAX_PATH], win[MAX_PATH], f[MAX_PATH + 40], cmd[MAX_PATH + 60], *list, *p;
    SC_HANDLE m, s = NULL;
    int failed, n, left = 0;
    unsigned i;
    if (!is_elevated()) {
        con_print(L"Please right-click uninstall.cmd and choose \"Run as administrator\".\r\n");
        return 1;
    }
    tool_dir(vx);
    GetWindowsDirectoryW(win, MAX_PATH);
    if ((m = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT))) {
        if ((s = OpenServiceW(m, SVC_NAME, SERVICE_QUERY_STATUS))) CloseServiceHandle(s);
        CloseServiceHandle(m);
    }
    install_service(FALSE);
    vxp_work_begin(INFINITE);
    n = vxp_restore_all(con_log, NULL, &failed);
    vxp_work_end();
    con_print(L"%d program(s) put back.\r\n", n);
    if (failed) {
        con_print(L"\r\n%d program(s) could not be put back because they are running.\r\n"
                  L"Close them (or restart Windows) and run uninstall.cmd again.\r\n"
                  L"Nothing has been removed.\r\n", failed);
        if (s) install_service(TRUE);
        return 1;
    }
    wsprintfW(cmd, L"\"%s\\vxcenter.exe\" /unregister", vx);
    run_and_wait(cmd);
    end_windows(vx);
    remove_settings();

    if ((list = installed_list())) {
        for (p = list; *p; p += vx_wcslen(p) + 1) {
            off_name(p, f);                            /* switched off: it waits there */
            left += remove_file(f);
            if (GetFileAttributesW(p) == INVALID_FILE_ATTRIBUTES) continue;
            if (has_marker(p)) left += remove_file(p);
            else con_print(L"  kept, replaced by Windows since: %s\r\n", p);
        }
        HeapFree(GetProcessHeap(), 0, list);
    }
    /* old copies an update set aside because they were in use */
    remove_in(vx, L"*.vxold*", FALSE);
    for (i = 0; i < sizeof(sys) / sizeof(sys[0]); i++) {
        join(f, win, sys[i]);
        remove_in(f, L"*.vxold*", FALSE);
        if (i >= 2) RemoveDirectoryW(f);               /* VistaExt.off, once empty */
    }
    remove_logs();
    join(f, vx, L"WebView2");                          /* the patched copy vx-webview2-setup made */
    if (GetFileAttributesW(f) != INVALID_FILE_ATTRIBUTES && !is_link(f)) remove_in(f, L"*", TRUE);
    for (i = 0; i < sizeof(tools) / sizeof(tools[0]); i++) { join(f, vx, tools[i]); remove_file(f); }
    join(f, vx, L"VistaExtSetup.exe");                 /* (it may be what runs this: it deletes itself then) */
    gone(f);
    if (left) {
        con_print(L"%d file(s) are in use. Restart Windows and run uninstall.cmd again.\r\n", left);
        return 3;
    }
    join(f, vx, L"installed.txt");
    gone(f);
    con_print(L"VistaExt has been removed.\r\n");
    return 0;
}

int wmain(int argc, WCHAR **argv)
{
    BOOL pause = argc > 2 && !vx_wcsicmp(argv[argc - 1], L"/pause");
    int r = 2;
    if (argc > 1 && !vx_wcsicmp(argv[1], L"/service")) {
        SERVICE_TABLE_ENTRYW t[] = { { SVC_NAME, svc_main }, { NULL, NULL } };
        return StartServiceCtrlDispatcherW(t) ? 0 : 1;
    }
    if (argc > 1 && !vx_wcsicmp(argv[1], L"/install")) return install_service(TRUE);
    if (argc > 1 && !vx_wcsicmp(argv[1], L"/uninstall")) return install_service(FALSE);
    if (argc > 1 && !vx_wcsicmp(argv[1], L"/remove")) return remove_all();
    if (argc > 1 && !vx_wcsicmp(argv[1], L"/status")) { init_common(); return print_status(); }
    if (argc > 2 && !vx_wcsicmp(argv[1], L"/pipe")) {
        /* a request to the running service, as the tray icon sends it */
        WCHAR req[1024] = L"", rep[1024];
        for (r = 2; r < argc; r++) {
            if (r > 2) vx_wcscatn(req, L" ", 1024);
            vx_wcscatn(req, argv[r], 1024);
        }
        /* a switch can take minutes (every program VistaExt changed) */
        if (!vx_pipe_call(req, rep, 1024, 600000, TRUE)) {
            con_print(L"error=the service did not answer (error %u)\r\n", GetLastError());
            return 1;
        }
        con_write(rep);
        return vx_wcsnicmp(rep, L"error=", 6) ? 0 : 1;
    }
    if (argc > 1 && !vx_wcsicmp(argv[1], L"/tidy")) {
        int later;
        if (!is_elevated()) { con_print(L"This needs administrator rights.\r\n"); r = 5; goto out; }
        g_stop = NULL;
        init_common();
        later = tidy();
        if (later) con_print(L"%d old file(s) are in use: deleted when Windows restarts.\r\n", later);
        r = 0;
        goto out;
    }
    if (argc > 1 && !vx_wcsicmp(argv[1], L"/diagdir")) {
        /* the diagnostics folder (diag.h): its path; "/diagdir report" also
         * makes a new report-<date>-<time> folder in it and prints that */
        WCHAR d[MAX_PATH], rd[MAX_PATH + 40];
        SYSTEMTIME st;
        if (!is_elevated() || !vx_diag_dir(d)) { con_print(L"The diagnostics folder needs administrator rights.\r\n"); r = 5; goto out; }
        if (argc > 2 && !vx_wcsicmp(argv[2], L"report")) {
            GetLocalTime(&st);
            wsprintfW(rd, L"%s\\report-%04u%02u%02u-%02u%02u%02u", d, st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
            if (!CreateDirectoryW(rd, NULL) && GetLastError() != ERROR_ALREADY_EXISTS) { r = 2; goto out; }
            con_print(L"%s\r\n", rd);
        } else con_print(L"%s\r\n", d);
        r = 0;
        goto out;
    }
    if (argc > 2 && !vx_wcsicmp(argv[1], L"/report")) {
        g_stop = NULL;
        init_common();
        r = diag_report(argv[2]);
        goto out;
    }
    if (argc > 1 && !vx_wcsicmp(argv[1], L"/review")) {
        if (!is_elevated()) { con_print(L"This needs administrator rights.\r\n"); r = 5; goto out; }
        g_stop = NULL;
        init_common();
        r = review() ? 3 : 0;
        con_print(r ? L"Some programs are in use: they are looked at again when the service starts.\r\n"
                    : L"Programs set up earlier were looked at again (log: %s).\r\n", g_logpath);
        goto out;
    }
    if (argc > 1 && (!vx_wcsicmp(argv[1], L"/enable") || !vx_wcsicmp(argv[1], L"/disable") ||
                     !vx_wcsicmp(argv[1], L"/setver") || !vx_wcsicmp(argv[1], L"/scan") || !vx_wcsicmp(argv[1], L"/prepare") ||
                     !vx_wcsicmp(argv[1], L"/setups") || !vx_wcsicmp(argv[1], L"/reports"))) {
        if (!is_elevated()) {
            con_print(L"This needs administrator rights: run it from an administrator command prompt.\r\n");
            r = 5;
            goto out;
        }
        g_stop = NULL;
        init_common();
        if (!vx_wcsicmp(argv[1], L"/scan")) {
            con_print(L"Making installed programs compatible (log: %s) ...\r\n", g_logpath);
            scan_all();
            r = 0;
        } else if (!vx_wcsicmp(argv[1], L"/setver")) {
            if (argc < 3 || set_version(argv[2])) {
                con_print(L"usage: vxauto /setver WIN7|WIN8|WIN81|WIN10|WIN11|REAL|VER:<major>.<minor>.<build>[.<sp>]\r\n");
                r = 2;
            } else r = print_status();
        } else if (!vx_wcsicmp(argv[1], L"/setups")) {
            set_dword(L"Setups", argc > 2 && argv[2][0] == '1');
            logf(argc > 2 && argv[2][0] == '1' ? L"setup programs are told the chosen Windows version too"
                                               : L"setup programs see the real Windows version unless they need VistaExt");
            r = print_status();
        } else if (!vx_wcsicmp(argv[1], L"/reports")) {
            set_reports(argc > 2 && argv[2][0] == '1');
            r = print_status();
        } else if (!vx_wcsicmp(argv[1], L"/prepare")) {
            r = argc > 2 ? handle_single(argv[2], L"asked from the command line", FROM_NONE, FALSE) : -1;
            con_print(L"%d\r\n", r);
            r = r < 0 ? 1 : 0;
        } else {
            BOOL on = !vx_wcsicmp(argv[1], L"/enable");
            BOOL restart;
            con_print(on ? L"Switching VistaExt on...\r\n" : L"Switching VistaExt off...\r\n");
            restart = do_switch(on, FALSE);
            con_print(on ? L"VistaExt is on.\r\n" : L"VistaExt is off: Windows works as it does without VistaExt. "
                                                    L"Programs that are running keep it until they are closed.\r\n");
            if (restart) con_print(L"Restart Windows to finish (some files were in use).\r\n");
            con_print(L"Log: %s\r\n", g_logpath);
            r = restart ? 3 : 0;
        }
        goto out;
    }
    con_print(L"usage: vxauto /install | /uninstall | /scan | /enable | /disable | /status | /setver <version>\r\n");
out:
    if (pause) {
        HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
        WCHAR c;
        DWORD n;
        con_print(L"\r\nPress Enter to close this window.\r\n");
        ReadConsoleW(in, &c, 1, &n, NULL);
    }
    return r;
}
