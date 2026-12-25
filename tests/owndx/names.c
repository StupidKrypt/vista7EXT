/* names.exe: vxload's part that changes imports, run on game.exe in memory; prints the DLLs it then names.
 * It lies in the game's folder, so "the program's own folder" is that one. */
#include "../../src/vxload/vxload_int.h"
BOOL g_on = TRUE;
extern int __cdecl printf(const char *, ...);
int __cdecl main(void)
{
    BYTE *b = (BYTE *)LoadLibraryExA("game.exe", NULL, DONT_RESOLVE_DLL_REFERENCES);
    IMAGE_IMPORT_DESCRIPTOR *id;
    if (!b) { printf("no game.exe\n"); ExitProcess(1); }
    rewrite(b);
    for (id = (void *)(b + RtlImageNtHeader((HMODULE)b)->OptionalHeader.DataDirectory[1].VirtualAddress); id->Name; id++)
        printf("%s ", (const char *)b + id->Name);
    printf("\n");
    ExitProcess(0);
}
