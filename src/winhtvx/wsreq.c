/* wsreq.c - a request marked with WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET, made
 * here (ws_int.h says why), and its answer: 101, or whatever else the server
 * says, which the program reads as from any request.
 *
 * As Windows 8.1 does it (its winhttp.dll was watched, tests/vm/ws): redirects
 * are followed, a name and password for Basic given beforehand go out with the
 * first request, a proxy gets CONNECT for http too, and an answer 101 that does
 * not fit the key fails in WinHttpWebSocketCompleteUpgrade.
 * Not done: sign-in with NTLM, Negotiate, Digest or Passport (the program gets
 * the server's 401 or the proxy's 407), and cookies that WinHTTP kept from
 * earlier answers (it does not give them out; those the program sets go along). */
#include "ws_int.h"
#if VX_OS < 602

#define HEAD_MOST 0x10000               /* as WinHTTP's own limit */
enum { R_NEW, R_SENDING, R_SENT, R_WAITING, R_ANSWER, R_TAKEN };
enum { B_NONE, B_LENGTH, B_CHUNKED, B_END };
enum { WORK_SEND = API_SEND_REQUEST, WORK_RECEIVE = API_RECEIVE_RESPONSE, WORK_READ = API_READ_DATA, WORK_AVAILABLE = API_QUERY_DATA_AVAILABLE };

typedef struct req {
    struct req *next;
    HINTERNET h;                        /* Windows' own handle */
    volatile LONG refs;                 /* 1 the handle, 1 each piece of work; the last one closes Windows' handle */
    volatile LONG closed;
    SRWLOCK lock;                       /* state, conn, head */
    int state;
    BOOL async, busy;
    BOOL mine;                          /* sent here: a request marked after it was sent is still Windows' */
    WINHTTP_STATUS_CALLBACK cb;
    DWORD cbflags;
    DWORD_PTR ctx;
    /* where to */
    BOOL secure, moved;
    WCHAR *host, *url;                  /* url: after a redirect */
    INTERNET_PORT port;
    char *path, *method, *headers;      /* headers: the program's, without those made here */
    char *hosthdr, *protocols, *extensions;
    BOOL basic[2];                      /* a name and password go along: to the server, to the proxy */
    WCHAR *user[2], *pass[2], *proxy, *bypass;
    BOOL direct;
    DWORD connect_ms, send_ms, recv_ms, disable, policy;
    tls_how how;
    char key[25];
    /* the answer */
    conn *c;
    char *head;
    DWORD head_n, status;
    BOOL from_proxy;
    int body;
    ULONG64 left;                       /* of the body, or of the chunk */
    BOOL chunk_begun;
    /* the work under way */
    int work;
    BYTE *buf;
    DWORD room, early;
} req;
static req *g_reqs;
static SRWLOCK g_lock = SRWLOCK_INIT;

static req *req_get(HINTERNET h)
{
    req *r;
    if (!g_reqs || !h) return NULL;
    AcquireSRWLockShared(&g_lock);
    for (r = g_reqs; r && r->h != h; r = r->next) ;
    if (r) InterlockedIncrement(&r->refs);
    ReleaseSRWLockShared(&g_lock);
    return r;
}

static void where_free(req *r)
{
    int i;
    ws_free(r->host); ws_free(r->url); ws_free(r->path); ws_free(r->method); ws_free(r->headers);
    ws_free(r->hosthdr); ws_free(r->protocols); ws_free(r->extensions); ws_free(r->proxy); ws_free(r->bypass);
    for (i = 0; i < 2; i++) {
        if (r->pass[i]) SecureZeroMemory(r->pass[i], vx_wcslen(r->pass[i]) * sizeof(WCHAR));
        ws_free(r->user[i]); ws_free(r->pass[i]);
        r->user[i] = r->pass[i] = NULL;
        r->basic[i] = FALSE;
    }
    if (r->how.client) CertFreeCertificateContext(r->how.client);
    r->how.client = NULL;
    r->host = r->url = r->proxy = r->bypass = NULL;
    r->path = r->method = r->headers = r->hosthdr = r->protocols = r->extensions = NULL;
}

static void req_put(req *r)
{
    if (InterlockedDecrement(&r->refs)) return;
    WinHttpCloseHandle(r->h);                   /* its HANDLE_CLOSING is the last the program hears */
    conn_free(r->c);
    where_free(r);
    ws_free(r->head);
    ws_free(r);
}

static req *req_mine(HINTERNET h)
{
    req *r = req_get(h);
    if (r && !r->mine) { req_put(r); r = NULL; }
    return r;
}

BOOL req_is(HINTERNET h)
{
    req *r = req_mine(h);
    if (r) req_put(r);
    return r != NULL;
}

static void tell(req *r, DWORD status, void *info, DWORD len)
{
    if (r->cb && (r->cbflags & status) && !r->closed) r->cb(r->h, r->ctx, status, info, len);
}
static void tell_text(void *who, DWORD status, const WCHAR *text) { tell(who, status, (void *)text, (DWORD)vx_wcslen(text) + 1); }

/* ---- marking ------------------------------------------------------------------- */
static void take_async(const note *n, void *to) { *(BOOL *)to = n->async; }
static void take_sent(const note *n, void *to) { *(BOOL *)to = n->sent; }

BOOL req_mark(HINTERNET h)
{
    DWORD type = 0, n = sizeof(type);
    HINTERNET p;
    BOOL sent = FALSE;
    req *r = req_get(h);
    if (r) { req_put(r); return TRUE; }
    if (!WinHttpQueryOption(h, WINHTTP_OPTION_HANDLE_TYPE, &type, &n)) return FALSE;
    if (type != WINHTTP_HANDLE_TYPE_REQUEST) { SetLastError(ERR_TYPE); return FALSE; }
    if (!(r = ws_alloc(sizeof(*r)))) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return FALSE; }
    r->h = h;
    r->refs = 1;
    note_read(h, take_sent, &sent);
    r->mine = !sent;
    InitializeSRWLock(&r->lock);
    if ((p = ws_parent(ws_parent(h)))) note_read(p, take_async, &r->async);
    AcquireSRWLockExclusive(&g_lock);
    r->next = g_reqs;
    g_reqs = r;
    ReleaseSRWLockExclusive(&g_lock);
    return TRUE;
}

/* ---- small text helpers (the answer is bytes, the program's side wide) ------------ */
static char *narrow(const WCHAR *w, SIZE_T n)
{
    int k = WideCharToMultiByte(CP_ACP, 0, w, (int)n, NULL, 0, NULL, NULL);
    char *s = ws_alloc((SIZE_T)k + 1);
    if (s) WideCharToMultiByte(CP_ACP, 0, w, (int)n, s, k, NULL, NULL);
    return s;
}
static WCHAR *widen(const char *s, SIZE_T n)
{
    int k = n ? MultiByteToWideChar(CP_ACP, 0, s, (int)n, NULL, 0) : 0;
    WCHAR *w = ws_alloc(((SIZE_T)k + 1) * sizeof(WCHAR));
    if (w && k) MultiByteToWideChar(CP_ACP, 0, s, (int)n, w, k);
    return w;
}

typedef struct { char *p; SIZE_T n, room; BOOL bad; } text;
static void add(text *t, const char *s, SIZE_T n)
{
    if (t->n + n + 1 > t->room) {
        SIZE_T room = (t->n + n + 1) * 2;
        char *p = ws_alloc(room);
        if (!p) { t->bad = TRUE; return; }
        if (t->p) { vx_memcpy(p, t->p, t->n); SecureZeroMemory(t->p, t->room); ws_free(t->p); }
        t->p = p;
        t->room = room;
    }
    vx_memcpy(t->p + t->n, s, n);
    t->n += n;
    t->p[t->n] = 0;
}
static void adds(text *t, const char *s) { add(t, s, vx_strlen(s)); }

/* the next line of a head: FALSE at its end */
static BOOL next_line(const char **p, const char *end, const char **s, DWORD *n)
{
    const char *e;
    if (*p >= end) return FALSE;
    for (e = *p; e < end && *e != '\r' && *e != '\n'; e++) ;
    *s = *p;
    *n = (DWORD)(e - *p);
    if (e < end && *e == '\r') e++;
    if (e < end && *e == '\n') e++;
    *p = e;
    return *n != 0;
}

/* "name: value" in a line? */
static BOOL is_header(const char *s, DWORD n, const char *name, DWORD len, const char **v, DWORD *vn)
{
    DWORD i;
    if (n <= len || s[len] != ':' || !wsf_same(s, len, name, len)) return FALSE;
    for (i = len + 1; i < n && (s[i] == ' ' || s[i] == '\t'); i++) ;
    while (n > i && (s[n - 1] == ' ' || s[n - 1] == '\t')) n--;
    *v = s + i;
    *vn = n - i;
    return TRUE;
}

/* the <index>th header of that name in a head whose first line is the status */
static BOOL find(const char *head, DWORD size, const char *name, DWORD index, const char **v, DWORD *vn)
{
    const char *p = head, *s;
    DWORD n, len = (DWORD)vx_strlen(name);
    if (!next_line(&p, head + size, &s, &n)) return FALSE;
    while (next_line(&p, head + size, &s, &n))
        if (is_header(s, n, name, len, v, vn) && !index--) return TRUE;
    return FALSE;
}

/* ---- what to send and where: read from Windows' handle ------------------------------ */
HINTERNET ws_parent(HINTERNET h)
{
    HINTERNET p = NULL;
    DWORD n = sizeof(p);
    return h && WinHttpQueryOption(h, WINHTTP_OPTION_PARENT_HANDLE, &p, &n) ? p : NULL;
}

static WCHAR *option_text(HINTERNET h, DWORD option)
{
    DWORD n = 0;
    WCHAR *w;
    WinHttpQueryOption(h, option, NULL, &n);
    if (!n || n > 0x20000 || !(w = ws_alloc(n + sizeof(WCHAR)))) return NULL;
    if (WinHttpQueryOption(h, option, w, &n)) return w;
    ws_free(w);
    return NULL;
}

static DWORD option_ms(HINTERNET h, DWORD option, DWORD def)
{
    DWORD v = def, n = sizeof(v);
    if (!WinHttpQueryOption(h, option, &v, &n)) v = def;
    return v ? v : INFINITE;                                /* (0 and -1: no end) */
}

/* the callback: who inherits what is Windows' business, so Windows is asked;
 * which events it wants is noted where the program set it */
typedef struct { WINHTTP_STATUS_CALLBACK cb; DWORD flags; BOOL found; } cbwant;
static void take_cb(const note *n, void *to) { cbwant *w = to; if (n->has_cb && n->cb == w->cb) { w->flags = n->cbflags; w->found = TRUE; } }
static void callback_of(req *r)
{
    cbwant w;
    HINTERNET h;
    w.flags = 0;
    w.found = FALSE;
    w.cb = WinHttpSetStatusCallback(r->h, NULL, 0, 0);
    if (w.cb == WINHTTP_INVALID_STATUS_CALLBACK) w.cb = NULL;
    for (h = r->h; h && w.cb && !w.found; h = ws_parent(h)) note_read(h, take_cb, &w);
    if (!w.found) w.flags = WINHTTP_CALLBACK_FLAG_ALL_NOTIFICATIONS;
    if (w.cb) WinHttpSetStatusCallback(r->h, w.cb, w.flags, 0);
    r->cb = w.cb;
    r->cbflags = w.flags;
}

static void take_request(const note *n, void *to)
{
    req *r = to;
    int i;
    r->disable |= n->disable;
    if (n->enable & WINHTTP_ENABLE_SSL_REVOCATION) r->how.revocation = TRUE;
    if (n->has_policy) r->policy = n->policy;
    if (n->has_cert && n->cert && !r->how.client) r->how.client = CertDuplicateCertificateContext(n->cert);
    if (n->has_proto) r->how.proto = n->proto;
    for (i = 0; i < 2; i++) if (n->user[i] && !r->user[i]) { r->user[i] = ws_dup(n->user[i]); r->pass[i] = ws_dup(n->pass[i]); r->basic[i] = r->user[i] && r->pass[i]; }
}
static void take_proxy(const note *n, void *to)
{
    req *r = to;
    if (!n->has_proxy || r->proxy || r->direct) return;
    if (n->proxy.dwAccessType == WINHTTP_ACCESS_TYPE_NAMED_PROXY && n->proxy.lpszProxy) { r->proxy = ws_dup(n->proxy.lpszProxy); r->bypass = ws_dup(n->proxy.lpszProxyBypass); }
    else if (n->proxy.dwAccessType == WINHTTP_ACCESS_TYPE_NO_PROXY) r->direct = TRUE;
}

/* the proxy: what the program set on the request, else the session's, else the PC's */
static void proxy_of(req *r, HINTERNET session)
{
    WINHTTP_PROXY_INFO i;
    DWORD n = sizeof(i);
    BOOL ok;
    note_read(r->h, take_proxy, r);
    if (r->proxy || r->direct) return;
    vx_memset(&i, 0, sizeof(i));
    ok = session && WinHttpQueryOption(session, WINHTTP_OPTION_PROXY, &i, &n);
    if (!ok || i.dwAccessType == WINHTTP_ACCESS_TYPE_DEFAULT_PROXY) {
        if (ok) { if (i.lpszProxy) GlobalFree(i.lpszProxy); if (i.lpszProxyBypass) GlobalFree(i.lpszProxyBypass); }
        vx_memset(&i, 0, sizeof(i));
        WinHttpGetDefaultProxyConfiguration(&i);
    }
    if (i.dwAccessType == WINHTTP_ACCESS_TYPE_NAMED_PROXY && i.lpszProxy && i.lpszProxy[0]) { r->proxy = ws_dup(i.lpszProxy); r->bypass = ws_dup(i.lpszProxyBypass); }
    else r->direct = TRUE;
    if (i.lpszProxy) GlobalFree(i.lpszProxy);
    if (i.lpszProxyBypass) GlobalFree(i.lpszProxyBypass);
}

/* "https://host:port/path?x" into r: host, port, secure, path */
static BOOL url_of(req *r, const WCHAR *url)
{
    URL_COMPONENTS u;
    WCHAR *host;
    char *path;
    DWORD i;
    vx_memset(&u, 0, sizeof(u));
    u.dwStructSize = sizeof(u);
    u.dwHostNameLength = u.dwUrlPathLength = u.dwUserNameLength = u.dwPasswordLength = (DWORD)-1;
    if (!WinHttpCrackUrl(url, 0, 0, &u) || !u.dwHostNameLength || !u.lpszHostName) return FALSE;
    if (u.nScheme != INTERNET_SCHEME_HTTP && u.nScheme != INTERNET_SCHEME_HTTPS) return FALSE;
    if (!(host = ws_alloc((u.dwHostNameLength + 1) * sizeof(WCHAR)))) return FALSE;
    if (u.lpszHostName[0] == '[' && u.dwHostNameLength > 2) vx_memcpy(host, u.lpszHostName + 1, (u.dwHostNameLength - 2) * sizeof(WCHAR));
    else vx_memcpy(host, u.lpszHostName, u.dwHostNameLength * sizeof(WCHAR));
    path = u.dwUrlPathLength ? narrow(u.lpszUrlPath, u.dwUrlPathLength) : narrow(L"/", 1);
    for (i = 0; path && path[i]; i++) {
        if (path[i] == '#') { path[i] = 0; break; }
        if ((BYTE)path[i] <= ' ' || path[i] == 127) { ws_free(path); path = NULL; }      /* would end the line of the request */
    }
    if (!path) { ws_free(host); return FALSE; }
    ws_free(r->host);
    ws_free(r->path);
    r->host = host;
    r->path = path;
    r->port = u.nPort;
    r->secure = u.nScheme == INTERNET_SCHEME_HTTPS;
    return TRUE;
}

static const WCHAR made[] = L"Connection: Upgrade\r\nUpgrade: websocket\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Key: ";

static DWORD gather(req *r, LPCWSTR headers, DWORD hlen)
{
    static const char *const mine[] = { "Connection", "Upgrade", "Sec-WebSocket-Version", "Sec-WebSocket-Key", "Content-Length", "Transfer-Encoding", "Proxy-Authorization" };
    HINTERNET connect = ws_parent(r->h), session = ws_parent(connect);
    WCHAR *raw, *url, line[200];
    char *a = NULL;
    const char *p, *s, *v;
    text keep = { 0 }, protocols = { 0 }, extensions = { 0 };
    BOOL agent = FALSE, ok;
    DWORD n, vn, i, flags = 0, e = 0;
    where_free(r);
    r->disable = 0;
    r->policy = WINHTTP_OPTION_REDIRECT_POLICY_DEFAULT;
    vx_memset(&r->how, 0, sizeof(r->how));
    r->how.proto = 0x80 | 0x200 | 0x800;                   /* TLS 1.0 to 1.2, as WinHttpOpen here */
    r->direct = r->moved = FALSE;
    if (session) note_read(session, take_request, r);
    note_read(r->h, take_request, r);
    proxy_of(r, session);
    n = sizeof(flags);
    WinHttpQueryOption(r->h, WINHTTP_OPTION_SECURITY_FLAGS, &flags, &n);
    r->how.ignore = flags & (SECURITY_FLAG_IGNORE_UNKNOWN_CA | SECURITY_FLAG_IGNORE_CERT_WRONG_USAGE | SECURITY_FLAG_IGNORE_CERT_CN_INVALID | SECURITY_FLAG_IGNORE_CERT_DATE_INVALID);
    r->connect_ms = option_ms(r->h, WINHTTP_OPTION_CONNECT_TIMEOUT, 60000);
    r->send_ms = option_ms(r->h, WINHTTP_OPTION_SEND_TIMEOUT, 30000);
    r->recv_ms = option_ms(r->h, WINHTTP_OPTION_RECEIVE_TIMEOUT, 30000);
    /* the key; Windows' handle gets the headers too, for a program that looks */
    if (headers && headers[0] && !WinHttpAddRequestHeaders(r->h, headers, hlen, WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE)) return GetLastError();
    if (!wsf_newkey(r->key)) return ERROR_WINHTTP_INTERNAL_ERROR;
    wsprintfW(line, L"%s%S", made, r->key);
    WinHttpAddRequestHeaders(r->h, line, (DWORD)-1, WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
    if (!(url = option_text(r->h, WINHTTP_OPTION_URL))) return ERROR_WINHTTP_INVALID_URL;
    ok = url_of(r, url);
    ws_free(url);
    if (!ok) return ERROR_WINHTTP_INVALID_URL;
    n = 0;
    WinHttpQueryHeaders(r->h, WINHTTP_QUERY_RAW_HEADERS_CRLF | WINHTTP_QUERY_FLAG_REQUEST_HEADERS, NULL, NULL, &n, NULL);
    if (!n || !(raw = ws_alloc(n + 2 * sizeof(WCHAR)))) return ERROR_NOT_ENOUGH_MEMORY;
    if (WinHttpQueryHeaders(r->h, WINHTTP_QUERY_RAW_HEADERS_CRLF | WINHTTP_QUERY_FLAG_REQUEST_HEADERS, NULL, raw, &n, NULL)) a = narrow(raw, vx_wcslen(raw));
    ws_free(raw);
    if (!a) return ERROR_NOT_ENOUGH_MEMORY;
    p = a;
    if (next_line(&p, a + vx_strlen(a), &s, &n)) {          /* "GET /path HTTP/1.1", escaped as Windows would send it */
        for (i = 0; i < n && s[i] != ' '; i++) ;
        if (i && i < 32 && (r->method = ws_alloc(i + 1))) vx_memcpy(r->method, s, i);
        s += i + 1;
        n = n > i ? n - i - 1 : 0;
        for (i = 0; i < n && s[i] != ' '; i++) ;
        if (i && s[0] == '/') { char *path = ws_alloc(i + 1); if (path) { vx_memcpy(path, s, i); ws_free(r->path); r->path = path; } }
    }
    while (next_line(&p, a + vx_strlen(a), &s, &n)) {
        for (i = 0; i < sizeof(mine) / sizeof(mine[0]); i++) if (is_header(s, n, mine[i], (DWORD)vx_strlen(mine[i]), &v, &vn)) break;
        if (i < sizeof(mine) / sizeof(mine[0])) continue;
        if (is_header(s, n, "Host", 4, &v, &vn)) { ws_free(r->hosthdr); if ((r->hosthdr = ws_alloc(vn + 1))) vx_memcpy(r->hosthdr, v, vn); continue; }
        if (is_header(s, n, "User-Agent", 10, &v, &vn)) agent = TRUE;
        if (is_header(s, n, "Authorization", 13, &v, &vn)) r->basic[0] = FALSE;       /* the program does it itself */
        if (is_header(s, n, "Sec-WebSocket-Protocol", 22, &v, &vn)) { add(&protocols, v, vn); adds(&protocols, ","); }
        if (is_header(s, n, "Sec-WebSocket-Extensions", 24, &v, &vn)) { add(&extensions, v, vn); adds(&extensions, ","); }
        add(&keep, s, n);
        adds(&keep, "\r\n");
    }
    ws_free(a);
    if (!agent && session && (raw = option_text(session, WINHTTP_OPTION_USER_AGENT))) {
        if (raw[0] && (a = narrow(raw, vx_wcslen(raw)))) { adds(&keep, "User-Agent: "); adds(&keep, a); adds(&keep, "\r\n"); ws_free(a); }
        ws_free(raw);
    }
    r->headers = keep.p;
    r->protocols = protocols.p;
    r->extensions = extensions.p;
    if (keep.bad || protocols.bad || extensions.bad || !r->method) e = ERROR_NOT_ENOUGH_MEMORY;
    return e;
}

/* ---- the proxy ------------------------------------------------------------------- */
static BOOL like(const WCHAR *pat, SIZE_T np, const WCHAR *s, SIZE_T ns)               /* * is anything */
{
    while (np) {
        if (*pat == '*') {
            do { pat++; np--; } while (np && *pat == '*');
            if (!np) return TRUE;
            for (; ns; s++, ns--) if (like(pat, np, s, ns)) return TRUE;
            return FALSE;
        }
        if (!ns || vx_wcsnicmp(pat, s, 1)) return FALSE;
        pat++; np--; s++; ns--;
    }
    return !ns;
}

static BOOL local_name(const WCHAR *h)
{
    return !vx_wcsicmp(h, L"localhost") || !vx_wcsicmp(h, L"loopback") || !vx_wcsnicmp(h, L"127.", 4) || !vx_wcsicmp(h, L"::1");
}

/* past the proxy? Windows 8.1 does so for this PC itself too, unless "<-loopback>" is in the list */
static BOOL bypassed(const req *r)
{
    const WCHAR *p = r->bypass, *s;
    SIZE_T n, host = vx_wcslen(r->host), i, port;
    BOOL dots = FALSE, loop = local_name(r->host);
    for (i = 0; i < host; i++) if (r->host[i] == '.' || r->host[i] == ':') dots = TRUE;
    while (p && *p) {
        DWORD num = 0;
        while (*p == ';' || *p == ' ') p++;
        for (s = p; *p && *p != ';' && *p != ' '; p++) ;
        n = (SIZE_T)(p - s);
        if (!n) break;
        if (n == 11 && !vx_wcsnicmp(s, L"<-loopback>", 11)) { loop = FALSE; continue; }
        if (n == 7 && !vx_wcsnicmp(s, L"<local>", 7)) { if (!dots) return TRUE; continue; }
        if (n > 8 && !vx_wcsnicmp(s, L"https://", 8)) { if (!r->secure) continue; s += 8; n -= 8; }
        else if (n > 7 && !vx_wcsnicmp(s, L"http://", 7)) { if (r->secure) continue; s += 7; n -= 7; }
        for (port = n, i = 0; i < n; i++) if (s[i] == ':') port = port == n ? i : n + 1;            /* one colon: a port (more: IPv6) */
        if (port < n) { for (i = port + 1; i < n && s[i] >= '0' && s[i] <= '9'; i++) num = num * 10 + s[i] - '0'; if (num != r->port) continue; n = port; }
        else if (n > 2 && s[0] == '[' && s[n - 1] == ']') { s++; n -= 2; }
        if (like(s, n, r->host, host)) return TRUE;
    }
    return loop;
}

/* the <index>th proxy of the list for this kind of address: "http=a:1;https=b:2 c:3" */
static BOOL pick_proxy(const req *r, DWORD index, WCHAR *host /* 256 */, INTERNET_PORT *port)
{
    const WCHAR *p = r->proxy, *s, *kind = r->secure ? L"https" : L"http";
    SIZE_T n, i, k;
    while (p && *p) {
        DWORD num = 0;
        while (*p == ';' || *p == ' ') p++;
        for (s = p; *p && *p != ';' && *p != ' '; p++) ;
        n = (SIZE_T)(p - s);
        if (!n) break;
        for (i = 0; i < n && s[i] != '='; i++) ;
        if (i < n) {
            if (i != vx_wcslen(kind) || vx_wcsnicmp(s, kind, i)) continue;
            s += i + 1;
            n -= i + 1;
        }
        if (n > 7 && !vx_wcsnicmp(s, L"http://", 7)) { s += 7; n -= 7; }
        while (n && s[n - 1] == '/') n--;
        if (index--) continue;
        if (n && s[0] == '[') {                             /* IPv6 */
            k = 1;
            while (k < n && s[k] != ']') k++;
            if (k >= n || k > 255) return FALSE;
            vx_memcpy(host, s + 1, (k - 1) * sizeof(WCHAR));
            host[k - 1] = 0;
            k++;
        } else {
            k = 0;
            while (k < n && s[k] != ':') k++;
            if (!k || k > 255) return FALSE;
            vx_memcpy(host, s, k * sizeof(WCHAR));
            host[k] = 0;
        }
        if (k < n && s[k] == ':') for (k++; k < n && s[k] >= '0' && s[k] <= '9'; k++) num = num * 10 + s[k] - '0';
        *port = (INTERNET_PORT)(num ? num : 80);
        return TRUE;
    }
    return FALSE;
}

/* "name:password" in base 64 behind <label> */
static void add_basic(text *t, const char *label, const WCHAR *user, const WCHAR *pass)
{
    text in = { 0 };
    char *u = narrow(user, vx_wcslen(user)), *p = narrow(pass, vx_wcslen(pass)), *b;
    if (u && p) {
        adds(&in, u); adds(&in, ":"); adds(&in, p);
        if (in.p && !in.bad && (b = ws_alloc(in.n / 3 * 4 + 8))) {
            wsf_base64((const BYTE *)in.p, (DWORD)in.n, b);
            adds(t, label); adds(t, b); adds(t, "\r\n");
            SecureZeroMemory(b, vx_strlen(b));
            ws_free(b);
        }
    }
    if (p) SecureZeroMemory(p, vx_strlen(p));
    if (in.p) { SecureZeroMemory(in.p, in.room); ws_free(in.p); }
    ws_free(u);
    ws_free(p);
}

/* ---- the answer -------------------------------------------------------------------- */
/* "HTTP/1.1 101 ..." and its headers into r->head, the status into r->status */
static DWORD read_head(req *r, conn *c)
{
    char *b;
    DWORD n, got, e = 0, i, from;
    ws_free(r->head);
    r->head = NULL;
    r->status = 0;
    if (!(b = ws_alloc(HEAD_MOST))) return ERROR_NOT_ENOUGH_MEMORY;
    for (;;) {
        for (n = 0, from = 0;;) {
            if (n == HEAD_MOST) { e = ERR_ANSWER; goto done; }
            if ((e = conn_read(c, b + n, HEAD_MOST - n, &got))) goto done;
            if (!got) { e = n ? ERR_ANSWER : ERR_CONN; goto done; }
            n += got;
            if (ws_cmp(b, "HTTP/", min(n, 5))) { e = ERR_ANSWER; goto done; }
            for (i = from; i + 4 <= n && ws_cmp(b + i, "\r\n\r\n", 4); i++) ;
            if (i + 4 <= n) break;
            from = n > 3 ? n - 3 : 0;
        }
        i += 4;
        if (!conn_unread(c, b + i, n - i)) { e = ERROR_NOT_ENOUGH_MEMORY; goto done; }
        for (got = 5; got < i && b[got] != ' ' && b[got] != '\r'; got++) ;
        if (got + 4 > i || b[got] != ' ') { e = ERR_ANSWER; goto done; }
        for (got++, r->status = 0; b[got] >= '0' && b[got] <= '9' && r->status < 1000; got++) r->status = r->status * 10 + b[got] - '0';
        if (r->status < 100 || r->status > 999) { e = ERR_ANSWER; goto done; }
        if (r->status == 101 || r->status >= 200) break;                    /* (100, 102, 103: another will follow) */
    }
    if (!(r->head = ws_alloc(i + 1))) { e = ERROR_NOT_ENOUGH_MEMORY; goto done; }
    vx_memcpy(r->head, b, i);
    for (n = 0; n < i; n++) if (!r->head[n]) r->head[n] = ' ';               /* no ends in the middle */
    r->head_n = i;
done:
    ws_free(b);
    return e;
}

static void body_begin(req *r)
{
    const char *v;
    DWORD n, i;
    r->body = B_END;
    r->left = 0;
    r->chunk_begun = FALSE;
    if (r->status < 200 || r->status == 204 || r->status == 304 || r->from_proxy || !vx_strcmp(r->method, "HEAD")) r->body = B_NONE;
    else if (find(r->head, r->head_n, "Transfer-Encoding", 0, &v, &n) && wsf_has(v, n, "chunked")) r->body = B_CHUNKED;
    else if (find(r->head, r->head_n, "Content-Length", 0, &v, &n)) {
        for (i = 0; i < n && v[i] >= '0' && v[i] <= '9'; i++) r->left = r->left * 10 + v[i] - '0';
        r->body = B_LENGTH;
    }
}

/* the size line of the next chunk */
static DWORD next_chunk(req *r)
{
    char c = 0;
    DWORD got, e, n, k;
    BOOL digits = TRUE;
    for (k = r->chunk_begun ? 0 : 1; k < 2; k++) {                          /* the end of the last one's line first */
        r->left = 0;
        for (n = 0; ; n++) {
            if ((e = conn_read(r->c, &c, 1, &got))) return e;
            if (!got || n > 4096) return ERR_ANSWER;
            if (c == '\n') break;
            if (c == '\r') continue;
            if (!k) return ERR_ANSWER;
            if (digits && c >= '0' && c <= '9') r->left = r->left << 4 | (DWORD)(c - '0');
            else if (digits && (c | 32) >= 'a' && (c | 32) <= 'f') r->left = r->left << 4 | (DWORD)((c | 32) - 'a' + 10);
            else if (n) digits = FALSE;
            else return ERR_ANSWER;
            if (digits && r->left >> 60) return ERR_ANSWER;
        }
    }
    r->chunk_begun = TRUE;
    if (!r->left) r->body = B_NONE;                                         /* (what may follow is of no use) */
    return 0;
}

static DWORD body_read(req *r, void *buf, DWORD n, DWORD *got)
{
    DWORD e;
    *got = 0;
    if (r->body == B_CHUNKED && !r->left && (e = next_chunk(r))) return e;
    if (r->body == B_NONE || !n || !r->c || (r->body == B_LENGTH && !r->left)) return 0;
    if (r->body != B_END && r->left < n) n = (DWORD)r->left;
    if ((e = conn_read(r->c, buf, n, got))) return e;
    if (r->body != B_END) {
        if (!*got) return ERR_CONN;
        r->left -= *got;
    }
    return 0;
}

/* ---- sending ------------------------------------------------------------------------ */
/* host:port as it stands in a request (IPv6 in brackets) */
static void add_host(text *t, const req *r, BOOL port)
{
    char *h = narrow(r->host, vx_wcslen(r->host)), num[12];
    BOOL six = FALSE;
    const char *p;
    if (!h) { t->bad = TRUE; return; }
    for (p = h; *p; p++) if (*p == ':') six = TRUE;
    if (six) adds(t, "[");
    adds(t, h);
    if (six) adds(t, "]");
    if (port || r->port != (r->secure ? 443 : 80)) { wsprintfA(num, ":%u", r->port); adds(t, num); }
    ws_free(h);
}

/* a tunnel through the proxy: r->status is what it said */
static DWORD tunnel(req *r, conn *c)
{
    text t = { 0 };
    DWORD e;
    adds(&t, "CONNECT "); add_host(&t, r, TRUE); adds(&t, " HTTP/1.1\r\nHost: "); add_host(&t, r, TRUE); adds(&t, "\r\n");
    if (r->basic[1]) add_basic(&t, "Proxy-Authorization: Basic ", r->user[1], r->pass[1]);
    adds(&t, "\r\n");
    e = t.bad ? ERROR_NOT_ENOUGH_MEMORY : conn_write(c, t.p, (DWORD)t.n);
    if (t.p) { SecureZeroMemory(t.p, t.room); ws_free(t.p); }
    return e ? e : read_head(r, c);
}

static DWORD send_request(req *r)
{
    WCHAR phost[256];
    INTERNET_PORT pport;
    text t = { 0 };
    DWORD e, i, n;
    conn *c;
    BOOL by_proxy = r->proxy && !bypassed(r) && pick_proxy(r, 0, phost, &pport);
    for (i = 0; ; i++) {
        if (!(c = conn_new())) return ERROR_NOT_ENOUGH_MEMORY;
        c->send_ms = r->send_ms;
        c->recv_ms = r->recv_ms;
        AcquireSRWLockExclusive(&r->lock);                  /* (closing the handle stops it from here on) */
        conn_free(r->c);
        r->c = c;
        if (r->closed) conn_stop(c);
        ReleaseSRWLockExclusive(&r->lock);
        e = by_proxy ? conn_open(c, phost, pport, r->connect_ms, tell_text, r) : conn_open(c, r->host, r->port, r->connect_ms, tell_text, r);
        /* a list of proxies: the next one when this one does not answer */
        if (!e || e == ERR_CANCEL || !by_proxy || !pick_proxy(r, i + 1, phost, &pport)) break;
    }
    if (e) return e;
    r->from_proxy = FALSE;
    if (by_proxy) {
        if ((e = tunnel(r, c))) return e;
        if (r->status < 200 || r->status > 299) {           /* the proxy's no is the answer, without its page (as Windows 8.1) */
            r->from_proxy = TRUE;
            return 0;
        }
        ws_free(r->head);
        r->head = NULL;
    }
    if (r->secure && (e = conn_tls(c, r->host, &r->how))) {
        DWORD what = c->secure;
        if (e == ERROR_WINHTTP_SECURE_FAILURE) tell(r, WINHTTP_CALLBACK_STATUS_SECURE_FAILURE, &what, sizeof(what));
        return r->closed ? ERR_CANCEL : e;
    }
    tell(r, WINHTTP_CALLBACK_STATUS_SENDING_REQUEST, NULL, 0);        /* (a program that looks at the certificate does so here) */
    if (r->closed) return ERR_CANCEL;
    adds(&t, r->method); adds(&t, " "); adds(&t, r->path);
    adds(&t, " HTTP/1.1\r\nConnection: Upgrade\r\nUpgrade: websocket\r\n");
    if (r->headers) adds(&t, r->headers);
    if (r->basic[0]) add_basic(&t, "Authorization: Basic ", r->user[0], r->pass[0]);
    adds(&t, "Sec-WebSocket-Key: "); adds(&t, r->key); adds(&t, "\r\nSec-WebSocket-Version: 13\r\nHost: ");
    if (r->hosthdr && !r->moved) adds(&t, r->hosthdr); else add_host(&t, r, FALSE);
    adds(&t, "\r\n\r\n");
    e = t.bad ? ERROR_NOT_ENOUGH_MEMORY : conn_write(c, t.p, (DWORD)t.n);
    n = (DWORD)t.n;
    if (t.p) { SecureZeroMemory(t.p, t.room); ws_free(t.p); }
    if (!e) tell(r, WINHTTP_CALLBACK_STATUS_REQUEST_SENT, &n, sizeof(n));
    return e;
}

/* ---- receiving ----------------------------------------------------------------------- */
/* where a redirect leads, or NULL: it is not followed and the program sees it */
static WCHAR *redirected(req *r)
{
    const char *v;
    DWORD n, i, base;
    text t = { 0 };
    WCHAR *w;
    BOOL full = FALSE;
    if ((r->status < 301 || r->status > 303) && r->status != 307 && r->status != 308) return NULL;
    if ((r->disable & WINHTTP_DISABLE_REDIRECTS) || r->policy == WINHTTP_OPTION_REDIRECT_POLICY_NEVER) return NULL;
    if (!find(r->head, r->head_n, "Location", 0, &v, &n) || !n) return NULL;
    for (i = 0; i + 2 < n && v[i] != '/' && v[i] != '?' && v[i] != '#'; i++) if (v[i] == ':') { full = TRUE; break; }
    if (!full) {
        adds(&t, r->secure ? "https:" : "http:");
        if (n < 2 || v[0] != '/' || v[1] != '/') {
            adds(&t, "//"); add_host(&t, r, FALSE);
            if (v[0] != '/') {                              /* beside the page asked for */
                for (base = 0, i = 0; r->path[i] && r->path[i] != '?'; i++) if (r->path[i] == '/') base = i + 1;
                add(&t, r->path, v[0] == '?' ? i : base);
            }
        }
    }
    add(&t, v, n);
    w = t.bad ? NULL : widen(t.p, t.n);
    ws_free(t.p);
    if (w && r->secure && r->policy != WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS && !vx_wcsnicmp(w, L"http:", 5)) { ws_free(w); return NULL; }
    return w;
}

/* a name and password that were not sent yet, and a server that would take them */
static BOOL sign_in(req *r)
{
    int who = r->status == 407 ? 1 : r->status == 401 ? 0 : -1;
    const char *v;
    DWORD n, i;
    if (who < 0 || r->basic[who] || (r->disable & WINHTTP_DISABLE_AUTHENTICATION) || !r->user[who] || !r->pass[who]) return FALSE;
    for (i = 0; find(r->head, r->head_n, who ? "Proxy-Authenticate" : "WWW-Authenticate", i, &v, &n); i++)
        if (n >= 5 && wsf_same(v, 5, "Basic", 5)) return r->basic[who] = TRUE;
    return FALSE;
}

/* takes the headers of that name out of the lines */
static void without(char *h, const char *name)
{
    const char *p = h, *end = h ? h + vx_strlen(h) : NULL, *s, *v;
    char *to = h;
    DWORD n, vn;
    while (h && next_line(&p, end, &s, &n)) {
        if (is_header(s, n, name, (DWORD)vx_strlen(name), &v, &vn)) continue;
        ws_move(to, s, (SIZE_T)(p - s));
        to += p - s;
    }
    if (h) *to = 0;
}

static DWORD receive(req *r)
{
    DWORD e, hops = 0, n;
    WCHAR *to, *old;
    INTERNET_PORT port;
    for (;;) {
        tell(r, WINHTTP_CALLBACK_STATUS_RECEIVING_RESPONSE, NULL, 0);
        if (!r->from_proxy && (e = read_head(r, r->c))) return e;
        n = r->head_n;
        tell(r, WINHTTP_CALLBACK_STATUS_RESPONSE_RECEIVED, &n, sizeof(n));
        if (r->closed) return ERR_CANCEL;
        if (hops < 10 && (to = redirected(r))) {
            old = ws_dup(r->host);
            port = r->port;
            if (!url_of(r, to)) { ws_free(to); ws_free(old); return ERROR_WINHTTP_REDIRECT_FAILED; }
            /* Learn, WinHttpSetCredentials: they are for the request as it was, not for where it is sent on to */
            r->basic[0] = FALSE;
            if (r->pass[0]) SecureZeroMemory(r->pass[0], vx_wcslen(r->pass[0]) * sizeof(WCHAR));
            ws_free(r->user[0]);
            ws_free(r->pass[0]);
            r->user[0] = r->pass[0] = NULL;
            if (!old || vx_wcsicmp(old, r->host) || port != r->port) {        /* (Windows 8.1 sends these on to any server) */
                without(r->headers, "Authorization");
                without(r->headers, "Cookie");
            }
            ws_free(old);
            tell_text(r, WINHTTP_CALLBACK_STATUS_REDIRECT, to);
            AcquireSRWLockExclusive(&r->lock);
            ws_free(r->url);
            r->url = to;
            r->moved = TRUE;
            ReleaseSRWLockExclusive(&r->lock);
            hops++;
        } else if (!sign_in(r)) break;
        if ((e = send_request(r))) return e;
    }
    body_begin(r);
    return 0;
}

/* ---- the program's calls ---------------------------------------------------------------- */
static DWORD work(req *r, DWORD *got)
{
    DWORD e;
    *got = 0;
    if (r->early) return r->early;
    switch (r->work) {
    case WORK_SEND: e = send_request(r); break;
    case WORK_RECEIVE: e = receive(r); break;
    case WORK_READ: e = body_read(r, r->buf, r->room, got); break;
    default: {                                              /* how much can be read at once: some of it is read and given back */
        BYTE *b = ws_alloc(8192);
        e = b ? body_read(r, b, 8192, got) : ERROR_NOT_ENOUGH_MEMORY;
        if (!e && *got) {
            text all = { 0 };
            add(&all, (char *)b, *got);
            if (r->c->back_n) add(&all, (char *)r->c->back + r->c->back_at, r->c->back_n);
            if (all.bad || !conn_unread(r->c, all.p, (DWORD)all.n)) e = ERROR_NOT_ENOUGH_MEMORY;
            ws_free(all.p);
            if (r->body != B_END) r->left += *got;
        }
        ws_free(b); }
    }
    return r->closed ? ERR_CANCEL : e;
}

static void settle_state(req *r, DWORD e)
{
    AcquireSRWLockExclusive(&r->lock);
    if (r->work == WORK_SEND) r->state = e ? R_NEW : R_SENT;
    if (r->work == WORK_RECEIVE) r->state = e ? R_NEW : R_ANSWER;
    if (e && r->state == R_NEW) { conn_free(r->c); r->c = NULL; }
    r->busy = FALSE;
    ReleaseSRWLockExclusive(&r->lock);
}

static DWORD WINAPI work_proc(LPVOID p)
{
    req *r = p;
    int what = r->work;
    BYTE *buf = r->buf;
    DWORD got, e = work(r, &got);
    settle_state(r, e);
    if (e) {
        WINHTTP_ASYNC_RESULT a;
        a.dwResult = (DWORD_PTR)what;
        a.dwError = e;
        if (r->cb && (r->cbflags & WINHTTP_CALLBACK_FLAG_REQUEST_ERROR)) r->cb(r->h, r->ctx, WINHTTP_CALLBACK_STATUS_REQUEST_ERROR, &a, sizeof(a));      /* (also when it was closed) */
    } else if (what == WORK_SEND) tell(r, WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE, NULL, 0);
    else if (what == WORK_RECEIVE) tell(r, WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE, NULL, 0);
    else if (what == WORK_READ) tell(r, WINHTTP_CALLBACK_STATUS_READ_COMPLETE, buf, got);
    else tell(r, WINHTTP_CALLBACK_STATUS_DATA_AVAILABLE, &got, sizeof(got));
    req_put(r);
    return 0;
}

/* begins a piece of work the state allows; <early>: it has failed already (told the way the program waits for) */
static BOOL begin(req *r, int what, int from, int during, void *buf, DWORD room, DWORD *got, DWORD early)
{
    DWORD e = 0, n = 0;
    AcquireSRWLockExclusive(&r->lock);
    if (r->busy) e = ERR_STATE;
    else if (what != WORK_SEND && r->state != from) e = ERR_STATE;
    if (!e) { r->busy = TRUE; r->work = what; r->buf = buf; r->room = room; r->early = early; if (during) r->state = during; }
    ReleaseSRWLockExclusive(&r->lock);
    if (e) { SetLastError(e); return FALSE; }
    if (r->async) {
        InterlockedIncrement(&r->refs);
        if (QueueUserWorkItem(work_proc, r, WT_EXECUTELONGFUNCTION)) { SetLastError(0); return TRUE; }
        e = GetLastError();
        InterlockedDecrement(&r->refs);
    } else e = work(r, &n);
    settle_state(r, e);
    if (got) *got = n;
    SetLastError(e);
    return !e;
}

typedef struct { DWORD in, out; } rooms;
static void take_rooms(const note *n, void *to) { rooms *x = to; if (!x->in) x->in = n->room_in; if (!x->out) x->out = n->room_out; }

BOOL req_send(HINTERNET h, LPCWSTR headers, DWORD hlen, DWORD total, DWORD_PTR ctx, BOOL *ret)
{
    req *r = req_get(h);
    rooms x = { 0, 0 };
    DWORD e = 0, n;
    if (!r) return FALSE;
    AcquireSRWLockExclusive(&r->lock);
    if (r->busy) e = ERR_STATE;
    else { r->busy = r->mine = TRUE; r->state = R_NEW; }
    ReleaseSRWLockExclusive(&r->lock);
    if (e) goto done;
    note_read(h, take_rooms, &x);
    note_read(ws_parent(ws_parent(h)), take_rooms, &x);
    /* Windows 8.1 takes no smaller ones (the sizes themselves mean nothing here) */
    if ((x.in && x.in < 256) || (x.out && x.out < 16)) e = ERROR_NOT_ENOUGH_MEMORY;
    if (!e && total) e = ERROR_INVALID_PARAMETER;           /* a handshake has no data */
    if (!e) {
        if (ctx) WinHttpSetOption(h, WINHTTP_OPTION_CONTEXT_VALUE, &ctx, sizeof(ctx));
        n = sizeof(r->ctx);
        r->ctx = 0;
        WinHttpQueryOption(h, WINHTTP_OPTION_CONTEXT_VALUE, &r->ctx, &n);
        callback_of(r);
        e = gather(r, headers, hlen);
    }
    AcquireSRWLockExclusive(&r->lock);
    r->busy = FALSE;
    ReleaseSRWLockExclusive(&r->lock);
    *ret = begin(r, WORK_SEND, 0, R_SENDING, NULL, 0, NULL, e);
    req_put(r);
    return TRUE;
done:
    SetLastError(e);
    *ret = FALSE;
    req_put(r);
    return TRUE;
}

BOOL req_receive(HINTERNET h, BOOL *ret)
{
    req *r = req_mine(h);
    if (!r) return FALSE;
    *ret = begin(r, WORK_RECEIVE, R_SENT, R_WAITING, NULL, 0, NULL, 0);
    req_put(r);
    return TRUE;
}

/* the data of an answer; behind 101 there is none */
static BOOL data(HINTERNET h, int what, void *buf, DWORD room, DWORD *got, BOOL *ret)
{
    req *r = req_mine(h);
    if (!r) return FALSE;
    *ret = begin(r, what, R_ANSWER, 0, buf, room, got, 0);
    req_put(r);
    return TRUE;
}
BOOL req_available(HINTERNET h, LPDWORD n, BOOL *ret) { return data(h, WORK_AVAILABLE, NULL, 0, n, ret); }
BOOL req_read(HINTERNET h, LPVOID buf, DWORD n, LPDWORD got, BOOL *ret) { return data(h, WORK_READ, buf, n, got, ret); }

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

BOOL req_query(HINTERNET h, DWORD what, LPCWSTR name, LPVOID buf, LPDWORD len, LPDWORD index, BOOL *ret)
{
    req *r;
    DWORD e = 0, id = what & 0xFFFF, n = 0, i, need;
    const char *v = NULL, *p;
    char *own = NULL;
    WCHAR *w = NULL;
    if (what & WINHTTP_QUERY_FLAG_REQUEST_HEADERS) return FALSE;            /* Windows' handle has them */
    if (!(r = req_mine(h))) return FALSE;
    *ret = FALSE;
    AcquireSRWLockShared(&r->lock);
    if ((r->state != R_ANSWER && r->state != R_TAKEN) || !r->head) { e = ERR_STATE; goto done; }
    if (!len) { e = ERROR_INVALID_PARAMETER; goto done; }
    e = ERROR_WINHTTP_HEADER_NOT_FOUND;
    if (id == WINHTTP_QUERY_RAW_HEADERS_CRLF || id == WINHTTP_QUERY_RAW_HEADERS) { v = r->head; n = r->head_n; e = 0; }
    else if (id == WINHTTP_QUERY_VERSION || id == WINHTTP_QUERY_STATUS_CODE || id == WINHTTP_QUERY_STATUS_TEXT) {
        p = r->head;
        if (next_line(&p, r->head + r->head_n, &v, &n)) {
            for (i = 0; i < n && v[i] != ' '; i++) ;
            if (id == WINHTTP_QUERY_VERSION) n = i;
            else {
                v += i; n -= i;
                while (n && *v == ' ') { v++; n--; }
                for (i = 0; i < n && v[i] >= '0' && v[i] <= '9'; i++) ;
                if (id == WINHTTP_QUERY_STATUS_CODE) n = i;
                else { v += i; n -= i; while (n && *v == ' ') { v++; n--; } }
            }
            e = 0;
        }
    } else {
        const char *look = id < sizeof(names) / sizeof(names[0]) ? names[id] : NULL;
        if (id == WINHTTP_QUERY_CUSTOM && name) look = own = narrow(name, vx_wcslen(name));
        if (look && *look && find(r->head, r->head_n, look, index ? *index : 0, &v, &n)) e = 0;
        ws_free(own);
    }
    if (e) goto done;
    if (!(w = widen(v, n))) { e = ERROR_NOT_ENOUGH_MEMORY; goto done; }
    if (what & WINHTTP_QUERY_FLAG_NUMBER) {
        DWORD num = 0;
        for (i = 0; w[i] >= '0' && w[i] <= '9'; i++) num = num * 10 + w[i] - '0';
        if (!i) e = ERROR_WINHTTP_INVALID_HEADER;
        else if (!buf || *len < sizeof(DWORD)) { *len = sizeof(DWORD); e = ERROR_INSUFFICIENT_BUFFER; }
        else { *(DWORD *)buf = num; *len = sizeof(DWORD); }
    } else if (what & WINHTTP_QUERY_FLAG_SYSTEMTIME) {
        SYSTEMTIME st;
        if (!WinHttpTimeToSystemTime(w, &st)) e = ERROR_WINHTTP_INVALID_HEADER;
        else if (!buf || *len < sizeof(st)) { *len = sizeof(st); e = ERROR_INSUFFICIENT_BUFFER; }
        else { *(SYSTEMTIME *)buf = st; *len = sizeof(st); }
    } else {
        n = (DWORD)vx_wcslen(w);
        if (id == WINHTTP_QUERY_RAW_HEADERS) {              /* each line ends in a 0, the last in two */
            for (i = 0, need = 0; i < n; i++) if (w[i] != '\r') w[need++] = w[i] == '\n' ? 0 : w[i];
            n = need ? need - 1 : 0;
        }
        need = (n + 1) * sizeof(WCHAR);
        if (!buf || *len < need) { *len = need; e = ERROR_INSUFFICIENT_BUFFER; }
        else { vx_memcpy(buf, w, n * sizeof(WCHAR)); ((WCHAR *)buf)[n] = 0; *len = n * sizeof(WCHAR); }
    }
    if (!e && index) ++*index;
done:
    ReleaseSRWLockShared(&r->lock);
    ws_free(w);
    req_put(r);
    if (e) SetLastError(e); else { SetLastError(0); *ret = TRUE; }
    return TRUE;
}

BOOL req_schemes(HINTERNET h, LPDWORD all, LPDWORD first, LPDWORD target, BOOL *ret)
{
    static const struct { const char *name; DWORD len, flag; } known[] = {
        { "Basic", 5, WINHTTP_AUTH_SCHEME_BASIC }, { "NTLM", 4, WINHTTP_AUTH_SCHEME_NTLM }, { "Negotiate", 9, WINHTTP_AUTH_SCHEME_NEGOTIATE },
        { "Digest", 6, WINHTTP_AUTH_SCHEME_DIGEST }, { "Passport", 8, WINHTTP_AUTH_SCHEME_PASSPORT } };
    req *r = req_mine(h);
    const char *v;
    DWORD i, k, n, set = 0, one = 0;
    if (!r) return FALSE;
    *ret = FALSE;
    AcquireSRWLockShared(&r->lock);
    if (all && first && target && r->state == R_ANSWER && r->head && (r->status == 401 || r->status == 407)) {
        for (i = 0; find(r->head, r->head_n, r->status == 407 ? "Proxy-Authenticate" : "WWW-Authenticate", i, &v, &n); i++)
            for (k = 0; k < sizeof(known) / sizeof(known[0]); k++)
                if (n >= known[k].len && wsf_same(v, known[k].len, known[k].name, known[k].len)) { set |= known[k].flag; if (!one) one = known[k].flag; }
        *all = set;
        *first = one;
        *target = r->status == 407 ? WINHTTP_AUTH_TARGET_PROXY : WINHTTP_AUTH_TARGET_SERVER;
        *ret = set != 0;
    }
    ReleaseSRWLockShared(&r->lock);
    req_put(r);
    if (!*ret) SetLastError(all && first && target ? ERROR_INVALID_OPERATION : ERROR_INVALID_PARAMETER);
    return TRUE;
}

/* options whose answer only this connection knows */
BOOL req_option(HINTERNET h, DWORD option, LPVOID buf, LPDWORD len, BOOL *ret)
{
    req *r;
    DWORD need, e = 0;
    BOOL mine = TRUE;
    if (option != WINHTTP_OPTION_SERVER_CERT_CONTEXT && option != WINHTTP_OPTION_URL && option != WINHTTP_OPTION_CONNECTION_INFO) return FALSE;
    if (!len || !(r = req_mine(h))) return FALSE;
    AcquireSRWLockShared(&r->lock);
    if (option == WINHTTP_OPTION_URL) {
        if (!r->url) mine = FALSE;
        else if (need = (DWORD)(vx_wcslen(r->url) + 1) * sizeof(WCHAR), !buf || *len < need) { *len = need; e = ERROR_INSUFFICIENT_BUFFER; }
        else { vx_memcpy(buf, r->url, need); *len = need; }
    } else if (!r->c || r->c->s == INVALID_SOCKET) e = ERR_STATE;
    else if (option == WINHTTP_OPTION_SERVER_CERT_CONTEXT) {
        if (!buf || *len < sizeof(PCCERT_CONTEXT)) { *len = sizeof(PCCERT_CONTEXT); e = ERROR_INSUFFICIENT_BUFFER; }
        else if (!r->c->cert) e = ERR_STATE;
        else { *(PCCERT_CONTEXT *)buf = CertDuplicateCertificateContext(r->c->cert); *len = sizeof(PCCERT_CONTEXT); }
    } else {
        WINHTTP_CONNECTION_INFO *i = buf;
        if (!buf || *len < sizeof(*i)) { *len = sizeof(*i); e = ERROR_INSUFFICIENT_BUFFER; }
        else { i->cbSize = sizeof(*i); i->LocalAddress = r->c->local; i->RemoteAddress = r->c->remote; *len = sizeof(*i); }
    }
    ReleaseSRWLockShared(&r->lock);
    req_put(r);
    if (!mine) return FALSE;
    SetLastError(e);
    *ret = !e;
    return TRUE;
}

BOOL req_close(HINTERNET h, BOOL *ret)
{
    req **pp, *r;
    if (!g_reqs) return FALSE;
    AcquireSRWLockExclusive(&g_lock);
    for (pp = &g_reqs; *pp && (*pp)->h != h; pp = &(*pp)->next) ;
    if ((r = *pp)) *pp = r->next;
    ReleaseSRWLockExclusive(&g_lock);
    if (!r) return FALSE;
    AcquireSRWLockExclusive(&r->lock);
    r->closed = 1;
    if (r->c) conn_stop(r->c);
    ReleaseSRWLockExclusive(&r->lock);
    req_put(r);
    *ret = TRUE;
    return TRUE;
}

/* ---- the upgrade --------------------------------------------------------------------------- */
/* RFC 6455, 4.1: the answer fits the key, and names nothing the program did not ask for */
static BOOL fits(const req *r)
{
    char want[29];
    const char *v, *p, *item;
    DWORD n, k;
    if (!wsf_accept(r->key, 24, want)) return FALSE;
    if (!find(r->head, r->head_n, "Sec-WebSocket-Accept", 0, &v, &n) || n != 28 || ws_cmp(v, want, 28)) return FALSE;
    if (!find(r->head, r->head_n, "Upgrade", 0, &v, &n) || !wsf_has(v, n, "websocket")) return FALSE;
    if (!find(r->head, r->head_n, "Connection", 0, &v, &n) || !wsf_has(v, n, "upgrade")) return FALSE;
    if (find(r->head, r->head_n, "Sec-WebSocket-Protocol", 0, &v, &n) && n) {
        for (p = v, k = 0; k < n; k++) if (v[k] == ',') return FALSE;       /* one only */
        for (p = r->protocols; p && wsf_part(&p, r->protocols + vx_strlen(r->protocols), &item, &k); ) if (k == n && !ws_cmp(item, v, n)) { p = NULL; k = 0; n = 0; break; }
        if (n) return FALSE;
    }
    if (find(r->head, r->head_n, "Sec-WebSocket-Extensions", 0, &v, &n) && n) {
        const char *q = v, *one;
        DWORD m, a, b;
        while (wsf_part(&q, v + n, &one, &m)) {             /* names without what stands behind ';' */
            BOOL asked = FALSE;
            for (a = 0; a < m && one[a] != ';' && one[a] != ' '; a++) ;
            for (p = r->extensions; p && !asked && wsf_part(&p, r->extensions + vx_strlen(r->extensions), &item, &k); ) {
                for (b = 0; b < k && item[b] != ';' && item[b] != ' '; b++) ;
                asked = wsf_same(one, a, item, b);
            }
            if (!asked) return FALSE;
        }
    }
    return TRUE;
}

DWORD req_take(HINTERNET h, taken *t)
{
    req *r = req_get(h);
    DWORD e = 0;
    if (!r) return ERR_STATE;
    AcquireSRWLockExclusive(&r->lock);
    if (r->state == R_TAKEN) e = ERR_STATE;
    else if (r->state != R_ANSWER || r->busy || r->status != 101 || r->from_proxy || !r->c) e = ERROR_INVALID_OPERATION;
    else {
        r->state = R_TAKEN;
        if (!fits(r)) { e = ERR_ANSWER; conn_free(r->c); }
        else { t->c = r->c; t->async = r->async; t->cb = r->cb; t->cbflags = r->cbflags; }
        r->c = NULL;
    }
    ReleaseSRWLockExclusive(&r->lock);
    req_put(r);
    return e;
}
#endif
