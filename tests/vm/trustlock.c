/* trustlock.c <signed file> <windows|vistaext> - signatures checked on one thread, and on another inside the
 * call Windows makes for each DLL it loads (LdrRegisterDllNotification), as Zoom does. Windows holds the loader's lock there;
 * Vista's bcrypt wants it while it holds its own. Exit 0: went on to the end; 9: stood still. */
#include "../../src/common/vx.h"
#include "../../src/common/console.h"
#include <wintrust.h>
#include <softpub.h>
typedef LONG (WINAPI *trust_fn)(HWND, GUID *, LPVOID);
static trust_fn trust;
static WCHAR file[MAX_PATH];
static volatile LONG inside, beside, stop, last;
static LONG check(void)
{
    static const GUID a = { 0xaac56b, 0xcd44, 0x11d0, { 0x8c, 0xc2, 0, 0xc0, 0x4f, 0xc2, 0x95, 0xee } };
    GUID g = a; WINTRUST_FILE_INFO f; WINTRUST_DATA d; LONG r;
    vx_memset(&f, 0, sizeof(f)); f.cbStruct = sizeof(f); f.pcwszFilePath = file;
    vx_memset(&d, 0, sizeof(d)); d.cbStruct = sizeof(d); d.dwUIChoice = 2; d.dwUnionChoice = 1; d.pFile = &f; d.dwStateAction = 1; d.dwProvFlags = 0x1000;
    r = trust(NULL, &g, &d); d.dwStateAction = 2; trust(NULL, &g, &d);
    return r;
}
static VOID CALLBACK told(ULONG why, const void *data, void *ctx) 
{
    static DWORD at;                                         /* (a check may load DLLs itself; the loader's lock guards this) */
    if (why != 1 || at == GetCurrentThreadId()) return;
    at = GetCurrentThreadId(); last = check(); at = 0;
    InterlockedIncrement(&inside);
}
static DWORD WINAPI other(void *p) { while (!stop) { check(); InterlockedIncrement(&beside); } return 0; }
static DWORD WINAPI loads(void *p) { while (!stop) { HMODULE m = LoadLibraryA("wmi.dll"); if (m) FreeLibrary(m); m = LoadLibraryA("msimg32.dll"); if (m) FreeLibrary(m); } return 0; }
int wmain(int c, WCHAR **v)
{
    LONG (WINAPI *reg)(ULONG, void *, void *, void **) = (void *)GetProcAddress(GetModuleHandleA("ntdll"), "LdrRegisterDllNotification");
    int own = c > 2 && v[2][0] == 'v', i, n = 20, still = 0; void *ck; LONG a = -1, b = -1;
    if (c < 2) return 2; vx_wcscpyn(file, v[1], MAX_PATH);
    trust = (trust_fn)GetProcAddress(LoadLibraryA(own ? "wintrvx.dll" : "wintrust.dll"), "WinVerifyTrust");
    if (!trust || !reg) { con_print(L"no function\r\n"); return 2; }
    con_print(L"starts\r\n"); check(); con_print(L"one check done\r\n");
    reg(0, told, NULL, &ck); con_print(L"asked to be told\r\n");
    CreateThread(NULL, 0, loads, NULL, 0, NULL); CreateThread(NULL, 0, other, NULL, 0, NULL);
    for (i = 0; i < n && still < 8; i++) { Sleep(1000); if (inside == a && beside == b) still++; else still = 0; a = inside; b = beside; }
    con_print(L"%s: %d checks inside, %d beside, result 0x%08x: %s\r\n", own ? L"vistaext" : L"windows", a, b, last, still >= 8 ? L"STANDS STILL" : L"went on");
    if (c > 3 && still >= 8) Sleep(90000);                    /* ("stay": to be looked at) */
    TerminateProcess(GetCurrentProcess(), still >= 8 ? 9 : 0);
    return 0;
}
