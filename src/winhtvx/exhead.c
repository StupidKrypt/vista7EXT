/* exhead.c - winhttp's functions for headers and data in a newer form (Windows
 * Server 2022 and 11; winhttp.h): WinHttpAddRequestHeadersEx, WinHttpQueryHeadersEx,
 * WinHttpReadDataEx, over the old ones.
 *
 * Microsoft Learn has them. They return the error itself. Trailers (headers
 * behind the data) are not kept by these Windows: asked for, there are none. */
#include "../common/vx.h"
#include <winhttp.h>
#include "exhead.h"

#define WIRE 0x01000000                 /* WINHTTP_QUERY_FLAG_WIRE_ENCODING */
#define TRAILERS 0x02000000
#define NUMBER64 0x08000000
typedef struct { const void *name, *value; } ext_header;     /* WINHTTP_EXTENDED_HEADER: wide, or as sent */

/* the functions below them: with WebSockets on Vista and 7 (winhtvx.c), Windows' own on 8 */
#if VX_OS < 602
BOOL WINAPI vx_WinHttpQueryHeaders(HINTERNET, DWORD, LPCWSTR, LPVOID, LPDWORD, LPDWORD);
BOOL WINAPI vx_WinHttpQueryDataAvailable(HINTERNET, LPDWORD);
BOOL WINAPI vx_WinHttpReadData(HINTERNET, LPVOID, DWORD, LPDWORD);
#define QueryHeaders vx_WinHttpQueryHeaders
#define DataAvailable vx_WinHttpQueryDataAvailable
#define ReadData vx_WinHttpReadData
#else
#define QueryHeaders WinHttpQueryHeaders
#define DataAvailable WinHttpQueryDataAvailable
#define ReadData WinHttpReadData
#endif

/* WINHTTP_QUERY_... by number; NULL: made up from the head, or not known */
static const char *const names[] = {
    "MIME-Version", "Content-Type", "Content-Transfer-Encoding", "Content-ID", "Content-Description", "Content-Length", "Content-Language", "Allow",
    "Public", "Date", "Expires", "Last-Modified", "Message-ID", "URI", "Derived-From", "Cost", "Link", "Pragma",
    NULL, NULL, NULL, NULL, NULL,       /* 18 version, 19 status, 20 its text, 21 all, 22 all with line ends */
    "Connection", "Accept", "Accept-Charset", "Accept-Encoding", "Accept-Language", "Authorization", "Content-Encoding", "Forwarded", "From", "If-Modified-Since",
    "Location", "Orig-URI", "Referer", "Retry-After", "Server", "Title", "User-Agent", "WWW-Authenticate", "Proxy-Authenticate", "Accept-Ranges",
    "Set-Cookie", "Cookie", NULL /* 45 the method */, "Refresh", "Content-Disposition", "Age", "Cache-Control", "Content-Base", "Content-Location", "Content-MD5",
    "Content-Range", "ETag", "Host", "If-Match", "If-None-Match", "If-Range", "If-Unmodified-Since", "Max-Forwards", "Proxy-Authorization", "Range",
    "Transfer-Encoding", "Upgrade", "Vary", "Via", "Warning", "Expect", "Proxy-Connection", "Unless-Modified-Since", NULL, NULL, NULL, NULL, NULL, "Passport-URLs", "Passport-Config" };

const char *header_name(DWORD id) { return id < sizeof(names) / sizeof(names[0]) ? names[id] : NULL; }

static void *room(SIZE_T n) { return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n); }
static void give(void *p) { if (p) HeapFree(GetProcessHeap(), 0, p); }

VX_EXPORT DWORD WINAPI vx_WinHttpAddRequestHeadersEx(HINTERNET h, DWORD how, ULONGLONG flags, ULONGLONG extra, DWORD count, const ext_header *list)
{
    BOOL wide = (flags & 1) != 0;                             /* WINHTTP_EXTENDED_HEADER_FLAG_UNICODE */
    DWORD i, e = 0;
    VX_TRACE("WinHttpAddRequestHeadersEx");
    if (!count || !list || (flags & ~(ULONGLONG)1) || extra) return ERROR_INVALID_PARAMETER;
    for (i = 0; i < count && !e; i++) {
        SIZE_T n, v, k;
        WCHAR *w;
        if (!list[i].name) return ERROR_INVALID_PARAMETER;
        n = wide ? vx_wcslen(list[i].name) : vx_strlen(list[i].name);
        v = !list[i].value ? 0 : wide ? vx_wcslen(list[i].value) : vx_strlen(list[i].value);
        if (!n || n > 0x10000 || v > 0x100000) return ERROR_INVALID_PARAMETER;
        if (!(w = room((n + v + 5) * sizeof(WCHAR)))) return ERROR_NOT_ENOUGH_MEMORY;
        for (k = 0; k < n; k++) w[k] = wide ? ((const WCHAR *)list[i].name)[k] : ((const BYTE *)list[i].name)[k];
        w[n] = ':'; w[n + 1] = ' ';
        for (k = 0; k < v; k++) w[n + 2 + k] = wide ? ((const WCHAR *)list[i].value)[k] : ((const BYTE *)list[i].value)[k];
        for (k = 0; k < n + 2 + v; k++) if (w[k] == '\r' || w[k] == '\n' || (k < n && w[k] == ':')) e = ERROR_INVALID_PARAMETER;      /* one header is one line */
        if (!e && !WinHttpAddRequestHeaders(h, w, (DWORD)(n + 2 + v), how)) e = GetLastError();
        give(w);
    }
    return e;
}

/* sizes one header, or puts it into the buffer */
typedef struct { ext_header *list; BYTE *text; DWORD count; SIZE_T bytes; BOOL wire; } sheet;
static void put(sheet *s, const WCHAR *name, SIZE_T n, const WCHAR *value, SIZE_T v)
{
    const WCHAR *from[2];
    SIZE_T len[2], k;
    int i;
    from[0] = name; from[1] = value; len[0] = n; len[1] = v;
    for (i = 0; i < 2; i++) {
        if (s->list) {
            BYTE *to = s->text + s->bytes;
            if (i) s->list[s->count].value = to; else s->list[s->count].name = to;
            for (k = 0; k <= len[i]; k++) if (s->wire) to[k] = k < len[i] ? (BYTE)from[i][k] : 0; else ((WCHAR *)to)[k] = k < len[i] ? from[i][k] : 0;
        }
        s->bytes += (len[i] + 1) * (s->wire ? 1 : sizeof(WCHAR));
    }
    s->count++;
}

static BOOL same(const WCHAR *a, SIZE_T n, const WCHAR *b) { return vx_wcslen(b) == n && !vx_wcsnicmp(a, b, n); }

/* all headers of <raw>, or the <index>th called <want>. (The first line is no header.) */
static void walk(sheet *s, const WCHAR *raw, const WCHAR *want, DWORD index)
{
    const WCHAR *p = raw, *e, *c;
    BOOL first = TRUE;
    for (; *p; p = e, first = FALSE) {
        const WCHAR *end;
        for (e = p; *e && *e != '\r' && *e != '\n'; e++) ;
        end = e;
        while (*e == '\r' || *e == '\n') e++;
        if (first) continue;
        for (c = p; c < end && *c != ':'; c++) ;
        if (c == end || c == p) continue;
        if (want && (!same(p, (SIZE_T)(c - p), want) || index--)) continue;
        {
            const WCHAR *v = c + 1;
            while (v < end && (*v == ' ' || *v == '\t')) v++;
            while (end > v && (end[-1] == ' ' || end[-1] == '\t')) end--;
            put(s, p, (SIZE_T)(c - p), v, (SIZE_T)(end - v));
        }
        if (want) return;
    }
}

VX_EXPORT DWORD WINAPI vx_WinHttpQueryHeadersEx(HINTERNET h, DWORD what, ULONGLONG flags, UINT page, PDWORD index, const void *const *name,
                                                PVOID buf, PDWORD len, ext_header **list, PDWORD count)
{
    DWORD id = what & 0xFFFF, n = 0, e = 0, need, i;
    WCHAR *raw = NULL, want[256];
    const char *known;
    sheet s;
    VX_TRACE("WinHttpQueryHeadersEx");
    (void)page;                                               /* (these Windows made wide text of the bytes long ago) */
    if (!len || !count || flags || (what & 0xFFFF0000 & ~(DWORD)(WIRE | TRAILERS | WINHTTP_QUERY_FLAG_REQUEST_HEADERS))) return ERROR_INVALID_PARAMETER;
    *count = 0;
    want[0] = 0;
    if (id == WINHTTP_QUERY_CUSTOM) {
        if (!name || !*name) return ERROR_INVALID_PARAMETER;
        for (i = 0; i < 255; i++) if (!(want[i] = what & WIRE ? ((const BYTE *)*name)[i] : ((const WCHAR *)*name)[i])) break;
        if (!i || i == 255) return ERROR_INVALID_PARAMETER;
    } else if (id != WINHTTP_QUERY_RAW_HEADERS) {             /* WINHTTP_QUERY_EX_ALL_HEADERS */
        if (!(known = header_name(id))) return ERROR_INVALID_PARAMETER;
        for (i = 0; known[i]; i++) want[i] = (BYTE)known[i];
        want[i] = 0;
    }
    if (what & TRAILERS) return ERROR_WINHTTP_HEADER_NOT_FOUND;
    if (!QueryHeaders(h, WINHTTP_QUERY_RAW_HEADERS_CRLF | (what & WINHTTP_QUERY_FLAG_REQUEST_HEADERS), NULL, NULL, &n, NULL) && (e = GetLastError()) != ERROR_INSUFFICIENT_BUFFER) return e;
    if (!(raw = room((SIZE_T)n + 2 * sizeof(WCHAR)))) return ERROR_NOT_ENOUGH_MEMORY;
    if (!QueryHeaders(h, WINHTTP_QUERY_RAW_HEADERS_CRLF | (what & WINHTTP_QUERY_FLAG_REQUEST_HEADERS), NULL, raw, &n, NULL)) { e = GetLastError(); give(raw); return e; }
    if (!(what & WINHTTP_QUERY_FLAG_REQUEST_HEADERS) && (raw[0] == '\r' || !raw[0])) { give(raw); return ERROR_WINHTTP_INCORRECT_HANDLE_STATE; }      /* no answer yet: Vista gives an empty one */
    vx_memset(&s, 0, sizeof(s));
    s.wire = (what & WIRE) != 0;
    walk(&s, raw, want[0] ? want : NULL, index ? *index : 0);
    need = (DWORD)(s.count * sizeof(ext_header) + s.bytes);
    if (!s.count) e = ERROR_WINHTTP_HEADER_NOT_FOUND;
    else if (!buf || *len < need) { *len = need; e = ERROR_INSUFFICIENT_BUFFER; }
    else {
        DWORD all = s.count;
        s.list = buf;
        s.text = (BYTE *)(s.list + all);
        s.count = 0;
        s.bytes = 0;
        walk(&s, raw, want[0] ? want : NULL, index ? *index : 0);
        *len = need;
        *count = all;
        if (list) *list = buf;
        if (index) ++*index;
        e = 0;
    }
    give(raw);
    return e;
}

/* Without WINHTTP_READ_DATA_EX_FLAG_FILL_BUFFER what is there is given at once. The old function
 * waits until the buffer is full, on a synchronous handle: there it is asked first how much there is.
 * (An asynchronous caller has no <got>: Learn. Its reads end with what came anyway.) */
VX_EXPORT DWORD WINAPI vx_WinHttpReadDataEx(HINTERNET h, LPVOID buf, DWORD len, LPDWORD got, ULONGLONG flags, DWORD size, PVOID property)
{
    VX_TRACE("WinHttpReadDataEx");
    if (got) *got = 0;
    if ((flags & ~(ULONGLONG)1) || size || property) return ERROR_INVALID_PARAMETER;
    if (got && !(flags & 1) && len) {
        DWORD n = 0;
        if (!DataAvailable(h, &n)) return GetLastError();
        if (n < len) len = n;
        if (!len) return ERROR_SUCCESS;                       /* the end */
    }
    return ReadData(h, buf, len, got) ? ERROR_SUCCESS : GetLastError();
}
