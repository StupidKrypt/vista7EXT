/* same.c - starts itself once more and checks that the process it got is the program and not
 * vxrun.exe in its place (tests/vm/cases/samename.cmd). Exit code: 0 it is, 1 it is not. */
#include <windows.h>
void start(void)
{
    static WCHAR me[MAX_PATH], cmd[MAX_PATH + 40];
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    DWORD code = 99, i;
    const WCHAR *c = GetCommandLineW();
    for (i = 0; c[i]; i++) if (c[i] == '/' && c[i + 1] == 'c' && !c[i + 2]) ExitProcess(GetCurrentProcessId());     /* the helper */
    for (i = 0; i < sizeof(si); i++) ((BYTE *)&si)[i] = 0;
    si.cb = sizeof(si);
    GetModuleFileNameW(NULL, me, MAX_PATH);
    cmd[0] = '"'; for (i = 0; me[i]; i++) cmd[i + 1] = me[i];
    cmd[i + 1] = '"'; cmd[i + 2] = ' '; cmd[i + 3] = '/'; cmd[i + 4] = 'c'; cmd[i + 5] = 0;
    if (!CreateProcessW(me, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) ExitProcess(2);
    WaitForSingleObject(pi.hProcess, 20000);
    GetExitCodeProcess(pi.hProcess, &code);                 /* (its own number: vxrun passes on the exit code of another process) */
    ExitProcess(code == pi.dwProcessId ? 0 : 1);
}
