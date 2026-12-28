/* watch.c - the folders where programs appear: they are watched, what changed is
 * queued, and looked at when it is quiet (programs.c). */
#include "vxauto_int.h"
#include "../common/thisversion.h"
#include "../common/change.h"

#define QUIET_MS 20000
#define EARLY_MS 3000         /* an early look at the new programs (early_look) */
#define EARLY_TRIES 5
#define LOOSE_MS 2000         /* a single file: written completely 2 s ago */
#define GONE_MS 30000         /* removed, and not back after 30 s (an update replacing it) */
/* lists grow as needed; these limits only stop a runaway (each is logged) */
#define MAXPEND 4096
#define MAXFILES 4096
#define WATCH_GROUP 63        /* folders per watcher thread (WaitForMultipleObjects: 64 handles) */

static CRITICAL_SECTION g_cs;

/* looks: early looks so far, the last one at the change of "looked"; saved:
 * hash of the settings it saved, 0 for none */
typedef struct { WCHAR dir[MAX_PATH]; DWORD last; int tries, looks; DWORD looked, saved; } pending;
static pending *g_pend;
static int g_npend, g_cpend;
static int g_nwatched;

/* single files: new ones to look at, removed ones to forget */
typedef struct { WCHAR path[MAX_PATH]; DWORD last; BOOL gone; int tries; const root *r; } pfile;
static pfile *g_files;
static int g_nfiles, g_cfiles;

HANDLE g_work;         /* something was queued (auto-reset) */

void watch_init(void)
{
    InitializeCriticalSection(&g_cs);
    g_work = CreateEventW(NULL, FALSE, FALSE, NULL);
}

/* make room for one more item in a growable list (under g_cs); FALSE at the limit */
BOOL grow(void **list, int n, int *cap, SIZE_T item, int limit, const WCHAR *what)
{
    void *nl;
    int nc;
    if (n < *cap) return TRUE;
    if (n >= limit) {
        static LONG said;
        if (!InterlockedExchange(&said, 1)) {
            set_dword(L"AutoScanned", 0);          /* (scan_if_due looks at every program again; once in the service's life) */
            logf(L"more than %d %s waiting at once; the rest are looked at when the service starts next", limit, what);
        }
        return FALSE;
    }
    nc = *cap ? *cap * 2 : 32;
    nl = *list ? HeapReAlloc(GetProcessHeap(), 0, *list, nc * item) : HeapAlloc(GetProcessHeap(), 0, nc * item);
    if (!nl) return FALSE;
    *list = nl;
    *cap = nc;
    return TRUE;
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
    SetEvent(g_work);
}

static void queue(const WCHAR *dir) { queue_at(dir, GetTickCount(), 0); }

/* ---- folders that changed a lot at once ------------------------------------- */
static ULONGLONG ft_number(const FILETIME *t) { return ((ULONGLONG)t->dwHighDateTime << 32) | t->dwLowDateTime; }

/* Calls fn for each program folder of a root: <root>\<name>, and those in
 * AppData\Local\Programs and Program Files\VistaExt Apps. Ends when the service stops. */
typedef void (*folder_fn)(const WCHAR *app, const WIN32_FIND_DATAW *fd, void *ctx);
static void each_program_folder(const root *r, const WCHAR *sub, folder_fn fn, void *ctx)
{
    WCHAR pat[MAX_PATH], rel[MAX_PATH], app[MAX_PATH];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    vx_wcscpyn(pat, r->path, MAX_PATH);
    vx_wcscatn(pat, L"\\", MAX_PATH);
    vx_wcscatn(pat, sub, MAX_PATH);
    vx_wcscatn(pat, L"*", MAX_PATH);
    if ((h = FindFirstFileW(pat, &fd)) == INVALID_HANDLE_VALUE) return;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == '.' ||
            (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) continue;
        if (!*sub && r->local && !vx_wcsicmp(fd.cFileName, L"Programs")) each_program_folder(r, L"Programs\\", fn, ctx);
        else if (!*sub && !r->local && !vx_wcsicmp(fd.cFileName, PACKAGES)) each_program_folder(r, PACKAGES L"\\", fn, ctx);
        else if (probe_rel(rel, sub, fd.cFileName) && app_folder(r, rel, app)) fn(app, &fd, ctx);
    } while (!stopping() && FindNextFileW(h, &fd));
    FindClose(h);
}

/* Too many changes at once (a big install): Windows says only "overflow",
 * not what changed. Every program folder of this root that was created or
 * changed in the last hour is checked instead. */
typedef struct { ULONGLONG since; int n; } recents;
static void queue_if_recent(const WCHAR *app, const WIN32_FIND_DATAW *fd, void *ctx)
{
    recents *c = ctx;
    if (ft_number(&fd->ftCreationTime) <= c->since && ft_number(&fd->ftLastWriteTime) <= c->since) return;
    queue(app);
    c->n++;
}

static void queue_recent(const root *r)
{
    recents c = { 0, 0 };
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    c.since = ft_number(&now) - 3600ULL * 10000000ULL;
    each_program_folder(r, L"", queue_if_recent, &c);
    logf(L"many changes at once in %s; %d recently changed folder(s) will be checked", r->path, c.n);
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
    static const WCHAR *pl[] = { L"Temp\\", L"Microsoft\\Windows\\Temporary Internet Files\\", L"Microsoft\\Windows\\INetCache\\" };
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
    if (!got) {
        if (!r->loose) queue_recent(r);
        else {
            WCHAR pat[MAX_PATH];
            WIN32_FIND_DATAW fd;
            HANDLE h;
            vx_wcscpyn(pat, r->path, MAX_PATH);
            vx_wcscatn(pat, L"\\*.exe", MAX_PATH);
            if ((h = FindFirstFileW(pat, &fd)) != INVALID_HANDLE_VALUE) {
                do {
                    WCHAR full[MAX_PATH];
                    if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
                    vx_wcscpyn(full, r->path, MAX_PATH);
                    vx_wcscatn(full, L"\\", MAX_PATH);
                    vx_wcscatn(full, fd.cFileName, MAX_PATH);
                    if (auto_on()) vxp_arrive(full, TRUE);
                    queue_file(full, r, FALSE);
                } while (FindNextFileW(h, &fd));
                FindClose(h);
            }
        }
        return;
    }                 /* overflow */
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
            if (removed) {
                vxp_arrive(full, FALSE);
                queue_file(full, r, TRUE);                        /* uninstalled? */
            } else if (r->loose || loose_place(r, rel)) {
                if (!vx_wcsnicmp(rel + n - 4, L".exe", 4)) {
                    /* Downloads, Desktop: it may be started before it is looked
                     * at; vxrun then has it looked at first (register.c) */
                    if (r->loose && auto_on()) vxp_arrive(full, TRUE);
                    queue_file(full, r, FALSE);
                }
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
    for (i = 0; i < n; i++) {
        DWORD x;
        CancelIo(rs[i]->dir);
        GetOverlappedResult(rs[i]->dir, &rs[i]->ov, &x, TRUE);
        watch_end(rs[i]);
    }
    return 0;
}

/* watch the folders added since the last call (a thread per 63) */
void watch_new(HANDLE *th, int *nth, int maxth)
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

static void scan_folder(const WCHAR *app, const WIN32_FIND_DATAW *fd, void *ctx)
{
    DWORD none = 0;
    make_compatible(app, FALSE, &none);
}

/* every program folder in every root (first start, and /scan) */
void scan_all(void)
{
    int i;
    logw(L"scanning installed programs");
    for (i = 0; i < g_nroots && !stopping(); i++) {
        WCHAR pat[MAX_PATH], file[MAX_PATH];
        WIN32_FIND_DATAW fd;
        HANDLE h;
        if (!g_roots[i]->loose) { each_program_folder(g_roots[i], L"", scan_folder, NULL); continue; }
        vx_wcscpyn(pat, g_roots[i]->path, MAX_PATH);              /* setups downloaded before VistaExt was installed */
        vx_wcscatn(pat, L"\\*.exe", MAX_PATH);
        if ((h = FindFirstFileW(pat, &fd)) == INVALID_HANDLE_VALUE) continue;
        do {
            if (fd.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) continue;
            vx_wcscpyn(file, g_roots[i]->path, MAX_PATH);
            vx_wcscatn(file, L"\\", MAX_PATH);
            vx_wcscatn(file, fd.cFileName, MAX_PATH);
            new_file(file, g_roots[i]);
        } while (!stopping() && FindNextFileW(h, &fd));
        FindClose(h);
    }
    logw(L"scan finished");
}

/* is an early look at this folder still to come? (under g_cs) */
static BOOL look_waits(const pending *p)
{
    return !p->tries && p->looks < EARLY_TRIES && p->looked != p->last;
}

/* milliseconds until the next queued item is due, at most <best> */
static DWORD next_due(DWORD best)
{
    DWORD now = GetTickCount();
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
    return best;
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
        } else {
            new_file(f.path, f.r);
            vxp_arrive(f.path, FALSE);                    /* looked at: vxrun need not come first any more */
        }
    }
    if (forgot) { lock(); vxp_cleanup_missing(log_cb, NULL); unlock(); }
}

/* Program folders quiet for 3 s: an installer has probably finished, and its
 * last page offers to start the program - often through Explorer (NSIS'
 * StdUtils, as Steam's setup does), where VistaExt cannot look at it first. So
 * the new programs that certainly need VistaExt are set up now. The folder
 * stays in the queue for the full look.
 * now: a setup is about to start something through Explorer and waits ("LOOK",
 * see ask_before_explorer in vxload/com.c); electron-builder's "one-click" setups
 * do that as soon as the files are there (Signal's). */
void early_look(BOOL now)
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

/* Programs that were on this PC before are looked at once by each version of
 * VistaExt, and again after "Reset" (reset_defaults clears AutoScanned): Windows
 * starts updaters and services by itself, so nothing else would set them up
 * again (2026-12-23: Brave's update service after a reset). The value is the version
 * that has looked at them all; 1 while it does, so that a reset meanwhile counts. */
static void scan_if_due(void)
{
    static const BYTE nums[] = { VX_VERSION_NUMS };
    DWORD version = (DWORD)nums[0] << 24 | nums[1] << 16 | nums[2] << 8 | nums[3];
    while (!stopping() && auto_on() && vx_setting(L"AutoScanned", 0) != version) {
        set_dword(L"AutoScanned", 1);
        scan_all();
        log_close();
        if (stopping() || !auto_on()) return;        /* (cut short: scanned again at the next start) */
        if (vx_setting(L"AutoScanned", 0) == 1) set_dword(L"AutoScanned", version);
    }
}

/* VistaExt's own programs that ask the internet: Vista has no TLS 1.2, and 7 to 8.1 lack the ciphers that many makers'
 * servers insist on; secvx.dll has them. (A window without administrator rights cannot register them.) */
static void own_programs(void)
{
    static const WCHAR *const name[] = { L"vxupd.exe", L"vxstore.exe" };
    WCHAR exe[MAX_PATH];
    unsigned i;
    for (i = 0; vxp_enabled() && i < sizeof(name) / sizeof(name[0]); i++) {
        vx_tool_path(name[i], exe);
        if (GetFileAttributesW(exe) != INVALID_FILE_ATTRIBUTES && !vxp_memory_registered(exe)) vxp_open_with(exe, FALSE);
    }
}

DWORD WINAPI worker(LPVOID p)
{
    /* below-normal CPU priority, but normal disk priority: "background mode"
     * made Vista take minutes per big program while anything else used the
     * disk, and the user usually starts the program right after installing */
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    own_programs();
    scan_if_due();
    /* Sleep until something is due: a queued item's time, something newly
     * queued (g_work), or a change of VistaExt's settings (switched off from
     * the command line). Nothing queued, nothing to wait for: no wake-ups. */
    {
        HKEY rk = NULL;
        HANDLE regev = CreateEventW(NULL, FALSE, FALSE, NULL), hs[3];
        DWORD last_later = GetTickCount();
        /* VistaExt's own settings only (the key's values): not every
         * registration the service writes below it, which would wake it again */
        RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_ROOT, 0, KEY_NOTIFY | VX_REG_VIEW, &rk);
        if (rk && regev) RegNotifyChangeKeyValue(rk, FALSE, REG_NOTIFY_CHANGE_LAST_SET, regev, TRUE);
        hs[0] = g_stop; hs[1] = g_work; hs[2] = regev;
        for (;;) {
            /* programs that an earlier version changed (put_back_earlier) */
            DWORD later = list_count(VX_REG_PATCHED_LIST) ? g_back_wait : INFINITE;
            DWORD w = WaitForMultipleObjects(regev ? 3 : 2, hs, FALSE, next_due(later));
            if (w == WAIT_OBJECT_0 || w == WAIT_FAILED) break;
            if (w == WAIT_OBJECT_0 + 2 && rk)
                RegNotifyChangeKeyValue(rk, FALSE, REG_NOTIFY_CHANGE_LAST_SET, regev, TRUE);
            if (w == WAIT_OBJECT_0 + 2) scan_if_due();
            do_due_files();
            if (later != INFINITE && GetTickCount() - last_later >= later - 1000) {
                last_later = GetTickCount();
                lock(); put_back_earlier(); unlock();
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
