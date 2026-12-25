/* victim.c - imports functions that no Windows from Vista to 8.1 has, between others that all have. As a program
 * (tests/vm/cases/lacking.cmd: 0 = it started and every answer was right) and as a DLL (check(), also for
 * tests/lacking/run.sh). check(): 0, or the number of the first wrong answer. */
#include <windows.h>
#define I(t) __declspec(dllimport) t WINAPI
I(BOOL) CallEnclave(void *, void *, BOOL, void **);                      /* kernel32: BOOL */
I(BOOL) DeleteEnclave(void *);                                          /* (with others between them in the table) */
I(BOOL) LoadEnclaveImageA(void *, LPCSTR);
I(BOOL) TerminateEnclave(void *, BOOL);
I(HRESULT) QueryAuxiliaryCounterFrequency(PULONGLONG);                   /* kernel32: HRESULT */
I(BOOL) AllocateUserPhysicalPages2(HANDLE, PULONG_PTR, PULONG_PTR, void *, ULONG);
I(HRESULT) CfGetPlatformInfo(void *);                                    /* cldapi.dll: no such DLL */
I(void) CfCloseHandle(HANDLE);
I(void *) OpenClusterGroupSet(void *, LPCWSTR);                          /* clusapi: a handle */
I(DWORD) GetNodeClusterState(LPCWSTR, DWORD *);                          /* ... which every Windows has */
I(DWORD) FwpmNetEventSubscribe4(HANDLE, const void *, void *, void *, HANDLE *);

#ifdef _WIN64
#define SP(v) __asm__ __volatile__("mov %%rsp, %0" : "=r"(v))
#else
#define SP(v) __asm__ __volatile__("mov %%esp, %0" : "=r"(v))
#endif
#define ASK(n, call, want, err) do { ULONG_PTR a, b, r; SetLastError(77); SP(a); r = (ULONG_PTR)(call); SP(b); \
    if (a != b) return 100 + (n); if (r != (ULONG_PTR)(want)) return (n); if (GetLastError() != (err)) return 200 + (n); } while (0)

__declspec(dllexport) int __cdecl check(void)
{
    static char text[] = "abc";
    void *out = NULL;
    HANDLE h = NULL;
    ULONG_PTR n = 1;
    ULONGLONG f = 0;
    DWORD state = 99;
    if (lstrlenA(text) != 3) return 1;
    ASK(2, CallEnclave(NULL, NULL, FALSE, &out), FALSE, 120);
    ASK(3, (ULONG)QueryAuxiliaryCounterFrequency(&f), 0x80004001UL, 77);
    /* (VistaExt has this one: Windows' own older function refuses process NULL, with an error of its own) */
    { ULONG_PTR a, b; BOOL r; SetLastError(77); SP(a); r = AllocateUserPhysicalPages2(NULL, &n, &n, NULL, 0); SP(b);
      if (a != b) return 104; if (r) return 4; if (GetLastError() == 77) return 204; }
    ASK(5, (ULONG)CfGetPlatformInfo(&f), 0x80004001UL, 77);
    { ULONG_PTR a, b; SP(a); CfCloseHandle(NULL); SP(b); if (a != b) return 106; }
    ASK(7, OpenClusterGroupSet(NULL, L"x"), 0, 120);
    ASK(8, FwpmNetEventSubscribe4(NULL, NULL, NULL, NULL, &h), 120, 77);
    ASK(13, DeleteEnclave(NULL), FALSE, 120);
    ASK(14, LoadEnclaveImageA(NULL, "x"), FALSE, 120);
    ASK(15, TerminateEnclave(NULL, FALSE), FALSE, 120);
    if (!CloseHandle(CreateEventA(NULL, 0, 0, NULL))) return 16;
    if (GetNodeClusterState(NULL, &state) == 120) return 9;              /* (Windows' own is called, whatever it says) */
    if (GetCurrentProcessId() == 0 || lstrcmpA(text, "abc")) return 10;
    /* asked for by name they are still not there: a program with another way takes that */
    if (GetProcAddress(GetModuleHandleA("kernel32.dll"), "CallEnclave")) return 11;
    if (LoadLibraryA("cldapi.dll")) return 12;
    return 0;
}

#ifdef AS_EXE
void start(void)
{
    static const char hex[] = "0123456789";
    int r = check();
    char o[] = "answer 000\r\n";
    DWORD n;
    o[7] = hex[r / 100]; o[8] = hex[r / 10 % 10]; o[9] = hex[r % 10];
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), o, 12, &n, NULL);
    ExitProcess(r);
}
#else
BOOL WINAPI start(HINSTANCE h, DWORD why, void *p) { (void)h; (void)why; (void)p; return TRUE; }
#endif
