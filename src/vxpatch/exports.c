/* exports.c - what the DLLs on this PC export (cached), and where the loader takes a
 * DLL from: known DLLs, Windows' own folder for the program's bitness. */
#include "patch_int.h"
#include "../common/windir.h"

static DWORD g_gen = 1;  /* one per look at a program: entries are checked against the file once per look */

/* Every DLL looked at is cached, so a folder of programs costs each DLL
 * once. The service lives for days: a file that changed since (a program
 * updated) is read again, and the cache is emptied when it grows large and
 * after each piece of work (vxp_cache_flush). */
static expset **g_cache;
static DWORD g_ncache, g_capcache;

/* One look at a program at a time in this process: the caches here (the
 * export sets, the name lists) are shared, and VistaExt's service asks from
 * several threads (each request on its own, and its worker). A critical
 * section: the entry points call each other. */
static CRITICAL_SECTION g_plcs;
static volatile LONG g_plinit;          /* 0 not yet, 1 being made, 2 ready */

void pl_lock(void)
{
    if (g_plinit != 2) {
        if (InterlockedCompareExchange(&g_plinit, 1, 0) == 0) {
            InitializeCriticalSection(&g_plcs);
            InterlockedExchange(&g_plinit, 2);
        } else while (g_plinit != 2) SwitchToThread();
    }
    EnterCriticalSection(&g_plcs);
}

void pl_unlock(void) { LeaveCriticalSection(&g_plcs); }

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

/* Windows' own DLLs change only with an update (and are checked against size and
 * time once per look anyway), so they stay cached */
BOOL in_windows_dir(const WCHAR *p) { return vx_in_windows(p, vx_wcslen(p)); }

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
void cache_trim(void)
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

expset *get_exports(const WCHAR *path)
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
    if (!(d = read_file(path, &size))) {
        DWORD le = GetLastError();
        if (le == ERROR_FILE_NOT_FOUND || le == ERROR_PATH_NOT_FOUND) {
            g_cache[g_ncache++] = e;
            return e;
        }
        xfree(e);
        return NULL;
    }
    g_cache[g_ncache++] = e;
    e->found = TRUE;
    e->vistaext = has_marker(d, size);              /* only the resources are read, not the whole file */
    if (pe_open(&p, d, size)) read_exports(e, &p);
    release_file(d);
    return e;
}

int find(expset *e, const char *name)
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
int lookup(expset *e, const char *name)
{
    int i = find(e, name);
    return i < 0 ? -1 : e->fwd[i] ? 1 : 0;
}

void sys_dir(BOOL image64, WCHAR *out)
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

BOOL is_apiset(const char *n) { return starts_i(n, "api-") || starts_i(n, "ext-"); }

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

BOOL is_known(const char *n)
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
