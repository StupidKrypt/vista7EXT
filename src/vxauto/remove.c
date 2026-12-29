/* remove.c - "vxauto /remove": removing VistaExt from Windows. */
#include "vxauto_int.h"
#include "../common/console.h"
#include "../common/runtimes.h"
#include <shlobj.h>
#include <knownfolders.h>
#include <tlhelp32.h>

/* (uninstall.cmd runs it.) In this order, so that it can stop without harm and be run again:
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
BOOL gone(const WCHAR *p)                      /* deletes a file; TRUE if it is not there (any more) */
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
    installer_links(FALSE);                                /* (needs VistaExt's key) */
    if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_SET_VALUE | VX_REG_VIEW, &k)) {
        RegDeleteValueW(k, L"VistaExt");
        RegCloseKey(k);
    }
    if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE", 0, KEY_ALL_ACCESS | VX_REG_VIEW, &k)) {
        RegDeleteTreeW(k, L"VistaExt");
        RegCloseKey(k);
    }
    if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE", 0, KEY_ALL_ACCESS | KEY_WOW64_32KEY, &k)) {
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
        join(f, d, L"VistaExt.log.old"); gone(f);
        join(f, d, L"setup.log"); gone(f);
        join(f, d, L"auto.log"); gone(f);             /* (an earlier version's) */
        join(f, d, L"Diagnostics"); if (GetFileAttributesW(f) != INVALID_FILE_ATTRIBUTES && !is_link(f)) remove_in(f, L"*", TRUE);
        join(f, d, L"Packages"); RemoveDirectoryW(f); /* empty unless msifix kept a package: Windows needs those for repairs */
        RemoveDirectoryW(d);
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

int remove_all(void)
{
    static const WCHAR *const tools[] = { L"vxcenter.exe", L"vxctl.exe", L"vxpatch.exe", L"msifix.exe", L"vxtray.exe", L"vxrun.exe", L"vxrunc.exe", L"vxupd.exe", L"vxstore.exe", L"vx-webview2-setup.cmd",
                                          L"vx-diagnostics.cmd", L"README.txt", L"winapi.txt", L"installed.new" };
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
    for (i = 0; i < sizeof(tools) / sizeof(tools[0]); i++) { join(f, vx, tools[i]); left += remove_file(f); }
#if VX_OS < 601
    {   /* Microsoft's runtimes that "vxctl runtimes get" put there under names of VistaExt's own */
        static const WCHAR *const rt[] = {
#define VX_RTDLL(orig, priv, x64only) VX_W(#priv) L".dll",
            VX_RTDLLS
#undef VX_RTDLL
        };
        for (i = 0; i < 2 * sizeof(rt) / sizeof(rt[0]); i++) {
            WCHAR d[MAX_PATH + 40];
            join(d, win, sys[i & 1]);
            join(f, d, rt[i / 2]);
            left += remove_file(f);
        }
        join(f, vx, VX_RT_LIST);
        gone(f);
    }
#endif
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
