/* switch.c - VistaExt on and off: its files in Windows' folders, and what Windows
 * was told to do with them at the next restart. */
#include "vxauto_int.h"

/* VistaExt's files in System32/SysWOW64 (listed in installed.txt) move into
 * a subfolder "VistaExt.off" of the same folder (same disk, so a file a
 * running program has loaded can be moved too), and back. */
BOOL has_marker(const WCHAR *path)          /* (only asked about files on that list, and *.vxoldN) */
{
    static const char mark[] = "VistaExt-owned-file";
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL), m;
    const BYTE *d;
    DWORD size, i, ml = sizeof(mark) - 1;
    BOOL r = FALSE;
    LARGE_INTEGER fs;
    if (f == INVALID_HANDLE_VALUE) return FALSE;
    /* vxprop.dll: no Windows file has this name, and versions before Beta 1.8
     * test 6 shipped it without the marker */
    if (!vx_wcsicmp(base_name(path), L"vxprop.dll")) { CloseHandle(f); return TRUE; }
    {   /* no program file at all: one whose content a power cut took. Windows' DLLs start with "MZ" */
        BYTE b[2];
        DWORD got = 0;
        if (ReadFile(f, b, 2, &got, NULL) && (got < 2 || b[0] != 'M' || b[1] != 'Z')) { CloseHandle(f); return TRUE; }
    }
    if (GetFileSizeEx(f, &fs) && !fs.HighPart && fs.LowPart > ml && (m = CreateFileMappingW(f, NULL, PAGE_READONLY, 0, 0, NULL))) {
        size = fs.LowPart;
        if ((d = MapViewOfFile(m, FILE_MAP_READ, 0, 0, 0))) {
            for (i = 0; i + ml <= size && !r; i++) if (d[i] == 'V' && !memcmp(d + i, mark, ml)) r = TRUE;
            UnmapViewOfFile(d);
        }
        CloseHandle(m);
    }
    CloseHandle(f);
    return r;
}

void off_name(const WCHAR *path, WCHAR *out)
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
WCHAR *installed_list(void)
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
    if (size == INVALID_FILE_SIZE || size > (16u << 20)) { CloseHandle(f); return NULL; }
    b = HeapAlloc(GetProcessHeap(), 0, size + 1);
    w = HeapAlloc(GetProcessHeap(), 0, (size + 2) * sizeof(WCHAR));
    if (!b || !w || !ReadFile(f, b, size, &got, NULL)) got = 0;
    CloseHandle(f);
    if (b && w) {
        int n = MultiByteToWideChar(CP_OEMCP, 0, b, (int)got, w, (int)size + 1);
        HeapFree(GetProcessHeap(), 0, b);
        if (n < 0) n = 0;
        /* lines -> "a\0b\0\0" */
        for (i = 0; i < (DWORD)n; i++) {
            if (w[i] == '\r') continue;
            w[o++] = w[i] == '\n' ? 0 : w[i];
            if (w[i] == '\n' && (o == 1 || !w[o - 2])) o--;          /* empty line */
        }
    } else if (b) {
        HeapFree(GetProcessHeap(), 0, b);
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

/* turn VistaExt on or off; returns TRUE if a restart is needed to finish */
BOOL do_switch(BOOL on, BOOL quiet_if_done)
{
    switch_stats fs = { 0 };
    WCHAR dir[MAX_PATH + 2];
    int progs, later;
    lock();
    tool_dir(dir);
    vx_wcscatn(dir, L"\\", MAX_PATH + 2);
    if (!quiet_if_done) logw(on ? L"switching VistaExt on" : L"switching VistaExt off");
    if (!on) {
        set_dword(L"Enabled", 0);                   /* first: nothing new gets VistaExt from here on */
        progs = vxp_memory_switch(FALSE, quiet_if_done ? NULL : log_cb, NULL);
        vxp_shell_entries(FALSE, dir);
        installer_links(FALSE);
        move_system_files(FALSE, &fs);
    } else {
        move_system_files(TRUE, &fs);
        vxp_shell_entries(TRUE, dir);
        installer_links(TRUE);
        set_dword(L"Enabled", 1);                   /* first: the entries are only written while it is on */
        progs = vxp_memory_switch(TRUE, quiet_if_done ? NULL : log_cb, NULL);
        set_up_put_back();
    }
    later = put_back_earlier();
    if (!quiet_if_done || fs.moved || later)
        logf(L"VistaExt is %s: %d system file(s) moved %s, %d left (Windows' own or in use), %d program(s) %s%s",
             on ? L"on" : L"off", fs.moved, on ? L"back into place" : L"aside (VistaExt.off)", fs.kept + fs.busy, progs,
             on ? L"run with it again" : L"run without it",
             fs.reboot ? L"; Windows must restart to finish" : later ? L"; running ones follow when closed" : L"");
    if (fs.reboot) need_restart();
    if (on) review_if_due();
    unlock();
    return fs.reboot || restart_needed();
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

int tidy(void)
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

/* at start: finish a switch that was interrupted (power cut, crash) */
void reconcile(void)
{
    WCHAR *list = list_entries(VX_REG_REPATCH);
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
        else installer_links(TRUE);
    }
}
