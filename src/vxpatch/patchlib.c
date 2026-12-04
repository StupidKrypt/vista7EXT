/* VistaExt patch library.
 *
 * How a program is made to use VistaExt: each import descriptor names a DLL
 * ("kernel32.dll"). If the program needs a function this Windows' kernel32
 * lacks, the name is rewritten in place to the companion ("kernelvx.dll"),
 * which exports everything kernel32 has (as forwarders) plus the additions.
 * Companion names are never longer than the originals, so no new sections
 * are needed and the file layout is unchanged. The original is kept as
 * <file>.vxorig so it can be restored. */
#include "patchlib.h"
#include "../common/companions.h"
#include <sddl.h>

/* ordinals: the companion exports the original's ordinal numbers too, so
 * imports by number can be switched (see ../common/companions.h) */
static const struct { const char *orig, *comp; int ordinals; } g_map[] = {
#define VX_COMPANION(dll, comp, numbers) { #dll ".dll", #comp ".dll", numbers },
    VX_COMPANIONS
#undef VX_COMPANION
};
#define NMAP (sizeof(g_map) / sizeof(g_map[0]))

/* DLLs Windows lacks, VistaExt's under names of its own (companions.h) */
static const struct { const char *orig, *priv; } g_new[] = {
#define VX_NEWDLL(dll, priv) { #dll ".dll", #priv ".dll" },
    VX_NEWDLLS
#undef VX_NEWDLL
};
#define NNEW (sizeof(g_new) / sizeof(g_new[0]))

/* ---- logging ------------------------------------------------------------- */
typedef struct { vxp_log_fn fn; void *ctx; } logger;

static void vxlog(logger *l, const WCHAR *fmt, ...)
{
    WCHAR buf[1100];
    va_list ap;
    if (!l->fn) return;
    va_start(ap, fmt);
    wvsprintfW(buf, fmt, ap);
    va_end(ap);
    l->fn(l->ctx, buf);
}

/* ---- small helpers ------------------------------------------------------- */
static int scmp(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}

static void *xalloc(SIZE_T n) { return HeapAlloc(GetProcessHeap(), 0, n); }
static void xfree(void *p) { if (p) HeapFree(GetProcessHeap(), 0, p); }

/* A file's contents to look at. On a fixed local disk the file is mapped,
 * not read: only the pages that are looked at come from the disk - for the
 * imports of a 200 MB program, a few KB instead of 200 MB of memory and disk
 * time. The view is copy-on-write, so the patch code may change the bytes in
 * memory (the file is not changed). Elsewhere (USB stick, network share) the
 * file is read whole: a mapped file that disappears would crash the reader.
 * Release with release_file(). */
static BOOL fixed_disk(const WCHAR *path)
{
    WCHAR root[4];
    if (!path[0] || path[1] != ':' || path[2] != '\\') return FALSE;
    root[0] = path[0]; root[1] = ':'; root[2] = '\\'; root[3] = 0;
    return GetDriveTypeW(root) == DRIVE_FIXED;
}

static BYTE *read_file(const WCHAR *path, DWORD *size)
{
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL), m;
    DWORD hi, got;
    BYTE *buf;
    if (h == INVALID_HANDLE_VALUE) return NULL;
    *size = GetFileSize(h, &hi);
    if (hi || *size < 0x200 || *size > 0x40000000) { CloseHandle(h); return NULL; }
    if (fixed_disk(path) && (m = CreateFileMappingW(h, NULL, PAGE_WRITECOPY, 0, 0, NULL))) {
        buf = MapViewOfFile(m, FILE_MAP_COPY, 0, 0, 0);
        CloseHandle(m);
        if (buf) { CloseHandle(h); return buf; }
    }
    if (!(buf = xalloc(*size))) { CloseHandle(h); return NULL; }
    if (!ReadFile(h, buf, *size, &got, NULL) || got != *size) { xfree(buf); CloseHandle(h); return NULL; }
    CloseHandle(h);
    return buf;
}

static void release_file(BYTE *d)
{
    MEMORY_BASIC_INFORMATION mbi;
    if (!d) return;
    if (VirtualQuery(d, &mbi, sizeof(mbi)) && mbi.Type == MEM_MAPPED) UnmapViewOfFile(d);
    else xfree(d);
}

/* the patched bytes, to be written over the file: they must not stay a view
 * of the file itself while it is written (it could not be opened for writing) */
static BYTE *own_copy(BYTE *d, DWORD size)
{
    BYTE *c = xalloc(size);
    if (c) vx_memcpy(c, d, size);
    release_file(d);                    /* also without a copy: the caller then has nothing to free */
    return c;
}

static BOOL file_exists(const WCHAR *p)
{
    DWORD a = GetFileAttributesW(p);
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

/* ---- PE parsing ---------------------------------------------------------- */
typedef struct {
    BYTE *d;
    DWORD size;
    BOOL is64;
    ULONGLONG base;
    DWORD nt;                  /* offset of "PE\0\0" */
    IMAGE_SECTION_HEADER *sec;
    WORD nsec;
    IMAGE_DATA_DIRECTORY *dir;
    DWORD ndir;
    DWORD checksum_off;
    DWORD opt;                 /* offset of the optional header */
} pe;

static BOOL pe_open(pe *p, BYTE *d, DWORD size)
{
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)d;
    IMAGE_FILE_HEADER *fh;
    WORD magic;
    DWORD opt;
    vx_memset(p, 0, sizeof(*p));
    if (size < sizeof(*dos) || dos->e_magic != IMAGE_DOS_SIGNATURE) return FALSE;
    if (dos->e_lfanew < 0 || (DWORD)dos->e_lfanew + 0x108 > size || *(DWORD *)(d + dos->e_lfanew) != IMAGE_NT_SIGNATURE) return FALSE;
    p->d = d; p->size = size; p->nt = dos->e_lfanew;
    fh = (IMAGE_FILE_HEADER *)(d + p->nt + 4);
    opt = p->nt + 4 + sizeof(*fh);
    p->opt = opt;
    magic = *(WORD *)(d + opt);
    if (magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC) {
        IMAGE_OPTIONAL_HEADER64 *o = (void *)(d + opt);
        p->is64 = TRUE; p->base = o->ImageBase; p->dir = o->DataDirectory; p->ndir = o->NumberOfRvaAndSizes;
        p->checksum_off = opt + 64;
    } else if (magic == IMAGE_NT_OPTIONAL_HDR32_MAGIC) {
        IMAGE_OPTIONAL_HEADER32 *o = (void *)(d + opt);
        p->base = o->ImageBase; p->dir = o->DataDirectory; p->ndir = o->NumberOfRvaAndSizes;
        p->checksum_off = opt + 64;
    } else return FALSE;
    if (p->ndir > 16) p->ndir = 16;
    p->nsec = fh->NumberOfSections;
    p->sec = (IMAGE_SECTION_HEADER *)(d + opt + fh->SizeOfOptionalHeader);
    if ((BYTE *)(p->sec + p->nsec) > d + size) return FALSE;
    return TRUE;
}

/* file offset for an RVA, or 0 if outside the file */
static DWORD rva2off(pe *p, DWORD rva)
{
    WORD i;
    for (i = 0; i < p->nsec; i++) {
        IMAGE_SECTION_HEADER *s = &p->sec[i];
        DWORD vs = s->Misc.VirtualSize ? s->Misc.VirtualSize : s->SizeOfRawData;
        if (rva >= s->VirtualAddress && rva < s->VirtualAddress + vs) {
            DWORD off = rva - s->VirtualAddress;
            if (off >= s->SizeOfRawData) return 0;
            off += s->PointerToRawData;
            return off < p->size ? off : 0;
        }
    }
    return rva < p->size && rva < 0x1000 ? rva : 0;
}

static const char *pe_str(pe *p, DWORD rva)
{
    DWORD o = rva2off(p, rva), i;
    if (!o) return NULL;
    for (i = o; i < p->size; i++) if (!p->d[i]) return (const char *)p->d + o;
    return NULL;
}

/* ---- export sets (cached) -------------------------------------------------
 * One entry per DLL path looked at (system, program folder, companions). The
 * cache grows as needed: a large program can import from 100+ DLLs. */
typedef struct {
    WCHAR path[MAX_PATH];
    BOOL found;
    DWORD n;
    char **names;   /* sorted */
    char **fwd;     /* forwarder target "DLL.Function", or NULL if implemented */
    DWORD ordbase, nords;
    BYTE *ords;     /* ords[i]: ordinal ordbase+i is exported */
    BOOL vistaext;  /* one of VistaExt's own DLLs (has the ownership marker) */
    ULONGLONG stamp;/* the file's size and last-write time when read: a changed file is read again */
    DWORD gen;      /* the look (g_gen) that last checked stamp: once per look */
} expset;

static DWORD g_gen = 1;  /* one per look at a program: entries are checked against the file once per look */

static expset **g_cache;
static DWORD g_ncache, g_capcache;

/* One look at a program at a time in this process: the caches here (the
 * export sets, the name lists) are shared, and VistaExt's service asks from
 * several threads (each request on its own, and its worker). A critical
 * section: the entry points call each other. */
static CRITICAL_SECTION g_plcs;
static volatile LONG g_plinit;          /* 0 not yet, 1 being made, 2 ready */

static void pl_lock(void)
{
    if (g_plinit != 2) {
        if (InterlockedCompareExchange(&g_plinit, 1, 0) == 0) {
            InitializeCriticalSection(&g_plcs);
            InterlockedExchange(&g_plinit, 2);
        } else while (g_plinit != 2) SwitchToThread();
    }
    EnterCriticalSection(&g_plcs);
}

static void pl_unlock(void) { LeaveCriticalSection(&g_plcs); }

/* ---- one change at a time on this PC (patchlib.h) -------------------------- */
static HANDLE work_mutex(void)
{
    static HANDLE volatile m;
    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, FALSE };
    HANDLE h;
    if (m) return m;
    /* SYSTEM and administrators only: nobody else could hold everything up */
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:(A;;GA;;;SY)(A;;GA;;;BA)", SDDL_REVISION_1,
                                                              &sa.lpSecurityDescriptor, NULL)) return NULL;
    h = CreateMutexW(&sa, FALSE, L"Global\\VistaExtSwitch");
    LocalFree(sa.lpSecurityDescriptor);
    if (h && InterlockedCompareExchangePointer((void *volatile *)&m, h, NULL)) CloseHandle(h);
    return m;
}

BOOL vxp_work_begin(DWORD ms)
{
    HANDLE m = work_mutex();
    DWORD w = m ? WaitForSingleObject(m, ms) : WAIT_OBJECT_0;
    return w == WAIT_OBJECT_0 || w == WAIT_ABANDONED;
}

void vxp_work_end(void)
{
    HANDLE m = work_mutex();
    if (m) ReleaseMutex(m);
}

static void sort_names(char **a, char **f, DWORD n)
{
    /* the PE format keeps export names sorted (the loader searches them by
     * halves): nothing to do for a well-formed file */
    DWORD k;
    for (k = 1; k < n && scmp(a[k - 1], a[k]) <= 0; k++) ;
    if (k >= n) return;
    {
    /* shell sort keeps this dependency-free */
    DWORD gap, i, j;
    for (gap = n / 2; gap; gap /= 2)
        for (i = gap; i < n; i++) {
            char *t = a[i], *tf = f[i];
            for (j = i; j >= gap && scmp(a[j - gap], t) > 0; j -= gap) { a[j] = a[j - gap]; f[j] = f[j - gap]; }
            a[j] = t; f[j] = tf;
        }
    }
}

/* size and last-write time in one number (0: no such file) */
static ULONGLONG file_stamp(const WCHAR *path)
{
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!GetFileAttributesExW(path, GetFileExInfoStandard, &a)) return 0;
    return (((ULONGLONG)a.ftLastWriteTime.dwHighDateTime << 32) | a.ftLastWriteTime.dwLowDateTime) ^
           ((ULONGLONG)a.nFileSizeLow * 0x9E3779B97F4A7C15ULL) ^ a.nFileSizeHigh;
}

static expset *g_retired;      /* replaced entries: callers of this look may still hold them */

static void free_expset(expset *e)
{
    xfree(e->names);                    /* (fwd and the strings live in the same block) */
    xfree(e->ords);
    xfree(e);
}

/* Every DLL looked at is cached, so a folder of programs costs each DLL
 * once. The service lives for days: a file that changed since (a program
 * updated) is read again, and the cache is emptied when it grows large and
 * after each piece of work (vxp_cache_flush). */
/* Windows' own folder: its DLLs change only with an update (and are checked
 * against size and time once per look anyway), so they stay cached */
static BOOL in_windows_dir(const WCHAR *p)
{
    static WCHAR win[MAX_PATH];
    static SIZE_T n;
    if (!n && !(n = GetWindowsDirectoryW(win, MAX_PATH))) return FALSE;
    return !vx_wcsnicmp(p, win, n) && p[n] == '\\';
}

static void flush(BOOL all)
{
    DWORD i, k = 0;
    for (i = 0; i < g_ncache; i++)
        if (all || !in_windows_dir(g_cache[i]->path)) free_expset(g_cache[i]);
        else g_cache[k++] = g_cache[i];
    g_ncache = k;
    while (g_retired) { expset *e = g_retired; g_retired = *(expset **)e->path; free_expset(e); }
}

void vxp_cache_flush(void)
{
    pl_lock();
    flush(FALSE);                       /* the programs' DLLs; Windows' stay */
    pl_unlock();
}

/* at the start of each look: a new generation (each entry is checked against
 * its file once in it), and a cache grown large is emptied (never during a
 * look: its callers hold entries) */
static void cache_trim(void)
{
    if (++g_gen == 0) g_gen = 1;
    if (g_ncache >= 4096) flush(TRUE);
}

/* the resource section's bytes: where VistaExt's marker is (src/common/dll.rc) */
static BOOL has_marker(BYTE *d, DWORD size)
{
    static const char mk[] = "\nVistaExt-owned-file\n";
    pe p;
    DWORD o, end, k;
    WORD i;
    if (!pe_open(&p, d, size) || p.ndir < 3 || !p.dir[2].VirtualAddress) return FALSE;
    for (i = 0; i < p.nsec; i++) {
        IMAGE_SECTION_HEADER *sc = &p.sec[i];
        if (p.dir[2].VirtualAddress < sc->VirtualAddress ||
            p.dir[2].VirtualAddress >= sc->VirtualAddress + (sc->Misc.VirtualSize ? sc->Misc.VirtualSize : sc->SizeOfRawData))
            continue;
        o = sc->PointerToRawData;
        end = o + sc->SizeOfRawData;
        if (o >= size) return FALSE;
        if (end > size) end = size;
        for (k = o; k + sizeof(mk) - 1 <= end; k++)
            if (d[k] == '\n' && !memcmp(d + k, mk, sizeof(mk) - 1)) return TRUE;
        return FALSE;
    }
    return FALSE;
}

/* all the names of one DLL together (the largest real ones have a few MB) */
#define EXPORT_NAMES_MAX 0x4000000

/* a block that grows: strings in it are kept by their place until it is done */
typedef struct { char *b; SIZE_T used, cap; BOOL full; } pool;

/* Appends the string at <rva> of the file: its place in the block, 0: none
 * (outside the file, without an end) or no memory. The file can be any file a
 * user has and can change while it is read, so each byte is read once. */
static SIZE_T pool_str(pool *q, pe *p, DWORD rva)
{
    DWORD o = rva2off(p, rva);
    SIZE_T start = q->used, at = start;
    if (!o) return 0;
    while (o < p->size) {
        if (at == q->cap) {
            char *nb = q->cap < EXPORT_NAMES_MAX ? HeapReAlloc(GetProcessHeap(), 0, q->b, q->cap * 2) : NULL;
            if (!nb) { q->full = TRUE; return 0; }
            q->b = nb;
            q->cap *= 2;
        }
        if (!(q->b[at++] = (char)p->d[o++])) { q->used = at; return start; }
    }
    return 0;
}

/* The DLL's exported names, with the target of those it only forwards, and
 * its ordinals. A damaged table counts as no exports. */
static void read_exports(expset *e, pe *p)
{
    IMAGE_EXPORT_DIRECTORY ed;
    DWORD erva, esz, eo, no, oo, fo, i;
    const DWORD *names, *funcs;
    const WORD *ords;
    SIZE_T *place;                                          /* the block's start: names, then forwarders */
    pool q;
    if (!p->ndir || !(erva = p->dir[0].VirtualAddress)) return;
    esz = p->dir[0].Size;
    eo = rva2off(p, erva);
    if (!eo || p->size - eo < sizeof(ed)) return;
    vx_memcpy(&ed, p->d + eo, sizeof(ed));                  /* (a copy: the checks below stay true) */
    no = rva2off(p, ed.AddressOfNames);
    oo = rva2off(p, ed.AddressOfNameOrdinals);
    fo = rva2off(p, ed.AddressOfFunctions);
    if (!no || !oo || !fo) return;
    if (ed.NumberOfNames > (p->size - no) / 4 || ed.NumberOfNames > (p->size - oo) / 2 ||
        ed.NumberOfFunctions > (p->size - fo) / 4 || ed.NumberOfNames >= 0x100000) return;
    names = (const DWORD *)(p->d + no);
    ords = (const WORD *)(p->d + oo);
    funcs = (const DWORD *)(p->d + fo);

    q.used = (SIZE_T)ed.NumberOfNames * 2 * sizeof(char *);
    q.cap = q.used + (SIZE_T)ed.NumberOfNames * 32 + 256;   /* (Windows' names have 20 to 25 characters) */
    q.full = FALSE;
    if ((q.b = xalloc(q.cap))) {
        for (i = 0; i < ed.NumberOfNames && !q.full; i++) {
            WORD o = ords[i];
            DWORD f = o < ed.NumberOfFunctions ? funcs[o] : 0;
            SIZE_T name = pool_str(&q, p, names[i]), fwd;
            if (!name) continue;
            fwd = f >= erva && f - erva < esz ? pool_str(&q, p, f) : 0;
            place = (SIZE_T *)q.b;
            place[e->n] = name;
            place[ed.NumberOfNames + e->n++] = fwd;
        }
        if (q.full) { e->n = 0; xfree(q.b); return; }        /* far larger than any real one, or no memory */
        e->names = (char **)q.b;
        e->fwd = e->names + ed.NumberOfNames;
        for (i = 0, place = (SIZE_T *)q.b; i < e->n; i++) {
            SIZE_T fwd = place[ed.NumberOfNames + i];
            e->names[i] = q.b + place[i];
            e->fwd[i] = fwd ? q.b + fwd : NULL;
        }
        sort_names(e->names, e->fwd, e->n);
    }
    if (ed.NumberOfFunctions < 0x10000 && (e->ords = xalloc(ed.NumberOfFunctions + 1))) {
        e->ordbase = ed.Base;
        e->nords = ed.NumberOfFunctions;
        for (i = 0; i < e->nords; i++) e->ords[i] = funcs[i] != 0;
    }
}

static expset *get_exports(const WCHAR *path)
{
    DWORD i, size;
    BYTE *d;
    pe p;
    expset *e;
    ULONGLONG stamp = 0;                            /* read only when needed */
    for (i = 0; i < g_ncache; i++)
        if (!vx_wcsicmp(g_cache[i]->path, path)) {
            expset *old = g_cache[i];
            if (old->gen == g_gen) return old;          /* checked during this look already */
            if (!stamp) stamp = file_stamp(path);
            if (old->stamp == stamp) { old->gen = g_gen; return old; }
            /* changed since: read it again; the old entry is retired, not
             * freed (an earlier step of this look may still use it) */
            g_cache[i] = g_cache[--g_ncache];
            *(expset **)old->path = g_retired;
            g_retired = old;
            break;
        }
    if (g_ncache == g_capcache) {
        DWORD cap = g_capcache ? g_capcache * 2 : 64;
        expset **nc = g_cache ? HeapReAlloc(GetProcessHeap(), 0, g_cache, cap * sizeof(*nc)) : xalloc(cap * sizeof(*nc));
        if (!nc) return NULL;
        g_cache = nc;
        g_capcache = cap;
    }
    if (!(e = xalloc(sizeof(*e)))) return NULL;
    vx_memset(e, 0, sizeof(*e));
    vx_wcscpyn(e->path, path, MAX_PATH);
    e->stamp = stamp ? stamp : file_stamp(path);
    e->gen = g_gen;
    g_cache[g_ncache++] = e;
    if (!(d = read_file(path, &size))) return e;
    e->found = TRUE;
    e->vistaext = has_marker(d, size);              /* only the resources are read, not the whole file */
    if (pe_open(&p, d, size)) read_exports(e, &p);
    release_file(d);
    return e;
}

static int find(expset *e, const char *name)
{
    DWORD lo = 0, hi = e ? e->n : 0;
    while (lo < hi) {
        DWORD mid = (lo + hi) / 2;
        int c = scmp(e->names[mid], name);
        if (!c) return (int)mid;
        if (c < 0) lo = mid + 1; else hi = mid;
    }
    return -1;
}

/* -1 = not exported, 0 = implemented, 1 = forwarder */
static int lookup(expset *e, const char *name)
{
    int i = find(e, name);
    return i < 0 ? -1 : e->fwd[i] ? 1 : 0;
}

/* ---- system directory for an image's bitness ----------------------------- */
static void sys_dir(BOOL image64, WCHAR *out)
{
    BOOL wow = FALSE;
    out[0] = 0;
    if (GetEnvironmentVariableW(L"VX_SYSDIR", out, MAX_PATH)) return;    /* tests */
    IsWow64Process(GetCurrentProcess(), &wow);
#ifdef _WIN64
    if (image64) GetSystemDirectoryW(out, MAX_PATH);
    else GetSystemWow64DirectoryW(out, MAX_PATH);
#else
    if (image64 && wow) {                       /* 32-bit tool, 64-bit program */
        GetWindowsDirectoryW(out, MAX_PATH);
        vx_wcscatn(out, L"\\Sysnative", MAX_PATH);
    } else GetSystemDirectoryW(out, MAX_PATH);   /* WOW64 redirects to SysWOW64 */
#endif
}

static void join(WCHAR *out, const WCHAR *dir, const char *name)
{
    SIZE_T n;
    vx_wcscpyn(out, dir, MAX_PATH);
    vx_wcscatn(out, L"\\", MAX_PATH);
    n = vx_wcslen(out);
    while (*name && n + 1 < MAX_PATH) out[n++] = (unsigned char)*name++;
    out[n] = 0;
}

static BOOL starts_i(const char *s, const char *pre)
{
    while (*pre) if ((*s++ | 32) != (*pre++ | 32)) return FALSE;
    return TRUE;
}

static BOOL is_apiset(const char *n) { return starts_i(n, "api-") || starts_i(n, "ext-"); }

/* Known DLLs: always loaded from System32, whatever a program ships. The
 * list differs per Windows version: this Windows' own (HKLM\SYSTEM\
 * CurrentControlSet\Control\Session Manager\KnownDLLs, read once) and
 * the ones every target has. */
static char g_known[64][32];
static int g_nknown = -1;

static void read_known(void)
{
    HKEY k;
    DWORD i;
    g_nknown = 0;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\KnownDLLs", 0,
                      KEY_QUERY_VALUE, &k)) return;
    for (i = 0; g_nknown < 64; i++) {
        WCHAR name[64], data[64];
        DWORD nn = 64, cb = sizeof(data) - sizeof(WCHAR), type, j;
        if (RegEnumValueW(k, i, name, &nn, NULL, &type, (BYTE *)data, &cb)) break;
        if (type != REG_SZ) continue;
        data[cb / sizeof(WCHAR)] = 0;
        for (j = 0; data[j] && j < 31 && data[j] < 128; j++) g_known[g_nknown][j] = (char)data[j];
        g_known[g_nknown][j] = 0;
        if (j > 4 && !data[j] && !vx_stricmp(g_known[g_nknown] + j - 4, ".dll")) g_nknown++;   /* (not "DllDirectory") */
    }
    RegCloseKey(k);
}

static BOOL is_known(const char *n)
{
    int i;
    if (g_nknown < 0) read_known();
    for (i = 0; i < g_nknown; i++) if (!vx_stricmp(n, g_known[i])) return TRUE;
    {
    static const char *k[] = { "kernel32.dll", "kernelbase.dll", "ntdll.dll", "user32.dll", "gdi32.dll", "advapi32.dll",
        "sechost.dll", "rpcrt4.dll", "ole32.dll", "oleaut32.dll", "shell32.dll", "shlwapi.dll", "comdlg32.dll",
        "msvcrt.dll", "ws2_32.dll", "nsi.dll", "psapi.dll", "setupapi.dll", "imagehlp.dll", "normaliz.dll", "lpk.dll",
        "usp10.dll", "wldap32.dll", "difxapi.dll", "clbcatq.dll", "imm32.dll", "msctf.dll" };
    unsigned u;
    for (u = 0; u < sizeof(k) / sizeof(k[0]); u++) if (!vx_stricmp(n, k[u])) return TRUE;
    return FALSE;
    }
}

/* ---- one import descriptor ----------------------------------------------- */
typedef struct {
    pe *p;
    logger *log;
    const WCHAR *sysdir, *appdir;
    DWORD flags;
    BOOL changed;
    int unsupported;
    BOOL header_done;
    const WCHAR *path;
    BOOL survey;        /* first pass: only find out which DLLs need a companion */
    DWORD need;         /* bit per g_map entry: some import table of it needs one */
    BOOL windows_only;  /* "does it run without VistaExt?": VistaExt's own files count as absent */
} job;

/* Where the loader would take <dll> from for this program: Known DLLs from
 * System32; API sets Windows itself has (Windows 7's built-in ones, whose
 * stub files are in System32) from there; any other DLL, including API sets
 * that are just files (VistaExt's, or Vista's), from the program's folder
 * first, as the loader searches. Returns NULL if it is in neither place. */
static expset *locate(job *j, const char *dll)
{
    WCHAR sp[MAX_PATH], ap[MAX_PATH];
    expset *s, *a;
    join(sp, j->sysdir, dll);
    s = get_exports(sp);
    if (j->windows_only && s && s->vistaext) s = NULL;        /* an earlier VistaExt's file */
    if (is_known(dll) || !j->appdir[0]) return s && s->found ? s : NULL;
    join(ap, j->appdir, dll);
    if (is_apiset(dll) && s && s->found && !s->vistaext) return s;
    a = file_exists(ap) ? get_exports(ap) : NULL;
    if (a && a->found) return a;
    return s && s->found ? s : NULL;
}

/* An API set Windows itself provides (Windows 7 and 8 have them built into
 * the loader, without a file): asked of Windows directly. Only ever from
 * System32 (LOAD_LIBRARY_SEARCH_SYSTEM32): the service runs as SYSTEM, and
 * a name Windows lacks must never make it load a same-named file from the
 * PATH, where users can put files. Returns 1: has it, 0: lacks it, -1:
 * cannot tell (Vista has no API-set table at all: there only the file in
 * System32 counts, which locate() has looked for already; Windows 7 without
 * update KB2533623 has no LOAD_LIBRARY_SEARCH_SYSTEM32). */
static int windows_apiset_has(const char *dll, const char *name)
{
    WCHAR w[128];
    HMODULE h;
    DWORD maj = 0, min = 0;
    int i;
    vx_real_version(&maj, &min);
    if (maj == 6 && min == 0) return 0;
    /* a plain file name only: the name comes from the program's file, and
     * "api-x\..\..\..\Users\..." would lead out of System32 */
    for (i = 0; dll[i]; i++) {
        char c = dll[i];
        if (i >= 127 || !((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                          c == '-' || c == '_' || c == '.')) return 0;
        w[i] = (WCHAR)c;
    }
    w[i] = 0;
    if (!(h = GetModuleHandleW(w)) && !(h = LoadLibraryExW(w, NULL, 0x00000800 /* LOAD_LIBRARY_SEARCH_SYSTEM32 */)))
        return GetLastError() == ERROR_INVALID_PARAMETER ? -1 : 0;
    return GetProcAddress(h, name) != NULL;
}

/* Does <dll>!<name> exist for this program? Follows forwarders, so a name a
 * DLL only forwards to a function this Windows lacks counts as missing (the
 * C runtime update's API-set DLLs forward to kernel32 functions that only
 * newer Windows has). */
static BOOL resolves(job *j, const char *dll, const char *name, int depth)
{
    char buf[100];
    const char *f, *dot, *q;
    expset *e;
    SIZE_T dl = vx_strlen(dll);
    int i;
    if (depth > 6) return TRUE;                 /* a long chain: assume it is fine */
    if (dl + 5 >= sizeof(buf)) return FALSE;
    vx_memcpy(buf, dll, dl + 1);
    if (dl < 4 || vx_stricmp(buf + dl - 4, ".dll")) vx_memcpy(buf + dl, ".dll", 5);
    e = locate(j, buf);
    /* Windows' own DLLs forward to API sets that its loader resolves itself */
    if (!e || !e->found) return depth > 0 && is_apiset(buf);
    if (name[0] == '#') return TRUE;            /* forwarded by number */
    if ((i = find(e, name)) < 0) {
        /* The loader takes an API set's functions from the DLL behind it, which
         * has more than the set's own file says. Windows 8's kernel32 relies on
         * it (InitOnceComplete, SleepConditionVariableSRW...). */
        int has = is_apiset(buf) && !e->vistaext && in_windows_dir(e->path) ? windows_apiset_has(buf, name) : 0;
        return has > 0 || (has < 0 && depth > 0);
    }
    if (!(f = e->fwd[i])) return TRUE;
    for (dot = NULL, q = f; *q; q++) if (*q == '.') dot = q;
    if (!dot || dot == f || (SIZE_T)(dot - f) >= sizeof(buf)) return FALSE;
    vx_memcpy(buf, f, (SIZE_T)(dot - f));
    buf[dot - f] = 0;
    return resolves(j, buf, dot + 1, depth + 1);
}

static void header(job *j)
{
    if (!j->header_done) { vxlog(j->log, L"%s", j->path); j->header_done = TRUE; }
}

/* Read the names imported through a thunk array. */
static DWORD thunk_names(pe *p, DWORD rva, const char **names, DWORD max, DWORD *ordinals)
{
    DWORD o = rva2off(p, rva), n = 0;
    *ordinals = 0;
    if (!o) return 0;
    for (;;) {
        ULONGLONG v;
        if (o + (p->is64 ? 8 : 4) > p->size) break;
        v = p->is64 ? *(ULONGLONG *)(p->d + o) : *(DWORD *)(p->d + o);
        if (!v) break;
        if (p->is64 ? (v >> 63) : (v >> 31)) (*ordinals)++;
        else if (n < max) {
            const char *s = pe_str(p, (DWORD)(v & 0x7FFFFFFF) + 2);
            if (s) names[n++] = s;
        }
        o += p->is64 ? 8 : 4;
    }
    return n;
}

#define MAXNAMES 4096
static const char *g_names[MAXNAMES];

static void list_names(job *j, const WCHAR *prefix, const char **names, DWORD n)
{
    WCHAR line[1024];
    DWORD i, k = 0;
    SIZE_T len;
    vx_wcscpyn(line, prefix, 1024);
    len = vx_wcslen(line);
    for (i = 0; i < n && k < 12; i++) {
        const char *s;
        if (!names[i]) continue;
        if (k) { line[len++] = ','; line[len++] = ' '; }
        for (s = names[i]; *s && len < 1000; s++) line[len++] = (unsigned char)*s;
        k++;
    }
    if (n > k) { line[len] = 0; vx_wcscatn(line, L", ...", 1024); }
    else line[len] = 0;
    vxlog(j->log, L"%s", line);
}

/* API-set imports ("api-ms-win-core-synch-l1-2-0.dll"). On Vista they are
 * files (VistaExt's, or the Universal C Runtime update's); Windows 7 has the
 * older ones built in and finds newer ones as files. When this Windows
 * cannot provide every function imported through one (for example the C
 * Runtime update's own copy lacks the Windows 8 functions), the import is
 * pointed at vxapi.dll, which has every API set's functions. */
static void do_apiset(job *j, DWORD name_rva, DWORD thunk_rva, BOOL delay, const char *dll, const WCHAR *wdll)
{
    static const char host[] = "vxapi.dll";
    DWORD n, ord, i, missing = 0, w = 0;
    /* a copy shipped with the program is checked like Windows' own: older
     * redistributable copies forward to functions only newer Windows has */
    n = thunk_names(j->p, thunk_rva, g_names, MAXNAMES, &ord);
    for (i = 0; i < n; i++) if (!resolves(j, dll, g_names[i], 0)) missing++;
    if (!missing) return;
    header(j);
    if (starts_i(dll, "api-ms-win-crt-")) {
        vxlog(j->log, L"  %s: needs the Universal C Runtime (Windows update KB2999226)", wdll);
        j->unsupported += (int)missing;
        return;
    }
    for (i = 0; !ord && i < n && resolves(j, host, g_names[i], 0); i++) ;
    if (!ord && i == n) {
        vxlog(j->log, L"  %s -> %hs (%d function(s) this Windows lacks%s)", wdll, host, (int)missing,
              delay ? L", loaded on demand" : L"");
        vx_memcpy(j->p->d + rva2off(j->p, name_rva), host, sizeof(host));
        j->changed = TRUE;
        return;
    }
    for (i = 0; i < n; i++) if (!resolves(j, dll, g_names[i], 0)) g_names[w++] = g_names[i];
    list_names(j, L"  ", g_names, w);
    vxlog(j->log, L"    ^ %d missing from %s%s", (int)w, wdll,
          ord ? L" (it also imports by number, so it is left unchanged)" : L", no VistaExt replacement");
    j->unsupported += (int)w;
}

static BOOL has_ordinal(expset *e, DWORD o)
{
    return e && e->ords && o >= e->ordbase && o - e->ordbase < e->nords && e->ords[o - e->ordbase];
}

/* every ordinal imported through this table exists in both DLLs */
static BOOL ordinals_ok(job *j, DWORD thunk_rva, expset *real, expset *comp)
{
    pe *p = j->p;
    DWORD o = rva2off(p, thunk_rva);
    if (!o) return FALSE;
    for (;;) {
        ULONGLONG v;
        if (o + (p->is64 ? 8 : 4) > p->size) return FALSE;
        v = p->is64 ? *(ULONGLONG *)(p->d + o) : *(DWORD *)(p->d + o);
        if (!v) return TRUE;
        if ((p->is64 ? (v >> 63) : (v >> 31)) &&
            (!has_ordinal(comp, (DWORD)(v & 0xFFFF)) || (real && real->found && !has_ordinal(real, (DWORD)(v & 0xFFFF)))))
            return FALSE;
        o += p->is64 ? 8 : 4;
    }
}

/* name_rva: where the DLL name string lives (rewritten when redirecting) */
static void do_descriptor(job *j, DWORD name_rva, DWORD thunk_rva, BOOL delay)
{
    pe *p = j->p;
    const char *dll = pe_str(p, name_rva);
    WCHAR path[MAX_PATH], wdll[64];
    expset *real, *comp = NULL;
    DWORD n, ord, i, missing = 0, notexp = 0, uncovered = 0;
    int m = -1;
    unsigned k;
    if (!dll || !thunk_rva) return;
    for (k = 0; k < NMAP; k++)
        if (!vx_stricmp(dll, g_map[k].orig) && vx_companion_here(g_map[k].ordinals)) m = (int)k;
    for (i = 0; dll[i] && i < 63; i++) wdll[i] = (unsigned char)dll[i];
    wdll[i] = 0;

    if (m < 0 && !j->survey) {
        /* a DLL Windows lacks that VistaExt provides under its own name: the
         * import goes there, unless Windows has the DLL (Windows 8.1's
         * shcore) or the program ships its own (a d3d12.dll of a game) */
        for (k = 0; k < NNEW; k++) {
            WCHAR sp[MAX_PATH], ap[MAX_PATH];
            expset *w;
            if (vx_stricmp(dll, g_new[k].orig)) continue;
            join(sp, j->sysdir, dll);
            join(ap, j->appdir, dll);
            w = get_exports(sp);
            if ((w && w->found && !w->vistaext) || file_exists(ap)) break;
            join(sp, j->sysdir, g_new[k].priv);
            header(j);
            if (!file_exists(sp)) {
                vxlog(j->log, L"  %s: this Windows has none, and VistaExt's (%hs) is not installed", wdll, g_new[k].priv);
                j->unsupported++;
                return;
            }
            vxlog(j->log, L"  %s -> %hs (this Windows has no %s: VistaExt's%s)", wdll, g_new[k].priv, wdll,
                  delay ? L", loaded on demand" : L"");
            vx_memcpy(p->d + rva2off(p, name_rva), g_new[k].priv, vx_strlen(g_new[k].priv) + 1);
            j->changed = TRUE;
            return;
        }
    }
    real = m >= 0 ? NULL : locate(j, dll);
    if (m >= 0) { join(path, j->sysdir, dll); real = get_exports(path); }
    if (j->survey) {
        /* A program can import one DLL through several tables (common with
         * mixed import libraries). If any of them needs the companion, all of
         * them are switched, so the program gets VistaExt's GetProcAddress,
         * LoadLibraryEx and version functions whichever table they are in. */
        if (m >= 0 && real && real->found) {
            n = thunk_names(p, thunk_rva, g_names, MAXNAMES, &ord);
            for (i = 0; i < n; i++) if (lookup(real, g_names[i]) < 0) { j->need |= 1u << m; break; }
        }
        return;
    }
    if (m < 0 && is_apiset(dll)) { do_apiset(j, name_rva, thunk_rva, delay, dll, wdll); return; }
    if (!real || !real->found) {
        join(path, j->appdir, dll);
        if (m < 0 && file_exists(path)) return;              /* ships with the program */
        if (m < 0) {
            header(j);
            vxlog(j->log, L"  %s: DLL not found on this system%s", wdll, delay ? L" (loaded on demand)" : L"");
            j->unsupported++;
            return;
        }
    }

    n = thunk_names(p, thunk_rva, g_names, MAXNAMES, &ord);
    for (i = 0; i < n; i++) if (lookup(real, g_names[i]) < 0) missing++;

    if (m < 0) {
        if (missing) {
            const char **miss = g_names;      /* compact the missing ones in place */
            DWORD w = 0;
            for (i = 0; i < n; i++) if (lookup(real, g_names[i]) < 0) miss[w++] = g_names[i];
            header(j);
            list_names(j, L"  ", miss, w);
            vxlog(j->log, L"    ^ %d missing from %s, no VistaExt replacement", (int)w, wdll);
            j->unsupported += (int)w;
        }
        return;
    }

    if (!missing && !(j->need & (1u << m)) && !((j->flags & VXP_FORCE) && !vx_stricmp(dll, "kernel32.dll")) &&
        !((j->flags & VXP_LAYER) && !vx_stricmp(dll, "version.dll"))) return;

    {
        WCHAR cdll[64];
        const char *c = g_map[m].comp;
        for (i = 0; c[i]; i++) cdll[i] = (unsigned char)c[i];
        cdll[i] = 0;
        join(path, j->sysdir, c);
        comp = get_exports(path);
        if (!comp || !comp->found) {
            /* (a file can name the DLL twice: the part that lacks nothing says nothing) */
            if (!missing && (j->need & (1u << m))) return;
            header(j);
            if (missing) vxlog(j->log, L"  %s: %d function(s) missing, but VistaExt's %s is not installed", wdll, (int)missing, cdll);
            else vxlog(j->log, L"  %s: VistaExt's %s is not installed", wdll, cdll);
            j->unsupported += (int)missing;
            return;
        }
        header(j);
        for (i = 0; i < n; i++) {
            int inreal = lookup(real, g_names[i]) >= 0, c2 = lookup(comp, g_names[i]);
            if (c2 < 0) { notexp++; if (inreal) continue; }
            if (!inreal && !resolves(j, c, g_names[i], 0)) { uncovered++; continue; }
            g_names[i] = NULL;    /* fine: keep only problem names for the listing */
        }
        if (uncovered || notexp) {
            const char **bad = g_names;
            DWORD w = 0;
            for (i = 0; i < n; i++) if (g_names[i]) bad[w++] = g_names[i];
            list_names(j, L"  still missing: ", bad, w);
            j->unsupported += (int)uncovered;
        }
        if (ord && !(g_map[m].ordinals == 1 && ordinals_ok(j, thunk_rva, real, comp))) {
            vxlog(j->log, L"  %s: imports %d functions by number; left unchanged", wdll, (int)ord);
            return;
        }
        if (notexp) {
            vxlog(j->log, L"  %s: %s lacks %d of its functions; left unchanged", wdll, cdll, (int)notexp);
            return;
        }
        if (missing)
            vxlog(j->log, L"  %s -> %s (%d of %d functions added by VistaExt%s)", wdll, cdll,
                 (int)(missing - uncovered), (int)missing, delay ? L", loaded on demand" : L"");
        else if (j->need & (1u << m))
            vxlog(j->log, L"  %s -> %s (more functions from %s, switched along)", wdll, cdll, wdll);
        else
            vxlog(j->log, L"  %s -> %s (for the settings of this program)", wdll, cdll);
        {
            DWORD o = rva2off(p, name_rva);
            SIZE_T l = vx_strlen(c) + 1;
            vx_memcpy(p->d + o, c, l);
        }
        j->changed = TRUE;
    }
}

/* PE checksum (as computed by imagehlp!CheckSumMappedFile) */
/* the 16-bit ones'-complement sum folded from a plain sum (the end-around
 * carries added back: the same as folding after every word) */
static DWORD fold16(ULONGLONG sum)
{
    while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16);
    return (DWORD)sum;
}

/* PE checksum (as computed by imagehlp!CheckSumMappedFile): every 16-bit
 * word but the checksum's own two, summed with end-around carry, plus the
 * size. Summed 32 bits at a time (two words per step) and folded once. */
static DWORD pe_checksum(BYTE *d, DWORD size, DWORD csoff)
{
    ULONGLONG sum = 0;
    DWORD i;
    for (i = 0; i + 3 < size; i += 4) {
        DWORD x = *(DWORD *)(d + i);
        sum += (x & 0xFFFF) + (x >> 16);
    }
    if (i + 1 < size) { sum += *(WORD *)(d + i); i += 2; }
    if (i < size) sum += d[i];
    if (csoff + 3 < size) sum -= *(WORD *)(d + csoff) + (ULONGLONG)*(WORD *)(d + csoff + 2);
    return fold16(sum) + size;
}

/* The checksum after two words of the file changed (old -> new), from the
 * checksum before: exact (ones'-complement addition), without reading the
 * file. FALSE: the old checksum was not a valid one; sum the file instead. */
static BOOL checksum_update(DWORD *cs, DWORD size, WORD old0, WORD old1, WORD new0, WORD new1)
{
    DWORD s;
    if (*cs < size || (s = *cs - size) > 0xFFFF) return FALSE;
    *cs = fold16((ULONGLONG)s + (WORD)~old0 + (WORD)~old1 + new0 + new1) + size;
    return TRUE;
}

/* Read-only files (programs copied from a CD, some installers) are made
 * writable for the moment and get the attribute back afterwards. */
static DWORD unprotect(const WCHAR *path)
{
    DWORD a = GetFileAttributesW(path);
    if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_READONLY)) {
        SetFileAttributesW(path, a & ~FILE_ATTRIBUTE_READONLY);
        return a;
    }
    return 0;
}

/* The patched bytes replace the file all at once, never in place: they are
 * written to a new file next to it, flushed to the disk, and swapped in with
 * ReplaceFile, which keeps the original's attributes and security - the way
 * Microsoft recommends for updating a file without a half-written state
 * ("Alternatives to using Transactional NTFS"). A power cut or a full disk
 * leaves the original as it was. The original is opened for writing first, as
 * before: a program that runs keeps its file and is patched later. */
#ifndef ERROR_UNABLE_TO_MOVE_REPLACEMENT_2
#define ERROR_UNABLE_TO_MOVE_REPLACEMENT_2 1177L
#endif
/* hdr_off >= 0: only the 4 bytes at hdr_off and at cs_off of d differ from
 * the file - the new file is a copy made by Windows with those written in
 * (no copy of the whole file in memory, no write of all of it) */
static BOOL replace_file(const WCHAR *path, BYTE *d, DWORD size, LONG hdr_off, DWORD cs_off);

static BOOL write_file(const WCHAR *path, BYTE *d, DWORD size) { return replace_file(path, d, size, -1, 0); }

/* the two changed fields (header version, checksum), 4 bytes each, from
 * d (the mapped file, as changed in memory), which is released first: the
 * file must not stay mapped while it is replaced */
static BOOL write_header(const WCHAR *path, BYTE **d, DWORD hdr_off, DWORD cs_off)
{
    BYTE b[8];
    DWORD i;
    for (i = 0; i < 4; i++) { b[i] = (*d)[hdr_off + i]; b[4 + i] = (*d)[cs_off + i]; }
    release_file(*d);
    *d = NULL;
    return replace_file(path, b, 0, (LONG)hdr_off, cs_off);
}

static BOOL put_at(HANDLE h, DWORD off, const BYTE *b, DWORD n)
{
    DWORD put;
    return SetFilePointer(h, (LONG)off, NULL, FILE_BEGIN) == off && WriteFile(h, b, n, &put, NULL) && put == n;
}

static BOOL replace_file(const WCHAR *path, BYTE *d, DWORD size, LONG hdr_off, DWORD cs_off)
{
    WCHAR tmp[MAX_PATH + 16], old[MAX_PATH + 16];
    DWORD attr, put, err;
    HANDLE h;
    BOOL ok = FALSE;
    SIZE_T n = vx_wcslen(path);
    if (n + 7 >= MAX_PATH) { SetLastError(ERROR_FILENAME_EXCED_RANGE); return FALSE; }
    vx_wcscpyn(tmp, path, MAX_PATH + 16);
    vx_wcscatn(tmp, L".vxnew", MAX_PATH + 16);
    vx_wcscpyn(old, path, MAX_PATH + 16);
    vx_wcscatn(old, L".vxold", MAX_PATH + 16);
    attr = unprotect(path);
    /* in use (a running program): left for later, as it always was */
    h = CreateFileW(path, GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) goto out;
    CloseHandle(h);
    DeleteFileW(tmp);                          /* left over from an interrupted earlier try */
    DeleteFileW(old);
    if (hdr_off >= 0) {
        /* Windows copies the file; then only the changed bytes are written */
        if (!CopyFileW(path, tmp, FALSE)) goto out;
        SetFileAttributesW(tmp, FILE_ATTRIBUTE_NORMAL);
        h = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h == INVALID_HANDLE_VALUE) { err = GetLastError(); DeleteFileW(tmp); SetLastError(err); goto out; }
        ok = put_at(h, (DWORD)hdr_off, d, 4) && put_at(h, cs_off, d + 4, 4) && FlushFileBuffers(h);
    } else {
        h = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h == INVALID_HANDLE_VALUE) goto out;
        ok = WriteFile(h, d, size, &put, NULL) && put == size && FlushFileBuffers(h);
    }
    err = GetLastError();
    CloseHandle(h);
    if (!ok) { DeleteFileW(tmp); SetLastError(err); goto out; }
    if (ReplaceFileW(path, tmp, old, REPLACEFILE_IGNORE_MERGE_ERRORS, NULL, NULL)) {
        DeleteFileW(old);
    } else {
        err = GetLastError();
        ok = FALSE;
        /* 1177: the original is under the backup name now: put it back. 1175,
         * 1176: the original is where it was. Either way the new file goes. */
        if (err == ERROR_UNABLE_TO_MOVE_REPLACEMENT_2 && GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES)
            MoveFileExW(old, path, 0);
        DeleteFileW(tmp);
        SetLastError(err);
    }
out:
    err = GetLastError();
    if (attr) SetFileAttributesW(path, attr);
    SetLastError(err);
    return ok;
}

/* the PE file header (time stamp, number of sections...): VistaExt never
 * changes it, a new build of a program practically always does */
static BOOL same_file_header(const BYTE *a, const BYTE *b, DWORD size)
{
    pe pa, pb;
    return pe_open(&pa, (BYTE *)a, size) && pe_open(&pb, (BYTE *)b, size) && pa.nt == pb.nt &&
           !memcmp(a + pa.nt, b + pb.nt, 4 + sizeof(IMAGE_FILE_HEADER));
}

/* Is the file (d, size) the backup b itself, or b with VistaExt's changes?
 * Patching changes a few bytes only (DLL names, bound imports, checksum). A
 * program update changes the size, the file header or far more bytes: then b
 * is outdated. */
static BOOL same_but_patched(const BYTE *d, DWORD size, const WCHAR *b)
{
    DWORD bsize, i, diff = 0;
    BYTE *o = read_file(b, &bsize);
    BOOL ok;
    if (!o) return FALSE;
    ok = bsize == size && same_file_header(d, o, size);
    /* 8 bytes at a time; only a differing block is counted byte by byte */
    for (i = 0; ok && i + 8 <= size; i += 8)
        if (*(const ULONGLONG *)(d + i) != *(const ULONGLONG *)(o + i)) {
            DWORD k;
            for (k = i; k < i + 8; k++) if (d[k] != o[k] && ++diff > 4096) ok = FALSE;
        }
    for (; ok && i < size; i++) if (d[i] != o[i] && ++diff > 4096) ok = FALSE;
    release_file(o);
    return ok;
}

/* Patched files are listed under HKLM\SOFTWARE\VistaExt\Patched so that
 * "vxpatch /undoall" (run by the uninstaller) can put every one back. */
#define VX_REG_PATCHED VX_REG_ROOT L"\\Patched"

/* vxauto works on files in a user's own folders AS that user (so that the
 * user cannot trick the SYSTEM service into writing elsewhere); the list of
 * patched files is still written as the service itself. */
HANDLE vxp_unimpersonate(void)
{
    HANDLE t = NULL;
    if (!OpenThreadToken(GetCurrentThread(), TOKEN_IMPERSONATE, TRUE, &t)) return NULL;
    RevertToSelf();
    return t;
}

void vxp_reimpersonate(HANDLE t)
{
    if (!t) return;
    SetThreadToken(NULL, t);
    CloseHandle(t);
}

/* data: "user" when the user chose it (vxpatch, VistaExt's window), so that
 * the service never takes it back; "" when the service did it */
static void record_patched_as(const WCHAR *path, BOOL add, const WCHAR *data)
{
    HKEY k;
    HANDLE imp = vxp_unimpersonate();
    if (!RegCreateKeyExW(HKEY_LOCAL_MACHINE, VX_REG_PATCHED, 0, NULL, 0, KEY_QUERY_VALUE | KEY_SET_VALUE | VX_REG_VIEW, NULL, &k, NULL)) {
        if (add) {
            WCHAR old[16];
            DWORD cb = sizeof(old) - sizeof(WCHAR), type;
            /* once chosen by the user, it stays the user's choice */
            if (!*data && !RegQueryValueExW(k, path, NULL, &type, (BYTE *)old, &cb) && type == REG_SZ) {
                old[cb / sizeof(WCHAR)] = 0;
                if (!vx_wcsicmp(old, L"user")) data = L"user";
            }
            RegSetValueExW(k, path, 0, REG_SZ, (const BYTE *)data, (DWORD)((vx_wcslen(data) + 1) * sizeof(WCHAR)));
        } else RegDeleteValueW(k, path);
        RegCloseKey(k);
    }
    vxp_reimpersonate(imp);
}

static void record_patched(const WCHAR *path, BOOL add) { record_patched_as(path, add, L""); }

/* A file with more than one name (hard link) or a link itself: writing it
 * would change another file too - possibly one this user may not change. */
static BOOL several_names(const WCHAR *path)
{
    BY_HANDLE_FILE_INFORMATION fi;
    BOOL r = FALSE;
    HANDLE h = CreateFileW(path, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                           OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (h == INVALID_HANDLE_VALUE) return FALSE;
    if (GetFileInformationByHandle(h, &fi))
        r = fi.nNumberOfLinks > 1 || (fi.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT);
    CloseHandle(h);
    return r;
}

static void backup_name(const WCHAR *path, WCHAR *out);

/* ---- in-memory mode: registering a program for vxload.dll -----------------
 * Image File Execution Options make Windows load vxload.dll into the program
 * before its imports are resolved; HKLM\SOFTWARE\VistaExt\Memory lists the
 * full paths vxload acts for (IFEO only knows file names). Values VistaExt
 * finds there (another tool's GlobalFlag or verifier DLLs) are kept and put
 * back when the program is unregistered. Both registry views are written on
 * 64-bit Windows. */
#define VX_REG_MEMORY VX_REG_ROOT L"\\Memory"
#define VX_IFEO L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Image File Execution Options\\"
#define FLG_APPLICATION_VERIFIER 0x100

static int reg_views(REGSAM *v)
{
    BOOL wow = FALSE;
    if (sizeof(void *) == 8 || (IsWow64Process(GetCurrentProcess(), &wow) && wow)) {
        v[0] = KEY_WOW64_64KEY;
        v[1] = KEY_WOW64_32KEY;
        return 2;
    }
    v[0] = 0;
    return 1;
}

static const WCHAR *file_part(const WCHAR *p)
{
    const WCHAR *b = p;
    for (; *p; p++) if (*p == '\\' || *p == '/') b = p + 1;
    return b;
}

/* remove (or check for) a word in a space/comma separated list */
static BOOL list_drop(WCHAR *list, const WCHAR *word, BOOL drop)
{
    WCHAR *s = list, *w;
    SIZE_T n = vx_wcslen(word);
    BOOL found = FALSE;
    while (*s) {
        while (*s == ' ' || *s == ',') s++;
        w = s;
        while (*s && *s != ' ' && *s != ',') s++;
        if ((SIZE_T)(s - w) == n && !vx_wcsnicmp(w, word, n)) {
            found = TRUE;
            if (drop) {
                WCHAR *t = w, *f = s;
                while (*f == ' ' || *f == ',') f++;
                while ((*t++ = *f++)) ;
                s = w;
            }
        }
    }
    if (drop) {                                   /* trailing separators */
        SIZE_T l = vx_wcslen(list);
        while (l && (list[l - 1] == ' ' || list[l - 1] == ',')) list[--l] = 0;
    }
    return found;
}

static BOOL qdword(HKEY k, const WCHAR *name, DWORD *v)
{
    DWORD type, cb = sizeof(*v);
    return !RegQueryValueExW(k, name, NULL, &type, (BYTE *)v, &cb) && type == REG_DWORD;
}

static void sdword(HKEY k, const WCHAR *name, DWORD v)
{
    RegSetValueExW(k, name, 0, REG_DWORD, (const BYTE *)&v, sizeof(v));
}

/* does the program's header ask for a newer Windows than this one? */
static BOOL too_new(const pe *p)
{
    const WORD *ss = (const WORD *)(p->d + p->opt + 48);       /* Major/MinorSubsystemVersion, PE32 and PE32+ */
    return ss[0] > VX_OS / 100 || (ss[0] == VX_OS / 100 && ss[1] > VX_OS % 100);
}

/* Windows does not start a program whose header asks for a newer one. Such a
 * program gets an entry "Debugger", so that Windows starts vxrun (src/vxrun)
 * in its place, and that starts the program; its file stays as it is.
 * out: the entry's text for this program; FALSE: it needs none. */
static BOOL runner_for(const WCHAR *path, WCHAR *out, SIZE_T cch)
{
    WCHAR dir[MAX_PATH], exe[MAX_PATH + 40];
    DWORD size, n;
    BYTE *d;
    pe p;
    BOOL r = FALSE, console = FALSE;
    if (!(d = read_file(path, &size))) return FALSE;
    if (pe_open(&p, d, size) && too_new(&p)) {
        r = TRUE;
        console = *(WORD *)(d + p.opt + 68) == IMAGE_SUBSYSTEM_WINDOWS_CUI;
    }
    release_file(d);
    if (!r) return FALSE;
    /* the installed one: a vxpatch run from some other folder may be gone tomorrow */
    if (!(n = GetEnvironmentVariableW(L"ProgramFiles", dir, MAX_PATH)) || n >= MAX_PATH) return FALSE;
    vx_wcscpyn(exe, dir, MAX_PATH + 40);
    vx_wcscatn(exe, console ? L"\\VistaExt\\vxrunc.exe" : L"\\VistaExt\\vxrun.exe", MAX_PATH + 40);
    if (!file_exists(exe)) return FALSE;
    vx_wcscpyn(out, L"\"", cch);
    vx_wcscatn(out, exe, cch);
    vx_wcscatn(out, L"\" \"", cch);
    vx_wcscatn(out, file_part(path), cch);
    vx_wcscatn(out, L"\"", cch);
    return TRUE;
}
#define RUNNER_MAX (MAX_PATH * 2 + 60)

static BOOL names_vxrun(const WCHAR *debugger)
{
    for (; *debugger; debugger++) if (!vx_wcsnicmp(debugger, L"\\vxrun", 6)) return TRUE;
    return FALSE;
}

/* The entry "Debugger" of an open Image File Execution Options key. Another
 * tool's is left alone. TRUE: it is changed, or would be (dry). */
static BOOL runner_set(HKEY k, const WCHAR *runner, BOOL dry)
{
    WCHAR now[RUNNER_MAX];
    DWORD v, type = 0, cb = sizeof(now) - sizeof(WCHAR);
    LONG e;
    vx_memset(now, 0, sizeof(now));
    e = RegQueryValueExW(k, L"Debugger", NULL, &type, (BYTE *)now, &cb);
    if (e != ERROR_FILE_NOT_FOUND && (!qdword(k, L"VistaExtSetDebugger", &v) || (!e && !vx_wcsicmp(now, runner)))) return FALSE;
    if (dry) return TRUE;
    sdword(k, L"VistaExtSetDebugger", 1);          /* first: an entry of ours always has the mark */
    return !RegSetValueExW(k, L"Debugger", 0, REG_SZ, (const BYTE *)runner, (DWORD)((vx_wcslen(runner) + 1) * sizeof(WCHAR)));
}

/* runner: the program's entry "Debugger", NULL: none needed */
static void ifeo_set(const WCHAR *exe, REGSAM view, BOOL on, const WCHAR *runner)
{
    WCHAR key[MAX_PATH + 100], dl[600];
    HKEY k;
    DWORD v, type, cb;
    vx_wcscpyn(key, VX_IFEO, MAX_PATH + 100);
    vx_wcscatn(key, exe, MAX_PATH + 100);
    if (on) {
        if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, key, 0, NULL, 0, KEY_QUERY_VALUE | KEY_SET_VALUE | view, NULL, &k, NULL)) return;
        if (qdword(k, L"VistaExt", &v)) {                                 /* already set up */
            if (runner) runner_set(k, runner, FALSE);
            RegCloseKey(k);
            return;
        }
        if (qdword(k, L"GlobalFlag", &v)) { sdword(k, L"VistaExtPrevGlobalFlag", v); v |= FLG_APPLICATION_VERIFIER; }
        else v = FLG_APPLICATION_VERIFIER;
        sdword(k, L"GlobalFlag", v);
        cb = sizeof(dl) - 2 * sizeof(WCHAR);
        if (!RegQueryValueExW(k, L"VerifierDlls", NULL, &type, (BYTE *)dl, &cb) && type == REG_SZ) {
            dl[cb / sizeof(WCHAR)] = 0;
            if (!list_drop(dl, L"vxload.dll", FALSE)) {
                vx_wcscatn(dl, dl[0] ? L" vxload.dll" : L"vxload.dll", 600);
                RegSetValueExW(k, L"VerifierDlls", 0, REG_SZ, (const BYTE *)dl, (DWORD)((vx_wcslen(dl) + 1) * sizeof(WCHAR)));
            }
        } else
            RegSetValueExW(k, L"VerifierDlls", 0, REG_SZ, (const BYTE *)L"vxload.dll", sizeof(L"vxload.dll"));
        /* any value turns off the verifier's own default checks (heap, handles, locks) */
        if (!qdword(k, L"VerifierFlags", &v)) { sdword(k, L"VerifierFlags", 0x80000000); sdword(k, L"VistaExtSetVerifierFlags", 1); }
        sdword(k, L"VistaExt", 1);
        if (runner) runner_set(k, runner, FALSE);
        RegCloseKey(k);
        return;
    }
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, key, 0, KEY_QUERY_VALUE | KEY_SET_VALUE | view, &k)) return;
    if (!qdword(k, L"VistaExt", &v)) { RegCloseKey(k); return; }          /* not ours */
    if (qdword(k, L"VistaExtPrevGlobalFlag", &v)) sdword(k, L"GlobalFlag", v);
    else RegDeleteValueW(k, L"GlobalFlag");
    cb = sizeof(dl) - 2 * sizeof(WCHAR);
    if (!RegQueryValueExW(k, L"VerifierDlls", NULL, &type, (BYTE *)dl, &cb) && type == REG_SZ) {
        dl[cb / sizeof(WCHAR)] = 0;
        list_drop(dl, L"vxload.dll", TRUE);
        if (dl[0]) RegSetValueExW(k, L"VerifierDlls", 0, REG_SZ, (const BYTE *)dl, (DWORD)((vx_wcslen(dl) + 1) * sizeof(WCHAR)));
        else RegDeleteValueW(k, L"VerifierDlls");
    }
    if (qdword(k, L"VistaExtSetVerifierFlags", &v)) RegDeleteValueW(k, L"VerifierFlags");
    if (qdword(k, L"VistaExtSetDebugger", &v)) {
        WCHAR now[RUNNER_MAX];
        cb = sizeof(now) - sizeof(WCHAR);
        vx_memset(now, 0, sizeof(now));
        if (!RegQueryValueExW(k, L"Debugger", NULL, &type, (BYTE *)now, &cb) && names_vxrun(now)) RegDeleteValueW(k, L"Debugger");
        RegDeleteValueW(k, L"VistaExtSetDebugger");
    }
    RegDeleteValueW(k, L"VistaExtPrevGlobalFlag");
    RegDeleteValueW(k, L"VistaExtSetVerifierFlags");
    RegDeleteValueW(k, L"VistaExt");
    {
        DWORD nk = 1, nv = 1;
        BOOL empty = !RegQueryInfoKeyW(k, NULL, NULL, NULL, &nk, NULL, NULL, &nv, NULL, NULL, NULL, NULL) && !nk && !nv;
        RegCloseKey(k);
        if (empty) {                                /* the key was VistaExt's alone */
            HKEY parent;
            if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Image File Execution Options",
                               0, KEY_ALL_ACCESS | view, &parent)) {
                RegDeleteKeyW(parent, exe);
                RegCloseKey(parent);
            }
        }
    }
}

/* the kind of registration asked for (its data in the registry) */
static const WCHAR *mem_kind(DWORD flags)
{
    return (flags & VXP_WATCH) ? L"watch" : (flags & VXP_SETUP) ? L"setup" : (flags & VXP_USER) ? L"user" : L"";
}

/* Is this registration new, or more than the program has now? A setup that is
 * only watched can be made to run with VistaExt, and the user's own choice is
 * recorded over the service's; never the other way round. */
static BOOL mem_outranks(const WCHAR *path, const WCHAR *kind)
{
    WCHAR now[16];
    HKEY k;
    DWORD type = 0, cb = sizeof(now) - sizeof(WCHAR);
    LONG e;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_MEMORY, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) return TRUE;
    vx_memset(now, 0, sizeof(now));
    e = RegQueryValueExW(k, path, NULL, &type, (BYTE *)now, &cb);
    RegCloseKey(k);
    if (e == ERROR_FILE_NOT_FOUND) return TRUE;
    if (e || type != REG_SZ || !vx_wcsicmp(kind, L"watch")) return FALSE;
    if (!vx_wcsicmp(now, L"watch")) return TRUE;
    return !now[0] && kind[0];
}

BOOL vxp_memory_registered(const WCHAR *path)
{
    HKEY k;
    BOOL r;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_MEMORY, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) return FALSE;
    r = !RegQueryValueExW(k, path, NULL, NULL, NULL, NULL);
    RegCloseKey(k);
    return r;
}

static BOOL ends_with(const WCHAR *s, const WCHAR *suf)
{
    SIZE_T a = vx_wcslen(s), b = vx_wcslen(suf);
    return a >= b && !vx_wcsicmp(s + a - b, suf);
}

/* A program: an .exe, or the second half of an Inno Setup setup, which that
 * unpacks as Temp\is-XXXXX.tmp\<the setup's name>.tmp and starts. It is a
 * normal program, does all the work, and checks the Windows version. */
BOOL vxp_is_program(const WCHAR *path)
{
    const WCHAR *f = file_part(path), *d = f;
    if (ends_with(path, L".exe")) return TRUE;
    if (!ends_with(path, L".tmp") || f - path < 10 || vx_wcsnicmp(f - 5, L".tmp\\", 5)) return FALSE;
    for (d = f - 1; d > path && d[-1] != '\\'; d--) ;
    return !vx_wcsnicmp(d, L"is-", 3);
}

/* the same file name, .exe or .tmp: a setup and the copy of itself, or the
 * second half, that it unpacked (WiX, Inno Setup) */
BOOL vxp_same_setup(const WCHAR *a, const WCHAR *b)
{
    SIZE_T n;
    if (!vxp_is_program(a) || !vxp_is_program(b)) return FALSE;
    a = file_part(a);
    b = file_part(b);
    n = vx_wcslen(a);
    return n == vx_wcslen(b) && !vx_wcsnicmp(a, b, n - 4);
}

/* registered as a setup that runs with VistaExt, not only watched */
BOOL vxp_memory_setup(const WCHAR *path)
{
    WCHAR now[16];
    HKEY k;
    DWORD type = 0, cb = sizeof(now) - sizeof(WCHAR);
    BOOL r;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_MEMORY, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) return FALSE;
    vx_memset(now, 0, sizeof(now));
    r = !RegQueryValueExW(k, path, NULL, &type, (BYTE *)now, &cb) && type == REG_SZ && !vx_wcsicmp(now, L"setup");
    RegCloseKey(k);
    return r;
}

/* another registered program with the same file name (IFEO is shared) */
static BOOL name_still_used(const WCHAR *exe)
{
    HKEY k;
    WCHAR name[MAX_PATH + 8];
    DWORD i, n;
    BOOL used = FALSE;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_MEMORY, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) return FALSE;
    for (i = 0; !used; i++) {
        n = MAX_PATH + 8;
        if (RegEnumValueW(k, i, name, &n, NULL, NULL, NULL, NULL)) break;
        if (!vx_wcsicmp(file_part(name), exe)) used = TRUE;
    }
    RegCloseKey(k);
    return used;
}

/* Is VistaExt switched on (HKLM\SOFTWARE\VistaExt "Enabled", default on)? */
BOOL vxp_enabled(void) { return vx_setting(L"Enabled", 1) != 0; }

/* Does Windows have a program of this name? Image File Execution Options go
 * by file name, so VistaExt never registers such a name: Windows' program
 * would get the verifier too, and would not start at all if vxload.dll were
 * missing. Checked: the Windows folder, System32, SysWOW64, wbem, and the
 * Windows programs in Program Files.
 * Not System32\oobe and System32\sysprep: their programs run only while
 * Windows itself is being set up (first start, sysprep), and Vista, 7 and 8
 * all have an oobe\Setup.exe - counting it made every installer called
 * setup.exe (Chromium's, Brave's, Edge's, countless others) impossible to
 * set up. If such a name is registered, that Windows program gets vxload
 * too, which acts only for the exact paths registered (and leaves every
 * other program of the name as it is). */
BOOL vxp_windows_name(const WCHAR *name)
{
    static const WCHAR *sub[] = { L"", L"\\System32", L"\\SysWOW64", L"\\System32\\wbem", L"\\SysWOW64\\wbem",
                                  L"\\ehome" };
    static const WCHAR *pf[] = { L"Windows Defender", L"Internet Explorer", L"Windows Sidebar", L"Windows Media Player",
                                 L"Windows Mail", L"Windows Photo Viewer", L"Windows Journal", L"Windows Calendar",
                                 L"Windows Collaboration", L"Windows NT\\Accessories", L"Movie Maker", L"DVD Maker" };
    static const WCHAR *env[] = { L"ProgramW6432", L"ProgramFiles", L"ProgramFiles(x86)" };
    WCHAR p[MAX_PATH * 2 + 40], w[MAX_PATH];
    unsigned i, e;
    BOOL wow = FALSE;
    /* (a longer name counts as Windows': never registered. Paths below are
     * built with bounded copies, so no folder length can overflow p) */
    if (!name || !name[0] || vx_wcslen(name) > 100) return TRUE;
    if (!GetWindowsDirectoryW(w, MAX_PATH)) return TRUE;
    IsWow64Process(GetCurrentProcess(), &wow);
    for (i = 0; i < sizeof(sub) / sizeof(sub[0]); i++) {
        /* a 32-bit caller on 64-bit Windows: the real System32 is "Sysnative" */
        vx_wcscpyn(p, w, MAX_PATH * 2 + 40);
        if (wow && !vx_wcsnicmp(sub[i], L"\\System32", 9)) {
            vx_wcscatn(p, L"\\Sysnative", MAX_PATH * 2 + 40);
            vx_wcscatn(p, sub[i] + 9, MAX_PATH * 2 + 40);
        } else vx_wcscatn(p, sub[i], MAX_PATH * 2 + 40);
        vx_wcscatn(p, L"\\", MAX_PATH * 2 + 40);
        vx_wcscatn(p, name, MAX_PATH * 2 + 40);
        if (GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES) return TRUE;
    }
    for (e = 0; e < 3; e++) {
        WCHAR root[MAX_PATH];
        if (!GetEnvironmentVariableW(env[e], root, MAX_PATH)) continue;
        for (i = 0; i < sizeof(pf) / sizeof(pf[0]); i++) {
            vx_wcscpyn(p, root, MAX_PATH * 2 + 40);
            vx_wcscatn(p, L"\\", MAX_PATH * 2 + 40);
            vx_wcscatn(p, pf[i], MAX_PATH * 2 + 40);
            vx_wcscatn(p, L"\\", MAX_PATH * 2 + 40);
            vx_wcscatn(p, name, MAX_PATH * 2 + 40);
            if (GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES) return TRUE;
        }
    }
    return FALSE;
}

static void mem_register_as(const WCHAR *path, BOOL on, const WCHAR *data);
static void mem_register(const WCHAR *path, BOOL on) { mem_register_as(path, on, L""); }
static void mem_register_as(const WCHAR *path, BOOL on, const WCHAR *data)
{
    REGSAM v[2];
    int nv = reg_views(v), i;
    HKEY k;
    HANDLE imp;
    WCHAR runner[RUNNER_MAX];
    BOOL run;
    if (on && vxp_windows_name(file_part(path))) return;      /* never (see above) */
    run = on && runner_for(path, runner, RUNNER_MAX);          /* (read as whoever asked for it) */
    imp = vxp_unimpersonate();
    for (i = 0; i < nv; i++) {
        if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, VX_REG_MEMORY, 0, NULL, 0, KEY_SET_VALUE | v[i], NULL, &k, NULL)) continue;
        if (on) RegSetValueExW(k, path, 0, REG_SZ, (const BYTE *)data, (DWORD)((vx_wcslen(data) + 1) * sizeof(WCHAR)));
        else RegDeleteValueW(k, path);
        RegCloseKey(k);
    }
    /* while VistaExt is switched off, only the list is kept: the switch
     * writes the Image File Execution Options when it is turned on again */
    if ((on && vxp_enabled()) || (!on && !name_still_used(file_part(path))))
        for (i = 0; i < nv; i++) ifeo_set(file_part(path), v[i], on, run ? runner : NULL);
    vxp_reimpersonate(imp);
}

/* A registered program whose file was replaced by one that asks for a newer
 * Windows: its entry "Debugger". TRUE: it is set now, or would be (dry). */
BOOL vxp_renew_start(const WCHAR *path, BOOL dry)
{
    WCHAR runner[RUNNER_MAX], key[MAX_PATH + 100];
    REGSAM v[2];
    int nv = reg_views(v), i;
    HKEY k;
    HANDLE imp;
    BOOL r = FALSE;
    if (!vxp_enabled() || vxp_windows_name(file_part(path)) || !runner_for(path, runner, RUNNER_MAX)) return FALSE;
    vx_wcscpyn(key, VX_IFEO, MAX_PATH + 100);
    vx_wcscatn(key, file_part(path), MAX_PATH + 100);
    imp = vxp_unimpersonate();
    for (i = 0; i < nv; i++) {
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, key, 0, KEY_QUERY_VALUE | (dry ? 0 : KEY_SET_VALUE) | v[i], &k)) continue;
        if (runner_set(k, runner, dry)) r = TRUE;
        RegCloseKey(k);
    }
    vxp_reimpersonate(imp);
    return r;
}

/* Squirrel's installers (Discord, Slack, GitHub Desktop and many more) unpack
 * their Update.exe to AppData\Local\SquirrelTemp, start it at once, and it
 * starts the program it unpacks at once. From a watched folder the setup
 * itself is watched, and everything it starts is looked at first. From a USB
 * stick nothing is, and Windows refuses a program whose header asks for
 * Windows 10 ("Installation has failed"). The path is always the same, so it
 * is registered to be watched before the file exists, and stays registered
 * when Squirrel deletes it. */
static const WCHAR g_squirrel[] = L"\\SquirrelTemp\\Update.exe";

BOOL vxp_expected(const WCHAR *path)
{
    SIZE_T n = vx_wcslen(path), m = sizeof(g_squirrel) / sizeof(WCHAR) - 1;
    return n > m && !vx_wcsicmp(path + n - m, g_squirrel);
}

void vxp_expect_squirrel(const WCHAR *local_appdata)
{
    WCHAR p[MAX_PATH + 40];
    vx_wcscpyn(p, local_appdata, MAX_PATH);
    vx_wcscatn(p, g_squirrel, MAX_PATH + 40);
    if (vx_wcslen(p) < MAX_PATH && !vxp_memory_registered(p)) mem_register_as(p, TRUE, L"watch");
}

/* the on/off switch: Image File Execution Options for every registered
 * program (the list itself stays). Returns the number of programs. */
int vxp_memory_switch(BOOL on, vxp_log_fn fn, void *ctx)
{
    logger lg = { fn, ctx };
    REGSAM v[2];
    int nv = reg_views(v), i, count = 0;
    HKEY k;
    WCHAR name[MAX_PATH + 8];
    DWORD n, idx;
    HANDLE imp = vxp_unimpersonate();
    if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_MEMORY, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) {
        for (idx = 0; ; idx++) {
            n = MAX_PATH + 8;
            if (RegEnumValueW(k, idx, name, &n, NULL, NULL, NULL, NULL)) break;
            if (on && vxp_windows_name(file_part(name))) continue;
            {
                WCHAR runner[RUNNER_MAX];
                BOOL run = on && runner_for(name, runner, RUNNER_MAX);
                for (i = 0; i < nv; i++) ifeo_set(file_part(name), v[i], on, run ? runner : NULL);
            }
            count++;
        }
        RegCloseKey(k);
    }
    vxlog(&lg, on ? L"%d program(s): VistaExt redirects their imports again when they start"
                  : L"%d program(s): Image File Execution Options removed (the list is kept for switching on)", count);
    vxp_reimpersonate(imp);
    return count;
}

BOOL vxp_memory_available(void)
{
    WCHAR p[MAX_PATH];
    GetSystemDirectoryW(p, MAX_PATH);
    vx_wcscatn(p, L"\\vxload.dll", MAX_PATH);
    return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES;
}

DWORD vxp_default_mode(void)
{
    HKEY k;
    WCHAR m[16] = L"";
    DWORD type, cb = sizeof(m) - sizeof(WCHAR);
    if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_ROOT, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) {
        if (RegQueryValueExW(k, L"Mode", NULL, &type, (BYTE *)m, &cb) || type != REG_SZ) m[0] = 0;
        RegCloseKey(k);
    }
    if (!vx_wcsicmp(m, L"file") || !vxp_memory_available()) return 0;
    return VXP_MEMORY;
}

/* does anything in the folder of this program (and below) need VistaExt? */
BOOL vxp_folder_needs(const WCHAR *file)
{
    WCHAR dir[MAX_PATH];
    SIZE_T n;
    vxp_stats probe = { 0 };
    vx_wcscpyn(dir, file, MAX_PATH);
    n = vx_wcslen(dir);
    while (n && dir[n - 1] != '\\') n--;
    if (n <= 3) return FALSE;                      /* never walk a whole drive */
    dir[n - 1] = 0;
    vxp_process_dir(dir, VXP_DRYRUN | VXP_QUIET, NULL, NULL, &probe);
    return probe.patched > 0;
}

static BOOL user_tagged(const WCHAR *key, const WCHAR *path)
{
    HKEY k;
    WCHAR data[16];
    DWORD cb = sizeof(data) - sizeof(WCHAR), type;
    BOOL r = FALSE;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, key, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) return FALSE;
    if (!RegQueryValueExW(k, path, NULL, &type, (BYTE *)data, &cb) && type == REG_SZ) {
        data[cb / sizeof(WCHAR)] = 0;
        r = !vx_wcsicmp(data, L"user");
    }
    RegCloseKey(k);
    return r;
}

/* the user chose this program: registered (in memory) or patched (on disk) by them */
BOOL vxp_user_registered(const WCHAR *path)
{
    return user_tagged(VX_REG_MEMORY, path) || user_tagged(VX_REG_PATCHED, path);
}

/* ---- does a program run on this Windows by itself? ------------------------
 * What Windows' loader needs before the program's first instruction: its
 * header must accept this Windows, and every function imported (not
 * delay-loaded) by it and by the DLLs it loads at start must exist - in
 * Windows' DLLs, through Windows' API sets, or in the program's own DLLs
 * (checked the same way). VistaExt's own files do not count: the question is
 * how the program fares without VistaExt. Where the loader would take a DLL
 * from somewhere this cannot see (side-by-side assemblies, PATH), the
 * program is given the benefit of the doubt. A file VistaExt changed is
 * judged by its original (.vxorig). */
#define NATIVE_FILES 96
typedef struct {
    WCHAR appdir[MAX_PATH];
    WCHAR (*seen)[MAX_PATH];
    int nseen;
} natctx;

/* The reason in words, cut to the caller's buffer. Names in it come from any
 * file and can be of any length: wvsprintf stops at 1024 characters. */
static void say_why(WCHAR *why, SIZE_T cch, const WCHAR *fmt, ...)
{
    WCHAR m[1100];
    va_list ap;
    if (!why || !cch) return;
    va_start(ap, fmt);
    wvsprintfW(m, fmt, ap);
    va_end(ap);
    vx_wcscpyn(why, m, cch);
}

static void why_missing(WCHAR *why, SIZE_T cch, const WCHAR *file, const char *dll, const char *name, DWORD more)
{
    say_why(why, cch, L"%s: %.80hs!%.200hs%s", file_part(file), dll, name, more ? L" and more" : L"");
}

static BOOL native_image(const WCHAR *path, BOOL top, natctx *nc, WCHAR *why, SIZE_T cch)
{
    WCHAR sysdir[MAX_PATH], src[MAX_PATH + 8];
    logger lg = { NULL, NULL };
    DWORD size, o, n, ord, i;
    BYTE *d;
    pe p;
    job j;
    BOOL ok = TRUE;
    int k;
    for (k = 0; k < nc->nseen; k++) if (!vx_wcsicmp(nc->seen[k], path)) return TRUE;
    if (nc->nseen >= NATIVE_FILES) return TRUE;
    vx_wcscpyn(nc->seen[nc->nseen++], path, MAX_PATH);
    backup_name(path, src);
    if (!file_exists(src)) vx_wcscpyn(src, path, MAX_PATH + 8);
    if (!(d = read_file(src, &size))) return TRUE;               /* cannot tell */
    if (!pe_open(&p, d, size)) { release_file(d); return TRUE; }
    if (top) {
        WORD *ss = (WORD *)(d + p.opt + 48);
        const DWORD maj = VX_OS / 100, min = VX_OS % 100;
        DWORD rmaj = 0, rmin = 0;
        vx_real_version(&rmaj, &rmin);
        if (!rmaj) { rmaj = maj; rmin = min; }
        if (ss[0] > rmaj || (ss[0] == rmaj && ss[1] > rmin)) {
            say_why(why, cch, L"%s: its header asks for Windows %u.%u", file_part(path), ss[0], ss[1]);
            release_file(d);
            return FALSE;
        }
    }
    sys_dir(p.is64, sysdir);
    vx_memset(&j, 0, sizeof(j));
    j.p = &p; j.log = &lg; j.sysdir = sysdir; j.appdir = nc->appdir; j.path = path; j.windows_only = TRUE;
    o = p.ndir > 1 && p.dir[1].VirtualAddress ? rva2off(&p, p.dir[1].VirtualAddress) : 0;
    while (ok && o && o + sizeof(IMAGE_IMPORT_DESCRIPTOR) <= size) {
        IMAGE_IMPORT_DESCRIPTOR *id = (void *)(d + o);
        DWORD thunk = id->OriginalFirstThunk ? id->OriginalFirstThunk : id->FirstThunk;
        const char *dll;
        WCHAR ap[MAX_PATH];
        expset *e;
        o += sizeof(*id);
        if (!id->Name) break;
        if (!thunk || (!id->OriginalFirstThunk && id->TimeDateStamp)) continue;
        if (!(dll = pe_str(&p, id->Name))) continue;
        join(ap, nc->appdir, dll);
        e = locate(&j, dll);
        if (e && !vx_wcsicmp(e->path, ap)) {
            /* one of the program's own DLLs: what it needs counts too */
            if (!native_image(ap, FALSE, nc, why, cch)) { ok = FALSE; break; }
            n = thunk_names(&p, thunk, g_names, MAXNAMES, &ord);
            for (i = 0; i < n; i++)
                if (lookup(e, g_names[i]) < 0) { why_missing(why, cch, path, dll, g_names[i], 0); ok = FALSE; break; }
            continue;
        }
        n = thunk_names(&p, thunk, g_names, MAXNAMES, &ord);
        if (!e) {
            if (!is_apiset(dll)) continue;          /* side-by-side, PATH...: cannot tell */
            for (i = 0; i < n; i++)
                if (!windows_apiset_has(dll, g_names[i])) { why_missing(why, cch, path, dll, g_names[i], n - i - 1); ok = FALSE; break; }
            continue;          /* (-1, cannot tell: given the benefit of the doubt) */
        }
        for (i = 0; i < n; i++)
            if (!resolves(&j, dll, g_names[i], 0)) { why_missing(why, cch, path, dll, g_names[i], n - i - 1); ok = FALSE; break; }
    }
    release_file(d);
    return ok;
}

/* The DLL names written in a file (ASCII or UTF-16): each ".dll" with the
 * name characters before it. One pass over the file. */
#define NAMED_MAX 256
static int named_in(const BYTE *d, DWORD size, WCHAR (*out)[64])
{
    int n = 0, k;
    DWORD i;
    for (i = 4; i + 4 <= size && n < NAMED_MAX; i++) {
        WCHAR nm[64];
        int len = 0, step;
        DWORD j;
        if (d[i] != '.') continue;
        if ((d[i + 1] | 32) == 'd' && (d[i + 2] | 32) == 'l' && (d[i + 3] | 32) == 'l') step = 1;
        else if (i + 6 <= size && (d[i + 2] | 32) == 'd' && !d[i + 1] && !d[i + 3] && (d[i + 4] | 32) == 'l' && !d[i + 5] &&
                 i + 7 <= size && (d[i + 6] | 32) == 'l') step = 2;
        else continue;
        if (step == 1 && i + 4 < size && ((d[i + 4] | 32) >= 'a' && (d[i + 4] | 32) <= 'z')) continue;   /* ".dllx" */
        /* back to the start of the name */
        j = i;
        while (j >= (DWORD)step && len < 56) {
            BYTE c = d[j - step];
            if (step == 2 && d[j - 1]) break;          /* high byte of a UTF-16 character */
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' ||
                  c == '.')) break;
            j -= step;
            len++;
        }
        if (len < 1 || len > 56) continue;
        for (k = 0; k < len; k++) nm[k] = d[j + (DWORD)k * step];
        vx_wcscpyn(nm + len, L".dll", 8);
        for (k = 0; k < n && vx_wcsicmp(out[k], nm); k++) ;
        if (k == n) vx_wcscpyn(out[n++], nm, 64);
    }
    return n;
}

/* drops from names[] the DLLs the file imports (judged already, or - on
 * demand, delay-loaded - checked for by the program first) */
static int drop_imported(BYTE *d, DWORD size, WCHAR (*names)[64], int n)
{
    pe p;
    int pass;
    if (!pe_open(&p, d, size)) return n;
    for (pass = 0; pass < 2; pass++) {
        DWORD idx = pass ? 13 : 1, step = pass ? 32 : sizeof(IMAGE_IMPORT_DESCRIPTOR), o;
        o = p.ndir > idx && p.dir[idx].VirtualAddress ? rva2off(&p, p.dir[idx].VirtualAddress) : 0;
        while (o && o + step <= size) {
            DWORD attr = *(DWORD *)(d + o), name = pass ? *(DWORD *)(d + o + 4) : ((IMAGE_IMPORT_DESCRIPTOR *)(d + o))->Name;
            const char *dll;
            int k;
            o += step;
            if (!name) break;
            if (pass && !(attr & 1)) {                  /* an old (VC6) table: addresses, not RVAs */
                if ((ULONGLONG)name < (ULONGLONG)p.base) continue;
                name = (DWORD)(name - p.base);
            }
            if (!(dll = pe_str(&p, name))) continue;
            for (k = 0; k < n; k++) {
                int c;
                for (c = 0; dll[c] && names[k][c] && ((dll[c] | 32) == (names[k][c] | 32)); c++) ;
                if (!dll[c] && !names[k][c]) { vx_wcscpyn(names[k], names[n - 1], 64); n--; k--; }
            }
        }
    }
    return n;
}

/* A program's own DLLs that it loads by name rather than through its import
 * table (firefox.exe loads xul.dll, chrome.exe its version folder's
 * chrome.dll): the program is them, so what they need at start counts too.
 * Evidence that it loads one: its name is written in the program's file
 * (not in its import tables) and the DLL is in the program's folder or a
 * folder right below it (a version folder). Only the program's main code
 * counts: the largest such DLL, and only if it is larger than the program
 * file itself (a small starter and its big DLL). Optional DLLs a program
 * names too and loads only if they work (Chromium's dxcompiler.dll,
 * vulkan-1.dll, d3dcompiler_47.dll) never count: a native program must
 * not be changed for them. */
static BOOL named_dlls_native(const WCHAR *exe, natctx *nc, WCHAR *why, SIZE_T cch)
{
    static WCHAR names[NAMED_MAX][64], subs[16][MAX_PATH];
    WCHAR src[MAX_PATH + 8], pat[MAX_PATH], full[MAX_PATH], w[400];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    DWORD size;
    BYTE *d;
    int n, i, ns = 0, s2;
    BOOL ok = TRUE;
    backup_name(exe, src);
    if (!file_exists(src)) vx_wcscpyn(src, exe, MAX_PATH + 8);
    {   /* only a DLL larger than the program can count: is there one at all?
         * (then the program file is read; most folders have none) */
        WIN32_FILE_ATTRIBUTE_DATA fa;
        ULONGLONG esz, big = 0;
        int k2;
        if (!GetFileAttributesExW(src, GetFileExInfoStandard, &fa)) return TRUE;
        esz = ((ULONGLONG)fa.nFileSizeHigh << 32) | fa.nFileSizeLow;
        for (k2 = 0; k2 < 2 && big <= esz; k2++) {
            /* k2 0: *.dll in the folder; 1: in the folders right below it */
            vx_wcscpyn(pat, nc->appdir, MAX_PATH);
            vx_wcscatn(pat, k2 ? L"\\*" : L"\\*.dll", MAX_PATH);
            if ((h = FindFirstFileW(pat, &fd)) == INVALID_HANDLE_VALUE) continue;
            do {
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;
                if (!k2) {
                    ULONGLONG z = ((ULONGLONG)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
                    if (z > big) big = z;
                } else if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && fd.cFileName[0] != '.') {
                    WIN32_FIND_DATAW f2;
                    HANDLE h2;
                    WCHAR p2[MAX_PATH];
                    vx_wcscpyn(p2, nc->appdir, MAX_PATH);
                    vx_wcscatn(p2, L"\\", MAX_PATH);
                    vx_wcscatn(p2, fd.cFileName, MAX_PATH);
                    vx_wcscatn(p2, L"\\*.dll", MAX_PATH);
                    if ((h2 = FindFirstFileW(p2, &f2)) == INVALID_HANDLE_VALUE) continue;
                    do {
                        ULONGLONG z = ((ULONGLONG)f2.nFileSizeHigh << 32) | f2.nFileSizeLow;
                        if (z > big) big = z;
                    } while (big <= esz && FindNextFileW(h2, &f2));
                    FindClose(h2);
                }
            } while (big <= esz && FindNextFileW(h, &fd));
            FindClose(h);
        }
        if (big <= esz) return TRUE;
    }
    if (!(d = read_file(src, &size))) return TRUE;
    n = named_in(d, size, names);
    n = drop_imported(d, size, names, n);
    release_file(d);
    if (!n) return TRUE;
    /* the folders right below the program's (the first 16) */
    vx_wcscpyn(pat, nc->appdir, MAX_PATH);
    vx_wcscatn(pat, L"\\*", MAX_PATH);
    if ((h = FindFirstFileW(pat, &fd)) != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == '.' ||
                (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) continue;
            vx_wcscpyn(subs[ns], nc->appdir, MAX_PATH);
            vx_wcscatn(subs[ns], L"\\", MAX_PATH);
            vx_wcscatn(subs[ns], fd.cFileName, MAX_PATH);
            ns++;
        } while (ns < 16 && FindNextFileW(h, &fd));
        FindClose(h);
    }
    {
        WIN32_FILE_ATTRIBUTE_DATA fa;
        ULONGLONG best = 0, exesize;
        WCHAR main[MAX_PATH] = L"";
        int bi = -1;
        if (!GetFileAttributesExW(src, GetFileExInfoStandard, &fa)) return TRUE;
        exesize = ((ULONGLONG)fa.nFileSizeHigh << 32) | fa.nFileSizeLow;
        for (i = 0; i < n; i++)
            for (s2 = -1; s2 < ns; s2++) {
                ULONGLONG sz;
                vx_wcscpyn(full, s2 < 0 ? nc->appdir : subs[s2], MAX_PATH);
                vx_wcscatn(full, L"\\", MAX_PATH);
                vx_wcscatn(full, names[i], MAX_PATH);
                if (!GetFileAttributesExW(full, GetFileExInfoStandard, &fa) || (fa.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
                    continue;
                sz = ((ULONGLONG)fa.nFileSizeHigh << 32) | fa.nFileSizeLow;
                if (sz > best) { best = sz; bi = i; vx_wcscpyn(main, full, MAX_PATH); }
            }
        if (bi < 0 || best <= exesize) return TRUE;
        if (!native_image(main, FALSE, nc, w, 400)) {
            say_why(why, cch, L"%s loads %s, which cannot load on this Windows (%.200s)", file_part(exe), names[bi], w);
            ok = FALSE;
        }
    }
    return ok;
}

static BOOL runs_natively(const WCHAR *exe, WCHAR *why, SIZE_T cch);

BOOL vxp_runs_natively(const WCHAR *exe, WCHAR *why, SIZE_T cch)
{
    BOOL r;
    pl_lock();
    cache_trim();
    r = runs_natively(exe, why, cch);
    pl_unlock();
    return r;
}

static BOOL runs_natively(const WCHAR *exe, WCHAR *why, SIZE_T cch)
{
    natctx nc;
    SIZE_T n;
    BOOL r;
    if (why && cch) why[0] = 0;
    vx_memset(&nc, 0, sizeof(nc));
    if (!(nc.seen = xalloc(NATIVE_FILES * sizeof(*nc.seen)))) return TRUE;
    vx_wcscpyn(nc.appdir, exe, MAX_PATH);
    n = vx_wcslen(nc.appdir);
    while (n && nc.appdir[n - 1] != '\\') n--;
    nc.appdir[n ? n - 1 : 0] = 0;
    r = native_image(exe, TRUE, &nc, why, cch);
    if (r) r = named_dlls_native(exe, &nc, why, cch);
    xfree(nc.seen);
    return r;
}

/* "requires Windows 10 or later", "Windows 10 or newer is required", "requires
 * at least Windows 11"...: the words around each "Windows 10" and "Windows 11"
 * in the program itself (not in what an installer carries behind it), ASCII or
 * UTF-16. "Windows 10" alone says nothing: manifests and version lists have it. */
static BOOL around_has(const char *t, const char *const *words)
{
    const char *p;
    for (; *words; words++)
        for (p = t; *p; p++) if (starts_i(p, *words)) return TRUE;
    return FALSE;
}

BOOL vxp_asks_for_ten(const WCHAR *exe, WCHAR *text, SIZE_T cch)
{
    static const char win[] = "Windows 1";
    static const char *const need[] = { "requir", "needs ", "minimum", NULL };
    static const char *const later[] = { "or later", "or newer", "or higher", "or above", "or greater", "at least", NULL };
    DWORD size, end = 0, i;
    BYTE *d = read_file(exe, &size);
    pe p;
    BOOL yes = FALSE;
    if (text && cch) text[0] = 0;
    if (!d) return FALSE;
    if (pe_open(&p, d, size)) {
        IMAGE_SECTION_HEADER *s = p.sec;
        for (i = 0; i < p.nsec; i++)
            if (s[i].PointerToRawData < size && s[i].SizeOfRawData <= size - s[i].PointerToRawData &&
                s[i].PointerToRawData + s[i].SizeOfRawData > end) end = s[i].PointerToRawData + s[i].SizeOfRawData;
    }
    if (end > 32u << 20) end = 32u << 20;
    for (i = 0; i + 40 < end && !yes; i++) {
        char t[128];
        DWORD step, k, a, n = 0;
        if (d[i] != 'W' || (d[i + 1] != 'i' && (d[i + 1] || d[i + 2] != 'i'))) continue;
        step = d[i + 1] ? 1 : 2;
        for (k = 0; k < sizeof(win) - 1 && d[i + k * step] == (BYTE)win[k] && (step == 1 || !d[i + k * step + 1]); k++) ;
        if (k < sizeof(win) - 1 || (d[i + k * step] != '0' && d[i + k * step] != '1')) continue;
        /* the sentence: from up to 60 characters before it, to 60 after */
#define CH(at) ((at) + step <= end && d[at] >= 0x20 && d[at] < 0x7f && (step == 1 || !d[(at) + 1]))
        for (a = i, k = 0; k < 60 && a >= step && CH(a - step); k++) a -= step;
        for (; n < 120 && CH(a); a += step) t[n++] = (char)d[a];
#undef CH
        t[n] = 0;
        if (around_has(t, need) && around_has(t, later)) {
            yes = TRUE;
            if (text) for (k = 0; k + 1 < cch && (text[k] = (WCHAR)(BYTE)t[k]); k++) text[k + 1] = 0;
        }
    }
    release_file(d);
    return yes;
}

/* The mode for one program or folder: the default. (A per-program choice
 * belongs here; Firefox was suspected of needing file mode, but the crash
 * came from VistaExt's process-attribute handling, see kernelvx misc.c.) */
DWORD vxp_mode_for(const WCHAR *path)
{
    return vxp_default_mode();
}

/* is <name> the file <prefix> (folder: in or below it)? NULL: everything is */
static BOOL under(const WCHAR *name, const WCHAR *prefix, BOOL folder)
{
    SIZE_T n;
    if (!prefix) return TRUE;
    if (!folder) return !vx_wcsicmp(name, prefix);
    n = vx_wcslen(prefix);
    return !vx_wcsnicmp(name, prefix, n) && (name[n] == '\\' || (n && prefix[n - 1] == '\\'));
}

/* undo: every registration under a folder, of one file, or (prefix NULL) all.
 * Returns how many are gone; *left (may be NULL): how many are still there,
 * because the caller may not change them (no administrator rights). */
static int mem_unregister_under(const WCHAR *prefix, BOOL folder, vxp_log_fn fn, void *ctx, int *left)
{
    logger lg = { fn, ctx };
    HKEY k;
    WCHAR name[MAX_PATH + 8];
    DWORD n, i = 0;
    int count = 0;
    if (left) *left = 0;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_MEMORY, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) return 0;
    for (;;) {
        n = MAX_PATH + 8;
        if (RegEnumValueW(k, i, name, &n, NULL, NULL, NULL, NULL)) break;
        if (!under(name, prefix, folder)) { i++; continue; }
        mem_register(name, FALSE);
        if (!RegQueryValueExW(k, name, NULL, NULL, NULL, NULL)) {
            vxlog(&lg, L"%s: could not be undone, administrator rights are needed", name);
            if (left) (*left)++;
            i++;                                    /* still there: go on with the next one */
            continue;
        }
        vxlog(&lg, L"%s: no longer redirected in memory", name);
        count++;                                    /* the list shrank: same index again */
    }
    RegCloseKey(k);
    return count;
}

/* A running program's file cannot be written. (Read-only files would also
 * refuse; they are made writable when restored, so they are not "in use".) */
static BOOL in_use(const WCHAR *path)
{
    DWORD a = GetFileAttributesW(path), err;
    HANDLE h;
    if (a == INVALID_FILE_ATTRIBUTES || (a & FILE_ATTRIBUTE_READONLY)) return FALSE;
    h = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (h != INVALID_HANDLE_VALUE) { CloseHandle(h); return FALSE; }
    err = GetLastError();
    return err == ERROR_SHARING_VIOLATION || err == ERROR_ACCESS_DENIED || err == ERROR_LOCK_VIOLATION;
}

/* the listed files that were changed on the disk. All or nothing: if any of
 * them is running, none is put back, so that VistaExt stays complete and
 * every patched program keeps working until the user has closed them all.
 * Returns how many are back; *failed: how many are not. */
static int restore_listed(vxp_log_fn fn, void *ctx, int *failed)
{
    logger lg = { fn, ctx };
    HKEY k;
    WCHAR name[MAX_PATH + 8], b[MAX_PATH + 8];
    DWORD n, idx;
    int r, count = 0, busy = 0;
    LONG err;
    *failed = 0;
    err = RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_PATCHED, 0, KEY_READ | KEY_SET_VALUE | VX_REG_VIEW, &k);
    if (err == ERROR_FILE_NOT_FOUND) return 0;              /* nothing was ever changed on the disk */
    if (err) {
        vxlog(&lg, L"The list of changed programs could not be opened (error %d). Run as administrator.", (int)err);
        *failed = 1;
        return 0;
    }
    for (idx = 0; ; idx++) {
        n = MAX_PATH + 8;
        if (RegEnumValueW(k, idx, name, &n, NULL, NULL, NULL, NULL)) break;
        backup_name(name, b);
        if (file_exists(b) && in_use(name)) {
            vxlog(&lg, L"%s: in use, close it first", name);
            busy++;
        }
    }
    if (busy) {
        RegCloseKey(k);
        *failed = busy;
        return 0;
    }
    for (idx = 0;;) {
        n = MAX_PATH + 8;
        if (RegEnumValueW(k, idx, name, &n, NULL, NULL, NULL, NULL)) break;
        if ((r = vxp_restore_file(name, fn, ctx)) < 0) {
            /* still patched (in use?): keep it listed for the next try */
            (*failed)++;
            idx++;
            continue;
        }
        if (r > 0) count++;
        /* restored, or nothing left to restore (restoring may have taken it
         * off the list already) */
        err = RegDeleteValueW(k, name);
        if (err && err != ERROR_FILE_NOT_FOUND) { (*failed)++; idx++; }
    }
    RegCloseKey(k);
    return count;
}

int vxp_restore_all(vxp_log_fn fn, void *ctx, int *failed)
{
    int bad, left = 0, count = restore_listed(fn, ctx, &bad);
    /* programs redirected in memory: their Image File Execution Options name
     * vxload.dll, which the uninstaller deletes next */
    if (!bad) count += mem_unregister_under(NULL, FALSE, fn, ctx, &left);
    if (failed) *failed = bad + left;
    return count;
}

static void backup_name(const WCHAR *path, WCHAR *out)
{
    vx_wcscpyn(out, path, MAX_PATH + 8);
    vx_wcscatn(out, L".vxorig", MAX_PATH + 8);
}

BOOL vxp_has_backup(const WCHAR *path)
{
    WCHAR b[MAX_PATH + 8];
    backup_name(path, b);
    return file_exists(b);
}

/* every import table: normal and delay-loaded */
static void walk_imports(job *j)
{
    pe *p = j->p;
    /* normal imports */
    if (p->ndir > 1 && p->dir[1].VirtualAddress) {
        DWORD o = rva2off(p, p->dir[1].VirtualAddress);
        while (o && o + sizeof(IMAGE_IMPORT_DESCRIPTOR) <= p->size) {
            IMAGE_IMPORT_DESCRIPTOR *id = (void *)(p->d + o);
            if (!id->Name) break;
            /* a bound descriptor without a name table cannot be re-resolved */
            if (id->OriginalFirstThunk || !id->TimeDateStamp)
                do_descriptor(j, id->Name, id->OriginalFirstThunk ? id->OriginalFirstThunk : id->FirstThunk, FALSE);
            o += sizeof(*id);
        }
    }
    /* delay-loaded imports */
    if (p->ndir > 13 && p->dir[13].VirtualAddress) {
        DWORD o = rva2off(p, p->dir[13].VirtualAddress);
        while (o && o + 32 <= p->size) {
            DWORD *dd = (DWORD *)(p->d + o);   /* grAttrs, rvaDLLName, rvaHmod, rvaIAT, rvaINT, ... */
            DWORD name = dd[1], intab = dd[4];
            if (!name) break;
            if (!(dd[0] & 1)) { name -= (DWORD)p->base; intab -= (DWORD)p->base; }   /* old VA format */
            do_descriptor(j, name, intab, TRUE);
            o += 32;
        }
    }
}

static int process_file(const WCHAR *path, DWORD flags, vxp_log_fn fn, void *ctx, vxp_stats *st);

int vxp_process_file(const WCHAR *path, DWORD flags, vxp_log_fn fn, void *ctx, vxp_stats *st)
{
    int r;
    pl_lock();
    cache_trim();
    r = process_file(path, flags, fn, ctx, st);
    pl_unlock();
    return r;
}

static int process_file(const WCHAR *path, DWORD flags, vxp_log_fn fn, void *ctx, vxp_stats *st)
{
    logger lg = { fn, ctx };
    WCHAR sysdir[MAX_PATH], appdir[MAX_PATH];
    DWORD size, i;
    BYTE *d;
    pe p;
    job j;
    int ret = 0;
    BOOL mem_done = FALSE, header_only = FALSE, is_dll, newer;
    WORD hdr_old[2] = { 0, 0 };

    if (st) st->files++;
    if (!(d = read_file(path, &size))) {
        vxlog(&lg, L"%s: cannot read the file", path);
        if (st) st->failed++;
        return -1;
    }
    if (!pe_open(&p, d, size)) { release_file(d); if (st) st->files--; return 0; }    /* not a program */
    is_dll = (*(WORD *)(d + p.nt + 4 + 18) & IMAGE_FILE_DLL) != 0;
    newer = !is_dll && too_new(&p);       /* (Windows does not look at a DLL's: measured on Vista and 8) */

    vx_memset(&j, 0, sizeof(j));
    sys_dir(p.is64, sysdir);
    vx_wcscpyn(appdir, path, MAX_PATH);
    for (i = (DWORD)vx_wcslen(appdir); i && appdir[i - 1] != '\\'; i--) ;
    appdir[i ? i - 1 : 0] = 0;
    j.p = &p; j.log = &lg; j.sysdir = sysdir; j.appdir = appdir; j.flags = flags; j.path = path;
    j.survey = TRUE;
    if (!(flags & VXP_QUIET)) header(&j);

    walk_imports(&j);          /* which DLLs need a companion */
    j.survey = FALSE;
    walk_imports(&j);          /* switch them */

    if (flags & VXP_MEMORY) {
        /* in-memory mode: the switch is done by vxload while the program
         * loads; the file keeps its imports. A program (.exe) is registered
         * if it or its folder needs VistaExt. */
        WCHAR runner[RUNNER_MAX];
        BOOL run = newer && !vxp_windows_name(file_part(path)) && runner_for(path, runner, RUNNER_MAX);
        BOOL want = j.changed || run || (flags & (VXP_FORCE | VXP_REGALL));
        if (j.changed) {
            header(&j);
            vxlog(&lg, L"  (in memory while it runs: the file itself keeps these imports)");
            release_file(d);                       /* the unchanged file, for the header check below */
            if (!(d = read_file(path, &size)) || !pe_open(&p, d, size)) {
                release_file(d);
                if (st) st->failed++;
                return -1;
            }
        }
        j.changed = FALSE;
        if (want && !is_dll && vxp_windows_name(file_part(path))) {
            /* registrations go by file name: one for this name would also
             * reach Windows' own program of that name */
            header(&j);
            vxlog(&lg, L"  not registered: Windows has a program called %s too, and VistaExt never changes how Windows' own programs start",
                  file_part(path));
        } else if (want && !is_dll && mem_outranks(path, mem_kind(flags))) {
            header(&j);
            vxlog(&lg, L"  registered: VistaExt redirects its imports in memory when it starts");
            if (!(flags & VXP_DRYRUN))
                mem_register_as(path, TRUE, mem_kind(flags));
            mem_done = TRUE;
        } else if (run && vxp_renew_start(path, (flags & VXP_DRYRUN) != 0)) mem_done = TRUE;
        if (run) {
            header(&j);
            vxlog(&lg, L"  header says it needs a newer Windows; vxrun starts it (its file is not changed)");
            newer = FALSE;
        }
    }

    /* Where vxrun cannot stand in (file mode, or a program called like one of
     * Windows'), the header itself is lowered to this Windows' version. */
    {
        WORD *ss = (WORD *)(d + p.opt + 48);
        const DWORD maj = VX_OS / 100, min = VX_OS % 100;     /* this build's Windows: 6.0, 6.1 or 6.2 */
        hdr_old[0] = ss[0]; hdr_old[1] = ss[1];
        if (newer) {
            header(&j);
            vxlog(&lg, L"  header says it needs Windows %u.%u; set to %u.%u so this Windows starts it",
                  ss[0], ss[1], maj, min);
            ss[0] = (WORD)maj;
            ss[1] = (WORD)min;
            j.changed = TRUE;
        }
    }

    if (st) st->unsupported += j.unsupported;
    if (mem_done && !j.changed) {
        if (st) st->patched++;
        ret = 1;
    }
    if (j.changed) {
        /* bound imports point at the old DLLs' addresses: drop them so the
         * loader resolves everything fresh */
        if (!(flags & VXP_MEMORY) && p.ndir > 11 && p.dir[11].VirtualAddress) {
            DWORD o = rva2off(&p, p.dir[1].VirtualAddress);
            p.dir[11].VirtualAddress = p.dir[11].Size = 0;
            while (o && o + sizeof(IMAGE_IMPORT_DESCRIPTOR) <= size) {
                IMAGE_IMPORT_DESCRIPTOR *id = (void *)(d + o);
                if (!id->Name) break;
                if (id->OriginalFirstThunk) id->TimeDateStamp = 0;
                o += sizeof(*id);
            }
        }
        /* in memory mode only the header changed: its checksum follows from
         * the old one; otherwise it is summed over the file */
        header_only = (flags & VXP_MEMORY) != 0;
        if (*(DWORD *)(d + p.checksum_off)) {
            DWORD cs = *(DWORD *)(d + p.checksum_off);
            WORD *ss = (WORD *)(d + p.opt + 48);
            if (!header_only || !checksum_update(&cs, size, hdr_old[0], hdr_old[1], ss[0], ss[1]))
                cs = pe_checksum(d, size, p.checksum_off);
            *(DWORD *)(d + p.checksum_off) = cs;
        }
        if (st) st->patched++;
        ret = 1;
        if (!(flags & VXP_DRYRUN)) {
            WCHAR b[MAX_PATH + 8];
            backup_name(path, b);
            BOOL have = !(flags & VXP_NOBACKUP) && file_exists(b);
            if (have && !same_but_patched(d, size, b)) {
                /* the program was updated since an earlier patch: the old
                 * backup would put the old version back on undo */
                vxlog(&lg, L"  the program changed since it was last patched; its backup is renewed");
                have = FALSE;
            }
            if (several_names(path) || several_names(b)) {
                vxlog(&lg, L"  the file or its backup is a link to another file (hard link); left alone for safety");
                ret = -1;
            } else if (!(flags & VXP_NOBACKUP) && !have &&
                       (unprotect(b), DeleteFileW(b), !CopyFileW(path, b, TRUE))) {   /* a new file, never through a link */
                vxlog(&lg, L"  could not save a backup copy (error %d); nothing changed", (int)GetLastError());
                ret = -1;
            } else if (header_only ? !write_header(path, &d, p.opt + 48, p.checksum_off)
                                   : (!(d = own_copy(d, size)) || !write_file(path, d, size))) {
                vxlog(&lg, L"  could not write the file (error %d). Is the program running, or do you need administrator rights?",
                     (int)GetLastError());
                ret = -1;
            } else {
                vxlog(&lg, L"  patched (original kept as .vxorig)");
                if (!(flags & VXP_NOBACKUP)) record_patched_as(path, TRUE, (flags & VXP_USER) ? L"user" : L"");
            }
            if (ret < 0 && st) { st->failed++; st->patched--; }
        }
    } else if (!(flags & VXP_QUIET) && !j.unsupported) {
        vxlog(&lg, L"  nothing to change");
    }
    release_file(d);
    return ret;
}

typedef int (*walk_fn)(const WCHAR *path, void *arg);

static int walk(const WCHAR *dir, walk_fn fn, void *arg, int depth)
{
    WCHAR pat[MAX_PATH], full[MAX_PATH];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    int count = 0;
    if (depth > 12) return 0;
    vx_wcscpyn(pat, dir, MAX_PATH);
    vx_wcscatn(pat, L"\\*", MAX_PATH);
    h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do {
        if (!vx_wcsicmp(fd.cFileName, L".") || !vx_wcsicmp(fd.cFileName, L"..")) continue;
        vx_wcscpyn(full, dir, MAX_PATH);
        vx_wcscatn(full, L"\\", MAX_PATH);
        vx_wcscatn(full, fd.cFileName, MAX_PATH);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) count += walk(full, fn, arg, depth + 1);
        } else count += fn(full, arg);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return count;
}

typedef struct { DWORD flags; vxp_log_fn fn; void *ctx; vxp_stats *st; } dirjob;

static int patch_one(const WCHAR *path, void *arg)
{
    dirjob *dj = arg;
    DWORD f = dj->flags;
    if (!ends_with(path, L".exe") && !ends_with(path, L".dll")) return 0;
    if (ends_with(path, L".dll")) f &= ~VXP_FORCE;          /* settings only matter for programs */
    return vxp_process_file(path, f | VXP_QUIET, dj->fn, dj->ctx, dj->st) == 1;
}

BOOL vxp_full_path(const WCHAR *path, WCHAR *out)
{
    WCHAR full[MAX_PATH];
    DWORD n = GetFullPathNameW(path, MAX_PATH, full, NULL);
    if (!n || n >= MAX_PATH) return FALSE;
    n = GetLongPathNameW(full, out, MAX_PATH);
    if (!n || n >= MAX_PATH) vx_wcscpyn(out, full, MAX_PATH);          /* (not there any more) */
    return TRUE;
}

/* Windows' own folder and whole drives: never changed, whatever is asked for
 * (Windows' TEMP folder is where setups unpack programs: not Windows' own) */
BOOL vxp_off_limits(const WCHAR *path)
{
    WCHAR win[MAX_PATH], full[MAX_PATH];
    SIZE_T n;
    if (!vxp_full_path(path, full)) return TRUE;
    n = vx_wcslen(full);
    while (n && full[n - 1] == '\\') full[--n] = 0;
    if (n <= 2) return TRUE;                                /* "C:" */
    if (!(n = GetWindowsDirectoryW(win, MAX_PATH))) return FALSE;
    if (vx_wcsnicmp(full, win, n) || (full[n] && full[n] != '\\')) return FALSE;
    return vx_wcsnicmp(full + n, L"\\Temp\\", 6) != 0;
}

int vxp_process_dir(const WCHAR *dir, DWORD flags, vxp_log_fn fn, void *ctx, vxp_stats *st)
{
    dirjob dj = { flags, fn, ctx, st };
    if ((flags & VXP_MEMORY) && !(flags & VXP_REGALL)) {
        /* in memory, a program is registered when anything in its folder
         * needs VistaExt (a DLL next to it, typically) */
        vxp_stats probe = { 0 };
        dirjob pj = { (flags & ~(VXP_MEMORY | VXP_FORCE)) | VXP_DRYRUN | VXP_QUIET, NULL, NULL, &probe };
        walk(dir, patch_one, &pj, 0);
        if (probe.patched || (flags & VXP_FORCE)) dj.flags |= VXP_REGALL;
    }
    return walk(dir, patch_one, &dj, 0);
}

/* The backup takes the file's place. ReplaceFile keeps the file's permissions
 * (the backup has only what its folder gives); where it cannot be used, the
 * backup is moved over the file. A running program's file is left alone. */
static BOOL put_back(const WCHAR *path, const WCHAR *b)
{
    HANDLE h = CreateFileW(path, GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    DWORD attr;
    if (h == INVALID_HANDLE_VALUE) return FALSE;
    CloseHandle(h);
    attr = unprotect(b);
    if (ReplaceFileW(path, b, NULL, REPLACEFILE_IGNORE_MERGE_ERRORS, NULL, NULL) ||
        MoveFileExW(b, path, MOVEFILE_REPLACE_EXISTING)) {
        if (attr) SetFileAttributesW(path, attr);       /* (read-only, as the original was) */
        return TRUE;
    }
    if (attr) {
        DWORD err = GetLastError();
        SetFileAttributesW(b, attr);
        SetLastError(err);
    }
    return FALSE;
}

int vxp_restore_file(const WCHAR *path, vxp_log_fn fn, void *ctx)
{
    logger lg = { fn, ctx };
    WCHAR b[MAX_PATH + 8];
    DWORD size, attr;
    BYTE *d;
    int undone, left;
    backup_name(path, b);
    undone = mem_unregister_under(path, FALSE, fn, ctx, &left);
    if (left) return -1;
    if (!file_exists(b)) return undone ? 1 : 0;
    if (!file_exists(path)) {
        /* the program was removed: do not bring a file of it back */
        DeleteFileW(b);
        record_patched(path, FALSE);
        return 0;
    }
    if ((d = read_file(path, &size))) {
        BOOL ours = same_but_patched(d, size, b);
        release_file(d);
        if (!ours) {
            /* updated or reinstalled since it was patched: the backup is an
             * older version, so putting it back would downgrade the program */
            vxlog(&lg, L"%s: changed since VistaExt patched it (updated?), left as it is; old backup removed", path);
            unprotect(b);
            DeleteFileW(b);
            record_patched(path, FALSE);
            return 0;
        }
    }
    attr = unprotect(path);
    if (!put_back(path, b)) {
        DWORD err = GetLastError();
        if (attr) SetFileAttributesW(path, attr);
        vxlog(&lg, L"%s: could not restore (error %d). Is the program running?", path, (int)err);
        return -1;
    }
    vxlog(&lg, L"%s: original restored", path);
    record_patched(path, FALSE);
    return 1;
}

typedef struct { vxp_log_fn fn; void *ctx; int failed; } restjob;

static int restore_one(const WCHAR *path, void *arg)
{
    restjob *r = arg;
    WCHAR orig[MAX_PATH];
    SIZE_T n;
    if (!ends_with(path, L".vxorig")) return 0;
    vx_wcscpyn(orig, path, MAX_PATH);
    n = vx_wcslen(orig);
    if (n < 8) return 0;
    orig[n - 7] = 0;
    switch (vxp_restore_file(orig, r->fn, r->ctx)) {
    case 1: return 1;
    case -1: r->failed++; break;
    }
    return 0;
}

int vxp_restore_dir(const WCHAR *dir, vxp_log_fn fn, void *ctx, int *failed)
{
    restjob r = { fn, ctx, 0 };
    int left, n = walk(dir, restore_one, &r, 0);
    n += mem_unregister_under(dir, TRUE, fn, ctx, &left);
    if (failed) *failed = r.failed + left;
    return n;
}

/* ---- recommended settings --------------------------------------------- */
static BOOL exists_in(const WCHAR *dir, const WCHAR *name)
{
    WCHAR p[MAX_PATH];
    vx_wcscpyn(p, dir, MAX_PATH);
    vx_wcscatn(p, L"\\", MAX_PATH);
    vx_wcscatn(p, name, MAX_PATH);
    return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES;
}

/* Chromium/Electron: V8's and ICU's data files, which every Chromium build
 * ships whatever the browser renames (Edge: msedge_elf.dll), or
 * chrome_elf.dll, Chromium's resource packs or an Electron app.asar - in the
 * folder or one level below (versioned folders) */
static BOOL chromium_in(const WCHAR *dir, int depth)
{
    WCHAR pat[MAX_PATH], sub[MAX_PATH];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    BOOL found = FALSE;
    if ((exists_in(dir, L"icudtl.dat") &&
         (exists_in(dir, L"v8_context_snapshot.bin") || exists_in(dir, L"snapshot_blob.bin"))) ||
        exists_in(dir, L"chrome_elf.dll") || exists_in(dir, L"resources\\app.asar") ||
        (exists_in(dir, L"chrome_100_percent.pak") && exists_in(dir, L"libEGL.dll")))
        return TRUE;
    if (depth >= 1) return FALSE;
    vx_wcscpyn(pat, dir, MAX_PATH);
    vx_wcscatn(pat, L"\\*", MAX_PATH);
    if ((h = FindFirstFileW(pat, &fd)) == INVALID_HANDLE_VALUE) return FALSE;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == '.') continue;
        vx_wcscpyn(sub, dir, MAX_PATH);
        vx_wcscatn(sub, L"\\", MAX_PATH);
        vx_wcscatn(sub, fd.cFileName, MAX_PATH);
        found = chromium_in(sub, depth + 1);
    } while (!found && FindNextFileW(h, &fd));
    FindClose(h);
    return found;
}

static BOOL needs_win10(const WCHAR *file)
{
    DWORD size;
    BYTE *d = read_file(file, &size);
    pe p;
    BOOL r = FALSE;
    if (!d) return FALSE;
    if (pe_open(&p, d, size)) r = *(WORD *)(d + p.opt + 48) >= 10;
    release_file(d);
    return r;
}

BOOL vxp_recommend(const WCHAR *path, WCHAR *layer, SIZE_T cch)
{
    WCHAR dir[MAX_PATH], pat[MAX_PATH];
    DWORD a = GetFileAttributesW(path);
    SIZE_T n;
    BOOL win10 = FALSE;
    layer[0] = 0;
    if (a == INVALID_FILE_ATTRIBUTES) return FALSE;
    vx_wcscpyn(dir, path, MAX_PATH);
    if (!(a & FILE_ATTRIBUTE_DIRECTORY)) {
        n = vx_wcslen(dir);
        while (n && dir[n - 1] != '\\') n--;
        if (n) dir[n - 1] = 0;
        win10 = needs_win10(path);
    } else {
        WIN32_FIND_DATAW fd;
        HANDLE h;
        vx_wcscpyn(pat, dir, MAX_PATH);
        vx_wcscatn(pat, L"\\*.exe", MAX_PATH);
        if ((h = FindFirstFileW(pat, &fd)) != INVALID_HANDLE_VALUE) {
            do {
                WCHAR f[MAX_PATH];
                vx_wcscpyn(f, dir, MAX_PATH);
                vx_wcscatn(f, L"\\", MAX_PATH);
                vx_wcscatn(f, fd.cFileName, MAX_PATH);
                win10 = needs_win10(f);
            } while (!win10 && FindNextFileW(h, &fd));
            FindClose(h);
        }
    }
    /* the Windows version itself comes from the global setting (tray icon),
     * which is Windows 10 unless the user chose another; only a program
     * whose header asks for Windows 10 and finds no global setting gets it */
    if (chromium_in(dir, 0)) {
        WCHAR g[64];
        vx_make_layer(layer, cch, vx_global_version(g, 64) ? NULL : vx_find_osver(L"WIN10"), FALSE, VXP_CHROMIUM_ARGS);
        return TRUE;
    }
    if (win10) {
        WCHAR g[64];
        if (!vx_global_version(g, 64)) vx_make_layer(layer, cch, vx_find_osver(L"WIN10"), FALSE, NULL);
    }
    return FALSE;
}

/* the patch flags a setting needs: VistaExt must be loaded to tell a version
 * (its own, or the global one) or add arguments, and version.dll imports go
 * to versvx when a version is told */
DWORD vxp_flags_for_layer(const WCHAR *layer)
{
    vx_layer l, g;
    WCHAR gv[64];
    DWORD f = 0;
    vx_parse_layer(layer, &l);
    if (layer && layer[0]) f |= VXP_FORCE;
    if (l.ver) f |= VXP_LAYER;
    if (!l.ver && !l.real && vx_global_version(gv, 64)) {
        vx_parse_layer(gv, &g);
        if (g.ver) f |= VXP_FORCE | VXP_LAYER;
    }
    return f;
}

/* ---- Explorer entries and .msi double-click --------------------------------
 * One entry in a right-click menu, never more:
 *   a program     "Open with VistaExt" ("VistaExt settings..." only with Shift
 *                 held: Windows' "Extended" entries)
 *   a shortcut    the same one, and nothing is registered for it: Windows adds
 *                 a program's own entries to the menu of its shortcuts (Microsoft
 *                 Learn, IContextMenu::QueryContextMenu, CMF_VERBSONLY). Up to
 *                 1.3.1 there was one for shortcuts too, so it was there twice.
 *   a folder      "VistaExt settings..."
 *   an .msi file  nothing: its own "Install" (and a double-click) goes through
 *                 msifix; a package that needs no change is installed as it is.
 * The .msi command found before is kept (MsiOpenCommand) and put back when the
 * entries are removed. Used by vxcenter (/register, /unregister) and by the
 * on/off switch (vxauto). */
#define MSI_OPEN L"SOFTWARE\\Classes\\Msi.Package\\shell\\Open\\command"

static BOOL contains_i(const WCHAR *h, const WCHAR *n)
{
    SIZE_T ln = vx_wcslen(n);
    for (; *h; h++) if (!vx_wcsnicmp(h, n, ln)) return TRUE;
    return FALSE;
}

/* (Windows' own .msi command is "%SystemRoot%\System32\msiexec.exe" ..., which
 * only a REG_EXPAND_SZ value expands) */
static void set_sz(const WCHAR *sub, const WCHAR *name, const WCHAR *val)
{
    HKEY k;
    DWORD type = contains_i(val, L"%SystemRoot%") || contains_i(val, L"%windir%") ? REG_EXPAND_SZ : REG_SZ;
    if (!RegCreateKeyExW(HKEY_LOCAL_MACHINE, sub, 0, NULL, 0, KEY_SET_VALUE | VX_REG_VIEW, NULL, &k, NULL)) {
        RegSetValueExW(k, name, 0, type, (const BYTE *)val, (DWORD)((vx_wcslen(val) + 1) * sizeof(WCHAR)));
        RegCloseKey(k);
    }
}

static BOOL get_sz(const WCHAR *sub, const WCHAR *name, WCHAR *out, DWORD cch)
{
    HKEY k;
    DWORD cb = (cch - 1) * sizeof(WCHAR), type;
    LONG r;
    out[0] = 0;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, sub, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) return FALSE;
    r = RegQueryValueExW(k, name, NULL, &type, (BYTE *)out, &cb);
    RegCloseKey(k);
    if (r || (type != REG_SZ && type != REG_EXPAND_SZ)) { out[0] = 0; return FALSE; }
    out[cb / sizeof(WCHAR)] = 0;
    return TRUE;
}

/* One entry: the text, and <exe in dir> <args> as its command. With an icon
 * it is the main one, shown without Shift. */
static void add_entry(const WCHAR *key, const WCHAR *text, const WCHAR *dir, const WCHAR *exe, const WCHAR *args, BOOL icon,
                      BOOL only_with_shift)
{
    WCHAR sub[200], v[MAX_PATH * 2];
    set_sz(key, NULL, text);
    if (icon) { wsprintfW(v, L"\"%s%s\",0", dir, exe); set_sz(key, L"Icon", v); }
    if (only_with_shift) set_sz(key, L"Extended", L"");
    wsprintfW(sub, L"%s\\command", key);
    wsprintfW(v, L"\"%s%s\" %s", dir, exe, args);
    set_sz(sub, NULL, v);
}

void vxp_shell_entries(BOOL on, const WCHAR *dir)
{
#define CLASSES L"SOFTWARE\\Classes\\"
    static const WCHAR *const keys[] = {
        CLASSES L"exefile\\shell\\VistaExtRun",
        CLASSES L"exefile\\shell\\VistaExt",
        CLASSES L"Directory\\shell\\VistaExt",
        CLASSES L"lnkfile\\shell\\VistaExtRun",            /* up to 1.3.1 */
        CLASSES L"Msi.Package\\shell\\VistaExtInstall",    /* up to 1.3.1 */
    };
    WCHAR cmd[MAX_PATH * 2], sub[200], prev[MAX_PATH * 2];
    unsigned i;
    /* always from the start: nothing of an earlier version's entries stays */
    for (i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
        wsprintfW(sub, L"%s\\command", keys[i]);
        RegDeleteKeyW(HKEY_LOCAL_MACHINE, sub);
        RegDeleteKeyW(HKEY_LOCAL_MACHINE, keys[i]);
    }
    if (on) {
        /* vxtray: not as administrator, so there is no question to answer; the
         * service does the work (a program's own arguments: a shortcut's) */
        add_entry(keys[0], L"Open with VistaExt", dir, L"vxtray.exe", L"/run \"%1\" %*", TRUE, FALSE);
        add_entry(keys[1], L"VistaExt settings...", dir, L"vxcenter.exe", L"\"%1\"", FALSE, TRUE);
        add_entry(keys[2], L"VistaExt settings...", dir, L"vxcenter.exe", L"\"%1\"", FALSE, FALSE);
        if (get_sz(MSI_OPEN, NULL, prev, MAX_PATH * 2) && !contains_i(prev, L"msifix.exe"))
            set_sz(VX_REG_ROOT, L"MsiOpenCommand", prev);
        wsprintfW(cmd, L"\"%smsifix.exe\" /install \"%%1\"", dir);
        set_sz(MSI_OPEN, NULL, cmd);
    } else if (get_sz(VX_REG_ROOT, L"MsiOpenCommand", prev, MAX_PATH * 2) && prev[0] &&
               get_sz(MSI_OPEN, NULL, cmd, MAX_PATH * 2) && contains_i(cmd, L"msifix.exe"))
        set_sz(MSI_OPEN, NULL, prev);                   /* .msi double-click: its own command again */
}

/* ---- "Open with VistaExt" ---------------------------------------------------- */
/* a 64-bit program on 32-bit Windows: nothing can make it run */
BOOL vxp_wrong_bits(const WCHAR *path)
{
    HANDLE h;
    DWORD got, pe;
    BYTE b[4];
    WORD machine = 0;
    if (sizeof(void *) == 8) return FALSE;                  /* (VistaExt's tools are 32-bit only on 32-bit Windows) */
    h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return FALSE;
    if (SetFilePointer(h, 0x3C, NULL, FILE_BEGIN) == 0x3C && ReadFile(h, &pe, 4, &got, NULL) && got == 4 && pe < 0x10000000 &&
        SetFilePointer(h, (LONG)pe, NULL, FILE_BEGIN) == pe && ReadFile(h, b, 4, &got, NULL) && got == 4 &&
        b[0] == 'P' && b[1] == 'E' && !b[2] && !b[3])
        if (!ReadFile(h, &machine, 2, &got, NULL) || got != 2) machine = 0;
    CloseHandle(h);
    return machine == 0x8664 /* x64 */ || machine == 0xAA64 /* ARM64 */;
}

int vxp_open_with(const WCHAR *exe, BOOL setup)
{
    WCHAR layer[600];
    vxp_stats st = { 0 };
    DWORD flags, a = GetFileAttributesW(exe);
    vx_layer l;
    BOOL saved;
    int r;
    if (a == INVALID_FILE_ATTRIBUTES || (a & FILE_ATTRIBUTE_DIRECTORY) || !ends_with(exe, L".exe")) return VXP_OPEN_NOT_PROGRAM;
    if (vxp_wrong_bits(exe)) return VXP_OPEN_64BIT;
    if (!vxp_enabled()) return VXP_OPEN_OFF;
    if (vxp_off_limits(exe)) return VXP_OPEN_WINDOWS;
    /* its own setting, or its folder's; "undone" does not count any more: the
     * user has just asked for VistaExt */
    if ((saved = vx_lookup_layer(exe, layer, 600))) {
        vx_parse_layer(layer, &l);
        saved = !l.off;
    }
    if (!saved) vxp_recommend(exe, layer, 600);
    flags = vxp_flags_for_layer(layer) | vxp_mode_for(exe) | VXP_USER | VXP_QUIET;
    /* a setup that refuses this Windows: the helpers it starts are told the
     * version too */
    if (setup) flags |= VXP_SETUP;
    /* registered by its name in the in-memory mode, which Windows' programs
     * must not be: one of the same name has its file changed instead */
    if (vxp_windows_name(file_part(exe))) flags &= ~VXP_MEMORY;
    /* asked for by name: registered even if nothing seems missing (the
     * program may need its settings, or a DLL it loads later) */
    if (flags & VXP_MEMORY) flags |= VXP_REGALL;
    vxp_work_begin(INFINITE);
    r = vxp_process_file(exe, flags, NULL, NULL, &st);
    if (r >= 0 && !saved) {
        HANDLE imp = vxp_unimpersonate();           /* the service: the setting is everybody's */
        r = vx_set_layer(exe, layer) ? -1 : r;
        vxp_reimpersonate(imp);
        if (r >= 0) vx_forget_user_layers(exe);
    }
    vxp_work_end();
    return r < 0 ? VXP_OPEN_FAILED : VXP_OPEN_READY;
}

/* ---- programs that were removed ---------------------------------------------
 * When a program is uninstalled, what VistaExt kept for it goes too: its
 * registration (and Image File Execution Options), a backup next to where it
 * was, the entry in the patched list and its own setting. Nothing happens
 * while the file exists. */
int vxp_forget(const WCHAR *path, vxp_log_fn fn, void *ctx)
{
    logger lg = { fn, ctx };
    WCHAR b[MAX_PATH + 8];
    int n = 0;
    HANDLE imp;
    if (file_exists(path) || vxp_expected(path)) return 0;
    n += mem_unregister_under(path, FALSE, fn, ctx, NULL);
    backup_name(path, b);
    if (file_exists(b)) { unprotect(b); if (DeleteFileW(b)) n++; }
    imp = vxp_unimpersonate();
    record_patched(path, FALSE);
    {
        HKEY k;
        if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_LAYERS, 0, KEY_SET_VALUE | VX_REG_VIEW, &k)) {
            if (!RegDeleteValueW(k, path)) n++;
            RegCloseKey(k);
        }
    }
    vxp_reimpersonate(imp);
    if (n) vxlog(&lg, L"%s: removed from this PC; what VistaExt kept for it is removed too", path);
    return n;
}

static BOOL gone(const WCHAR *p)
{
    DWORD a = GetFileAttributesW(p), e = GetLastError();
    return a == INVALID_FILE_ATTRIBUTES && (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND);
}

/* every list: entries whose file or folder no longer exists (only local
 * paths: a program on a removable or network drive may just be away) */
int vxp_cleanup_missing(vxp_log_fn fn, void *ctx)
{
    static const WCHAR *keys[] = { VX_REG_MEMORY, VX_REG_PATCHED, VX_REG_LAYERS };
    logger lg = { fn, ctx };
    WCHAR name[MAX_PATH + 8], *list;
    DWORD n, idx, used;
    unsigned i;
    int count = 0;
    const DWORD cap = 64 * 1024;
    if (!(list = HeapAlloc(GetProcessHeap(), 0, cap * sizeof(WCHAR)))) return 0;
    for (i = 0; i < 3; i++) {
        HKEY k;
        WCHAR *p;
        used = 0;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, keys[i], 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) continue;
        for (idx = 0; ; idx++) {
            SIZE_T l;
            WCHAR root[4];
            n = MAX_PATH + 8;
            if (RegEnumValueW(k, idx, name, &n, NULL, NULL, NULL, NULL)) break;
            l = vx_wcslen(name);
            if (l < 4 || name[1] != ':' || name[2] != '\\') continue;
            root[0] = name[0]; root[1] = ':'; root[2] = '\\'; root[3] = 0;
            if (GetDriveTypeW(root) != DRIVE_FIXED) continue;
            if (name[l - 1] == '\\') {
                WCHAR d[MAX_PATH + 8];
                vx_wcscpyn(d, name, MAX_PATH + 8);
                d[l - 1] = 0;
                if (!gone(d)) continue;
            } else if (!gone(name)) continue;
            if (used + l + 2 >= cap) break;
            vx_memcpy(list + used, name, (l + 1) * sizeof(WCHAR));
            used += (DWORD)l + 1;
        }
        RegCloseKey(k);
        list[used] = 0;
        for (p = list; *p; p += vx_wcslen(p) + 1) {
            SIZE_T l = vx_wcslen(p);
            if (p[l - 1] == '\\') {
                if (!vx_set_layer(p, NULL)) { vxlog(&lg, L"%s: folder removed; its setting is removed too", p); count++; }
            } else
                count += vxp_forget(p, fn, ctx) ? 1 : 0;
        }
    }
    HeapFree(GetProcessHeap(), 0, list);
    return count;
}

/* the files the on/off switch puts back when VistaExt is turned off */
int vxp_patched_list(WCHAR *buf, DWORD cch)
{
    HKEY k;
    WCHAR name[MAX_PATH + 8];
    DWORD n, idx, used = 0;
    int count = 0;
    if (cch) buf[0] = 0;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_PATCHED, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) return 0;
    for (idx = 0; ; idx++) {
        DWORD l;
        n = MAX_PATH + 8;
        if (RegEnumValueW(k, idx, name, &n, NULL, NULL, NULL, NULL)) break;
        l = (DWORD)vx_wcslen(name);
        if (used + l + 2 >= cch) break;
        vx_memcpy(buf + used, name, (l + 1) * sizeof(WCHAR));
        used += l + 1;
        buf[used] = 0;
        count++;
    }
    RegCloseKey(k);
    return count;
}

/* the switch: a file it put back (or will put back at the next start) */
void vxp_unlist_patched(const WCHAR *path) { record_patched(path, FALSE); }
