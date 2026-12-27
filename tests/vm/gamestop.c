/* gamestop.exe [dll]  loads that DLL from its folder (or MTA\ below it) and calls its "stop",
 * which reads address 0. Built twice: as the program and (-DDLL) as the DLL. */
#include <windows.h>
#ifdef DLL
__declspec(dllexport) int stop(void) { return *(volatile int *)0; }
BOOL WINAPI DllMainCRTStartup(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }
#else
void WinMainCRTStartup(void)
{
    const char *c = GetCommandLineA();
    char p[MAX_PATH], *e;
    HMODULE m;
    int (*f)(void);
    while (*c && *c != ' ') c++;
    while (*c == ' ') c++;
    GetModuleFileNameA(NULL, p, MAX_PATH);
    for (e = p + lstrlenA(p); e > p && e[-1] != '\\'; e--) ;
    lstrcpyA(e, c);
    m = LoadLibraryA(p);
    f = m ? (int (*)(void))(void *)GetProcAddress(m, "stop") : NULL;
    ExitProcess(f ? f() : 3);
}
#endif
