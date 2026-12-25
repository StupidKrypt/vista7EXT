/* ask.exe: kernelvx's GetProcAddress, asked for a function of the dxgi.dll and d3d11.dll in this folder (with
 * nothing there: Windows'): from which DLL does the answer come? */
#include <windows.h>
extern int __cdecl printf(const char *, ...);
typedef FARPROC (WINAPI *gpa_t)(HMODULE, LPCSTR);
static void one(gpa_t gpa, const char *dll, const char *fn)
{
    char p[MAX_PATH], *f = p, *c;
    HMODULE m = NULL;
    FARPROC a = gpa(LoadLibraryA(dll), fn);
    if (!a || !GetModuleHandleExA(6, (LPCSTR)a, &m) || !GetModuleFileNameA(m, p, MAX_PATH)) { printf("none "); return; }
    for (c = p; *c; c++) if (*c == '\\') f = c + 1;
    printf("%s ", f);
}
int __cdecl main(void)
{
    gpa_t gpa = (gpa_t)GetProcAddress(LoadLibraryA("kernelvx.dll"), "GetProcAddress");
    one(gpa, "dxgi.dll", "CreateDXGIFactory1");
    one(gpa, "d3d11.dll", "D3D11CreateDevice");
    printf("\n");
    ExitProcess(0);
}
