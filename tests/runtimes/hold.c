/* hold <dll>: loads the DLL, says "loaded", and waits (until killed), so a
 * test can try to replace or remove a DLL a running program has loaded. */
#include <windows.h>

void start(void)
{
    WCHAR *c = GetCommandLineW();
    DWORD n;
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (*c == '"') { c++; while (*c && *c != '"') c++; if (*c) c++; }
    else while (*c && *c != ' ') c++;
    while (*c == ' ') c++;
    if (*c == '\'' || *c == '"') { WCHAR q = *c++, *e = c; while (*e && *e != q) e++; *e = 0; }
    if (!LoadLibraryExW(c, NULL, DONT_RESOLVE_DLL_REFERENCES)) { WriteFile(out, "not loaded\r\n", 12, &n, NULL); ExitProcess(1); }
    WriteFile(out, "loaded\r\n", 8, &n, NULL);
    Sleep(INFINITE);
}
