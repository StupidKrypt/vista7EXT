/* conlist <result file> : a program in a command window starts a child that uses the same window, and says which
 * handles the child may have (PROC_THREAD_ATTRIBUTE_HANDLE_LIST), as programs in Go 1.21 and later do.
 * On Vista and 7 a console handle is none of the kernel's, and Windows refuses such a list.
 * conlist child <n> : the child. n: a handle it must not have (0: none). Returns 7 when all is right. */
#include "../../src/common/vx.h"
#include <shellapi.h>

static HANDLE g_out;
static int g_bad;
static void say(const WCHAR *what, BOOL ok, DWORD a, DWORD b)
{
    WCHAR w[300];
    char c[300];
    DWORD n;
    int i;
    vx_wsprintfW(w, L"%s %s (%u, %u)\r\n", ok ? L"ok  " : L"FAIL", what, a, b);
    for (i = 0; w[i]; i++) c[i] = (char)w[i];
    WriteFile(g_out, c, i, &n, NULL);
    if (!ok) g_bad++;
}

static ULONG_PTR number(const WCHAR *s) { ULONG_PTR v = 0; while (*s >= '0' && *s <= '9') v = v * 10 + *s++ - '0'; return v; }

/* lists the handles in h (0: none), uses them as standard handles, starts the child; what it returned */
static void run(const WCHAR *what, HANDLE *list, int n, HANDLE in, HANDLE out, HANDLE err, HANDLE unwanted)
{
    BYTE room[256];
    SIZE_T size = sizeof(room);
    STARTUPINFOEXW si;
    PROCESS_INFORMATION pi;
    WCHAR me[MAX_PATH], cmd[MAX_PATH + 60];
    DWORD code = 0, e = 0;
    BOOL up, ok = FALSE;
    vx_memset(&si, 0, sizeof(si));
    si.StartupInfo.cb = sizeof(si);
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput = in; si.StartupInfo.hStdOutput = out; si.StartupInfo.hStdError = err;
    si.lpAttributeList = (void *)room;
    InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &size);
    up = UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, list, n * sizeof(HANDLE), NULL, NULL);
    if (!up) e = GetLastError();
    GetModuleFileNameW(NULL, me, MAX_PATH);
    vx_wsprintfW(cmd, L"\"%s\" child %u", me, (DWORD)(ULONG_PTR)unwanted);
    if (up) {
        ok = CreateProcessW(NULL, cmd, NULL, NULL, TRUE, EXTENDED_STARTUPINFO_PRESENT, NULL, NULL, &si.StartupInfo, &pi);
        if (!ok) e = GetLastError();
    }
    if (ok) {
        WaitForSingleObject(pi.hProcess, 20000);
        GetExitCodeProcess(pi.hProcess, &code);
        CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    }
    DeleteProcThreadAttributeList(si.lpAttributeList);
    say(what, ok && code == 7, code, e);
}

int wmain(int argc, WCHAR **argv)
{
    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
    HANDLE in = GetStdHandle(STD_INPUT_HANDLE), out = GetStdHandle(STD_OUTPUT_HANDLE), err = GetStdHandle(STD_ERROR_HANDLE);
    HANDLE nul, secret, list[4];
    DWORD m, n;
    if (argc > 2 && !vx_wcsicmp(argv[1], L"child")) {
        HANDLE h = (HANDLE)number(argv[2]);
        if (!WriteFile(out, "child\r\n", 7, &n, NULL) || n != 7) ExitProcess(1000 + GetLastError());
        if (!WriteFile(err, "child\r\n", 7, &n, NULL)) ExitProcess(2000 + GetLastError());
        if (h && GetFileType(h) == FILE_TYPE_DISK) ExitProcess(8);      /* it got what was not listed */
        ExitProcess(7);
    }
    if (argc < 2) ExitProcess(1);
    g_out = CreateFileW(argv[1], GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, 0, NULL);
    say(L"this is a command window", GetConsoleMode(out, &m) && GetConsoleMode(in, &m), (DWORD)(ULONG_PTR)in, (DWORD)(ULONG_PTR)out);
    nul = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, 3, &sa, OPEN_EXISTING, 0, NULL);
    {
        WCHAR me[MAX_PATH];
        GetModuleFileNameW(NULL, me, MAX_PATH);
        secret = CreateFileW(me, GENERIC_READ, 7, &sa, OPEN_EXISTING, 0, NULL);     /* can be inherited, is not listed */
    }
    list[0] = in; list[1] = out; list[2] = err;
    run(L"all three are the window's", list, 3, in, out, err, secret);
    list[0] = nul; list[1] = out; list[2] = err;
    run(L"input from NUL, output to the window", list, 3, nul, out, err, secret);
    list[0] = nul;
    run(L"none is the window's", list, 1, nul, nul, nul, secret);
    list[0] = out;
    run(L"the window's once", list, 1, in, out, out, secret);
    say(g_bad ? L"some failed" : L"all right", !g_bad, g_bad, 0);
    ExitProcess(g_bad);
}
