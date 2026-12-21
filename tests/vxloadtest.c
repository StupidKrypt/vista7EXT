/* vxloadtest.c - runs vxload.dll's start as Windows' loader starts a verifier
 * provider (tests/run_vxload.sh), then prints QT_QPA_PLATFORM as the process
 * has it and as msvcrt.dll, started afterwards, copies it. Wine has no
 * Application Verifier, so vxload never runs there on its own. The start
 * comes later than on Windows (the process is up): the timing is the VMs' to
 * test. */
#include <windows.h>
#include <winternl.h>
typedef BOOL (WINAPI *entry_fn)(HINSTANCE, DWORD, LPVOID);
typedef WCHAR *(__cdecl *wgetenv_fn)(const WCHAR *);
static void out(const WCHAR *s)
{
    char b[600]; int n = WideCharToMultiByte(CP_UTF8, 0, s, -1, b, sizeof(b), NULL, NULL);
    DWORD w; if (n > 1) WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), b, n - 1, &w, NULL);
}
static LONG CALLBACK dbgprint(EXCEPTION_POINTERS *x)
{
    if (x->ExceptionRecord->ExceptionCode != 0x40010006) return EXCEPTION_CONTINUE_SEARCH;
    { DWORD w; const char *m = (const char *)x->ExceptionRecord->ExceptionInformation[1];
      WriteFile(GetStdHandle(STD_ERROR_HANDLE), m, (DWORD)x->ExceptionRecord->ExceptionInformation[0] - 1, &w, NULL); }
    return EXCEPTION_CONTINUE_EXECUTION;
}
void mainCRTStartup(void)
{
    WCHAR v[600];
    HMODULE h = LoadLibraryW(L"vxload.dll"), m;
    IMAGE_NT_HEADERS *nt;
    entry_fn e;
    void *prov = NULL;
    wgetenv_fn ge;
    v[0] = 0;
    if (!h) { out(L"LOAD FAILED\n"); ExitProcess(2); }
    /* the value a parent would pass on: VXLT_QT (Wine drops QT_* from Linux) */
    if (GetEnvironmentVariableW(L"VXLT_QT", v, 600) || GetLastError() != ERROR_ENVVAR_NOT_FOUND)
        SetEnvironmentVariableW(L"QT_QPA_PLATFORM", v);
    nt = (IMAGE_NT_HEADERS *)((BYTE *)h + ((IMAGE_DOS_HEADER *)h)->e_lfanew);
    e = (entry_fn)((BYTE *)h + nt->OptionalHeader.AddressOfEntryPoint);
    if (GetEnvironmentVariableW(L"VX_TRACE", v, 4)) {
        AddVectoredExceptionHandler(1, dbgprint);
        NtCurrentTeb()->Peb->BeingDebugged = 1;
    }
    e(h, 4 /* DLL_PROCESS_VERIFIER */, &prov);
    NtCurrentTeb()->Peb->BeingDebugged = 0;
    out(L"peb=");
    SetLastError(0); if (GetEnvironmentVariableW(L"QT_QPA_PLATFORM", v, 600) || GetLastError() != ERROR_ENVVAR_NOT_FOUND) out(v); else out(L"(unset)");
    out(L" msvcrt=");
    m = LoadLibraryW(L"msvcrt.dll");
    ge = m ? (wgetenv_fn)GetProcAddress(m, "_wgetenv") : NULL;
    if (ge && ge(L"QT_QPA_PLATFORM")) out(ge(L"QT_QPA_PLATFORM")); else out(L"(unset)");
    out(prov ? L" prov=yes\n" : L" prov=no\n");
    ExitProcess(0);
}
