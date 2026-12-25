/* victim.c - a program whose folder holds a planted DLL with the name of one of VistaExt's
 * (tests/vm/cases/plant.cmd). Prints where kernelvx.dll and uservx.dll were loaded from. */
#include <windows.h>
static void out(const WCHAR *s)
{
    char b[600]; DWORD w; int n = 0;
    while (s[n] && n < 599) { b[n] = (char)s[n]; n++; }
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), b, n, &w, NULL);
}
static void where(const WCHAR *name)
{
    static WCHAR p[600];
    HMODULE m = GetModuleHandleW(name);
    p[0] = 0;
    if (m) GetModuleFileNameW(m, p, 600);
    out(name); out(L"="); out(m ? p : L"(not loaded)"); out(L"\r\n");
}
void start(void)
{
    HMODULE u = LoadLibraryW(L"user32.dll");
    FARPROC f = u ? GetProcAddress(u, "GetDpiForWindow") : NULL;        /* (VistaExt's: uservx.dll is loaded for it) */
    where(L"kernelvx.dll"); where(L"uservx.dll");
    out(f ? L"GetDpiForWindow=yes\r\n" : L"GetDpiForWindow=no\r\n");
    ExitProcess(0);
}
