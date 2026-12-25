/* user.c - loads victim.dll as programs load DLLs of their own, and asks it */
#include <windows.h>
void start(void)
{
    HMODULE h = LoadLibraryA("victim.dll");
    int (__cdecl *check)(void) = h ? (void *)GetProcAddress(h, "check") : NULL;
    ExitProcess(check ? check() : h ? 98 : 99);
}
