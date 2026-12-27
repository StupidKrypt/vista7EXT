/* imports.c - the import names of the program and its DLLs, changed in memory.
 * See vxload.c for what goes where. */
#include "vxload_int.h"
#include "../common/companions.h"
#include "../common/runtimes.h"

/* the INT of an import: names imported (NULL entry = by number) */
typedef struct {
    const BYTE *base;
    DWORD rva;
    DWORD img_sz;
    BOOL is64;
    BOOL is_va;
    ULONG_PTR va_base;
} thunks;

static BOOL thunk_at(const thunks *t, DWORD i, const char **name)
{
    DWORD step = t->is64 ? 8 : 4;
    ULONGLONG v;
    if (i > (t->img_sz - t->rva) / step - 1) return FALSE;
    if (t->is64) v = ((const ULONGLONG *)(t->base + t->rva))[i];
    else v = ((const DWORD *)(t->base + t->rva))[i];
    if (!v) return FALSE;
    if (t->is64 ? (v >> 63) : (v >> 31)) {
        *name = NULL;
    } else {
        DWORD hrva;
        if (t->is_va) {
            if (v < t->va_base || v - t->va_base + 3 > t->img_sz) return FALSE;
            hrva = (DWORD)(v - t->va_base);
        } else {
            if (v + 3 > t->img_sz) return FALSE;
            hrva = (DWORD)v;
        }
        *name = (const char *)(t->base + hrva + 2);
    }
    return TRUE;
}

/* "api-..." and "ext-...": an API set's name */
BOOL is_apiset(const char *dll)
{
    return (lc(dll[0]) == 'a' && lc(dll[1]) == 'p' && lc(dll[2]) == 'i' && dll[3] == '-') ||
           (lc(dll[0]) == 'e' && lc(dll[1]) == 'x' && lc(dll[2]) == 't' && dll[3] == '-');
}

static const char g_api[] = "vxapi.dll";       /* (names are written over: no set has a shorter one) */

/* Does vxapi.dll have all of it (but for what nobody has: lacking.c)? Also asked for sets of newer Windows that
 * VistaExt has no name for: what counts is that each function is there. The C
 * runtime's sets (api-ms-win-crt-*) belong to Microsoft's own update. */
static BOOL apiset_there(const char *dll, const thunks *t)
{
    static const char crt[] = "api-ms-win-crt-";
    const char *nm;
    DWORD k;
    for (k = 0; crt[k] && lc(dll[k]) == crt[k]; k++) ;
    if (!crt[k] || slen(dll) < sizeof(g_api) - 1 || !api_open()) return FALSE;
    for (k = 0; thunk_at(t, k, &nm); k++)
        if (!nm || (!api_has(nm) && !lacks(dll, nm))) return FALSE;              /* by number, or missing: left as it is */
    return TRUE;
}

/* ---- rewriting one image's import names ---------------------------------- */
static const struct { const char *from, *to; int ordinals; } g_map[] = {
#define VX_COMPANION(dll, comp, numbers) { #dll ".dll", #comp ".dll", numbers },
    VX_COMPANIONS
#undef VX_COMPANION
};

/* DLLs Windows lacks, VistaExt's under its own names; state: 0 not yet
 * looked at, 1 VistaExt's copy is used, 2 Windows has the DLL itself */
static struct { const char *from, *to; int state, empty; } g_new[] = {
#define VX_NEWDLL(dll, priv) { #dll ".dll", #priv ".dll", 0, 0 },
    VX_NEWDLLS
#undef VX_NEWDLL
};

/* does <dir (count characters)><name> exist? dir: a Win32 path with its "\" */
static BOOL file_in(const WCHAR *dir, SIZE_T count, const char *name)
{
    static const WCHAR local[] = L"\\??\\", share[] = L"\\??\\UNC\\";
    const WCHAR *pre = local;
    WCHAR path[MAX_PATH + 128];
    UNICODE_STRING us;
    OBJECT_ATTRIBUTES oa;
    FILE_BASIC_INFORMATION fbi;
    SIZE_T n = 0, i;
    if (count > MAX_PATH || slen(name) > 100) return FALSE;
    if (count > 2 && dir[0] == '\\' && dir[1] == '\\') { pre = share; dir += 2; count -= 2; }      /* \\server\share\... */
    for (i = 0; pre[i]; i++) path[n++] = pre[i];
    for (i = 0; i < count; i++) path[n++] = dir[i];
    for (i = 0; name[i]; i++) path[n++] = (unsigned char)name[i];
    ustr(&us, path, n);
    InitializeObjectAttributes(&oa, &us, OBJ_CASE_INSENSITIVE, NULL, NULL);
    return NtQueryAttributesFile(&oa, &fbi) >= 0;
}

/* is <dir (count characters, with its "\")> Windows' System32 or SysWOW64 itself? */
static BOOL is_system_dir(const WCHAR *dir, SIZE_T count)
{
    static const WCHAR *const sub[] = { L"\\System32\\", L"\\SysWOW64\\" };
    const WCHAR *root = VX_KUSER_SYSTEM_ROOT;
    SIZE_T r = 0, i, k;
    while (root[r]) r++;
    if (r && root[r - 1] == '\\') r--;
    if (count != r + 10) return FALSE;
    for (i = 0; i < r; i++) if ((dir[i] | 32) != (root[i] | 32)) return FALSE;
    for (k = 0; k < 2; k++) {
        for (i = 0; i < 10 && (dir[r + i] | 32) == (sub[k][i] | 32); i++) ;
        if (i == 10) return TRUE;
    }
    return FALSE;
}

/* the program's own folder: the .exe's (where the loader looks first) */
BOOL in_program_dir(const char *name)
{
    const UNICODE_STRING *img = &NtCurrentTeb()->Peb->ProcessParameters->ImagePathName;
    SIZE_T n = img->Length / sizeof(WCHAR), pre = vx_nt_prefix(img->Buffer, n);
    while (n > pre && img->Buffer[n - 1] != '\\') n--;
    return n > pre && file_in(img->Buffer + pre, n - pre, name);
}

/* A file with the name of one of VistaExt's DLLs in the program's own folder: the loader
 * would take it before System32's, although it never looks there for the DLL the program
 * asked for (kernel32 and the others are KnownDLLs). Anyone can put a file beside a setup in
 * the Downloads folder. Such a name is never written into a program: it runs without that
 * part of VistaExt. */
BOOL planted(const char *name)
{
    static struct { const char *name; BOOL yes; } seen[80];     /* (rewrite(): one at a time) */
    const UNICODE_STRING *img = &NtCurrentTeb()->Peb->ProcessParameters->ImagePathName;
    SIZE_T n = img->Length / sizeof(WCHAR), pre = vx_nt_prefix(img->Buffer, n), i;
    BOOL yes;
    for (i = 0; i < sizeof(seen) / sizeof(seen[0]) && seen[i].name; i++) if (seen[i].name == name) return seen[i].yes;
    while (n > pre && img->Buffer[n - 1] != '\\') n--;
    /* (a folder too long to look into: it may be there) */
    yes = (n - pre > MAX_PATH || in_program_dir(name)) && !is_system_dir(img->Buffer + pre, n - pre);
    if (yes) trace("a file with the name of a VistaExt DLL is in the program's folder: not used", name, NULL);
    if (i < sizeof(seen) / sizeof(seen[0])) { seen[i].yes = yes; seen[i].name = name; }
    return yes;
}

/* System32 (SysWOW64 in a 32-bit process: the redirection applies here too) */
static BOOL in_system32(const char *name)
{
    static const WCHAR sub[] = L"\\System32\\";
    const WCHAR *root = VX_KUSER_SYSTEM_ROOT;
    WCHAR sys[300];
    SIZE_T n = 0, i;
    for (; root[n] && n < 280; n++) sys[n] = root[n];
    for (i = 0; sub[i]; i++) sys[n++] = sub[i];
    return file_in(sys, n, name);
}

/* The program's own <name> may be a copy of newer Windows' file without any code: each of its names only
 * points to another DLL of that Windows (Windows 10's icuuc.dll, to icu.dll: it lies beside Qt 6's DLLs in
 * Audacity 4). Where that one is missing, such a file is as good as none. (Read whole, so only a small
 * one; the real one is 36 KB, a DLL with ICU's code over a megabyte.) */
static BOOL points_nowhere(const char *name)
{
    static xfile x;                                             /* (rewrite(): one at a time) */
    const UNICODE_STRING *img = &NtCurrentTeb()->Peb->ProcessParameters->ImagePathName;
    SIZE_T n = img->Length / sizeof(WCHAR), pre = vx_nt_prefix(img->Buffer, n);
    char other[40];
    BOOL yes;
    while (n > pre && img->Buffer[n - 1] != '\\') n--;
    yes = xfile_open_at(&x, img->Buffer + pre, n - pre, name, 0x40000) && xfile_points_to(&x, other, sizeof(other)) &&
          !ieq(other, name) && !in_system32(other) && !in_program_dir(other);
    xfile_close(&x);
    if (yes) trace("the program's own file only points to a DLL this Windows lacks: not used", name, NULL);
    return yes;
}

static const char *newdll_target(const char *dll)
{
    unsigned m;
    for (m = 0; m < sizeof(g_new) / sizeof(g_new[0]); m++) {
        if (!ieq(dll, g_new[m].from)) continue;
        if (!g_new[m].state) g_new[m].state = in_system32(g_new[m].from) ? 2 : 1;
        if (g_new[m].state == 2) return NULL;
        if (!in_program_dir(g_new[m].from)) return g_new[m].to;
        if (!g_new[m].empty) g_new[m].empty = points_nowhere(g_new[m].from) ? 1 : 2;
        return g_new[m].empty == 1 ? g_new[m].to : NULL;
    }
    return NULL;
}

#ifdef VX_RTDLLS
/* Microsoft's newest runtime, as VistaExt's copies in System32 (vxctl
 * runtimes, Vista only); state as g_new: 0 not yet looked at, 1 the copy is
 * there, 2 it is not */
static struct { const char *from, *to; int state; } g_rt[] = {
#define VX_RTDLL(dll, priv, x64only) { #dll ".dll", #priv ".dll", 0 },
    VX_RTDLLS
#undef VX_RTDLL
};

/* the copy's name for one of Microsoft's runtime DLLs, unless the copy is
 * missing or the program ships its own */
static const char *rtdll_target(const char *dll)
{
    unsigned m;
    for (m = 0; m < sizeof(g_rt) / sizeof(g_rt[0]); m++) {
        if (!ieq(dll, g_rt[m].from)) continue;
        if (!g_rt[m].state) g_rt[m].state = in_system32(g_rt[m].to) ? 1 : 2;
        return g_rt[m].state == 2 || in_program_dir(g_rt[m].from) ? NULL : g_rt[m].to;
    }
    return NULL;
}

/* one of the copies? They import each other by Microsoft's names, and are
 * rewritten like a program's own DLLs, so a process never mixes the copies
 * with the older runtime in System32. */
static WCHAR wlc(WCHAR c) { return c >= 'A' && c <= 'Z' ? (WCHAR)(c + 32) : c; }

BOOL is_rt_copy(const UNICODE_STRING *full)
{
    static const WCHAR *const dirs[] = { L"\\system32\\", L"\\syswow64\\" };
    SIZE_T n, b, i, d;
    unsigned m;
    if (!full || !full->Length) return FALSE;
    n = full->Length / sizeof(WCHAR);
    for (b = n; b && full->Buffer[b - 1] != '\\'; b--) ;
    for (m = 0; m < sizeof(g_rt) / sizeof(g_rt[0]); m++) {
        const char *t = g_rt[m].to;
        for (i = 0; t[i] && b + i < n && wlc(full->Buffer[b + i]) == (WCHAR)(unsigned char)t[i]; i++) ;
        if (t[i] || b + i != n) continue;
        for (d = 0; d < 2; d++) {
            SIZE_T dl = wlen(dirs[d]);
            if (b < dl) continue;
            for (i = 0; i < dl && wlc(full->Buffer[b - dl + i]) == dirs[d][i]; i++) ;
            if (i == dl) return TRUE;
        }
    }
    return FALSE;
}
#else
static const char *rtdll_target(const char *dll) { (void)dll; return NULL; }
BOOL is_rt_copy(const UNICODE_STRING *full) { (void)full; return FALSE; }
#endif

/* the number of an import by number, or 0 */
static DWORD thunk_number(const thunks *t, DWORD i)
{
    if (t->is64) {
        ULONGLONG v = ((const ULONGLONG *)(t->base + t->rva))[i];
        return v >> 63 ? (DWORD)(v & 0xFFFF) : 0;
    } else {
        DWORD v = ((const DWORD *)(t->base + t->rva))[i];
        return v >> 31 ? v & 0xFFFF : 0;
    }
}

/* an added function's number on newer Windows (VX_FEW_NUMBERS)? */
static BOOL few_number(const char *dll, DWORD n)
{
#ifdef VX_FEW_NUMBERS
    static const struct { const char *dll; DWORD n; const char *name; const WCHAR *comp; } few[] = VX_FEW_NUMBERS;
    unsigned i;
    for (i = 0; n && i < sizeof(few) / sizeof(few[0]); i++) if (few[i].n == n && ieq(dll, few[i].dll)) return TRUE;
#endif
    return FALSE;
}

/* does it import one of the functions that a companion with few of them adds? */
static BOOL wants_added(const char *dll, const thunks *t)
{
    static const char *const added[] = VX_FEW_ADDED;
    const char *nm;
    DWORD k;
    unsigned i;
    for (k = 0; thunk_at(t, k, &nm); k++) {
        if (!nm && few_number(dll, thunk_number(t, k))) return TRUE;
        for (i = 0; nm && i < sizeof(added) / sizeof(added[0]); i++) if (ieq(nm, added[i])) return TRUE;
    }
    return FALSE;
}

static const char *new_name(const char *dll, const thunks *t)
{
    unsigned m;
    const char *nm;
    DWORD k;
    for (m = 0; m < sizeof(g_map) / sizeof(g_map[0]); m++) {
        if (!ieq(dll, g_map[m].from)) continue;
        if (!vx_companion_here(g_map[m].ordinals)) return NULL;
        if ((g_map[m].ordinals & VX_FEW) && (!wants_added(dll, t) || in_program_dir(dll))) return NULL;
        if ((g_map[m].ordinals & VX_OWN) && in_program_dir("dxgi.dll") && in_program_dir(dll)) return NULL;
        if (!(g_map[m].ordinals & VX_NUMBERS))
            for (k = 0; thunk_at(t, k, &nm); k++)
                if (!nm && !few_number(dll, thunk_number(t, k))) return NULL;         /* by number: the companion may differ */
        return g_map[m].to;
    }
    if ((nm = rtdll_target(dll))) return nm;
    if ((nm = newdll_target(dll))) return nm;
    return is_apiset(dll) && apiset_there(dll, t) ? g_api : NULL;
}

/* the new name for one import (NULL: leave it) */
static const char *target(const char *dll, const thunks *t)
{
    const char *to = new_name(dll, t);
    return to && !planted(to) ? to : NULL;
}

/* rewrite() changes many small things on the same few pages: each page is
 * made writable once for all of them, and its protection put back when the
 * next page (or the end) comes - two system calls per page instead of two
 * per write. A write that crosses a page boundary goes the plain way (each
 * page keeps exactly its own protection). One rewrite at a
 * time (rewrite). */
static BYTE *g_pk_page;
static ULONG g_pk_old;

static void poke_end(void)
{
    if (g_pk_page) {
        void *p = g_pk_page;
        SIZE_T sz = 4096;
        ULONG x;
        NtProtectVirtualMemory(NtCurrentProcess(), &p, &sz, g_pk_old, &x);
        g_pk_page = NULL;
    }
}

static void poke_batch(void *dst, const void *src, SIZE_T n)
{
    BYTE *pg = (BYTE *)((ULONG_PTR)dst & ~(ULONG_PTR)0xFFF);
    SIZE_T i;
    if (!n) return;
    if ((((ULONG_PTR)dst + n - 1) & ~(ULONG_PTR)0xFFF) != (ULONG_PTR)pg) { poke_end(); poke(dst, src, n); return; }
    if (pg != g_pk_page) {
        void *p = pg;
        SIZE_T sz = 4096;
        poke_end();
        if (NtProtectVirtualMemory(NtCurrentProcess(), &p, &sz, PAGE_EXECUTE_READWRITE, &g_pk_old) < 0) {
            p = pg; sz = 4096;
            if (NtProtectVirtualMemory(NtCurrentProcess(), &p, &sz, PAGE_READWRITE, &g_pk_old) < 0) return;
        }
        g_pk_page = pg;
    }
    for (i = 0; i < n; i++) ((BYTE *)dst)[i] = ((const BYTE *)src)[i];
}

static void rename_import(BYTE *base, DWORD name_rva, const char *to)
{
    char *dll = (char *)(base + name_rva);
    if (slen(to) > slen(dll)) return;
    trace("import", dll, to);
    poke_batch(dll, to, slen(to) + 1);
}

BOOL rva_ok(DWORD img_sz, DWORD rva, DWORD need)
{
    return rva && rva < img_sz && need <= img_sz - rva;
}

/* A library or program with nothing but .NET code: its one import is mscoree.dll, which Windows leaves out. In a 64-bit
 * program the table cannot be read either: Windows makes the header of one "for any processor" a 64-bit one, and the
 * table stays the 32-bit one of the file. (ShareX 21 on 8 and 8.1: what follows the table of Avalonia.HarfBuzz.dll led
 * to a page that is not there. Windows went on after that fault, with rewrite's lock held for good.) */
BOOL only_dotnet(const BYTE *base, const IMAGE_DATA_DIRECTORY *dir, DWORD ndir, DWORD img_sz)
{
    return ndir > 14 && dir[14].Size >= sizeof(IMAGE_COR20_HEADER) && rva_ok(img_sz, dir[14].VirtualAddress, sizeof(IMAGE_COR20_HEADER)) &&
           (((const IMAGE_COR20_HEADER *)(base + dir[14].VirtualAddress))->Flags & COMIMAGE_FLAGS_ILONLY);
}

/* A program's own DLL may pass functions on to a DLL this Windows lacks, by a name in its export table: Neovim's
 * DbgHelp.dll has "dbgcore.MiniDumpWriteDump". It is given VistaExt's there, as in imports. (Copies of Windows' files are
 * what does this, and they are small; a DLL with thousands of functions is not read through at every start.) */
static void rename_forwards(BYTE *base, DWORD img_sz, const IMAGE_DATA_DIRECTORY *dir)
{
    const IMAGE_EXPORT_DIRECTORY *ed = (const void *)(base + dir->VirtualAddress);
    const DWORD *f;
    DWORD i, n;
    if (!rva_ok(img_sz, dir->VirtualAddress, sizeof(*ed)) || dir->Size > img_sz - dir->VirtualAddress) return;
    n = ed->NumberOfFunctions;
    if (!n || n > 1024 || !rva_ok(img_sz, ed->AddressOfFunctions, n * sizeof(DWORD))) return;
    f = (const void *)(base + ed->AddressOfFunctions);
    for (i = 0; i < n; i++) {
        DWORD at = f[i] - dir->VirtualAddress, room = dir->Size - at, k, m;
        char *s = (char *)base + f[i], dll[32];
        const char *to;
        if (at >= dir->Size) continue;                                  /* code */
        for (k = 0; k < room && k < sizeof(dll) - 5 && s[k] && s[k] != '.'; k++) dll[k] = s[k];
        if (k >= room || s[k] != '.') continue;
        dll[k] = '.'; dll[k + 1] = 'd'; dll[k + 2] = dll[k + 3] = 'l'; dll[k + 4] = 0;
        if (!(to = newdll_target(dll)) || planted(to)) continue;
        for (m = k; m < room && s[m]; m++) ;                            /* (its end) */
        if (m >= room || slen(to) - 4 > k) continue;
        trace("passed on", s, to);
        poke_batch(s, to, slen(to) - 4);
        poke_batch(s + slen(to) - 4, s + k, m - k + 1);
    }
}

static void rewrite_image(BYTE *base)
{
    IMAGE_NT_HEADERS *nh = RtlImageNtHeader((HMODULE)base);
    IMAGE_DATA_DIRECTORY *dir = directories(base);
    DWORD img_sz, ndir;
    BOOL is64, changed = FALSE;
    if (!nh || !dir) return;
    is64 = nh->OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC;
    img_sz = is64 ? ((IMAGE_NT_HEADERS64 *)nh)->OptionalHeader.SizeOfImage
                  : ((IMAGE_NT_HEADERS32 *)nh)->OptionalHeader.SizeOfImage;
    ndir = is64 ? ((IMAGE_NT_HEADERS64 *)nh)->OptionalHeader.NumberOfRvaAndSizes
                : ((IMAGE_NT_HEADERS32 *)nh)->OptionalHeader.NumberOfRvaAndSizes;
    if (only_dotnet(base, dir, ndir, img_sz)) return;
    if (ndir > 0) rename_forwards(base, img_sz, &dir[0]);
    if (ndir > 1 && rva_ok(img_sz, dir[1].VirtualAddress, sizeof(IMAGE_IMPORT_DESCRIPTOR))) {
        IMAGE_IMPORT_DESCRIPTOR *id = (void *)(base + dir[1].VirtualAddress);
        for (; (ULONG_PTR)((BYTE *)(id + 1) - base) <= img_sz && id->Name; id++) {
            DWORD trva = id->OriginalFirstThunk ? id->OriginalFirstThunk : id->FirstThunk;
            thunks t = { base, trva, img_sz, is64, FALSE, 0 };
            const char *to;
#if VX_OS < 601
            if (rva_ok(img_sz, id->Name, 12) && ieq((const char *)base + id->Name, "gdiplus.dll")) newer_gdiplus();
#endif
            if (!id->OriginalFirstThunk && id->TimeDateStamp) continue;
            if (!rva_ok(img_sz, id->Name, 2) || !rva_ok(img_sz, trva, is64 ? 8 : 4) ||
                !(to = target((const char *)base + id->Name, &t))) continue;
            rename_import(base, id->Name, to);
            if (id->TimeDateStamp && id->OriginalFirstThunk) {      /* bound: resolve afresh */
                DWORD zero = 0;
                poke_batch(&id->TimeDateStamp, &zero, sizeof(zero));
            }
            changed = TRUE;
        }
        if (split_imports(base, img_sz, is64, &dir[1], poke_batch)) changed = TRUE;
    }
    if (ndir > 13 && rva_ok(img_sz, dir[13].VirtualAddress, 32)) {               /* delay-loaded: the program's helper reads the name later */
        DWORD *dd = (DWORD *)(base + dir[13].VirtualAddress);
        ULONG_PTR img_base = is64 ? (ULONG_PTR)((IMAGE_NT_HEADERS64 *)nh)->OptionalHeader.ImageBase
                                  : (ULONG_PTR)((IMAGE_NT_HEADERS32 *)nh)->OptionalHeader.ImageBase;
        for (; (ULONG_PTR)((BYTE *)(dd + 8) - base) <= img_sz && dd[1]; dd += 8) {
            BOOL is_rva = (dd[0] & 1) != 0;
            ULONG_PTR vbase = img_base;
            DWORD name_rva, int_rva;
            thunks t;
            const char *to;
            if (is_rva) {
                name_rva = dd[1];
                int_rva  = dd[4];
            } else {
                ULONG_PTR nva = (ULONG_PTR)dd[1], iva = (ULONG_PTR)dd[4];
                if (nva >= (ULONG_PTR)base && nva < (ULONG_PTR)base + img_sz)
                    vbase = (ULONG_PTR)base;
                if (nva < vbase || iva < vbase || nva - vbase >= img_sz || iva - vbase >= img_sz) continue;
                name_rva = (DWORD)(nva - vbase);
                int_rva  = (DWORD)(iva - vbase);
            }
            t.base = base; t.rva = int_rva; t.img_sz = img_sz;
            t.is64 = is64; t.is_va = !is_rva; t.va_base = vbase;
            if (!rva_ok(img_sz, name_rva, 2) || !rva_ok(img_sz, int_rva, is64 ? 8 : 4)) continue;
#if VX_OS < 601
            if (rva_ok(img_sz, name_rva, 12) && ieq((const char *)base + name_rva, "gdiplus.dll")) newer_gdiplus();
#endif
            if ((to = target((const char *)base + name_rva, &t))) {
                rename_import(base, name_rva, to);
                if (dd[7]) { DWORD zero = 0; poke_batch(&dd[7], &zero, sizeof(zero)); }
            }
        }
    }
    if (changed && ndir > 11 && dir[11].VirtualAddress) {          /* bound import table: drop it */
        IMAGE_DATA_DIRECTORY none = { 0, 0 };
        poke_batch(&dir[11], &none, sizeof(none));
    }
    poke_end();
}

/* one at a time: the loader's lock covers most, not every mapping. (Names that
 * were rewritten when the DLL was mapped are left as they are.) */
void rewrite(BYTE *base)
{
    static RTL_SRWLOCK lock = RTL_SRWLOCK_INIT;
    static void *volatile owner;
    void *me = NtCurrentTeb();
    /* An image that could not be read (its drive was taken away) ends rewrite_image with an exception, which Windows'
     * loader catches: this thread has the lock still, and would wait for itself at the next DLL. */
    if (owner != me) RtlAcquireSRWLockExclusive(&lock);
    owner = me;
    rewrite_image(base);
    owner = NULL;
    RtlReleaseSRWLockExclusive(&lock);
}
