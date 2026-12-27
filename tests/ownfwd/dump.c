/* dump.exe: loads the program's own dbghelp.dll, which passes MiniDumpWriteDump on to VistaExt's dbgcvx.dll, and
 * writes a dump with it. dbgcvx.dll must use Windows' own dbghelp.dll, not this one again. */
#include <windows.h>
#include <dbghelp.h>
extern int __cdecl printf(const char *, ...);
typedef BOOL (WINAPI *write_t)(HANDLE, DWORD, HANDLE, MINIDUMP_TYPE, void *, void *, void *);
typedef BOOL (WINAPI *read_t)(PVOID, ULONG, PMINIDUMP_DIRECTORY *, PVOID *, ULONG *);
int __cdecl main(void)
{
    HMODULE m = LoadLibraryA("dbghelp.dll");
    write_t w = (write_t)GetProcAddress(m, "MiniDumpWriteDump");
    read_t r = (read_t)GetProcAddress(m, "MiniDumpReadDumpStream");
    HANDLE f = CreateFileA("t.dmp", GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    PMINIDUMP_DIRECTORY d = NULL;
    PVOID s = NULL, v;
    ULONG n = 0;
    BOOL a, b = FALSE;
    if (!w || !r) { printf("not found (%lu)\n", GetLastError()); ExitProcess(1); }
    a = w(GetCurrentProcess(), GetCurrentProcessId(), f, MiniDumpNormal, NULL, NULL, NULL);
    v = MapViewOfFile(CreateFileMappingA(f, NULL, PAGE_READONLY, 0, 0, NULL), FILE_MAP_READ, 0, 0, 0);
    if (v) b = r(v, SystemInfoStream, &d, &s, &n);
    printf("%s %s\n", a ? "written" : "not written", b && s && n >= sizeof(MINIDUMP_SYSTEM_INFO) ? "read" : "not read");
    ExitProcess(0);
}
