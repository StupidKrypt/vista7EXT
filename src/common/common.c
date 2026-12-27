/* VistaExt - CRT replacements and layer (compatibility setting) parsing. */
#include "vx.h"
#include "releases.h"

/* The compiler may emit calls to these, so they keep their standard names.
 *
 * Sixteen bytes at a time with SSE2, which every processor has that runs these programs (the compiler uses it for them
 * anyway). They were "rep movsb" and "rep stosb" until 1.9.2: right for whole files on some processors, but those
 * take 30 to 40 ns to begin, whatever the size, and nearly everything copied here is a structure or a name. Measured on
 * a Ryzen 5900X: 16 bytes 37 ns, now 1.6; 1 KB 253 ns, now 14; 1 MB 242 us, now 28.
 *
 * memcpy is memmove: overlapping places are right in both. What a small size leaves over is read before anything is
 * written, and written last. */
#include <emmintrin.h>
#define LOAD(p)     _mm_loadu_si128((const __m128i *)(p))
#define STORE(p, x) _mm_storeu_si128((__m128i *)(p), x)
typedef ULONGLONG UNALIGNED u8_; typedef DWORD UNALIGNED u4_; typedef WORD UNALIGNED u2_;

void *memset(void *d, int c, size_t n)
{
    BYTE *p = d;
    __m128i x = _mm_set1_epi8((char)c);
    if (n >= 16) {
        BYTE *last = p + n - 16;
        STORE(p, x);
        p = (BYTE *)(((ULONG_PTR)p + 16) & ~(ULONG_PTR)15);
        for (; p + 64 <= last; p += 64) { STORE(p, x); STORE(p + 16, x); STORE(p + 32, x); STORE(p + 48, x); }
        for (; p < last; p += 16) STORE(p, x);
        STORE(last, x);
        return d;
    }
    if (n >= 8) { _mm_storel_epi64((__m128i *)p, x); _mm_storel_epi64((__m128i *)(p + n - 8), x); }
    else if (n >= 4) { *(u4_ *)p = *(u4_ *)(p + n - 4) = (DWORD)_mm_cvtsi128_si32(x); }
    else if (n) { p[0] = p[n >> 1] = p[n - 1] = (BYTE)c; }
    return d;
}
void *memmove(void *d, const void *s, size_t n)
{
    BYTE *p = d;
    const BYTE *q = s;
    if (n <= 16) {
        if (n >= 8) {
            __m128i a = _mm_loadl_epi64((const __m128i *)q), b = _mm_loadl_epi64((const __m128i *)(q + n - 8));
            _mm_storel_epi64((__m128i *)p, a); _mm_storel_epi64((__m128i *)(p + n - 8), b);
        } else if (n >= 4) {
            DWORD a = *(const u4_ *)q, b = *(const u4_ *)(q + n - 4);
            *(u4_ *)p = a; *(u4_ *)(p + n - 4) = b;
        } else if (n) {
            BYTE a = q[0], b = q[n >> 1], c = q[n - 1];
            p[0] = a; p[n >> 1] = b; p[n - 1] = c;
        }
        return d;
    }
    if (n <= 32) {
        __m128i a = LOAD(q), b = LOAD(q + n - 16);
        STORE(p, a); STORE(p + n - 16, b);
        return d;
    }
    if (p <= q || p >= q + n) {                     /* upwards */
        __m128i e = LOAD(q + n - 16);
        BYTE *end = p + n - 16;
        for (; n > 64; n -= 64, p += 64, q += 64) {
            __m128i x0 = LOAD(q), x1 = LOAD(q + 16), x2 = LOAD(q + 32), x3 = LOAD(q + 48);
            STORE(p, x0); STORE(p + 16, x1); STORE(p + 32, x2); STORE(p + 48, x3);
        }
        for (; n > 16; n -= 16, p += 16, q += 16) { __m128i x = LOAD(q); STORE(p, x); }
        STORE(end, e);
    } else {                                        /* from the end */
        __m128i e = LOAD(q);
        for (; n > 64; n -= 64) {
            __m128i x0 = LOAD(q + n - 16), x1 = LOAD(q + n - 32), x2 = LOAD(q + n - 48), x3 = LOAD(q + n - 64);
            STORE(p + n - 16, x0); STORE(p + n - 32, x1); STORE(p + n - 48, x2); STORE(p + n - 64, x3);
        }
        for (; n > 16; n -= 16) { __m128i x = LOAD(q + n - 16); STORE(p + n - 16, x); }
        STORE(p, e);
    }
    return d;
}
void *memcpy(void *d, const void *s, size_t n) { return memmove(d, s, n); }
int memcmp(const void *a, const void *b, size_t n)
{
    const BYTE *p = a, *q = b;
    for (; n >= 16 && _mm_movemask_epi8(_mm_cmpeq_epi8(LOAD(p), LOAD(q))) == 0xFFFF; n -= 16) { p += 16; q += 16; }
    for (; n; n--, p++, q++) if (*p != *q) return *p - *q;
    return 0;
}
#undef LOAD
#undef STORE

void *vx_memset(void *d, int c, SIZE_T n) { return memset(d, c, n); }
void *vx_memcpy(void *d, const void *s, SIZE_T n) { return memcpy(d, s, n); }

/* case folding for names and paths: ASCII directly, any other letter with
 * Windows' own upcase table (ntdll's RtlUpcaseUnicodeChar, every NT), so
 * that "C:\\Users\\Jürgen" and "C:\\USERS\\JÜRGEN" are the same path */
typedef WCHAR (NTAPI *upcase_fn)(WCHAR);
static WCHAR lw(WCHAR c)
{
    static upcase_fn up;
    if (c < 0x80) return (c >= 'A' && c <= 'Z') ? c + 32 : c;
    if (!up) up = (upcase_fn)(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlUpcaseUnicodeChar");
    return up ? up(c) : c;
}
static char  lc(char c)  { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }

SIZE_T vx_wcslen(const WCHAR *s) { SIZE_T n = 0; while (s[n]) n++; return n; }
SIZE_T vx_strlen(const char *s) { SIZE_T n = 0; while (s[n]) n++; return n; }
int vx_wcsicmp(const WCHAR *a, const WCHAR *b)
{
    while (*a && lw(*a) == lw(*b)) { a++; b++; }
    return lw(*a) - lw(*b);
}
int vx_wcsnicmp(const WCHAR *a, const WCHAR *b, SIZE_T n)
{
    for (; n; n--, a++, b++) {
        if (lw(*a) != lw(*b)) return lw(*a) - lw(*b);
        if (!*a) return 0;
    }
    return 0;
}
int vx_stricmp(const char *a, const char *b)
{
    while (*a && lc(*a) == lc(*b)) { a++; b++; }
    return lc(*a) - lc(*b);
}
int vx_strcmp(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}
int vx_wcscmp(const WCHAR *a, const WCHAR *b)
{
    while (*a && *a == *b) { a++; b++; }
    return (unsigned short)*a - (unsigned short)*b;
}
void vx_strcpyn(char *d, const char *s, SIZE_T cb)
{
    SIZE_T i = 0;
    if (!cb) return;
    for (; i + 1 < cb && s[i]; i++) d[i] = s[i];
    d[i] = 0;
}
void vx_wcscpyn(WCHAR *d, const WCHAR *s, SIZE_T cch)
{
    SIZE_T i = 0;
    if (!cch) return;
    for (; i + 1 < cch && s[i]; i++) d[i] = s[i];
    d[i] = 0;
}
void vx_wcscatn(WCHAR *d, const WCHAR *s, SIZE_T cch)
{
    SIZE_T n = vx_wcslen(d);
    if (n < cch) vx_wcscpyn(d + n, s, cch - n);
}

FARPROC vx_native(const WCHAR *module, const char *name)
{
    static int off = -1;     /* VX_NO_NATIVE=1: always use VistaExt's versions (testing) */
    HMODULE h;
    if (off < 0 || vx_tracing < 0) {
        DWORD e = GetLastError();
        if (off < 0) off = GetEnvironmentVariableW(L"VX_NO_NATIVE", NULL, 0) != 0;
        if (vx_tracing < 0) vx_tracing = GetEnvironmentVariableW(L"VX_TRACE", NULL, 0) != 0;
        SetLastError(e);
    }
    if (off) return NULL;
    h = GetModuleHandleW(module);
    if (!h) {
        /* Load non-KnownDLL system modules by full System32 path to prevent
         * DLL planting from the application's directory. */
        WCHAR p[MAX_PATH];
        UINT n = GetSystemDirectoryW(p, MAX_PATH - 48);
        if (n && n < MAX_PATH - 48) {
            p[n] = '\\';
            vx_wcscpyn(p + n + 1, module, MAX_PATH - n - 1);
            h = LoadLibraryExW(p, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
        } else {
            h = LoadLibraryW(module);
        }
    }
    return h ? GetProcAddress(h, name) : NULL;
}

/* KUSER_SHARED_DATA.NtMajorVersion / NtMinorVersion: the kernel's own copy,
 * which the per-program version setting does not change. */
void vx_real_version(DWORD *major, DWORD *minor)
{
    *major = VX_KUSER_NT_MAJOR;
    *minor = VX_KUSER_NT_MINOR;
}

const vx_osver vx_osvers[] = {
    { L"VISTA", L"Windows Vista SP2",  6, 0,  6002, 2, L"Service Pack 2" },
    { L"WIN7",  L"Windows 7 SP1",      6, 1,  7601, 1, L"Service Pack 1" },
    { L"WIN8",  L"Windows 8",          6, 2,  9200, 0, L"" },
    { L"WIN81", L"Windows 8.1",        6, 3,  9600, 0, L"" },
    { L"WIN10", L"Windows 10 (22H2)", 10, 0, 19045, 0, L"" },
    { L"WIN11", L"Windows 11 (23H2)", 10, 0, 22631, 0, L"" },
};
const int vx_osver_count = sizeof(vx_osvers) / sizeof(vx_osvers[0]);
const vx_osver vx_osver_real = { L"REAL", L"This Windows' own version", 0, 0, 0, 0, L"" };

static BOOL num(const WCHAR **s, DWORD *v, DWORD max)
{
    DWORD x = 0;
    const WCHAR *p = *s;
    if (*p < '0' || *p > '9') return FALSE;
    while (*p >= '0' && *p <= '9') { x = x * 10 + (*p - '0'); if (x > max) return FALSE; p++; }
    *v = x;
    *s = p;
    return TRUE;
}

void vx_cat_num(WCHAR *out, SIZE_T cch, ULONG_PTR v)
{
    WCHAR t[24];
    int n = 0;
    SIZE_T l = vx_wcslen(out);
    do { t[n++] = (WCHAR)('0' + v % 10); v /= 10; } while (v);
    while (n && l + 1 < cch) out[l++] = t[--n];
    out[l] = 0;
}

BOOL vx_parse_custom(const WCHAR *s, vx_osver *v, WCHAR *tok, SIZE_T ctok, WCHAR *csd, SIZE_T ccsd)
{
    DWORD ma, mi, b, sp = 0;
    if (vx_wcsnicmp(s, L"VER:", 4)) return FALSE;
    s += 4;
    if (!num(&s, &ma, 99) || ma < 5 || *s++ != '.' || !num(&s, &mi, 99) || *s++ != '.' || !num(&s, &b, 65535)) return FALSE;
    if (*s == '.') { s++; if (!num(&s, &sp, 9)) return FALSE; }
    if (*s && *s != ' ') return FALSE;
    tok[0] = 0;
    vx_wcscatn(tok, L"VER:", ctok);
    vx_cat_num(tok, ctok, ma); vx_wcscatn(tok, L".", ctok);
    vx_cat_num(tok, ctok, mi); vx_wcscatn(tok, L".", ctok);
    vx_cat_num(tok, ctok, b);
    csd[0] = 0;
    if (sp) {
        vx_wcscatn(tok, L".", ctok); vx_cat_num(tok, ctok, sp);
        vx_wcscatn(csd, L"Service Pack ", ccsd); vx_cat_num(csd, ccsd, sp);
    }
    v->token = tok;
    v->label = L"Custom";
    v->major = ma; v->minor = mi; v->build = b;
    v->spmajor = (WORD)sp;
    v->csd = csd;
    return TRUE;
}

/* Windows 10 and 11 name their releases; programs read these from the
 * registry (DisplayVersion, ReleaseId) next to the build number. */
const WCHAR *vx_release_name(DWORD build, const WCHAR **releaseid)
{
    const vx_release *r = vx_find_release(build);
    if (releaseid) *releaseid = r ? r->rel : NULL;
    return r ? r->disp : NULL;
}

void vx_parse_layer(const WCHAR *s, vx_layer *out)
{
    WCHAR tok[64];
    int i;
    vx_memset(out, 0, sizeof(*out));
    if (!s) return;
    while (*s) {
        SIZE_T n = 0;
        while (*s == ' ') s++;
        if (!*s) break;
        if (!vx_wcsnicmp(s, L"ARGS:", 5)) {      /* rest of the string */
            /* VistaExt's own Chromium setting switched the sandbox off until its
             * children ran on these Windows: up to 1.4 in the first form, up to 1.8.6 in
             * the others ("=1" is nobody else's). Read as today's, whoever asks. */
            static const struct { const WCHAR *was, *now; } old[] = {
                { L"--no-sandbox --disable-gpu --disable-gpu-compositing", VX_CHROMIUM_ARGS },
                { L"--no-sandbox=1 --disable-gpu --disable-gpu-compositing", VX_CHROMIUM_ARGS },
                { L"--no-sandbox=1", VX_CHROMIUM_GPU_ARGS },
                { L"--disable-gpu --disable-gpu-compositing", VX_CHROMIUM_ARGS },       /* (1.8.7 to 1.9.2 test 4) */
            };
            s += 5;
            for (i = 0; i < (int)(sizeof(old) / sizeof(old[0])); i++) {
                SIZE_T w = vx_wcslen(old[i].was);
                if (vx_wcsnicmp(s, old[i].was, w) || (s[w] && s[w] != ' ')) continue;
                vx_wcscpyn(out->args, old[i].now, sizeof(out->args) / sizeof(WCHAR));
                s += w;
                break;
            }
            vx_wcscatn(out->args, s, sizeof(out->args) / sizeof(WCHAR));
            break;
        }
        if (!vx_wcsnicmp(s, L"VER:", 4)) {
            if (vx_parse_custom(s, &out->custom, out->customtok, 40, out->customcsd, 24)) {
                out->ver = &out->custom;
                out->real = FALSE;
            }
            while (*s && *s != ' ') s++;
            continue;
        }
        while (s[n] && s[n] != ' ' && n < 63) { tok[n] = s[n]; n++; }
        tok[n] = 0;
        s += n;
        while (*s && *s != ' ') s++;
        if (!vx_wcsicmp(tok, VX_LAYER_NOTHING)) continue;
        if (!vx_wcsicmp(tok, L"WEBVIEW2")) { out->webview2 = TRUE; continue; }
        if (!vx_wcsicmp(tok, L"OFF")) { out->off = TRUE; continue; }
        if (!vx_wcsicmp(tok, L"REAL")) { out->real = TRUE; out->ver = NULL; continue; }
        if (!vx_wcsicmp(tok, L"GPU"))          { out->shims |= VX_SHIM_GPU; continue; }
        if (!vx_wcsicmp(tok, L"NO_DWRITE"))    { out->shims |= VX_SHIM_NO_DWRITE; continue; }
        if (!vx_wcsicmp(tok, L"NO_FONTALIAS")) { out->shims |= VX_SHIM_NO_FONTALIAS; continue; }
        if (!vx_wcsicmp(tok, L"NO_TLS"))       { out->shims |= VX_SHIM_NO_TLS; continue; }
        if (!vx_wcsicmp(tok, L"NO_DPI"))       { out->shims |= VX_SHIM_NO_DPI; continue; }
        if (!vx_wcsicmp(tok, L"NO_MITIG"))     { out->shims |= VX_SHIM_NO_MITIG; continue; }
        if (!vx_wcsicmp(tok, L"NO_AFUNIX"))    { out->shims |= VX_SHIM_NO_AFUNIX; continue; }
        if (!vx_wcsicmp(tok, L"NO_DXGI"))      { out->shims |= VX_SHIM_NO_DXGI; continue; }
        for (i = 0; i < vx_osver_count; i++)
            if (!vx_wcsicmp(tok, vx_osvers[i].token)) { out->ver = &vx_osvers[i]; out->real = FALSE; }
    }
}

SIZE_T vx_chromium_part(const WCHAR *args)
{
    static const WCHAR *const both[] = { VX_CHROMIUM_ARGS, VX_CHROMIUM_GPU_ARGS };
    int i;
    for (i = 0; i < 2; i++) {
        SIZE_T n = vx_wcslen(both[i]);
        if (!vx_wcsnicmp(args, both[i], n) && (!args[n] || args[n] == ' ')) return n;
    }
    return 0;
}

void vx_copy_layer(vx_layer *to, const vx_layer *from)
{
    vx_memcpy(to, from, sizeof(*to));
    if (from->ver == &from->custom) {
        to->ver = &to->custom;
        to->custom.token = to->customtok;
        to->custom.csd = to->customcsd;
    }
}

DWORD vx_setting(const WCHAR *name, DWORD def)
{
    HKEY k;
    DWORD v = def, cb = sizeof(v), type;
    if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_ROOT, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) {
        if (RegQueryValueExW(k, name, NULL, &type, (BYTE *)&v, &cb) || type != REG_DWORD) v = def;
        RegCloseKey(k);
    }
    return v;
}

int vx_restart_state(void)
{
    HKEY k;
    ULONGLONG t = 0, now, boot;
    DWORD cb = sizeof(t), type;
    FILETIME ft;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_ROOT, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) return 0;
    if (RegQueryValueExW(k, L"RestartNeeded", NULL, &type, (BYTE *)&t, &cb) || type != REG_QWORD) t = 0;
    RegCloseKey(k);
    if (!t) return 0;
    GetSystemTimeAsFileTime(&ft);
    now = ((ULONGLONG)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
    boot = now - (ULONGLONG)GetTickCount64() * 10000;
    return t >= boot ? 1 : -1;
}

BOOL vx_global_version(WCHAR *buf, DWORD cch)
{
    HKEY k;
    DWORD type, cb;
    LONG r;
    if (!buf || !cch) return FALSE;
    cb = (cch - 1) * sizeof(WCHAR);
    buf[0] = 0;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_ROOT, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) return FALSE;
    r = RegQueryValueExW(k, VX_REG_GLOBALVER, NULL, &type, (BYTE *)buf, &cb);
    RegCloseKey(k);
    if (r || type != REG_SZ) { buf[0] = 0; return FALSE; }
    buf[cb / sizeof(WCHAR)] = 0;
    return buf[0] != 0;
}

BOOL vx_effective_layer(const WCHAR *exepath, vx_layer *out)
{
    WCHAR layer[1024], g[64];
    BOOL own = vx_lookup_layer(exepath, layer, 1024);
    vx_parse_layer(own ? layer : L"", out);
    if (!own) {
        /* No setting of its own: the one of the program that started it
         * (kernelvx sets VX_PARENT_LAYER for its children), so a launcher's
         * helpers and what it starts are told the same Windows. Its version
         * and WebView2 choice only: extra arguments are the parent's own
         * (Chromium's switches would break a child that is not Chromium). */
        WCHAR parent[320];
        DWORD n = GetEnvironmentVariableW(L"VX_PARENT_LAYER", parent, 320);
        if (n && n < 320) {
            vx_parse_layer(parent, out);
            out->args[0] = 0;
            if (out->off || out->real) vx_parse_layer(L"", out);
            else if (out->ver || out->webview2) return TRUE;
        }
    }
    if (!out->ver && !out->real && vx_global_version(g, 64)) {
        vx_layer gl;
        vx_parse_layer(g, &gl);
        if (gl.ver) {
            if (gl.ver == &gl.custom) {
                vx_memcpy(&out->custom, &gl.custom, sizeof(out->custom));
                vx_memcpy(out->customtok, gl.customtok, sizeof(out->customtok));
                vx_memcpy(out->customcsd, gl.customcsd, sizeof(out->customcsd));
                out->custom.token = out->customtok;
                out->custom.csd = out->customcsd;
                out->ver = &out->custom;
            } else out->ver = gl.ver;
#if VX_OS < 602
            /* Chromium told Windows 11 takes Windows 8's ways of drawing: its
             * window without a redirection surface, a layered child window
             * (uservx makes both), then DXGI 1.2's factory (IDXGIFactory2),
             * which Vista lacks and 7 has only with its Platform Update, and
             * stops at its own check without it. VS Code ended after 0.2 s;
             * told Windows 10 it runs, and it gains nothing from 11. A version
             * set for the program itself is kept. */
            if (out->ver->major == 10 && out->ver->build >= 22000 &&
                vx_chromium_part(out->args))
                out->ver = vx_find_osver(L"WIN10");
#endif
            return TRUE;
        }
    }
    return own;
}

static BOOL query(HKEY k, const WCHAR *name, WCHAR *buf, DWORD cch)
{
    DWORD type, cb = cch * sizeof(WCHAR);
    if (!k || RegQueryValueExW(k, name, NULL, &type, (BYTE *)buf, &cb) || type != REG_SZ) return FALSE;
    /* REG_SZ data is not always NUL-terminated */
    buf[cb / sizeof(WCHAR) < cch ? cb / sizeof(WCHAR) : cch - 1] = 0;
    return TRUE;
}

/* the program's own setting, else its folder's, its parent folder's... (the
 * user's before the machine's). Both keys are opened once per lookup: this
 * runs as every program VistaExt runs starts. */
BOOL vx_lookup_layer(const WCHAR *exepath, WCHAR *buf, DWORD cch)
{
    WCHAR path[MAX_PATH + 2];
    SIZE_T n;
    HKEY cu = NULL, lm = NULL;
    BOOL r = FALSE;
    RegOpenKeyExW(HKEY_CURRENT_USER, VX_REG_LAYERS, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &cu);
    RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_LAYERS, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &lm);
    if (!cu && !lm) return FALSE;
    vx_wcscpyn(path, exepath, MAX_PATH);
    r = query(cu, path, buf, cch) || query(lm, path, buf, cch);
    /* walk up: "C:\a\b\" then "C:\a\" ... */
    n = vx_wcslen(path);
    while (!r && n > 3) {
        while (n && path[n - 1] != '\\') n--;
        if (n <= 3) break;
        path[n] = 0;                       /* keep trailing backslash */
        r = query(cu, path, buf, cch) || query(lm, path, buf, cch);
        n--;                               /* step over that backslash */
    }
    if (cu) RegCloseKey(cu);
    if (lm) RegCloseKey(lm);
    return r;
}

/* ---- writing settings (used by the tools, needs administrator rights) --- */
void vx_forget_user_layers(const WCHAR *path)
{
    WCHAR sid[200], key[300];
    HKEY k;
    DWORD i, n;
    if (!RegOpenKeyExW(HKEY_CURRENT_USER, VX_REG_LAYERS, 0, KEY_SET_VALUE | VX_REG_VIEW, &k)) {
        RegDeleteValueW(k, path);
        RegCloseKey(k);
    }
    for (i = 0; n = 200, !RegEnumKeyExW(HKEY_USERS, i, sid, &n, NULL, NULL, NULL, NULL); i++) {
        if (vx_wcsnicmp(sid, L"S-1-5-21-", 9)) continue;                  /* only real users */
        vx_wcscpyn(key, sid, 300);
        vx_wcscatn(key, L"\\" VX_REG_LAYERS, 300);
        if (RegOpenKeyExW(HKEY_USERS, key, 0, KEY_SET_VALUE | VX_REG_VIEW, &k)) continue;
        RegDeleteValueW(k, path);
        RegCloseKey(k);
    }
}

LONG vx_set_layer(const WCHAR *path, const WCHAR *layer)
{
    HKEY k;
    LONG r = RegCreateKeyExW(HKEY_LOCAL_MACHINE, VX_REG_LAYERS, 0, NULL, 0, KEY_SET_VALUE | VX_REG_VIEW, NULL, &k, NULL);
    if (r) return r;
    if (layer && *layer)
        r = RegSetValueExW(k, path, 0, REG_SZ, (const BYTE *)layer, (DWORD)((vx_wcslen(layer) + 1) * sizeof(WCHAR)));
    else {
        r = RegDeleteValueW(k, path);
        if (r == ERROR_FILE_NOT_FOUND) r = 0;
    }
    RegCloseKey(k);
    return r;
}

LONG vx_choose_layer(const WCHAR *path, const WCHAR *layer)
{
    LONG r = vx_set_layer(path, layer);
    if (!r) vx_forget_user_layers(path);
    return r;
}

/* Build a layer string from its parts. */
static const struct { DWORD bit; const WCHAR *tok; } g_shim_toks[] = {
    { VX_SHIM_GPU,          L"GPU" },
    { VX_SHIM_NO_DWRITE,    L"NO_DWRITE" },
    { VX_SHIM_NO_FONTALIAS, L"NO_FONTALIAS" },
    { VX_SHIM_NO_TLS,       L"NO_TLS" },
    { VX_SHIM_NO_DPI,       L"NO_DPI" },
    { VX_SHIM_NO_MITIG,     L"NO_MITIG" },
    { VX_SHIM_NO_AFUNIX,    L"NO_AFUNIX" },
    { VX_SHIM_NO_DXGI,      L"NO_DXGI" },
};

void vx_format_shims(DWORD shims, WCHAR *out, SIZE_T cch)
{
    SIZE_T i;
    if (!out || !cch) return;
    out[0] = 0;
    for (i = 0; i < sizeof(g_shim_toks) / sizeof(g_shim_toks[0]); i++) {
        if (shims & g_shim_toks[i].bit) {
            if (out[0]) vx_wcscatn(out, L" ", cch);
            vx_wcscatn(out, g_shim_toks[i].tok, cch);
        }
    }
}

void vx_make_layer_ex(WCHAR *out, SIZE_T cch, const vx_osver *ver, BOOL webview2, DWORD shims, const WCHAR *args)
{
    WCHAR st[128];
    out[0] = 0;
    if (ver) vx_wcscatn(out, ver->token, cch);
    if (webview2) { if (out[0]) vx_wcscatn(out, L" ", cch); vx_wcscatn(out, L"WEBVIEW2", cch); }
    if (shims) {
        vx_format_shims(shims, st, 128);
        if (st[0]) { if (out[0]) vx_wcscatn(out, L" ", cch); vx_wcscatn(out, st, cch); }
    }
    if (args && *args) {
        if (out[0]) vx_wcscatn(out, L" ", cch);
        vx_wcscatn(out, L"ARGS:", cch);
        vx_wcscatn(out, args, cch);
    }
}

void vx_make_layer(WCHAR *out, SIZE_T cch, const vx_osver *ver, BOOL webview2, const WCHAR *args)
{
    vx_make_layer_ex(out, cch, ver, webview2, 0, args);
}

DWORD vx_process_shims(void)
{
    static volatile LONG state;
    static DWORD cached;
    if (state == 2) return cached;
    if (InterlockedCompareExchange(&state, 1, 0) == 0) {
        DWORD e = GetLastError();
        WCHAR exe[MAX_PATH], layer[1024];
        DWORD shims = 0;
        DWORD n = GetModuleFileNameW(NULL, exe, MAX_PATH);
        if (n && n < MAX_PATH && vx_lookup_layer(exe, layer, 1024)) {
            vx_layer *l = (vx_layer *)HeapAlloc(GetProcessHeap(), 0, sizeof(*l));
            if (l) {
                vx_parse_layer(layer, l);
                shims = l->shims;
                HeapFree(GetProcessHeap(), 0, l);
            }
        }
        cached = shims;
        InterlockedExchange(&state, 2);
        SetLastError(e);
        return shims;
    }
    while (state != 2) Sleep(1);                    /* (not 0: that never lets a thread of lower priority finish) */
    return cached;
}

/* ---- Persistent app/folder metadata (HKLM\SOFTWARE\VistaExt\Meta) ---- */
static void cat2(WCHAR *out, SIZE_T cch, WORD v)
{
    WCHAR t[3];
    t[0] = (WCHAR)('0' + (v / 10) % 10);
    t[1] = (WCHAR)('0' + v % 10);
    t[2] = 0;
    vx_wcscatn(out, t, cch);
}

static void cat4(WCHAR *out, SIZE_T cch, WORD v)
{
    WCHAR t[5];
    t[0] = (WCHAR)('0' + (v / 1000) % 10);
    t[1] = (WCHAR)('0' + (v / 100) % 10);
    t[2] = (WCHAR)('0' + (v / 10) % 10);
    t[3] = (WCHAR)('0' + v % 10);
    t[4] = 0;
    vx_wcscatn(out, t, cch);
}

void vx_meta_default_name(const WCHAR *path, WCHAR *out, SIZE_T cch)
{
    SIZE_T n, start, end;
    if (!out || !cch) return;
    out[0] = 0;
    if (!path || !*path) return;
    n = vx_wcslen(path);
    end = n;
    while (end > 0 && (path[end - 1] == '\\' || path[end - 1] == '/')) end--;
    start = end;
    while (start > 0 && path[start - 1] != '\\' && path[start - 1] != '/') start--;
    if (end > start) {
        SIZE_T len = end - start;
        if (len >= cch) len = cch - 1;
        vx_memcpy(out, path + start, len * sizeof(WCHAR));
        out[len] = 0;
    } else {
        vx_wcscpyn(out, path, cch);
    }
}

static void sanitize_meta_field(const WCHAR *in, WCHAR *out, SIZE_T cch)
{
    SIZE_T i = 0;
    if (!cch) return;
    if (in) {
        for (; in[i] && i + 1 < cch; i++)
            out[i] = (in[i] == '|' || in[i] == '\r' || in[i] == '\n') ? ' ' : in[i];
    }
    out[i] = 0;
}

BOOL vx_meta_read(const WCHAR *path, vx_meta *out)
{
    HKEY k;
    WCHAR raw[256], *p, *q;
    DWORD type, cb = sizeof(raw);
    if (!path || !out) return FALSE;
    vx_memset(out, 0, sizeof(*out));
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_META, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k))
        return FALSE;
    if (RegQueryValueExW(k, path, NULL, &type, (BYTE *)raw, &cb) || type != REG_SZ) {
        RegCloseKey(k);
        return FALSE;
    }
    RegCloseKey(k);
    raw[cb / sizeof(WCHAR) < 256 ? cb / sizeof(WCHAR) : 255] = 0;
    /* Format: Name|YYYY-MM-DD HH:MM:SS|source|app|folder */
    p = raw;
    for (q = p; *q && *q != '|'; q++) ;
    if (*q == '|') *q++ = 0;
    vx_wcscpyn(out->name, p, sizeof(out->name) / sizeof(WCHAR));
    p = q;
    for (q = p; *q && *q != '|'; q++) ;
    if (*q == '|') *q++ = 0;
    vx_wcscpyn(out->added, p, sizeof(out->added) / sizeof(WCHAR));
    p = q;
    for (q = p; *q && *q != '|'; q++) ;
    if (*q == '|') *q++ = 0;
    vx_wcscpyn(out->source, p, sizeof(out->source) / sizeof(WCHAR));
    out->is_folder = !vx_wcsicmp(q, L"folder");
    return TRUE;
}

static int added_num(const WCHAR *p, int n)
{
    int v = 0;
    for (; n; n--, p++) {
        if (*p < '0' || *p > '9') return -1;
        v = v * 10 + (*p - '0');
    }
    return v;
}

void vx_meta_added_local(const WCHAR *utc, WCHAR *out, SIZE_T cch)
{
    SYSTEMTIME u, l;
    int y, mo, d, h, mi, se;
    vx_wcscpyn(out, utc ? utc : L"", cch);
    if (!utc || vx_wcslen(utc) < 19 || utc[4] != '-' || utc[7] != '-' || utc[10] != ' ' || utc[13] != ':' || utc[16] != ':') return;
    y = added_num(utc, 4); mo = added_num(utc + 5, 2); d = added_num(utc + 8, 2);
    h = added_num(utc + 11, 2); mi = added_num(utc + 14, 2); se = added_num(utc + 17, 2);
    if (y < 1601 || mo < 1 || mo > 12 || d < 1 || d > 31 || h < 0 || h > 23 || mi < 0 || mi > 59 || se < 0 || se > 59) return;
    vx_memset(&u, 0, sizeof(u));
    u.wYear = (WORD)y; u.wMonth = (WORD)mo; u.wDay = (WORD)d;
    u.wHour = (WORD)h; u.wMinute = (WORD)mi; u.wSecond = (WORD)se;
    /* (the rule of that date: summer time or not) */
    if (!SystemTimeToTzSpecificLocalTime(NULL, &u, &l) || cch < 20) return;
    out[0] = 0;
    cat4(out, cch, l.wYear); vx_wcscatn(out, L"-", cch);
    cat2(out, cch, l.wMonth); vx_wcscatn(out, L"-", cch);
    cat2(out, cch, l.wDay); vx_wcscatn(out, L" ", cch);
    cat2(out, cch, l.wHour); vx_wcscatn(out, L":", cch);
    cat2(out, cch, l.wMinute); vx_wcscatn(out, L":", cch);
    cat2(out, cch, l.wSecond);
}

LONG vx_meta_write(const WCHAR *path, const WCHAR *name, const WCHAR *source, BOOL is_folder)
{
    HKEY k;
    LONG r;
    vx_meta existing;
    WCHAR clean_name[128], clean_src[16], added[32], buf[256];
    BOOL had = vx_meta_read(path, &existing);
    if (name && *name) sanitize_meta_field(name, clean_name, 128);
    else if (had && existing.name[0]) vx_wcscpyn(clean_name, existing.name, 128);
    else vx_meta_default_name(path, clean_name, 128);

    if (had && existing.added[0]) {
        vx_wcscpyn(added, existing.added, 32);
    } else {
        SYSTEMTIME st;
        GetSystemTime(&st);
        added[0] = 0;
        cat4(added, 32, st.wYear); vx_wcscatn(added, L"-", 32);
        cat2(added, 32, st.wMonth); vx_wcscatn(added, L"-", 32);
        cat2(added, 32, st.wDay); vx_wcscatn(added, L" ", 32);
        cat2(added, 32, st.wHour); vx_wcscatn(added, L":", 32);
        cat2(added, 32, st.wMinute); vx_wcscatn(added, L":", 32);
        cat2(added, 32, st.wSecond);
    }

    if (source && *source) sanitize_meta_field(source, clean_src, 16);
    else if (had && existing.source[0]) vx_wcscpyn(clean_src, existing.source, 16);
    else vx_wcscpyn(clean_src, L"auto", 16);

    buf[0] = 0;
    vx_wcscatn(buf, clean_name, 256); vx_wcscatn(buf, L"|", 256);
    vx_wcscatn(buf, added, 256);      vx_wcscatn(buf, L"|", 256);
    vx_wcscatn(buf, clean_src, 256);  vx_wcscatn(buf, L"|", 256);
    vx_wcscatn(buf, is_folder ? L"folder" : L"app", 256);

    r = RegCreateKeyExW(HKEY_LOCAL_MACHINE, VX_REG_META, 0, NULL, 0, KEY_SET_VALUE | VX_REG_VIEW, NULL, &k, NULL);
    if (r) return r;
    r = RegSetValueExW(k, path, 0, REG_SZ, (const BYTE *)buf, (DWORD)((vx_wcslen(buf) + 1) * sizeof(WCHAR)));
    RegCloseKey(k);
    return r;
}

void vx_meta_delete(const WCHAR *path)
{
    HKEY k;
    if (!path || !*path) return;
    if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_META, 0, KEY_SET_VALUE | VX_REG_VIEW, &k)) {
        RegDeleteValueW(k, path);
        RegCloseKey(k);
    }
}

const vx_osver *vx_find_osver(const WCHAR *token)
{
    int i;
    for (i = 0; i < vx_osver_count; i++) if (!vx_wcsicmp(token, vx_osvers[i].token)) return &vx_osvers[i];
    if (!vx_wcsicmp(token, L"REAL")) return &vx_osver_real;
    return NULL;
}
