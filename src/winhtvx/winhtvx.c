/* winhtvx.dll - winhttp companion for Windows Vista, 7 and 8.
 *
 * TLS 1.2 is on by default, as on newer Windows (7 and 8; on Vista secvx.dll
 * sees to it). Added (Windows 8): the asynchronous proxy resolver -
 * WinHttpCreateProxyResolver, WinHttpGetProxyForUrlEx, WinHttpGetProxyResult,
 * WinHttpFreeProxyResult - and the WebSocket functions.
 *
 * Microsoft Learn (winhttp.h): a resolver is made from a session; the
 * session's status callback (set before) is the resolver's too.
 * WinHttpGetProxyForUrlEx always works asynchronously: ERROR_IO_PENDING, then
 * WINHTTP_CALLBACK_STATUS_GETPROXYFORURL_COMPLETE (the result is fetched with
 * WinHttpGetProxyResult and freed with WinHttpFreeProxyResult) or
 * WINHTTP_CALLBACK_STATUS_REQUEST_ERROR. Here the work is Vista's
 * synchronous WinHttpGetProxyForUrl, on a thread-pool thread, with the same
 * options; its WINHTTP_PROXY_INFO becomes the list of entries.
 *
 * To call the right callback, the program's WinHttpSetStatusCallback calls
 * are recorded (and still go to WinHTTP), and WinHttpCloseHandle knows a
 * resolver from WinHTTP's own handles. A resolver closed while its work runs
 * gets no result any more. Its last callback is HANDLE_CLOSING (if the program
 * asked for it and gave a context, as documented): after that one the program
 * may free its context.
 *
 * WebSockets on Vista and 7: ws_int.h, wsreq.c, wsock.c, wsnet.c. A request the
 * program marks for one is no longer Windows', so the functions for requests
 * look first whose it is. */
#include "ws_int.h"

#define WH L"winhttp.dll"

/* ---- TLS 1.2 by default (Windows 7 and 8) -------------------------------------
 * Microsoft Learn, WinHTTP option flags, WINHTTP_OPTION_SECURE_PROTOCOLS:
 * Windows 8.1 and 10 use SSL 3.0 to TLS 1.2 by default, "Windows 8 and Windows
 * 7 ... only SSL3 and TLS1", although both have TLS 1.1 and 1.2. Most servers
 * accept nothing older than 1.2. So a session opened by a program VistaExt
 * runs starts with TLS 1.0 to 1.2 (the values of Microsoft's KB3140245),
 * unless the PC has its own default for it (DefaultSecureProtocols, which that
 * update brought). What the program sets itself afterwards counts, as ever. */
#if VX_OS >= 601
static BOOL pc_has_default(void)
{
    HKEY k;
    DWORD val = 0, sz = sizeof(val);
    LONG r;
    /* Query native process registry view (32-bit WOW64 WinHTTP reads Wow6432Node). */
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Internet Settings\\WinHttp", 0,
                      KEY_QUERY_VALUE, &k) != ERROR_SUCCESS)
        return FALSE;
    r = RegQueryValueExW(k, L"DefaultSecureProtocols", NULL, NULL, (BYTE *)&val, &sz);
    RegCloseKey(k);
    return r == ERROR_SUCCESS && (val & 0x800u) != 0;
}

#endif

#if VX_OS < 602
/* ---- what the program set, per handle ----------------------------------------- */
static note *g_notes;
static SRWLOCK g_nlock = SRWLOCK_INIT;

/* the handle's note, made when it has none: the lock is held after it */
static note *note_open(HINTERNET h)
{
    note *n;
    AcquireSRWLockExclusive(&g_nlock);
    for (n = g_notes; n && n->h != h; n = n->next) ;
    if (!n && h && (n = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*n)))) { n->h = h; n->next = g_notes; g_notes = n; }
    if (!n) ReleaseSRWLockExclusive(&g_nlock);
    return n;
}
static void note_done(void) { ReleaseSRWLockExclusive(&g_nlock); }

BOOL note_read(HINTERNET h, void (*take)(const note *n, void *to), void *to)
{
    note *n;
    AcquireSRWLockShared(&g_nlock);
    for (n = g_notes; n && n->h != h; n = n->next) ;
    if (n) take(n, to);
    ReleaseSRWLockShared(&g_nlock);
    return n != NULL;
}

static void cb_set(HINTERNET h, WINHTTP_STATUS_CALLBACK cb, DWORD flags)
{
    note *n = note_open(h);
    if (n) { n->has_cb = cb != NULL; n->cb = cb; n->cbflags = flags; note_done(); }
}

typedef struct { WINHTTP_STATUS_CALLBACK cb; DWORD flags; } cbof;
static void take_callback(const note *n, void *to) { ((cbof *)to)->cb = n->cb; ((cbof *)to)->flags = n->cbflags; }
static BOOL cb_get(HINTERNET h, WINHTTP_STATUS_CALLBACK *cb, DWORD *flags)
{
    cbof c = { NULL, 0 };
    if (!note_read(h, take_callback, &c) || !c.cb) return FALSE;
    *cb = c.cb;
    *flags = c.flags;
    return TRUE;
}

static void secret_free(note *n, int i)
{
    if (n->pass[i]) SecureZeroMemory(n->pass[i], vx_wcslen(n->pass[i]) * sizeof(WCHAR));
    ws_free(n->user[i]);
    ws_free(n->pass[i]);
    n->user[i] = n->pass[i] = NULL;
}

static void note_forget(HINTERNET h)
{
    note **pp, *n;
    AcquireSRWLockExclusive(&g_nlock);
    for (pp = &g_notes; *pp && (*pp)->h != h; pp = &(*pp)->next) ;
    if ((n = *pp)) *pp = n->next;
    ReleaseSRWLockExclusive(&g_nlock);
    if (!n) return;
    secret_free(n, 0);
    secret_free(n, 1);
    if (n->cert) CertFreeCertificateContext(n->cert);
    ws_free(n->proxy.lpszProxy);
    ws_free(n->proxy.lpszProxyBypass);
    HeapFree(GetProcessHeap(), 0, n);
}

/* an option that Windows took and does not give back (Learn: "set only") */
static void note_option(HINTERNET h, DWORD option, const void *data, DWORD len)
{
    DWORD v = data && len == sizeof(DWORD) ? *(const DWORD *)data : 0;
    note *n;
    switch (option) {
    case WINHTTP_OPTION_DISABLE_FEATURE: case WINHTTP_OPTION_ENABLE_FEATURE: case WINHTTP_OPTION_REDIRECT_POLICY: case WINHTTP_OPTION_SECURE_PROTOCOLS:
    case WINHTTP_OPTION_CLIENT_CERT_CONTEXT: case WINHTTP_OPTION_PROXY:
        break;
    default:
        return;
    }
    if (!(n = note_open(h))) return;
    if (option == WINHTTP_OPTION_DISABLE_FEATURE) n->disable |= v;
    else if (option == WINHTTP_OPTION_ENABLE_FEATURE) n->enable |= v;
    else if (option == WINHTTP_OPTION_REDIRECT_POLICY) { n->policy = v; n->has_policy = TRUE; }
    else if (option == WINHTTP_OPTION_SECURE_PROTOCOLS) { n->proto = v; n->has_proto = TRUE; }
    else if (option == WINHTTP_OPTION_CLIENT_CERT_CONTEXT) {
        if (n->cert) CertFreeCertificateContext(n->cert);
        n->cert = data && len >= sizeof(CERT_CONTEXT) ? CertDuplicateCertificateContext(data) : NULL;
        n->has_cert = TRUE;
    } else if (data && len >= sizeof(WINHTTP_PROXY_INFO)) {
        const WINHTTP_PROXY_INFO *i = data;
        ws_free(n->proxy.lpszProxy);
        ws_free(n->proxy.lpszProxyBypass);
        n->proxy.dwAccessType = i->dwAccessType;
        n->proxy.lpszProxy = i->dwAccessType == WINHTTP_ACCESS_TYPE_NAMED_PROXY ? ws_dup(i->lpszProxy) : NULL;
        n->proxy.lpszProxyBypass = i->dwAccessType == WINHTTP_ACCESS_TYPE_NAMED_PROXY ? ws_dup(i->lpszProxyBypass) : NULL;
        n->has_proxy = TRUE;
    }
    note_done();
}

/* Windows 8's options for WebSockets, and any option of a WebSocket: TRUE when answered here */
static DWORD handle_type(HINTERNET h)
{
    DWORD t = 0, n = sizeof(t);
    return WinHttpQueryOption(h, WINHTTP_OPTION_HANDLE_TYPE, &t, &n) ? t : 0;
}
static BOOL ws_set(HINTERNET h, DWORD option, void *data, DWORD len, BOOL *ret)
{
    DWORD t, e = 0;
    note *n;
    if (sock_set(h, option, data, len, ret)) return TRUE;
    if (option < WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET || option > WINHTTP_OPTION_WEB_SOCKET_SEND_BUFFER_SIZE) return FALSE;
    if (option > WINHTTP_OPTION_WEB_SOCKET_KEEPALIVE_INTERVAL && option < WINHTTP_OPTION_WEB_SOCKET_RECEIVE_BUFFER_SIZE) return FALSE;
    t = handle_type(h);
    if (!t) e = ERROR_INVALID_HANDLE;
    else if (option == WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET) {
        if (t != WINHTTP_HANDLE_TYPE_REQUEST) e = ERR_TYPE;
        else if (data || len) e = ERROR_INVALID_PARAMETER;
        else if (!req_mark(h)) e = GetLastError();
    } else if (option < WINHTTP_OPTION_WEB_SOCKET_RECEIVE_BUFFER_SIZE || t == WINHTTP_HANDLE_TYPE_CONNECT) e = ERR_TYPE;
    else if (!data || len != sizeof(DWORD)) e = ERROR_INVALID_PARAMETER;
    else if (!(n = note_open(h))) e = ERROR_NOT_ENOUGH_MEMORY;
    else {
        *(option == WINHTTP_OPTION_WEB_SOCKET_RECEIVE_BUFFER_SIZE ? &n->room_in : &n->room_out) = *(DWORD *)data ? *(DWORD *)data : 1;
        note_done();
    }
    SetLastError(e);
    *ret = !e;
    return TRUE;
}

static void take_in(const note *n, void *to) { if (!*(DWORD *)to) *(DWORD *)to = n->room_in; }
static void take_out(const note *n, void *to) { if (!*(DWORD *)to) *(DWORD *)to = n->room_out; }
static BOOL ws_get(HINTERNET h, DWORD option, void *data, DWORD *len, BOOL *ret)
{
    DWORD t, e = 0, v = 0;
    if (sock_get(h, option, data, len, ret) || req_option(h, option, data, len, ret)) return TRUE;
    if (option != WINHTTP_OPTION_WEB_SOCKET_CLOSE_TIMEOUT && option != WINHTTP_OPTION_WEB_SOCKET_KEEPALIVE_INTERVAL &&
        option != WINHTTP_OPTION_WEB_SOCKET_RECEIVE_BUFFER_SIZE && option != WINHTTP_OPTION_WEB_SOCKET_SEND_BUFFER_SIZE) return FALSE;
    t = handle_type(h);
    if (!t) e = ERROR_INVALID_HANDLE;
    else if (option < WINHTTP_OPTION_WEB_SOCKET_RECEIVE_BUFFER_SIZE || !len) e = ERROR_INVALID_PARAMETER;
    else if (t == WINHTTP_HANDLE_TYPE_CONNECT) e = ERR_TYPE;
    else {
        void (*take)(const note *, void *) = option == WINHTTP_OPTION_WEB_SOCKET_RECEIVE_BUFFER_SIZE ? take_in : take_out;
        note_read(h, take, &v);
        if (!v && t == WINHTTP_HANDLE_TYPE_REQUEST) note_read(ws_parent(ws_parent(h)), take, &v);
        if (!data || *len < sizeof(DWORD)) e = ERROR_INSUFFICIENT_BUFFER; else *(DWORD *)data = v ? v : 32768;
        *len = sizeof(DWORD);
    }
    SetLastError(e);
    *ret = !e;
    return TRUE;
}

#endif

/* ---- the automatic proxy (before Windows 8.1) ----------------------------------
 * Microsoft Learn, WinHttpOpen: WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY "uses
 * system and per-user proxy settings (including the Internet Explorer proxy
 * configuration)", "supported in Windows 8.1 and newer". Older ones refuse it
 * (ERROR_INVALID_PARAMETER), and Google's updater goes on without a session and
 * crashes in WinHttpConnect. So such a session gets the proxy server set in the
 * user's Internet Options, and without one the PC's own WinHTTP setting (netsh,
 * or a direct connection).
 * Not done: proxy scripts and automatic detection; those PCs connect directly. */
#define AUTOMATIC_PROXY 4

static HINTERNET open_automatic(LPCWSTR agent, DWORD flags)
{
    WINHTTP_CURRENT_USER_IE_PROXY_CONFIG ie;
    HINTERNET h = NULL;
    DWORD err;
    ZeroMemory(&ie, sizeof(ie));
    if (WinHttpGetIEProxyConfigForCurrentUser(&ie) && ie.lpszProxy && ie.lpszProxy[0])
        h = WinHttpOpen(agent, WINHTTP_ACCESS_TYPE_NAMED_PROXY, ie.lpszProxy,
                        ie.lpszProxyBypass && ie.lpszProxyBypass[0] ? ie.lpszProxyBypass : NULL, flags);
    if (!h) h = WinHttpOpen(agent, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, NULL, NULL, flags);
    err = GetLastError();
    if (ie.lpszProxy) GlobalFree(ie.lpszProxy);
    if (ie.lpszProxyBypass) GlobalFree(ie.lpszProxyBypass);
    if (ie.lpszAutoConfigUrl) GlobalFree(ie.lpszAutoConfigUrl);
    SetLastError(err);
    return h;
}

VX_EXPORT HINTERNET WINAPI vx_WinHttpOpen(LPCWSTR agent, DWORD access, LPCWSTR proxy, LPCWSTR bypass, DWORD flags)
{
    HINTERNET h;
    VX_TRACE("WinHttpOpen");                              /* (first: it changes the last error) */
    h = WinHttpOpen(agent, access, proxy, bypass, flags);
    /* WINHTTP_FLAG_SECURE_DEFAULTS (Windows 10 2004) is 0x30000000: its own bit and
     * WINHTTP_FLAG_ASYNC. Only its own bit goes: a session made without ASYNC never
     * calls back, and a program that asked for it (Google's updater) waits for ever. */
    if (!h && (flags & 0x20000000u) && GetLastError() == ERROR_INVALID_PARAMETER) {
        flags &= ~0x20000000u;
        h = WinHttpOpen(agent, access, proxy, bypass, flags);
    }
    if (!h && access == AUTOMATIC_PROXY && GetLastError() == ERROR_INVALID_PARAMETER) h = open_automatic(agent, flags);
#if VX_OS >= 601
    if (h && VX_KUSER_NT_MAJOR == 6 && VX_KUSER_NT_MINOR < 3) {
        static volatile LONG own;           /* 1: the PC has a default, 2: it has none */
        DWORD err = GetLastError(), on = 0x80 | 0x200 | 0x800;
        if (!own) own = pc_has_default() ? 1 : 2;
        if (own == 2) WinHttpSetOption(h, WINHTTP_OPTION_SECURE_PROTOCOLS, &on, sizeof(on));
        SetLastError(err);
    }
#endif
#if VX_OS < 602
    if (h && (flags & WINHTTP_FLAG_ASYNC)) {                /* (Windows does not tell later) */
        note *n = note_open(h);
        if (n) { n->async = TRUE; note_done(); }
    }
#endif
    return h;
}

/* A program that asks for protocols this Windows' WinHTTP has no name for -
 * TLS 1.3 everywhere here, 1.1 and 1.2 on Vista - gets an error, and some give
 * up then. So those bits become the newest one there is: TLS 1.2; on Vista
 * "TLS 1.0", because there secvx.dll makes the connection, and that always
 * offers up to 1.2, whatever WinHTTP calls it. */
VX_EXPORT BOOL WINAPI vx_WinHttpSetOption(HINTERNET h, DWORD option, LPVOID data, DWORD len)
{
    DWORD want, known = (VX_KUSER_NT_MAJOR == 6 && VX_KUSER_NT_MINOR < 1) ? 0x08 | 0x20 | 0x80 : 0x08 | 0x20 | 0x80 | 0x200 | 0x800;
    BOOL ok;
    DWORD err;
    VX_TRACE("WinHttpSetOption");                         /* (first: it changes the last error) */
#if VX_OS < 602
    if (ws_set(h, option, data, len, &ok)) return ok;
#endif
    ok = WinHttpSetOption(h, option, data, len);
#if VX_OS < 602
    if (ok || option == WINHTTP_OPTION_SECURE_PROTOCOLS) { err = GetLastError(); note_option(h, option, data, len); SetLastError(err); }
#endif
    if (ok) return TRUE;
    err = GetLastError();
    if (option == WINHTTP_OPTION_SECURE_PROTOCOLS && len == sizeof(DWORD) && data && err == ERROR_INVALID_PARAMETER) {
        want = *(const DWORD *)data;
        if (!(want & ~known & (0x200 | 0x800 | 0x2000))) return FALSE;
        want = (want & known) | ((VX_KUSER_NT_MAJOR == 6 && VX_KUSER_NT_MINOR < 1) ? 0x80 : 0x800);
        return WinHttpSetOption(h, option, &want, sizeof(want));
    }
    /* Absorb Win10-only HTTP/2 / TLS False Start hint options (133 = ENABLE_HTTP_PROTOCOL,
     * 135 = TLS_FALSE_START), but NEVER fake WINHTTP_OPTION_DECOMPRESSION (118) or callers
     * will receive raw gzip bytes thinking WinHTTP decompressed them! */
    if ((err == ERROR_INVALID_PARAMETER || err == ERROR_WINHTTP_INVALID_OPTION) &&
        (option == 133 || option == 135)) {
        SetLastError(ERROR_SUCCESS);
        return TRUE;
    }
    SetLastError(err);
    return FALSE;
}

VX_EXPORT BOOL WINAPI vx_WinHttpQueryOption(HINTERNET h, DWORD option, LPVOID data, LPDWORD len)
{
    BOOL ok;
#if VX_OS < 602
    if (ws_get(h, option, data, len, &ok)) return ok;
#endif
    ok = WinHttpQueryOption(h, option, data, len);
    if (!ok && option == 134 /* WINHTTP_OPTION_HTTP_PROTOCOL_USED */) {
        DWORD err = GetLastError();
        if ((err == ERROR_INVALID_PARAMETER || err == ERROR_WINHTTP_INVALID_OPTION) && len) {
            if (!data || *len < sizeof(DWORD)) {
                *len = sizeof(DWORD);
                SetLastError(ERROR_INSUFFICIENT_BUFFER);
                return FALSE;
            }
            *(DWORD *)data = 0;                 /* HTTP/1.1 */
            *len = sizeof(DWORD);
            SetLastError(ERROR_SUCCESS);
            return TRUE;
        }
    }
    return ok;
}

#if VX_OS < 602   /* Windows 8 and later have it all: their .def forwards there */

#define VX_STATUS_GETPROXYFORURL_COMPLETE 0x01000000
#define VX_FLAG_GETPROXYFORURL_COMPLETE   0x01000000
#define VX_API_GET_PROXY_FOR_URL 6

typedef struct { BOOL fProxy, fBypass; INTERNET_SCHEME ProxyScheme; PWSTR pwszProxy; INTERNET_PORT ProxyPort; } VX_PROXY_ENTRY;
typedef struct { DWORD cEntries; VX_PROXY_ENTRY *pEntries; } VX_PROXY_RESULT;

/* ---- resolvers ------------------------------------------------------------------ */
typedef struct resolver {
    struct resolver *next;
    DWORD magic;
    HINTERNET session;
    WINHTTP_STATUS_CALLBACK cb;
    DWORD flags;
    volatile LONG busy, closed;
    volatile LONG refs;                 /* 1 for the handle, 1 while work runs: the last one frees */
    BOOL done;                          /* a result is there */
    WINHTTP_PROXY_INFO info;            /* WinHttpGetProxyForUrl's answer (strings GlobalAlloc'd by WinHTTP) */
    /* the request being worked on */
    WCHAR *url;
    WINHTTP_AUTOPROXY_OPTIONS opts;
    WCHAR *pac;
    DWORD_PTR ctx;
} resolver;
#define RES_MAGIC 0x52485856u           /* "VXHR" */
static resolver *g_res;
static SRWLOCK g_rlock = SRWLOCK_INIT;

/* is h a live resolver of ours? (the lock is held on success, shared) */
static resolver *res_find(HINTERNET h)
{
    resolver *r;
    AcquireSRWLockShared(&g_rlock);
    for (r = g_res; r && (HINTERNET)r != h; r = r->next) ;
    if (r && r->magic == RES_MAGIC && !r->closed) return r;
    ReleaseSRWLockShared(&g_rlock);
    return NULL;
}

static resolver *res_find_excl(HINTERNET h)
{
    resolver *r;
    AcquireSRWLockExclusive(&g_rlock);
    for (r = g_res; r && (HINTERNET)r != h; r = r->next) ;
    if (r && r->magic == RES_MAGIC && !r->closed) return r;
    ReleaseSRWLockExclusive(&g_rlock);
    return NULL;
}

static void info_free(WINHTTP_PROXY_INFO *i)
{
    if (i->lpszProxy) GlobalFree(i->lpszProxy);
    if (i->lpszProxyBypass) GlobalFree(i->lpszProxyBypass);
    vx_memset(i, 0, sizeof(*i));
}

static void res_free(resolver *r)
{
    resolver **pp;
    AcquireSRWLockExclusive(&g_rlock);
    for (pp = &g_res; *pp; pp = &(*pp)->next) if (*pp == r) { *pp = r->next; break; }
    ReleaseSRWLockExclusive(&g_rlock);
    r->magic = 0;
    info_free(&r->info);
    if (r->url) HeapFree(GetProcessHeap(), 0, r->url);
    if (r->pac) HeapFree(GetProcessHeap(), 0, r->pac);
    HeapFree(GetProcessHeap(), 0, r);
}

static void res_release(resolver *r)
{
    if (InterlockedDecrement(&r->refs)) return;
    if (r->cb && r->ctx && (r->flags & WINHTTP_CALLBACK_FLAG_HANDLES)) {
        HINTERNET h = (HINTERNET)r;
        r->cb(h, r->ctx, WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING, &h, sizeof(h));
    }
    res_free(r);
}

static WCHAR *dup(const WCHAR *s)
{
    SIZE_T n;
    WCHAR *d;
    if (!s) return NULL;
    n = vx_wcslen(s) + 1;
    if ((d = HeapAlloc(GetProcessHeap(), 0, n * sizeof(WCHAR)))) vx_memcpy(d, s, n * sizeof(WCHAR));
    return d;
}

static DWORD WINAPI resolve_proc(LPVOID p)
{
    resolver *r = p;
    WINHTTP_PROXY_INFO info;
    DWORD err = 0, cb_flags = 0;
    WINHTTP_STATUS_CALLBACK cb = NULL;
    DWORD_PTR cb_ctx = 0;
    BOOL closed = FALSE;
    WINHTTP_ASYNC_RESULT ar;
    vx_memset(&info, 0, sizeof(info));
    if (!WinHttpGetProxyForUrl(r->session, r->url, &r->opts, &info)) err = GetLastError();
    /* Acquire g_rlock exclusive around r->info replacement and callback snapshot
     * to prevent UAF with concurrent WinHttpGetProxyResult / SetStatusCallback. */
    AcquireSRWLockExclusive(&g_rlock);
    info_free(&r->info);
    if (!err) { r->info = info; r->done = TRUE; }
    cb = r->cb;
    cb_flags = r->flags;
    cb_ctx = r->ctx;
    closed = r->closed;
    InterlockedExchange(&r->busy, 0);               /* (WinHttpGetProxyResult works from here on) */
    ReleaseSRWLockExclusive(&g_rlock);
    if (closed || !cb) { res_release(r); return 0; }
    if (!err) {
        if (cb_flags & VX_FLAG_GETPROXYFORURL_COMPLETE)
            cb((HINTERNET)r, cb_ctx, VX_STATUS_GETPROXYFORURL_COMPLETE, NULL, 0);
    } else if (cb_flags & WINHTTP_CALLBACK_FLAG_REQUEST_ERROR) {
        ar.dwResult = VX_API_GET_PROXY_FOR_URL;
        ar.dwError = err;
        cb((HINTERNET)r, cb_ctx, WINHTTP_CALLBACK_STATUS_REQUEST_ERROR, &ar, sizeof(ar));
    }
    res_release(r);                                  /* the callback may have closed it */
    return 0;
}

VX_EXPORT DWORD WINAPI vx_WinHttpResetAutoProxy(HINTERNET session, DWORD flags)
{
    VX_TRACE("WinHttpResetAutoProxy");
    (void)flags;
    return session ? ERROR_SUCCESS : ERROR_INVALID_HANDLE;
}

VX_EXPORT DWORD WINAPI vx_WinHttpCreateProxyResolver(HINTERNET session, HINTERNET *out)
{
    VX_TRACE("WinHttpCreateProxyResolver");
    resolver *r;
    if (!out) return ERROR_INVALID_PARAMETER;
    *out = NULL;
    if (!session) return ERROR_INVALID_HANDLE;
    if (!(r = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*r)))) return ERROR_NOT_ENOUGH_MEMORY;
    r->magic = RES_MAGIC;
    r->refs = 1;
    r->session = session;
    cb_get(session, &r->cb, &r->flags);                /* the session's callback is the resolver's */
    AcquireSRWLockExclusive(&g_rlock);
    r->next = g_res;
    g_res = r;
    ReleaseSRWLockExclusive(&g_rlock);
    *out = (HINTERNET)r;
    return ERROR_SUCCESS;
}

VX_EXPORT DWORD WINAPI vx_WinHttpGetProxyForUrlEx(HINTERNET h, PCWSTR url, WINHTTP_AUTOPROXY_OPTIONS *opts, DWORD_PTR ctx)
{
    VX_TRACE("WinHttpGetProxyForUrlEx");
    resolver *r = res_find(h);
    DWORD e = ERROR_IO_PENDING;
    if (!r) return ERROR_WINHTTP_INCORRECT_HANDLE_TYPE;
    if (!url || !opts) e = ERROR_INVALID_PARAMETER;
    else if (InterlockedCompareExchange(&r->busy, 1, 0)) e = ERROR_WINHTTP_INCORRECT_HANDLE_STATE;   /* one at a time */
    /* the work's reference, taken while the list is held: a close on another
     * thread can no longer free r before the work is queued */
    if (e == ERROR_IO_PENDING) InterlockedIncrement(&r->refs);
    ReleaseSRWLockShared(&g_rlock);
    if (e != ERROR_IO_PENDING) return e;
    if (r->url) HeapFree(GetProcessHeap(), 0, r->url);
    if (r->pac) HeapFree(GetProcessHeap(), 0, r->pac);
    r->url = dup(url);
    r->opts = *opts;
    r->opts.dwFlags &= ~0x005C0000u;                   /* NO_DIRECTACCESS, NO_CACHE_CLIENT, NO_CACHE_SVC, SORT_RESULTS: Windows 8's; WinHttpGetProxyForUrl refuses them here */
    r->pac = dup(opts->lpszAutoConfigUrl);
    r->opts.lpszAutoConfigUrl = r->pac;
    r->ctx = ctx;
    r->done = FALSE;
    if (!r->url || (opts->lpszAutoConfigUrl && !r->pac)) {
        InterlockedExchange(&r->busy, 0);
        res_release(r);
        return ERROR_NOT_ENOUGH_MEMORY;
    }
    if (!QueueUserWorkItem(resolve_proc, r, WT_EXECUTELONGFUNCTION)) {
        e = GetLastError();
        InterlockedExchange(&r->busy, 0);
        res_release(r);
        return e;
    }
    return ERROR_IO_PENDING;
}

/* "host:port" (with an optional "scheme=" in front) -> one entry */
static BOOL entry_of(const WCHAR *s, SIZE_T n, VX_PROXY_ENTRY *e)
{
    SIZE_T i, c, h0 = 0, h1;
    DWORD port = 0;
    e->fProxy = TRUE;
    e->fBypass = FALSE;
    e->ProxyScheme = INTERNET_SCHEME_HTTP;
    for (i = 0; i < n; i++) if (s[i] == '=') {
        if (i == 5 && !vx_wcsnicmp(s, L"https", 5)) e->ProxyScheme = INTERNET_SCHEME_HTTPS;
        else if (i == 5 && !vx_wcsnicmp(s, L"socks", 5)) e->ProxyScheme = INTERNET_SCHEME_SOCKS;
        h0 = i + 1;
        break;
    }
    c = n;
    if (h0 < n && s[h0] == L'[') {
        SIZE_T close = 0;
        for (i = h0 + 1; i < n; i++) if (s[i] == L']') { close = i; break; }
        if (close) {
            h0++;
            h1 = close;
            if (close + 1 < n && s[close + 1] == L':') {
                for (i = close + 2; i < n && s[i] >= L'0' && s[i] <= L'9'; i++) port = port * 10 + (s[i] - L'0');
            }
        } else {
            h1 = n;
        }
    } else {
        for (i = n; i > h0; i--) if (s[i - 1] == L':') { c = i - 1; break; }
        h1 = c;
        if (c < n) for (i = c + 1; i < n && s[i] >= L'0' && s[i] <= L'9'; i++) port = port * 10 + (s[i] - L'0');
    }
    e->ProxyPort = (INTERNET_PORT)(port ? port : (e->ProxyScheme == INTERNET_SCHEME_HTTPS ? INTERNET_DEFAULT_HTTPS_PORT : INTERNET_DEFAULT_HTTP_PORT));
    if (h1 <= h0 || !(e->pwszProxy = GlobalAlloc(GPTR, (h1 - h0 + 1) * sizeof(WCHAR)))) return FALSE;
    vx_memcpy(e->pwszProxy, s + h0, (h1 - h0) * sizeof(WCHAR));
    return TRUE;
}

VX_EXPORT DWORD WINAPI vx_WinHttpGetProxyResult(HINTERNET h, VX_PROXY_RESULT *out)
{
    VX_TRACE("WinHttpGetProxyResult");
    resolver *r = res_find(h);
    DWORD e = ERROR_SUCCESS, n = 0, k = 0;
    const WCHAR *p;
    if (!r) return ERROR_WINHTTP_INCORRECT_HANDLE_TYPE;
    if (!out) e = ERROR_INVALID_PARAMETER;
    else if (r->busy || !r->done) e = ERROR_WINHTTP_INCORRECT_HANDLE_STATE;
    if (e) { ReleaseSRWLockShared(&g_rlock); return e; }
    out->cEntries = 0;
    out->pEntries = NULL;
    if (r->info.dwAccessType == WINHTTP_ACCESS_TYPE_NAMED_PROXY && r->info.lpszProxy) {
        for (p = r->info.lpszProxy; *p; p++) if ((p == r->info.lpszProxy || p[-1] == ';' || p[-1] == ' ') && *p != ';' && *p != ' ') n++;
    }
    if (!n) n = 1;                                       /* no proxy: one direct entry */
    if (!(out->pEntries = GlobalAlloc(GPTR, n * sizeof(VX_PROXY_ENTRY)))) { ReleaseSRWLockShared(&g_rlock); return ERROR_NOT_ENOUGH_MEMORY; }
    if (r->info.dwAccessType == WINHTTP_ACCESS_TYPE_NAMED_PROXY && r->info.lpszProxy) {
        p = r->info.lpszProxy;
        while (*p && k < n) {
            const WCHAR *s;
            while (*p == ';' || *p == ' ') p++;
            s = p;
            while (*p && *p != ';' && *p != ' ') p++;
            if (p > s && entry_of(s, (SIZE_T)(p - s), &out->pEntries[k])) k++;
        }
    }
    if (!k) out->pEntries[k++].fProxy = FALSE;           /* DIRECT */
    out->cEntries = k;
    ReleaseSRWLockShared(&g_rlock);
    return ERROR_SUCCESS;
}

VX_EXPORT VOID WINAPI vx_WinHttpFreeProxyResult(VX_PROXY_RESULT *res)
{
    VX_TRACE("WinHttpFreeProxyResult");
    DWORD i;
    if (!res) return;
    for (i = 0; res->pEntries && i < res->cEntries; i++) if (res->pEntries[i].pwszProxy) GlobalFree(res->pEntries[i].pwszProxy);
    if (res->pEntries) GlobalFree(res->pEntries);
    res->cEntries = 0;
    res->pEntries = NULL;
}

/* ---- the program's calls on WinHTTP handles -------------------------------------- */
VX_EXPORT WINHTTP_STATUS_CALLBACK WINAPI vx_WinHttpSetStatusCallback(HINTERNET h, WINHTTP_STATUS_CALLBACK cb, DWORD flags, DWORD_PTR reserved)
{
    resolver *r = res_find_excl(h);
    WINHTTP_STATUS_CALLBACK old;
    if (r) {                                             /* on a resolver: exclusive lock held */
        old = r->cb;
        r->cb = cb;
        r->flags = flags;
        ReleaseSRWLockExclusive(&g_rlock);
        return old;
    }
    if (sock_callback(h, cb, flags, &old)) return old;
    old = WinHttpSetStatusCallback(h, cb, flags, reserved);
    if (old != WINHTTP_INVALID_STATUS_CALLBACK) cb_set(h, cb, flags);
    return old;
}

VX_EXPORT BOOL WINAPI vx_WinHttpCloseHandle(HINTERNET h)
{
    resolver *r = res_find(h);
    BOOL ok;
    if (r) {
        LONG was = InterlockedExchange(&r->closed, 1);
        ReleaseSRWLockShared(&g_rlock);
        if (!was) res_release(r);                        /* the handle's reference (the work keeps its own) */
        return TRUE;
    }
    if (sock_close(h)) { SetLastError(0); return TRUE; }
    note_forget(h);
    if (req_close(h, &ok)) { SetLastError(0); return ok; }
    return WinHttpCloseHandle(h);
}

/* requests: a marked one is made here (wsreq.c), all others go to Windows */
VX_EXPORT BOOL WINAPI vx_WinHttpSendRequest(HINTERNET h, LPCWSTR headers, DWORD hlen, LPVOID data, DWORD len, DWORD total, DWORD_PTR ctx)
{
    BOOL ok;
    note *n;
    if (req_send(h, headers, hlen, total | len, ctx, &ok)) return ok;
    if (handle_type(h) == WINHTTP_HANDLE_TYPE_REQUEST && (n = note_open(h))) { n->sent = TRUE; note_done(); }
    return WinHttpSendRequest(h, headers, hlen, data, len, total, ctx);
}
VX_EXPORT BOOL WINAPI vx_WinHttpReceiveResponse(HINTERNET h, LPVOID reserved)
{
    BOOL ok;
    return req_receive(h, &ok) ? ok : WinHttpReceiveResponse(h, reserved);
}
VX_EXPORT BOOL WINAPI vx_WinHttpQueryHeaders(HINTERNET h, DWORD what, LPCWSTR name, LPVOID buf, LPDWORD len, LPDWORD index)
{
    BOOL ok;
    if (sock_is(h)) { SetLastError(ERR_TYPE); return FALSE; }
    return req_query(h, what, name, buf, len, index, &ok) ? ok : WinHttpQueryHeaders(h, what, name, buf, len, index);
}
VX_EXPORT BOOL WINAPI vx_WinHttpQueryDataAvailable(HINTERNET h, LPDWORD n)
{
    BOOL ok;
    return req_available(h, n, &ok) ? ok : WinHttpQueryDataAvailable(h, n);
}
VX_EXPORT BOOL WINAPI vx_WinHttpReadData(HINTERNET h, LPVOID buf, DWORD n, LPDWORD got)
{
    BOOL ok;
    return req_read(h, buf, n, got, &ok) ? ok : WinHttpReadData(h, buf, n, got);
}
VX_EXPORT BOOL WINAPI vx_WinHttpWriteData(HINTERNET h, LPCVOID buf, DWORD n, LPDWORD put)
{
    if (req_is(h)) { SetLastError(ERR_STATE); return FALSE; }              /* a handshake has no data */
    return WinHttpWriteData(h, buf, n, put);
}
VX_EXPORT BOOL WINAPI vx_WinHttpQueryAuthSchemes(HINTERNET h, LPDWORD all, LPDWORD first, LPDWORD target)
{
    BOOL ok;
    return req_schemes(h, all, first, target, &ok) ? ok : WinHttpQueryAuthSchemes(h, all, first, target);
}
VX_EXPORT BOOL WINAPI vx_WinHttpSetCredentials(HINTERNET h, DWORD target, DWORD scheme, LPCWSTR user, LPCWSTR pass, LPVOID params)
{
    BOOL ok = WinHttpSetCredentials(h, target, scheme, user, pass, params);
    if (ok && target <= WINHTTP_AUTH_TARGET_PROXY) {                        /* (the request may be marked later) */
        DWORD err = GetLastError();
        note *n = note_open(h);
        if (n) {
            secret_free(n, (int)target);
            if (scheme == WINHTTP_AUTH_SCHEME_BASIC && user && pass) { n->user[target] = ws_dup(user); n->pass[target] = ws_dup(pass); }
            note_done();
        }
        SetLastError(err);
    }
    return ok;
}
#endif
