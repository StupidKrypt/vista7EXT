/* vxload: a program imports a function that neither this Windows nor VistaExt has. Windows would not start it.
 * The import goes to vxno.dll, whose function of that name says "not supported" (src/vxno/vxno.c).
 *
 * An import table names a DLL once for many functions, so the DLL's entry is divided: the functions before the
 * missing one, the missing one from vxno.dll, the functions after it. The addresses stay where the program looks
 * for them. The new table does not fit where the old one is; it lies behind the image and the image's header
 * names it, as Microsoft's Detours does it to add a DLL to a program. Nothing of the old table is changed.
 *
 * Delay-loaded functions stay as they are: they are looked up when called, and a program that has some usually
 * looks first. */
#include "vxload_int.h"
#include "../common/ntinternals.h"

static const char g_no[] = "vxno.dll";
static xfile g_no_file;

/* a DLL in System32 has it (an update may have brought what the list says is missing). The last one asked about
 * is kept open: the missing functions of a DLL come one after the other */
static BOOL windows_has(const char *dll, const char *name)
{
    static xfile x;
    static char last[32];
    SIZE_T i, n = slen(dll);
    if (n >= sizeof(last)) return FALSE;
    if (!ieq(dll, last)) {
        xfile_close(&x);
        for (i = 0; i <= n; i++) last[i] = dll[i];
    }
    return xfile_open(&x, dll) && xfile_has(&x, name);
}

/* the program has loaded a DLL of this name from somewhere else than Windows: imports get that one */
static BOOL brought(const char *dll)
{
    WCHAR w[32];
    LDR_DATA_TABLE_ENTRY *m;
    SIZE_T i, n = slen(dll);
    if (n >= sizeof(w) / sizeof(w[0])) return FALSE;
    for (i = 0; i <= n; i++) w[i] = (unsigned char)lc(dll[i]);
    return (m = find_module(w)) && !in_windows(&m->FullDllName);
}

BOOL lacks(const char *dll, const char *name)
{
    static int there;                                   /* 0 not looked at, 1 vxno.dll can be used, 2 not */
    if (!there) there = xfile_open(&g_no_file, g_no) && !planted(g_no) ? 1 : 2;
    if (there == 2 || !xfile_has(&g_no_file, name)) return FALSE;
    if (is_apiset(dll))
        return !(api_open() && api_has(name)) && !windows_has("kernel32.dll", name) && !windows_has("kernelbase.dll", name);
    return !in_program_dir(dll) && !brought(dll) && !windows_has(dll, name);
}

static ULONGLONG thunk(const BYTE *p, BOOL is64) { return is64 ? *(const ULONGLONG *)p : *(const DWORD *)p; }

/* the name of thunk <v>, or NULL: by number, or outside the image */
static const char *name_of(const BYTE *base, DWORD img_sz, BOOL is64, ULONGLONG v)
{
    if (is64 ? v >> 63 : v >> 31) return NULL;
    return v && v + 3 <= img_sz ? (const char *)base + (SIZE_T)v + 2 : NULL;
}

/* memory whose distance from the image fits a table's 32 bits: behind it, less than 4 GB away. (In a 32-bit
 * process every address does: the sum wraps around.) */
static BYTE *near_image(BYTE *base, DWORD img_sz, SIZE_T size)
{
    void *p = NULL;
    SIZE_T sz = size;
#ifdef _WIN64
    ULONG_PTR a = ((ULONG_PTR)base + img_sz + 0xFFFF) & ~(ULONG_PTR)0xFFFF, end = (ULONG_PTR)base + 0xFFFF0000ULL - size;
    while (a < end) {
        MEMORY_BASIC_INFORMATION mbi;
        if (NtQueryVirtualMemory(NtCurrentProcess(), (void *)a, 0 /* MemoryBasicInformation */, &mbi, sizeof(mbi), NULL) < 0) return NULL;
        if (mbi.State == MEM_FREE && (ULONG_PTR)mbi.BaseAddress + mbi.RegionSize >= a + size) {
            p = (void *)a;
            sz = size;
            if (NtAllocateVirtualMemory(NtCurrentProcess(), &p, 0, &sz, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) >= 0) return p;
            a += 0x10000;
            continue;
        }
        a = ((ULONG_PTR)mbi.BaseAddress + mbi.RegionSize + 0xFFFF) & ~(ULONG_PTR)0xFFFF;
    }
    return NULL;
#else
    (void)base; (void)img_sz;
    return NtAllocateVirtualMemory(NtCurrentProcess(), &p, 0, &sz, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) >= 0 ? p : NULL;
#endif
}

/* One pass counts (mem NULL), the second writes. The names of the DLLs are the old table's, which imports.c has
 * changed before. */
typedef struct {
    BYTE *base;
    DWORD img_sz, delta;                /* the new memory's distance from the image */
    BOOL is64;
    IMAGE_IMPORT_DESCRIPTOR *id;        /* where the next entry goes */
    BYTE *names;                        /* ... and the next list of names */
    BYTE *mem;
    DWORD nid, nthunk, no_name;
} table;

static void entry(table *t, const IMAGE_IMPORT_DESCRIPTOR *from, const BYTE *in, DWORD first, DWORD n, BOOL no)
{
    DWORD step = t->is64 ? 8 : 4, i;
    if (t->mem) {
        t->id->OriginalFirstThunk = t->delta + (DWORD)(t->names - t->mem);
        t->id->TimeDateStamp = 0;
        t->id->ForwarderChain = 0;
        t->id->Name = no ? t->no_name : from->Name;
        t->id->FirstThunk = from->FirstThunk + first * step;
        t->id++;
        for (i = 0; i < n * step; i++) t->names[i] = in[first * step + i];
        t->names += (n + 1) * step;                                 /* (the memory is all 0: the end of the list) */
    }
    t->nid++;
    t->nthunk += n + 1;
}

BOOL split_imports(BYTE *base, DWORD img_sz, BOOL is64, IMAGE_DATA_DIRECTORY *dir, void (*put)(void *dst, const void *src, SIZE_T n))
{
    const IMAGE_IMPORT_DESCRIPTOR *old = (const void *)(base + dir->VirtualAddress), *id;
    IMAGE_DATA_DIRECTORY now;
    table t = { base, img_sz, 0, is64 };
    DWORD step = is64 ? 8 : 4, pass, i, first, nmiss = 0;
    SIZE_T size = 0;
    for (pass = 0; pass < 2; pass++) {
        t.nid = t.nthunk = 0;
        for (id = old; (ULONG_PTR)((const BYTE *)(id + 1) - base) <= img_sz && id->Name; id++) {
            DWORD in = id->OriginalFirstThunk ? id->OriginalFirstThunk : id->FirstThunk;
            const char *dll = (const char *)base + id->Name;
            BOOL any = FALSE;
            if ((!id->OriginalFirstThunk && id->TimeDateStamp) || id->Name >= img_sz - 2 || in >= img_sz - step) {
                /* (nothing to read: as it is) */
                if (t.mem) *t.id++ = *id;
                t.nid++;
                continue;
            }
            for (i = first = 0; in + (i + 1) * step <= img_sz && thunk(base + in + i * step, is64); i++) {
                const char *name = name_of(base, img_sz, is64, thunk(base + in + i * step, is64));
                if (!name || !lacks(dll, name)) continue;
                any = TRUE;
                if (!pass) { nmiss++; trace("import: nobody has it, it says \"not supported\"", dll, name); }
                if (i > first) entry(&t, id, base + in, first, i - first, FALSE);
                entry(&t, id, base + in, i, 1, TRUE);
                first = i + 1;
            }
            if (any) { if (i > first) entry(&t, id, base + in, first, i - first, FALSE); continue; }
            if (t.mem) *t.id++ = *id;
            t.nid++;
        }
        if (!nmiss) return FALSE;
        if (pass) break;
        size = (t.nid + 1) * sizeof(*id);
        size = (size + 7) & ~(SIZE_T)7;
        i = (DWORD)size;                                            /* the lists of names begin here */
        size += (SIZE_T)t.nthunk * step + sizeof(g_no);
        if (!(t.mem = near_image(base, img_sz, size))) { trace("no room for the changed import table", NULL, NULL); return FALSE; }
        t.delta = (DWORD)((ULONG_PTR)t.mem - (ULONG_PTR)base);
        t.id = (void *)t.mem;
        t.names = t.mem + i;
        t.no_name = t.delta + i + t.nthunk * step;
        for (i = 0; i < sizeof(g_no); i++) t.mem[size - sizeof(g_no) + i] = g_no[i];
    }
    {
        void *p = t.mem;
        SIZE_T sz = size;
        ULONG x;
        NtProtectVirtualMemory(NtCurrentProcess(), &p, &sz, PAGE_READONLY, &x);
    }
    now.VirtualAddress = t.delta;
    now.Size = (t.nid + 1) * sizeof(*id);
    put(dir, &now, sizeof(now));
    return TRUE;
}
