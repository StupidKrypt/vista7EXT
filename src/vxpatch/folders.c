/* folders.c - whole folders, and programs that were removed. */
#include "patch_int.h"

/* does anything in the folder of this program (and below) need VistaExt? */
BOOL vxp_folder_needs(const WCHAR *file)
{
    WCHAR dir[MAX_PATH];
    SIZE_T n;
    vxp_stats probe = { 0 };
    vx_wcscpyn(dir, file, MAX_PATH);
    n = vx_wcslen(dir);
    while (n && dir[n - 1] != '\\') n--;
    if (n <= 3) return FALSE;                      /* never walk a whole drive */
    dir[n - 1] = 0;
    vxp_process_dir(dir, VXP_DRYRUN | VXP_QUIET, NULL, NULL, &probe);
    return probe.patched > 0;
}

/* is <name> the file <prefix> (folder: in or below it)? NULL: everything is */
BOOL is_under(const WCHAR *name, const WCHAR *prefix, BOOL folder)
{
    SIZE_T n;
    if (!prefix) return TRUE;
    if (!folder) return !vx_wcsicmp(name, prefix);
    n = vx_wcslen(prefix);
    return !vx_wcsnicmp(name, prefix, n) && (name[n] == '\\' || (n && prefix[n - 1] == '\\'));
}

int walk(const WCHAR *dir, walk_fn fn, void *arg, int depth)
{
    WCHAR pat[MAX_PATH], full[MAX_PATH];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    int count = 0;
    if (depth > 12) return 0;
    vx_wcscpyn(pat, dir, MAX_PATH);
    vx_wcscatn(pat, L"\\*", MAX_PATH);
    h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do {
        if (!vx_wcsicmp(fd.cFileName, L".") || !vx_wcsicmp(fd.cFileName, L"..")) continue;
        vx_wcscpyn(full, dir, MAX_PATH);
        vx_wcscatn(full, L"\\", MAX_PATH);
        vx_wcscatn(full, fd.cFileName, MAX_PATH);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) count += walk(full, fn, arg, depth + 1);
        } else count += fn(full, arg);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return count;
}

typedef struct { DWORD flags; vxp_log_fn fn; void *ctx; vxp_stats *st; } dirjob;

static int patch_one(const WCHAR *path, void *arg)
{
    dirjob *dj = arg;
    DWORD f = dj->flags;
    if (!ends_with(path, L".exe") && !ends_with(path, L".dll")) return 0;
    if (ends_with(path, L".dll")) f &= ~VXP_FORCE;          /* settings only matter for programs */
    return vxp_process_file(path, f | VXP_QUIET, dj->fn, dj->ctx, dj->st) == 1;
}

int vxp_process_dir(const WCHAR *dir, DWORD flags, vxp_log_fn fn, void *ctx, vxp_stats *st)
{
    dirjob dj = { flags, fn, ctx, st };
    if (!(flags & (VXP_DRYRUN | VXP_REWRITE | VXP_REGALL))) {
        /* a program is registered when anything in its folder
         * needs VistaExt (a DLL next to it, typically) */
        vxp_stats probe = { 0 };
        dirjob pj = { (flags & ~VXP_FORCE) | VXP_DRYRUN | VXP_QUIET, NULL, NULL, &probe };
        walk(dir, patch_one, &pj, 0);
        if (probe.patched || (flags & VXP_FORCE)) dj.flags |= VXP_REGALL;
    }
    return walk(dir, patch_one, &dj, 0);
}

/* ---- programs that were removed ---------------------------------------------
 * When a program is uninstalled, what VistaExt kept for it goes too: its
 * registration (and Image File Execution Options), a backup next to where it
 * was, the entry in the patched list and its own setting. Nothing happens
 * while the file exists. */
int vxp_forget(const WCHAR *path, vxp_log_fn fn, void *ctx)
{
    logger lg = { fn, ctx };
    WCHAR b[MAX_PATH + 8];
    int n = 0;
    HANDLE imp;
    if (file_exists(path) || vxp_expected(path)) return 0;
    n += mem_unregister_under(path, FALSE, fn, ctx, NULL);
    backup_name(path, b);
    if (file_exists(b)) { unprotect(b); if (DeleteFileW(b)) n++; }
    imp = vxp_unimpersonate();
    vxp_unlist_patched(path);
    {
        HKEY k;
        if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_LAYERS, 0, KEY_SET_VALUE | VX_REG_VIEW, &k)) {
            if (!RegDeleteValueW(k, path)) n++;
            RegCloseKey(k);
        }
    }
    vxp_reimpersonate(imp);
    if (n) vxlog(&lg, L"%s: removed from this PC; what VistaExt kept for it is removed too", path);
    return n;
}

static BOOL gone(const WCHAR *p)
{
    DWORD a = GetFileAttributesW(p), e = GetLastError();
    return a == INVALID_FILE_ATTRIBUTES && (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND);
}

/* every list: entries whose file or folder no longer exists (only local
 * paths: a program on a removable or network drive may just be away) */
int vxp_cleanup_missing(vxp_log_fn fn, void *ctx)
{
    static const WCHAR *keys[] = { VX_REG_MEMORY, VX_REG_PATCHED, VX_REG_LAYERS };
    logger lg = { fn, ctx };
    WCHAR name[MAX_PATH + 8], *list;
    DWORD n, idx, used;
    unsigned i;
    int count = 0;
    const DWORD cap = 64 * 1024;
    if (!(list = HeapAlloc(GetProcessHeap(), 0, cap * sizeof(WCHAR)))) return 0;
    for (i = 0; i < 3; i++) {
        HKEY k;
        WCHAR *p;
        used = 0;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, keys[i], 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) continue;
        for (idx = 0; ; idx++) {
            SIZE_T l;
            WCHAR root[4];
            n = MAX_PATH + 8;
            if (RegEnumValueW(k, idx, name, &n, NULL, NULL, NULL, NULL)) break;
            l = vx_wcslen(name);
            if (l < 4 || name[1] != ':' || name[2] != '\\') continue;
            root[0] = name[0]; root[1] = ':'; root[2] = '\\'; root[3] = 0;
            if (GetDriveTypeW(root) != DRIVE_FIXED) continue;
            if (name[l - 1] == '\\') {
                WCHAR d[MAX_PATH + 8];
                vx_wcscpyn(d, name, MAX_PATH + 8);
                d[l - 1] = 0;
                if (!gone(d)) continue;
            } else if (!gone(name)) continue;
            if (used + l + 2 >= cap) break;
            vx_memcpy(list + used, name, (l + 1) * sizeof(WCHAR));
            used += (DWORD)l + 1;
        }
        RegCloseKey(k);
        list[used] = 0;
        for (p = list; *p; p += vx_wcslen(p) + 1) {
            SIZE_T l = vx_wcslen(p);
            if (p[l - 1] == '\\') {
                if (!vx_set_layer(p, NULL)) { vxlog(&lg, L"%s: folder removed; its setting is removed too", p); count++; }
            } else
                count += vxp_forget(p, fn, ctx) ? 1 : 0;
        }
    }
    HeapFree(GetProcessHeap(), 0, list);
    return count;
}
