/* imports.c - does a program, or a DLL of its own, need VistaExt? Each import
 * descriptor names a DLL ("kernel32.dll"). If the program needs a function that
 * this Windows' kernel32 lacks, the companion takes its place ("kernelvx.dll"),
 * which exports everything kernel32 has (as forwarders) plus the additions.
 * vxload does that in memory, when the program starts; here it is found out
 * beforehand, and the program is registered (register.c). Only for msifix, and
 * the tests under Wine, the names are written into the file itself: a
 * companion's name is never longer than the original's, so that the file's
 * layout stays the same. */
#include "patch_int.h"
#include "../common/byname.h"
#include "../common/companions.h"
#include "../common/runtimes.h"

static int process_file(const WCHAR *path, DWORD flags, vxp_log_fn fn, void *ctx, vxp_stats *st);

/* ordinals: the companion exports the original's ordinal numbers too, so
 * imports by number can be switched (see ../common/companions.h) */
static const struct { const char *orig, *comp; int ordinals; } g_map[] = {
#define VX_COMPANION(dll, comp, numbers) { #dll ".dll", #comp ".dll", numbers },
    VX_COMPANIONS
#undef VX_COMPANION
};
#define NMAP (sizeof(g_map) / sizeof(g_map[0]))
_Static_assert(NMAP <= 64, "one bit for each in job.need");

/* DLLs Windows lacks, VistaExt's under names of its own (companions.h) */
static const struct { const char *orig, *priv; } g_new[] = {
#define VX_NEWDLL(dll, priv) { #dll ".dll", #priv ".dll" },
    VX_NEWDLLS
#undef VX_NEWDLL
};
#define NNEW (sizeof(g_new) / sizeof(g_new[0]))

#ifdef VX_RTDLLS
/* Microsoft's newest runtime, as VistaExt's copies in System32 (vxctl
 * runtimes, Vista only) */
static const struct { const char *orig, *priv; } g_rt[] = {
#define VX_RTDLL(dll, priv, x64only) { #dll ".dll", #priv ".dll" },
    VX_RTDLLS
#undef VX_RTDLL
};
#define NRT (sizeof(g_rt) / sizeof(g_rt[0]))
#else
static const struct { const char *orig, *priv; } g_rt[1] = { { "", "" } };
#define NRT 0
#endif

/* The program's own copy of a DLL from newer Windows can be one without code: each of its names only points
 * to another DLL there (Windows 10's icuuc.dll, to icu.dll). Where that one is missing the file is as good
 * as none (vxload decides the same way: points_nowhere). */
static BOOL points_nowhere(job *j, const char *dll, expset *e)
{
    WCHAR p[MAX_PATH];
    char other[40];
    DWORD i, k, len = 0;
    if (!e || !e->found || !e->n) return FALSE;
    for (i = 0; i < e->n; i++) {
        const char *f = e->fwd[i];
        if (!f) return FALSE;
        for (k = 0; f[k] && f[k] != '.'; k++)
            if (!i) { if (k + 5 >= sizeof(other)) return FALSE; other[k] = f[k]; }
            else if (k >= len || other[k] != f[k]) return FALSE;
        if (f[k] != '.' || (i && k != len)) return FALSE;
        len = k;
    }
    vx_memcpy(other + len, ".dll", 5);
    if (!len || !vx_stricmp(other, dll)) return FALSE;
    join(p, j->sysdir, other);
    if (file_exists(p)) return FALSE;
    join(p, j->appdir, other);
    return !file_exists(p);
}

/* is there a file <dll> in the program's folder that it can use? */
static BOOL has_own(job *j, const char *dll)
{
    WCHAR p[MAX_PATH];
    unsigned k;
    join(p, j->appdir, dll);
    if (!file_exists(p)) return FALSE;
    for (k = 0; k < NNEW; k++) if (!vx_stricmp(dll, g_new[k].orig)) return !points_nowhere(j, dll, get_exports(p));
    return TRUE;
}

/* Where the loader would take <dll> from for this program: Known DLLs from
 * System32; API sets Windows itself has (Windows 7's built-in ones, whose
 * stub files are in System32) from there; any other DLL, including API sets
 * that are just files (VistaExt's, or Vista's), from the program's folder
 * first, as the loader searches. Returns NULL if it is in neither place. */
expset *locate(job *j, const char *dll)
{
    WCHAR sp[MAX_PATH], ap[MAX_PATH];
    expset *s, *a;
    join(sp, j->sysdir, dll);
    s = get_exports(sp);
    if (j->windows_only && s && s->vistaext) s = NULL;        /* an earlier VistaExt's file */
    if (is_known(dll) || !j->appdir[0]) return s && s->found ? s : NULL;
    join(ap, j->appdir, dll);
    if (is_apiset(dll) && s && s->found && !s->vistaext) return s;
    a = has_own(j, dll) ? get_exports(ap) : NULL;
    if (a && a->found) return a;
    return s && s->found ? s : NULL;
}

/* A DLL that is neither in the program's folder nor in System32 can still
 * be loaded through a side-by-side assembly: the program's own (a folder
 * beside it with the DLL and that folder's <name>.manifest: Chrome's and
 * Brave's Application\<version>\chrome_elf.dll) or Windows' store
 * (%windir%\WinSxS: gdiplus.dll, which Vista and 7 have only there). Where
 * it is goes into where. A guess only for the store: whether the program
 * asks for that assembly is in its manifest. */
static BOOL side_by_side(job *j, const char *dll, WCHAR *where /* MAX_PATH */)
{
    WCHAR pat[MAX_PATH], f[MAX_PATH], wdll[64], base[64];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    SIZE_T n, k;
    BOOL found = FALSE;
    for (n = 0; dll[n] && n < 63; n++) wdll[n] = (WCHAR)(unsigned char)dll[n];
    wdll[n] = 0;
    vx_wcscpyn(base, wdll, 64);
    for (k = vx_wcslen(base); k && base[k - 1] != '.'; k--) ;
    if (k) base[k - 1] = 0;
    if (j->appdir[0] && vx_wcslen(j->appdir) < MAX_PATH - 80) {
        join(pat, j->appdir, "*");
        if ((h = FindFirstFileW(pat, &fd)) != INVALID_HANDLE_VALUE) {
            do {
                if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == '.') continue;
                if (vx_wcslen(j->appdir) + 2 * vx_wcslen(fd.cFileName) + 80 >= MAX_PATH) continue;
                wsprintfW(f, L"%s\\%s\\%s.manifest", j->appdir, fd.cFileName, fd.cFileName);
                if (!file_exists(f)) continue;
                wsprintfW(f, L"%s\\%s\\%s", j->appdir, fd.cFileName, wdll);
                if (file_exists(f)) { vx_wcscpyn(where, f, MAX_PATH); found = TRUE; }
            } while (!found && FindNextFileW(h, &fd));
            FindClose(h);
        }
        if (found) return TRUE;
    }
    n = GetWindowsDirectoryW(pat, MAX_PATH);
    if (!n || n + vx_wcslen(base) + 40 >= MAX_PATH) return FALSE;
    wsprintfW(pat + n, L"\\WinSxS\\%s_*%s*", j->p->is64 ? L"amd64" : L"x86", base);
    if ((h = FindFirstFileW(pat, &fd)) == INVALID_HANDLE_VALUE) return FALSE;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
        pat[n] = 0;
        if (n + vx_wcslen(fd.cFileName) + vx_wcslen(wdll) + 12 >= MAX_PATH) continue;
        wsprintfW(f, L"%s\\WinSxS\\%s\\%s", pat, fd.cFileName, wdll);
        if (file_exists(f)) { vx_wcscpyn(where, f, MAX_PATH); found = TRUE; }
    } while (!found && FindNextFileW(h, &fd));
    FindClose(h);
    return found;
}

/* comctl32's version 6, in Windows' store of side-by-side assemblies. Its newer functions
 * (task dialogs, GetWindowSubclass) are not in System32's version 5.82, on Windows 11
 * neither: a program that imports them asks for version 6 in its manifest. */
static expset *controls6(job *j)
{
    WCHAR pat[MAX_PATH], f[MAX_PATH];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    expset *e = NULL;
    UINT n = GetWindowsDirectoryW(pat, MAX_PATH);
    if (!n || n > MAX_PATH - 80) return NULL;
    wsprintfW(pat + n, L"\\WinSxS\\%s_microsoft.windows.common-controls_6595b64144ccf1df_6.*", j->p->is64 ? L"amd64" : L"x86");
    if ((h = FindFirstFileW(pat, &fd)) == INVALID_HANDLE_VALUE) return NULL;
    pat[n] = 0;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || n + vx_wcslen(fd.cFileName) + 24 >= MAX_PATH) continue;
        wsprintfW(f, L"%s\\WinSxS\\%s\\comctl32.dll", pat, fd.cFileName);
        if (file_exists(f)) e = get_exports(f);
    } while (!(e && e->found) && FindNextFileW(h, &fd));
    FindClose(h);
    return e && e->found ? e : NULL;
}

static BOOL apiset_lookup_v2(const BYTE *sec, DWORD ssz, const char *short_name, char *host, DWORD hcap)
{
    typedef struct { DWORD NameOffset, NameLength, DataOffset; } e2_t;
    typedef struct { DWORD NameOffset, NameLength, ValueOffset, ValueLength; } v2_t;
    DWORD count = ssz >= 8 ? *(const DWORD *)(sec + 4) : 0, lo = 0, hi = count;
    const e2_t *ents = (const e2_t *)(sec + 8);
    if (8 + (ULONGLONG)count * sizeof(e2_t) > ssz) return FALSE;
    while (lo < hi) {
        DWORD mid = (lo + hi) / 2, k, n;
        const WCHAR *a;
        int cmp = 0;
        if (ents[mid].NameOffset + ents[mid].NameLength > ssz) return FALSE;
        a = (const WCHAR *)(sec + ents[mid].NameOffset);
        n = ents[mid].NameLength / sizeof(WCHAR);
        for (k = 0; k < n && short_name[k]; k++) {
            WCHAR x = a[k] >= 'a' && a[k] <= 'z' ? (WCHAR)(a[k] - 32) : a[k];
            WCHAR y = (WCHAR)(unsigned char)(short_name[k] >= 'a' && short_name[k] <= 'z' ? short_name[k] - 32 : short_name[k]);
            if (x != y) { cmp = x < y ? -1 : 1; break; }
        }
        if (!cmp && k < n) cmp = 1;
        else if (!cmp && short_name[k]) cmp = -1;
        if (!cmp) {
            DWORD doff = ents[mid].DataOffset, vc, k2, best = 0;
            const v2_t *vs;
            if (doff + 4 > ssz) return FALSE;
            vc = *(const DWORD *)(sec + doff);
            vs = (const v2_t *)(sec + doff + 4);
            if (!vc || doff + 4 + vc * sizeof(v2_t) > ssz) return FALSE;
            for (k2 = 0; k2 < vc; k2++) if (!vs[k2].NameLength) { best = k2; break; }
            if (vs[best].ValueOffset + vs[best].ValueLength > ssz) return FALSE;
            n = vs[best].ValueLength / sizeof(WCHAR);
            if (!n || n >= hcap) return FALSE;
            a = (const WCHAR *)(sec + vs[best].ValueOffset);
            for (k2 = 0; k2 < n; k2++) host[k2] = (char)a[k2];
            host[n] = 0;
            return TRUE;
        }
        if (cmp < 0) lo = mid + 1; else hi = mid;
    }
    return FALSE;
}

static BOOL apiset_lookup_v4(const BYTE *sec, DWORD ssz, const char *short_name, char *host, DWORD hcap)
{
    typedef struct { DWORD Flags, NameOffset, NameLength, AliasOffset, AliasLength, DataOffset; } e4_t;
    typedef struct { DWORD Flags, NameOffset, NameLength, ValueOffset, ValueLength; } v4_t;
    DWORD count = ssz >= 16 ? *(const DWORD *)(sec + 12) : 0, lo = 0, hi = count;
    const e4_t *ents = (const e4_t *)(sec + 16);
    if (16 + (ULONGLONG)count * sizeof(e4_t) > ssz) return FALSE;
    while (lo < hi) {
        DWORD mid = (lo + hi) / 2, k, n;
        const WCHAR *a;
        int cmp = 0;
        if (ents[mid].NameOffset + ents[mid].NameLength > ssz) return FALSE;
        a = (const WCHAR *)(sec + ents[mid].NameOffset);
        n = ents[mid].NameLength / sizeof(WCHAR);
        for (k = 0; k < n && short_name[k]; k++) {
            WCHAR x = a[k] >= 'a' && a[k] <= 'z' ? (WCHAR)(a[k] - 32) : a[k];
            WCHAR y = (WCHAR)(unsigned char)(short_name[k] >= 'a' && short_name[k] <= 'z' ? short_name[k] - 32 : short_name[k]);
            if (x != y) { cmp = x < y ? -1 : 1; break; }
        }
        if (!cmp && k < n) cmp = 1;
        else if (!cmp && short_name[k]) cmp = -1;
        if (!cmp) {
            DWORD doff = ents[mid].DataOffset, vc, k2, best = 0;
            const v4_t *vs;
            if (doff + 8 > ssz) return FALSE;
            vc = *(const DWORD *)(sec + doff + 4);
            vs = (const v4_t *)(sec + doff + 8);
            if (!vc || doff + 8 + vc * sizeof(v4_t) > ssz) return FALSE;
            for (k2 = 0; k2 < vc; k2++) if (!vs[k2].NameLength) { best = k2; break; }
            if (vs[best].ValueOffset + vs[best].ValueLength > ssz) return FALSE;
            n = vs[best].ValueLength / sizeof(WCHAR);
            if (!n || n >= hcap) return FALSE;
            a = (const WCHAR *)(sec + vs[best].ValueOffset);
            for (k2 = 0; k2 < n; k2++) host[k2] = (char)a[k2];
            host[n] = 0;
            return TRUE;
        }
        if (cmp < 0) lo = mid + 1; else hi = mid;
    }
    /* Windows 8.1 v4 fallback: check AliasOffset or same stem + major + mid with higher/equal numeric minor */
    {
        SIZE_T sl = vx_strlen(short_name), stem = 0;
        DWORD qma = 0, qmi = 0, qmn = 0, i;
        BOOL has_ver = FALSE;
        /* Parse trailing "-l<maj>-<mid>-<min>" numerically on short_name */
        {
            SIZE_T p = sl;
            int dashes = 0;
            while (p > 0 && dashes < 3) {
                p--;
                if (short_name[p] == '-') dashes++;
            }
            if (dashes == 3 && p + 2 < sl && (short_name[p + 1] == 'l' || short_name[p + 1] == 'L')) {
                SIZE_T idx = p + 2;
                DWORD v[3] = { 0, 0, 0 };
                int k;
                BOOL ok = TRUE;
                for (k = 0; k < 3 && ok; k++) {
                    SIZE_T d = 0;
                    while (idx < sl && short_name[idx] >= '0' && short_name[idx] <= '9') {
                        v[k] = v[k] * 10 + (DWORD)(short_name[idx++] - '0');
                        d++;
                    }
                    if (!d) ok = FALSE;
                    else if (k < 2) { if (idx >= sl || short_name[idx] != '-') ok = FALSE; else idx++; }
                }
                if (ok && idx == sl) { stem = p; qma = v[0]; qmi = v[1]; qmn = v[2]; has_ver = TRUE; }
            }
        }
        for (i = 0; i < count; i++) {
            DWORD off = ents[i].AliasLength ? ents[i].AliasOffset : ents[i].NameOffset;
            DWORD len = ents[i].AliasLength ? ents[i].AliasLength : ents[i].NameLength;
            DWORD n = len / sizeof(WCHAR), k;
            const WCHAR *a;
            BOOL match = FALSE;
            if (off + len > ssz) continue;
            a = (const WCHAR *)(sec + off);
            if (ents[i].AliasLength && n == sl) {
                for (k = 0; k < n; k++) {
                    WCHAR x = a[k] >= 'a' && a[k] <= 'z' ? (WCHAR)(a[k] - 32) : a[k];
                    WCHAR y = (WCHAR)(unsigned char)(short_name[k] >= 'a' && short_name[k] <= 'z' ? short_name[k] - 32 : short_name[k]);
                    if (x != y) break;
                }
                if (k == n) match = TRUE;
            }
            if (!match && has_ver && ents[i].NameOffset + ents[i].NameLength <= ssz) {
                const WCHAR *nm = (const WCHAR *)(sec + ents[i].NameOffset);
                DWORD nn = ents[i].NameLength / sizeof(WCHAR);
                if (nn > stem + 2 && nm[stem] == '-' && (nm[stem + 1] == 'l' || nm[stem + 1] == 'L')) {
                    for (k = 0; k < stem; k++) {
                        WCHAR x = nm[k] >= 'a' && nm[k] <= 'z' ? (WCHAR)(nm[k] - 32) : nm[k];
                        WCHAR y = (WCHAR)(unsigned char)(short_name[k] >= 'a' && short_name[k] <= 'z' ? short_name[k] - 32 : short_name[k]);
                        if (x != y) break;
                    }
                    if (k == stem) {
                        DWORD idx = (DWORD)stem + 2, v[3] = { 0, 0, 0 };
                        int part;
                        BOOL ok = TRUE;
                        for (part = 0; part < 3 && ok; part++) {
                            DWORD d = 0;
                            while (idx < nn && nm[idx] >= '0' && nm[idx] <= '9') {
                                v[part] = v[part] * 10 + (DWORD)(nm[idx++] - '0');
                                d++;
                            }
                            if (!d) ok = FALSE;
                            else if (part < 2) { if (idx >= nn || nm[idx] != '-') ok = FALSE; else idx++; }
                        }
                        if (ok && idx == nn && v[0] == qma && v[1] == qmi && v[2] >= qmn) match = TRUE;
                    }
                }
            }
            if (match) {
                DWORD doff = ents[i].DataOffset, vc, k2, best = 0;
                const v4_t *vs;
                if (doff + 8 > ssz) return FALSE;
                vc = *(const DWORD *)(sec + doff + 4);
                vs = (const v4_t *)(sec + doff + 8);
                if (!vc || doff + 8 + vc * sizeof(v4_t) > ssz) return FALSE;
                for (k2 = 0; k2 < vc; k2++) if (!vs[k2].NameLength) { best = k2; break; }
                if (vs[best].ValueOffset + vs[best].ValueLength > ssz) return FALSE;
                n = vs[best].ValueLength / sizeof(WCHAR);
                if (!n || n >= hcap) return FALSE;
                a = (const WCHAR *)(sec + vs[best].ValueOffset);
                for (k2 = 0; k2 < n; k2++) host[k2] = (char)a[k2];
                host[n] = 0;
                return TRUE;
            }
        }
    }
    return FALSE;
}

static BOOL apiset_host_from_schema(const WCHAR *sysdir, const char *dll, char *host, DWORD hcap)
{
    WCHAR pth[MAX_PATH];
    static SRWLOCK g_sc_lock = SRWLOCK_INIT;
    static const BYTE *g_schema;
    static DWORD g_sc_sz;
    static BOOL g_sc_done;
    pe spe;
    BYTE *sec = NULL;
    DWORD ssz = 0, i, ver;
    char sname[128];
    const char *p = dll;
    SIZE_T l;
    if (!sysdir) return FALSE;
    AcquireSRWLockExclusive(&g_sc_lock);
    if (!g_sc_done) {
        join(pth, sysdir, "apisetschema.dll");
        g_schema = read_file(pth, &g_sc_sz);
        g_sc_done = TRUE;
    }
    ReleaseSRWLockExclusive(&g_sc_lock);
    if (!g_schema || !pe_open(&spe, (BYTE *)g_schema, g_sc_sz)) return FALSE;
    for (i = 0; i < spe.nsec; i++) {
        IMAGE_SECTION_HEADER *sh = &spe.sec[i];
        if (sh->Name[0] == '.' && sh->Name[1] == 'a' && sh->Name[2] == 'p' && sh->Name[3] == 'i' &&
            sh->Name[4] == 's' && sh->Name[5] == 'e' && sh->Name[6] == 't' && !sh->Name[7]) {
            if (sh->PointerToRawData + sh->SizeOfRawData <= g_sc_sz) {
                sec = (BYTE *)g_schema + sh->PointerToRawData;
                ssz = sh->SizeOfRawData;
            }
            break;
        }
    }
    if (!sec || ssz < 16) return FALSE;
    if ((p[0] == 'a' || p[0] == 'A') && (p[1] == 'p' || p[1] == 'P') && (p[2] == 'i' || p[2] == 'I') && p[3] == '-') p += 4;
    else if ((p[0] == 'e' || p[0] == 'E') && (p[1] == 'x' || p[1] == 'X') && (p[2] == 't' || p[2] == 'T') && p[3] == '-') p += 4;
    l = vx_strlen(p);
    if (l >= sizeof(sname)) return FALSE;
    vx_memcpy(sname, p, l + 1);
    if (l > 4 && !vx_stricmp(sname + l - 4, ".dll")) sname[l - 4] = 0;
    ver = *(const DWORD *)sec;
    if (ver == 2) return apiset_lookup_v2(sec, ssz, sname, host, hcap);
    if (ver == 4) return apiset_lookup_v4(sec, ssz, sname, host, hcap);
    return FALSE;
}

/* Check whether Windows resolves <dll>!<name> for target bitness (via sysdir)
 * by parsing apisetschema.dll and inspecting the host DLL's export table —
 * never executing LoadLibraryExW on host DLLs from inside LocalSystem vxauto. */
int windows_apiset_has(const WCHAR *sysdir, const char *dll, const char *name)
{
    char host[128];
    WCHAR hpath[MAX_PATH];
    expset *e;
    DWORD maj = 0, min = 0;
    vx_real_version(&maj, &min);
    if (maj == 6 && min == 0) return 0;
    if (!apiset_host_from_schema(sysdir, dll, host, sizeof(host))) return 0;
    join(hpath, sysdir, host);
    e = get_exports(hpath);
    if (!e || !e->found) return 0;
    return find(e, name) >= 0 ? 1 : 0;
}

/* Does <dll>!<name> exist for this program? Follows forwarders, so a name a
 * DLL only forwards to a function this Windows lacks counts as missing (the
 * C runtime update's API-set DLLs forward to kernel32 functions that only
 * newer Windows has). */
BOOL resolves(job *j, const char *dll, const char *name, int depth)
{
    char buf[100];
    const char *f, *dot, *q;
    expset *e;
    SIZE_T dl = vx_strlen(dll);
    int i;
    if (depth > 6) return TRUE;                 /* a long chain: assume it is fine */
    if (dl + 5 >= sizeof(buf)) return FALSE;
    vx_memcpy(buf, dll, dl + 1);
    /* a forwarder's target ("KERNEL32" of "KERNEL32.CreateFileW") has no
     * extension: the loader adds ".dll". An import names the file itself,
     * which need not be a .dll ("WINSPOOL.DRV": Chromium's, CEF's), and an
     * API set's name has no dot. "WINSPOOL.DRV.dll" was found nowhere, so
     * every CEF program counted as unable to start by itself. */
    for (f = buf; *f && *f != '.'; f++) ;
    if ((depth > 0 || !*f) && (dl < 4 || vx_stricmp(buf + dl - 4, ".dll"))) vx_memcpy(buf + dl, ".dll", 5);
    e = locate(j, buf);
    /* Windows' own DLLs forward to API sets that its loader resolves itself */
    if (!e || !e->found) return depth > 0 && is_apiset(buf);
    if (name[0] == '#') return TRUE;            /* forwarded by number */
    if ((i = find(e, name)) < 0) {
        /* The loader takes an API set's functions from the DLL behind it, which
         * has more than the set's own file says. Windows 8's kernel32 relies on
         * it (InitOnceComplete, SleepConditionVariableSRW...). */
        int has = is_apiset(buf) && !e->vistaext && in_windows_dir(e->path) ? windows_apiset_has(j->sysdir, buf, name) : 0;
        return has > 0 || (has < 0 && depth > 0);
    }
    if (!(f = e->fwd[i])) return TRUE;
    for (dot = NULL, q = f; *q; q++) if (*q == '.') dot = q;
    if (!dot || dot == f || (SIZE_T)(dot - f) >= sizeof(buf)) return FALSE;
    vx_memcpy(buf, f, (SIZE_T)(dot - f));
    buf[dot - f] = 0;
    return resolves(j, buf, dot + 1, depth + 1);
}

static BOOL has_ordinal(expset *e, DWORD o);

static BOOL starts_wi(const WCHAR *s, const WCHAR *pre) { return !vx_wcsnicmp(s, pre, vx_wcslen(pre)); }

/* does this Windows know the API set at all? */
static BOOL windows_has_set(const WCHAR *sysdir, const char *dll)
{
    char host[128];
    DWORD maj = 0, min = 0;
    vx_real_version(&maj, &min);
    return !(maj == 6 && min == 0) && apiset_host_from_schema(sysdir, dll, host, sizeof(host));
}

/* does this DLL file have the function (or the number)? */
static BOOL file_has(expset *e, const char *name)
{
    DWORD o = 0;
    if (!e || !e->found) return FALSE;
    if (!name) return TRUE;
    if (name[0] != '#') return find(e, name) >= 0;
    for (name++; *name; name++) o = o * 10 + (DWORD)(*name - '0');
    return has_ordinal(e, o);
}

/* A function without documentation, by its name alone: whose DLL has it? (A companion
 * exports all that Windows' DLL has, and what VistaExt adds.) */
const char *known_function(job *j, const char *name)
{
    static const char *const dlls[] = { "kernel32.dll", "ntdll.dll", "user32.dll", "advapi32.dll", "ole32.dll", "gdi32.dll" };
    WCHAR path[MAX_PATH];
    unsigned i, k;
    for (i = 0; i < sizeof(dlls) / sizeof(dlls[0]); i++)
        for (k = 0; k < NMAP; k++) {
            if (vx_stricmp(dlls[i], g_map[k].orig) || !vx_companion_here(g_map[k].ordinals)) continue;
            join(path, j->sysdir, g_map[k].comp);
            if (file_has(get_exports(path), name)) return dlls[i];
        }
    return NULL;
}

int where_from(job *j, const char *dll, const char *name)
{
    static const char *const vc[] = { "vcruntime", "msvcp1", "msvcr1", "concrt", "vccorlib", "ucrtbase", "vcomp", "mfc1", "api-ms-win-crt-" };
    WCHAR path[MAX_PATH];
    const char *comp = NULL;
    expset *e;
    unsigned k;
    BOOL set = is_apiset(dll), here;
    /* the program's own copy */
    if (j->appdir[0] && !set && !is_known(dll)) {
        join(path, j->appdir, dll);
        if (!in_windows_dir(path) && has_own(j, dll)) return file_has(get_exports(path), name) ? FROM_ITSELF : FROM_NOBODY;
    }
    /* Windows as it is */
    j->windows_only = TRUE;
    e = locate(j, dll);
    here = e ? file_has(e, name) || (set && name && name[0] != '#' && resolves(j, dll, name, 0))
             : set && (name ? name[0] != '#' && windows_apiset_has(j->sysdir, dll, name) > 0 : windows_has_set(j->sysdir, dll));
    j->windows_only = FALSE;
    if (here) return e && !in_windows_dir(e->path) && !starts_wi(e->path, j->sysdir) ? FROM_ITSELF : FROM_WINDOWS;
    /* VistaExt */
    for (k = 0; k < NMAP; k++) if (!vx_stricmp(dll, g_map[k].orig) && vx_companion_here(g_map[k].ordinals)) comp = g_map[k].comp;
    for (k = 0; !comp && k < NNEW; k++) if (!vx_stricmp(dll, g_new[k].orig)) comp = g_new[k].priv;
    if (!comp && set) comp = "vxapi.dll";
    if (comp && !(set && !name)) {
        join(path, j->sysdir, comp);
        e = get_exports(path);
        if (file_has(e, name) && (!name || name[0] == '#' || resolves(j, comp, name, 0))) return FROM_VISTAEXT;
    }
    for (k = 0; k < NRT; k++) {
        if (vx_stricmp(dll, g_rt[k].orig)) continue;
        join(path, j->sysdir, g_rt[k].priv);
        if (file_has(get_exports(path), name)) return FROM_VISTAEXT;
    }
    /* Windows' store of side-by-side DLLs, the program's own assemblies */
    if (!vx_stricmp(dll, "comctl32.dll") && file_has(controls6(j), name)) return FROM_WINDOWS;
    if (!set && side_by_side(j, dll, path) && file_has(get_exports(path), name)) return in_windows_dir(path) ? FROM_WINDOWS : FROM_ITSELF;
    for (k = 0; k < sizeof(vc) / sizeof(vc[0]); k++) if (starts_i(dll, vc[k])) return FROM_RUNTIME;
    return FROM_NOBODY;
}

/* An imported function nobody has, for which vxload takes vxno.dll's "not supported"
 * (vxload/lacking.c). Not for one looked up later (delay-loaded), and not for a file that is
 * rewritten: vxload does it in memory. */
BOOL says_no(job *j, const char *name)
{
    WCHAR path[MAX_PATH];
    if (!name || name[0] == '#' || j->windows_only || (j->flags & VXP_REWRITE)) return FALSE;
    join(path, j->sysdir, "vxno.dll");
    return file_has(get_exports(path), name);
}

/* where_from for many questions: only the DLL in Windows' folder and VistaExt's for it (no
 * store of side-by-side DLLs, which is searched on disk each time). "" : VistaExt's API sets */
int where_quick(job *j, const char *dll, const char *name)
{
    WCHAR path[MAX_PATH];
    const char *comp = dll[0] ? NULL : "vxapi.dll";
    unsigned k;
    if (dll[0]) {
        join(path, j->sysdir, dll);
        if (file_has(get_exports(path), name)) return FROM_WINDOWS;
    }
    for (k = 0; k < NMAP && !comp; k++) if (!vx_stricmp(dll, g_map[k].orig) && vx_companion_here(g_map[k].ordinals)) comp = g_map[k].comp;
    for (k = 0; k < NNEW && !comp; k++) if (!vx_stricmp(dll, g_new[k].orig)) comp = g_new[k].priv;
    if (!comp) {
#define X(d, fn) if (!vx_stricmp(dll, d) && !vx_strcmp(name, #fn)) return FROM_VISTAEXT;
        VX_BY_NAME(X)
#undef X
        return FROM_NOBODY;
    }
    join(path, j->sysdir, comp);
    /* (it passes most names on to Windows' DLL, which may lack one that came with an update) */
    return file_has(get_exports(path), name) && resolves(j, comp, name, 0) ? FROM_VISTAEXT : FROM_NOBODY;
}

static void header(job *j)
{
    if (!j->header_done) { vxlog(j->log, L"%s", j->path); j->header_done = TRUE; }
}

/* Read the names imported through a thunk array. */
DWORD thunk_names(pe *p, DWORD rva, const char **names, DWORD max, DWORD *ordinals)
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

const char *g_names[MAXNAMES];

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

/* the functions among names that say "not supported": told, and taken out. How many are left */
static DWORD take_no(job *j, BOOL delay, const char **names, DWORD n, const WCHAR *wdll)
{
    static const char *no[MAXNAMES];
    DWORD i, w = 0, k = 0;
    if (delay) return n;
    for (i = 0; i < n; i++) if (says_no(j, names[i])) no[k++] = names[i]; else names[w++] = names[i];
    if (!k) return n;
    list_names(j, L"  ", no, k);
    vxlog(j->log, L"    ^ %d of %s: neither this Windows nor VistaExt can do this. The program starts, and is told \"not supported\" when it calls one",
          (int)k, wdll);
    j->changed = TRUE;
    return w;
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
    if (vx_strlen(dll) < sizeof(host) - 1) return;           /* (no set has such a short name, and the new one must fit) */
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
    for (i = 0; i < n; i++) if (!resolves(j, dll, g_names[i], 0) && !resolves(j, host, g_names[i], 0)) g_names[w++] = g_names[i];
    if (!ord && w && !(w = take_no(j, delay, g_names, w, wdll))) return;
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
    if (m >= 0 && (g_map[m].ordinals & VX_FEW)) {
        join(path, j->appdir, dll);
        if (file_exists(path)) m = -1;                       /* ships with the program */
    }
    if (m >= 0 && (g_map[m].ordinals & VX_OWN)) {
        join(path, j->appdir, "dxgi.dll");
        if (file_exists(path)) {
            join(path, j->appdir, dll);
            if (file_exists(path)) m = -1;
        }
    }
    for (i = 0; dll[i] && i < 63; i++) wdll[i] = (unsigned char)dll[i];
    wdll[i] = 0;

    for (k = 0; m < 0 && k < NRT; k++) {
        /* Microsoft's runtime: VistaExt's copy, if it is there and the program
         * does not ship its own. Needed when this Windows' runtime lacks the
         * DLL or a function the program imports; then every runtime import
         * of the program goes to the copies (never a mix of two versions),
         * as for a program that gets VistaExt for any other reason. */
        WCHAR cp[MAX_PATH], ap[MAX_PATH];
        if (vx_stricmp(dll, g_rt[k].orig)) continue;
        join(cp, j->sysdir, g_rt[k].priv);
        join(ap, j->appdir, dll);
        if (!file_exists(cp) || file_exists(ap)) break;
        if (j->survey) {
            if (!j->rt_need) {
                expset *w;
                join(path, j->sysdir, dll);
                w = get_exports(path);
                if (!w || !w->found || (j->windows_only && w->vistaext)) j->rt_need = TRUE;
                else {
                    n = thunk_names(p, thunk_rva, g_names, MAXNAMES, &ord);
                    for (i = 0; i < n && !j->rt_need; i++) if (lookup(w, g_names[i]) < 0) j->rt_need = TRUE;
                }
            }
            return;
        }
        if (!j->rt_need && !j->all) break;
        header(j);
        vxlog(j->log, L"  %s -> %hs (Microsoft's newer runtime: VistaExt's copy%s)", wdll, g_rt[k].priv,
              delay ? L", loaded on demand" : L"");
        vx_memcpy(p->d + rva2off(p, name_rva), g_rt[k].priv, vx_strlen(g_rt[k].priv) + 1);
        j->changed = TRUE;
        return;
    }
    if (m < 0 && !j->survey) {
        /* a DLL Windows lacks that VistaExt provides under its own name: the
         * import goes there, unless Windows has the DLL (Windows 8.1's
         * shcore) or the program ships its own (a d3d12.dll of a game) */
        for (k = 0; k < NNEW; k++) {
            WCHAR sp[MAX_PATH];
            expset *w;
            if (vx_stricmp(dll, g_new[k].orig)) continue;
            join(sp, j->sysdir, dll);
            w = get_exports(sp);
            if ((w && w->found && !w->vistaext) || has_own(j, dll)) break;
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
            for (i = 0; i < n; i++) if (lookup(real, g_names[i]) < 0) { j->need |= 1ULL << m; break; }
        }
        return;
    }
    if (m < 0 && is_apiset(dll)) { do_apiset(j, name_rva, thunk_rva, delay, dll, wdll); return; }
    if (!real || !real->found) {
        join(path, j->appdir, dll);
        if (m < 0 && file_exists(path)) return;              /* ships with the program */
        if (m < 0 && side_by_side(j, dll, path)) {
            header(j);
            vxlog(j->log, L"  %s: side by side, %s%s", wdll, path, delay ? L" (loaded on demand)" : L"");
            return;
        }
        if (m < 0) {
            header(j);
            n = thunk_names(p, thunk_rva, g_names, MAXNAMES, &ord);
            if (n && !ord && !take_no(j, delay, g_names, n, wdll)) return;
            vxlog(j->log, L"  %s: DLL not found on this system%s", wdll, delay ? L" (loaded on demand)" : L"");
            j->unsupported++;
            return;
        }
    }

    n = thunk_names(p, thunk_rva, g_names, MAXNAMES, &ord);
    for (i = 0; i < n; i++) if (lookup(real, g_names[i]) < 0) missing++;
    if (m < 0 && missing && !vx_stricmp(dll, "comctl32.dll")) {
        expset *six = controls6(j);
        if (six) for (real = six, missing = 0, i = 0; i < n; i++) if (lookup(real, g_names[i]) < 0) missing++;
    }

    if (m < 0) {
        if (missing) {
            const char **miss = g_names;      /* compact the missing ones in place */
            DWORD w = 0;
            for (i = 0; i < n; i++) if (lookup(real, g_names[i]) < 0) miss[w++] = g_names[i];
            header(j);
            if (!(w = take_no(j, delay, miss, w, wdll))) return;
            list_names(j, L"  ", miss, w);
            vxlog(j->log, L"    ^ %d missing from %s, no VistaExt replacement", (int)w, wdll);
            j->unsupported += (int)w;
        }
        return;
    }

    if (!missing && !j->all && !(j->need & (1ULL << m)) && !((j->flags & VXP_FORCE) && !vx_stricmp(dll, "kernel32.dll")) &&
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
            if (!missing && (j->need & (1ULL << m))) return;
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
            i = w - take_no(j, delay, bad, w, wdll);
            uncovered -= i;
            missing -= i;
            notexp -= i < notexp ? i : notexp;
            if (w -= i) list_names(j, L"  still missing: ", bad, w);
            j->unsupported += (int)uncovered;
        }
        if (ord && !((g_map[m].ordinals & VX_NUMBERS) && ordinals_ok(j, thunk_rva, real, comp))) {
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
        else if (j->need & (1ULL << m))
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

int vxp_process_file(const WCHAR *path, DWORD flags, vxp_log_fn fn, void *ctx, vxp_stats *st)
{
    int r;
    pl_lock();
    cache_trim();
    r = process_file(path, flags, fn, ctx, st);
    pl_unlock();
    return r;
}

/* The program itself stays as it is: vxload switches the imports while it
 * loads, and vxrun starts it if its header asks for a newer Windows. */
static int set_up(job *j, DWORD flags, BOOL newer)
{
    if (vxp_windows_name(file_part(j->path))) {
        /* registrations go by file name: one for this name would also
         * reach Windows' own program of that name */
        header(j);
        vxlog(j->log, L"  not set up: Windows has a program called %s too, and VistaExt never changes how Windows' own programs start",
              file_part(j->path));
        return 0;
    }
    if (mem_outranks(j->path, mem_kind(flags))) {
        header(j);
        vxlog(j->log, L"  set up: it runs with VistaExt when it starts (its file is not changed)");
        mem_register_as(j->path, TRUE, mem_kind(flags));
        if (vxp_memory_registered(j->path)) return 1;
        vxlog(j->log, L"  could not write VistaExt's settings. Run as administrator.");
        return -1;
    }
    mem_repair(j->path);                    /* (a tool may have taken a part of it away) */
    return newer && vxp_renew_start(j->path);
}

/* The switched imports written into the file: for a file that has no place of its
 * own where it could be registered (msifix: a DLL or a program inside an installer;
 * the tests under Wine). For the same reason a program's header gets this Windows'
 * version if it asks for a newer one: Windows Installer starts it as it is. */
static BOOL rewrite(job *j, BYTE **d, DWORD size, BOOL newer)
{
    pe *p = j->p;
    if (newer) {
        WORD *ss = (WORD *)(*d + p->opt + 48);                 /* Major/MinorSubsystemVersion */
        DWORD maj = 0, min = 0;
        vx_real_version(&maj, &min);
        if (!maj) { maj = VX_OS / 100; min = VX_OS % 100; }
        /* Windows 8.1: a program that asks for 6.3 or later must have a
         * security cookie in its load configuration, or it does not start
         * (STATUS_INVALID_IMAGE_FORMAT; mingw-w64 bug 968, seen in VistaExt's
         * 8.1 test VM; startproc.h). Without one it gets 6.2, which has no
         * such rule. */
        if (maj == 6 && min == 3) {
            ULONGLONG cookie = 0;
            DWORD o = p->ndir > 10 && p->dir[10].Size >= (p->is64 ? 0x60u : 0x40u) ? rva2off(p, p->dir[10].VirtualAddress) : 0;
            if (o && o + (p->is64 ? 0x60u : 0x40u) <= size)
                cookie = p->is64 ? *(ULONGLONG *)(*d + o + 0x58) : *(DWORD *)(*d + o + 0x3C);
            if (!cookie) min = 2;
        }
        ss[0] = (WORD)maj;
        ss[1] = (WORD)min;
    }
    /* bound imports point at the old DLLs' addresses: drop them so the loader
     * resolves everything fresh */
    if (p->ndir > 11 && p->dir[11].VirtualAddress) {
        DWORD o = rva2off(p, p->dir[1].VirtualAddress);
        p->dir[11].VirtualAddress = p->dir[11].Size = 0;
        while (o && o + sizeof(IMAGE_IMPORT_DESCRIPTOR) <= size) {
            IMAGE_IMPORT_DESCRIPTOR *id = (void *)(*d + o);
            if (!id->Name) break;
            if (id->OriginalFirstThunk) id->TimeDateStamp = 0;
            o += sizeof(*id);
        }
    }
    if (*(DWORD *)(*d + p->checksum_off)) *(DWORD *)(*d + p->checksum_off) = pe_checksum(*d, size, p->checksum_off);
    if ((*d = own_copy(*d, size)) && write_file(j->path, *d, size)) return TRUE;
    vxlog(j->log, L"  could not write the file (error %d)", (int)GetLastError());
    return FALSE;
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
    BOOL is_dll, newer;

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
    if ((flags & VXP_REWRITE) && !is_dll && (j.changed || newer)) {
        /* a program that gets VistaExt gets all of it, as vxload does for a registered
         * one: Chrome's updater crashed on 8 without the told version, although that
         * lacks nothing it imports from kernel32, and had no network without winhtvx */
        j.all = TRUE;
        walk_imports(&j);
    }

    if (!j.changed && !is_dll && !(flags & VXP_REWRITE)) {
        WCHAR what[400];
        if (upx_lacks(&j, TRUE, what, 400)) {
            header(&j);
            vxlog(&lg, L"  packed; what it unpacks needs VistaExt (%s)", what);
            j.changed = TRUE;
        }
    }
    if (newer) {
        const WORD *ss = (const WORD *)(d + p.opt + 48);
        header(&j);
        vxlog(&lg, L"  its header asks for Windows %u.%u", ss[0], ss[1]);
    }
    if (st) st->unsupported += j.unsupported;
    if (flags & VXP_DRYRUN) ret = j.changed || newer;
    else if (flags & VXP_REWRITE) ret = !j.changed && !newer ? 0 : rewrite(&j, &d, size, newer) ? 1 : -1;
    else if (!is_dll && (j.changed || newer || (flags & (VXP_FORCE | VXP_REGALL)))) ret = set_up(&j, flags, newer);
    if (!ret && !(flags & VXP_QUIET) && !j.unsupported) vxlog(&lg, L"  nothing to change");
    if (st && ret) { if (ret < 0) st->failed++; else st->patched++; }
    release_file(d);
    return ret;
}
