/* What the list of Microsoft's missing parts (src/common/prereq.h) says, on standard output: links as the windows
 * show them ("links"), or as the reports do. For tests/runtimes/prereq.sh. */
#include "../../src/common/vx.h"
#include "../../src/common/console.h"
/* (Wine's kernel32 has the function that 7 gets with an update) */
static FARPROC old_kernel(HMODULE m, LPCSTR n) { return lstrcmpA(n, "SetDefaultDllDirectories") ? GetProcAddress(m, n) : NULL; }
#define GetProcAddress old_kernel
#include "../../src/common/prereq.h"
static WCHAR g_t[PREREQ_CCH];
int wmain(int argc, WCHAR **argv)
{
    prereq_list(g_t, PREREQ_CCH, argc > 1 && !vx_wcsicmp(argv[1], L"links"));
    {   /* (con_print has less room than this list) */
        static char u[24000];
        DWORD n = WideCharToMultiByte(CP_UTF8, 0, g_t, -1, u, sizeof(u), NULL, NULL), put;
        if (n) WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), u, n - 1, &put, NULL);
    }
    return 0;
}
