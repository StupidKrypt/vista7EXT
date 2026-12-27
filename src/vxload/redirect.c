/* redirect.c - a function of Windows goes to VistaExt's, in this process only.
 *
 * Two ways. For a DLL's function (redirect): the DLL's export entry is pointed at VistaExt's function, so every DLL
 * loaded from now on (and GetProcAddress) gets it; DLLs already loaded get
 * their import entries changed. This does not change Windows' code.
 * For one of ntdll's system calls (stub_hook): a jump at its start. */
#include "vxload_int.h"

/* Both reach 2 GB at most on x64: a small jump, placed that near to the DLL, goes on
 * to the function. (A DLL that is unloaded and loaded again gets the same ones.)
 * Not right after the DLL: Windows gives each DLL one place for all programs, side by
 * side in an order made anew at each start, so there another DLL belongs. Up to 1.9 it
 * was there, and at some starts user32.dll was moved, which Windows calls at its usual
 * place. Vista and 7 deal the places out in two areas of 640 MB, so 1.25 GB up is
 * behind either. Windows 8 and 8.1 begin somewhere below the end of memory and go down:
 * where there is no 1.25 GB up, the end of memory is above them. So from there down;
 * the spot after the DLL is the last resort. */
#ifdef _WIN64
#define PAST_THE_DLLS 0x50000000
/* where programs' memory ends: 8 TB, on Windows 8.1 128 TB */
#define USER_END(base) ((ULONG_PTR)(base) < 0x80000000000 ? (ULONG_PTR)0x7FFFFFF0000 : (ULONG_PTR)0x7FFFFFFF0000)
#endif
static void *jump_near_ex(BYTE *base, SIZE_T size, void *target, BOOL allow_below)
{
#ifdef _WIN64
    enum { DLLS = 16 };
    static RTL_SRWLOCK lock = RTL_SRWLOCK_INIT;
    static BYTE *pages[DLLS], *owner[DLLS];
    static SIZE_T used[DLLS];
    unsigned i;
    BYTE *p = NULL;
    BYTE code[16] = { 0xFF, 0x25, 0, 0, 0, 0 };                    /* jmp [rip+0] */
    RtlAcquireSRWLockExclusive(&lock);
    for (i = 0; i < DLLS && owner[i] && owner[i] != base; i++) ;
    if (i == DLLS) { RtlReleaseSRWLockExclusive(&lock); return NULL; }
    for (p = pages[i]; p && p < pages[i] + used[i]; p += 16)
        if (*(void **)(p + 6) == target) { RtlReleaseSRWLockExclusive(&lock); return p; }
    if (!owner[i]) {
        /* PE export RVAs are unsigned 32-bit offsets from base, so export_hook
         * requires a page strictly above base. Signed rel32 jumps (stub_hook on
         * high-VA Win8/8.1 ntdll) may also allocate within 2 GB below base. */
        ULONG_PTR first = ((ULONG_PTR)base + size + 0xFFFF) & ~(ULONG_PTR)0xFFFF;
        ULONG_PTR far_up = ((ULONG_PTR)base + PAST_THE_DLLS) & ~(ULONG_PTR)0xFFFF;
        ULONG_PTR hi = (ULONG_PTR)base + 0x7FFF0000, a = far_up;
        BOOL down = FALSE;
        if (hi > USER_END(base)) hi = USER_END(base);
        if (a < first) a = first;
        for (;;) {
            void *q;
            SIZE_T sz = 4096;
            if (!down && a >= hi) { down = TRUE; a = hi; }
            if (down && (a -= 0x10000) < first) break;
            q = (void *)a;
            if (NtAllocateVirtualMemory(NtCurrentProcess(), &q, 0, &sz, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READ) >= 0) {
                pages[i] = q;
                owner[i] = base;
                break;
            }
            if (!down) a += 0x10000;
        }
        if (!owner[i] && allow_below && (ULONG_PTR)base > 0x20000) {
            ULONG_PTR lo = (ULONG_PTR)base > 0x7FFF0000 ? (ULONG_PTR)base - 0x7FFF0000 : 0x10000;
            for (a = ((ULONG_PTR)base - 0x10000) & ~(ULONG_PTR)0xFFFF; a >= lo; a -= 0x10000) {
                void *q = (void *)a;
                SIZE_T sz = 4096;
                if (NtAllocateVirtualMemory(NtCurrentProcess(), &q, 0, &sz, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READ) >= 0) {
                    pages[i] = q;
                    owner[i] = base;
                    break;
                }
                if (a < 0x10000) break;
            }
        }
        if (!owner[i]) { RtlReleaseSRWLockExclusive(&lock); return NULL; }
    }
    if (used[i] + 16 > 4096) { RtlReleaseSRWLockExclusive(&lock); return NULL; }
    p = pages[i] + used[i];
    *(void **)(code + 6) = target;
    poke(p, code, 14);
    used[i] += 16;
    RtlReleaseSRWLockExclusive(&lock);
    return p;
#else
    (void)base; (void)size; (void)allow_below;
    return target;
#endif
}

static void *jump_near(BYTE *base, SIZE_T size, void *target)
{
    return jump_near_ex(base, size, target, FALSE);
}

/* the export table's entry for a function of the DLL; NULL: not there, or
 * forwarded to another DLL. Read from the table itself: while a DLL is being
 * loaded, the loader must not be asked. LdrGetProcedureAddress runs the start
 * code of every loaded DLL that still waits for it (ntdll of Vista SP2,
 * disassembled), here before all they need is there: setupapi.dll was left
 * without its heap, in programs Vista's own compatibility layer loads it into. */
DWORD *export_entry(BYTE *base, const char *name, DWORD *size)
{
    IMAGE_DATA_DIRECTORY *dd = directories(base);
    IMAGE_EXPORT_DIRECTORY *ed;
    DWORD *names, *funcs, i, rva;
    WORD *ords;
    if (!dd || !dd->VirtualAddress) return NULL;
    ed = (void *)(base + dd->VirtualAddress);
    names = (DWORD *)(base + ed->AddressOfNames);
    ords = (WORD *)(base + ed->AddressOfNameOrdinals);
    funcs = (DWORD *)(base + ed->AddressOfFunctions);
    for (i = 0; i < ed->NumberOfNames; i++) {
        if (!seq((const char *)base + names[i], name)) continue;
        rva = funcs[ords[i]];
        if (rva >= dd->VirtualAddress && rva < dd->VirtualAddress + dd->Size) return NULL;    /* a forwarder */
        *size = RtlImageNtHeader((HMODULE)base)->OptionalHeader.SizeOfImage;
        return &funcs[ords[i]];
    }
    return NULL;
}

/* point the export "name" of the DLL at "hook"; returns the real function.
 * *real is set first: once the export entry points at the hook, another
 * thread's GetProcAddress can reach it, and the hook calls *real. */
void *export_hook(BYTE *base, const char *name, void *hook, void **real)
{
    DWORD size, rva, nr, *entry = export_entry(base, name, &size);
    BYTE *j;
    if (!entry || !(j = jump_near(base, size, hook))) return NULL;
    rva = *entry;
    if (!*real) *real = base + rva;
    nr = (DWORD)((BYTE *)j - base);
    poke(entry, &nr, sizeof(nr));
    return base + rva;
}

/* import entries of loaded DLLs that hold one of "real": now its "hook" */
void import_hook(void *const *real, void *const *hook, unsigned n)
{
    LIST_ENTRY *head = &NtCurrentTeb()->Peb->LdrData->InLoadOrderModuleList, *e;
    HMODULE self = NULL;
    unsigned i;
    RtlPcToFileHeader((void *)import_hook, (void **)&self);
    for (e = head->Flink; e && e != head; e = e->Flink) {
        LDR_DATA_TABLE_ENTRY *m = CONTAINING_RECORD(e, LDR_DATA_TABLE_ENTRY, InLoadOrderLinks);
        BYTE *base = m->DllBase;
        IMAGE_DATA_DIRECTORY *dir;
        IMAGE_IMPORT_DESCRIPTOR *id;
        IMAGE_NT_HEADERS *nt;
        DWORD size, ndir;
        if (!base || (HMODULE)base == self || !(dir = directories(base)) || !(nt = RtlImageNtHeader((HMODULE)base))) continue;
        /* (a packed program's tables can be anything: imports.c, rewrite_image) */
        size = nt->OptionalHeader.SizeOfImage;
        ndir = nt->OptionalHeader.NumberOfRvaAndSizes;
        if (ndir < 2 || only_dotnet(base, dir, ndir, size) || !rva_ok(size, dir[1].VirtualAddress, sizeof(*id))) continue;
        for (id = (void *)(base + dir[1].VirtualAddress); (ULONG_PTR)((BYTE *)(id + 1) - base) <= size && id->Name; id++) {
            void **iat = (void **)(base + id->FirstThunk);
            if (!rva_ok(size, id->FirstThunk, sizeof(void *))) continue;
            for (; (ULONG_PTR)((BYTE *)(iat + 1) - base) <= size && *iat; iat++)
                for (i = 0; i < n; i++)
                    if (*iat == real[i]) {
                        poke(iat, &hook[i], sizeof(void *));
                        trace_w("import entry redirected in", m->BaseDllName.Buffer, m->BaseDllName.Length / 2);
                        break;
                    }
        }
    }
}

void redirect(BYTE *dll, const char *name, void *hook, void **real)
{
    void *r = export_hook(dll, name, hook, real);
    if (!r) return;
    import_hook(&r, &hook, 1);
    trace("redirected", name, NULL);
}

/* A system call's code in ntdll is a short stub that does not depend on where
 * it runs, so it is copied, and the original gets a jump to VistaExt's function
 * at its start. Every caller then goes through it, also code that kept the
 * address from before (Windows' own DLLs do). Only known shapes are changed:
 *   x64:         mov r10,rcx / mov eax,N / syscall / ret
 *   x86:         mov eax,N / mov edx,7FFE0300h / call [edx] / ret 14h
 *   x86 (WOW64): mov eax,N / mov ecx,M (or xor ecx,ecx) / lea edx,[esp+4] /
 *                call fs:[0C0h] / add esp,4 / ret 14h
 * and Windows 8's 32-bit stub on 64-bit Windows (read from its SysWOW64\ntdll.dll):
 *   x86 (WOW64): mov eax,N / call fs:[0C0h] / ret n
 * (Windows 8's x64 stub has the x64 shape above.) Windows 8.1 (32-bit, read
 * from its System32\ntdll.dll, build 9600): its own sysenter call, reached by
 * a relative call 3 bytes on (so the copy still works anywhere):
 *   x86:         mov eax,N / call $+8 / ret n / mov edx,esp / sysenter / ret */
static SIZE_T stub_length(const BYTE *p)
{
#ifdef _WIN64
    if (p[0] == 0x4C && p[1] == 0x8B && p[2] == 0xD1 && p[3] == 0xB8 && p[8] == 0x0F && p[9] == 0x05 && p[10] == 0xC3) return 11;
#else
    if (p[0] != 0xB8) return 0;
    if (p[5] == 0xBA && p[10] == 0xFF && (p[11] == 0x12 || p[11] == 0xD2) && p[12] == 0xC2) return 15; /* native x86 (Vista/7 call [edx], 8.0 call edx) */
    if (p[5] == 0xB9 && p[10] == 0x8D && p[11] == 0x54 && p[12] == 0x24 && p[13] == 0x04 && p[14] == 0x64 &&
        p[15] == 0xFF && p[16] == 0x15 && p[21] == 0x83 && p[22] == 0xC4 && p[23] == 0x04 && p[24] == 0xC2) return 27;
    if (p[5] == 0x33 && p[6] == 0xC9 && p[7] == 0x8D && p[8] == 0x54 && p[9] == 0x24 && p[10] == 0x04 && p[11] == 0x64 &&
        p[12] == 0xFF && p[13] == 0x15 && p[18] == 0x83 && p[19] == 0xC4 && p[20] == 0x04 && p[21] == 0xC2) return 24;
    if (p[5] == 0x64 && p[6] == 0xFF && p[7] == 0x15 && p[8] == 0xC0 && p[9] == 0 && p[10] == 0 && p[11] == 0 && p[12] == 0xC2) return 15;
    if (p[5] == 0xE8 && p[6] == 3 && !p[7] && !p[8] && !p[9] && p[10] == 0xC2 && p[13] == 0x8B && p[14] == 0xD4 &&
        p[15] == 0x0F && p[16] == 0x34 && p[17] == 0xC3) return 18;                                  /* native 8.1 */
    /* 32-bit programs on 64-bit Vista (WOW64): as Windows 7's, without the
     * "add esp, 4" after the call (read from Vista SP2 x64's SysWOW64\ntdll.dll:
     * b8 <n> 33 c9 | b9 <x> 8d 54 24 04 64 ff 15 c0 00 00 00 c2 <args>) */
    if (p[5] == 0x33 && p[6] == 0xC9 && p[7] == 0x8D && p[8] == 0x54 && p[9] == 0x24 && p[10] == 0x04 && p[11] == 0x64 &&
        p[12] == 0xFF && p[13] == 0x15 && p[14] == 0xC0 && !p[15] && !p[16] && !p[17] && p[18] == 0xC2) return 21;
    if (p[5] == 0xB9 && p[10] == 0x8D && p[11] == 0x54 && p[12] == 0x24 && p[13] == 0x04 && p[14] == 0x64 && p[15] == 0xFF &&
        p[16] == 0x15 && p[17] == 0xC0 && !p[18] && !p[19] && !p[20] && p[21] == 0xC2) return 24;
#endif
    return 0;
}

/* ... or somebody was there first. The sandbox of Chromium, which Firefox and
 * Electron programs use too, writes over NtMapViewOfSection in its suspended child
 * before any code runs there (sandbox/win/src/interception.cc, PatchNtdll: in every
 * child in which it changes a DLL's exports): a jump to the sandbox's function,
 * which calls the original. Left alone, such a child got no imports on Windows 8
 * (os_win8_maphook.c). VistaExt's jump goes in front, its function calls the
 * sandbox's, and that still sees every DLL and can refuse it. These jumps name
 * their target by its address, so they run anywhere, and are copied like a stub:
 *   Chromium (resolver_64.cc, service_resolver_32.cc):
 *     x64:  mov rax,<its function> / jmp rax (once: push rax / ret)
 *     x86:  mov eax,N / mov edx,<its code> / jmp edx
 *   Firefox's own, against unwanted DLLs (mozglue/interceptor/PatcherDetour.h; over
 *   Chromium's on x64 it only changes the address there):
 *     x64:  mov r11,<its function> / jmp r11, or, with its code below 2 GB,
 *           mov eax,<its code> / movsxd rax,eax / jmp rax
 *     x86:  a jump by distance (stub_hook) */
static SIZE_T patched_length(const BYTE *p)
{
#ifdef _WIN64
    if (p[0] == 0x48 && p[1] == 0xB8 && ((p[10] == 0xFF && p[11] == 0xE0) || (p[10] == 0x50 && p[11] == 0xC3))) return 12;
    if (p[0] == 0x49 && p[1] == 0xBB && p[10] == 0x41 && p[11] == 0xFF && p[12] == 0xE3) return 13;
    if (p[0] == 0xB8 && p[5] == 0x48 && p[6] == 0x63 && p[7] == 0xC0 && p[8] == 0xFF && p[9] == 0xE0) return 10;
#else
    if (p[0] == 0xB8 && p[5] == 0xBA && p[10] == 0xFF && p[11] == 0xE2) return 12;
#endif
    return 0;
}

BOOL stub_hook(const char *name, void *hook, void **real)
{
    ANSI_STRING fn;
    BYTE *p = NULL, *copy = NULL, *target, jmp[5];
    SIZE_T len, i, sz = 4096;
    ULONG old;
    LDR_DATA_TABLE_ENTRY *m = find_module(L"ntdll.dll");
    fn.Buffer = (PCHAR)name; fn.Length = (USHORT)slen(name); fn.MaximumLength = fn.Length + 1;
    if (!m || LdrGetProcedureAddress((HMODULE)m->DllBase, &fn, 0, (void **)&p) < 0 || !p) return FALSE;
    if (p[0] == 0xE9) {                                            /* a jump by distance: where it goes */
        BYTE *to = p + 5 + *(const LONG *)(p + 1);
        /* VistaExt's own, from before: followed, the hook would call itself without end */
        if (to == (BYTE *)jump_near_ex(m->DllBase, m->SizeOfImage, hook, TRUE)) return TRUE;
        *real = to;
    } else {
        if (!(len = stub_length(p)) && !(len = patched_length(p))) { trace("unknown code, left alone:", name, NULL); return FALSE; }
        /* the original stub, copied (it runs anywhere) */
        if (NtAllocateVirtualMemory(NtCurrentProcess(), (void **)&copy, 0, &sz, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) < 0)
            return FALSE;
        for (i = 0; i < len; i++) copy[i] = p[i];
        NtProtectVirtualMemory(NtCurrentProcess(), (void **)&copy, &sz, PAGE_EXECUTE_READ, &old);
        *real = copy;
    }
    /* a 5-byte jump at its start: to the hook (x86), or to a jump to it
     * placed within 2 GB of ntdll (x64, searching both above and below base) */
    if (!(target = jump_near_ex(m->DllBase, m->SizeOfImage, hook, TRUE))) {
        SIZE_T fsz = 0;
        if (copy) NtFreeVirtualMemory(NtCurrentProcess(), (void **)&copy, &fsz, MEM_RELEASE);
        *real = NULL;
        return FALSE;
    }
    jmp[0] = 0xE9;
    *(LONG *)(jmp + 1) = (LONG)(target - (p + 5));
    poke(p, jmp, 5);
    trace("its code now goes to VistaExt's:", name, NULL);
    return TRUE;
}
