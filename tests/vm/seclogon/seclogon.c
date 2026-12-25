/* seclogon.exe: what CreateProcessWithTokenW does to the program it starts (no VistaExt involved).
 * The Secondary Logon service makes the process and puts it in a job. Is there one, what are its limits,
 * and can a child of that program still be put in a job of its own (a sandbox's)? Vista and 7 have no
 * nested jobs. Started with this program's own token, with one of an ordinary user (medium integrity,
 * no administrator), and with an ordinary user's at this program's integrity level: the program must
 * never get more rights than its token has. */
#include <windows.h>
#include <winsafer.h>
WINADVAPI BOOL WINAPI SaferComputeTokenFromLevel(SAFER_LEVEL_HANDLE, HANDLE, HANDLE *, DWORD, void *);
static HANDLE g_out;
static void put(const char *f, ...)
{
    char b[1025]; DWORD n; va_list a;
    va_start(a, f); n = wvsprintfA(b, f, a); va_end(a);
    WriteFile(g_out, b, n, &n, NULL);
}
static void child(const WCHAR *file)
{
    static const DWORD flags[] = { 0, CREATE_BREAKAWAY_FROM_JOB };
    static JOBOBJECT_EXTENDED_LIMIT_INFORMATION x;
    static JOBOBJECT_BASIC_UI_RESTRICTIONS ui;
    static STARTUPINFOW si;
    BOOL in = FALSE, q; unsigned i;
    static BYTE b[256]; DWORD n; HANDLE t; BOOL adm = FALSE; PSID sid; SID_IDENTIFIER_AUTHORITY nt = { SECURITY_NT_AUTHORITY };
    g_out = CreateFileW(file, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_ALWAYS, 0, NULL);
    OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t);
    GetTokenInformation(t, TokenIntegrityLevel, b, sizeof(b), &n);
    AllocateAndInitializeSid(&nt, 2, 32, 544, 0, 0, 0, 0, 0, 0, &sid); CheckTokenMembership(NULL, sid, &adm);
    put("  integrity 0x%lx, administrator %d\r\n", *GetSidSubAuthority(((TOKEN_MANDATORY_LABEL *)b)->Label.Sid, 0), adm);
    IsProcessInJob(GetCurrentProcess(), NULL, &in);
    q = QueryInformationJobObject(NULL, JobObjectExtendedLimitInformation, &x, sizeof(x), NULL);
    QueryInformationJobObject(NULL, JobObjectBasicUIRestrictions, &ui, sizeof(ui), NULL);
    put("  in a job %d, limits %s0x%lx, user interface 0x%lx\r\n", in, q ? "" : "(not told) ", x.BasicLimitInformation.LimitFlags, ui.UIRestrictionsClass);
    for (i = 0; i < 2; i++) {
        WCHAR cmd[] = L"cmd.exe /c exit"; PROCESS_INFORMATION pi; HANDLE j = CreateJobObjectW(NULL, NULL);
        si.cb = sizeof(si);
        if (!CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_SUSPENDED | CREATE_NO_WINDOW | flags[i], NULL, NULL, &si, &pi)) { put("  its child, flags 0x%lx: not started, error %lu\r\n", flags[i], GetLastError()); continue; }
        in = AssignProcessToJobObject(j, pi.hProcess);
        put("  its child, flags 0x%lx: in a job of its own %d, error %lu\r\n", flags[i], in, in ? 0 : GetLastError());
        TerminateProcess(pi.hProcess, 0);
    }
    ExitProcess(0);
}
static HANDLE ordinary(BOOL medium)
{
    SID_IDENTIFIER_AUTHORITY a = { SECURITY_MANDATORY_LABEL_AUTHORITY };
    TOKEN_MANDATORY_LABEL l; SAFER_LEVEL_HANDLE lv; HANDLE t = NULL;
    SaferCreateLevel(SAFER_SCOPEID_USER, SAFER_LEVELID_NORMALUSER, SAFER_LEVEL_OPEN, &lv, NULL);
    SaferComputeTokenFromLevel(lv, NULL, &t, 0, NULL);
    l.Label.Attributes = SE_GROUP_INTEGRITY;
    AllocateAndInitializeSid(&a, 1, medium ? 0x2000 : 0x3000, 0, 0, 0, 0, 0, 0, 0, &l.Label.Sid);
    SetTokenInformation(t, TokenIntegrityLevel, &l, sizeof(l) + GetLengthSid(l.Label.Sid));
    return t;
}
void mainCRTStartup(void)
{
    static const char *const what[] = { "own", "ordinary", "ordinary, high integrity" };
    static STARTUPINFOW si;
    static WCHAR me[MAX_PATH], cmd[1024];
    int argc; unsigned i; HANDLE t, p; PROCESS_INFORMATION pi;
    WCHAR **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argc > 2) child(argv[2]);
    if (argc < 2) ExitProcess(2);
    GetModuleFileNameW(NULL, me, MAX_PATH);
    for (i = 0; i < 3; i++) {
        BOOL ok;
        g_out = CreateFileW(argv[1], FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_ALWAYS, 0, NULL);
        OpenProcessToken(GetCurrentProcess(), TOKEN_ALL_ACCESS, &p);
        if (i) t = ordinary(i == 1); else DuplicateTokenEx(p, TOKEN_ALL_ACCESS, NULL, SecurityImpersonation, TokenPrimary, &t);
        wsprintfW(cmd, L"\"%s\" child \"%s\"", me, argv[1]);
        si.cb = sizeof(si);
        ok = CreateProcessWithTokenW(t, 0, NULL, cmd, CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
        put("CreateProcessWithTokenW, token: %s: %d, error %lu\r\n", what[i], ok, ok ? 0 : GetLastError());
        CloseHandle(g_out);
        if (ok) WaitForSingleObject(pi.hProcess, 15000);
    }
    ExitProcess(0);
}
