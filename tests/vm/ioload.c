/* ioload.c - how much VistaExt's background programs read and write.
 *   ioload watch <seconds> <name.exe>...   I/O of these processes over that time (operations and bytes, the
 *                                          "other" kind too: opening, listing), with their processor time
 *   ioload busy <seconds> <folder>         what a browser or game does: small writes, new files and renames
 *                                          in the folder, about 200 a second */
#include "../../src/common/vx.h"
#include "../../src/common/console.h"
#include <tlhelp32.h>
typedef struct { DWORD pid; WCHAR name[40]; IO_COUNTERS a; ULONGLONG cpu; HANDLE h; } one;
static one g[32]; static int g_n;
static DWORD number(const WCHAR *p) { DWORD v = 0; while (*p >= '0' && *p <= '9') v = v * 10 + (*p++ - '0'); return v; }
static ULONGLONG cpu(HANDLE h)
{
    FILETIME c, e, k, u;
    if (!GetProcessTimes(h, &c, &e, &k, &u)) return 0;
    return (((ULONGLONG)k.dwHighDateTime << 32) | k.dwLowDateTime) + (((ULONGLONG)u.dwHighDateTime << 32) | u.dwLowDateTime);
}
static void privilege(void)
{
    HANDLE t;
    TOKEN_PRIVILEGES p;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES, &t)) return;
    p.PrivilegeCount = 1; p.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    if (LookupPrivilegeValueW(NULL, L"SeDebugPrivilege", &p.Privileges[0].Luid)) AdjustTokenPrivileges(t, FALSE, &p, 0, NULL, NULL);
    CloseHandle(t);
}
int wmain(int argc, WCHAR **argv)
{
    if (argc > 3 && !vx_wcsicmp(argv[1], L"watch")) {
        HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        PROCESSENTRY32W pe; int i; DWORD secs = number(argv[2]);
        privilege();
        pe.dwSize = sizeof(pe);
        if (Process32FirstW(s, &pe)) do for (i = 3; i < argc; i++) if (!vx_wcsicmp(pe.szExeFile, argv[i]) && g_n < 32) {
            one *o = &g[g_n];
            if (!(o->h = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, pe.th32ProcessID))) { con_print(L"%s: cannot be looked at (%u)\r\n", pe.szExeFile, GetLastError()); continue; }
            o->pid = pe.th32ProcessID; vx_wcscpyn(o->name, pe.szExeFile, 40); GetProcessIoCounters(o->h, &o->a); o->cpu = cpu(o->h); g_n++;
        } while (Process32NextW(s, &pe));
        Sleep(secs * 1000);
        for (i = 0; i < g_n; i++) {
            IO_COUNTERS b;
            GetProcessIoCounters(g[i].h, &b);
            con_print(L"%s %u: in %u s: %u reads (%u KB), %u writes (%u KB), %u other, %u ms processor\r\n", g[i].name, g[i].pid, secs,
                      (DWORD)(b.ReadOperationCount - g[i].a.ReadOperationCount), (DWORD)(b.ReadTransferCount - g[i].a.ReadTransferCount) >> 10,
                      (DWORD)(b.WriteOperationCount - g[i].a.WriteOperationCount), (DWORD)(b.WriteTransferCount - g[i].a.WriteTransferCount) >> 10,
                      (DWORD)(b.OtherOperationCount - g[i].a.OtherOperationCount), (DWORD)(cpu(g[i].h) - g[i].cpu) / 10000);
        }
        return 0;
    }
    if (argc > 3 && !vx_wcsicmp(argv[1], L"busy")) {
        DWORD t0 = GetTickCount(), n = 0, secs = number(argv[2]), w; static BYTE b[4096]; WCHAR a[MAX_PATH], c[MAX_PATH];
        CreateDirectoryW(argv[3], NULL);
        for (; GetTickCount() - t0 < secs * 1000; n++) {
            HANDLE h;
            wsprintfW(a, L"%s\\f_%06u.tmp", argv[3], n % 500); wsprintfW(c, L"%s\\f_%06u", argv[3], n % 500);
            h = CreateFileW(a, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
            if (h != INVALID_HANDLE_VALUE) { WriteFile(h, b, sizeof(b), &w, NULL); CloseHandle(h); }
            MoveFileExW(a, c, MOVEFILE_REPLACE_EXISTING);
            if (argc < 5) Sleep(4);                          /* (a fourth word: as fast as it goes) */
        }
        con_print(L"busy: %u files\r\n", n);
        return 0;
    }
    return 2;
}
