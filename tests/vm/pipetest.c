/* pipetest: what an ordinary signed-in user may do with the service's pipe (\\.\pipe\VistaExt), tried with this
 * program's own token without its administrator's rights:
 *   - ask the service something: yes (TELL's answer does not matter, only that one comes)
 *   - add an instance of the pipe, and so answer other people's requests: no
 * Exit code: 0 both as they should be, +1 the service did not answer, +2 an instance could be made, 100 not tried. */
#include "../../src/common/vx.h"
#include "../../src/common/console.h"

int wmain(int argc, WCHAR **argv)
{
    static const WCHAR name[] = L"\\\\.\\pipe\\VistaExt";
    static union { SID s; BYTE b[SECURITY_MAX_SID_SIZE]; } admins;
    static const WCHAR ask[] = L"PIPETEST";
    SID_AND_ATTRIBUTES off;
    DWORD n = sizeof(admins), mode = PIPE_READMODE_MESSAGE, i, e, bad = 0;
    HANDLE own, plain, h, p;
    WCHAR rep[256];
    if (!CreateWellKnownSid(WinBuiltinAdministratorsSid, NULL, &admins, &n) ||
        !OpenProcessToken(GetCurrentProcess(), TOKEN_ALL_ACCESS, &own)) return 100;
    off.Sid = &admins;
    off.Attributes = 0;
    if (!CreateRestrictedToken(own, DISABLE_MAX_PRIVILEGE, 1, &off, 0, NULL, 0, NULL, &plain) || !ImpersonateLoggedOnUser(plain)) {
        con_print(L"no ordinary user's token (error %u)\r\n", GetLastError());
        return 100;
    }
    for (i = 0; ; i++) {
        h = CreateFileW(name, 0x12019B, 0, NULL, OPEN_EXISTING, SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, NULL);
        e = GetLastError();
        if (h != INVALID_HANDLE_VALUE || e != ERROR_PIPE_BUSY || i == 20) break;
        WaitNamedPipeW(name, 500);
    }
    if (h == INVALID_HANDLE_VALUE) { con_print(L"cannot open the pipe (error %u)\r\n", e); bad |= 1; }
    else {
        n = 0;
        if (!SetNamedPipeHandleState(h, &mode, NULL, NULL) || !WriteFile(h, ask, sizeof(ask), &n, NULL) ||
            !ReadFile(h, rep, sizeof(rep) - 2, &n, NULL)) { con_print(L"no answer (error %u)\r\n", GetLastError()); bad |= 1; }
        else { rep[n / 2] = 0; con_print(L"answer: %s\r\n", rep); }
        CloseHandle(h);
    }
    p = CreateNamedPipeW(name, PIPE_ACCESS_DUPLEX, PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE, PIPE_UNLIMITED_INSTANCES, 2048, 2048, 0, NULL);
    e = GetLastError();
    if (p != INVALID_HANDLE_VALUE) { con_print(L"an ordinary user can add an instance\r\n"); bad |= 2; CloseHandle(p); }
    else con_print(L"an instance is refused (error %u)\r\n", e);
    return (int)bad;
}
