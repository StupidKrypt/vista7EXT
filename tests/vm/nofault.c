/* nofault <seconds> <program> [arguments]
 * Runs a program with Windows' error pop-ups switched off, waits for it at
 * most <seconds>, prints its exit code and returns it.
 * In an unattended test, the loader's "entry point not found" box or a crash
 * dialog would wait forever for someone to click OK. The error mode set here
 * is inherited by the program, so it fails with an exit code instead
 * (0xC0000139 = entry point not found, 0xC0000135 = DLL not found). */
#include "../../src/common/vx.h"
#include "../../src/common/console.h"
#include <tlhelp32.h>

/* a program that hangs: where each of its threads is (module + offset): the place itself,
 * then what looks like return addresses on its stack */
static void where_it_hangs(DWORD pid, HANDLE proc)
{
    static MODULEENTRY32W m[300];
    static ULONG_PTR stack[700];
    THREADENTRY32 t;
    int n = 0, i, k, shown;
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, pid);
    if (s != INVALID_HANDLE_VALUE) {
        m[0].dwSize = sizeof(m[0]);
        if (Module32FirstW(s, &m[0])) for (n = 1; n < 300; n++) { m[n].dwSize = sizeof(m[0]); if (!Module32NextW(s, &m[n])) break; }
        CloseHandle(s);
    }
    s = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (s == INVALID_HANDLE_VALUE) return;
    t.dwSize = sizeof(t);
    if (Thread32First(s, &t)) do {
        CONTEXT c;
        HANDLE h;
        SIZE_T got = 0;
        ULONG_PTR ip, sp;
        if (t.th32OwnerProcessID != pid || !(h = OpenThread(THREAD_GET_CONTEXT | THREAD_SUSPEND_RESUME, FALSE, t.th32ThreadID))) continue;
        SuspendThread(h);
        vx_memset(&c, 0, sizeof(c));
        c.ContextFlags = CONTEXT_CONTROL;
        if (GetThreadContext(h, &c)) {
#ifdef _WIN64
            ip = c.Rip; sp = c.Rsp;
#else
            ip = c.Eip; sp = c.Esp;
#endif
            for (k = sizeof(stack) / sizeof(stack[0]); k > 1 && !ReadProcessMemory(proc, (void *)sp, stack + 1, (k - 1) * sizeof(stack[0]), &got); k /= 2) ;
            stack[0] = ip;
            con_print(L"  thread %u:", t.th32ThreadID);
            for (i = shown = 0; i <= (int)(got / sizeof(stack[0])) && shown < 24; i++)
                for (k = 0; k < n; k++)
                    if (stack[i] - (ULONG_PTR)m[k].modBaseAddr < m[k].modBaseSize && stack[i] - (ULONG_PTR)m[k].modBaseAddr >= 0x1000) {
                        con_print(L" %s+%x", m[k].szModule, (DWORD)(stack[i] - (ULONG_PTR)m[k].modBaseAddr));
                        shown++;
                        break;
                    }
            con_print(L"\r\n");
        }
        ResumeThread(h);
        CloseHandle(h);
    } while (Thread32Next(s, &t));
    CloseHandle(s);
}

/* skip one command-line argument (quoted or not) and the spaces after it */
static WCHAR *skip_arg(WCHAR *p)
{
    BOOL q = FALSE;
    while (*p && (q || (*p != ' ' && *p != '\t'))) {
        if (*p == '"') q = !q;
        p++;
    }
    while (*p == ' ' || *p == '\t') p++;
    return p;
}

int wmain(int argc, WCHAR **argv)
{
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    WCHAR *cmd;
    DWORD secs = 0, rc = 0, i;
    if (argc < 3) {
        con_print(L"usage: nofault <seconds> <program> [arguments]\r\n");
        return 2;
    }
    for (i = 0; argv[1][i] >= '0' && argv[1][i] <= '9'; i++) secs = secs * 10 + (argv[1][i] - '0');
    cmd = skip_arg(skip_arg(GetCommandLineW()));

    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    vx_memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    si.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    /* redirected output (a file) must be inheritable to reach the program */
    SetHandleInformation(si.hStdOutput, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
    SetHandleInformation(si.hStdError, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
    if (!CreateProcessW(NULL, cmd, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi)) {
        con_print(L"[nofault: could not start, error %u]\r\n", GetLastError());
        return 9009;
    }
    CloseHandle(pi.hThread);
    if (WaitForSingleObject(pi.hProcess, secs ? secs * 1000 : INFINITE) == WAIT_TIMEOUT) {
        where_it_hangs(pi.dwProcessId, pi.hProcess);
        TerminateProcess(pi.hProcess, WAIT_TIMEOUT);
        WaitForSingleObject(pi.hProcess, 5000);
        con_print(L"[nofault: still running after %u s, stopped]\r\n", secs);
    }
    GetExitCodeProcess(pi.hProcess, &rc);
    CloseHandle(pi.hProcess);
    con_print(L"[exit 0x%08X]\r\n", rc);
    return (int)rc;
}
