/* walk.c - vxload's part that changes import tables (src/vxload/imports.c, lacking.c, apisets.c, util.c), run on
 * victim.dll in memory; then its imports are resolved as Windows' loader does it, and victim.dll is asked.
 * Prints one line: "ok" or what went wrong. (Mechanics only: the real loader is tested in VMs.) */
#include "../../src/vxload/vxload_int.h"
BOOL g_on = TRUE;
extern int __cdecl printf(const char *, ...);
#define BAD(...) do { printf(__VA_ARGS__); printf("\n"); ExitProcess(1); } while (0)

static IMAGE_DATA_DIRECTORY *dir1(BYTE *b) { return &RtlImageNtHeader((HMODULE)b)->OptionalHeader.DataDirectory[1]; }

static BOOL one_list(void) { const char *c = GetCommandLineA(); int n = lstrlenA(c); return n > 8 && !lstrcmpA(c + n - 8, "one-list"); }

int __cdecl main(void)                                         /* (the entry itself: no arguments) */
{
    static BYTE before[1 << 20];
    BYTE *b = (BYTE *)LoadLibraryExA("victim.dll", NULL, DONT_RESOLVE_DLL_REFERENCES);
    IMAGE_IMPORT_DESCRIPTOR *id;
    int (__cdecl *check)(void), r, no = 0, n = 0;
    DWORD size, old, rva;
    if (!b) BAD("victim.dll: %lu", GetLastError());
    size = RtlImageNtHeader((HMODULE)b)->OptionalHeader.SizeOfImage;
    if (one_list())                                            /* as old linkers do it: no list of names beside the addresses */
        for (id = (void *)(b + dir1(b)->VirtualAddress); id->Name; id++) {
            DWORD o;
            VirtualProtect(id, sizeof(*id), PAGE_READWRITE, &o);
            id->OriginalFirstThunk = 0;
        }
    rewrite(b);
    if (size > sizeof(before)) BAD("too big");
    for (rva = 0; rva < size; rva += 4096) VirtualProtect(b + rva, 4096, PAGE_EXECUTE_READWRITE, &old);
    rva = dir1(b)->VirtualAddress;
    rewrite(b);                                                /* a second time: nothing more */
    if (dir1(b)->VirtualAddress != rva) BAD("changed twice");
    for (id = (void *)(b + rva); id->Name && id->FirstThunk; id++, n++) {
        const char *dll = (const char *)b + (SIZE_T)id->Name;
        /* Windows (seen on 7 and 8) ignores a list of names outside the image and reads the addresses' own place instead */
        BOOL inside = id->OriginalFirstThunk >= RtlImageNtHeader((HMODULE)b)->OptionalHeader.SizeOfHeaders && id->OriginalFirstThunk < size;
        ULONG_PTR *in = (void *)(b + (inside ? id->OriginalFirstThunk : id->FirstThunk)), *out = (void *)(b + id->FirstThunk);
        HMODULE m = LoadLibraryA(dll);
        if (!lstrcmpiA(dll, "vxno.dll")) no++;
        if (!m) BAD("no %s", dll);
        if (!*out) BAD("%s: an import address that is 0 (Windows skips such a table)", dll);
        for (; *in; in++, out++) {
            const char *fn = (const char *)b + (*in & 0x7FFFFFFF) + 2;
            FARPROC p = (LONG_PTR)*in < 0 ? GetProcAddress(m, (LPCSTR)(*in & 0xFFFF)) : GetProcAddress(m, fn);
            if (!p) BAD("no %s in %s", fn, dll);
            *out = (ULONG_PTR)p;
        }
    }
    if (!no) BAD("nothing goes to vxno.dll");
    check = (void *)GetProcAddress((HMODULE)b, "check");
    r = check();
    if (r && r != 11 && r != 12) BAD("answer %d is wrong", r);     /* (Wine may have these) */
    printf("ok\n");
    ExitProcess(0);
}
