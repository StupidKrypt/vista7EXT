/* walk.c - vxload's part that changes import tables (src/vxload/imports.c, lacking.c, apisets.c, util.c), run on
 * victim.dll in memory; then its imports are resolved as Windows' loader does it, and victim.dll is asked.
 * Prints one line: "ok" or what went wrong. (Mechanics only: the real loader is tested in VMs.) */
#include "../../src/vxload/vxload_int.h"
BOOL g_on = TRUE;
extern int __cdecl printf(const char *, ...);
#define BAD(...) do { printf(__VA_ARGS__); printf("\n"); ExitProcess(1); } while (0)

static IMAGE_DATA_DIRECTORY *dir1(BYTE *b) { return &RtlImageNtHeader((HMODULE)b)->OptionalHeader.DataDirectory[1]; }

static BOOL one_list(void) { const char *c = GetCommandLineA(); int n = lstrlenA(c); return n > 8 && !lstrcmpA(c + n - 8, "one-list"); }

static BOOL is_arg(const char *a) { const char *c = GetCommandLineA(); int n = lstrlenA(c), k = lstrlenA(a); return n > k && !lstrcmpA(c + n - k, a); }

/* A .NET library for any processor, as it is in the memory of a 64-bit program: Windows has made its header a 64-bit
 * one, its import table is still the file's 32-bit one (mscoree.dll, which Windows leaves out). Read as a 64-bit one
 * it goes on into what follows, here to a name in a page that is not there: Avalonia.HarfBuzz.dll of ShareX 21. */
static LONG CALLBACK fell(EXCEPTION_POINTERS *x)
{
    if (x->ExceptionRecord->ExceptionCode != 0xC0000005) return EXCEPTION_CONTINUE_SEARCH;
    BAD("a .NET library: it reads at %p, which is not there", (void *)x->ExceptionRecord->ExceptionInformation[1]);
}
static void managed(DWORD flags)
{
    static const BYTE imports[] = {        /* at 0x6ac2 */
        0xea, 0x6a, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 4, 0x6b, 0, 0, 0, 0x20, 0, 0,  0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        0xf6, 0x6a, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, '_', 'C', 'o', 'r', 'D', 'l', 'l', 'M', 'a', 'i', 'n', 0,
        'm', 's', 'c', 'o', 'r', 'e', 'e', '.', 'd', 'l', 'l', 0, 0, 0, 0, 0, 0, 0, 0xff, 0x25, 0, 0x20, 0, 0x10, 0, 0, 0, 0 };
    BYTE *b = VirtualAlloc(NULL, 0xC000, MEM_RESERVE, PAGE_NOACCESS);
    IMAGE_DOS_HEADER *d = (void *)b;
    IMAGE_NT_HEADERS *nh = (void *)(b + 0x80);
    IMAGE_COR20_HEADER *cor = (void *)(b + 0x2008);
    DWORD i;
    if (!b || !VirtualAlloc(b, 0x1000, MEM_COMMIT, PAGE_READWRITE) || !VirtualAlloc(b + 0x2000, 0x5000, MEM_COMMIT, PAGE_READWRITE)) BAD("no memory");
    d->e_magic = IMAGE_DOS_SIGNATURE; d->e_lfanew = 0x80;
    nh->Signature = IMAGE_NT_SIGNATURE;
    nh->FileHeader.SizeOfOptionalHeader = sizeof(nh->OptionalHeader);
    nh->OptionalHeader.Magic = IMAGE_NT_OPTIONAL_HDR_MAGIC;
    nh->OptionalHeader.SizeOfImage = 0xC000; nh->OptionalHeader.SizeOfHeaders = 0x200;
    nh->OptionalHeader.NumberOfRvaAndSizes = 16;
    nh->OptionalHeader.DataDirectory[1].VirtualAddress = 0x6ac2; nh->OptionalHeader.DataDirectory[1].Size = 0x4f;
    nh->OptionalHeader.DataDirectory[14].VirtualAddress = 0x2008; nh->OptionalHeader.DataDirectory[14].Size = sizeof(*cor);
    cor->cb = sizeof(*cor); cor->Flags = flags;
    for (i = 0; i < sizeof(imports); i++) b[0x6ac2 + i] = imports[i];
    AddVectoredExceptionHandler(1, fell);
    rewrite(b);
    for (i = 0; i < sizeof(imports); i++) if (b[0x6ac2 + i] != imports[i]) BAD("a .NET library: changed at %lx", 0x6ac2 + i);
    printf("ok\n");
    ExitProcess(0);
}

int __cdecl main(void)                                         /* (the entry itself: no arguments) */
{
    static BYTE before[1 << 20];
    BYTE *b = (BYTE *)LoadLibraryExA("victim.dll", NULL, DONT_RESOLVE_DLL_REFERENCES);
    IMAGE_IMPORT_DESCRIPTOR *id;
    int (__cdecl *check)(void), r, no = 0, n = 0;
    DWORD size, old, rva;
    if (is_arg("managed")) managed(1 /* only .NET code in it */);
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
