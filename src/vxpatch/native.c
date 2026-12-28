/* native.c - does a program run on this Windows by itself?
 *
 * What Windows' loader needs before the program's first instruction: its
 * header must accept this Windows, and every function imported (not
 * delay-loaded) by it and by the DLLs it loads at start must exist - in
 * Windows' DLLs, through Windows' API sets, or in the program's own DLLs
 * (checked the same way). VistaExt's own files do not count: the question is
 * how the program fares without VistaExt. Where the loader would take a DLL
 * from somewhere this cannot see (side-by-side assemblies, PATH), the
 * program is given the benefit of the doubt. A file that an
 * earlier version changed is judged by its original (.vxorig). */
#include "patch_int.h"

#include "../common/companions.h"
#include "../common/runtimes.h"
#include "../common/lzma.h"
#include "../common/inflate.h"

static BOOL runs_natively(const WCHAR *exe, WCHAR *why, SIZE_T cch);

typedef struct {
    WCHAR appdir[MAX_PATH];
    WCHAR (*seen)[MAX_PATH];
    int nseen;
    int cap;
    int depth;
} natctx;

static BOOL is_absent_newdll(const char *dll)
{
    static const char *const newdlls[] = {
#define VX_NEWDLL(d, priv) #d ".dll",
        VX_NEWDLLS
#undef VX_NEWDLL
    };
    unsigned i;
    for (i = 0; i < sizeof(newdlls) / sizeof(newdlls[0]); i++)
        if (!vx_stricmp(dll, newdlls[i])) return TRUE;
    return FALSE;
}

/* Microsoft's runtime DLL <orig>, and VistaExt's copy of it is in <sysdir>
 * (vxctl runtimes, Vista only)? */
static BOOL rt_copy_there(const WCHAR *sysdir, const char *orig)
{
#ifdef VX_RTDLLS
    static const struct { const char *orig, *priv; } rt[] = {
#define VX_RTDLL(dll, priv, x64only) { #dll ".dll", #priv ".dll" },
        VX_RTDLLS
#undef VX_RTDLL
    };
    WCHAR cp[MAX_PATH];
    unsigned i;
    for (i = 0; i < sizeof(rt) / sizeof(rt[0]); i++) {
        if (vx_stricmp(orig, rt[i].orig)) continue;
        join(cp, sysdir, rt[i].priv);
        return file_exists(cp);
    }
#else
    (void)sysdir; (void)orig;
#endif
    return FALSE;
}

/* the file version's major.minor of a DLL as one number (14.40: 0x000E0028);
 * 0: none found */
static DWORD file_version_ms(const WCHAR *path)
{
    DWORD size, i, ms = 0;
    BYTE *d = read_file(path, &size);
    if (!d) return 0;
    for (i = 0; i + 52 <= size; i += 4)
        if (*(const DWORD *)(d + i) == 0xFEEF04BD) { ms = *(const DWORD *)(d + i + 8); break; }
    release_file(d);
    return ms;
}

/* Linked by Visual C++ 14.40 (Visual Studio 17.10) or newer and using its
 * C++ library: from 14.40 on, std::mutex and friends need msvcp140.dll 14.40
 * or newer, and with an older one a program can crash in them (Microsoft's
 * STL changelog). The linker's version is in the optional header. */
static BOOL wants_newer_msvcp(const BYTE *image, const pe *p)
{
    DWORD o, size = p->size;
    if (image[p->opt + 2] != 14 || image[p->opt + 3] < 40) return FALSE;
    o = p->ndir > 1 && p->dir[1].VirtualAddress ? rva2off((pe *)p, p->dir[1].VirtualAddress) : 0;
    while (o && o + sizeof(IMAGE_IMPORT_DESCRIPTOR) <= size) {
        const IMAGE_IMPORT_DESCRIPTOR *id = (const void *)(image + o);
        const char *dll;
        o += sizeof(*id);
        if (!id->Name) break;
        if ((dll = pe_str((pe *)p, id->Name)) && !vx_stricmp(dll, "msvcp140.dll")) return TRUE;
    }
    return FALSE;
}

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

/* A program packed with UPX (Rufus): its import table has only what unpacks it, the real list is inside the packed
 * data. TRUE: that one names a function this Windows lacks
 * (helped: and VistaExt has it). Only LZMA is read (method 14); of the others, and of damaged
 * ones, nothing can be told. Written from what two packed programs contain:
 *   "UPX!", version, format, method, level, 4 x DWORD: checksums, size unpacked, size packed ...; 32 bytes on, the data
 *   (LZMA's settings in two bytes, no size); unpacked, its last DWORD is the place of the program's own PE header, after
 *   whose sections there is the place of the list: per DLL its name (from the file's import table on) and a DWORD, then
 *   1 "name" 0 | FF number(2) | other(4) ..., 0. */
#define UPX_HEAD 32
__attribute__((noinline)) BOOL upx_lacks(job *j, BOOL helped, WCHAR *why, SIZE_T cch)          /* (native_image calls itself: not on its stack) */
{
    const pe *p = j->p;
    const BYTE *d = p->d;
    DWORD o_imp = p->ndir > 1 && p->dir[1].VirtualAddress ? rva2off(j->p, p->dir[1].VirtualAddress) : 0;
    DWORD i, k, ul, cl, at, n, size = p->size;
    BYTE *in = NULL, *out = NULL;
    BOOL lacks = FALSE, was = j->windows_only;
    if (!o_imp || o_imp >= size) return FALSE;
    j->windows_only = TRUE;
    for (i = 0; ; i++) {
        if (i + UPX_HEAD > size || i > 0x1000) goto done;
        if (d[i] == 'U' && d[i + 1] == 'P' && d[i + 2] == 'X' && d[i + 3] == '!') break;
    }
    vx_memcpy(&ul, d + i + 16, 4);
    vx_memcpy(&cl, d + i + 20, 4);
    i += UPX_HEAD;
    if (d[i - UPX_HEAD + 6] != 14 || cl < 16 || cl > size - i || ul < 64 || ul > 256u << 20) goto done;
    if ((d[i] & 7) > 4 || (d[i + 1] >> 4) > 4 || (d[i + 1] & 15) > 8) goto done;
    if (!(in = xalloc(cl + 3)) || !(out = xalloc(ul + 1))) goto done;
    in[0] = (BYTE)(((d[i] & 7) * 5 + (d[i + 1] >> 4)) * 9 + (d[i + 1] & 15));
    vx_memcpy(in + 1, &ul, 4);                                       /* (a dictionary as large as all of it) */
    vx_memcpy(in + 5, d + i + 2, cl - 2);
    if (vx_lzma(in, cl + 3, out, ul) != ul) goto done;
    out[ul] = 0;                                                     /* (ends every name) */
    vx_memcpy(&at, out + ul - 4, 4);
    if (at > ul - 32 || (out[at] != 'P' || out[at + 1] != 'E' || out[at + 2] || out[at + 3])) goto done;
    n = out[at + 6] | out[at + 7] << 8;
    if (n > 96 || ul - at < (p->is64 ? 0x108 : 0xF8) + 40 * n + 4) goto done;
    vx_memcpy(&at, out + at + (p->is64 ? 0x108 : 0xF8) + 40 * n, 4);
    while (!lacks && at < ul && ul - at >= 8) {
        const char *dll;
        expset *e;
        BOOL gone, of_windows;
        vx_memcpy(&k, out + at, 4);
        at += 8;
        if (!k || k >= size - o_imp) break;
        dll = (const char *)d + o_imp + k;
        for (n = 0; n < size - o_imp - k && n < 100 && dll[n]; n++) ;
        if (!n || n >= size - o_imp - k || n >= 100) break;
        e = locate(j, dll);
        of_windows = e && (in_windows_dir(e->path) || !vx_wcsnicmp(e->path, j->sysdir, vx_wcslen(j->sysdir)));
        gone = !e && (is_absent_newdll(dll) || rt_copy_there(j->sysdir, dll));
        while (at < ul && out[at]) {
            const char *name = (const char *)out + at + 1;
            if (out[at] != 1) { at += out[at] == 0xFF ? 3 : 5; continue; }
            at += 2 + (DWORD)vx_strlen(name);
            /* (the program's own DLLs, and those found nowhere: as above, not a gap of this Windows) */
            if (gone || (of_windows && !resolves(j, dll, name, 0))) {
                if (helped) {
                    BOOL has = where_from(j, dll, name) == FROM_VISTAEXT;
                    j->windows_only = TRUE;                         /* (where_from leaves it off) */
                    if (!has) continue;
                }
                why_missing(why, cch, j->path, dll, name, 0);
                lacks = TRUE;
                break;
            }
        }
        at++;
    }
done:
    j->windows_only = was;
    if (in) HeapFree(GetProcessHeap(), 0, in);
    if (out) HeapFree(GetProcessHeap(), 0, out);
    return lacks;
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
    if (nc->depth >= 64) return TRUE;                            /* (cannot tell: each level takes about 4 KB of stack) */
    for (k = 0; k < nc->nseen; k++) if (!vx_wcsicmp(nc->seen[k], path)) return TRUE;
    if (nc->nseen >= nc->cap) {
        int newcap = nc->cap ? nc->cap * 2 : 128;
        WCHAR (*ns)[MAX_PATH];
        if (newcap > 1024) return TRUE;
        ns = HeapReAlloc(GetProcessHeap(), 0, nc->seen, (SIZE_T)newcap * sizeof(*nc->seen));
        if (!ns) return TRUE;
        nc->seen = ns;
        nc->cap = newcap;
    }
    vx_wcscpyn(nc->seen[nc->nseen++], path, MAX_PATH);
    backup_name(path, src);
    if (!file_exists(src)) vx_wcscpyn(src, path, MAX_PATH + 8);
    if (!(d = read_file(src, &size))) return TRUE;               /* cannot tell */
    if (!pe_open(&p, d, size)) { release_file(d); return TRUE; }
    if (top) {
        const WORD *ss = (const WORD *)(d + p.opt + 48);
        if (too_new(&p)) {
            say_why(why, cch, L"%s: its header asks for Windows %u.%u", file_part(path), ss[0], ss[1]);
            release_file(d);
            return FALSE;
        }
    }
    sys_dir(p.is64, sysdir);
    vx_memset(&j, 0, sizeof(j));
    j.p = &p; j.log = &lg; j.sysdir = sysdir; j.appdir = nc->appdir; j.path = path; j.windows_only = TRUE;
    if (wants_newer_msvcp(d, &p) && rt_copy_there(sysdir, "msvcp140.dll")) {
        WCHAR ap[MAX_PATH], sp[MAX_PATH];
        DWORD v;
        join(ap, nc->appdir, "msvcp140.dll");
        join(sp, sysdir, "msvcp140.dll");
        if (!file_exists(ap) && (v = file_version_ms(sp)) && v < 0x000E0028) {
            say_why(why, cch, L"%s was built for Visual C++ 14.40 or newer; this Windows has an older one (%u.%u)",
                    file_part(path), HIWORD(v), LOWORD(v));
            release_file(d);
            return FALSE;
        }
    }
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
            nc->depth++;
            ok = native_image(ap, FALSE, nc, why, cch);
            nc->depth--;
            if (!ok) break;
            /* A name its own DLL lacks is no gap of this Windows, and
             * VistaExt has nothing for it (the program's files do not match:
             * an update half done, Steam's tier0_s.dll on a real PC). Only
             * an API set of its own (app-local copies of the C runtime's)
             * is answered by VistaExt. */
            if (!is_apiset(dll)) continue;
            n = thunk_names(&p, thunk, g_names, MAXNAMES, &ord);
            for (i = 0; i < n; i++)
                if (lookup(e, g_names[i]) < 0) { why_missing(why, cch, path, dll, g_names[i], 0); ok = FALSE; break; }
            continue;
        }
        n = thunk_names(&p, thunk, g_names, MAXNAMES, &ord);
        if (!e) {
            if (!is_apiset(dll)) {
                if ((is_absent_newdll(dll) || rt_copy_there(sysdir, dll)) && n) {
                    why_missing(why, cch, path, dll, g_names[0], n - 1);
                    ok = FALSE;
                    break;
                }
                continue;          /* side-by-side, PATH...: cannot tell */
            }
            for (i = 0; i < n; i++)
                if (!windows_apiset_has(sysdir, dll, g_names[i])) { why_missing(why, cch, path, dll, g_names[i], n - i - 1); ok = FALSE; break; }
            continue;          /* (-1, cannot tell: given the benefit of the doubt) */
        }
        for (i = 0; i < n; i++)
            if (!resolves(&j, dll, g_names[i], 0)) { why_missing(why, cch, path, dll, g_names[i], n - i - 1); ok = FALSE; break; }
    }
    if (ok) ok = !upx_lacks(&j, FALSE, why, cch);
    release_file(d);
    return ok;
}

/* The DLL names written in a file (ASCII or UTF-16): each ".dll" with the
 * name characters before it. One pass over the file. */
int named_in(const BYTE *d, DWORD size, WCHAR (*out)[64])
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
__attribute__((noinline)) static BOOL named_dlls_native(const WCHAR *exe, natctx *nc, WCHAR *why, SIZE_T cch)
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

/* A runtime the program brings along, two steps away: the .exe loads the first DLL (its name is in it),
 * and that one the engine, by a path it puts together itself. Without what the engine needs nothing runs. */
__attribute__((noinline)) static BOOL runtime_native(const WCHAR *exe, natctx *nc, WCHAR *why, SIZE_T cch)
{
    static const struct { const char *first; const char *engine; } rt[] = {
        { "hostfxr.dll", "coreclr.dll" },               /* .NET, self-contained (hostpolicy.dll in between) */
        { "jli.dll", "server\\jvm.dll" },                /* Java */
        { "jli.dll", "client\\jvm.dll" },
    };
    static WCHAR names[NAMED_MAX][64];
    WCHAR engine[MAX_PATH], w[400], first[64];
    unsigned i;
    int n = -1, k;
    for (i = 0; i < sizeof(rt) / sizeof(rt[0]); i++) {
        join(engine, nc->appdir, rt[i].first);
        if (!file_exists(engine)) continue;
        join(engine, nc->appdir, rt[i].engine);
        if (!file_exists(engine)) continue;
        if (n < 0) {
            DWORD size;
            BYTE *d = read_file(exe, &size);
            if (!d) return TRUE;
            n = named_in(d, size, names);
            release_file(d);
        }
        wsprintfW(first, L"%hs", rt[i].first);
        for (k = 0; k < n && vx_wcsicmp(names[k], first); k++) ;
        if (k == n) continue;                            /* another program in that folder */
        if (native_image(engine, FALSE, nc, w, 400)) continue;
        say_why(why, cch, L"%s starts %s, which cannot load on this Windows (%.200s)", file_part(exe), file_part(engine), w);
        return FALSE;
    }
    return TRUE;
}

/* A program in Python that brings Qt 6 (Anki): the .exe starts Python, whose code loads Qt from the folder of its
 * packages. Qt 6 is made for Windows 10 (its core takes icuuc.dll from there); the .exe and Python itself start
 * on 8 and 8.1, so nothing else tells. The folders are Briefcase's, PyInstaller's and cx_Freeze's. */
__attribute__((noinline)) static BOOL python_qt_native(const WCHAR *exe, natctx *nc, WCHAR *why, SIZE_T cch)
{
    static const WCHAR *const packages[] = { L"app_packages\\", L"_internal\\", L"lib\\", L"" };
    static const WCHAR *const qt[] = { L"PyQt6\\Qt6\\bin\\Qt6Core.dll", L"PySide6\\Qt6Core.dll" };
    static WCHAR names[NAMED_MAX][64];
    WCHAR qtcore[MAX_PATH], path[MAX_PATH], w[400];
    DWORD size;
    BYTE *d;
    int i, n, k;
    BOOL python = FALSE;
    for (i = 0; i < (int)(sizeof(packages) / sizeof(packages[0]) * 2); i++) {
        vx_wcscpyn(qtcore, nc->appdir, MAX_PATH);
        vx_wcscatn(qtcore, L"\\", MAX_PATH);
        vx_wcscatn(qtcore, packages[i / 2], MAX_PATH);
        vx_wcscatn(qtcore, qt[i % 2], MAX_PATH);
        if (file_exists(qtcore)) break;
    }
    if (i == (int)(sizeof(packages) / sizeof(packages[0]) * 2)) return TRUE;
    if (!(d = read_file(exe, &size))) return TRUE;
    n = named_in(d, size, names);
    release_file(d);
    for (k = 0; k < n && !python; k++) {                   /* python313.dll, beside it or in _internal */
        if (vx_wcsnicmp(names[k], L"python3", 7)) continue;
        for (i = 0; i < 2 && !python; i++) {
            vx_wcscpyn(path, nc->appdir, MAX_PATH);
            vx_wcscatn(path, i ? L"\\_internal\\" : L"\\", MAX_PATH);
            vx_wcscatn(path, names[k], MAX_PATH);
            python = file_exists(path);
        }
    }
    /* (not python: another program in that folder) */
    if (!python || native_image(qtcore, FALSE, nc, w, 400)) return TRUE;
    say_why(why, cch, L"%s, written in Python, brings Qt6Core.dll, which cannot load on this Windows (%.200s)", file_part(exe), w);
    return FALSE;
}

static BOOL has_bytes(const BYTE *d, DWORD size, const char *what, DWORD len)
{
    DWORD i, k;
    for (i = 0; i + len <= size; i++) {
        if (d[i] != (BYTE)what[0]) continue;
        for (k = 1; k < len && d[i + k] == (BYTE)what[k]; k++) ;
        if (k == len) return TRUE;
    }
    return FALSE;
}

/* A program in Go: its runtime looks up bcryptprimitives.dll!ProcessPrng before anything else (since Go 1.22,
 * runtime/os_windows.go loadOptionalSyscalls) and ends the program when it is not there. Vista has no such DLL,
 * Windows 7's lacks the function. Go marks its programs at the start of the data section (debug/buildinfo:
 * within its first 64 KB, at a multiple of 16), so other programs cost one look there. */
__attribute__((noinline)) static BOOL go_native(const WCHAR *exe, WCHAR *why, SIZE_T cch)
{
    static const char mark[] = "\xff Go buildinf:", need[] = "ProcessPrng";
    WCHAR sysdir[MAX_PATH], dll[MAX_PATH];
    DWORD size, i, o, end;
    BOOL go = FALSE, ok = TRUE;
    expset *e;
    pe p;
    BYTE *d = read_file(exe, &size);
    if (!d) return TRUE;
    if (pe_open(&p, d, size)) {
        for (i = 0; i < p.nsec && !go; i++) {
            const IMAGE_SECTION_HEADER *s = &p.sec[i];
            if (!(s->Characteristics & IMAGE_SCN_MEM_WRITE) || (s->Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
            o = s->PointerToRawData;
            if (o >= size) continue;
            end = s->SizeOfRawData < size - o ? o + s->SizeOfRawData : size;
            if (end - o > 0x10000) end = o + 0x10000;
            for (; o + 16 <= end && !go; o += 16) go = has_bytes(d + o, sizeof(mark) - 1, mark, sizeof(mark) - 1);
        }
        if (go && has_bytes(d, size, need, sizeof(need) - 1)) {
            sys_dir(p.is64, sysdir);
            join(dll, sysdir, "bcryptprimitives.dll");
            e = file_exists(dll) ? get_exports(dll) : NULL;
            if (!e || !e->found || lookup(e, need) < 0) {
                say_why(why, cch, L"%s, written in Go, asks for bcryptprimitives.dll!ProcessPrng when it starts", file_part(exe));
                ok = FALSE;
            }
        }
    }
    release_file(d);
    return ok;
}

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
    nc.cap = 128;
    if (!(nc.seen = xalloc((SIZE_T)nc.cap * sizeof(*nc.seen)))) return TRUE;
    vx_wcscpyn(nc.appdir, exe, MAX_PATH);
    n = vx_wcslen(nc.appdir);
    while (n && nc.appdir[n - 1] != '\\') n--;
    nc.appdir[n ? n - 1 : 0] = 0;
    r = native_image(exe, TRUE, &nc, why, cch);
    if (r) r = named_dlls_native(exe, &nc, why, cch);
    if (r) r = runtime_native(exe, &nc, why, cch);
    if (r) r = python_qt_native(exe, &nc, why, cch);
    if (r) r = go_native(exe, why, cch);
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

/* Such a sentence in d; <older>: one that asks for Windows 7 or 8 counts too, where this Windows is older than that. */
static BOOL sentence(const BYTE *d, DWORD end, BOOL older, WCHAR *text, SIZE_T cch)
{
    static const char win[] = "Windows ";
    static const char *const need[] = { "requir", "needs ", "minimum", NULL };
    static const char *const later[] = { "or later", "or newer", "or higher", "or above", "and above", "or greater", "at least", NULL };
    DWORD i;
    for (i = 0; i + 40 < end; i++) {
        char t[128];
        DWORD step, k, a, n = 0;
        BYTE c;
        if (d[i] != 'W' || (d[i + 1] != 'i' && (d[i + 1] || d[i + 2] != 'i'))) continue;
        step = d[i + 1] ? 1 : 2;
        for (k = 0; k < sizeof(win) - 1 && d[i + k * step] == (BYTE)win[k] && (step == 1 || !d[i + k * step + 1]); k++) ;
        if (k < sizeof(win) - 1) continue;
        c = d[i + k * step];
        if (!(c == '1' && (d[i + (k + 1) * step] == '0' || d[i + (k + 1) * step] == '1')) &&
            !(older && ((c == '7' && VX_OS < 601) || (c == '8' && (VX_OS < 602 || (VX_KUSER_NT_MINOR == 2 && d[i + (k + 1) * step] == '.')))))) continue;
        /* the sentence: from up to 60 characters before it, to 60 after */
#define CH(at) ((at) + step <= end && d[at] >= 0x20 && d[at] < 0x7f && (step == 1 || !d[(at) + 1]))
        for (a = i, k = 0; k < 60 && a >= step && CH(a - step); k++) a -= step;
        for (; n < 120 && CH(a); a += step) t[n++] = (char)d[a];
#undef CH
        t[n] = 0;
        if (!around_has(t, need) || !around_has(t, later)) continue;
        /* a remark in brackets is about a part only ("Disable the path length limit (requires Windows 10 1607 or later)") */
        for (n = k; n && t[n - 1] != '(' && t[n - 1] != ')'; n--) ;
        if (n && t[n - 1] == '(') continue;
        if (text) for (k = 0; k + 1 < cch && (text[k] = (WCHAR)(BYTE)t[k]); k++) text[k + 1] = 0;
        return TRUE;
    }
    return FALSE;
}

/* An Electron installer's own refusal without a number (Signal's on 7 and 8: "no longer works on this computer. To use
 * Signal Desktop again, update your computer's version of Windows"): d, UTF-16 */
static BOOL other_refusal(const BYTE *d, DWORD end, WCHAR *text, SIZE_T cch)
{
    static const char what[] = "version of Windows";
    static const char *const no[] = { "no longer", "not supported", "not support ", "does not work", "newer version", NULL };
    DWORD i, k, a, n;
    char t[260];
    for (i = 0; i + 2 * sizeof(what) < end; i++) {
        if (d[i] != 'v') continue;
        for (k = 0; k < sizeof(what) - 1 && d[i + 2 * k] == (BYTE)what[k] && !d[i + 2 * k + 1]; k++) ;
        if (k < sizeof(what) - 1) continue;
        for (a = i, k = 0; k < 170 && a >= 2 && (d[a - 2] || d[a - 1]); k++) a -= 2;       /* (from the text's start on) */
        for (n = 0; n < sizeof(t) - 1 && a + 2 <= end && (d[a] || d[a + 1]); a += 2) t[n++] = d[a + 1] || d[a] < 0x20 || d[a] > 0x7E ? ' ' : (char)d[a];
        t[n] = 0;
        if (!around_has(t, no)) continue;
        if (text) for (k = 0; k + 1 < cch && (text[k] = (WCHAR)(BYTE)t[k]); k++) text[k + 1] = 0;
        return TRUE;
    }
    return FALSE;
}

/* An installer made with NSIS has its script, with all it can say, behind the program: a header at a multiple of 512
 * (its Source/exehead/fileform.h: flags, "NullsoftInst", the script's size), then the script, packed with Deflate or
 * LZMA, then the files; or script and files packed as one, with LZMA (qBittorrent's, and most of small projects).
 * electron-builder's installers (opencode, Signal, Obsidian, Notion and most Electron programs: a 7-Zip archive
 * lies among their files as it is) say "Windows 7 and above is required", or 10, and end. The programs in them do run
 * with VistaExt. In other installers a sentence about Windows 7 may be about a part of the program only. */
static BOOL nsis_sentence(const BYTE *d, DWORD size, DWORD end, WCHAR *text, SIZE_T cch)
{
    static const char mark[] = "\xef\xbe\xad\xdeNullsoftInst";
    static const BYTE zip7[] = { '7', 'z', 0xBC, 0xAF, 0x27, 0x1C };
    DWORD at, k, n, left, len, files;
    BOOL electron = FALSE, yes = FALSE;
    BYTE *script;
#define D4(p) (*(const DWORD UNALIGNED *)(d + (p)))
    end = (end + 511) & ~511u;
    for (at = end; at < size && size - at >= 64 && at - end < 1u << 20; at += 512) {
        for (k = 0; k < sizeof(mark) - 1 && d[at + 4 + k] == (BYTE)mark[k]; k++) ;
        if (k == sizeof(mark) - 1) break;
    }
    if (at >= size || size - at < 64 || at - end >= 1u << 20) return FALSE;
#define IS_LZMA(p) ((p)[0] == 0x5D && !(p)[1] && !(p)[2] && !(p)[5])       /* (NSIS' only settings) */
    len = D4(at + 20);
    k = at + 28;
    if (d[k] <= 1 && IS_LZMA(d + k + 1)) k++;                                 /* (a filter for programs' code: not for the script) */
    if (IS_LZMA(d + k)) {
        if (len < 64 || len > 8u << 20 || !(script = xalloc(len + 4))) return FALSE;
        n = vx_lzma(d + k, size - k, script, len + 4);
        yes = n > 4 && *(DWORD *)script == len && sentence(script + 4, n - 4, FALSE, text, cch);
        xfree(script);
        return yes;
    }
    n = D4(at + 28);
    at += 32;
    left = size - at;
    if (len < 64 || len > 8u << 20 || (n & 0x7FFFFFFF) > left) return FALSE;
    files = at + (n & 0x7FFFFFFF);
    for (k = 0; k < 64 && files < size && size - files >= 10 && !electron; k++) {      /* each file: its size, then what it is */
        DWORD f = D4(files) & 0x7FFFFFFF;
        electron = has_bytes(d + files + 4, sizeof(zip7), (const char *)zip7, sizeof(zip7));
        if (f > size - files - 4) break;
        files += 4 + f;
    }
    if (!(n >> 31)) return n == len && (sentence(d + at, len, electron, text, cch) || (electron && other_refusal(d + at, len, text, cch)));
    if (!(script = xalloc(len))) return FALSE;
    yes = ((n & 0x7FFFFFFF) > 10 && IS_LZMA(d + at) ? vx_lzma(d + at, n & 0x7FFFFFFF, script, len) == len : vx_inflate_memory(d + at, n & 0x7FFFFFFF, script, len)) &&
          (sentence(script, len, electron, text, cch) || (electron && other_refusal(script, len, text, cch)));
    xfree(script);
    return yes;
#undef IS_LZMA
#undef D4
}

/* A bundle made with WiX (Burn): its own part, a cabinet, holds what it checks and says (Python 3.12's: "Windows 8.1 or
 * later is required to continue installation"). Run without questions such a setup says it in its log only. */
static BOOL burn_sentence(const BYTE *d, DWORD size, const pe *p, WCHAR *text, SIZE_T cch)
{
    DWORD i, at, first, blocks, n, len = 4u << 20;
    BYTE *own;
    BOOL yes;
#define D4(q) (*(const DWORD UNALIGNED *)(d + (q)))
#define D2(q) (*(const USHORT UNALIGNED *)(d + (q)))
    for (i = 0; i < p->nsec && !has_bytes(p->sec[i].Name, 8, ".wixburn", 8); i++) ;
    if (i == p->nsec) return FALSE;
    at = p->sec[i].PointerToRawData;
    if (at > size || size - at < 32 || D4(at) != 0x00F14300) return FALSE;
    at = D4(at + 24);                                       /* (the end of the program, where the cabinet is) */
    if (at > size || size - at < 44 || D4(at) != 0x4643534D /* "MSCF" */ || (D2(at + 30) & 7)) return FALSE;
    n = D4(at + 8);
    if (n > size - at) n = size - at;
    first = D4(at + 36);
    blocks = D2(at + 40);
    if (!D2(at + 26) || (D2(at + 42) & 15) != 1 /* MSZIP */ || first >= n || !(own = xalloc(len))) return FALSE;
#undef D4
#undef D2
    n = vx_inflate_cabinet(d + at + first, n - first, blocks, own, len);
    yes = sentence(own, n, TRUE, text, cch);
    xfree(own);
    return yes;
}

/* An installer made with Inno Setup (GIMP's, VS Code's): the oldest Windows it takes is a number in its header, and all it
 * says of it is "This program does not support the version of Windows your computer is running". Seen in installers of
 * 6.4, 6.5 and 6.7: a table in the program (a resource) says where the header is; there 64 bytes with Inno Setup's name
 * and version (from 6.5 on, how it is encrypted), a checksum, the size (4 bytes; 8 since 6.7), 1 for "packed", and pieces
 * of 4096 bytes, each after its checksum: one LZMA stream. Unpacked: texts, how many files, icons ... there are, the oldest
 * Windows (0, build, minor, major, service pack) and the one it no longer takes (zeros). The numbers before it can look
 * the same (6 icons, no others), so the highest one within them counts. */
static BOOL inno_version(const BYTE *d, DWORD size, DWORD end, WCHAR *text, SIZE_T cch)
{
    static const BYTE table[] = { 'r', 'D', 'l', 'P', 't', 'S', 0xCD, 0xE6, 0xD7, 0x7B, 0x0B, 0x2A };
    DWORD i, k, at, left, n = 0, got, most = 4u << 20, need = 0, first = 0, build = 0;
    DWORD here = VX_OS == 602 && VX_KUSER_NT_MAJOR == 6 && VX_KUSER_NT_MINOR == 3 ? 0x603 : (VX_OS / 100) << 8 | (VX_OS % 100);
    BYTE *in, *out;
#define D4(q) (*(const DWORD UNALIGNED *)(d + (q)))
    for (i = 0; ; i++) {
        if (i + 64 > end) return FALSE;
        if (d[i] == 'r' && has_bytes(d + i, sizeof(table), (const char *)table, sizeof(table))) break;
    }
    at = D4(i + 12) == 1 ? D4(i + 32) : D4(i + 12) == 2 && !D4(i + 44) ? D4(i + 40) : 0;
    if (!at || at >= size || size - at < 256 || !has_bytes(d + at, 23, "Inno Setup Setup Data (", 23)) return FALSE;
    for (i = at + 64; i < at + 160; i++)                     /* 1, a checksum, LZMA's settings and its first byte, which is 0 */
        if (d[i] == 1 && d[i + 5] == 0x5D && !d[i + 6] && !d[i + 7] && !d[i + 10]) break;
    if (i == at + 160) return FALSE;
    left = D4(i - 4) ? D4(i - 4) : D4(i - 8);
    i++;
    if (left > size - i) left = size - i;                    /* (cut off: what there is) */
    if (left > most) left = most;
    if (!(in = xalloc(left + 1))) return FALSE;
    for (; left > 4; left -= k + 4, i += k + 4, n += k) {
        k = left - 4 < 4096 ? left - 4 : 4096;
        vx_memcpy(in + n, d + i + 4, k);
    }
#undef D4
    out = n > 16 ? xalloc(most) : NULL;
    got = out ? vx_lzma(in, n, out, most) : 0;
    xfree(in);
    for (i = 0; i + 20 <= got && (!first || i < first + 80); i++) {
        const BYTE *v = out + i;                             /* v[4..7]: build, minor, major */
        if ((v[7] != 5 && v[7] != 6 && v[7] != 10) || v[6] > 3 || v[0] || v[1] || v[2] || v[3]) continue;
        for (k = 10; k < 20 && !v[k]; k++) ;
        if (k < 20) continue;
        if (!first) first = i + 1;
        if (((DWORD)v[7] << 8 | v[6]) > need) { need = (DWORD)v[7] << 8 | v[6]; build = v[4] | v[5] << 8; }
    }
    if (out) xfree(out);
    if (need <= here) return FALSE;
    if (text && cch) {
        WCHAR t[80];
        wsprintfW(t, L"its header asks for Windows %u.%u.%u (Inno Setup)", need >> 8, need & 255, build);
        vx_wcscpyn(text, t, cch);
    }
    return TRUE;
}

BOOL vxp_asks_for_ten(const WCHAR *exe, WCHAR *text, SIZE_T cch)
{
    DWORD size, end = 0, i;
    BYTE *d = read_file(exe, &size);
    pe p;
    BOOL yes;
    if (text && cch) text[0] = 0;
    if (!d) return FALSE;
    if (pe_open(&p, d, size)) {
        IMAGE_SECTION_HEADER *s = p.sec;
        for (i = 0; i < p.nsec; i++)
            if (s[i].PointerToRawData < size && s[i].SizeOfRawData <= size - s[i].PointerToRawData &&
                s[i].PointerToRawData + s[i].SizeOfRawData > end) end = s[i].PointerToRawData + s[i].SizeOfRawData;
    }
    yes = sentence(d, end > 32u << 20 ? 32u << 20 : end, FALSE, text, cch) || (end && (nsis_sentence(d, size, end, text, cch) || inno_version(d, size, end, text, cch) || burn_sentence(d, size, &p, text, cch)));
    release_file(d);
    return yes;
}

/* Google's updater Omaha, which Brave and others use as their online setup
 * ("metainstaller": BraveBrowserSetup.exe; its tag reader's mark "Gact2.0Omaha"
 * is in each). It runs on Vista and 7, unpacks its updater and asks the
 * vendor's server for the program, telling it this Windows' version. A server
 * that has nothing for this Windows answers "no update" and the setup ends
 * with 0x80040809 (GOOPDATE_E_NO_UPDATE_RESPONSE, Omaha's error.h; Brave's on
 * a real Windows 7 PC, 2026-12-11) without a message VistaExt could read. */
BOOL vxp_omaha_setup(const WCHAR *exe)
{
    static const char mark[] = "Gact2.0Omaha";
    DWORD size, i, end;
    BYTE *d = read_file(exe, &size);
    BOOL yes = FALSE;
    if (!d) return FALSE;
    end = size < (8u << 20) ? size : (8u << 20);
    for (i = 0; i + sizeof(mark) - 1 <= end && !yes; i++) {
        DWORD k = 0;
        while (k < sizeof(mark) - 1 && d[i + k] == (BYTE)mark[k]) k++;
        yes = k == sizeof(mark) - 1;
    }
    release_file(d);
    return yes;
}

/* Mozilla's installers (Firefox, Thunderbird; online and full): 7-Zip's self-extractor with their name in its
 * title. What they carry is compressed, so vxp_asks_for_ten finds no words in them; started on Vista, 7 or 8 they
 * only say "requires Microsoft Windows 10 or newer" (Firefox 162, 2026-12-26). */
BOOL vxp_mozilla_setup(const WCHAR *exe)
{
    static const char mark[] = ";!@Install@!UTF-8!";
    static const char *const names[] = { "Mozilla ", "Firefox", "Thunderbird", NULL };
    DWORD size, i, end;
    BYTE *d = read_file(exe, &size);
    BOOL yes = FALSE;
    if (!d) return FALSE;
    end = size < (2u << 20) ? size : (2u << 20);
    for (i = 0; i + sizeof(mark) - 1 <= end; i++) {
        char t[128];
        DWORD k = 0, n = 0;
        while (k < sizeof(mark) - 1 && d[i + k] == (BYTE)mark[k]) k++;
        if (k < sizeof(mark) - 1) continue;
        for (k += i; k < size && n < sizeof(t) - 1 && d[k] != ';' && d[k]; k++) t[n++] = (char)d[k];
        t[n] = 0;
        yes = around_has(t, names);
        break;
    }
    release_file(d);
    return yes;
}
