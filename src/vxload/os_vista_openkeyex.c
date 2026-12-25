/* vxload: the part for Windows Vista (build.sh builds it into that one only;
 * see vxload.c for the rest). */
#include "vxload_int.h"

/* ---- Vista: NtOpenKeyEx in ntdll's export table --------------------------------
 * NtOpenKeyEx came with Windows 7. A program that imports it, or asks
 * GetProcAddress, gets ntvx's. Gecko's sandbox does neither: before a child runs,
 * the browser reads ntdll's export table itself, to put its own code in place of
 * that system call in the child. A name that is not there is an impossible case to
 * it, and it ends the browser (Firefox 160: chromium-shim/.../registry_dispatcher.cc
 * SetupService, service_resolver.cc ResolveTarget "NOTREACHED()"; Firefox 52, the
 * last for Vista, asked for the version first). Every tab needs it: each has rules
 * for the registry.
 *
 * So the table in this process gets the name. It has to lead to a system call's
 * code in ntdll, at the same place in the child, that nothing in the child needs
 * untouched: NtOpenKeyTransacted's. It has the same number of parameters and the
 * first three are the same, so a child that does open a key in a transaction still
 * can: the sandbox tries the original first, with what it was given.
 * Whoever asks GetProcAddress still gets ntvx's NtOpenKeyEx (kernelvx/modules.c);
 * no DLL of Vista's asks for it (searched).
 *
 * The names are sorted, so both lists are copied with one entry more. The table
 * holds distances from ntdll's start, forward and below 4 GB: that is where the
 * copies go. */
static BOOL comes_after(const char *a, const char *b)
{
    while (*a && *a == *b) a++, b++;
    return (BYTE)*a > (BYTE)*b;
}

void list_open_key_ex(void)
{
    static const char added[] = "NtOpenKeyEx", like[] = "NtOpenKeyTransacted";
    LDR_DATA_TABLE_ENTRY *m = find_module(L"ntdll.dll");
    BYTE *base = m ? m->DllBase : NULL, *copy = NULL;
    IMAGE_DATA_DIRECTORY *dd = base ? directories(base) : NULL;
    IMAGE_EXPORT_DIRECTORY *ed;
    DWORD *names, *new_names, n, i, at, code = (DWORD)-1, rva;
    WORD *ords, *new_ords;
    SIZE_T size;
    ULONG old;
    if (!dd || !dd->VirtualAddress) return;
    ed = (void *)(base + dd->VirtualAddress);
    names = (DWORD *)(base + ed->AddressOfNames);
    ords = (WORD *)(base + ed->AddressOfNameOrdinals);
    n = ed->NumberOfNames;
    for (i = 0, at = n; i < n; i++) {
        const char *s = (const char *)base + names[i];
        if (seq(s, added)) return;
        if (seq(s, like)) code = i;
        if (at == n && comes_after(s, added)) at = i;                 /* its place */
    }
    if (code == (DWORD)-1) { trace("not in ntdll:", like, NULL); return; }
    size = (n + 1) * (sizeof(DWORD) + sizeof(WORD)) + sizeof(added);
#ifdef _WIN64
    {
        ULONG_PTR a = ((ULONG_PTR)base + m->SizeOfImage + 0xFFFF) & ~(ULONG_PTR)0xFFFF;
        for (; !copy && a - (ULONG_PTR)base < 0x7FFF0000; a += 0x10000) {
            void *p = (void *)a;
            SIZE_T sz = size;
            if (NtAllocateVirtualMemory(NtCurrentProcess(), &p, 0, &sz, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) >= 0) copy = p;
        }
    }
#else
    {   /* (32-bit: the sum wraps round, any place will do) */
        SIZE_T sz = size;
        if (NtAllocateVirtualMemory(NtCurrentProcess(), (void **)&copy, 0, &sz, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) < 0) copy = NULL;
    }
#endif
    if (!copy) { trace("no room for ntdll's names", NULL, NULL); return; }
    new_names = (DWORD *)copy;
    new_ords = (WORD *)(new_names + n + 1);
    for (i = 0; i <= n; i++) {
        if (i == at) { new_ords[i] = ords[code]; continue; }
        new_names[i] = names[i - (i > at)];
        new_ords[i] = ords[i - (i > at)];
    }
    for (i = 0; i < sizeof(added); i++) ((char *)(new_ords + n + 1))[i] = added[i];
    new_names[at] = (DWORD)((BYTE *)(new_ords + n + 1) - base);
    { void *p = copy; NtProtectVirtualMemory(NtCurrentProcess(), &p, &size, PAGE_READONLY, &old); }
    /* (nobody reads it in between: the process has one thread yet) */
    rva = (DWORD)((BYTE *)new_ords - base);
    poke(&ed->AddressOfNameOrdinals, &rva, sizeof(rva));
    rva = (DWORD)((BYTE *)new_names - base);
    poke(&ed->AddressOfNames, &rva, sizeof(rva));
    i = n + 1;
    poke(&ed->NumberOfNames, &i, sizeof(i));
    trace("ntdll's export table lists", added, like);
}
