/* ParentSetup.exe: starts Microsoft's WebView2 setup the way the Epic Games Launcher's setup does
 * (silent, waits, reports its exit code to the file named by %VXRES%). It imports a function of
 * Windows 8, so on Vista and 7 VistaExt sets it up, as it does Epic's. */
#include <windows.h>
WINBASEAPI void WINAPI GetSystemTimePreciseAsFileTime(LPFILETIME);
void mainCRTStartup(void)
{
    static WCHAR cmd[600], res[260], exe[300];
    static STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    FILETIME ft;
    char b[100];
    DWORD n, code = 0;
    HANDLE f;
    BOOL ok;
    GetSystemTimePreciseAsFileTime(&ft);
    GetEnvironmentVariableW(L"VXWV2", exe, 300);
    GetEnvironmentVariableW(L"VXRES", res, 260);
    wsprintfW(cmd, L"\"%s\" /silent /install", exe);
    si.cb = sizeof(si);
    ok = CreateProcessW(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi);
    if (ok) { WaitForSingleObject(pi.hProcess, 900000); GetExitCodeProcess(pi.hProcess, &code); } else code = GetLastError();
    n = wsprintfA(b, "WebView2 setup: started %d, ended with %ld (0x%08lx)\r\n", ok, code, code);
    f = CreateFileW(res, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    WriteFile(f, b, n, &n, NULL);
    CloseHandle(f);
    ExitProcess(0);
}
