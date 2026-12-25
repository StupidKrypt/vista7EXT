/* vxload: a program imports a function that neither this Windows nor VistaExt has. Windows would not start it.
 * The import goes to vxno.dll, whose function of that name says "not supported" (src/vxno/vxno.c).
 *
 * An import table names a DLL once for many functions, so the DLL's entry is divided: the functions before the
 * missing one, the missing one from vxno.dll, the functions after it. The addresses stay where the program looks
 * for them. The new table does not fit where the old one is; it lies behind the image and the image's header
 * names it, as Microsoft's Detours does it to add a DLL to a program.
 *
 * The lists of names must stay inside the image: Windows ignores one outside it and reads the addresses' place
 * instead, which has no end where the new entry ends. So a list is ended where it is, at the missing function, and
 * only the missing ones get a list of their own: where the old table was, or in the empty rest of a section.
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

/* memory behind the image, less than 4 GB away: a table's 32 bits are its distance */
static BYTE *behind_image(BYTE *base, DWORD img_sz, SIZE_T size)
{
    ULONG_PTR a = ((ULONG_PTR)base + img_sz + 0xFFFF) & ~(ULONG_PTR)0xFFFF, end;
    void *p;
    SIZE_T sz;
#ifdef _WIN64
    end = (ULONG_PTR)base + 0xFFFF0000ULL - size;
#else
    end = 0x7FFE0000 - size;
#endif
    while (a < end) {
        MEMORY_BASIC_INFORMATION mbi;
        if (NtQueryVirtualMemory(NtCurrentProcess(), (void *)a, 0 /* MemoryBasicInformation */, &mbi, sizeof(mbi), NULL) < 0) break;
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
}

/* room inside the image: area 0 is the old import table, then the empty end of each section's last page (not of
 * sections the program writes to) */
typedef struct { const BYTE *base; DWORD img_sz, old, old_end, at, end, next; } room;

static BOOL next_area(room *r)
{
    const IMAGE_NT_HEADERS *nh = RtlImageNtHeader((HMODULE)r->base);
    const IMAGE_SECTION_HEADER *s = (const void *)((const BYTE *)&nh->OptionalHeader + nh->FileHeader.SizeOfOptionalHeader);
    DWORD i, k;                                                     /* next: 0 the old table, then 1 + a section */
    if (!r->next) { r->next = 1; r->at = (r->old + 7) & ~7U; r->end = r->old_end; return TRUE; }
    while ((i = r->next++ - 1) < nh->FileHeader.NumberOfSections) {
        DWORD n = s[i].Misc.VirtualSize;
        if (!n || (s[i].Characteristics & IMAGE_SCN_MEM_WRITE) || !(s[i].Characteristics & IMAGE_SCN_MEM_READ) ||
            s[i].VirtualAddress >= r->img_sz || n > r->img_sz - s[i].VirtualAddress) continue;
        r->at = (s[i].VirtualAddress + n + 7) & ~7U;
        r->end = (s[i].VirtualAddress + n + 0xFFF) & ~0xFFFU;
        if (r->end > r->img_sz) r->end = r->img_sz;
        for (k = r->at; k < r->end && !r->base[k]; k++) ;
        if (r->at < r->end && k == r->end) return TRUE;
    }
    return FALSE;
}

static DWORD take(room *r, DWORD n)
{
    DWORD at;
    while (r->at > r->end || n > r->end - r->at) if (!next_area(r)) return 0;
    at = r->at;
    r->at += n;
    return at;
}

/* One pass counts (mem NULL), the second writes the new table, and beside it what has to be changed in the image;
 * that is done last, because it is read until then. The names of the DLLs are the old table's, which imports.c
 * has changed before. */
typedef struct { DWORD to, n; } change;                             /* (behind it: n bytes, a multiple of 8) */
typedef struct {
    BYTE *base;
    BOOL is64;
    IMAGE_IMPORT_DESCRIPTOR *id;        /* where the next entry goes (NULL: count) */
    BYTE *chg;                          /* ... and the next change */
    room r;
    DWORD nid, nchg, no_name;
    BOOL full;                          /* no room */
} table;

static void change_image(table *t, DWORD to, const BYTE *from, DWORD n, DWORD zeros)
{
    DWORD size = (n + zeros + 7) & ~7U, i;
    if (t->chg) {
        change *c = (change *)t->chg;
        c->to = to;
        c->n = n + zeros;
        for (i = 0; i < n; i++) t->chg[sizeof(*c) + i] = from[i];    /* (the memory is all 0) */
        t->chg += sizeof(*c) + size;
    }
    t->nchg += sizeof(change) + size;
}

/* functions first to first + n of an entry whose names are at <in> */
static void entry(table *t, const IMAGE_IMPORT_DESCRIPTOR *from, DWORD in, DWORD first, DWORD n, BOOL no, BOOL last)
{
    DWORD step = t->is64 ? 8 : 4, names = in + first * step;
    /* its own list: the missing ones (the list before them ends where theirs begins), and never a 0 where an address
     * goes (Windows skips such an entry) */
    if (no ? first || !last : !last && in == from->FirstThunk) {
        if (!(names = take(&t->r, (n + 1) * step))) { t->full = TRUE; return; }
        change_image(t, names, t->base + in + first * step, n * step, step);
    } else if (!last) change_image(t, names + n * step, NULL, 0, step);
    if (t->id) {
        t->id->OriginalFirstThunk = names;
        t->id->TimeDateStamp = 0;
        t->id->ForwarderChain = 0;
        t->id->Name = no ? t->no_name : from->Name;
        t->id->FirstThunk = from->FirstThunk + first * step;
        t->id++;
    }
    t->nid++;
}

BOOL split_imports(BYTE *base, DWORD img_sz, BOOL is64, IMAGE_DATA_DIRECTORY *dir, void (*put)(void *dst, const void *src, SIZE_T n))
{
    const IMAGE_IMPORT_DESCRIPTOR *old = (const void *)(base + dir->VirtualAddress), *id;
    IMAGE_DATA_DIRECTORY now;
    table t = { base, is64 };
    BYTE *mem = NULL, *chg = NULL;
    DWORD step = is64 ? 8 : 4, pass, i, first, nmiss = 0, delta = 0;
    SIZE_T size = 0;
    void *p;
    ULONG x;
    for (id = old; (ULONG_PTR)((const BYTE *)(id + 1) - base) <= img_sz && id->Name; id++) ;
    if ((ULONG_PTR)((const BYTE *)(id + 1) - base) <= img_sz) id++;
    t.r.base = base; t.r.img_sz = img_sz; t.r.old = dir->VirtualAddress; t.r.old_end = (DWORD)((const BYTE *)id - base);
    for (pass = 0; pass < 2; pass++) {
        t.nid = t.nchg = t.r.at = t.r.end = t.r.next = 0;
        for (id = old; (ULONG_PTR)((const BYTE *)(id + 1) - base) <= img_sz && id->Name; id++) {
            DWORD in = id->OriginalFirstThunk ? id->OriginalFirstThunk : id->FirstThunk;
            const char *dll = (const char *)base + id->Name;
            BOOL was = FALSE, any = FALSE;
            if ((!id->OriginalFirstThunk && id->TimeDateStamp) || id->Name >= img_sz - 2 || in >= img_sz - step) {
                /* (nothing to read: as it is) */
                if (t.id) *t.id++ = *id;
                t.nid++;
                continue;
            }
            for (i = first = 0; in + (i + 1) * step <= img_sz && thunk(base + in + i * step, is64); i++) {
                const char *name = name_of(base, img_sz, is64, thunk(base + in + i * step, is64));
                BOOL no = name && lacks(dll, name);
                if (no) {
                    any = TRUE;
                    if (!pass) { nmiss++; trace("import: nobody has it, it says \"not supported\"", dll, name); }
                }
                if (i > first && no != was) { entry(&t, id, in, first, i - first, was, FALSE); first = i; }
                was = no;
            }
            if (any) { entry(&t, id, in, first, i - first, was, TRUE); continue; }
            if (t.id) *t.id++ = *id;
            t.nid++;
        }
        if (!nmiss) return FALSE;
        if (t.full) { trace("no room in the image for the changed import table", NULL, NULL); return FALSE; }
        if (pass) break;
        i = ((t.nid + 1) * sizeof(*id) + 7) & ~7U;                  /* the changes begin here */
        size = i + (SIZE_T)t.nchg + sizeof(g_no);
        if (!(mem = behind_image(base, img_sz, size))) { trace("no room for the changed import table", NULL, NULL); return FALSE; }
        delta = (DWORD)((ULONG_PTR)mem - (ULONG_PTR)base);
        t.id = (void *)mem;
        t.chg = chg = mem + i;
        t.no_name = delta + i + t.nchg;
        for (i = 0; i < sizeof(g_no); i++) mem[size - sizeof(g_no) + i] = g_no[i];
    }
    for (i = 0; i < t.nchg;) {
        const change *c = (const change *)(chg + i);
        put(base + c->to, c + 1, c->n);
        i += sizeof(*c) + ((c->n + 7) & ~7U);
    }
    p = mem;
    NtProtectVirtualMemory(NtCurrentProcess(), &p, &size, PAGE_READONLY, &x);
    now.VirtualAddress = delta;
    now.Size = (t.nid + 1) * sizeof(*id);
    put(dir, &now, sizeof(now));
    return TRUE;
}
