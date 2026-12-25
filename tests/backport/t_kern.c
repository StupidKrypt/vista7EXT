/* kernel32: answers that must not say more than was done (jobs, mitigation
 * policies, signed DLLs, delay-loaded DLLs) */
#include "bp.h"
#include <winver.h>

static BOOL child(PROCESS_INFORMATION *pi)
{
    STARTUPINFOW si = { sizeof(si) };
    WCHAR me[MAX_PATH];
    GetModuleFileNameW(NULL, me, MAX_PATH);
    /* (Vista starts Run key programs in a job, which some let nobody leave) */
    return CreateProcessW(me, NULL, NULL, NULL, FALSE, CREATE_SUSPENDED | CREATE_BREAKAWAY_FROM_JOB, NULL, NULL, &si, pi) ||
           CreateProcessW(me, NULL, NULL, NULL, FALSE, CREATE_SUSPENDED, NULL, NULL, &si, pi);
}

static void t_jobs(void)
{
    FN(k32, AssignProcessToJobObject, BOOL, (HANDLE, HANDLE));
    FN(k32, SetInformationJobObject, BOOL, (HANDLE, int, PVOID, DWORD));
    HANDLE a = CreateJobObjectW(NULL, NULL), b = CreateJobObjectW(NULL, NULL), c = CreateJobObjectW(NULL, NULL);
    HANDLE port = CreateIoCompletionPort(INVALID_HANDLE_VALUE, NULL, 0, 1);
    JOBOBJECT_ASSOCIATE_COMPLETION_PORT cp = { (PVOID)1, port };
    PROCESS_INFORMATION pi;
    BOOL in = FALSE, r;
    if (!pAssignProcessToJobObject || !pSetInformationJobObject || !child(&pi)) return;
    OK(pSetInformationJobObject(b, JobObjectAssociateCompletionPortInformation, &cp, sizeof(cp)));
    IsProcessInJob(pi.hProcess, NULL, &in);
    if (!in) OK(pAssignProcessToJobObject(a, pi.hProcess));
    /* The program waits for the job's message that all have ended: TRUE only if it is inside */
    SetLastError(0);
    r = pAssignProcessToJobObject(b, pi.hProcess);
    in = FALSE;
    IsProcessInJob(pi.hProcess, b, &in);
    INFO(L"  info    second job, with a port: %d, error %u, inside: %d\r\n", r, r ? 0 : GetLastError(), in);
    EQ(!!r, !!in);
    if (bp_vx && !bp_wine) OK(pAssignProcessToJobObject(c, pi.hProcess));   /* without one: left out of it, or nested */
    {   /* a later job whose handle has the closed one's value has no port */
        FN(k32, CreateJobObjectW, HANDLE, (LPSECURITY_ATTRIBUTES, LPCWSTR));
        HANDLE was = b, more[64];
        int i, n = 0;
        CloseHandle(b); b = NULL;
        while (n < 64 && (more[n] = pCreateJobObjectW(NULL, NULL)) && more[n++] != was) ;
        INFO(L"  info    the handle value again after %d jobs: %d\r\n", n, n && more[n - 1] == was);
        if (bp_vx && !bp_wine && n && more[n - 1] == was) OK(pAssignProcessToJobObject(was, pi.hProcess));
        for (i = 0; i < n; i++) CloseHandle(more[i]);
    }
    TerminateProcess(pi.hProcess, 0);
    CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
    CloseHandle(a); CloseHandle(c); CloseHandle(port);
}

/* what Windows itself refuses for a policy it knows, stays refused */
static void t_policies(void)
{
    typedef BOOL (WINAPI *set_t)(int, PVOID, SIZE_T);
    set_t own = (set_t)(void *)GetProcAddress(GetModuleHandleW(k32), "SetProcessMitigationPolicy");
    FN(k32, SetProcessMitigationPolicy, BOOL, (int, PVOID, SIZE_T));
    DWORD on = 1, e1, e2;
    BOOL r1, r2;
    if (!pSetProcessMitigationPolicy) return;
    if (own && !bp_wine) {
        SetLastError(0); r1 = own(3, &on, 3); e1 = GetLastError();          /* strict handles, wrong length */
        SetLastError(0); r2 = pSetProcessMitigationPolicy(3, &on, 3); e2 = GetLastError();
        EQ(r1, FALSE); EQ(r2, r1); EQ(e2, e1);
        LoadLibraryW(L"user32.dll"); GetDesktopWindow();
        SetLastError(0); r1 = own(4, &on, 4); e1 = GetLastError();          /* no win32k: too late for a program with windows */
        SetLastError(0); r2 = pSetProcessMitigationPolicy(4, &on, 4); e2 = GetLastError();
        INFO(L"  info    win32k lockdown: Windows %d, error %u; here %d, error %u\r\n", r1, e1, r2, e2);
        EQ(r2, r1); if (!r1) EQ(e2, e1);
    }
    if (bp_vx) OK(pSetProcessMitigationPolicy(13, &on, 4));                 /* Windows 10's: left out, said in the trace */
}

static void t_signed(void)
{
    FN(k32, LoadLibraryExW, HMODULE, (LPCWSTR, HANDLE, DWORD));
    WCHAR sys[MAX_PATH], dll[MAX_PATH];
    HMODULE h;
    HANDLE f, g;
    DWORD n;
    static BYTE buf[65536];
    if (!pLoadLibraryExW || bp_wine) return;
    /* a system DLL with one byte changed: no signature is right for it */
    GetSystemDirectoryW(sys, MAX_PATH); vx_wcscatn(sys, L"\\version.dll", MAX_PATH);
    vx_wcscpyn(dll, bp_tmp, MAX_PATH); vx_wcscatn(dll, L"bpunsigned.dll", MAX_PATH);
    f = CreateFileW(sys, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    g = CreateFileW(dll, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    while (ReadFile(f, buf, sizeof(buf), &n, NULL) && n) {
        if (buf[0] == 'M' && buf[1] == 'Z') buf[0x50] ^= 0x20;              /* ("This program cannot...") */
        WriteFile(g, buf, n, &n, NULL);
    }
    CloseHandle(f); CloseHandle(g);
    SetLastError(0);
    h = pLoadLibraryExW(dll, NULL, 0x80 /* LOAD_LIBRARY_REQUIRE_SIGNED_TARGET */);
    INFO(L"  info    unsigned DLL, signature required: %d, error %u\r\n", h != NULL, GetLastError());
    OK(!h);
    if (h) FreeLibrary(h);
    h = pLoadLibraryExW(dll, NULL, 0);
    OK(h != NULL);
    if (h) FreeLibrary(h);
    DeleteFileW(dll);
}

/* this program's own delay-loaded DLLs (run.sh): version.dll and one that does not exist */
int WINAPI vxnone_function(int);
PVOID WINAPI __delayLoadHelper2(const void *d, PVOID *iat) { con_print(L"  FAIL    the delay-load helper was called\r\n"); ExitProcess(98); return NULL; }
volatile int bp_never;

static void t_delay(void)
{
    FN(k32, ResolveDelayLoadsFromDll, LONG, (PVOID, LPCSTR, DWORD));
    HMODULE me = GetModuleHandleW(NULL);
    LONG r;
    if (bp_never) { GetFileVersionInfoSizeW(NULL, NULL); vxnone_function(1); }
    FN(L"ntdll.dll", LdrResolveDelayLoadsFromDll, LONG, (PVOID, LPCSTR, DWORD));
    FN(L"ntdll.dll", LdrResolveDelayLoadedAPI, PVOID, (PVOID, const void *, PVOID, PVOID, PVOID *, ULONG));
    if (pLdrResolveDelayLoadedAPI && !bp_wine) {        /* one function, as Firefox and the newer linkers ask */
        IMAGE_NT_HEADERS *h = (IMAGE_NT_HEADERS *)((BYTE *)me + ((IMAGE_DOS_HEADER *)me)->e_lfanew);
        DWORD *d = (DWORD *)((BYTE *)me + h->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT].VirtualAddress);
        while (d[1] && lstrcmpiA((char *)me + d[1], "version.dll")) d += 8;
        OK(d[1] != 0);
        if (d[1]) {
            PVOID *thunk = (PVOID *)((BYTE *)me + d[3]);
            PVOID fn = pLdrResolveDelayLoadedAPI(me, d, NULL, NULL, thunk, 0);
            OK(fn != NULL); EQ(fn, *thunk);
            if (fn) EQ(((DWORD (WINAPI *)(PCWSTR, DWORD *))fn)(L"Z:\\no\\such.dll", NULL), 0);
        }
    }
    if (pLdrResolveDelayLoadsFromDll && !bp_wine) {
        EQ((DWORD)pLdrResolveDelayLoadsFromDll(me, "vxnone.dll", 0), 0xC0000412);
        EQ((DWORD)pLdrResolveDelayLoadsFromDll(me, "notimported.dll", 0), 0xC0000135);
    }
    if (!pResolveDelayLoadsFromDll || bp_wine) return;      /* (Wine's does nothing) */
    r = pResolveDelayLoadsFromDll(me, "version.dll", 0);
    INFO(L"  info    ResolveDelayLoadsFromDll: there 0x%x\r\n", r);
    EQ(r, 0);
    if (!r) { EQ(GetFileVersionInfoSizeW(L"Z:\\no\\such.dll", NULL), 0); }
    EQ((DWORD)pResolveDelayLoadsFromDll(me, "vxnone.dll", 0), 0xC0000412);          /* STATUS_DELAY_LOAD_FAILED */
    EQ((DWORD)pResolveDelayLoadsFromDll(me, "notimported.dll", 0), 0xC0000135);     /* STATUS_DLL_NOT_FOUND */
}

void t_kern(void)
{
    t_jobs();
    t_policies();
    t_signed();
    t_delay();
}
