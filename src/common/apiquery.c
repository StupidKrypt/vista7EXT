/* apiquery.c - "is this API set here?", for IsApiSetImplemented (kernelvx) and
 * ApiSetQueryApiSetPresence (ntvx): one answer for both.
 *
 * A set is here when Windows' API-set map has it with a host DLL, or when
 * VistaExt's vxapi.dll has it (it exports the name of every set it has;
 * on Windows 7, 8 and 8.1 vxload also puts those into this process's map).
 * The map is the one the loader reads (PEB->ApiSetMap): version 2 on
 * Windows 7 and 8, version 4 on 8.1 (layouts: tools/apiset.py and
 * src/vxload/os_win7_win8_apisetmap.c); Vista has none.
 *
 * Microsoft Learn, IsApiSetImplemented: the "api-"/"ext-" prefix plays no
 * role; a versioned name ("ext-ms-win-core-x-l1-1-0") or a set's alias (the
 * name without its version, "api-ms-win-core-x") may be asked for; and where
 * no query mechanism exists, a name with a named group ("contract~group")
 * is not available. */
#include "vx.h"
#include "ntinternals.h"

#ifdef _WIN64
#define VX_PEB_APISETMAP 0x68
#else
#define VX_PEB_APISETMAP 0x38
#endif

static WCHAR lw(WCHAR c) { return c >= 'A' && c <= 'Z' ? (WCHAR)(c + 32) : c; }

/* the name without "api-"/"ext-" and ".dll", lower case; FALSE if unusable */
static BOOL core_name(const WCHAR *s, SIZE_T n, WCHAR *out, SIZE_T *outn)
{
    SIZE_T i;
    if (n > 4 && lw(s[n - 4]) == '.' && lw(s[n - 3]) == 'd' && lw(s[n - 2]) == 'l' && lw(s[n - 1]) == 'l') n -= 4;
    if (n > 4 && s[3] == '-' && ((lw(s[0]) == 'a' && lw(s[1]) == 'p' && lw(s[2]) == 'i') ||
                                 (lw(s[0]) == 'e' && lw(s[1]) == 'x' && lw(s[2]) == 't'))) { s += 4; n -= 4; }
    if (!n || n > 120) return FALSE;
    for (i = 0; i < n; i++) {
        if (s[i] == '~' || s[i] == '\\' || s[i] == '/') return FALSE;
        out[i] = lw(s[i]);
    }
    *outn = n;
    return TRUE;
}

/* where "-l<digits>-<digits>-<digits>" at the end starts, or 0 if the name
 * has no such ending */
static SIZE_T version_at(const WCHAR *q, SIZE_T n)
{
    int k;
    for (k = 0; k < 3; k++) {                                /* three numbers, read from the end */
        SIZE_T d = 0;
        while (n && q[n - 1] >= '0' && q[n - 1] <= '9') n--, d++;
        if (!d || !n) return 0;
        if (k < 2) { if (q[n - 1] != '-') return 0; n--; }
    }
    return n >= 3 && lw(q[n - 1]) == 'l' && q[n - 2] == '-' ? n - 2 : 0;
}
static BOOL is_versioned(const WCHAR *q, SIZE_T n) { return version_at(q, n) != 0; }

/* does a set's name (without prefix) answer the question? A versioned
 * question wants that name; an alias, any version of exactly that name
 * ("x" fits "x-l1-2-0", not "x-legacy-l1-1-0") */
static BOOL fits(const WCHAR *q, SIZE_T qn, BOOL versioned, const WCHAR *name, SIZE_T n)
{
    SIZE_T i;
    if (n < qn) return FALSE;
    for (i = 0; i < qn; i++) if (lw(name[i]) != q[i]) return FALSE;
    if (versioned) return n == qn;
    return version_at(name, n) == qn;
}

static BOOL in_map(const WCHAR *q, SIZE_T qn, BOOL versioned)
{
    const BYTE *m = *(const BYTE **)(vx_peb() + VX_PEB_APISETMAP);
    ULONG ver, count, i, j;
    if (!m) return FALSE;                                   /* Vista */
    ver = *(const ULONG *)m;
    if (ver == 2) {
        count = ((const ULONG *)m)[1];
        for (i = 0; i < count; i++) {
            const ULONG *e = (const ULONG *)(m + 8) + 3 * i;   /* NameOffset, NameLength, DataOffset */
            const ULONG *d = (const ULONG *)(m + e[2]);
            if (!fits(q, qn, versioned, (const WCHAR *)(m + e[0]), e[1] / sizeof(WCHAR))) continue;
            for (j = 0; j < d[0]; j++) if (d[1 + 4 * j + 3]) return TRUE;   /* a value (host) of some length */
        }
    } else if (ver == 4) {
        count = ((const ULONG *)m)[3];
        for (i = 0; i < count; i++) {
            const ULONG *e = (const ULONG *)(m + 16) + 6 * i;  /* Flags, NameOffset, NameLength, Alias..., DataOffset */
            const ULONG *d = (const ULONG *)(m + e[5]);         /* Flags, Count, values of 5 ULONGs */
            if (!fits(q, qn, versioned, (const WCHAR *)(m + e[1]), e[2] / sizeof(WCHAR))) continue;
            for (j = 0; j < d[1]; j++) if (d[2 + 5 * j + 4]) return TRUE;
        }
    }
    return FALSE;
}

/* vxapi.dll's export names: every set VistaExt has (lower case, with prefix).
 * It is installed next to the companion this code is in (System32, or
 * SysWOW64 for 32-bit programs; the Wine tests' program folder). */
static BOOL in_vxapi(const WCHAR *q, SIZE_T qn, BOOL versioned)
{
    WCHAR p[MAX_PATH], w[128];
    HMODULE self = NULL, h;
    DWORD sl;
    const BYTE *b;
    const IMAGE_NT_HEADERS *nt;
    const IMAGE_DATA_DIRECTORY *dd;
    const IMAGE_EXPORT_DIRECTORY *ed;
    const DWORD *names;
    DWORD i;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            (LPCWSTR)(void *)in_vxapi, &self)) return FALSE;
    sl = GetModuleFileNameW(self, p, MAX_PATH);
    if (!sl || sl >= MAX_PATH - 16) return FALSE;
    while (sl && p[sl - 1] != '\\') sl--;
    if (!sl) return FALSE;
    p[sl] = 0;
    vx_wcscatn(p, L"vxapi.dll", MAX_PATH);
    if (!(h = GetModuleHandleW(p)) && !(h = LoadLibraryExW(p, NULL, LOAD_WITH_ALTERED_SEARCH_PATH))) return FALSE;
    b = (const BYTE *)h;
    nt = (const IMAGE_NT_HEADERS *)(b + ((const IMAGE_DOS_HEADER *)b)->e_lfanew);
    dd = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    if (!dd->VirtualAddress) return FALSE;
    ed = (const IMAGE_EXPORT_DIRECTORY *)(b + dd->VirtualAddress);
    names = (const DWORD *)(b + ed->AddressOfNames);
    for (i = 0; i < ed->NumberOfNames; i++) {
        const char *s = (const char *)b + names[i];
        SIZE_T n;
        if (!((s[0] == 'a' && s[1] == 'p' && s[2] == 'i') || (s[0] == 'e' && s[1] == 'x' && s[2] == 't')) || s[3] != '-') continue;
        for (n = 0; s[4 + n] && n < 127; n++) w[n] = (BYTE)s[4 + n];
        if (fits(q, qn, versioned, w, n)) return TRUE;
    }
    return FALSE;
}

BOOL vx_apiset_present(const WCHAR *name, SIZE_T len)
{
    WCHAR q[128];
    SIZE_T qn;
    BOOL versioned;
    if (!name || !core_name(name, len, q, &qn)) return FALSE;
    versioned = is_versioned(q, qn);
    return in_map(q, qn, versioned) || in_vxapi(q, qn, versioned);
}
