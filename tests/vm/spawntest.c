/* spawntest - a "setup" that needs VistaExt (it imports a Windows 8 function
 * from kernel32) and, like a real setup, unpacks a helper program into Temp
 * and starts it at once.
 *   spawntest <program> [/shell] [/squirrel]
 *   spawntest <program> /explorer
 * Built twice: spawntest.exe needs VistaExt itself; spawnnative.exe
 * (-DVX_NATIVE_SETUP) runs on this Windows by itself, like Discord's
 * setup on Vista with KB2533623. /squirrel unpacks into
 * %LOCALAPPDATA%\VxSquirrelTemp (as Squirrel does) instead of Temp.
 * copies <program> to %TEMP%\vxchild-<n>.exe and starts it (CreateProcess,
 * or ShellExecuteEx with /shell), waits, and returns its exit code. The
 * helper needs VistaExt too: it only starts if VistaExt's service registered
 * it in time, which VistaExt asks for right before it starts.
 * /explorer: like a setup that has Explorer start what it installed (NSIS'
 * StdUtils: Signal's). It copies <program> to
 * %LOCALAPPDATA%\Programs\VxLook-<n>\vxlook.exe, asks COM for Explorer's
 * windows, and looks whether the program is set up by then: 0 if it is registered,
 * Windows starts vxrun for it (its header asks for Windows 10), and its file is as it
 * was copied. Then the same again over it, as an update does. */
#include "../../src/common/vx.h"
#include "../../src/common/console.h"
#include <shellapi.h>

static int explorer(const WCHAR *program)
{
    static const GUID windows = { 0x9BA05972, 0xF6A8, 0x11CF, { 0xA4, 0x42, 0x00, 0xA0, 0xC9, 0x0A, 0x8F, 0x39 } };
    static const GUID unknown = { 0, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };
    WCHAR f[MAX_PATH];
    WCHAR run[MAX_PATH];
    DWORD t, err = 0, hdr[256], got, cb;
    int round;
    HKEY k;
    HANDLE h;
    HMODULE ole = LoadLibraryW(L"ole32.dll");
    HRESULT (WINAPI *init)(void *) = ole ? (HRESULT (WINAPI *)(void *))GetProcAddress(ole, "CoInitialize") : NULL;
    HRESULT (WINAPI *make)(const GUID *, void *, DWORD, const GUID *, void **) =
        ole ? (HRESULT (WINAPI *)(const GUID *, void *, DWORD, const GUID *, void **))GetProcAddress(ole, "CoCreateInstance") : NULL;
    void *w = NULL;
    HRESULT hr;
    if (!init || !make || !GetEnvironmentVariableW(L"LOCALAPPDATA", f, MAX_PATH - 60)) return 4;
    vx_wcscatn(f, L"\\Programs", MAX_PATH);
    CreateDirectoryW(f, NULL);
    wsprintfW(f + vx_wcslen(f), L"\\VxLook-%u", GetTickCount());
    CreateDirectoryW(f, NULL);
    vx_wcscatn(f, L"\\vxlook.exe", MAX_PATH);
    init(NULL);
    for (round = 0; round < 2 && !err; round++) {
        if (!CopyFileW(program, f, FALSE)) { con_print(L"cannot copy to %s (error %u)\r\n", f, GetLastError()); return 3; }
        Sleep(500);                                     /* (the shortcut, the uninstaller's registration...) */
        t = GetTickCount();
        hr = make(&windows, NULL, 4 /* CLSCTX_LOCAL_SERVER */, &unknown, &w);
        t = GetTickCount() - t;
        if ((err = RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\VistaExt\\Memory", 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &k)) == 0) {
            err = RegQueryValueExW(k, f, NULL, NULL, NULL, NULL);
            RegCloseKey(k);
        }
        if (!err && (err = RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Image File Execution Options\\vxlook.exe",
                                         0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &k)) == 0) {
            cb = sizeof(run) - sizeof(WCHAR);
            vx_memset(run, 0, sizeof(run));
            err = RegQueryValueExW(k, L"Debugger", NULL, NULL, (BYTE *)run, &cb);
            RegCloseKey(k);
            for (cb = 0; run[cb] && vx_wcsnicmp(run + cb, L"\\vxrun", 6); cb++) {}
            if (!err && !run[cb]) err = 1;
        }
        /* the header's subsystem version: the optional header's bytes 48 and 49 */
        if (!err) {
            err = 1;
            if ((h = CreateFileW(f, GENERIC_READ, 7, NULL, OPEN_EXISTING, 0, NULL)) != INVALID_HANDLE_VALUE) {
                if (ReadFile(h, hdr, sizeof(hdr), &got, NULL) && got == sizeof(hdr) && hdr[15] < 800)
                    err = *(WORD *)((BYTE *)hdr + hdr[15] + 24 + 48) != 10;
                CloseHandle(h);
            }
        }
        con_print(L"Explorer's windows: 0x%08X after %u ms; %s: %s\r\n", hr, t, f, err ? L"NOT set up" : L"set up");
    }
    return err ? 1 : 0;
}

int wmain(int argc, WCHAR **argv)
{
    WCHAR tmp[MAX_PATH], child[MAX_PATH + 40], cmd[MAX_PATH + 50];
    FILETIME ft;
    DWORD code = 99;
    HANDLE proc = NULL;
    BOOL shell = FALSE;
    if (argc < 2) { con_print(L"usage: spawntest <program> [/shell]\r\n"); return 2; }
#ifdef VX_NATIVE_SETUP
    GetSystemTimeAsFileTime(&ft);                   /* runs by itself */
    {
        /* is VistaExt watching this process (its jump at the start of
         * ntdll's NtCreateUserProcess)? Printed for the log */
        HMODULE nt = GetModuleHandleW(L"ntdll.dll");
        const BYTE *p = nt ? (const BYTE *)(void *)GetProcAddress(nt, "NtCreateUserProcess") : NULL;
        con_print(L"watch: vxload %s, NtCreateUserProcess %s (%02x %02x %02x %02x %02x)\r\n",
                  GetModuleHandleW(L"vxload.dll") ? L"loaded" : L"NOT loaded", p && p[0] == 0xE9 ? L"hooked" : L"NOT hooked",
                  p ? p[0] : 0, p ? p[1] : 0, p ? p[2] : 0, p ? p[3] : 0, p ? p[4] : 0);
    }
#else
    GetSystemTimePreciseAsFileTime(&ft);            /* Windows 8: this program needs VistaExt itself */
#endif
    if (argc > 2 && !vx_wcsicmp(argv[2], L"/explorer")) return explorer(argv[1]);
    GetTempPathW(MAX_PATH, tmp);
    {
        int i;
        for (i = 2; i < argc; i++)
            if (!vx_wcsicmp(argv[i], L"/squirrel") && GetEnvironmentVariableW(L"LOCALAPPDATA", tmp, MAX_PATH - 20)) {
                vx_wcscatn(tmp, L"\\VxSquirrelTemp\\", MAX_PATH);
                CreateDirectoryW(tmp, NULL);
            }
    }
    wsprintfW(child, L"%svxchild-%u.exe", tmp, GetTickCount() ^ ft.dwLowDateTime);
    if (!CopyFileW(argv[1], child, FALSE)) { con_print(L"cannot copy %s (error %u)\r\n", argv[1], GetLastError()); return 3; }
    {
        int i;
        for (i = 2; i < argc; i++) if (!vx_wcsicmp(argv[i], L"/shell")) shell = TRUE;
    }
    if (shell) {
        SHELLEXECUTEINFOW se;
        vx_memset(&se, 0, sizeof(se));
        se.cbSize = sizeof(se);
        se.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC;
        se.lpFile = child;
        se.nShow = SW_HIDE;
        if (ShellExecuteExW(&se)) proc = se.hProcess;
        else {
            DWORD e = GetLastError();
            con_print(L"ShellExecuteEx failed (error %u, hInstApp %d)\r\n", e, (int)(INT_PTR)se.hInstApp);
        }
    } else {
        STARTUPINFOW si;
        PROCESS_INFORMATION pi;
        vx_memset(&si, 0, sizeof(si));
        si.cb = sizeof(si);
        wsprintfW(cmd, L"\"%s\"", child);
        if (CreateProcessW(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) { CloseHandle(pi.hThread); proc = pi.hProcess; }
        else con_print(L"CreateProcess failed (error %u)\r\n", GetLastError());
    }
    if (proc) {
        WaitForSingleObject(proc, 60000);
        GetExitCodeProcess(proc, &code);
        CloseHandle(proc);
    }
    con_print(L"helper %s exited 0x%08X\r\n", child, code);
    return (int)code;
}
