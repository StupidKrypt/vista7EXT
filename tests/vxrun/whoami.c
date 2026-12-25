/* whoami.exe: writes its own full path to C:\ran.txt (which of several programs
 * of one name was started?). As launch.exe: starts the command line in
 * C:\cmdline.txt exactly as it is there, and waits: a caller that is not cmd. */
#include <windows.h>
void mainCRTStartup(void)
{
    WCHAR p[MAX_PATH];
    char line[2048];
    DWORD n = 0, len = GetModuleFileNameW(NULL, p, MAX_PATH);
    HANDLE f;
    if (len > 10 && (p[len - 10] == 'l' || p[len - 10] == 'L') && p[len - 11] == '\\') {
        STARTUPINFOA si;
        PROCESS_INFORMATION pi;
        DWORD i;
        for (i = 0; i < sizeof(si); i++) ((char *)&si)[i] = 0;
        si.cb = sizeof(si);
        f = CreateFileW(L"C:\\cmdline.txt", GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
        ReadFile(f, line, sizeof(line) - 1, &n, NULL);
        CloseHandle(f);
        line[n] = 0;
        if (!CreateProcessA(NULL, line, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) ExitProcess(GetLastError());
        WaitForSingleObject(pi.hProcess, 30000);
        GetExitCodeProcess(pi.hProcess, &n);
        ExitProcess(n);
    }
    f = CreateFileW(L"C:\\ran.txt", GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, 0, NULL);
    WriteFile(f, p, len * sizeof(WCHAR), &n, NULL);
    CloseHandle(f);
    ExitProcess(0);
}
