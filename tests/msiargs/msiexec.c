/* stands in for Windows' msiexec.exe: writes its command line to C:\msiexec.txt; ends with %VX_MSI_CODE% */
#include <windows.h>
void start(void)
{
    HANDLE h = CreateFileA("C:\\msiexec.txt", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    const char *c = GetCommandLineA();
    char v[8];
    DWORD n, code = 0, i;
    WriteFile(h, c, lstrlenA(c), &n, NULL);
    CloseHandle(h);
    n = GetEnvironmentVariableA("VX_MSI_CODE", v, 8);
    for (i = 0; i < n && n < 8; i++) code = code * 10 + (v[i] - '0');
    ExitProcess(code);
}
