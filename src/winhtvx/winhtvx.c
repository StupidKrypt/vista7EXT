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
 * WebSockets over WinHTTP need Windows 8's HTTP stack: upgrading a request
 * fails with ERROR_NOT_SUPPORTED, so no WebSocket handle ever exists and the
 * other WebSocket functions fail with ERROR_INVALID_HANDLE. */
#include "../common/vx.h"
#include <winhttp.h>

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
    ok = WinHttpSetOption(h, option, data, len);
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
    BOOL ok = WinHttpQueryOption(h, option, data, len);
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

/* ---- callbacks recorded per handle ------------------------------------------ */
typedef struct cbrec { struct cbrec *next; HINTERNET h; WINHTTP_STATUS_CALLBACK cb; DWORD flags; } cbrec;
static cbrec *g_cbs;
static SRWLOCK g_cblock = SRWLOCK_INIT;

static void cb_set(HINTERNET h, WINHTTP_STATUS_CALLBACK cb, DWORD flags)
{
    cbrec *r;
    AcquireSRWLockExclusive(&g_cblock);
    for (r = g_cbs; r && r->h != h; r = r->next) ;
    if (!r && cb && (r = HeapAlloc(GetProcessHeap(), 0, sizeof(*r)))) { r->h = h; r->next = g_cbs; g_cbs = r; }
    if (r) { r->cb = cb; r->flags = flags; }
    ReleaseSRWLockExclusive(&g_cblock);
}

static BOOL cb_get(HINTERNET h, WINHTTP_STATUS_CALLBACK *cb, DWORD *flags)
{
    cbrec *r;
    AcquireSRWLockShared(&g_cblock);
    for (r = g_cbs; r && r->h != h; r = r->next) ;
    if (r) { *cb = r->cb; *flags = r->flags; }
    ReleaseSRWLockShared(&g_cblock);
    return r && r->cb;
}

static void cb_forget(HINTERNET h)
{
    cbrec **pp, *r;
    AcquireSRWLockExclusive(&g_cblock);
    for (pp = &g_cbs; *pp; pp = &(*pp)->next) if ((*pp)->h == h) { r = *pp; *pp = r->next; HeapFree(GetProcessHeap(), 0, r); break; }
    ReleaseSRWLockExclusive(&g_cblock);
}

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
    old = WinHttpSetStatusCallback(h, cb, flags, reserved);
    if (old != WINHTTP_INVALID_STATUS_CALLBACK) cb_set(h, cb, flags);
    return old;
}

VX_EXPORT BOOL WINAPI vx_WinHttpCloseHandle(HINTERNET h)
{
    resolver *r = res_find(h);
    if (r) {
        LONG was = InterlockedExchange(&r->closed, 1);
        ReleaseSRWLockShared(&g_rlock);
        if (!was) res_release(r);                        /* the handle's reference (the work keeps its own) */
        return TRUE;
    }
    cb_forget(h);
    return WinHttpCloseHandle(h);
}

/* ---- WebSockets: not on this Windows ------------------------------------------------ */
VX_EXPORT HINTERNET WINAPI vx_WinHttpWebSocketCompleteUpgrade(HINTERNET req, DWORD_PTR ctx)
{
    VX_TRACE("WinHttpWebSocketCompleteUpgrade");
    SetLastError(ERROR_NOT_SUPPORTED);
    return NULL;
}
VX_EXPORT DWORD WINAPI vx_WinHttpWebSocketSend(HINTERNET ws, int type, PVOID buf, DWORD len) { VX_TRACE("WinHttpWebSocketSend"); return ERROR_INVALID_HANDLE; }
VX_EXPORT DWORD WINAPI vx_WinHttpWebSocketReceive(HINTERNET ws, PVOID buf, DWORD len, DWORD *got, int *type) { VX_TRACE("WinHttpWebSocketReceive"); return ERROR_INVALID_HANDLE; }
VX_EXPORT DWORD WINAPI vx_WinHttpWebSocketShutdown(HINTERNET ws, USHORT st, PVOID r, DWORD n) { VX_TRACE("WinHttpWebSocketShutdown"); return ERROR_INVALID_HANDLE; }
VX_EXPORT DWORD WINAPI vx_WinHttpWebSocketClose(HINTERNET ws, USHORT st, PVOID r, DWORD n) { VX_TRACE("WinHttpWebSocketClose"); return ERROR_INVALID_HANDLE; }
VX_EXPORT DWORD WINAPI vx_WinHttpWebSocketQueryCloseStatus(HINTERNET ws, USHORT *st, PVOID r, DWORD n, DWORD *got) { VX_TRACE("WinHttpWebSocketQueryCloseStatus"); return ERROR_INVALID_HANDLE; }

#endif
