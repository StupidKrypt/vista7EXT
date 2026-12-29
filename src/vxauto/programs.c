/* programs.c - looking at programs and setting up those that need VistaExt: a
 * program folder that changed, a single file (a setup just downloaded), and one
 * that is about to start. What "needs VistaExt" means is in vxpatch/imports.c and native.c. */
#include "vxauto_int.h"
#include "../common/setupkind.h"

static BOOL make_compatible_as(const WCHAR *dir, HANDLE user, BOOL early, DWORD *saved);
static int handle_single_(const WCHAR *path, const WCHAR *why, int from, BOOL waited_for);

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

/* make one program folder compatible; FALSE: try again later (file in use,
 * or the owner of the folder is not logged on). early, saved: see
 * make_compatible_as */
BOOL make_compatible(const WCHAR *dir, BOOL early, DWORD *saved)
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
typedef struct { WCHAR (*p)[MAX_PATH]; int n, cap, native; BOOL busy, early; WCHAR uninst[MAX_PATH]; } exelist;

/* An uninstaller made with NSIS, on Vista. The ones electron-builder makes
 * refuse Vista ("Windows 7 and above is required": its check64BitAndSetRegView
 * runs in the uninstaller too), so a program VistaExt runs could neither be
 * removed nor update itself: its new setup starts the old uninstaller first.
 * That sentence is packed and cannot be looked for. Names: "Uninstall X.exe",
 * "old-uninstaller.exe", and the copy NSIS starts from the temporary folder
 * (Un_A.exe; Au_.exe before NSIS 3). */
BOOL nsis_uninstaller(const WCHAR *path)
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
    if (depth > 6 || ((depth ? is_game_dir(dir, NULL) : in_game_dir(dir)) && !user_chose(dir))) return;
    vx_wcscpyn(pat, dir, MAX_PATH);
    vx_wcscatn(pat, L"\\*", MAX_PATH);
    if ((h = FindFirstFileW(pat, &fd)) == INVALID_HANDLE_VALUE) return;
    do {
        SIZE_T n = vx_wcslen(fd.cFileName);
        if (stopping()) { set_dword(L"AutoScanned", 0); break; }          /* (all looked at again at the next start) */
        if (fd.cFileName[0] == '.' && (!fd.cFileName[1] || (fd.cFileName[1] == '.' && !fd.cFileName[2]))) continue;
        vx_wcscpyn(full, dir, MAX_PATH);
        vx_wcscatn(full, L"\\", MAX_PATH);
        vx_wcscatn(full, fd.cFileName, MAX_PATH);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && (!is_game_dir(full, fd.cFileName) || user_chose(full)))
                collect_exes(full, l, depth + 1);
            continue;
        }
        if (n < 5 || vx_wcsicmp(fd.cFileName + n - 4, L".exe") || is_off(full, FALSE) || vxp_for_arm(full)) continue;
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
 * saved for the folder that program is in; a version that only this program's
 * header asks for, for itself. Both also by the early look, because its setup
 * may start it at once: Brave's and Chrome's do, and without the Chromium
 * settings the first start ended at once ("GPU process isn't usable", Windows
 * 7 and 8, 2026-12-05). Chromium's files only make a folder more Chromium as
 * more of them arrive, so the early answer stays right. Returns the patch flags. */
static DWORD own_folder_settings(const WCHAR *exe)
{
    WCHAR layer[600], key[MAX_PATH + 2];
    HANDLE imp;
    BOOL folder;
    if (vx_lookup_layer(exe, layer, 600)) return vxp_flags_for_layer(layer);
    folder = vxp_recommend(exe, layer, 600);
    if (!layer[0]) return 0;
    if (folder) {
        file_dir(exe, key);
        vx_wcscatn(key, L"\\", MAX_PATH + 2);
    } else vx_wcscpyn(key, exe, MAX_PATH + 2);
    imp = vxp_unimpersonate();
    if (vx_set_layer(key, layer) == 0) decided(L"%s: settings %s", key, layer);
    vxp_reimpersonate(imp);
    return vxp_flags_for_layer(layer);
}

/* The early look saved a version for this program alone, and now that all files
 * are there its folder turns out to be Chromium's: the folder's settings count. */
static void folder_settings_count(const WCHAR *exe, const WCHAR *folder)
{
    WCHAR layer[600];
    vx_layer l;
    HANDLE imp;
    if (!vx_lookup_layer(exe, layer, 600) || !vx_wcsicmp(layer, folder)) return;
    vx_parse_layer(layer, &l);
    if (!l.ver || l.args[0] || vx_wcsicmp(layer, l.ver->token)) return;
    imp = vxp_unimpersonate();
    vx_set_layer(exe, L"");
    vxp_reimpersonate(imp);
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
    DWORD all_flags;
    exelist ex = { NULL, 0, 0, 0, FALSE, early, L"" };
    int n = 0, i, failed = 0;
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
    all_flags = vxp_flags_for_layer(layer);
    if (!own && layer[0]) {
        HANDLE imp = vxp_unimpersonate();
        if (vx_set_layer(key, layer) == 0) {
            decided(L"%s: settings %s", dir, layer);
            if (early) *saved = text_hash(layer);
        }
        vxp_reimpersonate(imp);
    }
    /* each program that needs it is registered (its DLLs are switched
     * while it loads); programs next to it that run by themselves are not */
    for (i = 0; i < ex.n; i++) {
        vxp_stats st = { 0 };
        BOOL was = vxp_memory_registered(ex.p[i]);
        DWORD flags = all_flags;
        int r;
        if (stopping()) { failed++; break; }          /* the rest at the next start */
        if (!layer[0]) flags |= own_folder_settings(ex.p[i]);
        else if (!own) folder_settings_count(ex.p[i], layer);
        r = change_program(ex.p[i], flags | VXP_REGALL | VXP_QUIET, &st);
        if (r < 0) failed++;
        else if (r > 0) {
            n++;
            if (!was) decided(L"%s: set up for VistaExt", ex.p[i]);
        }
    }
    if (ex.uninst[0] && !failed && version_told()) {
        vxp_stats st = { 0 };
        if (change_program(ex.uninst, VXP_QUIET | VXP_FORCE | VXP_REGALL | VXP_SETUP, &st) < 0) failed++;
        else decided(L"%s: removes a program VistaExt runs; it is told the chosen Windows version", ex.uninst);
    }
    if (n) { wsprintfW(m, L"%s: %d program(s) made compatible", dir, n); logw(m); }
    ok = failed == 0 && !ex.busy;
done:
    if (ex.p) HeapFree(GetProcessHeap(), 0, ex.p);
    if (user) RevertToSelf();
    vxp_cache_flush();                  /* the next folder reads its DLLs as they are then */
    return ok;
}

/* Is this program still being written - downloaded, unpacked? Then it is left
 * alone: half a file tells nothing about the program, and mapping it can get
 * in its writer's way.
 * Windows reports the changes of a file when they reach the disk, so "nothing
 * has changed for a while" alone does not tell. Opened with everything
 * shared, its header says how long it will be (sections and signature); once
 * it is, it must not be open for writing any more. */
BOOL still_written(const WCHAR *path)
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

/* a step of looking at a program that took long (a slow disk, a huge file):
 * logged, so that the log says where the time went */
static void slow_step(const WCHAR *path, const WCHAR *step, DWORD since)
{
    DWORD ms = GetTickCount() - since;
    if (ms >= 2000) logf(L"%s: %s took %u ms", path, step, ms);
}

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

static BOOL looks_like_driver(const WCHAR *path)
{
    static const WCHAR *words[] = { L"driver" };
    return contains_ci(setup_base_name(path), L"driver") || version_strings_have(path, words, 1);
}

int handle_single(const WCHAR *path, const WCHAR *why, int from, BOOL waited_for)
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
    if (system_place(path) || is_off(path, FALSE) || vxp_for_arm(path)) return 0;
    if (vxp_memory_registered(path)) {
        WCHAR kind[16], miss[400];
        /* Only watched, and about to start (vxload asks again for those):
         * Squirrel's SquirrelTemp\Update.exe is registered to be watched
         * before it exists (vxp_expect_squirrel). If the file that came
         * cannot run by itself (Discord's on Vista lacks Windows 7's
         * functions), it is set up below; watched, it would fail. */
        if (!waited_for || !memory_data(path, kind, 16) || vx_wcsicmp(kind, L"watch") || known_native(path) ||
            vxp_runs_natively(path, miss, 400)) {
            if (waited_for && !vx_wcsicmp(kind, L"watch")) remember_native(path);
            vxp_renew_start(path);                     /* (an update may have brought a file made for a newer Windows) */
            return 1;
        }
        logf(L"%s (%s): watched, but cannot start on this Windows by itself (%s); set up", path, why, miss);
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
        /* (made for a newer Windows; told that it runs on one, it would change this one) */
        if (need && !user_chose(path) && windows_update_part(path)) {
            logf(L"%s (%s): Microsoft's update of a part of Windows: it sees this Windows as it is", path, why);
            return 0;
        }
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
        BOOL su = from_setup ? recent_file(path) : is_setup(path) || vxp_mozilla_setup(path), ms;
        WCHAR says[200];
        slow_step(path, L"recognising a setup", t);
        if (!su) {
            if (from_setup) logf(L"%s (%s): runs on this Windows by itself; started as it is", path, why);
            remember_native(path);
            return 0;
        }
        t = GetTickCount();
        ms = microsoft_component(path);
        slow_step(path, L"checking its signature", t);
        if (ms) {
            logf(L"%s (%s): Microsoft's own setup of a part of Windows or a runtime: it sees this Windows' real version", path, why);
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
        /* Omaha's online setup: its server answers by the version it is told
         * (vxp_omaha_setup), and the updater it unpacks is told it too */
        if (watch_only && version_told() && vxp_omaha_setup(path)) {
            decided(L"%s (%s): an online setup that asks its server for the program by this Windows' version", path, why);
            watch_only = FALSE;
        }
        if (watch_only && version_told() && vxp_mozilla_setup(path)) {
            decided(L"%s (%s): Mozilla's installer, which refuses Windows before 10", path, why);
            watch_only = FALSE;
        }
        slow_step(path, L"looking for what it says", t);
    }
    if (in_game_dir(dir) && !user_chose(path)) {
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
        flags = VXP_QUIET | VXP_REGALL | VXP_WATCH;
    } else {
        if (!own) vxp_recommend(path, layer, 600);
        flags = vxp_flags_for_layer(layer) | VXP_QUIET;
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
void new_file(const WCHAR *path, const root *r)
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

/* "Open with VistaExt" (vxtray /run): sets the program up; the tray program
 * then starts it. Its files are changed with the rights of who asks, except
 * in folders only administrators can write to (Program Files), where the
 * service does it, as for every program installed there. */
int open_with(HANDLE pipe, const WCHAR *given)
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

/* It refused this Windows' own version: once it calls a newer one too new, there is no use in telling it the own one again */
static void note_too_old(const WCHAR *path)
{
    DWORD one = 1;
    HKEY k;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, VX_REG_TOOOLD, 0, NULL, 0, KEY_SET_VALUE | VX_REG_VIEW, NULL, &k, NULL)) return;
    RegSetValueExW(k, path, 0, REG_DWORD, (const BYTE *)&one, sizeof(one));
    RegCloseKey(k);
}
static BOOL called_too_old(const WCHAR *path)
{
    HKEY k;
    BOOL is;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_TOOOLD, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) return FALSE;
    is = !RegQueryValueExW(k, path, NULL, NULL, NULL, NULL);
    RegCloseKey(k);
    return is;
}

/* A setup that starts by itself and was only watched, but then stopped for
 * want of a DLL or function it loads later (Spotify's on Windows 7: Windows
 * 8's api-ms-win-core-winrt), or refused this Windows (refused; never
 * Microsoft's parts of Windows and runtimes: they choose by the real one what
 * to install; Microsoft's applications as anyone's): from now on it
 * runs with VistaExt. As its user. */
BOOL set_up_after_all(const WCHAR *path, HANDLE user, BOOL refused)
{
    int code = VXP_OPEN_FAILED;
    if (!user || !vxp_enabled() || is_off(path, FALSE) || !ImpersonateLoggedOnUser(user)) return FALSE;
    if (!refused || !microsoft_component(path)) code = vxp_open_with(path, TRUE);
    RevertToSelf();
    vxp_cache_flush();
    if (code == VXP_OPEN_READY && refused) note_too_old(path);
    if (code == VXP_OPEN_READY) decided(L"%s: %s; runs with VistaExt from now on", path,
                                           refused ? L"refused this Windows" : L"stopped because this Windows lacks something it loads");
    return code == VXP_OPEN_READY;
}

/* An anti-cheat's game, or a game of a store whose games often have one:
 * never told another version (VAC: Steam's folders; BattlEye, Easy
 * Anti-Cheat, Roblox's Hyperion, Riot's Vanguard). */
static BOOL anti_cheat_place(const WCHAR *path)
{
    static const WCHAR *const parts[] = { L"\\steamapps\\", L"\\SteamLibrary\\", L"\\Riot Games\\", L"\\Riot Vanguard\\",
                                          L"\\Roblox\\", L"\\EasyAntiCheat", L"\\BattlEye\\" };
    WCHAR dir[MAX_PATH];
    UINT i;
    for (i = 0; i < sizeof(parts) / sizeof(parts[0]); i++) if (contains_ci(path, parts[i])) return TRUE;
    file_dir(path, dir);
    return in_game_dir(dir);
}

/* A program VistaExt runs said, after it was started, that it needs Windows
 * 10 or 11 ("You must be running Windows 11 to continue"), while it is told
 * an older one (or none): from now on it is told that one, keeping the rest
 * of its setting (arguments, WebView2). Not when the user chose this
 * Windows' own version for it, or switched VistaExt off for it; never for
 * Microsoft's own programs (they choose by the real version what to put on
 * the PC) nor for games and anti-cheats (they are never told another
 * version). need: 10 or 11. TRUE: it is told that one now. */
/* The version VistaExt reports (the global setting), if it is newer than this
 * Windows; else Windows 10. *g holds a version given by number. */
static const vx_osver *reported_version(vx_layer *g)
{
    WCHAR t[600];
    OSVERSIONINFOW real;
    LONG (WINAPI *rgv)(OSVERSIONINFOW *) = (void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
    real.dwOSVersionInfoSize = sizeof(real);
    if (!rgv || rgv(&real) < 0) real.dwMajorVersion = 6, real.dwMinorVersion = 0;     /* (GetVersionEx says 6.2 on 8.1) */
    vx_memset(g, 0, sizeof(*g));
    if (vx_global_version(t, 600)) {
        vx_parse_layer(t, g);
        if (!g->real && g->ver && (g->ver->major > real.dwMajorVersion ||
                                   (g->ver->major == real.dwMajorVersion && g->ver->minor > real.dwMinorVersion)))
            return g->ver;
    }
    return vx_find_osver(L"WIN10");
}

static BOOL newer_or_same(const vx_osver *a, const vx_osver *b)
{
    if (a->major != b->major) return a->major > b->major;
    if (a->minor != b->minor) return a->minor > b->minor;
    return a->build >= b->build;
}

/* What it called too new (tell_real), as long as its setting is the one made since: chosen anew by the user, that counts. NULL: nothing */
static const vx_osver *called_too_new(const WCHAR *path, const WCHAR *own)
{
    WCHAR v[700], *c;
    DWORD cb = sizeof(v) - sizeof(WCHAR), type = 0;
    HKEY k;
    LONG r;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_TOONEW, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) return NULL;
    r = RegQueryValueExW(k, path, NULL, &type, (BYTE *)v, &cb);
    RegCloseKey(k);
    if (r || type != REG_SZ) return NULL;
    v[cb / sizeof(WCHAR)] = 0;
    for (c = v; *c && *c != '|'; c++) ;
    if (*c != '|') return NULL;
    *c = 0;
    return vx_wcsicmp(c + 1, own) ? NULL : vx_find_osver(v);
}

static void note_too_new(const WCHAR *path, const vx_osver *v, const WCHAR *layer)
{
    WCHAR t[700];
    HKEY k;
    int i;
    if (!vx_find_osver(v->token)) {                              /* (one given by its number: the next of the list) */
        for (i = 0; i < vx_osver_count - 1 && !newer_or_same(&vx_osvers[i], v); i++) ;
        v = &vx_osvers[i];
    }
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, VX_REG_TOONEW, 0, NULL, 0, KEY_SET_VALUE | VX_REG_VIEW, NULL, &k, NULL)) return;
    vx_wcscpyn(t, v->token, 700);
    vx_wcscatn(t, L"|", 700);
    vx_wcscatn(t, layer, 700);
    RegSetValueExW(k, path, 0, REG_SZ, (const BYTE *)t, (DWORD)((vx_wcslen(t) + 1) * sizeof(WCHAR)));
    RegCloseKey(k);
}

/* The oldest version newer than <told> (NULL: than this Windows) and older than <high>. NULL: none */
static const vx_osver *in_between(const vx_osver *told, const vx_osver *high)
{
    vx_osver real;
    OSVERSIONINFOW w;
    LONG (WINAPI *rgv)(OSVERSIONINFOW *) = (void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
    int i;
    if (!told) {
        w.dwOSVersionInfoSize = sizeof(w);
        if (!rgv || rgv(&w) < 0) return NULL;
        vx_memset(&real, 0, sizeof(real));
        real.major = w.dwMajorVersion;
        real.minor = w.dwMinorVersion;
        real.build = ~0u;                                        /* (whatever its build: not itself) */
        told = &real;
    }
    for (i = 0; i < vx_osver_count; i++)
        if (!newer_or_same(told, &vx_osvers[i])) return newer_or_same(&vx_osvers[i], high) ? NULL : &vx_osvers[i];
    return NULL;
}

BOOL tell_newer(const WCHAR *path, HANDLE user, int need, BOOL setup)
{
    WCHAR own[600], layer[600];
    vx_layer l, o, g;
    const vx_osver *named = need >= 10 ? vx_find_osver(need >= 11 ? L"WIN11" : L"WIN10") : NULL;
    const vx_osver *v = reported_version(&g), *high = NULL;
    BOOL has, runs;
    int code = VXP_OPEN_FAILED;
    if (named && (!v || !newer_or_same(v, named))) v = named;      /* the Windows it named, or the reported one if newer */
    if (!v || !user || !vxp_enabled() || is_off(path, FALSE) || (anti_cheat_place(path) && !user_chose(path)) || by_microsoft(path)) return FALSE;
    if (!ImpersonateLoggedOnUser(user)) return FALSE;
    vx_effective_layer(path, &l);
    has = vx_lookup_layer(path, own, 600);
    runs = vxp_memory_registered(path);
    RevertToSelf();
    /* (told the real one because of known.h's list, a program that refuses it
     * is a newer version of itself than the list knows) */
    if (l.off) return FALSE;
    /* it called a newer one too new, and now this one too old: one in between */
    if (has && (high = called_too_new(path, own)) != NULL) {
        if (!(v = in_between(l.real ? NULL : l.ver, high))) return FALSE;
        need = 1;                                                /* (whichever it named: a newer one) */
    }
    if (l.real && !high && !vxp_known(path)) return FALSE;
    /* told enough already: it is about something else (a program VistaExt
     * does not run yet is told nothing, whatever the global setting says) */
    if (runs && l.ver && newer_or_same(l.ver, v)) return FALSE;
    vx_parse_layer(has ? own : L"", &o);
    vx_make_layer_ex(layer, 600, v, o.webview2, o.shims, o.args[0] ? o.args : NULL);
    if (vx_choose_layer(path, layer)) return FALSE;
    if (high) note_too_new(path, high, layer);
    if (l.real || !runs) note_too_old(path);
    vxp_cache_flush();
    /* (its file: what a version setting needs, version.dll to versvx) */
    if (ImpersonateLoggedOnUser(user)) {
        code = vxp_open_with(path, setup);
        RevertToSelf();
        vxp_cache_flush();
    }
    if (need >= 10)
        decided(L"%s: said it needs Windows %d; told %s from now on%s", path, need, v->label,
                code == VXP_OPEN_READY ? L"" : L" (its file could not be prepared)");
    else
        decided(L"%s: said this Windows is too old; told %s (%s) from now on%s", path, v->label,
                high ? L"it called a newer one too new" : L"the version VistaExt reports",
                code == VXP_OPEN_READY ? L"" : L" (its file could not be prepared)");
    return TRUE;
}

/* It said it is made for older Windows than the one it was told (refusal.h,
 * vx_refusal_older): told the real one from now on. Its other settings stay. */
BOOL tell_real(const WCHAR *path, HANDLE user)
{
    WCHAR own[600], layer[600];
    vx_layer l, o;
    const vx_osver *v = NULL;
    BOOL has;
    if (!user || !vxp_enabled() || by_microsoft(path) || !ImpersonateLoggedOnUser(user)) return FALSE;
    vx_effective_layer(path, &l);
    has = vx_lookup_layer(path, own, 600);
    RevertToSelf();
    if (l.off || l.real || !l.ver) return FALSE;                     /* (it is told the real one already) */
    vx_parse_layer(has ? own : L"", &o);
    if (called_too_old(path)) v = in_between(NULL, l.ver);
    vx_make_layer_ex(layer, 600, v ? v : &vx_osver_real, o.webview2, o.shims, o.args[0] ? o.args : NULL);
    if (vx_choose_layer(path, layer)) return FALSE;
    if (l.ver->token) note_too_new(path, l.ver, layer);
    vxp_cache_flush();
    decided(L"%s: said it is made for older Windows; told %s from now on", path, v ? v->label : L"this Windows' own version");
    return TRUE;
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
    if ((!in_game_dir(dir) || user_chose(path)) && !by_microsoft(path)) code = vxp_open_with(path, FALSE);
    RevertToSelf();
    vxp_cache_flush();
    if (code == VXP_OPEN_READY) decided(L"%s: a DLL it loads later needs what this Windows lacks; runs with VistaExt from now on", path);
    return code == VXP_OPEN_READY;
}
