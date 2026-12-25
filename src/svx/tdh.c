/* tdh.c - tdh.dll: TdhFormatProperty, Windows 7's text for one value of a trace event.
 *
 * Vista's tdh.dll finds and describes the events (TdhGetEventInformation); the text for a
 * value was each program's own work there. The forms (lengths, errors, how much of the data
 * is used, maps) were compared with Windows 7's and 8.1's tdh.dll for every input and output type.
 * (Microsoft Learn, tdh.h; EVENT_PROPERTY_INFO, EVENT_MAP_INFO.) */
#include "../common/vx.h"
#include <sddl.h>
#include <winternl.h>

#define BAD_DATA 15005u          /* ERROR_EVT_INVALID_EVENT_DATA */

enum { IN_UNICODE = 1, IN_ANSI, IN_INT8, IN_UINT8, IN_INT16, IN_UINT16, IN_INT32, IN_UINT32, IN_INT64, IN_UINT64, IN_FLOAT, IN_DOUBLE,
       IN_BOOL, IN_BINARY, IN_GUID, IN_POINTER, IN_FILETIME, IN_SYSTEMTIME, IN_SID, IN_HEX32, IN_HEX64,
       IN_COUNTED = 300, IN_COUNTED_ANSI, IN_REVERSED, IN_REVERSED_ANSI, IN_REST, IN_REST_ANSI, IN_CHAR, IN_CHAR_ANSI, IN_SIZET, IN_HEXDUMP, IN_WBEMSID };
enum { OUT_STRING = 1, OUT_HEX8 = 16, OUT_HEX16, OUT_HEX32, OUT_HEX64, OUT_PORT = 22, OUT_IPV4, OUT_IPV6, OUT_SOCKADDR, OUT_ERRORCODE = 29,
       OUT_WIN32, OUT_NTSTATUS, OUT_HRESULT, OUT_NOPRINT = 301 };

typedef struct {
    WCHAR *s;           /* the text: "small", or on the heap */
    SIZE_T n;           /* its characters, without the zero */
    BOOL heap;
    ULONG used;         /* bytes of the event's data */
    WCHAR small[480];   /* (1.8e308 as a decimal number has 316 characters) */
} result;

PWSTR NTAPI RtlIpv4AddressToStringW(const void *addr, PWSTR s);
PWSTR NTAPI RtlIpv6AddressToStringW(const void *addr, PWSTR s);
LONG NTAPI RtlIpv4AddressToStringExW(const void *addr, USHORT port, PWSTR s, PULONG n);
LONG NTAPI RtlIpv6AddressToStringExW(const void *addr, ULONG scope, USHORT port, PWSTR s, PULONG n);

static ULONG put_fmt(result *r, const WCHAR *f, ...)
{
    va_list va;
    va_start(va, f);
    r->n = (SIZE_T)vx_wvsprintfW(r->small, f, va);
    va_end(va);
    return 0;
}

static BOOL space(result *r, SIZE_T n)
{
    if (n < sizeof(r->small) / sizeof(WCHAR)) return TRUE;
    if (!(r->s = LocalAlloc(LPTR, (n + 1) * sizeof(WCHAR)))) return FALSE;
    r->heap = TRUE;
    return TRUE;
}

static ULONG put_text(result *r, const BYTE *d, ULONG cb, BOOL ansi)
{
    int n = !cb ? 0 : ansi ? MultiByteToWideChar(CP_ACP, 0, (const char *)d, (int)cb, NULL, 0) : (int)(cb / 2);
    if (n < 0 || !space(r, n)) return ERROR_NOT_ENOUGH_MEMORY;
    if (ansi && n) MultiByteToWideChar(CP_ACP, 0, (const char *)d, (int)cb, r->s, n);
    else vx_memcpy(r->s, d, (SIZE_T)n * sizeof(WCHAR));
    r->s[n] = 0;
    r->n = n;
    return 0;
}

static ULONG put_hex(result *r, const BYTE *d, ULONG cb)
{
    static const char hex[] = "0123456789ABCDEF";
    ULONG i;
    SIZE_T k = 0;
    if (cb) {
        if (!space(r, (SIZE_T)cb * 2 + 2)) return ERROR_NOT_ENOUGH_MEMORY;
        r->s[k++] = '0';
        r->s[k++] = 'x';
        for (i = 0; i < cb; i++) { r->s[k++] = hex[d[i] >> 4]; r->s[k++] = hex[d[i] & 15]; }
    }
    r->s[k] = 0;
    r->n = k;
    return 0;
}

static ULONG put_u64(result *r, ULONGLONG v, BOOL minus)
{
    WCHAR t[24], *p = t + 23;
    *p = 0;
    do *--p = (WCHAR)('0' + v % 10); while (v /= 10);
    if (minus) *--p = '-';
    vx_wcscpyn(r->small, p, 24);
    r->n = vx_wcslen(r->small);
    return 0;
}

static ULONG put_hex64(result *r, ULONGLONG v)
{
    if (v >> 32) return put_fmt(r, L"0x%X%08X", (ULONG)(v >> 32), (ULONG)v);
    return put_fmt(r, L"0x%X", (ULONG)v);
}

/* with six decimals, by Windows' C library, as Windows 7's (only this needs it) */
static ULONG put_double(result *r, double v)
{
    typedef int (__cdecl *fmt_t)(WCHAR *, SIZE_T, const WCHAR *, ...);
    fmt_t f = (fmt_t)(void *)vx_native(L"msvcrt.dll", "_snwprintf");
    int n = f ? f(r->small, sizeof(r->small) / sizeof(WCHAR) - 1, L"%f", v) : -1;
    if (n < 0) return f ? BAD_DATA : ERROR_PROC_NOT_FOUND;
    r->small[n] = 0;
    r->n = n;
    return 0;
}

/* Windows' text for an error, or that there is none */
static ULONG put_error(result *r, ULONG code, USHORT kind)
{
    static const WCHAR *const name[] = { L"Win32", L"NTSTATUS", L"HResult" };
    ULONG look = code;
    BOOL nt = kind == OUT_NTSTATUS;
    DWORD n;
    if (kind == OUT_HRESULT && (code & 0x10000000)) { look = code & ~0x10000000u; nt = TRUE; }       /* HRESULT_FROM_NT */
    n = FormatMessageW((nt ? FORMAT_MESSAGE_FROM_HMODULE : FORMAT_MESSAGE_FROM_SYSTEM) | FORMAT_MESSAGE_IGNORE_INSERTS | FORMAT_MESSAGE_MAX_WIDTH_MASK,
                       nt ? GetModuleHandleW(L"ntdll.dll") : NULL, look, 0, r->small, sizeof(r->small) / sizeof(WCHAR), NULL);
    while (n && (r->small[n - 1] == ' ' || r->small[n - 1] == '\r' || r->small[n - 1] == '\n')) n--;
    r->small[n] = 0;
    r->n = n;
    return n ? 0 : put_fmt(r, L"Unknown %s Error code: 0x%x", name[kind - OUT_WIN32], look);
}

static ULONG put_sid(result *r, const BYTE *d, ULONG cb, BOOL account)
{
    PSID sid = (PSID)d;
    ULONG len;
    if (cb < 8 || (len = 8 + 4u * d[1]) > cb) return ERROR_BUFFER_OVERFLOW;
    r->used = len;
    if (IsValidSid(sid)) {
        WCHAR *s = NULL;
        if (account) {
            WCHAR name[128], domain[128];
            DWORD n = 128, k = 128;
            SID_NAME_USE use;
            if (LookupAccountSidW(NULL, sid, name, &n, domain, &k, &use)) return put_fmt(r, L"\\\\%s\\%s", domain, name);
        }
        if (ConvertSidToStringSidW(sid, &s)) {
            vx_wcscpyn(r->small, s, sizeof(r->small) / sizeof(WCHAR));
            r->n = vx_wcslen(r->small);
            LocalFree(s);
            return 0;
        }
    }
    return put_hex(r, d, len);
}

/* (a length shorter than the address: the rest counts as zero) */
static ULONG put_sockaddr(result *r, const BYTE *d, ULONG len)
{
    BYTE a[28];
    ULONG n = 100, scope;
    USHORT family, port;
    LONG st = -1;
    vx_memset(a, 0, sizeof(a));
    vx_memcpy(a, d, len < sizeof(a) ? len : sizeof(a));
    vx_memcpy(&family, a, 2);
    vx_memcpy(&port, a + 2, 2);
    vx_memcpy(&scope, a + 24, 4);
    if (family == 2) st = RtlIpv4AddressToStringExW(a + 4, port, r->small, &n);
    else if (family == 23) st = RtlIpv6AddressToStringExW(a + 8, scope, port, r->small, &n);
    if (st) return put_hex(r, d, len);
    r->n = n - 1;
    return 0;
}

/* text of this many characters, or up to a zero */
static ULONG put_string(result *r, const BYTE *d, ULONG cb, ULONG chars, BOOL ansi)
{
    ULONG each = ansi ? 1 : 2, i;
    if (chars) {
        if (chars * each > cb) return ERROR_BUFFER_OVERFLOW;
        r->used = chars * each;
        return put_text(r, d, r->used, ansi);
    }
    for (i = 0; (i + 1) * each <= cb; i++)
        if (!d[i * each] && (ansi || !d[i * 2 + 1])) { r->used = (i + 1) * each; return put_text(r, d, i * each, ansi); }
    return BAD_DATA;
}

/* EVENT_MAP_INFO */
typedef struct { ULONG name, flag, count, type; struct { ULONG text, value; } e[1]; } mapinfo;

static ULONG put_map(result *r, const mapinfo *m, ULONG v)
{
    ULONG flag = m->flag & ~64u, i;              /* (64: a WBEM map whose texts are numbers) */
    BOOL one = flag == 1 || flag == 8, bits = flag == 16 || flag == 40;
    SIZE_T n = 0;
    int pass;
    if (!one && !bits && flag != 2) return ERROR_NOT_SUPPORTED;
    for (pass = 0; pass < 2; pass++) {
        SIZE_T at = 0;
        for (i = 0; i < m->count; i++) {
            ULONG x = m->e[i].value;
            const WCHAR *s = (const WCHAR *)((const BYTE *)m + m->e[i].text);
            SIZE_T len;
            if (one ? v != x : bits ? x > 31 || !(v >> x & 1) : !(v & x)) continue;
            len = vx_wcslen(s);
            if (pass && at) r->s[at] = '|';
            if (at) at++;
            if (pass) vx_memcpy(r->s + at, s, len * sizeof(WCHAR));
            at += len;
            if (one) break;
        }
        if (!at) return BAD_DATA;
        if (!pass && !space(r, at)) return ERROR_NOT_ENOUGH_MEMORY;
        n = at;
    }
    r->s[n] = 0;
    r->n = n;
    return 0;
}

static ULONG make(result *r, const mapinfo *map, ULONG ps, USHORT in, USHORT out, ULONG len, ULONG cb, const BYTE *d)
{
    static const BYTE size[] = { 0, 0, 0, 1, 1, 2, 2, 4, 4, 8, 8, 4, 8, 4, 0, 16, 0, 8, 16, 0, 4, 8 };
    ULONG n = in < sizeof(size) ? size[in] : 0, k;
    ULONGLONG v = 0;
    if (in == IN_POINTER || in == IN_SIZET) n = ps;
    if (n) {
        /* (what the event says about the length must be so, but for these) */
        if (in != IN_BOOL && in != IN_FILETIME && in != IN_SYSTEMTIME && in != IN_HEX64 && len != n) return BAD_DATA;
        if (cb < n) return ERROR_BUFFER_OVERFLOW;
        r->used = n;
        if (n <= 8) vx_memcpy(&v, d, n);
    }
    if (map) return in == IN_UINT8 || in == IN_UINT16 || in == IN_UINT32 || in == IN_HEX32 ? put_map(r, map, (ULONG)v) : ERROR_NOT_SUPPORTED;
    switch (in) {
    case IN_UNICODE: return put_string(r, d, cb, len, FALSE);
    case IN_ANSI:    return put_string(r, d, cb, len, TRUE);
    case IN_INT8:    return put_fmt(r, L"%d", (int)(signed char)v);
    case IN_UINT8:
        if (out == OUT_NOPRINT) { r->small[0] = 0; return 0; }
        return put_fmt(r, out == OUT_HEX8 ? L"0x%X" : L"%u", (ULONG)v);
    case IN_INT16:   return put_fmt(r, L"%d", (int)(short)v);
    case IN_UINT16:
        if (out == OUT_PORT) v = (USHORT)((v & 0xFF) << 8 | v >> 8);
        return put_fmt(r, out == OUT_HEX16 ? L"0x%X" : L"%u", (ULONG)v);
    case IN_INT32:
        if (out == OUT_HRESULT) return put_error(r, (ULONG)v, out);
        return put_fmt(r, L"%d", (int)v);
    case IN_UINT32:
    case IN_HEX32:
        if (out == OUT_WIN32 || out == OUT_NTSTATUS) return put_error(r, (ULONG)v, out);
        if (in == IN_UINT32 && out == OUT_IPV4) { r->n = RtlIpv4AddressToStringW(d, r->small) - r->small; return 0; }
        return put_fmt(r, in == IN_HEX32 || out == OUT_HEX32 || out == OUT_ERRORCODE ? L"0x%X" : L"%u", (ULONG)v);
    case IN_INT64:   return put_u64(r, (LONGLONG)v < 0 ? 0 - v : v, (LONGLONG)v < 0);
    case IN_UINT64:  return out == OUT_HEX64 ? put_hex64(r, v) : put_u64(r, v, FALSE);
    case IN_FLOAT:   { float f; vx_memcpy(&f, d, 4); return put_double(r, f); }
    case IN_DOUBLE:  { double f; vx_memcpy(&f, d, 8); return put_double(r, f); }
    case IN_BOOL:    return put_fmt(r, (ULONG)v ? L"true" : L"false");
    case IN_BINARY:
        if (!len) { r->used = 0; r->small[0] = 0; return 0; }
        if (len > cb) return ERROR_BUFFER_OVERFLOW;
        if (out == OUT_IPV6 && cb >= 16) { r->used = 16; r->n = RtlIpv6AddressToStringW(d, r->small) - r->small; return 0; }
        r->used = len;
        return out == OUT_SOCKADDR ? put_sockaddr(r, d, len) : put_hex(r, d, len);
    case IN_GUID: {
        GUID g;
        vx_memcpy(&g, d, 16);
        return put_fmt(r, L"{%08x-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x}", g.Data1, g.Data2, g.Data3, g.Data4[0], g.Data4[1],
                       g.Data4[2], g.Data4[3], g.Data4[4], g.Data4[5], g.Data4[6], g.Data4[7]);
    }
    case IN_POINTER:
    case IN_SIZET:
    case IN_HEX64:   return put_hex64(r, v);
    case IN_FILETIME: {
        FILETIME t;
        SYSTEMTIME s;
        vx_memcpy(&t, d, 8);
        if (!FileTimeToSystemTime(&t, &s)) return put_fmt(r, L"%u:%u", t.dwHighDateTime, t.dwLowDateTime);
        return put_fmt(r, L"%04u-%02u-%02uT%02u:%02u:%02u.%09uZ", s.wYear, s.wMonth, s.wDay, s.wHour, s.wMinute, s.wSecond, (ULONG)(v % 10000000) * 100);
    }
    case IN_SYSTEMTIME: {
        FILETIME t;
        SYSTEMTIME s;
        vx_memcpy(&s, d, 16);
        r->small[0] = 0;
        if (!SystemTimeToFileTime(&s, &t)) return 0;
        return put_fmt(r, L"%04u-%02u-%02uT%02u:%02u:%02u.%03uZ", s.wYear, s.wMonth, s.wDay, s.wHour, s.wMinute, s.wSecond, s.wMilliseconds);
    }
    case IN_SID:     return put_sid(r, d, cb, FALSE);
    case IN_COUNTED:
    case IN_COUNTED_ANSI:
    case IN_REVERSED:
    case IN_REVERSED_ANSI:
        if (cb < 2) return ERROR_BUFFER_OVERFLOW;
        k = in == IN_COUNTED || in == IN_COUNTED_ANSI ? d[0] | d[1] << 8 : d[1] | d[0] << 8;
        if (k > cb - 2) return ERROR_BUFFER_OVERFLOW;
        r->used = 2 + k;
        return put_text(r, d + 2, k, in == IN_COUNTED_ANSI || in == IN_REVERSED_ANSI);
    case IN_REST:      r->used = cb & ~1u; return put_text(r, d, r->used, FALSE);
    case IN_REST_ANSI: r->used = cb; return put_text(r, d, cb, TRUE);
    case IN_CHAR:
    case IN_CHAR_ANSI:
        if (out == OUT_STRING) return put_string(r, d, cb, len, in == IN_CHAR_ANSI);
        n = in == IN_CHAR ? 2 : 1;
        if (cb < n) return ERROR_BUFFER_OVERFLOW;
        r->used = n;
        return put_text(r, d, n, in == IN_CHAR_ANSI);
    case IN_HEXDUMP:
        if (cb < 4) return ERROR_BUFFER_OVERFLOW;
        vx_memcpy(&k, d, 4);
        if (k > cb - 4) return k > 0xFFFF ? BAD_DATA : ERROR_BUFFER_OVERFLOW;       /* (Windows 7 wants four bytes more than there need be) */
        r->used = 4 + k;
        return put_hex(r, d + 4, k);
    case IN_WBEMSID:                    /* a TOKEN_USER of the event's Windows (its pointer means nothing now), then the SID */
        if (cb < 4) return ERROR_BUFFER_OVERFLOW;
        vx_memcpy(&k, d, 4);
        if (!k) { r->used = 4; return put_fmt(r, L"0"); }
        if (cb < 2 * ps) return ERROR_BUFFER_OVERFLOW;
        n = put_sid(r, d + 2 * ps, cb - 2 * ps, TRUE);
        r->used += 2 * ps;
        return n;
    }
    return in && (in <= IN_HEX64) ? BAD_DATA : in ? ERROR_NOT_SUPPORTED : BAD_DATA;
}

VX_EXPORT ULONG WINAPI vx_TdhFormatProperty(void *info, void *map, ULONG ps, USHORT in, USHORT out, USHORT len, USHORT cb, BYTE *d,
                                            ULONG *size, WCHAR *buf, USHORT *used)
{
    result r;
    ULONG e, need;
    VX_TRACE("TdhFormatProperty");
    if (!info || (ps != 4 && ps != 8) || !cb || !d || !size || !used) return ERROR_INVALID_PARAMETER;
    r.s = r.small;
    r.n = 0;
    r.heap = FALSE;
    r.used = 0;
    e = make(&r, map, ps, in, out, len, cb, d);
    if (!e) {
        need = (ULONG)(r.n + 1) * sizeof(WCHAR);
        if (!buf || *size < need) e = ERROR_INSUFFICIENT_BUFFER;
        else {
            vx_memcpy(buf, r.s, need);
            *used = (USHORT)r.used;
        }
        *size = need;
    }
    if (r.heap) LocalFree(r.s);
    return e;
}
