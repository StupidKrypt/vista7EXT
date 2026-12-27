/* fwds.exe [run <function>]: vxload's part that changes names, run on the program's own dbghelp.dll in memory; prints
 * where its passed-on functions go then. run: what loading and calling it does (after the change is written to the file). */
#include "../../src/vxload/vxload_int.h"
BOOL g_on = TRUE;
extern int __cdecl printf(const char *, ...);
int __cdecl main(void)
{
    BYTE *b = (BYTE *)LoadLibraryExA("dbghelp.dll", NULL, DONT_RESOLVE_DLL_REFERENCES);
    IMAGE_DATA_DIRECTORY *d;
    IMAGE_EXPORT_DIRECTORY *e;
    DWORD i, *f;
    if (!b) { printf("no dbghelp.dll\n"); ExitProcess(1); }
    rewrite(b);
    d = &RtlImageNtHeader((HMODULE)b)->OptionalHeader.DataDirectory[0];
    e = (void *)(b + d->VirtualAddress);
    f = (void *)(b + e->AddressOfFunctions);
    for (i = 0; i < e->NumberOfFunctions; i++)
        printf("%s ", f[i] - d->VirtualAddress < d->Size ? (const char *)b + f[i] : "code");
    printf("\n");
    ExitProcess(0);
}
