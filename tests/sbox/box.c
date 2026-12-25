/* Vista's box (src/vxrun/vxrun.c), played under Wine. Three parts in one program,
 * by the name it has:
 *   explorer.exe   as Vista's Explorer does with the Run key: starts the command
 *                  line in C:\cmdline.txt inside a job that its programs may not leave
 *   other.exe      the same, but it is not Explorer
 *   Foo.exe        the program: writes to C:\ran.txt whether it is in a job, who
 *                  its parent is, its priority class, its folder and a variable */
#include <windows.h>
#include <winternl.h>

static void put(char *out, const char *s) { lstrcatA(out, s); }

static DWORD read(const WCHAR *path, char *buf, DWORD size)
{
    DWORD n = 0;
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f != INVALID_HANDLE_VALUE) { ReadFile(f, buf, size - 1, &n, NULL); CloseHandle(f); }
    buf[n] = 0;
    return n;
}

void mainCRTStartup(void)
{
    static char line[2048], out[2048], t[MAX_PATH];
    char me[MAX_PATH];
    DWORD n = GetModuleFileNameA(NULL, me, MAX_PATH), i = n;
    HANDLE f;
    while (i && me[i - 1] != '\\') i--;
    if (lstrcmpiA(me + i, "Foo.exe")) {
        STARTUPINFOA si;
        PROCESS_INFORMATION pi;
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION x;
        HANDLE job = CreateJobObjectW(NULL, NULL);
        for (i = 0; i < sizeof(si); i++) ((volatile char *)&si)[i] = 0;
        for (i = 0; i < sizeof(x); i++) ((volatile char *)&x)[i] = 0;
        si.cb = sizeof(si);
        x.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_PRIORITY_CLASS;
        x.BasicLimitInformation.PriorityClass = BELOW_NORMAL_PRIORITY_CLASS;
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &x, sizeof(x));
        read(L"C:\\cmdline.txt", line, sizeof(line));
        SetEnvironmentVariableW(L"BOXED", L"kept");
        if (!CreateProcessA(NULL, line, NULL, NULL, FALSE, CREATE_SUSPENDED | BELOW_NORMAL_PRIORITY_CLASS, NULL, "C:\\work", &si, &pi)) ExitProcess(GetLastError());
        AssignProcessToJobObject(job, pi.hProcess);
        ResumeThread(pi.hThread);
        WaitForSingleObject(pi.hProcess, 30000);
        GetExitCodeProcess(pi.hProcess, &n);
        ExitProcess(n);
    } else {
        PROCESS_BASIC_INFORMATION bi;
        BOOL in = FALSE;
        HANDLE p;
        IsProcessInJob(GetCurrentProcess(), NULL, &in);
        put(out, in ? "job " : "nojob ");
        NtQueryInformationProcess(GetCurrentProcess(), ProcessBasicInformation, &bi, sizeof(bi), NULL);
        n = MAX_PATH;
        if ((p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, (DWORD)(ULONG_PTR)bi.Reserved3)) && QueryFullProcessImageNameA(p, 0, t, &n)) {
            for (i = n; i && t[i - 1] != '\\'; i--) ;
            CharLowerA(t + i);
            put(out, t + i);
        }
        put(out, GetPriorityClass(GetCurrentProcess()) == NORMAL_PRIORITY_CLASS ? " normal " : " low ");
        GetCurrentDirectoryA(MAX_PATH, t);
        put(out, t);
        t[0] = 0;
        GetEnvironmentVariableA("BOXED", t, MAX_PATH);
        put(out, " ");
        put(out, t);
        put(out, " ");
        put(out, GetCommandLineA());
        f = CreateFileW(L"C:\\ran.txt", GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, 0, NULL);
        WriteFile(f, out, lstrlenA(out), &n, NULL);
        CloseHandle(f);
        ExitProcess(42);
    }
}
