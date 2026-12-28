/* net.c - fetching from the Store's catalog, winget's list and the makers' sites, with Windows' WinHTTP.
 *
 * TLS as in vxupd.c: Windows 7 and 8 have TLS 1.2 but leave it off unless asked; on Vista VistaExt runs this program,
 * and secvx.dll gives it TLS 1.2. Nothing about the PC or the user is sent. */
#include "store.h"
#include <winhttp.h>
#include <wincrypt.h>

void blob_free(blob *b) { if (b->d) HeapFree(GetProcessHeap(), 0, b->d); b->d = NULL; b->n = 0; }

void base_url(const WCHAR *path, BOOL winget, WCHAR *out, SIZE_T cch)
{
    if (GetEnvironmentVariableW(L"VX_STORE_URL", out, 200)) vx_wcscatn(out, winget ? L"/winget/" : L"/store/", cch);
    else vx_wcscpyn(out, winget ? L"https://cdn.winget.microsoft.com/cache/" : L"https://storeedgefd.dsx.mp.microsoft.com/v9.0/", cch);
    vx_wcscatn(out, path, cch);
}

typedef struct { HINTERNET s, c, r; } request;

static void vx_cat_u64(WCHAR *out, SIZE_T cch, ULONGLONG v)
{
    WCHAR d[24];
    int i = 23;
    d[23] = 0;
    do {                                                     /* (32-bit code has no 64-bit division here) */
        ULONGLONG q = 0, rest = 0;
        int b;
        for (b = 63; b >= 0; b--) { rest = rest << 1 | (v >> b & 1); q <<= 1; if (rest >= 10) rest -= 10, q |= 1; }
        d[--i] = (WCHAR)('0' + (int)rest);
        v = q;
    } while (v);
    vx_wcscatn(out, d + i, cch);
}

static void hang_up(request *q)
{
    if (q->r) WinHttpCloseHandle(q->r);
    if (q->c) WinHttpCloseHandle(q->c);
    if (q->s) WinHttpCloseHandle(q->s);
}

/* <from>: only from there on, if the server can (*status 206; 200: it sends everything). *status 0: no answer */
static BOOL ask(request *q, const WCHAR *url, const char *post, ULONGLONG from, DWORD *status)
{
    static WCHAR path[2100];
    WCHAR host[256], head[80] = L"Range: bytes=";
    URL_COMPONENTS u;
    DWORD sz = sizeof(*status), protos = 0x80 | 0x200 | 0x800, n = post ? (DWORD)vx_strlen(post) : 0;    /* TLS 1.0, 1.1, 1.2 */
    const WCHAR *p;
    *status = 0;
    vx_memset(q, 0, sizeof(*q));
    vx_memset(&u, 0, sizeof(u));
    u.dwStructSize = sizeof(u);
    u.lpszHostName = host; u.dwHostNameLength = 256;
    u.dwUrlPathLength = u.dwExtraInfoLength = u.dwUserNameLength = u.dwPasswordLength = (DWORD)-1;
    if (!WinHttpCrackUrl(url, 0, 0, &u) || (u.nScheme != INTERNET_SCHEME_HTTPS && u.nScheme != INTERNET_SCHEME_HTTP)) return FALSE;
    p = u.lpszUrlPath;                                       /* the path with its query, as it is written */
    vx_wcscpyn(path, p && *p ? p : L"/", 2100);
    if (path[0] != '/') return FALSE;
    if (!(q->s = WinHttpOpen(L"VistaExt", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0))) return FALSE;
    WinHttpSetOption(q->s, WINHTTP_OPTION_SECURE_PROTOCOLS, &protos, sizeof(protos));        /* (refused where unknown: no matter) */
    vx_cat_u64(head, 80, from);
    vx_wcscatn(head, L"-\r\n", 80);
    WinHttpSetTimeouts(q->s, 15000, 15000, 30000, 30000);
    return (q->c = WinHttpConnect(q->s, host, u.nPort, 0)) != NULL &&
           (q->r = WinHttpOpenRequest(q->c, post ? L"POST" : L"GET", path, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                      WINHTTP_FLAG_ESCAPE_DISABLE | (u.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0))) != NULL &&
           WinHttpSendRequest(q->r, post ? L"Content-Type: application/json\r\n" : from ? head : WINHTTP_NO_ADDITIONAL_HEADERS, post || from ? (DWORD)-1 : 0,
                              (void *)post, n, n, 0) &&
           WinHttpReceiveResponse(q->r, NULL) &&
           WinHttpQueryHeaders(q->r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, status, &sz,
                               WINHTTP_NO_HEADER_INDEX) && (*status == 200 || (*status == 206 && from));
}

/* worth another try: no answer, or the server says that it is busy or in trouble */
static BOOL passing(DWORD status) { return !status || status == 408 || status == 429 || status >= 500; }

static int get_once(const WCHAR *url, const char *post, DWORD max, blob *out, DWORD *status)
{
    request q;
    DWORD cap = 65536, got;
    BOOL ok = FALSE;
    out->d = NULL; out->n = 0;
    if (ask(&q, url, post, 0, status) && (out->d = HeapAlloc(GetProcessHeap(), 0, cap + 1))) {
        for (;;) {
            if (out->n == cap) {
                BYTE *b;
                if (cap >= max || !(b = HeapReAlloc(GetProcessHeap(), 0, out->d, (SIZE_T)cap * 2 + 1))) break;
                out->d = b; cap *= 2;
            }
            if (!WinHttpReadData(q.r, out->d + out->n, cap - out->n, &got)) break;
            if (!got) { ok = TRUE; break; }
            out->n += got;
        }
    }
    hang_up(&q);
    if (!ok) { blob_free(out); return ST_NO_ANSWER; }
    out->d[out->n] = 0;
    return ST_OK;
}

int net_get(const WCHAR *url, const char *post, DWORD max, blob *out)
{
    DWORD status;
    int r = get_once(url, post, max, out, &status);
    if (r != ST_OK && passing(status)) { Sleep(1000); r = get_once(url, post, max, out, &status); }
    return r;
}

/* ---- SHA-256 (CryptoAPI's AES provider has it from Vista on) ---- */
typedef struct { HCRYPTPROV p; HCRYPTHASH h; } sha;
static BOOL sha_begin(sha *s)
{
    s->p = 0; s->h = 0;
    return CryptAcquireContextW(&s->p, NULL, NULL, PROV_RSA_AES, CRYPT_VERIFYCONTEXT) && CryptCreateHash(s->p, CALG_SHA_256, 0, 0, &s->h);
}
static BOOL sha_end(sha *s, const BYTE *want)                /* and clears up */
{
    BYTE v[SHA_SIZE];
    DWORD n = SHA_SIZE, i;
    BOOL same = s->h && CryptGetHashParam(s->h, HP_HASHVAL, v, &n, 0) && n == SHA_SIZE;
    for (i = 0; same && i < SHA_SIZE; i++) same = v[i] == want[i];
    if (s->h) CryptDestroyHash(s->h);
    if (s->p) CryptReleaseContext(s->p, 0);
    return same;
}

BOOL sha_is(const BYTE *d, DWORD n, const BYTE *want)
{
    sha s;
    BOOL ok = sha_begin(&s) && CryptHashData(s.h, d, n, 0);
    return sha_end(&s, want) && ok;
}

BOOL sha_from_hex(span h, BYTE *out)
{
    DWORD i;
    if (h.n >= 2 && (*h.s == '"' || *h.s == '\'')) h.s++, h.n -= 2;
    if (h.n != 2 * SHA_SIZE) return FALSE;
    for (i = 0; i < h.n; i++) {
        char c = h.s[i];
        int v = c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1;
        if (v < 0) return FALSE;
        out[i / 2] = (BYTE)(i & 1 ? out[i / 2] | v : v << 4);
    }
    return TRUE;
}

/* ---- a maker's installer ---- */
static ULONGLONG length_of(HINTERNET r)
{
    WCHAR t[32];
    DWORD n = sizeof(t), i;
    ULONGLONG v = 0;
    if (!WinHttpQueryHeaders(r, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, t, &n, WINHTTP_NO_HEADER_INDEX)) return 0;
    for (i = 0; i < n / sizeof(WCHAR) && t[i] >= '0' && t[i] <= '9'; i++) v = v * 10 + (t[i] - '0');
    return v;
}

/* does the answer to "from <at> on" begin there? (Content-Range: bytes 100-199/200) */
static BOOL starts_at(HINTERNET r, ULONGLONG at)
{
    WCHAR t[100];
    DWORD n = sizeof(t), i = 6;
    ULONGLONG v = 0;
    if (!WinHttpQueryHeaders(r, WINHTTP_QUERY_CONTENT_RANGE, WINHTTP_HEADER_NAME_BY_INDEX, t, &n, WINHTTP_NO_HEADER_INDEX) || vx_wcsnicmp(t, L"bytes ", 6)) return FALSE;
    for (; t[i] >= '0' && t[i] <= '9'; i++) v = v * 10 + (t[i] - '0');
    return i > 6 && t[i] == '-' && v == at;
}

static void progress(ULONGLONG have, ULONGLONG of)
{
    WCHAR l[80] = L"PROGRESS\t";
    vx_cat_num(l, 80, (ULONG_PTR)(have >> 10));              /* KB: fits in 32 bits up to 4 TB */
    vx_wcscatn(l, L"\t", 80);
    vx_cat_num(l, 80, (ULONG_PTR)(of >> 10));
    vx_wcscatn(l, L"\r\n", 80);
    con_write(l);
}

/* as a browser marks its downloads: Windows then asks before it starts, and shows who signed it */
static void mark(const WCHAR *file)
{
    static const char zone[] = "[ZoneTransfer]\r\nZoneId=3\r\n";
    WCHAR s[MAX_PATH + 20];
    HANDLE f;
    DWORD put;
    vx_wcscpyn(s, file, MAX_PATH);
    vx_wcscatn(s, L":Zone.Identifier", MAX_PATH + 20);
    if ((f = CreateFileW(s, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL)) == INVALID_HANDLE_VALUE) return;      /* (FAT has none) */
    WriteFile(f, zone, sizeof(zone) - 1, &put, NULL);
    CloseHandle(f);
}

#define PIECE 65536
int net_save(const WCHAR *url, const WCHAR *file, const BYTE *want)
{
    WCHAR part[MAX_PATH + 8];
    request q;
    sha s;
    HANDLE f;
    BYTE *b = HeapAlloc(GetProcessHeap(), 0, PIECE);
    ULONGLONG have = 0, of;
    DWORD got, put, last, status;
    int r = ST_NO_ANSWER, tries = 0, idle = 0;
    if (!b) return ST_NOT_WRITTEN;
    vx_wcscpyn(part, file, MAX_PATH);
    vx_wcscatn(part, L".part", MAX_PATH + 8);
    if ((f = CreateFileW(part, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL)) == INVALID_HANDLE_VALUE) {
        HeapFree(GetProcessHeap(), 0, b);
        return ST_NOT_WRITTEN;
    }
    con_write(L"PART\t"); con_write(part); con_write(L"\r\n");    /* (whoever ends this program deletes it) */
    if (!sha_begin(&s)) r = ST_NOT_WRITTEN;
    /* a connection that breaks is taken up where it stopped; three times without a byte in between, and that was it */
    else for (last = GetTickCount(); r == ST_NO_ANSWER && idle < 3 && tries < 20; tries++) {
        ULONGLONG before = have;
        if (tries) Sleep(1000 << idle);
        if (ask(&q, url, NULL, have, &status) && (status != 206 || starts_at(q.r, have))) {
            if (status == 200 && have) {                     /* everything again */
                LARGE_INTEGER zero;
                zero.QuadPart = 0;
                sha_end(&s, want);
                have = 0;
                if (!sha_begin(&s) || !SetFilePointerEx(f, zero, NULL, FILE_BEGIN) || !SetEndOfFile(f)) { hang_up(&q); r = ST_NOT_WRITTEN; break; }
            }
            if ((of = length_of(q.r))) of += have;
            progress(have, of);
            for (;;) {
                if (!WinHttpReadData(q.r, b, PIECE, &got)) break;
                if (!got) { if (!of || have == of) r = ST_OK; break; }
                if (!CryptHashData(s.h, b, got, 0) || !WriteFile(f, b, got, &put, NULL) || put != got) { r = ST_NOT_WRITTEN; break; }
                have += got;
                if (GetTickCount() - last >= 250) { progress(have, of); last = GetTickCount(); }
            }
            if (r == ST_OK) progress(have, have);
        } else if (!passing(status)) tries = 20;             /* "not found" and the like */
        hang_up(&q);
        idle = have > before ? 0 : idle + 1;
    }
    CloseHandle(f);
    HeapFree(GetProcessHeap(), 0, b);
    if (!sha_end(&s, want) && r == ST_OK) r = ST_NOT_IT;
    if (r == ST_OK && !MoveFileExW(part, file, 0)) r = ST_NOT_WRITTEN;      /* (never over a file that is there) */
    if (r == ST_OK) mark(file); else DeleteFileW(part);
    return r;
}
