/* vxload.dll - VistaExt's in-memory mode.
 *
 * Instead of changing a program's files, VistaExt can redirect its imports
 * while it loads. Windows loads "verifier provider" DLLs named in the
 * program's Image File Execution Options very early: after the program is
 * mapped, before any of its imports are resolved (the mechanism VxKex uses on
 * Windows 7). vxpatch /memory registers this DLL for a program:
 *
 *   HKLM\...\Image File Execution Options\<name>.exe
 *       GlobalFlag    |= 0x100         (FLG_APPLICATION_VERIFIER)
 *       VerifierDlls  += vxload.dll
 *       VerifierFlags  = 0x80000000    (no verifier checks of its own)
 *   HKLM\SOFTWARE\VistaExt\Memory  "<full path of the .exe>"
 *
 * Image File Execution Options go by file name only, so vxload first checks
 * that this exact program (full path) was registered; any other program of
 * the same name is left alone.
 *
 * For the program and every DLL it loads from outside the Windows folder, the
 * import names are rewritten in memory, the same way vxpatch rewrites them
 * on disk: kernel32.dll -> kernelvx.dll, user32.dll -> uservx.dll, ... and an
 * API-set name api-ms-win-X -> vxs-ms-win-X (VistaExt's own copy of that API
 * set, which Windows' API-set table does not intercept), when that copy
 * exports every function imported from it. A DLL Windows does not have at
 * all (shcore.dll, d3d12.dll, combase.dll on Vista and 7, Vista's
 * bcryptprimitives.dll) is VistaExt's under a name of its own
 * (companions.h, VX_NEWDLLS), so that programs VistaExt does not run never
 * find it: here the import is pointed at it, unless Windows has that DLL
 * after all (Windows 8.1's shcore) or the program ships its own. The new
 * names are never longer, so they are written in place. Windows' own DLLs
 * keep their imports.
 *
 * When the program is told another Windows version, two places in Windows'
 * DLLs are changed, in this process only, so that what it reads elsewhere
 * agrees with the version it is told (see "version_hooks" below):
 *   - ntdll's NtQueryValueKey: a 5-byte jump at the start of its stub (the
 *     original stub runs from a copy), for the version values under
 *     HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion. The stub's bytes are
 *     checked first; unknown code is left alone.
 *   - ole32's export entries for CoCreateInstance(Ex) and CoSetProxyBlanket
 *     (WMI's Win32_OperatingSystem), when ole32 is loaded.
 *
 * Windows 8's loader resolves a DLL's imports before it reports the DLL as
 * loaded (Vista and 7 report it first), so on Windows 8 the names are also
 * rewritten right after the loader maps the DLL: ntdll's NtMapViewOfSection
 * gets the same kind of jump as NtQueryValueKey (see "map_hook" below).
 *
 * This DLL is loaded before kernel32: it may only use ntdll. */
#include <windows.h>
#include <winternl.h>
#include <objbase.h>
#include "../common/companions.h"
#include "../common/ntinternals.h"
#include "../common/releases.h"
#include "../common/ntpipe.h"
#include "vxload_int.h"
#define SECURITY_WIN32
#include <sspi.h>

#define DLL_PROCESS_VERIFIER 4
#ifndef NtCurrentProcess
#define NtCurrentProcess() ((HANDLE)(LONG_PTR)-1)
#endif
#ifndef STATUS_BUFFER_OVERFLOW
#define STATUS_BUFFER_OVERFLOW ((NTSTATUS)0x80000005L)
#endif

typedef struct { PWCHAR name; ULONG flags; PVOID addr; PVOID thunks; } vrf_dll;
typedef struct {
    ULONG Length;
    vrf_dll *ProviderDlls;
    PVOID ProviderDllLoadCallback;
    PVOID ProviderDllUnloadCallback;
    PWSTR VerifierImage;
    ULONG VerifierFlags;
    ULONG VerifierDebug;
    PVOID RtlpGetStackTraceAddress;
    PVOID RtlpDebugPageHeapCreate;
    PVOID RtlpDebugPageHeapDestroy;
    PVOID ProviderNtdllHeapFreeCallback;
} vrf_provider;

static vrf_dll g_none[1];
static void NTAPI verifier_load(PWSTR name, PVOID base, SIZE_T size, PVOID reserved);
static vrf_provider g_prov = { sizeof(vrf_provider), g_none, (PVOID)verifier_load };
BOOL g_on, g_trace;
static void *g_cookie;

/* ---- small helpers (no C runtime, no kernel32) ------------------------------ */
static char lc(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }
WCHAR lcw(WCHAR c) { return c >= 'A' && c <= 'Z' ? (WCHAR)(c + 32) : c; }

static BOOL ieq(const char *a, const char *b)
{
    while (*a && lc(*a) == lc(*b)) a++, b++;
    return !*a && !*b;
}

static SIZE_T slen(const char *s) { SIZE_T n = 0; while (s[n]) n++; return n; }

/* debug output the way OutputDebugString sends it (DbgPrint is filtered out
 * by default); only with a debugger attached, which handles the exception */
void trace(const char *what, const char *a, const char *b)
{
    char m[300];
    SIZE_T n = 0;
    const char *parts[6] = { "vx: vxload ", what, a ? " " : "", a ? a : "", b ? " -> " : "", b ? b : "" };
    EXCEPTION_RECORD er;
    int i;
    if (!g_trace || !NtCurrentTeb()->Peb->BeingDebugged) return;
    for (i = 0; i < 6; i++) { const char *p = parts[i]; while (*p && n < sizeof(m) - 2) m[n++] = *p++; }
    m[n++] = '\n';
    m[n] = 0;
    for (i = 0; i < (int)sizeof(er); i++) ((BYTE *)&er)[i] = 0;
    er.ExceptionCode = 0x40010006;               /* DBG_PRINTEXCEPTION_C */
    er.NumberParameters = 2;
    er.ExceptionInformation[0] = n + 1;
    er.ExceptionInformation[1] = (ULONG_PTR)m;
    RtlRaiseException(&er);
}

void trace_hex(const char *what, ULONG v)
{
    char b[12];
    int i;
    b[0] = '0'; b[1] = 'x';
    for (i = 0; i < 8; i++) b[2 + i] = "0123456789abcdef"[(v >> ((7 - i) * 4)) & 15];
    b[10] = 0;
    trace(what, b, NULL);
}

void trace_w(const char *what, const WCHAR *w, SIZE_T n)
{
    char b[260];
    SIZE_T i;
    for (i = 0; i < n && i < 259; i++) b[i] = w[i] < 128 ? (char)w[i] : '?';
    b[i] = 0;
    trace(what, b, NULL);
}

BOOL env_set(const WCHAR *name)
{
    const WCHAR *e = (const WCHAR *)NtCurrentTeb()->Peb->ProcessParameters->Environment;
    SIZE_T n = 0;
    while (name[n]) n++;
    while (e && *e) {
        SIZE_T i = 0;
        while (i < n && lcw(e[i]) == lcw(name[i])) i++;
        if (i == n && e[i] == '=') return TRUE;
        while (*e) e++;
        e++;
    }
    return FALSE;
}

/* Windows 7 and 8: the API-set map extension is in os_win7_win8_apisetmap.c */

/* write into a (read-only, copy-on-write) page of a loaded image; its own
 * protection is put back afterwards */
void poke(void *dst, const void *src, SIZE_T n)
{
    void *p = dst;
    SIZE_T sz = n;
    ULONG old;
    SIZE_T i;
    /* writable AND executable while it is written: the page may hold code
     * that runs meanwhile - ntdll's stub for NtProtectVirtualMemory itself
     * sits next to NtQueryValueKey's */
    if (NtProtectVirtualMemory(NtCurrentProcess(), &p, &sz, PAGE_EXECUTE_READWRITE, &old) < 0) return;
    for (i = 0; i < n; i++) ((BYTE *)dst)[i] = ((const BYTE *)src)[i];
    p = dst; sz = n;
    NtProtectVirtualMemory(NtCurrentProcess(), &p, &sz, old, &old);
}

/* ---- is this program registered? ---------------------------------------- */
/* "\??\C:\..." and "\\?\C:\..." are C:\...: how many characters to leave out */
static SIZE_T nt_prefix(const WCHAR *b, SIZE_T n)
{
    return n > 4 && b[0] == '\\' && (b[1] == '?' || b[1] == '\\') && b[2] == '?' && b[3] == '\\' ? 4 : 0;
}

static BOOL g_watch;          /* registered to watch only ("watch"): see watch_hook */
static BOOL g_setup;          /* registered as a setup ("setup" or "watch"): its new helpers are a setup's */

/* is the registration's data <w> (5 letters, any case)? */
static BOOL data_is(const KEY_VALUE_PARTIAL_INFORMATION *v, const char *w)
{
    const WCHAR *d = (const WCHAR *)v->Data;
    int i;
    if (v->Type != REG_SZ || v->DataLength < 10) return FALSE;
    for (i = 0; i < 5; i++) if (lcw(d[i]) != w[i]) return FALSE;
    return v->DataLength < 12 || !d[5];
}

static BOOL listed(HANDLE k, UNICODE_STRING *vn)
{
    BYTE buf[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 16];
    ULONG got;
    NTSTATUS s = NtQueryValueKey(k, vn, KeyValuePartialInformation, buf, sizeof(buf), &got);
    if (s >= 0) {
        const KEY_VALUE_PARTIAL_INFORMATION *v = (const void *)buf;
        g_watch = data_is(v, "watch");
        g_setup = g_watch || data_is(v, "setup");
    }
    return s >= 0 || s == STATUS_BUFFER_OVERFLOW;
}

/* A program is registered under its long path; Windows may start it under
 * a short one (C:\Users\ADMINI~1\AppData\Local\Temp\... is what Temp hands
 * out). Each part with a "~" is looked up in its folder, which gives its
 * long name (what GetLongPathName does; kernel32 is not loaded yet). */
static BOOL long_path(const UNICODE_STRING *img, WCHAR *out, USHORT cch, UNICODE_STRING *res)
{
    static WCHAR dir[MAX_PATH + 8];
    static BYTE info[sizeof(FILE_BOTH_DIRECTORY_INFORMATION) + 520];
    SIZE_T n = img->Length / sizeof(WCHAR), i = 0, o = 0, d;
    BOOL changed = FALSE;
    if (n < 4 || n > MAX_PATH || img->Buffer[1] != ':' || img->Buffer[2] != '\\') return FALSE;
    out[o++] = img->Buffer[0]; out[o++] = ':';
    i = 2;
    while (i < n) {
        SIZE_T s = ++i, e, k;                        /* after the backslash */
        BOOL tilde = FALSE;
        while (i < n && img->Buffer[i] != '\\') { if (img->Buffer[i] == '~') tilde = TRUE; i++; }
        e = i;
        if (o + 1 >= cch) return FALSE;
        out[o++] = '\\';
        if (tilde) {
            UNICODE_STRING us, mask;
            OBJECT_ATTRIBUTES oa;
            IO_STATUS_BLOCK io;
            HANDLE h;
            FILE_BOTH_DIRECTORY_INFORMATION *fi = (void *)info;
            NTSTATUS st;
            /* the folder so far: "\??\" + out */
            d = 0;
            for (k = 0; "\\??\\"[k]; k++) dir[d++] = "\\??\\"[k];
            for (k = 0; k < o; k++) dir[d++] = out[k];
            us.Buffer = dir; us.Length = (USHORT)(d * sizeof(WCHAR)); us.MaximumLength = us.Length;
            InitializeObjectAttributes(&oa, &us, OBJ_CASE_INSENSITIVE, NULL, NULL);
            st = NtOpenFile(&h, FILE_LIST_DIRECTORY | SYNCHRONIZE, &oa, &io, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                            FILE_SYNCHRONOUS_IO_NONALERT | FILE_DIRECTORY_FILE);
            if (st < 0) { trace_hex("long path: folder open failed", (ULONG)st); return FALSE; }
            mask.Buffer = img->Buffer + s; mask.Length = (USHORT)((e - s) * sizeof(WCHAR)); mask.MaximumLength = mask.Length;
            st = NtQueryDirectoryFile(h, NULL, NULL, NULL, &io, info, sizeof(info) - 2, FileBothDirectoryInformation, TRUE,
                                      &mask, TRUE);
            NtClose(h);
            if (st < 0) { trace_hex("long path: lookup failed", (ULONG)st); return FALSE; }
            for (k = 0; k < fi->FileNameLength / sizeof(WCHAR); k++) {
                if (o + 1 >= cch) return FALSE;
                out[o++] = fi->FileName[k];
            }
            changed = TRUE;
        } else {
            for (k = s; k < e; k++) { if (o + 1 >= cch) return FALSE; out[o++] = img->Buffer[k]; }
        }
    }
    if (!changed) return FALSE;
    res->Buffer = out; res->Length = (USHORT)(o * sizeof(WCHAR)); res->MaximumLength = res->Length;
    trace_w("long path", out, o);
    return TRUE;
}

static BOOL registered(void)
{
    static const WCHAR keyname[] = L"\\Registry\\Machine\\SOFTWARE\\VistaExt\\Memory";
    static WCHAR lp[MAX_PATH + 4];
    UNICODE_STRING kn, vn, lv;
    OBJECT_ATTRIBUTES oa;
    HANDLE k;
    BOOL r;
    vn = NtCurrentTeb()->Peb->ProcessParameters->ImagePathName;
    if (nt_prefix(vn.Buffer, vn.Length / sizeof(WCHAR))) {
        vn.Buffer += 4;
        vn.Length -= 8;
        vn.MaximumLength = vn.Length;
    }
    kn.Buffer = (PWSTR)keyname;
    kn.Length = sizeof(keyname) - sizeof(WCHAR);
    kn.MaximumLength = sizeof(keyname);
    InitializeObjectAttributes(&oa, &kn, OBJ_CASE_INSENSITIVE, NULL, NULL);
    if (NtOpenKey(&k, KEY_QUERY_VALUE, &oa) < 0) return FALSE;
    trace_w("image path", vn.Buffer, vn.Length / sizeof(WCHAR));
    r = listed(k, &vn) || (long_path(&vn, lp, MAX_PATH + 4, &lv) && listed(k, &lv));
    NtClose(k);
    return r;
}

/* ---- VistaExt's API-set copies --------------------------------------------
 * Programs import from dozens of API sets, and every DLL they load imports
 * from the same ones again, so each copy is opened and mapped (as data) only
 * once per process and kept: whether it exists, and its sorted export names
 * for a binary search, as Windows' loader does it. All of this runs under the
 * loader's lock, one thread at a time. */
typedef struct { const BYTE *d; SIZE_T size; const IMAGE_SECTION_HEADER *sec; WORD nsec; } file_pe;

static DWORD f_off(const file_pe *f, DWORD rva)
{
    WORD i;
    for (i = 0; i < f->nsec; i++)
        if (rva >= f->sec[i].VirtualAddress && rva < f->sec[i].VirtualAddress + f->sec[i].SizeOfRawData)
            return rva - f->sec[i].VirtualAddress + f->sec[i].PointerToRawData;
    return 0;
}

typedef struct {
    char name[96];          /* "vxs-ms-win-core-synch-l1-2-0.dll", lower case */
    BOOL ok;                /* the copy exists and is readable */
    file_pe f;
    const DWORD *names;     /* file offsets of the export names, sorted */
    DWORD nnames;
} apiset_copy;

/* every copy VistaExt has (265 now) fits; found through a hash table */
#define NCOPIES 512
#define NHASH 1024
static apiset_copy g_copies[NCOPIES];
static unsigned g_ncopies;
static USHORT g_chash[NHASH];           /* index + 1 into g_copies, 0: free */

static unsigned name_hash(const char *s)
{
    unsigned h = 2166136261u;
    while (*s) h = (h ^ (unsigned char)*s++) * 16777619u;
    return h;
}

/* ---- the index of the copies (tools/apisetindex.py) ------------------------- */
static const BYTE *g_idx;
static SIZE_T g_idxsize;
static ULONG g_idxn;
static int g_idxstate;                  /* 0 not tried, 1 there, 2 none */

typedef struct { ULONG name_off, name_len, nexp, exp_off; } idx_entry;

BOOL idx_open(void)
{
    static WCHAR path[320];
    UNICODE_STRING us;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK io;
    HANDLE f = NULL, sec = NULL;
    void *view = NULL;
    SIZE_T vsize = 0, n = 0, i;
    const WCHAR *root = VX_KUSER_SYSTEM_ROOT;
    static const WCHAR tail[] = L"\\System32\\vxapisets.idx";
    if (g_idxstate) return g_idxstate == 1;
    g_idxstate = 2;
    for (i = 0; "\\??\\"[i]; i++) path[n++] = "\\??\\"[i];
    for (i = 0; root[i] && n < 270; i++) path[n++] = root[i];
    for (i = 0; tail[i]; i++) path[n++] = tail[i];          /* SysWOW64's in a 32-bit process (redirected) */
    path[n] = 0;
    us.Buffer = path; us.Length = (USHORT)(n * sizeof(WCHAR)); us.MaximumLength = us.Length + sizeof(WCHAR);
    InitializeObjectAttributes(&oa, &us, OBJ_CASE_INSENSITIVE, NULL, NULL);
    if (NtOpenFile(&f, FILE_READ_DATA | SYNCHRONIZE, &oa, &io, FILE_SHARE_READ | FILE_SHARE_DELETE,
                   FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE) < 0) return FALSE;
    if (NtCreateSection(&sec, SECTION_MAP_READ, NULL, NULL, PAGE_READONLY, SEC_COMMIT, f) >= 0)
        NtMapViewOfSection(sec, NtCurrentProcess(), &view, 0, 0, NULL, &vsize, ViewUnmap, 0, PAGE_READONLY);
    if (sec) NtClose(sec);
    NtClose(f);
    if (!view) return FALSE;
    {   /* checked once: magic, version, and every entry inside the file */
        const BYTE *d = view;
        ULONG cnt, k;
        BOOL ok = vsize >= 40 && d[0] == 'V' && d[1] == 'X' && d[2] == 'A' && d[3] == 'P' && d[4] == 'I' && d[5] == 'I' &&
                  d[6] == 'D' && d[7] == 'X' && *(const ULONG *)(d + 8) == 1;
        cnt = ok ? *(const ULONG *)(d + 12) : 0;
        if (ok && (cnt > NCOPIES || 40 + (SIZE_T)cnt * sizeof(idx_entry) > vsize)) ok = FALSE;
        for (k = 0; ok && k < cnt; k++) {
            const idx_entry *e = (const idx_entry *)(d + 40) + k;
            if (e->name_off >= vsize || e->name_len > 90 || e->name_off + e->name_len >= vsize ||
                (SIZE_T)e->exp_off + (SIZE_T)e->nexp * 4 > vsize) ok = FALSE;
        }
        if (!ok) { NtUnmapViewOfSection(NtCurrentProcess(), view); return FALSE; }
        g_idx = d; g_idxsize = vsize; g_idxn = cnt;
    }
    g_idxstate = 1;
    trace_hex("API-set copies from their index:", g_idxn);
    return TRUE;
}

ULONG idx_count(void) { return g_idxn; }
const char *idx_name(ULONG i) { return (const char *)g_idx + ((const idx_entry *)(g_idx + 40))[i].name_off; }

static const char *idx_str(ULONG off) { return off < g_idxsize ? (const char *)g_idx + off : ""; }

/* the copy's entry (binary search), or NULL */
static const idx_entry *idx_find(const char *name)
{
    const idx_entry *t = (const idx_entry *)(g_idx + 40);
    ULONG lo = 0, hi = g_idxn;
    while (lo < hi) {
        ULONG mid = lo + (hi - lo) / 2;
        const char *a = name, *b = idx_str(t[mid].name_off);
        while (*a && *a == *b) a++, b++;
        if (*a == *b) return &t[mid];
        if ((unsigned char)*a < (unsigned char)*b) hi = mid; else lo = mid + 1;
    }
    return NULL;
}

static BOOL idx_exports(const idx_entry *e, const char *name)
{
    const ULONG *offs = (const ULONG *)(g_idx + e->exp_off);
    ULONG lo = 0, hi = e->nexp;
    while (lo < hi) {
        ULONG mid = lo + (hi - lo) / 2;
        const char *a = name, *b = idx_str(offs[mid]);
        while (*a && *a == *b) a++, b++;
        if (*a == *b) return TRUE;
        if ((unsigned char)*a < (unsigned char)*b) hi = mid; else lo = mid + 1;
    }
    return FALSE;
}

static int scmp(const char *a, const char *b)
{
    while (*a && *a == *b) a++, b++;
    return (unsigned char)*a - (unsigned char)*b;
}

static BOOL seq(const char *a, const char *b) { return !scmp(a, b); }

static void open_copy(apiset_copy *c)
{
    static WCHAR path[600];
    UNICODE_STRING us;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK io;
    HANDLE f = NULL, sec = NULL;
    void *view = NULL;
    SIZE_T vsize = 0, n = 0, i;
    const WCHAR *root = VX_KUSER_SYSTEM_ROOT;
    const IMAGE_DOS_HEADER *dh;
    const IMAGE_NT_HEADERS *nh;
    const IMAGE_EXPORT_DIRECTORY *ed;
    DWORD expdir, o, no;
    for (i = 0; "\\??\\"[i]; i++) path[n++] = "\\??\\"[i];
    for (i = 0; root[i] && n < 400; i++) path[n++] = root[i];
    for (i = 0; "\\System32\\"[i]; i++) path[n++] = "\\System32\\"[i];
    for (i = 0; c->name[i]; i++) path[n++] = (unsigned char)c->name[i];
    path[n] = 0;
    us.Buffer = path;
    us.Length = (USHORT)(n * sizeof(WCHAR));
    us.MaximumLength = us.Length + sizeof(WCHAR);
    InitializeObjectAttributes(&oa, &us, OBJ_CASE_INSENSITIVE, NULL, NULL);
    if (NtOpenFile(&f, FILE_READ_DATA | SYNCHRONIZE, &oa, &io, FILE_SHARE_READ | FILE_SHARE_DELETE,
                   FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE) < 0) return;
    if (NtCreateSection(&sec, SECTION_MAP_READ, NULL, NULL, PAGE_READONLY, SEC_COMMIT, f) >= 0)
        NtMapViewOfSection(sec, NtCurrentProcess(), &view, 0, 0, NULL, &vsize, ViewUnmap, 0, PAGE_READONLY);
    if (sec) NtClose(sec);
    NtClose(f);
    if (!view) return;
    dh = view;
    if (vsize < 0x200 || dh->e_magic != IMAGE_DOS_SIGNATURE || (SIZE_T)dh->e_lfanew + 0x200 > vsize) goto bad;
    nh = (const void *)((const BYTE *)view + dh->e_lfanew);
    if (nh->Signature != IMAGE_NT_SIGNATURE) goto bad;
    c->f.d = view; c->f.size = vsize;
    c->f.nsec = nh->FileHeader.NumberOfSections;
    c->f.sec = (const void *)((const BYTE *)&nh->OptionalHeader + nh->FileHeader.SizeOfOptionalHeader);
    if ((const BYTE *)(c->f.sec + c->f.nsec) > (const BYTE *)view + vsize) goto bad;
    if (nh->OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC)
        expdir = ((const IMAGE_NT_HEADERS64 *)nh)->OptionalHeader.DataDirectory[0].VirtualAddress;
    else
        expdir = ((const IMAGE_NT_HEADERS32 *)nh)->OptionalHeader.DataDirectory[0].VirtualAddress;
    o = f_off(&c->f, expdir);
    if (!o || o + sizeof(*ed) > vsize) goto bad;
    ed = (const void *)((const BYTE *)view + o);
    no = f_off(&c->f, ed->AddressOfNames);
    if (!no || no + 4 * (SIZE_T)ed->NumberOfNames > vsize) goto bad;
    c->names = (const void *)((const BYTE *)view + no);
    c->nnames = ed->NumberOfNames;
    c->ok = TRUE;               /* the view stays mapped for the life of the process */
    return;
bad:
    NtUnmapViewOfSection(NtCurrentProcess(), view);
}

static const char *copy_name(const apiset_copy *c, DWORD i)
{
    DWORD so = f_off(&c->f, c->names[i]);
    return so && so < c->f.size ? (const char *)c->f.d + so : "";
}

/* Is name exported by the copy? The names are sorted (the loader relies on
 * that too); an unsorted file still works through the slow path. */
static BOOL copy_exports(const apiset_copy *c, const char *name)
{
    DWORD lo = 0, hi = c->nnames, i;
    while (lo < hi) {
        DWORD mid = lo + (hi - lo) / 2;
        int r = scmp(name, copy_name(c, mid));
        if (!r) return TRUE;
        if (r < 0) hi = mid; else lo = mid + 1;
    }
    for (i = 0; i < c->nnames; i++) if (seq(name, copy_name(c, i))) return TRUE;
    return FALSE;
}

static apiset_copy *find_copy(const char *name)
{
    unsigned h = name_hash(name) % NHASH, k;
    apiset_copy *c;
    SIZE_T n;
    for (k = 0; k < NHASH; k++, h = (h + 1) % NHASH) {
        if (!g_chash[h]) break;
        if (seq(g_copies[g_chash[h] - 1].name, name)) return &g_copies[g_chash[h] - 1];
    }
    if (g_ncopies >= NCOPIES || k == NHASH) return NULL;
    c = &g_copies[g_ncopies++];
    g_chash[h] = (USHORT)g_ncopies;
    for (n = 0; name[n] && n < sizeof(c->name) - 1; n++) c->name[n] = name[n];
    c->name[n] = 0;
    open_copy(c);
    return c;
}

/* the INT of an import: names imported (NULL entry = by number) */
typedef struct { const BYTE *base; DWORD rva; BOOL is64; } thunks;

static BOOL thunk_at(const thunks *t, DWORD i, const char **name)
{
    ULONGLONG v;
    if (t->is64) v = ((const ULONGLONG *)(t->base + t->rva))[i];
    else v = ((const DWORD *)(t->base + t->rva))[i];
    if (!v) return FALSE;
    if (t->is64 ? (v >> 63) : (v >> 31)) *name = NULL;
    else *name = (const char *)(t->base + (DWORD)v + 2);
    return TRUE;
}

static BOOL file_in(const WCHAR *dir, SIZE_T count, const char *name);

/* Is the copy the index names really in System32? Asked once for each. (A file
 * deleted by hand or an interrupted update: an import pointed at it would keep
 * the program from starting.) */
static BOOL copy_there(const idx_entry *e)
{
    static BYTE known[NCOPIES];                          /* 0 not looked yet, 1 there, 2 not */
    static WCHAR sys[300];
    const WCHAR *root = VX_KUSER_SYSTEM_ROOT;
    SIZE_T i = (SIZE_T)(e - (const idx_entry *)(g_idx + 40)), n, k;
    if (!known[i]) {
        for (n = 0; root[n] && n < 250; n++) sys[n] = root[n];
        for (k = 0; L"\\System32"[k]; k++) sys[n++] = L"\\System32"[k];
        known[i] = file_in(sys, n, idx_str(e->name_off)) ? 1 : 2;
        if (known[i] == 2) trace("missing in System32:", idx_str(e->name_off), NULL);
    }
    return known[i] == 1;
}

/* "api-ms-win-X.dll" -> "vxs-ms-win-X.dll" ("ext-" -> "vxe-") if VistaExt's
 * copy exists and exports every function imported from it */
static BOOL apiset_target(const char *dll, char *out, const thunks *t)
{
    apiset_copy *c;
    const char *nm;
    DWORD k;
    SIZE_T i;
    if (slen(dll) > 90) return FALSE;
    for (i = 0; dll[i]; i++) out[i] = lc(dll[i]);
    out[i] = 0;
    out[0] = 'v'; out[1] = 'x'; out[2] = out[2] == 'i' ? 's' : 'e';     /* api- / ext- */
    if (idx_open()) {                                   /* the index: no file of the copy is opened */
        const idx_entry *e = idx_find(out);
        if (!e) return FALSE;
        for (k = 0; thunk_at(t, k, &nm); k++)
            if (!nm || !idx_exports(e, nm)) return FALSE;
        return copy_there(e);
    }
    if (!(c = find_copy(out)) || !c->ok) return FALSE;
    for (k = 0; thunk_at(t, k, &nm); k++)
        if (!nm || !copy_exports(c, nm)) return FALSE;      /* by number, or missing: leave it */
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
static struct { const char *from, *to; int state; } g_new[] = {
#define VX_NEWDLL(dll, priv) { #dll ".dll", #priv ".dll", 0 },
    VX_NEWDLLS
#undef VX_NEWDLL
};

/* does <dir (count characters)>\<name> exist? dir: a Win32 path */
static BOOL file_in(const WCHAR *dir, SIZE_T count, const char *name)
{
    static WCHAR path[700];
    UNICODE_STRING us;
    OBJECT_ATTRIBUTES oa;
    FILE_BASIC_INFORMATION fbi;
    SIZE_T n = 0, i;
    if (count > 500 || slen(name) > 100) return FALSE;
    for (i = 0; "\\??\\"[i]; i++) path[n++] = "\\??\\"[i];
    for (i = 0; i < count; i++) path[n++] = dir[i];
    path[n++] = '\\';
    for (i = 0; name[i]; i++) path[n++] = (unsigned char)name[i];
    path[n] = 0;
    us.Buffer = path;
    us.Length = (USHORT)(n * sizeof(WCHAR));
    us.MaximumLength = us.Length + sizeof(WCHAR);
    InitializeObjectAttributes(&oa, &us, OBJ_CASE_INSENSITIVE, NULL, NULL);
    return NtQueryAttributesFile(&oa, &fbi) >= 0;
}

/* the program's own folder: the .exe's (where the loader looks first) */
static BOOL in_program_dir(const char *name)
{
    UNICODE_STRING img = NtCurrentTeb()->Peb->ProcessParameters->ImagePathName;
    SIZE_T n = img.Length / sizeof(WCHAR);
    const WCHAR *b = img.Buffer;
    SIZE_T pre = nt_prefix(b, n);
    b += pre; n -= pre;
    while (n && b[n - 1] != '\\') n--;
    return n > 1 && file_in(b, n - 1, name);
}

static const char *newdll_target(const char *dll)
{
    unsigned m;
    for (m = 0; m < sizeof(g_new) / sizeof(g_new[0]); m++) {
        const WCHAR *root = VX_KUSER_SYSTEM_ROOT;
        SIZE_T n = 0;
        static WCHAR sys[300];
        if (!ieq(dll, g_new[m].from)) continue;
        if (!g_new[m].state) {
            /* System32 (SysWOW64 in a 32-bit process: the file system
             * redirection applies to this call too) */
            for (; root[n] && n < 250; n++) sys[n] = root[n];
            sys[n++] = '\\'; sys[n++] = 'S'; sys[n++] = 'y'; sys[n++] = 's'; sys[n++] = 't'; sys[n++] = 'e';
            sys[n++] = 'm'; sys[n++] = '3'; sys[n++] = '2';
            g_new[m].state = file_in(sys, n, g_new[m].from) ? 2 : 1;
        }
        if (g_new[m].state == 2 || in_program_dir(g_new[m].from)) return NULL;
        return g_new[m].to;
    }
    return NULL;
}

/* the new name for one import (NULL: leave it) */
static const char *target(const char *dll, const thunks *t, char *buf)
{
    unsigned m;
    const char *nm;
    DWORD k;
    for (m = 0; m < sizeof(g_map) / sizeof(g_map[0]); m++) {
        if (!ieq(dll, g_map[m].from)) continue;
        if (!vx_companion_here(g_map[m].ordinals)) return NULL;
        if (g_map[m].ordinals != 1)
            for (k = 0; thunk_at(t, k, &nm); k++) if (!nm) return NULL;   /* by number: the companion may differ */
        return g_map[m].to;
    }
    {
        const char *nd = newdll_target(dll);
        if (nd) return nd;
    }
    if ((lc(dll[0]) == 'a' && lc(dll[1]) == 'p' && lc(dll[2]) == 'i' && dll[3] == '-') ||
        (lc(dll[0]) == 'e' && lc(dll[1]) == 'x' && lc(dll[2]) == 't' && dll[3] == '-'))
        return apiset_target(dll, buf, t) ? buf : NULL;
    return NULL;
}

/* rewrite() changes many small things on the same few pages: each page is
 * made writable once for all of them, and its protection put back when the
 * next page (or the end) comes - two system calls per page instead of two
 * per write. A write that crosses a page boundary goes the plain way (each
 * page keeps exactly its own protection). Under g_rw_lock (or before any
 * thread exists, for the program itself). */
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
        if (NtProtectVirtualMemory(NtCurrentProcess(), &p, &sz, PAGE_EXECUTE_READWRITE, &g_pk_old) < 0) return;
        g_pk_page = pg;
    }
    for (i = 0; i < n; i++) ((BYTE *)dst)[i] = ((const BYTE *)src)[i];
}

static void rename_import(BYTE *base, DWORD name_rva, const char *to)
{
    char *dll = (char *)(base + name_rva);
    trace("import", dll, to);
    poke_batch(dll, to, slen(to) + 1);
}

void rewrite(BYTE *base)
{
    IMAGE_NT_HEADERS *nh = RtlImageNtHeader((HMODULE)base);
    IMAGE_DATA_DIRECTORY *dir;
    BOOL is64, changed = FALSE;
    char buf[128];
    if (!nh) return;
    is64 = nh->OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC;
    dir = is64 ? ((IMAGE_NT_HEADERS64 *)nh)->OptionalHeader.DataDirectory
               : ((IMAGE_NT_HEADERS32 *)nh)->OptionalHeader.DataDirectory;
    if (dir[1].VirtualAddress) {
        IMAGE_IMPORT_DESCRIPTOR *id = (void *)(base + dir[1].VirtualAddress);
        for (; id->Name; id++) {
            thunks t = { base, id->OriginalFirstThunk ? id->OriginalFirstThunk : id->FirstThunk, is64 };
            const char *to;
            /* bound and without a name table: its table holds addresses, not
             * names (the same rule as patchlib.c) */
            if (!id->OriginalFirstThunk && id->TimeDateStamp) continue;
            if (!t.rva || !(to = target((const char *)base + id->Name, &t, buf))) continue;
            rename_import(base, id->Name, to);
            if (id->TimeDateStamp && id->OriginalFirstThunk) {      /* bound: resolve afresh */
                DWORD zero = 0;
                poke_batch(&id->TimeDateStamp, &zero, sizeof(zero));
            }
            changed = TRUE;
        }
    }
    if (dir[13].VirtualAddress) {                    /* delay-loaded: the program's helper reads the name later */
        DWORD *dd = (DWORD *)(base + dir[13].VirtualAddress);
        for (; dd[1]; dd += 8) {                     /* attributes, name, hmodule, IAT, INT, ... */
            thunks t = { base, dd[4], is64 };
            const char *to;
            if (!(dd[0] & 1) || !t.rva) continue;   /* old VA format: leave it */
            if ((to = target((const char *)base + dd[1], &t, buf))) rename_import(base, dd[1], to);
        }
    }
    if (changed && dir[11].VirtualAddress) {          /* bound import table: drop it */
        IMAGE_DATA_DIRECTORY none = { 0, 0 };
        poke_batch(&dir[11], &none, sizeof(none));
    }
    poke_end();
}

/* "\Temp\..." right after the Windows folder's name: Windows\Temp, the
 * Temp folder of programs that run as SYSTEM (installers for every user
 * unpack their helpers there): not Windows' own */
BOOL windows_temp_rest(const WCHAR *b, SIZE_T i, SIZE_T n)
{
    return i + 6 <= n && b[i] == '\\' && lcw(b[i + 1]) == 't' && lcw(b[i + 2]) == 'e' && lcw(b[i + 3]) == 'm' &&
           lcw(b[i + 4]) == 'p' && b[i + 5] == '\\';
}

/* a DLL from the Windows folder is never touched (Windows\Temp is not Windows') */
static BOOL in_windows(const UNICODE_STRING *full)
{
    const WCHAR *root = VX_KUSER_SYSTEM_ROOT;
    SIZE_T i, n = full ? full->Length / sizeof(WCHAR) : 0, pre;
    const WCHAR *b;
    if (!n) return TRUE;
    pre = nt_prefix(full->Buffer, n);
    b = full->Buffer + pre;
    n -= pre;
    for (i = 0; root[i]; i++) if (i >= n || lcw(b[i]) != lcw(root[i])) return FALSE;
    return i < n && b[i] == '\\' && !windows_temp_rest(b, i, n);
}

/* one rewrite at a time (the loader's lock covers most, not every mapping) */
RTL_SRWLOCK g_rw_lock = RTL_SRWLOCK_INIT;

static void loaded(PVOID base, const UNICODE_STRING *full)
{
    if (!g_on || !base || in_windows(full)) return;
    RtlAcquireSRWLockExclusive(&g_rw_lock);
    rewrite(base);                    /* (names already rewritten at mapping are left as they are) */
    RtlReleaseSRWLockExclusive(&g_rw_lock);
}

static void ole32_loaded(PVOID base, const UNICODE_STRING *full);
static void secur32_loaded(BYTE *base, const UNICODE_STRING *full);
#if VX_OS < 601
static void kernel32_loaded(PVOID base, const UNICODE_STRING *full);
#endif
static BOOL g_hooks_on;
static void CALLBACK dll_notification(ULONG reason, LDR_DLL_NOTIFICATION_DATA *data, void *ctx)
{
    if (reason == 1 /* LDR_DLL_NOTIFICATION_REASON_LOADED */ && data) {
        if (g_hooks_on) {
#if VX_OS < 601
            kernel32_loaded(data->Loaded.DllBase, data->Loaded.FullDllName);
#endif
            ole32_loaded(data->Loaded.DllBase, data->Loaded.FullDllName);
            secur32_loaded(data->Loaded.DllBase, data->Loaded.FullDllName);
        }
        loaded(data->Loaded.DllBase, data->Loaded.FullDllName);
    }
}

/* the verifier's own load callback: only when the DLL notification could
 * not be registered (otherwise each DLL would be looked at twice; on Vista
 * and 7 the notification comes before the loader resolves the imports, on
 * Windows 8 the map hook does it) */
static BOOL g_notified;
static void real_version_for(BYTE *base, const UNICODE_STRING *full);
static void NTAPI verifier_load(PWSTR name, PVOID base, SIZE_T size, PVOID reserved)
{
    LDR_DATA_TABLE_ENTRY *e = NULL;
    if (!g_on || LdrFindEntryForAddress(base, &e) < 0 || !e) return;
    if (!g_notified) loaded(base, &e->FullDllName);
    real_version_for(base, &e->FullDllName);          /* (its imports are resolved by now) */
}

/* ---- keeping the verifier out of the way ------------------------------------
 * Windows loads its standard verifier provider, verifier.dll, before this
 * one. Even with every check off (VerifierFlags 0x80000000, which vxpatch
 * sets) it hooks some hundred functions - heap, critical sections, waits,
 * TLS, files, registry - and turns on the debug "page heap" for every heap.
 * Measured on Windows 7: HeapAlloc+HeapFree 21 ns -> 770 ns, a critical
 * section 3 -> 17 ns, process start 2 -> 17 ms.
 *
 * When the verifier is on only for VistaExt, both are undone here, before
 * Windows applies them: verifier.dll's hook lists are emptied, and the page
 * heap flag it added to the process's global flags is taken away again.
 * Nothing is changed unless verifier.dll's provider descriptor is found and
 * looks exactly as expected, and nothing if someone chose real verifier
 * checks or page heap for this program. VX_KEEP_VERIFIER=1 turns this off. */
typedef struct { const char *name; PVOID old_addr, new_addr; } vrf_thunk;
static vrf_thunk g_no_thunks[1];

#define FLG_HEAP_PAGE_ALLOCS 0x02000000
#define VX_VERIFIER_FLAGS    0x80000000

static BOOL inside(const void *p, const BYTE *base, SIZE_T size)
{
    return (const BYTE *)p >= base && (const BYTE *)p < base + size;
}

LDR_DATA_TABLE_ENTRY *find_module(const WCHAR *name)
{
    LIST_ENTRY *head = &NtCurrentTeb()->Peb->LdrData->InMemoryOrderModuleList, *e;
    for (e = head->Flink; e && e != head; e = e->Flink) {
        LDR_DATA_TABLE_ENTRY *m = CONTAINING_RECORD(e, LDR_DATA_TABLE_ENTRY, InMemoryOrderLinks);
        const UNICODE_STRING *full = &m->FullDllName;
        SIZE_T n = full->Length / sizeof(WCHAR), b = n, i;
        while (b && full->Buffer[b - 1] != '\\') b--;
        for (i = 0; name[i] && b + i < n && lcw(full->Buffer[b + i]) == name[i]; i++) ;
        if (!name[i] && b + i == n) return m;
    }
    return NULL;
}

/* this program's GlobalFlag as set in its Image File Execution Options */
static BOOL ifeo_globalflag(ULONG *out)
{
    static WCHAR path[400];
    static const WCHAR pre[] = L"\\Registry\\Machine\\SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Image File Execution Options\\";
    const UNICODE_STRING *img = &NtCurrentTeb()->Peb->ProcessParameters->ImagePathName;
    SIZE_T n = 0, i, b = img->Length / sizeof(WCHAR), e = b;
    UNICODE_STRING kn, vn;
    OBJECT_ATTRIBUTES oa;
    HANDLE k;
    union { KEY_VALUE_PARTIAL_INFORMATION i; BYTE b[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 64]; } v;
    ULONG got, x = 0;
    NTSTATUS st;
    while (b && img->Buffer[b - 1] != '\\') b--;
    if (e - b > 120) return FALSE;
    for (i = 0; pre[i]; i++) path[n++] = pre[i];
    for (i = b; i < e; i++) path[n++] = img->Buffer[i];
    path[n] = 0;
    kn.Buffer = path; kn.Length = (USHORT)(n * sizeof(WCHAR)); kn.MaximumLength = kn.Length + sizeof(WCHAR);
    vn.Buffer = (PWSTR)L"GlobalFlag"; vn.Length = 10 * sizeof(WCHAR); vn.MaximumLength = vn.Length + sizeof(WCHAR);
    InitializeObjectAttributes(&oa, &kn, OBJ_CASE_INSENSITIVE, NULL, NULL);
    if (NtOpenKey(&k, KEY_QUERY_VALUE, &oa) < 0) return FALSE;
    st = NtQueryValueKey(k, &vn, KeyValuePartialInformation, &v, sizeof(v) - 2, &got);
    NtClose(k);
    if (st < 0) return FALSE;
    if (v.i.Type == REG_DWORD && v.i.DataLength == 4) { *out = *(ULONG *)v.i.Data; return TRUE; }
    if (v.i.Type == REG_SZ) {                        /* gflags may write "0x02000100" */
        const WCHAR *s = (const WCHAR *)v.i.Data;
        SIZE_T len = v.i.DataLength / sizeof(WCHAR);
        i = 0;
        if (len > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) i = 2;
        for (; i < len && s[i]; i++) {
            WCHAR c = lcw(s[i]);
            if (c >= '0' && c <= '9') x = x * 16 + (c - '0');
            else if (c >= 'a' && c <= 'f') x = x * 16 + (c - 'a' + 10);
            else return FALSE;
        }
        *out = x;
        return TRUE;
    }
    return FALSE;
}

static void quiet_verifier(void)
{
    LDR_DATA_TABLE_ENTRY *v = find_module(L"verifier.dll"), *nt = find_module(L"ntdll.dll");
    const BYTE *vb, *nb;
    SIZE_T vsize, nsize;
    IMAGE_NT_HEADERS *nh;
    IMAGE_SECTION_HEADER *sec;
    vrf_provider *desc = NULL;
    WORD i;
    ULONG gf;
    if (!v || !nt || env_set(L"VX_KEEP_VERIFIER")) return;
    vb = v->DllBase; nb = nt->DllBase;
    if (!(nh = RtlImageNtHeader((HMODULE)vb)) || !RtlImageNtHeader((HMODULE)nb)) return;
    vsize = nh->OptionalHeader.SizeOfImage;
    nsize = RtlImageNtHeader((HMODULE)nb)->OptionalHeader.SizeOfImage;
    /* the descriptor verifier.dll handed to Windows: in one of its writable
     * sections, with its own hook list and callbacks, and the fields Windows
     * fills in afterwards already filled in (a stack trace function in ntdll) */
    sec = IMAGE_FIRST_SECTION(nh);
    for (i = 0; i < nh->FileHeader.NumberOfSections && !desc; i++, sec++) {
        const BYTE *p = vb + sec->VirtualAddress, *end = p + sec->Misc.VirtualSize;
        if (!(sec->Characteristics & IMAGE_SCN_MEM_WRITE)) continue;
        for (; p + sizeof(vrf_provider) <= end; p += sizeof(void *)) {
            const vrf_provider *d = (const vrf_provider *)p;
            if (d->Length == sizeof(vrf_provider) && inside(d->ProviderDlls, vb, vsize) &&
                inside(d->ProviderDllLoadCallback, vb, vsize) && inside(d->RtlpGetStackTraceAddress, nb, nsize) &&
                d->VerifierImage) {
                if (desc) return;                    /* two candidates: not sure, leave it */
                desc = (vrf_provider *)d;
            }
        }
    }
    if (!desc) { trace("verifier.dll: descriptor not found, left as it is", NULL, NULL); return; }
    if (desc->VerifierFlags != VX_VERIFIER_FLAGS) {
        trace("verifier.dll: verifier checks chosen for this program, left as they are", NULL, NULL);
        return;
    }
    /* empty every hook list (verifier.dll's own code only reaches the old
     * functions through hooks that are now never installed) */
    {
        vrf_dll *dl = desc->ProviderDlls;
        SIZE_T k;
        for (k = 0; k < 64 && inside(dl, vb, vsize) && dl->name; k++, dl++) {
            if (!inside(dl->name, vb, vsize)) return;
            dl->thunks = g_no_thunks;
        }
        trace("verifier.dll: hooks switched off", NULL, NULL);
    }
    /* page heap: only if it was not asked for */
    if ((NtCurrentTeb()->Peb->NtGlobalFlag & FLG_HEAP_PAGE_ALLOCS) && ifeo_globalflag(&gf) && !(gf & FLG_HEAP_PAGE_ALLOCS)) {
        NtCurrentTeb()->Peb->NtGlobalFlag &= ~FLG_HEAP_PAGE_ALLOCS;
        trace("verifier.dll: page heap switched off", NULL, NULL);
    }
}

/* ---- one Windows version in the registry too --------------------------------
 * A version setting changes what GetVersionEx, RtlGetVersion and
 * VerifyVersionInfo report (kernelvx writes it into the PEB). Programs and
 * installers also read HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion
 * (CurrentBuild, ProductName, DisplayVersion, ...), often through Windows'
 * own DLLs (advapi32, shlwapi, .NET). Windows' verifier hooks the imports of
 * every DLL in the process, Windows' own included, for functions a provider
 * names, so this provider names ntdll's NtQueryValueKey: while the PEB says
 * another version than the real one, those values of that key are answered
 * from the PEB, the way that Windows itself would show them. Nothing else is
 * touched, and nothing at all without a version setting. */
typedef NTSTATUS (NTAPI *qvk_fn)(HANDLE, PUNICODE_STRING, KEY_VALUE_INFORMATION_CLASS, PVOID, ULONG, PULONG);
static NTSTATUS NTAPI hook_qvk(HANDLE key, PUNICODE_STRING name, KEY_VALUE_INFORMATION_CLASS cls, PVOID buf, ULONG len, PULONG res);
static HRESULT WINAPI hook_cci(REFCLSID clsid, IUnknown *outer, DWORD ctx, REFIID iid, void **out);
static HRESULT WINAPI hook_ccie(REFCLSID clsid, IUnknown *outer, DWORD ctx, COSERVERINFO *srv, DWORD n, MULTI_QI *mqi);
static HRESULT WINAPI hook_cspb(IUnknown *p, DWORD a, DWORD b, OLECHAR *c, DWORD d, DWORD e, RPC_AUTH_IDENTITY_HANDLE f, DWORD g);
/* the real functions, once redirected */
static void *g_real_qvk, *g_real_cci, *g_real_ccie, *g_real_cspb;

static ULONG g_real_build;            /* this Windows' build, from ntdll */


/* is the program told another version than the real one? */
static BOOL version_told(ULONG *maj, ULONG *min, ULONG *bld)
{
    vx_peb_version(maj, min, bld);
    return *maj != VX_KUSER_NT_MAJOR || *min != VX_KUSER_NT_MINOR ||
           (g_real_build && *bld != g_real_build);
}

static BOOL ueq(const UNICODE_STRING *u, const WCHAR *w)
{
    SIZE_T n = u->Length / sizeof(WCHAR), i;
    for (i = 0; i < n && w[i]; i++) if (lcw(u->Buffer[i]) != lcw(w[i])) return FALSE;
    return i == n && !w[i];
}

enum { V_CURVER, V_BUILD, V_BUILDNUM, V_MAJORNUM, V_MINORNUM, V_CSD, V_CSDBUILD, V_PRODUCT, V_EDITION,
       V_RELEASEID, V_DISPLAYVER, V_UBR, V_BUILDLAB, V_BUILDLABEX, V_COUNT };
static const WCHAR *g_vnames[V_COUNT] = { L"CurrentVersion", L"CurrentBuild", L"CurrentBuildNumber",
    L"CurrentMajorVersionNumber", L"CurrentMinorVersionNumber", L"CSDVersion", L"CSDBuildNumber", L"ProductName",
    L"EditionID", L"ReleaseId", L"DisplayVersion", L"UBR", L"BuildLab", L"BuildLabEx" };

/* HKLM\SOFTWARE\[Wow6432Node\]Microsoft\Windows NT\CurrentVersion ? */
static BOOL is_cv_key(HANDLE key)
{
    static const WCHAR pre[] = L"\\REGISTRY\\MACHINE\\SOFTWARE\\", suf[] = L"\\Microsoft\\Windows NT\\CurrentVersion";
    union { KEY_NAME_INFORMATION k; BYTE b[sizeof(KEY_NAME_INFORMATION) + 400]; } u;
    ULONG got = 0, n, i, np = sizeof(pre) / sizeof(WCHAR) - 1, ns = sizeof(suf) / sizeof(WCHAR) - 1;
    if (NtQueryKey(key, KeyNameInformation, &u, sizeof(u) - 2, &got) < 0) return FALSE;
    n = u.k.NameLength / sizeof(WCHAR);
    if (n != np - 1 + ns && n != np + 11 + ns) return FALSE;     /* "SOFTWARE" or "SOFTWARE\Wow6432Node" */
    if (n == np + 11 + ns)
        for (i = 0; i < 11; i++) if (lcw(u.k.Name[np + i]) != L"wow6432node"[i]) return FALSE;
    for (i = 0; i < np - 1; i++) if (lcw(u.k.Name[i]) != lcw(pre[i])) return FALSE;
    for (i = 0; i < ns; i++) if (lcw(u.k.Name[n - ns + i]) != lcw(suf[i])) return FALSE;
    return TRUE;
}

static SIZE_T wlen(const WCHAR *s) { SIZE_T n = 0; while (s[n]) n++; return n; }
static void wcat(WCHAR *d, SIZE_T cch, const WCHAR *s) { SIZE_T n = wlen(d); while (*s && n + 1 < cch) d[n++] = *s++; d[n] = 0; }
static void wnum(WCHAR *d, SIZE_T cch, ULONG v)
{
    WCHAR t[12];
    int n = 0;
    do { t[n++] = (WCHAR)('0' + v % 10); v /= 10; } while (v);
    while (n) { WCHAR c[2] = { t[--n], 0 }; wcat(d, cch, c); }
}


static NTSTATUS call_real_qvk(HANDLE key, PUNICODE_STRING name, KEY_VALUE_INFORMATION_CLASS cls, PVOID buf, ULONG len, PULONG res)
{
    qvk_fn f = (qvk_fn)g_real_qvk;
    return f ? f(key, name, cls, buf, len, res) : NtQueryValueKey(key, name, cls, buf, len, res);
}

/* the real string value (for the edition) */
static BOOL real_sz(HANDLE key, const WCHAR *vname, WCHAR *out, SIZE_T cch)
{
    union { KEY_VALUE_PARTIAL_INFORMATION i; BYTE b[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 200]; } v;
    UNICODE_STRING us;
    ULONG got, n, i;
    us.Buffer = (PWSTR)vname; us.Length = (USHORT)(wlen(vname) * sizeof(WCHAR)); us.MaximumLength = us.Length;
    out[0] = 0;
    if (call_real_qvk(key, &us, KeyValuePartialInformation, &v, sizeof(v) - 2, &got) < 0 || v.i.Type != REG_SZ) return FALSE;
    n = v.i.DataLength / sizeof(WCHAR);
    for (i = 0; i < n && i + 1 < cch && ((WCHAR *)v.i.Data)[i]; i++) out[i] = ((WCHAR *)v.i.Data)[i];
    out[i] = 0;
    return TRUE;
}

static BOOL has(const WCHAR *s, const WCHAR *w)
{
    SIZE_T i, j;
    for (i = 0; s[i]; i++) {
        for (j = 0; w[j] && s[i + j] && lcw(s[i + j]) == lcw(w[j]); j++) ;
        if (!w[j]) return TRUE;
    }
    return FALSE;
}

/* the value as the told Windows has it: type and data (FALSE: it has none) */
static BOOL fake_value(HANDLE key, int which, ULONG maj, ULONG min, ULONG bld, ULONG *type, BYTE *data, ULONG *size)
{
    WCHAR *w = (WCHAR *)data, ed[64];
    const vx_release *r = vx_find_release(bld);
    BOOL ten = maj >= 10;
    *type = REG_SZ;
    w[0] = 0;
    switch (which) {
    case V_CURVER:                          /* Windows 10 and 11 still say 6.3 here */
        if (ten) wcat(w, 64, L"6.3");
        else { wnum(w, 64, maj); wcat(w, 64, L"."); wnum(w, 64, min); }
        break;
    case V_BUILD: case V_BUILDNUM: wnum(w, 64, bld); break;
    case V_MAJORNUM: case V_MINORNUM:
        if (!ten) return FALSE;
        *type = REG_DWORD; *(ULONG *)data = which == V_MAJORNUM ? maj : min; *size = 4;
        return TRUE;
    case V_CSD: {
        const UNICODE_STRING *c = (const UNICODE_STRING *)(vx_peb() + VX_PEB_CSDSTR);
        SIZE_T k;
        if (!c->Length || !c->Buffer) return FALSE;
        for (k = 0; k < c->Length / sizeof(WCHAR) && k < 63; k++) w[k] = c->Buffer[k];
        w[k] = 0;
        break;
    }
    case V_CSDBUILD: return FALSE;           /* only the real Vista/7 have it: then not asked here */
    case V_EDITION: case V_PRODUCT: {
        const WCHAR *e;                      /* the edition, carried over to the told Windows */
        real_sz(key, L"EditionID", ed, 64);
        if (ten) {
            e = has(ed, L"Enterprise") ? L"Enterprise" : (has(ed, L"Home") || has(ed, L"Starter")) ? L"Home" : L"Pro";
            if (which == V_EDITION) wcat(w, 64, e[0] == 'P' ? L"Professional" : e[0] == 'H' ? L"Core" : L"Enterprise");
            /* Windows 11 too says "Windows 10" here; programs go by the build */
            else { wcat(w, 64, L"Windows 10 "); wcat(w, 64, e); }
        } else {
            if (which == V_EDITION) { wcat(w, 64, ed); break; }
            e = has(ed, L"Enterprise") ? L"Enterprise" : has(ed, L"Ultimate") ? L"Ultimate" :
                has(ed, L"HomePremium") ? L"Home Premium" : has(ed, L"HomeBasic") ? L"Home Basic" :
                has(ed, L"Starter") ? L"Starter" : L"Professional";
            if (maj == 6 && min == 0) { wcat(w, 64, L"Windows Vista (TM) "); if (e[0] == 'P') e = L"Business"; }
            else if (maj == 6 && min == 1) wcat(w, 64, L"Windows 7 ");
            else if (maj == 6 && min == 2) { wcat(w, 64, L"Windows 8 "); if (e[0] != 'E') e = L"Pro"; }
            else { wcat(w, 64, L"Windows 8.1 "); if (e[0] != 'E') e = L"Pro"; }
            wcat(w, 64, e);
        }
        break;
    }
    case V_RELEASEID: case V_DISPLAYVER:
        if (!ten || !r) return FALSE;
        wcat(w, 64, which == V_RELEASEID ? r->rel : r->disp);
        break;
    case V_UBR:
        if (!ten) return FALSE;
        *type = REG_DWORD; *(ULONG *)data = r ? r->ubr : 0; *size = 4;
        return TRUE;
    case V_BUILDLAB: case V_BUILDLABEX:
        if (r && r->lab && ten) wcat(w, 64, r->lab);
        else { wnum(w, 64, bld); wcat(w, 64, L".winmain.000000-0000"); }
        if (which == V_BUILDLABEX) {                    /* "19041.1.amd64fre.vb_release.191206-1406" */
            WCHAR t[96] = L"";
            SIZE_T k = 0;
            wnum(t, 96, bld);
            wcat(t, 96, sizeof(void *) == 8 ? L".1.amd64fre" : L".1.x86fre");
            while (w[k] && w[k] != '.') k++;
            wcat(t, 96, w + k);
            w[0] = 0;
            wcat(w, 64, t);
        }
        break;
    }
    *size = (ULONG)((wlen(w) + 1) * sizeof(WCHAR));
    return TRUE;
}

#if VX_OS >= 601
/* ---- TLS 1.2 in WinINet ------------------------------------------------------
 * Windows 7 and 8 have TLS 1.1 and 1.2, but Windows' network functions use
 * them by default only from 8.1 on (Microsoft Learn, WinHTTP option flags,
 * WINHTTP_OPTION_SECURE_PROTOCOLS; winhtvx does the same for WinHTTP). Most
 * servers accept nothing older, so a program made for Windows 10 that uses
 * WinINet cannot reach them (Spotify's setup: error 57). WinINet reads what
 * to use from "SecureProtocols" in Internet Settings: the programs VistaExt
 * runs find 1.1 and 1.2 switched on there. Nothing is written; every other
 * program, and Internet Explorer, keeps the PC's own setting, and a policy
 * (Software\Policies\...) stays as the administrator set it. */
#define TLS_11_12 0xA00u
static BOOL is_inet_key(HANDLE key)
{
    static const WCHAR suf[] = L"\\Microsoft\\Windows\\CurrentVersion\\Internet Settings", pol[] = L"\\Policies";
    union { KEY_NAME_INFORMATION k; BYTE b[sizeof(KEY_NAME_INFORMATION) + 600]; } u;
    ULONG got = 0, n, i, ns = sizeof(suf) / sizeof(WCHAR) - 1, np = sizeof(pol) / sizeof(WCHAR) - 1;
    if (NtQueryKey(key, KeyNameInformation, &u, sizeof(u) - 2, &got) < 0) return FALSE;
    n = u.k.NameLength / sizeof(WCHAR);
    if (n < ns + np) return FALSE;
    for (i = 0; i < ns; i++) if (lcw(u.k.Name[n - ns + i]) != lcw(suf[i])) return FALSE;
    for (i = 0; i < np && lcw(u.k.Name[n - ns - np + i]) == lcw(pol[i]); i++) ;
    return i < np;
}

static BOOL tls_value(HANDLE key, PUNICODE_STRING name, ULONG *value)
{
    union { KEY_VALUE_PARTIAL_INFORMATION i; BYTE b[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 8]; } v;
    ULONG got;
    NTSTATUS st;
    if (!is_inet_key(key)) return FALSE;
    st = call_real_qvk(key, name, KeyValuePartialInformation, &v, sizeof(v), &got);
    if (st == (NTSTATUS)0xC0000034) { *value = 0x80 | TLS_11_12; return TRUE; }          /* not set: TLS 1.0 to 1.2 */
    if (st < 0 || v.i.Type != REG_DWORD || v.i.DataLength != 4) return FALSE;
    *value = *(ULONG *)v.i.Data | TLS_11_12;
    return TRUE;
}
#endif

static NTSTATUS NTAPI hook_qvk(HANDLE key, PUNICODE_STRING name, KEY_VALUE_INFORMATION_CLASS cls, PVOID buf, ULONG len, PULONG res)
{
    ULONG maj, min, bld, type, size = 0, hdr, need, nl;
    BYTE data[160];
    int which = -1, i;
    /* only names of the lengths the 14 version values have go further
     * (3 UBR, 8 BuildLab, 9 EditionID/ReleaseId, 10, 11, 12, 14, 18, 25) */
    static const ULONG lengths = (1u << 3) | (1u << 8) | (1u << 9) | (1u << 10) | (1u << 11) | (1u << 12) | (1u << 14) |
                                 (1u << 18) | (1u << 25);
    if (name && name->Buffer && name->Length && name->Length < 64 && ((lengths >> (name->Length / sizeof(WCHAR))) & 1) &&
        version_told(&maj, &min, &bld))
        for (i = 0; i < V_COUNT; i++) if (ueq(name, g_vnames[i])) { which = i; break; }
    if (g_trace) {
        static LONG calls;
        if (name && name->Buffer && InterlockedIncrement(&calls) <= 40) trace_w("NtQueryValueKey", name->Buffer, name->Length / 2);
    }
#if VX_OS >= 601
    if (which < 0 && name && name->Buffer && name->Length == 30 && cls != KeyValueBasicInformation && ueq(name, L"SecureProtocols") &&
        (cls == KeyValueFullInformation || cls == KeyValuePartialInformation || cls == KeyValuePartialInformationAlign64) &&
        tls_value(key, name, (ULONG *)data)) {
        type = REG_DWORD;
        size = 4;
        trace("registry: TLS 1.1 and 1.2 are on for this program", NULL, NULL);
        goto answer;
    }
#endif
    if (which < 0 || (cls != KeyValueBasicInformation && cls != KeyValueFullInformation &&
                      cls != KeyValuePartialInformation && cls != KeyValuePartialInformationAlign64) ||
        !is_cv_key(key))
        return call_real_qvk(key, name, cls, buf, len, res);
    if (which == V_CSDBUILD && maj == 6 && min <= 1) return call_real_qvk(key, name, cls, buf, len, res);
    if (!fake_value(key, which, maj, min, bld, &type, data, &size)) return (NTSTATUS)0xC0000034;  /* not found */
    trace("registry: version value answered from the PEB", NULL, NULL);
#if VX_OS >= 601
answer:
#endif
    nl = name->Length;
    switch (cls) {
    case KeyValueBasicInformation:   hdr = FIELD_OFFSET(KEY_VALUE_BASIC_INFORMATION, Name); need = hdr + nl; break;
    case KeyValueFullInformation:    hdr = FIELD_OFFSET(KEY_VALUE_FULL_INFORMATION, Name); need = ((hdr + nl + 7) & ~7u) + size; break;
    case KeyValuePartialInformation: hdr = FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data); need = hdr + size; break;
    default:                         hdr = 8; need = hdr + size; break;      /* ...Align64: type, length, data */
    }
    if (res) *res = need;
    if (len < hdr) return (NTSTATUS)0xC0000023;                          /* STATUS_BUFFER_TOO_SMALL */
    {
        BYTE *o = buf;
        ULONG k;
        switch (cls) {
        case KeyValueBasicInformation: {
            KEY_VALUE_BASIC_INFORMATION *b = buf;
            b->TitleIndex = 0; b->Type = type; b->NameLength = nl;
            for (k = 0; k < nl && hdr + k < len; k++) o[hdr + k] = ((BYTE *)name->Buffer)[k];
            break;
        }
        case KeyValueFullInformation: {
            KEY_VALUE_FULL_INFORMATION *f = buf;
            ULONG off = (hdr + nl + 7) & ~7u;
            f->TitleIndex = 0; f->Type = type; f->NameLength = nl; f->DataOffset = off; f->DataLength = size;
            for (k = 0; k < nl && hdr + k < len; k++) o[hdr + k] = ((BYTE *)name->Buffer)[k];
            for (k = 0; k < size && off + k < len; k++) o[off + k] = data[k];
            break;
        }
        case KeyValuePartialInformation: {
            KEY_VALUE_PARTIAL_INFORMATION *p = buf;
            p->TitleIndex = 0; p->Type = type; p->DataLength = size;
            for (k = 0; k < size && hdr + k < len; k++) o[hdr + k] = data[k];
            break;
        }
        default:
            ((ULONG *)buf)[0] = type; ((ULONG *)buf)[1] = size;
            for (k = 0; k < size && hdr + k < len; k++) o[hdr + k] = data[k];
            break;
        }
    }
    return len < need ? STATUS_BUFFER_OVERFLOW : 0;
}

/* ---- and in WMI ------------------------------------------------------------
 * Win32_OperatingSystem comes from WMI's service, which knows nothing of the
 * program's setting. olevx (VistaExt's ole32 companion) wraps the WMI locator
 * a program creates, so the Version, BuildNumber, Caption and service pack of
 * the operating system objects it gets back match the told version too. The
 * hooks here catch the locators that Windows' own DLLs create for it (.NET's
 * System.Management, wbemdisp), and take the wrapper off again where COM
 * itself needs its own object (CoSetProxyBlanket). */
typedef void *(WINAPI *wrap_fn)(void *obj, REFIID iid);
static wrap_fn g_wrap, g_unwrap;
static BOOL wmi_hooks(void)
{
    static LONG tried;
    UNICODE_STRING dll;
    ANSI_STRING fn;
    HMODULE h = NULL;
    if (g_wrap) return TRUE;
    if (tried) return FALSE;
    /* Two threads may come here at once: both load it (the loader counts) and
     * find the same two functions. "tried" is set only when it failed. */
    dll.Buffer = (PWSTR)L"olevx.dll"; dll.Length = 9 * sizeof(WCHAR); dll.MaximumLength = dll.Length + 2;
    if (LdrLoadDll(NULL, NULL, &dll, &h) < 0 || !h) { tried = 1; return FALSE; }
    fn.Buffer = (PCHAR)"VxWmiUnwrap"; fn.Length = 11; fn.MaximumLength = 12;
    if (LdrGetProcedureAddress(h, &fn, 0, (void **)&g_unwrap) < 0) { tried = 1; return FALSE; }
    fn.Buffer = (PCHAR)"VxWmiWrap"; fn.Length = 9; fn.MaximumLength = 10;
    if (LdrGetProcedureAddress(h, &fn, 0, (void **)&g_wrap) < 0) { tried = 1; return FALSE; }
    return TRUE;
}

static const GUID g_clsid_locator = { 0x4590f811, 0x1d3a, 0x11d0, { 0x89, 0x1f, 0x00, 0xaa, 0x00, 0x4b, 0x2e, 0x24 } };
static BOOL guid_eq(const GUID *a, const GUID *b)
{
    const ULONG *x = (const ULONG *)a, *y = (const ULONG *)b;
    return x[0] == y[0] && x[1] == y[1] && x[2] == y[2] && x[3] == y[3];
}

typedef HRESULT (WINAPI *cci_fn)(REFCLSID, IUnknown *, DWORD, REFIID, void **);
typedef HRESULT (WINAPI *ccie_fn)(REFCLSID, IUnknown *, DWORD, COSERVERINFO *, DWORD, MULTI_QI *);
typedef HRESULT (WINAPI *cspb_fn)(IUnknown *, DWORD, DWORD, OLECHAR *, DWORD, DWORD, RPC_AUTH_IDENTITY_HANDLE, DWORD);

/* A setup that starts the program it has installed as the user, not as
 * administrator, has Explorer do it, and begins with the list of Explorer's
 * windows (NSIS' StdUtils, WiX' Burn; Raymond Chen, "How can I launch an
 * unelevated process from my elevated process"). VistaExt does not see that
 * start. So its service looks at the new program folders before: this waits
 * until it has ("LOOK", 30 s at most). */
static void ask_before_explorer(const GUID *clsid)
{
    static const GUID shell_windows = { 0x9BA05972, 0xF6A8, 0x11CF, { 0xA4, 0x42, 0x00, 0xA0, 0xC9, 0x0A, 0x8F, 0x39 } };
    WCHAR look[] = L"LOOK";
    if (!g_setup || !clsid || !guid_eq(clsid, &shell_windows)) return;
    trace("a setup asks for Explorer: the service looks at the new programs first", NULL, NULL);
    if (!ntpipe_tell(look, 5, 3000, 30000, TRUE)) trace("the service did not answer", NULL, NULL);
}

/* a watched setup, and any setup on Windows 8 (whose ole32 sends its programs to
 * combase.dll): nothing else of its COM calls is touched */
static HRESULT WINAPI hook_cci_watch(REFCLSID clsid, IUnknown *outer, DWORD ctx, REFIID iid, void **out)
{
    ask_before_explorer(clsid);
    return ((cci_fn)g_real_cci)(clsid, outer, ctx, iid, out);
}

static HRESULT WINAPI hook_cci(REFCLSID clsid, IUnknown *outer, DWORD ctx, REFIID iid, void **out)
{
    ULONG a, b, c;
    HRESULT hr;
    ask_before_explorer(clsid);
    hr = ((cci_fn)g_real_cci)(clsid, outer, ctx, iid, out);
    if (hr >= 0 && out && *out && clsid && guid_eq(clsid, &g_clsid_locator) && version_told(&a, &b, &c) && wmi_hooks())
        *out = g_wrap(*out, iid);
    return hr;
}

static HRESULT WINAPI hook_ccie(REFCLSID clsid, IUnknown *outer, DWORD ctx, COSERVERINFO *srv, DWORD n, MULTI_QI *mqi)
{
    ULONG a, b, c, i;
    HRESULT hr = ((ccie_fn)g_real_ccie)(clsid, outer, ctx, srv, n, mqi);
    if (hr >= 0 && mqi && clsid && guid_eq(clsid, &g_clsid_locator) && version_told(&a, &b, &c) && wmi_hooks())
        for (i = 0; i < n; i++) if (mqi[i].hr >= 0 && mqi[i].pItf) mqi[i].pItf = g_wrap(mqi[i].pItf, mqi[i].pIID);
    return hr;
}

static HRESULT WINAPI hook_cspb(IUnknown *p, DWORD a, DWORD b, OLECHAR *c, DWORD d, DWORD e, RPC_AUTH_IDENTITY_HANDLE f, DWORD g)
{
    if (p && g_unwrap) p = g_unwrap(p, NULL);
    return ((cspb_fn)g_real_cspb)(p, a, b, c, d, e, f, g);
}

/* ---- redirecting a Windows function, in this process only ---------------------
 * The DLL's export entry is pointed at VistaExt's function, so every DLL
 * loaded from now on (and GetProcAddress) gets it; DLLs already loaded get
 * their import entries changed. This does not change Windows' code (only
 * stub_hook below does, for NtQueryValueKey).
 * An export entry is 32 bits relative to the DLL: on x64 it points at a
 * small jump placed right after the DLL, which goes on to the function. */
static void *jump_near(BYTE *base, SIZE_T size, void *target)
{
#ifdef _WIN64
    static BYTE *pages[4], *owner[4];
    static SIZE_T used[4];
    unsigned i;
    BYTE *p = NULL;
    BYTE code[16] = { 0xFF, 0x25, 0, 0, 0, 0 };                    /* jmp [rip+0] */
    for (i = 0; i < 4 && owner[i] && owner[i] != base; i++) ;
    if (i == 4) return NULL;
    if (!owner[i]) {
        /* read and execute only: each jump is written through poke(), like
         * changes to Windows' own code (another thread may already run an
         * earlier jump on this page while one is added) */
        ULONG_PTR a = ((ULONG_PTR)base + size + 0xFFFF) & ~(ULONG_PTR)0xFFFF;
        for (; a < (ULONG_PTR)base + 0x7FFF0000; a += 0x10000) {
            void *q = (void *)a;
            SIZE_T sz = 4096;
            if (NtAllocateVirtualMemory(NtCurrentProcess(), &q, 0, &sz, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READ) >= 0) {
                pages[i] = q;
                owner[i] = base;
                break;
            }
        }
        if (!owner[i]) return NULL;
    }
    if (used[i] + 16 > 4096) return NULL;
    p = pages[i] + used[i];
    used[i] += 16;
    *(void **)(code + 6) = target;
    poke(p, code, 14);
    return p;
#else
    (void)base; (void)size;
    return target;
#endif
}

/* the export table's entry for a function of the DLL; NULL: not there, or
 * forwarded to another DLL. Read from the table itself: while a DLL is being
 * loaded, the loader must not be asked. LdrGetProcedureAddress runs the start
 * code of every loaded DLL that still waits for it (ntdll of Vista SP2,
 * disassembled), here before all they need is there: setupapi.dll was left
 * without its heap, in programs Vista's own compatibility layer loads it into. */
static DWORD *export_entry(BYTE *base, const char *name, DWORD *size)
{
    IMAGE_NT_HEADERS *nh = RtlImageNtHeader((HMODULE)base);
    IMAGE_DATA_DIRECTORY *dd;
    IMAGE_EXPORT_DIRECTORY *ed;
    DWORD *names, *funcs, i, rva;
    WORD *ords;
    if (!nh) return NULL;
    dd = nh->OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC ? &((IMAGE_NT_HEADERS64 *)nh)->OptionalHeader.DataDirectory[0]
                                                                  : &((IMAGE_NT_HEADERS32 *)nh)->OptionalHeader.DataDirectory[0];
    if (!dd->VirtualAddress) return NULL;
    ed = (void *)(base + dd->VirtualAddress);
    names = (DWORD *)(base + ed->AddressOfNames);
    ords = (WORD *)(base + ed->AddressOfNameOrdinals);
    funcs = (DWORD *)(base + ed->AddressOfFunctions);
    for (i = 0; i < ed->NumberOfNames; i++) {
        if (!seq((const char *)base + names[i], name)) continue;
        rva = funcs[ords[i]];
        if (rva >= dd->VirtualAddress && rva < dd->VirtualAddress + dd->Size) return NULL;    /* a forwarder */
        *size = nh->OptionalHeader.SizeOfImage;
        return &funcs[ords[i]];
    }
    return NULL;
}

/* point the export "name" of the DLL at "hook"; returns the real function.
 * *real is set first: once the export entry points at the hook, another
 * thread's GetProcAddress can reach it, and the hook calls *real. */
static void *export_hook(BYTE *base, const char *name, void *hook, void **real)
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
static void import_hook(void *const *real, void *const *hook, unsigned n)
{
    LIST_ENTRY *head = &NtCurrentTeb()->Peb->LdrData->InLoadOrderModuleList, *e;
    HMODULE self = NULL;
    unsigned i;
    RtlPcToFileHeader((void *)import_hook, (void **)&self);
    for (e = head->Flink; e && e != head; e = e->Flink) {
        LDR_DATA_TABLE_ENTRY *m = CONTAINING_RECORD(e, LDR_DATA_TABLE_ENTRY, InLoadOrderLinks);
        BYTE *base = m->DllBase;
        IMAGE_NT_HEADERS *nh;
        IMAGE_DATA_DIRECTORY *dir;
        IMAGE_IMPORT_DESCRIPTOR *id;
        if (!base || (HMODULE)base == self || !(nh = RtlImageNtHeader((HMODULE)base))) continue;
        dir = nh->OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC ? ((IMAGE_NT_HEADERS64 *)nh)->OptionalHeader.DataDirectory
                                                                       : ((IMAGE_NT_HEADERS32 *)nh)->OptionalHeader.DataDirectory;
        if (!dir[1].VirtualAddress) continue;
        for (id = (void *)(base + dir[1].VirtualAddress); id->Name; id++) {
            void **iat = (void **)(base + id->FirstThunk);
            for (; id->FirstThunk && *iat; iat++)
                for (i = 0; i < n; i++)
                    if (*iat == real[i]) {
                        poke(iat, &hook[i], sizeof(void *));
                        trace_w("import entry redirected in", m->BaseDllName.Buffer, m->BaseDllName.Length / 2);
                        break;
                    }
        }
    }
}

static void redirect(BYTE *dll, const char *name, void *hook, void **real)
{
    void *r = export_hook(dll, name, hook, real);
    if (!r) return;
    import_hook(&r, &hook, 1);
    trace("redirected", name, NULL);
}

/* a setup that is only watched (see ask_before_explorer) */
static void ole32_loaded(PVOID base, const UNICODE_STRING *full);
static void CALLBACK watch_notification(ULONG reason, LDR_DLL_NOTIFICATION_DATA *data, void *ctx)
{
    if (reason == 1 && data) ole32_loaded(data->Loaded.DllBase, data->Loaded.FullDllName);
}

static BOOL is_file(const UNICODE_STRING *full, const WCHAR *name)        /* (name: lower case) */
{
    SIZE_T n = full ? full->Length / sizeof(WCHAR) : 0, i, b = n;
    while (b && full->Buffer[b - 1] != '\\') b--;
    for (i = 0; name[i]; i++) if (b + i >= n || lcw(full->Buffer[b + i]) != name[i]) return FALSE;
    return b + i == n;
}

/* ---- TLS -----------------------------------------------------------------------
 * Windows 7 and 8: sspicli.dll has the functions (secur32.dll forwards there).
 * Programs told Windows 10 describe the TLS they want in a way these do not
 * know; secvx.dll translates (src/secvx/newcred.c).
 * Vista's own ends at TLS 1.0, which hardly any server accepts. Its functions
 * (secur32.dll; WinINet and WinHTTP get them from security.dll, which forwards
 * there) go to secvx.dll, which does the outgoing TLS connections itself and
 * gives everything else back to Windows. It is loaded when the first
 * credentials are asked for. VX_NO_TLS=1 leaves Windows' own. */
#if VX_OS < 601
#define SEC_LIST "../secvx/secur32.inc"
#define SEC_DLL  L"secur32.dll"
#else
#define SEC_LIST "../secvx/sspicli.inc"
#define SEC_DLL  L"sspicli.dll"
#endif
enum {
#define SEC_FN(name, ret, params, args) SEC_##name,
#include SEC_LIST
#undef SEC_FN
    SEC_COUNT
};
static void *g_sec_real[SEC_COUNT];
static const void *const *volatile g_sec;

static BOOL sec_on(int which)
{
    static volatile LONG failed;
    typedef const void *const *(WINAPI *init_fn)(void *const *);
    init_fn init;
    UNICODE_STRING dll;
    ANSI_STRING fn;
    HMODULE h = NULL;
    if (g_sec) return TRUE;
    /* (only these start something: a handle of secvx's cannot exist before) */
    if (failed || (which != SEC_AcquireCredentialsHandleA && which != SEC_AcquireCredentialsHandleW &&
                   which != SEC_InitSecurityInterfaceA && which != SEC_InitSecurityInterfaceW)) return FALSE;
    dll.Buffer = (PWSTR)L"secvx.dll"; dll.Length = 9 * sizeof(WCHAR); dll.MaximumLength = dll.Length + 2;
    fn.Buffer = (PCHAR)"VxSecInit"; fn.Length = 9; fn.MaximumLength = 10;
    if (LdrLoadDll(NULL, NULL, &dll, &h) < 0 || !h || LdrGetProcedureAddress(h, &fn, 0, (void **)&init) < 0) {
        trace("secvx.dll does not load: Windows' own TLS", NULL, NULL);
        failed = 1;
        return FALSE;
    }
    g_sec = init(g_sec_real);
    return TRUE;
}

#define SEC_FN(name, ret, params, args) \
    static ret WINAPI sec_##name params \
    { \
        return ((ret (WINAPI *) params)(sec_on(SEC_##name) ? g_sec[SEC_##name] : g_sec_real[SEC_##name])) args; \
    }
#include SEC_LIST
#undef SEC_FN

static void secur32_loaded(BYTE *base, const UNICODE_STRING *full)
{
    static const struct { const char *name; void *hook; } f[] = {
#define SEC_FN(name, ret, params, args) { #name, (void *)sec_##name },
#include SEC_LIST
#undef SEC_FN
    };
    void *real[SEC_COUNT], *hook[SEC_COUNT];
    unsigned i, n = 0;
    if (g_sec_real[0] || !base || !is_file(full, SEC_DLL) || env_set(L"VX_NO_TLS")) return;
    for (i = 0; i < SEC_COUNT; i++) {                      /* all or none */
        DWORD size, *entry = export_entry(base, f[i].name, &size);
        if (!entry) { trace("TLS stays Windows' own: not found:", f[i].name, NULL); g_sec_real[0] = NULL; return; }
        g_sec_real[i] = base + *entry;
    }
    for (i = 0; i < SEC_COUNT; i++)
        if (export_hook(base, f[i].name, f[i].hook, &g_sec_real[i])) { real[n] = g_sec_real[i]; hook[n++] = f[i].hook; }
    import_hook(real, hook, n);
    trace("TLS goes to secvx.dll", NULL, NULL);
}

#if VX_OS < 601
/* After SetDefaultDllDirectories (KB2533623), Vista's LoadLibraryEx refuses a
 * name without a folder together with LOAD_WITH_ALTERED_SEARCH_PATH (error 87;
 * measured on SP2). COM loads its objects that way, and Vista registers some
 * without a folder - the shortcut object: "shell32.dll". So a program that asks
 * for safe folders, as Inno Setup's setups do, gets no shortcuts. Microsoft Learn
 * calls that combination undefined; newer Windows looks in the default folders,
 * and so does this, for every DLL of the process that calls kernel32 itself. */
typedef HMODULE (WINAPI *lle_fn)(LPCWSTR, HANDLE, DWORD);
static void *g_real_lle;

static HMODULE WINAPI hook_lle(LPCWSTR name, HANDLE file, DWORD flags)
{
    HMODULE m = ((lle_fn)g_real_lle)(name, file, flags);
    const WCHAR *p = name;
    if (m || flags != LOAD_WITH_ALTERED_SEARCH_PATH || NtCurrentTeb()->LastErrorValue != ERROR_INVALID_PARAMETER || !p) return m;
    while (*p && *p != '\\' && *p != '/' && *p != ':') p++;
    return *p || p == name ? m : ((lle_fn)g_real_lle)(name, file, 0);
}

static void kernel32_loaded(PVOID base, const UNICODE_STRING *full)
{
    if (!g_real_lle && base && is_file(full, L"kernel32.dll")) redirect(base, "LoadLibraryExW", (void *)hook_lle, &g_real_lle);
}
#endif

/* ole32 arrives later: when it is loaded, before anything is linked to it */
static void ole32_loaded(PVOID base, const UNICODE_STRING *full)
{
#if VX_OS >= 602
    if (g_setup && !g_real_cci && base && is_file(full, L"combase.dll"))
        redirect(base, "CoCreateInstance", (void *)hook_cci_watch, &g_real_cci);
#endif
    if (g_real_cci || !base || !is_file(full, L"ole32.dll")) return;
    if (g_watch) { redirect(base, "CoCreateInstance", (void *)hook_cci_watch, &g_real_cci); return; }
    redirect(base, "CoCreateInstance", (void *)hook_cci, &g_real_cci);
    redirect(base, "CoCreateInstanceEx", (void *)hook_ccie, &g_real_ccie);
    redirect(base, "CoSetProxyBlanket", (void *)hook_cspb, &g_real_cspb);
}

/* NtQueryValueKey itself: its code in ntdll is a short system-call stub
 * that does not depend on where it runs, so it is copied, and the original
 * gets a jump to VistaExt's function at its start. Every caller then goes
 * through it, also code that kept the address from before (Windows' own DLLs
 * do). Only the known stub shapes of Vista and 7 are changed:
 *   x64:         mov r10,rcx / mov eax,N / syscall / ret
 *   x86:         mov eax,N / mov edx,7FFE0300h / call [edx] / ret 14h
 *   x86 (WOW64): mov eax,N / mov ecx,M (or xor ecx,ecx) / lea edx,[esp+4] /
 *                call fs:[0C0h] / add esp,4 / ret 14h
 * and Windows 8's 32-bit stub on 64-bit Windows (read from its SysWOW64\ntdll.dll):
 *   x86 (WOW64): mov eax,N / call fs:[0C0h] / ret n
 * (Windows 8's x64 stub has the x64 shape above.) */
static SIZE_T stub_length(const BYTE *p)
{
#ifdef _WIN64
    if (p[0] == 0x4C && p[1] == 0x8B && p[2] == 0xD1 && p[3] == 0xB8 && p[8] == 0x0F && p[9] == 0x05 && p[10] == 0xC3) return 11;
#else
    if (p[0] != 0xB8) return 0;
    if (p[5] == 0xBA && p[10] == 0xFF && p[11] == 0x12 && p[12] == 0xC2) return 15;               /* native */
    if (p[5] == 0xB9 && p[10] == 0x8D && p[11] == 0x54 && p[12] == 0x24 && p[13] == 0x04 && p[14] == 0x64 &&
        p[15] == 0xFF && p[16] == 0x15 && p[21] == 0x83 && p[22] == 0xC4 && p[23] == 0x04 && p[24] == 0xC2) return 27;
    if (p[5] == 0x33 && p[6] == 0xC9 && p[7] == 0x8D && p[8] == 0x54 && p[9] == 0x24 && p[10] == 0x04 && p[11] == 0x64 &&
        p[12] == 0xFF && p[13] == 0x15 && p[18] == 0x83 && p[19] == 0xC4 && p[20] == 0x04 && p[21] == 0xC2) return 24;
    if (p[5] == 0x64 && p[6] == 0xFF && p[7] == 0x15 && p[8] == 0xC0 && p[9] == 0 && p[10] == 0 && p[11] == 0 && p[12] == 0xC2) return 15;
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

BOOL stub_hook(BYTE *nt, const char *name, void *hook, void **real)
{
    ANSI_STRING fn;
    BYTE *p = NULL, *copy = NULL, *target, jmp[5];
    SIZE_T len, i, sz = 4096;
    ULONG old;
    LDR_DATA_TABLE_ENTRY *m = find_module(L"ntdll.dll");
    fn.Buffer = (PCHAR)name; fn.Length = (USHORT)slen(name); fn.MaximumLength = fn.Length + 1;
    if (!m || LdrGetProcedureAddress((HMODULE)nt, &fn, 0, (void **)&p) < 0 || !p) return FALSE;
    if (!(len = stub_length(p))) { trace("unknown code, left alone:", name, NULL); return FALSE; }
    /* the original stub, copied (it runs anywhere) */
    if (NtAllocateVirtualMemory(NtCurrentProcess(), (void **)&copy, 0, &sz, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) < 0)
        return FALSE;
    for (i = 0; i < len; i++) copy[i] = p[i];
    NtProtectVirtualMemory(NtCurrentProcess(), (void **)&copy, &sz, PAGE_EXECUTE_READ, &old);
    *real = copy;
    /* a 5-byte jump at its start: to the hook (x86), or to a jump to it
     * placed within 2 GB of ntdll (x64) */
    if (!(target = jump_near(nt, m->SizeOfImage, hook))) { *real = NULL; return FALSE; }
    jmp[0] = 0xE9;
    *(LONG *)(jmp + 1) = (LONG)(target - (p + 5));
    poke(p, jmp, 5);
    trace("its code now goes to VistaExt's:", name, NULL);
    return TRUE;
}

/* Windows 8: the map hook is in os_win8_maphook.c */

/* ---- watching a setup (registration "watch") --------------------------------
 * A setup that runs on this Windows by itself is not changed at all: no
 * import is rewritten, no version told, no kernelvx. It is registered only
 * so that every program it starts is looked at before it starts - a setup
 * often unpacks and starts a helper that cannot run by itself (Discord's
 * Update.exe). Every process start in Windows ends in NtCreateUserProcess,
 * also one made by Windows' own DLLs (ShellExecute): right before it,
 * VistaExt's service is asked (\\.\pipe\VistaExt "PREPARE setup <path>", as
 * kernelvx asks for the programs VistaExt runs) and registers the helper if
 * it needs VistaExt - or to watch it, if it is a setup's helper that runs
 * by itself. Only ntdll is used (this runs before kernel32 is loaded). */
typedef NTSTATUS (NTAPI *cup_fn)(PHANDLE, PHANDLE, ACCESS_MASK, ACCESS_MASK, PVOID, PVOID, ULONG, ULONG, PVOID, PVOID, PVOID);
static void *g_real_cup;

/* "PREPARE [setup ]<path>" to VistaExt's service; the answer means it is done.
 * It acts as this program (the file work is this user's) and bounds its own
 * work (5 s for its lock, then the registration): 30 s at most for all of it. */
static void ask_service(const WCHAR *path, SIZE_T n)
{
    WCHAR req[MAX_PATH + 32];
    ULONG k;
    if (n > MAX_PATH) return;
    k = ntpipe_add(req, 0, MAX_PATH + 32, g_setup ? L"PREPARE setup " : L"PREPARE ", 20);
    k = ntpipe_add(req, k, MAX_PATH + 32, path, (ULONG)n);
    if (!ntpipe_tell(req, k + 1, 3000, 30000, TRUE)) trace("the service did not answer", NULL, NULL);
}

/* ---- automatic error reports (the service: src/vxauto/reports.c) -------------
 * Each program VistaExt runs or watches says so when it starts ("RUNS"), so
 * that the service can wait for its end, and a setup or a program names each
 * program it has started that will not say so itself ("CHILD"). The service
 * opens the process before it answers, so even one that ends at once is seen
 * with its exit code. Nothing is sent while the reports are switched off
 * (HKLM\SOFTWARE\VistaExt "Reports" = 0), and a service that is busy or not
 * there is not waited for. */
#define TELL_MAX 900             /* characters of a message (the service takes 1023) */
static BOOL g_reports;

static BOOL reports_on(void)
{
    static const WCHAR keyname[] = L"\\Registry\\Machine\\SOFTWARE\\VistaExt", value[] = L"Reports";
    UNICODE_STRING kn, vn;
    OBJECT_ATTRIBUTES oa;
    HANDLE k;
    ULONG_PTR buf[8];
    KEY_VALUE_PARTIAL_INFORMATION *v = (void *)buf;
    ULONG got;
    BOOL on = TRUE;
    kn.Buffer = (PWSTR)keyname;
    kn.Length = sizeof(keyname) - sizeof(WCHAR);
    kn.MaximumLength = sizeof(keyname);
    InitializeObjectAttributes(&oa, &kn, OBJ_CASE_INSENSITIVE, NULL, NULL);
    if (NtOpenKey(&k, KEY_QUERY_VALUE, &oa) < 0) return FALSE;
    vn.Buffer = (PWSTR)value;
    vn.Length = sizeof(value) - sizeof(WCHAR);
    vn.MaximumLength = sizeof(value);
    if (NtQueryValueKey(k, &vn, KeyValuePartialInformation, buf, sizeof(buf), &got) >= 0 && v->Type == REG_DWORD &&
        v->DataLength == 4) on = *(ULONG *)v->Data != 0;
    NtClose(k);
    return on;
}

/* the kind of this program, in one letter: w watched only, s setup, m in memory */
static void tell_started(void)
{
    static WCHAR req[TELL_MAX];                       /* (once, before the program has threads) */
    const UNICODE_STRING *c = &NtCurrentTeb()->Peb->ProcessParameters->CommandLine;
    ULONG k = ntpipe_add(req, 0, TELL_MAX, g_watch ? L"RUNS w " : g_setup ? L"RUNS s " : L"RUNS m ", 8);
    k = ntpipe_add(req, k, TELL_MAX, c->Buffer, c->Length / sizeof(WCHAR));
    ntpipe_tell(req, k + 1, 200, 2000, FALSE);
}

static void tell_child(HANDLE process, const WCHAR *cmd, SIZE_T n)
{
    WCHAR req[TELL_MAX];
    ULONG k;
    PROCESS_BASIC_INFORMATION pbi;
    if (NtQueryInformationProcess(process, ProcessBasicInformation, &pbi, sizeof(pbi), NULL) < 0) return;
    k = ntpipe_add(req, 0, TELL_MAX, L"CHILD ", 6);
    k = ntpipe_num(req, k, TELL_MAX, (ULONG_PTR)pbi.UniqueProcessId);
    k = ntpipe_add(req, k, TELL_MAX, L" ", 1);
    k = ntpipe_add(req, k, TELL_MAX, cmd, (ULONG)n);
    ntpipe_tell(req, k + 1, 200, 2000, FALSE);
}

/* already registered for VistaExt (its exact path)? then there is nothing to
 * ask. ask: one that is only watched is asked about again: it may be registered
 * by its path alone (vxp_expect_squirrel), and need more than watching. */
static BOOL child_registered(const WCHAR *path, SIZE_T n, BOOL ask)
{
    static const WCHAR keyname[] = L"\\Registry\\Machine\\SOFTWARE\\VistaExt\\Memory";
    UNICODE_STRING kn, vn;
    OBJECT_ATTRIBUTES oa;
    HANDLE k;
    BYTE buf[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 16];
    ULONG got;
    NTSTATUS st;
    kn.Buffer = (PWSTR)keyname;
    kn.Length = sizeof(keyname) - sizeof(WCHAR);
    kn.MaximumLength = sizeof(keyname);
    InitializeObjectAttributes(&oa, &kn, OBJ_CASE_INSENSITIVE, NULL, NULL);
    if (NtOpenKey(&k, KEY_QUERY_VALUE, &oa) < 0) return FALSE;
    vn.Buffer = (PWSTR)path;
    vn.Length = vn.MaximumLength = (USHORT)(n * sizeof(WCHAR));
    st = NtQueryValueKey(k, &vn, KeyValuePartialInformation, buf, sizeof(buf), &got);
    if (st == (NTSTATUS)0xC0000034) { /* not there: a short path is registered under its long one */
        static RTL_SRWLOCK lock = RTL_SRWLOCK_INIT;
        static WCHAR lp[MAX_PATH + 4];
        UNICODE_STRING lv;
        RtlAcquireSRWLockExclusive(&lock);
        if (long_path(&vn, lp, MAX_PATH + 4, &lv)) st = NtQueryValueKey(k, &lv, KeyValuePartialInformation, buf, sizeof(buf), &got);
        RtlReleaseSRWLockExclusive(&lock);
    }
    NtClose(k);
    if (ask && st >= 0 && data_is((KEY_VALUE_PARTIAL_INFORMATION *)buf, "watch")) return FALSE;
    return st >= 0 || st == STATUS_BUFFER_OVERFLOW;
}

/* a text of the new process's parameters: until they are normalized, its
 * buffer is an offset from the block */
static const WCHAR *params_text(const RTL_USER_PROCESS_PARAMETERS *pp, const UNICODE_STRING *t)
{
    return pp->Flags & 1 ? t->Buffer : (const WCHAR *)((const BYTE *)pp + (ULONG_PTR)t->Buffer);
}

/* Every process start in Windows ends here, also one made by Windows' own
 * DLLs (ShellExecute, COM): right before it, VistaExt's service is asked
 * about the program, with the path Windows resolved. Windows' own programs
 * and programs already registered are not asked about. (An elevated start
 * through ShellExecute "runas" is made by Windows' AppInfo service, not
 * here: shellvx asks for it.) */
static NTSTATUS NTAPI watch_cup(PHANDLE ph, PHANDLE th, ACCESS_MASK pa, ACCESS_MASK ta, PVOID poa, PVOID toa, ULONG pf,
                                ULONG tf, PVOID params, PVOID info, PVOID attrs)
{
    RTL_USER_PROCESS_PARAMETERS *pp = params;
    BOOL tell = FALSE;
    NTSTATUS st;
    if (pp && pp->ImagePathName.Length) {
        UNICODE_STRING img;
        const WCHAR *b = params_text(pp, &pp->ImagePathName);
        SIZE_T n = pp->ImagePathName.Length / sizeof(WCHAR), pre = nt_prefix(b, n);
        b += pre; n -= pre;
        img.Buffer = (PWSTR)b;
        img.Length = img.MaximumLength = (USHORT)(n * sizeof(WCHAR));
        if (n > 7 && b[1] == ':') {
            if (in_windows(&img)) tell = g_setup;                   /* a setup's msiexec, regsvr32, cmd ... */
            else if (!child_registered(b, n, TRUE)) {
                trace_w("a program about to start:", b, n);
                ask_service(b, n);
                tell = !child_registered(b, n, FALSE);                     /* (a registered one says so itself) */
            }
        }
    }
    st = ((cup_fn)g_real_cup)(ph, th, pa, ta, poa, toa, pf, tf, params, info, attrs);
    /* its first thread does not run yet (Windows starts it afterwards) */
    if (st >= 0 && tell && g_reports)
        tell_child(*ph, params_text(pp, &pp->CommandLine), pp->CommandLine.Length / sizeof(WCHAR));
    return st;
}

static void watch_hook(void)
{
    LDR_DATA_TABLE_ENTRY *nt = find_module(L"ntdll.dll");
    if (nt) stub_hook(nt->DllBase, "NtCreateUserProcess", (void *)watch_cup, &g_real_cup);
}

/* ---- the real version for Internet Explorer's DLLs -----------------------------
 * The told version is in the PEB, so Windows' own DLLs are told it too. That is
 * harmless for DLLs made for this one Windows. Internet Explorer 10 and 11 are
 * the same files on Windows 7 and 8, and take other ways on each: told Windows
 * 10 on Windows 7, WinINet cannot open a connection at all (Spotify's setup,
 * error codes 50 and 52), and every program that downloads with it has that.
 * So what these DLLs ask for the version is answered with this Windows' own. */
typedef BOOL (WINAPI *gva_fn)(OSVERSIONINFOA *);
typedef BOOL (WINAPI *gvw_fn)(OSVERSIONINFOW *);
typedef NTSTATUS (NTAPI *rgv_fn)(OSVERSIONINFOW *);
typedef DWORD (WINAPI *gv_fn)(void);
static void *g_real_gva, *g_real_gvw, *g_real_rgv, *g_real_gv;
static USHORT g_real_csd;             /* service pack << 8, from the PEB before anything changes it */

static void real_fields(OSVERSIONINFOW *v, BOOL wide)
{
    static const char sp[] = "Service Pack ";
    ULONG maj, min, bld, i = 0, n = wide ? sizeof(OSVERSIONINFOEXW) : sizeof(OSVERSIONINFOEXA);
    if (!version_told(&maj, &min, &bld)) return;
    v->dwMajorVersion = VX_KUSER_NT_MAJOR;
    v->dwMinorVersion = VX_KUSER_NT_MINOR;
    v->dwBuildNumber = g_real_build;
    if (g_real_csd >> 8)
        for (; i < sizeof(sp); i++) {
            char c = i < sizeof(sp) - 1 ? sp[i] : (char)('0' + (g_real_csd >> 8) % 10);
            if (wide) v->szCSDVersion[i] = c; else ((OSVERSIONINFOA *)v)->szCSDVersion[i] = c;
        }
    if (wide) v->szCSDVersion[i] = 0; else ((OSVERSIONINFOA *)v)->szCSDVersion[i] = 0;
    if (v->dwOSVersionInfoSize < n) return;
    if (wide) ((OSVERSIONINFOEXW *)v)->wServicePackMajor = g_real_csd >> 8;
    else ((OSVERSIONINFOEXA *)v)->wServicePackMajor = g_real_csd >> 8;
}

static BOOL WINAPI ie_gva(OSVERSIONINFOA *v)
{
    if (!((gva_fn)g_real_gva)(v)) return FALSE;
    real_fields((OSVERSIONINFOW *)v, FALSE);
    return TRUE;
}

static BOOL WINAPI ie_gvw(OSVERSIONINFOW *v)
{
    if (!((gvw_fn)g_real_gvw)(v)) return FALSE;
    real_fields(v, TRUE);
    return TRUE;
}

static NTSTATUS NTAPI ie_rgv(OSVERSIONINFOW *v)
{
    NTSTATUS st = ((rgv_fn)g_real_rgv)(v);
    if (st >= 0) real_fields(v, TRUE);
    return st;
}

static DWORD WINAPI ie_gv(void)
{
    ULONG a, b, c;
    return version_told(&a, &b, &c) ? g_real_build << 16 | VX_KUSER_NT_MINOR << 8 | VX_KUSER_NT_MAJOR : ((gv_fn)g_real_gv)();
}

static void real_version_for(BYTE *base, const UNICODE_STRING *full)
{
    static const WCHAR *const dlls[] = { L"wininet.dll", L"iertutil.dll", L"urlmon.dll", L"ieframe.dll", L"mshtml.dll", L"jscript9.dll" };
    static const struct { const char *name; void *hook; void **real; } f[] = {
        { "GetVersionExA", (void *)ie_gva, &g_real_gva }, { "GetVersionExW", (void *)ie_gvw, &g_real_gvw },
        { "RtlGetVersion", (void *)ie_rgv, &g_real_rgv }, { "GetVersion", (void *)ie_gv, &g_real_gv },
    };
    IMAGE_NT_HEADERS *nh;
    IMAGE_IMPORT_DESCRIPTOR *id;
    IMAGE_DATA_DIRECTORY *dir;
    SIZE_T n = full ? full->Length / sizeof(WCHAR) : 0, b = n, i;
    unsigned d, k;
    while (b && full->Buffer[b - 1] != '\\') b--;
    for (d = 0; d < sizeof(dlls) / sizeof(dlls[0]); d++) {
        for (i = 0; dlls[d][i] && b + i < n && lcw(full->Buffer[b + i]) == dlls[d][i]; i++) ;
        if (!dlls[d][i] && b + i == n) break;
    }
    if (d == sizeof(dlls) / sizeof(dlls[0]) || !in_windows(full) || !(nh = RtlImageNtHeader((HMODULE)base))) return;
    dir = &nh->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir->VirtualAddress) return;
    for (id = (void *)(base + dir->VirtualAddress); id->Name; id++) {
        IMAGE_THUNK_DATA *names = (void *)(base + id->OriginalFirstThunk);
        void **iat = (void **)(base + id->FirstThunk);
        if (!id->OriginalFirstThunk) continue;
        for (; names->u1.AddressOfData; names++, iat++) {
            if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal) || *iat == (void *)names->u1.AddressOfData) continue;   /* (not resolved yet) */
            for (k = 0; k < sizeof(f) / sizeof(f[0]); k++) {
                if (*iat == f[k].hook || !seq((const char *)((IMAGE_IMPORT_BY_NAME *)(base + names->u1.AddressOfData))->Name, f[k].name)) continue;
                if (!*f[k].real) *f[k].real = *iat;
                poke(iat, &f[k].hook, sizeof(void *));
                trace_w("told this Windows' own version:", full->Buffer + b, n - b);
            }
        }
    }
}

#if VX_OS < 602
/* ---- token questions from Windows 8 -------------------------------------------
 * "Is this an app container?" came with Windows 8; Vista and 7 answer
 * "invalid parameter". Programs made for Windows 10 ask it, and so do
 * Windows' own DLLs: Internet Explorer 10 and 11 are the same files on 7 and
 * 8 and go by the version they are told, so InternetOpen fails in a program
 * told Windows 10 (Spotify's setup: "unable to connect", error code 50).
 * The answer is the one every desktop program gets from Windows 8 on.
 * Microsoft Learn, TOKEN_INFORMATION_CLASS: TokenIsAppContainer "nonzero if
 * the token is an app container token"; TokenAppContainerSid "if the token is
 * not associated with an app container ... points to NULL";
 * TokenAppContainerNumber "for tokens that are not app container tokens,
 * this value is zero". */
typedef NTSTATUS (NTAPI *qit_fn)(HANDLE, ULONG, PVOID, ULONG, PULONG);
static void *g_real_qit;

static NTSTATUS NTAPI hook_qit(HANDLE token, ULONG cls, PVOID buf, ULONG len, PULONG ret)
{
    qit_fn real = (qit_fn)g_real_qit;
    NTSTATUS st = real(token, cls, buf, len, ret);
    ULONG type, got, need = cls == 31 /* TokenAppContainerSid */ ? sizeof(PVOID) : sizeof(ULONG), i;
    if (st != (NTSTATUS)0xC0000003 /* STATUS_INVALID_INFO_CLASS */ ||
        (cls != 29 /* TokenIsAppContainer */ && cls != 31 && cls != 32 /* TokenAppContainerNumber */)) return st;
    /* a real token, that may be asked? (Windows looks at the question first) */
    if ((st = real(token, 8 /* TokenType */, &type, sizeof(type), &got)) < 0) return st;
    if (ret) *ret = need;
    if (!buf || len < need) return (NTSTATUS)0xC0000023;             /* STATUS_BUFFER_TOO_SMALL */
    for (i = 0; i < need; i++) ((BYTE *)buf)[i] = 0;
    return 0;
}
#endif

static void version_hooks(void)
{
    LDR_DATA_TABLE_ENTRY *nt = find_module(L"ntdll.dll"), *ole = find_module(L"ole32.dll");
    if (nt) stub_hook(nt->DllBase, "NtQueryValueKey", (void *)hook_qvk, &g_real_qvk);
#if VX_OS < 602
    if (nt) stub_hook(nt->DllBase, "NtQueryInformationToken", (void *)hook_qit, &g_real_qit);
#endif
    if (ole) ole32_loaded(ole->DllBase, &ole->FullDllName);
    if ((ole = find_module(SEC_DLL))) secur32_loaded(ole->DllBase, &ole->FullDllName);
}

BOOL WINAPI DllMainCRTStartup(HINSTANCE inst, DWORD reason, LPVOID reserved)
{
    if (reason == DLL_PROCESS_VERIFIER) {
        if (reserved) *(vrf_provider **)reserved = &g_prov;
        g_trace = env_set(L"VX_TRACE");
        /* Safe Mode: Windows as it is, for every program */
        g_on = !VX_KUSER_SAFE_BOOT && registered();
        trace(g_on ? "on for this program" : "not registered for this program (or Safe Mode)", NULL, NULL);
        if (g_on && (g_reports = reports_on())) tell_started();
        if (g_on && g_watch) {
            /* watched only: nothing of the program is changed */
            g_on = FALSE;
            trace("watched only: programs it starts are looked at first", NULL, NULL);
            watch_hook();
            if (!env_set(L"VX_NO_REGHOOK")) LdrRegisterDllNotification(0, watch_notification, NULL, &g_cookie);
        } else if (g_on && !env_set(L"VX_NO_CHILDHOOK")) {
            /* a program VistaExt runs: every program it starts is looked at
             * first too (not only what it starts through CreateProcess) */
            watch_hook();
        }
        /* the verifier was switched on for VistaExt (by file name): keep it
         * out of the way also in programs of the same name that VistaExt
         * leaves alone */
        quiet_verifier();
        if (g_on) {
            ULONG a, b;
            RtlGetNtVersionNumbers(&a, &b, &g_real_build);
            g_real_build &= 0xFFFF;
            g_real_csd = *(USHORT *)(vx_peb() + VX_PEB_CSDNUM);
            if (!env_set(L"VX_NO_REGHOOK")) { g_hooks_on = TRUE; version_hooks(); }
#if VX_OS < 601
            correct_load_from();                  /* os_vista_actctx.c */
#endif
#if VX_OS >= 602                        /* os_win8_maphook.c */
            map_hook();
#endif
#if VX_OS == 601 || VX_OS == 602         /* os_win7_win8_apisetmap.c */
            extend_apiset_map();
#endif
            rewrite((BYTE *)NtCurrentTeb()->Peb->ImageBaseAddress);
            g_notified = LdrRegisterDllNotification(0, dll_notification, NULL, &g_cookie) >= 0;
        }
    }
    return TRUE;
}
