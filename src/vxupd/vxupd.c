/* vxupd.exe - is there a newer VistaExt? (the window's "Check for updates")
 *
 * Reads the list of VistaExt's releases from GitHub's API, newest first
 * (docs.github.com, "List releases": an array of objects with tag_name, name,
 * html_url, draft, prerelease, published_at), and finds this build in it by
 * its name (thisversion.h, VX_VERSION_NAME: "Beta 1.8 test 2", released with
 * the tag "Beta-1.8-test2"). It sends nothing about the PC: a plain GET with
 * a generic User-Agent, which GitHub's API requires.
 *
 * Output (UTF-8 when redirected), one item a line:
 *   THIS <this build's name>
 *   NAME <the newest release's name>    URL <its page>    DATE <published>
 * Exit codes: 0 this build is the newest, 10 a newer one exists, 11 this build
 * is not among the published ones (a build of one's own), 2 the list could
 * not be read.
 *
 * TLS: GitHub accepts TLS 1.2 only. Windows 7 and 8 have it, but WinHTTP
 * leaves it off unless asked (winhtvx.c says more): it is asked for here.
 * Vista's SChannel has none usable: there VistaExt runs this program
 * (vxcenter registers it), and secvx.dll gives it TLS 1.2 as it does Discord.
 * VX_UPDATE_URL (environment) replaces the address: tests. */
#include "../common/vx.h"
#include "../common/console.h"
#include "../common/thisversion.h"
#include <winhttp.h>

#define LIST_URL L"https://api.github.com/repos/StupidKrypt/vista7EXT/releases?per_page=100"
#define MAX_BODY (4u << 20)
#define MAX_REL 100

typedef struct { WCHAR name[128], tag[128], url[300], date[40]; BOOL draft; } release;

/* <why>: Windows' error, or what the server answered instead of 200 */
static BYTE *fetch(const WCHAR *url, DWORD *len, DWORD *why)
{
    WCHAR host[256], path[1024];
    URL_COMPONENTS u;
    HINTERNET s = NULL, c = NULL, r = NULL;
    DWORD status = 0, sz = sizeof(status), got, cap = 65536, n = 0, protos = 0x80 | 0x200 | 0x800;   /* TLS 1.0, 1.1, 1.2 */
    BYTE *buf = NULL;
    BOOL ok = FALSE;
    vx_memset(&u, 0, sizeof(u));
    u.dwStructSize = sizeof(u);
    u.lpszHostName = host; u.dwHostNameLength = 256;
    u.lpszUrlPath = path; u.dwUrlPathLength = 1024;
    if (!WinHttpCrackUrl(url, 0, 0, &u)) { *why = GetLastError(); return NULL; }
    {                                                       /* the path with its query */
        const WCHAR *q = url + (u.nScheme == INTERNET_SCHEME_HTTPS ? 8 : 7);
        while (*q && *q != '/') q++;
        vx_wcscpyn(path, *q ? q : L"/", 1024);
    }
    if (!(s = WinHttpOpen(L"VistaExt-update-check", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0))) {
        *why = GetLastError();
        return NULL;
    }
    WinHttpSetOption(s, WINHTTP_OPTION_SECURE_PROTOCOLS, &protos, sizeof(protos));     /* (refused where unknown: no matter) */
    WinHttpSetTimeouts(s, 15000, 15000, 15000, 30000);
    if (!(c = WinHttpConnect(s, host, u.nPort, 0))) goto out;
    if (!(r = WinHttpOpenRequest(c, L"GET", path, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                 u.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0))) goto out;
    if (!WinHttpSendRequest(r, L"Accept: application/vnd.github+json\r\n", (DWORD)-1, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(r, NULL)) goto out;
    if (!WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz,
                             WINHTTP_NO_HEADER_INDEX) || status != 200) goto out;
    if (!(buf = HeapAlloc(GetProcessHeap(), 0, cap + 1))) goto out;
    for (;;) {
        if (n == cap) {
            BYTE *b;
            if (cap >= MAX_BODY || !(b = HeapReAlloc(GetProcessHeap(), 0, buf, cap * 2 + 1))) goto out;
            buf = b; cap *= 2;
        }
        if (!WinHttpReadData(r, buf + n, cap - n, &got)) goto out;
        if (!got) break;
        n += got;
    }
    buf[n] = 0;
    *len = n;
    ok = TRUE;
out:
    *why = status && status != 200 ? status : GetLastError();
    if (r) WinHttpCloseHandle(r);
    if (c) WinHttpCloseHandle(c);
    WinHttpCloseHandle(s);
    if (!ok && buf) { HeapFree(GetProcessHeap(), 0, buf); buf = NULL; }
    return buf;
}

/* a JSON string at d[*i] (the opening quote), into out (UTF-16); *i ends
 * after the closing quote */
static void json_string(const BYTE *d, DWORD n, DWORD *i, WCHAR *out, DWORD cap)
{
    char u8[1024];
    DWORD k = 0, j = *i + 1;
    while (j < n && d[j] != '"') {
        unsigned c = d[j++];
        if (c == '\\' && j < n) {
            c = d[j++];
            if (c == 'n') c = '\n';
            else if (c == 't') c = '\t';
            else if (c == 'r') c = '\r';
            else if (c == 'b' || c == 'f') c = ' ';
            else if (c == 'u' && j + 4 <= n) {
                unsigned v = 0, h;
                for (h = 0; h < 4; h++) {
                    BYTE x = d[j + h];
                    v = v * 16 + (x >= '0' && x <= '9' ? x - '0' : (x | 32) >= 'a' && (x | 32) <= 'f' ? (x | 32) - 'a' + 10 : 0);
                }
                j += 4;
                if (v < 0x80) c = v;
                else {                                           /* as UTF-8 (surrogates: one '?' each) */
                    if (v >= 0xD800 && v < 0xE000) v = '?';
                    if (v < 0x800) { if (k + 2 < sizeof(u8)) { u8[k++] = (char)(0xC0 | v >> 6); u8[k++] = (char)(0x80 | (v & 63)); } }
                    else if (k + 3 < sizeof(u8)) {
                        u8[k++] = (char)(0xE0 | v >> 12); u8[k++] = (char)(0x80 | (v >> 6 & 63)); u8[k++] = (char)(0x80 | (v & 63));
                    }
                    continue;
                }
            }
        }
        if (k + 1 < sizeof(u8)) u8[k++] = (char)c;
    }
    *i = j < n ? j + 1 : n;
    if (!out) return;
    k = (DWORD)MultiByteToWideChar(CP_UTF8, 0, u8, (int)k, out, (int)cap - 1);
    out[k < cap ? k : cap - 1] = 0;
}

/* the releases in the list: each object of the top-level array, its own
 * members only (an author's or asset's "name" is one level deeper) */
static int parse(const BYTE *d, DWORD n, release *rel, int max)
{
    DWORD i = 0;
    int depth = 0, count = 0;
    WCHAR key[32];
    while (i < n) {
        BYTE c = d[i];
        if (c == '"') {
            json_string(d, n, &i, depth == 2 ? key : NULL, 32);
            if (depth != 2 || count > max) continue;
            while (i < n && (d[i] == ' ' || d[i] == '\n' || d[i] == '\r' || d[i] == '\t')) i++;
            if (i >= n || d[i] != ':') continue;                  /* a value, not a key */
            i++;
            while (i < n && (d[i] == ' ' || d[i] == '\n' || d[i] == '\r' || d[i] == '\t')) i++;
            if (count < 1 || count > max) continue;
            {
                release *r = &rel[count - 1];
                WCHAR *dst = !vx_wcsicmp(key, L"name") ? r->name : !vx_wcsicmp(key, L"tag_name") ? r->tag :
                             !vx_wcsicmp(key, L"html_url") ? r->url : !vx_wcsicmp(key, L"published_at") ? r->date : NULL;
                DWORD cap = dst == r->url ? 300 : dst == r->date ? 40 : 128;
                if (i < n && d[i] == '"') { if (dst) json_string(d, n, &i, dst, cap); else json_string(d, n, &i, NULL, 0); }
                else if (!vx_wcsicmp(key, L"draft") && i + 4 <= n && d[i] == 't' && d[i + 1] == 'r' && d[i + 2] == 'u' && d[i + 3] == 'e') r->draft = TRUE;
            }
            continue;
        }
        if (c == '[' || c == '{') {
            depth++;
            if (depth == 2 && c == '{') {
                count++;
                if (count <= max) vx_memset(&rel[count - 1], 0, sizeof(release));
            }
        } else if (c == ']' || c == '}') depth--;
        i++;
    }
    return count < max ? count : max;
}

/* "Beta 1.8 test 2" and "Beta-1.8-test2" alike: letters, digits and dots, in lower case */
static void norm(const WCHAR *s, WCHAR *out, DWORD cap)
{
    DWORD k = 0;
    for (; *s && k + 1 < cap; s++) {
        WCHAR c = *s;
        if (c >= 'A' && c <= 'Z') c += 32;
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.') out[k++] = c;
    }
    out[k] = 0;
}

static BOOL is_this(const release *r, const WCHAR *mine)
{
    WCHAR a[128];
    norm(r->name, a, 128);
    if (a[0] && !vx_wcscmp(a, mine)) return TRUE;
    norm(r->tag, a, 128);
    return a[0] && !vx_wcscmp(a, mine);
}

int wmain(int argc, WCHAR **argv)
{
    static release rel[MAX_REL];
    WCHAR url[1024], mine[128], name[128];
    DWORD len = 0, why = 0;
    BYTE *body;
    int n, i, k = 0, first = -1, at = -1;
    (void)argc; (void)argv;
    MultiByteToWideChar(CP_UTF8, 0, VX_VERSION_NAME, -1, name, 128);
    norm(name, mine, 128);
    con_print(L"THIS %s\r\n", name);
    if (!GetEnvironmentVariableW(L"VX_UPDATE_URL", url, 1024)) vx_wcscpyn(url, LIST_URL, 1024);
    if (!(body = fetch(url, &len, &why))) {
        con_print(L"ERROR %u\r\n", (unsigned)why);
        return 2;
    }
    n = parse(body, len, rel, MAX_REL);
    HeapFree(GetProcessHeap(), 0, body);
    for (i = 0; i < n; i++) {
        if (rel[i].draft || (!rel[i].name[0] && !rel[i].tag[0])) continue;
        if (first < 0) first = i;
        if (at < 0 && is_this(&rel[i], mine)) at = k;
        k++;
    }
    if (first < 0) { con_print(L"ERROR no releases\r\n"); return 2; }
    con_print(L"NAME %s\r\nURL %s\r\nDATE %s\r\n", rel[first].name[0] ? rel[first].name : rel[first].tag, rel[first].url, rel[first].date);
    return at == 0 ? 0 : at > 0 ? 10 : 11;
}
