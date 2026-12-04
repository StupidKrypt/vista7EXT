/* earlier.c - what earlier versions of VistaExt left behind: files they changed, and
 * programs they set up that do not need it. Each is put right once. */
#include "vxauto_int.h"

DWORD g_back_wait = 10000;          /* in how many ms put_back_earlier is worth another try */

/* A program whose file is as it was again: set up with the settings saved for
 * it, unless it runs by itself (the user's own choice is kept either way). */
static void set_up_again(const WCHAR *path, BOOL user)
{
    WCHAR layer[600] = L"";
    vxp_stats st = { 0 };
    if (vxp_memory_registered(path)) { vxp_renew_start(path); return; }
    if (is_off(path, FALSE) || (!user && vxp_runs_natively(path, NULL, 0))) return;
    vx_lookup_layer(path, layer, 600);
    vxp_process_file(path, vxp_flags_for_layer(layer) | VXP_QUIET | VXP_REGALL | (user ? VXP_USER : 0), log_cb, NULL, &st);
}

/* VistaExt up to 1.4 kept a list of the files it had put back when it was
 * switched off, to change them again when it is switched on */
void set_up_put_back(void)
{
    WCHAR *list = list_entries(VX_REG_REPATCH), *p;
    if (!list) return;
    for (p = list; *p; p += vx_wcslen(p) + 1)
        if (GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES && is_exe_path(p)) set_up_again(p, FALSE);
    HeapFree(GetProcessHeap(), 0, list);
    RegDeleteKeyExW(HKEY_LOCAL_MACHINE, VX_REG_REPATCH, VX_REG_VIEW, 0);
    RegDeleteKeyExW(HKEY_LOCAL_MACHINE, VX_REG_ROOT L"\\RestoreLater", VX_REG_VIEW, 0);
}

/* the programs next to this DLL, set up unless they run by themselves */
static void set_up_neighbours(const WCHAR *file)
{
    WCHAR dir[MAX_PATH], pat[MAX_PATH], full[MAX_PATH];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    file_dir(file, dir);
    vx_wcscpyn(pat, dir, MAX_PATH);
    vx_wcscatn(pat, L"\\*.exe", MAX_PATH);
    if ((h = FindFirstFileW(pat, &fd)) == INVALID_HANDLE_VALUE) return;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        vx_wcscpyn(full, dir, MAX_PATH);
        vx_wcscatn(full, L"\\", MAX_PATH);
        vx_wcscatn(full, fd.cFileName, MAX_PATH);
        set_up_again(full, FALSE);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

/* Up to 1.4 VistaExt changed program files (the Windows version in the header;
 * in "file mode" also the imports). Every one of them is put back, as soon as
 * it is not running, and the program is set up instead. While VistaExt is off
 * that only goes into the list, for when it is switched on.
 * Returns how many are left, and says when to try again: Windows has no event
 * for "this file is no longer in use", so every 10 s while a program runs, and
 * every 10 min where something else is in the way. */
int put_back_earlier(void)
{
    WCHAR *list, *p;
    int left = 0, n = 0;
    g_back_wait = 600000;
    if (!(list = list_entries(VX_REG_PATCHED_LIST))) return 0;
    for (p = list; *p; p += vx_wcslen(p) + 1) {
        BOOL user = vxp_user_registered(p);                      /* (putting it back takes it off the list) */
        WCHAR drive[4] = { p[0], ':', '\\', 0 };
        if (stopping()) { left++; break; }
        if (p[1] == ':' && GetFileAttributesW(drive) == INVALID_FILE_ATTRIBUTES) { left++; continue; }     /* (not plugged in) */
        if (vxp_original_back(p, NULL, NULL) < 0) {
            DWORD err = GetLastError();
            if (err == ERROR_SHARING_VIOLATION || err == ERROR_USER_MAPPED_FILE) g_back_wait = 10000;
            left++;
            continue;
        }
        n++;
        if (GetFileAttributesW(p) == INVALID_FILE_ATTRIBUTES) continue;
        logf(L"%s: changed by an earlier version of VistaExt; the original is back", p);
        if (is_exe_path(p)) set_up_again(p, user);
        else set_up_neighbours(p);
    }
    HeapFree(GetProcessHeap(), 0, list);
    if (n) logf(L"%d file(s) that an earlier version had changed are as they were%s", n, left ? L"; more follow when they are closed" : L"");
    return left;
}

/* ---- looking again at what was set up earlier ------------------------------
 * The rules of this version are stricter than those of earlier ones: a
 * program that runs on this Windows by itself is never set up (earlier
 * versions set up a whole folder when any file in it - even a DLL loaded on
 * demand - lacked something). So, once per set of rules ("Reviewed"),
 * registrations of programs that run by themselves are taken back (not those
 * the user chose: right-click, VistaExt's window). Files that an earlier
 * version changed are put back here, too (put_back_earlier). Runs after an
 * update (install.cmd), when switched on, and at service start until it has
 * been done completely. */
/* 3 (1.3.1): a setup told the version while that is off is only watched;
 * programs whose own DLLs (loaded by name) need VistaExt count as not
 * running by themselves - 1.3's review put some back, so every program
 * folder is looked at again (AutoScanned is cleared) */
#define VX_REVIEW_RULES 3

int review(void)
{
    WCHAR *list, *p, why[400], data[16];
    int undone = 0, busy = 0, watched = 0, r;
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
                if (vxp_process_file(p, VXP_QUIET | VXP_REGALL | VXP_WATCH, log_cb, NULL, &st) < 0) busy++;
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
    put_back_earlier();                              /* (what is left follows from the service's loop) */
    if (!busy) {
        set_dword(L"Reviewed", VX_REVIEW_RULES);
        /* the check found too little before 3 (not the DLLs a program
         * loads by name): every program folder is looked at again */
        if (was < 3) set_dword(L"AutoScanned", 0);
    }
    logf(L"looked again: %d program(s) put back (they run by themselves), %d setup(s) now only watched, "
         L"%d in use (next time)", undone, watched, busy);
    unlock();
    return busy;
}

void review_if_due(void)
{
    if (vxp_enabled() && vx_setting(L"Reviewed", 0) < VX_REVIEW_RULES) review();
}
