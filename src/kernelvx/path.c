/* kernelvx - PathCch* and PathAlloc* (Windows 8, api-ms-win-core-path-l1-1-0):
 * the length-checked, long-path-aware successors of shlwapi's Path*.
 *
 * Written from what Windows 8's own kernelbase.dll answers, not only from the
 * documentation: tests/path compares every function with a table of its
 * answers. Only '\' separates path parts ('/' does not), and these functions
 * look at text only, never at the disk.
 *
 * Different on purpose, where Windows 8 answers with a mistake:
 *  - a buffer one character too small for the final backslash: Windows leaves
 *    the backslash out and reports success; here ERROR_INSUFFICIENT_BUFFER;
 *  - ".." beyond the start of the path with ALLOW_LONG_PATHS: Windows leaves
 *    the removed part in the result; here the answer is that without the flag;
 *  - a result that fits while "a\.." written out would not (the buffer or
 *    MAX_PATH): Windows refuses;
 *  - a new extension that does not fit: Windows writes part of it and fails;
 *    here the path stays as it was;
 *  - the extension functions on paths over MAX_PATH: Windows refuses them. */
#include "../common/vx.h"

#define PATHCCH_ALLOW_LONG_PATHS                0x01
#define PATHCCH_FORCE_ENABLE_LONG_NAME_PROCESS  0x02
#define PATHCCH_FORCE_DISABLE_LONG_NAME_PROCESS 0x04
#define PATHCCH_DO_NOT_NORMALIZE_SEGMENTS       0x08
#define PATHCCH_ENSURE_IS_EXTENDED_LENGTH_PATH  0x10
#define PATHCCH_ENSURE_TRAILING_SLASH           0x20
#define PATHCCH_CANONICALIZE_SLASHES            0x40
#define PATHCCH_KNOWN_FLAGS                     0x7F
#define PATHCCH_MAX_CCH            0x8000
#define E_TOOSMALL   HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER)
#define E_TOOLONG    HRESULT_FROM_WIN32(ERROR_FILENAME_EXCED_RANGE)

/* ---- the parts of a path ------------------------------------------------------ */
static BOOL pre(const WCHAR *s, const WCHAR *p)          /* s begins with p (any case) */
{
    return !vx_wcsnicmp(s, p, vx_wcslen(p));
}

static BOOL drive(const WCHAR *s) { return (s[0] | 32) >= 'a' && (s[0] | 32) <= 'z' && s[1] == ':'; }

/* "\\?\Volume{xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx}" */
#define VOLUME_LEN 48
static BOOL volume(const WCHAR *s)
{
    SIZE_T i;
    if (!pre(s, L"\\\\?\\Volume{")) return FALSE;
    for (i = 11; i < VOLUME_LEN - 1; i++) {
        WCHAR c = s[i] | 32;
        if (i == 19 || i == 24 || i == 29 || i == 34 ? s[i] != '-'
                                                     : !((s[i] >= '0' && s[i] <= '9') || (c >= 'a' && c <= 'f'))) return FALSE;
    }
    return s[VOLUME_LEN - 1] == '}';
}

/* How many characters are the root, without the backslash that ends a share
 * or a volume name; 0: none.
 *   "C:" of "C:a", "C:\" of "C:\a", "\" of "\a", "\\server\share" of
 *   "\\server\share\a", and the same three behind "\\?\" or "\\?\UNC\".
 * *after: where the path goes on (past that backslash). */
static SIZE_T root_len(const WCHAR *s, SIZE_T *after)
{
    SIZE_T i, share;
    if (volume(s)) {
        i = VOLUME_LEN;
        if (s[i] == '\\') i++;
        *after = i;
        return i;
    }
    if (s[0] == '\\' && s[1] == '\\' && s[2] == '?' && !pre(s, L"\\\\?\\UNC\\")) {
        if (s[3] != '\\' || !drive(s + 4)) return *after = 0;
        return *after = s[6] == '\\' ? 7 : 6;
    }
    if (s[0] == '\\' && s[1] == '\\') {
        i = s[2] == '?' ? 8 : 2;
        while (s[i] && s[i] != '\\') i++;                /* the server */
        *after = i;
        if (!s[i]) return i;
        share = i + 1;
        for (*after = share; s[*after] && s[*after] != '\\'; ++*after) ;
        if (*after == share) return i;                   /* no share: "\\server\" */
        i = *after;
        if (s[i]) ++*after;
        return i;
    }
    if (drive(s)) return *after = s[2] == '\\' ? 3 : 2;
    return *after = s[0] == '\\';
}

/* "C:\", "\", "\\", "\\server", "\\server\share", a volume with its backslash */
static BOOL is_root(const WCHAR *s)
{
    SIZE_T after, r = root_len(s, &after);
    if (!r || s[r]) return FALSE;
    if (drive(s + (s[0] == '\\' && s[1] == '\\' && s[2] == '?' ? 4 : 0)) && s[r - 1] == ':') return FALSE;    /* "C:" */
    return !volume(s) || r > VOLUME_LEN;
}

/* where the extension's dot is, or the end: a space ends an extension */
static SIZE_T ext_at(const WCHAR *s)
{
    SIZE_T i, dot = (SIZE_T)-1;
    for (i = 0; s[i]; i++) {
        if (s[i] == '.') dot = i;
        else if (s[i] == '\\' || s[i] == ' ') dot = (SIZE_T)-1;
    }
    return dot == (SIZE_T)-1 ? i : dot;
}

/* path's length, if path is there and ends within cch characters */
static BOOL fits(const WCHAR *path, SIZE_T cch, SIZE_T *n)
{
    if (!path || !cch || cch > PATHCCH_MAX_CCH) return FALSE;
    for (*n = 0; *n < cch; ++*n) if (!path[*n]) return TRUE;
    return FALSE;
}

/* ---- "." and ".." --------------------------------------------------------------- */
/* The path without "." and ".." parts, in buf (room for its length + 2).
 * Nothing goes above the root; other parts stay as they are, empty ones too. */
static SIZE_T normalize(WCHAR *buf, const WCHAR *in, ULONG flags)
{
    SIZE_T o = 0, keep = 0, top = 0, l, i;               /* top: keep and the backslash after it */
    if (volume(in) && in[VOLUME_LEN] == '\\') keep = VOLUME_LEN;
    else if (drive(in) && in[2] == '\\') keep = 2;
    while (o < keep) buf[o++] = *in++;
    if (keep) top = keep + 1;
    if (!keep && in[0] == '\\' && in[1] == '\\') {       /* "\\server": both, also before ".." */
        buf[o++] = *in++;
        buf[o++] = *in++;
    }
    while (*in) {
        if (*in == '\\') { buf[o++] = *in++; continue; }
        for (l = 0; in[l] && in[l] != '\\'; l++) ;
        if (l == 1 && in[0] == '.') {
            if (in[1]) in += 2;                          /* ".\" */
            else {
                in++;
                if (o > top && !(o == 2 && buf[0] == '\\' && buf[1] == '\\')) o--;     /* "a\." -> "a" */
            }
            continue;
        }
        if (l == 2 && in[0] == '.' && in[1] == '.') {    /* one part back, with the backslash before it */
            in += 2;
            if (o == 2 && buf[0] == '\\' && buf[1] == '\\') { if (*in) in++; continue; }
            if (o <= top) { if (*in && (o > keep || !keep)) in++; continue; }
            o--;                                          /* the backslash before ".." */
            while (o > keep && buf[o - 1] != '\\') o--;
            if (o > keep) o--;
            continue;
        }
        for (i = 0; i < l; i++) buf[o++] = *in++;
    }
    /* dots at the very end are not part of a name (but "*." is a pattern) */
    if (!(flags & PATHCCH_DO_NOT_NORMALIZE_SEGMENTS))
        while (o > keep && buf[o - 1] == '.' && !(o > 1 && buf[o - 2] == '*')) o--;
    if (!o || (o == 2 && buf[1] == ':')) buf[o++] = '\\';   /* "" -> "\", "C:" -> "C:\" */
    buf[o] = 0;
    return o;
}

/* The flags. Windows 8 knows only ALLOW_LONG_PATHS; the others are Windows
 * 10's, from Microsoft's documentation (pathcch.h):
 *  - ALLOW_LONG_PATHS: results over MAX_PATH are allowed, and then get "\\?\";
 *  - CANONICALIZE_SLASHES: '/' counts as '\';
 *  - ENSURE_TRAILING_SLASH: the result ends in '\';
 *  - ENSURE_IS_EXTENDED_LENGTH_PATH: "C:\x" -> "\\?\C:\x", "\\srv\sh" ->
 *    "\\?\UNC\srv\sh" (a relative path stays as it is);
 *  - DO_NOT_NORMALIZE_SEGMENTS: dots at the end stay;
 *  - FORCE_ENABLE/DISABLE_LONG_NAME_PROCESS: Windows 10's process-wide
 *    setting, which this Windows does not have. Both at once are refused. */
static HRESULT canon(PWSTR out, SIZE_T cch, PCWSTR in, ULONG flags)
{
    const ULONG both = PATHCCH_FORCE_ENABLE_LONG_NAME_PROCESS | PATHCCH_FORCE_DISABLE_LONG_NAME_PROCESS;
    const WCHAR *prefix = L"";
    WCHAR *buf, *p;
    SIZE_T n, o, pl;
    HRESULT hr = S_OK;
    if (!out || !cch || cch > PATHCCH_MAX_CCH) return E_INVALIDARG;
    if (!in || (flags & ~PATHCCH_KNOWN_FLAGS) || (flags & both) == both) { *out = 0; return E_INVALIDARG; }
    n = vx_wcslen(in);
    if (n >= PATHCCH_MAX_CCH) { *out = 0; return E_TOOLONG; }
    /* the input without its prefix, then the result behind it */
    if (!(buf = HeapAlloc(GetProcessHeap(), 0, (2 * n + 8) * sizeof(WCHAR)))) { *out = 0; return E_OUTOFMEMORY; }
    p = buf + n + 4;
    if (pre(in, L"\\\\?\\UNC\\")) { buf[0] = buf[1] = '\\'; vx_memcpy(buf + 2, in + 8, (n - 8 + 1) * sizeof(WCHAR)); }
    else if (pre(in, L"\\\\?\\") && drive(in + 4)) vx_memcpy(buf, in + 4, (n - 4 + 1) * sizeof(WCHAR));
    else vx_memcpy(buf, in, (n + 1) * sizeof(WCHAR));
    if (flags & PATHCCH_CANONICALIZE_SLASHES) for (o = 0; buf[o]; o++) if (buf[o] == '/') buf[o] = '\\';
    o = normalize(p, buf, flags);
    if ((flags & PATHCCH_ENSURE_TRAILING_SLASH) && p[o - 1] != '\\') { p[o++] = '\\'; p[o] = 0; }
    if ((flags & PATHCCH_ENSURE_IS_EXTENDED_LENGTH_PATH) || ((flags & PATHCCH_ALLOW_LONG_PATHS) && o >= MAX_PATH)) {
        if (drive(p) && p[2] == '\\') prefix = L"\\\\?\\";
        else if (p[0] == '\\' && p[1] == '\\' && p[2] != '?') { prefix = L"\\\\?\\UNC\\"; p += 2; o -= 2; }
    }
    pl = vx_wcslen(prefix);
    if (pl + o >= MAX_PATH && !(flags & (PATHCCH_ALLOW_LONG_PATHS | PATHCCH_ENSURE_IS_EXTENDED_LENGTH_PATH))) hr = E_TOOLONG;
    else if (pl + o >= cch) hr = pl + o >= PATHCCH_MAX_CCH ? E_TOOLONG : E_TOOSMALL;
    if (hr) *out = 0;
    else {
        vx_memcpy(out, prefix, pl * sizeof(WCHAR));
        vx_memcpy(out + pl, p, (o + 1) * sizeof(WCHAR));
    }
    HeapFree(GetProcessHeap(), 0, buf);
    return hr;
}

VX_EXPORT HRESULT WINAPI vx_PathCchCanonicalizeEx(PWSTR out, SIZE_T cch, PCWSTR in, ULONG flags) { return canon(out, cch, in, flags); }
VX_EXPORT HRESULT WINAPI vx_PathCchCanonicalize(PWSTR out, SIZE_T cch, PCWSTR in) { return canon(out, cch, in, 0); }

/* ---- joining ---------------------------------------------------------------------- */
/* b on a: an absolute b alone; "\x" on a's root; else a\b */
static HRESULT combine(PWSTR out, SIZE_T cch, PCWSTR a, PCWSTR b, ULONG flags)
{
    SIZE_T la, lb, after;
    WCHAR *t;
    HRESULT hr;
    if (!out || !cch || cch > PATHCCH_MAX_CCH) return E_INVALIDARG;
    if (!a && !b) { *out = 0; return E_INVALIDARG; }
    if (!b || !*b) return canon(out, cch, a ? a : L"", flags);
    if (!a || !*a || drive(b) || (b[0] == '\\' && b[1] == '\\')) return canon(out, cch, b, flags);
    la = vx_wcslen(a);
    if (b[0] == '\\' && !(la = root_len(a, &after))) { *out = 0; return E_INVALIDARG; }
    lb = vx_wcslen(b);
    if (!(t = HeapAlloc(GetProcessHeap(), 0, (la + lb + 2) * sizeof(WCHAR)))) { *out = 0; return E_OUTOFMEMORY; }
    vx_memcpy(t, a, la * sizeof(WCHAR));
    if (b[0] == '\\') b++, lb--;
    if (t[la - 1] != '\\') t[la++] = '\\';
    vx_memcpy(t + la, b, (lb + 1) * sizeof(WCHAR));
    hr = canon(out, cch, t, flags);
    HeapFree(GetProcessHeap(), 0, t);
    return hr;
}

VX_EXPORT HRESULT WINAPI vx_PathCchCombineEx(PWSTR out, SIZE_T cch, PCWSTR a, PCWSTR b, ULONG flags) { return combine(out, cch, a, b, flags); }
VX_EXPORT HRESULT WINAPI vx_PathCchCombine(PWSTR out, SIZE_T cch, PCWSTR a, PCWSTR b) { return combine(out, cch, a, b, 0); }

/* like combine, but "\x" goes behind the path, not on its root */
VX_EXPORT HRESULT WINAPI vx_PathCchAppendEx(PWSTR path, SIZE_T cch, PCWSTR more, ULONG flags)
{
    WCHAR *t;
    HRESULT hr;
    SIZE_T n;
    if (!fits(path, cch, &n)) return E_INVALIDARG;
    if (!(t = HeapAlloc(GetProcessHeap(), 0, (n + 1) * sizeof(WCHAR)))) return E_OUTOFMEMORY;
    vx_memcpy(t, path, (n + 1) * sizeof(WCHAR));
    if (more && !(more[0] == '\\' && more[1] == '\\' && (more[2] != '?' || more[3] == '\\'))) while (*more == '\\') more++;
    hr = combine(path, cch, t, more, flags);
    HeapFree(GetProcessHeap(), 0, t);
    return hr;
}
VX_EXPORT HRESULT WINAPI vx_PathCchAppend(PWSTR path, SIZE_T cch, PCWSTR more) { return vx_PathCchAppendEx(path, cch, more, 0); }

/* ---- the final backslash ------------------------------------------------------------ */
VX_EXPORT HRESULT WINAPI vx_PathCchAddBackslashEx(PWSTR path, SIZE_T cch, PWSTR *end, SIZE_T *rem)
{
    SIZE_T n = 0;
    HRESULT hr = S_FALSE;
    if (end) *end = NULL;
    if (rem) *rem = 0;
    if (!path || !cch) return E_INVALIDARG;
    while (n < cch && path[n]) n++;
    if (n == cch) return E_INVALIDARG;
    if (n && path[n - 1] != '\\') {
        if (n + 1 >= cch) return E_TOOSMALL;
        path[n++] = '\\';
        path[n] = 0;
        hr = S_OK;
    }
    if (end) *end = path + n;
    if (rem) *rem = cch - n;
    return hr;
}
VX_EXPORT HRESULT WINAPI vx_PathCchAddBackslash(PWSTR path, SIZE_T cch) { return vx_PathCchAddBackslashEx(path, cch, NULL, NULL); }

/* (a root keeps its own; *end is where a final backslash is or was) */
VX_EXPORT HRESULT WINAPI vx_PathCchRemoveBackslashEx(PWSTR path, SIZE_T cch, PWSTR *end, SIZE_T *rem)
{
    SIZE_T n = 0;
    HRESULT hr = S_FALSE;
    if (end) *end = NULL;
    if (rem) *rem = 0;
    if (!path || !cch) return E_INVALIDARG;
    while (n < cch && path[n]) n++;
    if (n == cch) return E_INVALIDARG;
    if (n && path[n - 1] == '\\') {
        if (!is_root(path)) { path[n - 1] = 0; hr = S_OK; }
        n--;
    }
    if (end) *end = path + n;
    if (rem) *rem = cch - n;
    return hr;
}
VX_EXPORT HRESULT WINAPI vx_PathCchRemoveBackslash(PWSTR path, SIZE_T cch) { return vx_PathCchRemoveBackslashEx(path, cch, NULL, NULL); }

/* ---- taking parts off ------------------------------------------------------------------ */
VX_EXPORT HRESULT WINAPI vx_PathCchRemoveFileSpec(PWSTR path, SIZE_T cch)
{
    SIZE_T n, r, i, after;
    if (!fits(path, cch, &n)) return E_INVALIDARG;
    r = root_len(path, &after);
    for (i = n; i > r && path[i - 1] != '\\'; i--) ;
    if (i > r && path[i - 1] == '\\') i--;
    if (i > r && path[i - 1] == '\\') i--;               /* "a\\b": both, as Windows does */
    if (i == n) return S_FALSE;
    path[i] = 0;
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_PathCchStripToRoot(PWSTR path, SIZE_T cch)
{
    SIZE_T n, r, after;
    if (!fits(path, cch, &n)) return E_INVALIDARG;
    if (!(r = root_len(path, &after))) { *path = 0; return E_INVALIDARG; }
    if (!path[r]) return S_FALSE;
    path[r] = 0;
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_PathCchStripPrefix(PWSTR path, SIZE_T cch)
{
    SIZE_T n;
    if (!fits(path, cch, &n)) return E_INVALIDARG;
    if (pre(path, L"\\\\?\\UNC\\")) memmove(path + 2, path + 8, (n - 8 + 1) * sizeof(WCHAR));      /* \\server */
    else if (pre(path, L"\\\\?\\") && drive(path + 4)) memmove(path, path + 4, (n - 4 + 1) * sizeof(WCHAR));
    else return S_FALSE;
    return S_OK;
}

/* ---- extensions ---------------------------------------------------------------------------- */
VX_EXPORT HRESULT WINAPI vx_PathCchFindExtension(PCWSTR path, SIZE_T cch, PCWSTR *ext)
{
    SIZE_T n;
    if (!ext) return E_INVALIDARG;
    *ext = NULL;
    if (!fits(path, cch, &n)) return E_INVALIDARG;
    *ext = path + ext_at(path);
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_PathCchRemoveExtension(PWSTR path, SIZE_T cch)
{
    SIZE_T n, e;
    if (!fits(path, cch, &n)) return E_INVALIDARG;
    e = ext_at(path);
    if (e == n) return S_FALSE;
    path[e] = 0;
    return S_OK;
}

/* ext at path[at]: "q" or ".q"; nothing for "" and "." */
static HRESULT put_ext(PWSTR path, SIZE_T cch, SIZE_T at, PCWSTR ext)
{
    SIZE_T l = vx_wcslen(ext);
    if (!l) { path[at] = 0; return S_OK; }
    if (at + 1 + l >= cch) return E_TOOSMALL;
    path[at] = '.';
    vx_memcpy(path + at + 1, ext, (l + 1) * sizeof(WCHAR));
    return S_OK;
}

/* the extension without its dot; NULL if it is none */
static PCWSTR plain_ext(PCWSTR ext)
{
    PCWSTR p;
    if (!ext) return NULL;
    if (*ext == '.') ext++;
    for (p = ext; *p; p++) if (*p == '.' || *p == ' ' || *p == '\\') return NULL;
    return ext;
}

VX_EXPORT HRESULT WINAPI vx_PathCchAddExtension(PWSTR path, SIZE_T cch, PCWSTR ext)
{
    SIZE_T n;
    if (!fits(path, cch, &n) || !(ext = plain_ext(ext))) return E_INVALIDARG;
    if (ext_at(path) != n) return S_FALSE;
    return put_ext(path, cch, n, ext);
}

VX_EXPORT HRESULT WINAPI vx_PathCchRenameExtension(PWSTR path, SIZE_T cch, PCWSTR ext)
{
    SIZE_T n;
    if (!fits(path, cch, &n) || !(ext = plain_ext(ext))) return E_INVALIDARG;
    return put_ext(path, cch, ext_at(path), ext);
}

/* ---- questions ---------------------------------------------------------------------------------- */
VX_EXPORT BOOL WINAPI vx_PathCchIsRoot(PCWSTR path) { return path && *path && is_root(path); }

VX_EXPORT HRESULT WINAPI vx_PathCchSkipRoot(PCWSTR path, PCWSTR *after)
{
    SIZE_T a;
    if (!path || !*path || !after) return E_INVALIDARG;
    if (!root_len(path, &a)) return E_INVALIDARG;
    *after = path + a;
    return S_OK;
}

VX_EXPORT BOOL WINAPI vx_PathIsUNCEx(PCWSTR path, PCWSTR *server)
{
    SIZE_T at = 0;
    if (server) *server = NULL;
    if (!path) return FALSE;
    if (pre(path, L"\\\\?\\UNC\\")) at = 8;
    else if (path[0] == '\\' && path[1] == '\\' && path[2] != '?') at = 2;
    if (at && server) *server = path + at;
    return at != 0;
}

/* ---- results in memory of their own (LocalFree) ----------------------------------------------------- */
static HRESULT alloc_result(HRESULT hr, WCHAR *tmp, PWSTR *out)
{
    SIZE_T l;
    if (SUCCEEDED(hr)) {
        l = (vx_wcslen(tmp) + 1) * sizeof(WCHAR);
        if ((*out = LocalAlloc(LMEM_FIXED, l))) vx_memcpy(*out, tmp, l);
        else hr = E_OUTOFMEMORY;
    }
    HeapFree(GetProcessHeap(), 0, tmp);
    return hr;
}

static WCHAR *alloc_start(PWSTR *out, HRESULT *hr)
{
    WCHAR *t;
    *hr = E_INVALIDARG;
    if (!out) return NULL;
    *out = NULL;
    *hr = E_OUTOFMEMORY;
    if ((t = HeapAlloc(GetProcessHeap(), 0, PATHCCH_MAX_CCH * sizeof(WCHAR)))) *t = 0;
    return t;
}

VX_EXPORT HRESULT WINAPI vx_PathAllocCanonicalize(PCWSTR in, ULONG flags, PWSTR *out)
{
    HRESULT hr;
    WCHAR *t = alloc_start(out, &hr);
    return t ? alloc_result(canon(t, PATHCCH_MAX_CCH, in, flags), t, out) : hr;
}

VX_EXPORT HRESULT WINAPI vx_PathAllocCombine(PCWSTR a, PCWSTR b, ULONG flags, PWSTR *out)
{
    HRESULT hr;
    WCHAR *t = alloc_start(out, &hr);
    return t ? alloc_result(combine(t, PATHCCH_MAX_CCH, a, b, flags), t, out) : hr;
}
