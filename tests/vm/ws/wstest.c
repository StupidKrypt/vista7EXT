/* wstest.c - WebSockets of WinHTTP (Windows 8), told as short scripts.
 *   wstest own <host> [first port] [show] [name...]          Windows' own winhttp.dll (8, 8.1)
 *   wstest <winhtvx.dll> <host> [first port] [show] [name..] VistaExt's
 *   wstest hosts <ip> <ca.cer>        vx.test in the hosts file, the test CA among the trusted (a VM only)
 *   wstest ca <ca.cer>                only the CA
 * The server: server.py (8460 and up). <host>: a name in its certificates (vx.test; localhost).
 *
 * A script is a row of steps, and what comes back is written down and compared
 * with what Windows 8.1's winhttp.dll gave for the same script. The steps:
 *   o<n>=<v> option on the request     O<n>=<v> on the session        k<n>=<v> on the socket
 *   mPOST (the first step) the method     h<name>:<value> header (_ for a blank)  p<proxy>[|bypass] (first) proxy of the session (@: the host)  Q.. of the request, Q: none    u<name>:<password>  P.. for the proxy
 *   S send   R answer   C its number   H<name> a header   D the data   A ways to sign in   U upgrade
 *   t: b: T: B: send a text, binary, text part, binary part     l<n> big binary in one    L<n>,<part> in parts
 *   r<n> receive with n bytes of room     e<n>,<room> receive a whole message of n bytes and check it
 *   s<code>:<why> shutdown    c<code>:<why> close    q what the other side said     x close the socket  X the request  Y connection and session
 *   w<ms> wait     & before a step: do not wait for its end     W wait for what is still to come
 * Written down: "S0" is success, "S12175" the error; "+name" a callback at the end of a step. */
#include "../../../src/common/vx.h"
#include "../../../src/common/console.h"
#include <winhttp.h>
#include <wincrypt.h>

#define FN(X) X(WinHttpOpen) X(WinHttpConnect) X(WinHttpOpenRequest) X(WinHttpSetOption) X(WinHttpQueryOption) X(WinHttpSendRequest) \
    X(WinHttpReceiveResponse) X(WinHttpQueryHeaders) X(WinHttpQueryDataAvailable) X(WinHttpReadData) X(WinHttpCloseHandle) \
    X(WinHttpSetStatusCallback) X(WinHttpAddRequestHeaders) X(WinHttpSetCredentials) X(WinHttpQueryAuthSchemes) X(WinHttpSetTimeouts) \
    X(WinHttpWebSocketCompleteUpgrade) X(WinHttpWebSocketSend) X(WinHttpWebSocketReceive) X(WinHttpWebSocketShutdown) \
    X(WinHttpWebSocketClose) X(WinHttpWebSocketQueryCloseStatus)
#define X(n) static __typeof__(n) *p##n;
FN(X)
#undef X

static char g_out[4096];                /* what was written down */
static DWORD g_n;
static CRITICAL_SECTION g_cs;
static HANDLE g_ev;                     /* a step has come to its end */
static HINTERNET g_req, g_ws;
static volatile LONG g_closing;
static DWORD g_err;                     /* of the last end */
static DWORD g_got, g_type;             /* of the last receive */
static DWORD g_secure;                  /* flags of the last SECURE_FAILURE */

static int (__cdecl *g_fmt)(char *, size_t, const char *, va_list);        /* ntdll's _vsnprintf */
static void put(const char *fmt, ...)
{
    char b[1100];
    va_list ap;
    int n;
    va_start(ap, fmt);
    n = g_fmt(b, 1099, fmt, ap);
    va_end(ap);
    if (n < 0) n = 1099;
    EnterCriticalSection(&g_cs);
    if (g_n + n < sizeof(g_out)) { vx_memcpy(g_out + g_n, b, n); g_n += n; g_out[g_n] = 0; }
    LeaveCriticalSection(&g_cs);
}
static void line(const char *s) { DWORD n; WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, (DWORD)vx_strlen(s), &n, NULL); }
static BOOL has(const char *s, const char *what)
{
    SIZE_T k;
    for (; *s; s++) { for (k = 0; what[k] && s[k] == what[k]; k++) ; if (!what[k]) return TRUE; }
    return FALSE;
}
/* a callback that ended a piece of a longer step is not written down */
static void unput(void)
{
    EnterCriticalSection(&g_cs);
    while (g_n && g_out[g_n - 1] != '+') g_n--;
    if (g_n > 1) g_n -= 2;
    g_out[g_n] = 0;
    LeaveCriticalSection(&g_cs);
}

static void CALLBACK cb(HINTERNET h, DWORD_PTR ctx, DWORD st, void *info, DWORD len)
{
    const char *who = h == g_ws && h ? "w" : "";
    BOOL end = TRUE;
    if (ctx != 77 && ctx != 78) put(" +ctx?%x", (DWORD)ctx);
    switch (st) {
    case WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE: g_err = 0; put(" +sent"); break;
    case WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE: g_err = 0; put(" +head"); break;
    case WINHTTP_CALLBACK_STATUS_DATA_AVAILABLE: g_err = 0; g_got = *(DWORD *)info; break;
    case WINHTTP_CALLBACK_STATUS_READ_COMPLETE:
        g_err = 0;
        if (h != g_ws) { g_got = len; break; }
        if (len != sizeof(WINHTTP_WEB_SOCKET_STATUS)) put(" +len?%u", len);
        else { g_got = ((WINHTTP_WEB_SOCKET_STATUS *)info)->dwBytesTransferred; g_type = ((WINHTTP_WEB_SOCKET_STATUS *)info)->eBufferType; }
        put(" +read"); break;
    case WINHTTP_CALLBACK_STATUS_WRITE_COMPLETE:
        g_err = 0;
        if (len != sizeof(WINHTTP_WEB_SOCKET_STATUS)) put(" +len?%u", len);
        else put(" +wrote%u/%u", ((WINHTTP_WEB_SOCKET_STATUS *)info)->dwBytesTransferred, (DWORD)((WINHTTP_WEB_SOCKET_STATUS *)info)->eBufferType);
        break;
    case WINHTTP_CALLBACK_STATUS_CLOSE_COMPLETE: g_err = 0; put(" +closed%u", len); break;
    case WINHTTP_CALLBACK_STATUS_SHUTDOWN_COMPLETE: g_err = 0; put(" +shut%u", len); break;
    case WINHTTP_CALLBACK_STATUS_REQUEST_ERROR:
        g_err = ((WINHTTP_ASYNC_RESULT *)info)->dwError;
        if (h == g_ws) {
            WINHTTP_WEB_SOCKET_ASYNC_RESULT *r = info;
            put(" +fail%u/%u/%u", (DWORD)r->AsyncResult.dwResult, r->AsyncResult.dwError, (DWORD)r->Operation);
            if (len != sizeof(*r)) put("len?%u", len);
        } else put(" +fail%u/%u", (DWORD)((WINHTTP_ASYNC_RESULT *)info)->dwResult, g_err);
        break;
    case WINHTTP_CALLBACK_STATUS_SECURE_FAILURE: g_secure = *(DWORD *)info; put(" +secure%x", g_secure); end = FALSE; break;
    case WINHTTP_CALLBACK_STATUS_HANDLE_CREATED:
        end = FALSE;
        if (g_req) { put(" +made%s", h == g_req ? "-by-request" : h == *(HINTERNET *)info ? "" : "-by-other"); if (len != sizeof(HINTERNET)) put("len?%u", len); }
        break;
    case WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING:
        end = FALSE;
        if (h == g_ws || h == g_req) put(" +gone%s", h == g_ws ? "-socket" : "");
        if (h == g_ws || h == g_req) InterlockedDecrement(&g_closing);
        break;
    case WINHTTP_CALLBACK_STATUS_REDIRECT: put(" +redirect"); end = FALSE; break;
    default: end = FALSE;
    }
    (void)who;
    if (end) SetEvent(g_ev);
}

static DWORD num(const char **p)
{
    DWORD v = 0;
    if ((*p)[0] == '0' && (*p)[1] == 'x') { for (*p += 2; ; ++*p) { char c = **p; if (c >= '0' && c <= '9') v = v * 16 + c - '0'; else if (c >= 'a' && c <= 'f') v = v * 16 + c - 'a' + 10; else break; } return v; }
    while (**p >= '0' && **p <= '9') v = v * 10 + *(*p)++ - '0';
    return v;
}
static BYTE pattern(DWORD i) { return (BYTE)(i * 7 + (i >> 8)); }

enum { ASYNC = 1, TLS = 2 };
/* <want>: what may come, one answer a line */
static BOOL fits(const char *got, const char *want)
{
    SIZE_T n = vx_strlen(got), i;
    for (;;) {
        for (i = 0; i < n && want[i] == got[i]; i++) ;
        if (i == n && (!want[i] || want[i] == '\n')) return TRUE;
        while (*want && *want != '\n') want++;
        if (!*want++) return FALSE;
    }
}

typedef struct { const char *name; int port, how; const char *path, *steps, *want; } script;
static WCHAR g_host[64];
static DWORD g_port = 8460;
static BYTE *g_buf;                     /* 4 MB */
#define ROOM 0x400000

/* _ is a blank, @ the host */
static void wide(WCHAR *to, const char *s, DWORD n)
{
    DWORD i, at = 0;
    for (i = 0; i < n && s[i]; i++)
        if (s[i] == '@') { lstrcpyW(to + at, g_host); at += lstrlenW(g_host); } else to[at++] = s[i] == '_' ? ' ' : (BYTE)s[i];
    to[at] = 0;
}

/* (the step's name is written before the call: a callback can come while it runs) */
static void start(char k, BOOL wait) { put(wait ? " %c" : " &%c", k); }
static BOOL finish(BOOL async, BOOL wait, DWORD err)
{
    if (err || !async) { put(async ? "!%u" : "%u", err); return !err; }
    if (!wait) return TRUE;
    if (WaitForSingleObject(g_ev, 20000)) { put("-never"); return FALSE; }
    return !g_err;
}

static void run(const script *t)
{
    HINTERNET s, c;
    const char *p = t->steps;
    WCHAR w[600];
    DWORD i, n, v, err;
    const BOOL async = t->how & ASYNC;
    BOOL ok, wait;
    const DWORD_PTR ctx = 77;
    g_n = 0; g_out[0] = 0; g_req = g_ws = NULL; g_closing = 0; g_secure = 0;
    ResetEvent(g_ev);
    if (*p == 'p') {
        WCHAR *bar;
        for (n = 1; p[n] && p[n] != ' '; ) n++;
        wide(w, p + 1, n - 1); for (bar = w; *bar && *bar != '|'; ) bar++;
        ok = *bar != 0; *bar = 0;
        s = pWinHttpOpen(L"wstest", WINHTTP_ACCESS_TYPE_NAMED_PROXY, w, ok ? bar + 1 : NULL, async ? WINHTTP_FLAG_ASYNC : 0);
    } else s = pWinHttpOpen(L"wstest", WINHTTP_ACCESS_TYPE_NO_PROXY, NULL, NULL, async ? WINHTTP_FLAG_ASYNC : 0);
    pWinHttpSetTimeouts(s, 10000, 10000, 10000, 10000);
    if (async) pWinHttpSetStatusCallback(s, cb, WINHTTP_CALLBACK_FLAG_ALL_NOTIFICATIONS, 0);
    pWinHttpSetOption(s, WINHTTP_OPTION_CONTEXT_VALUE, (void *)&ctx, sizeof(ctx));
    v = 0x800;
    if (t->how & TLS) pWinHttpSetOption(s, WINHTTP_OPTION_SECURE_PROTOCOLS, &v, 4);
    c = pWinHttpConnect(s, g_host, (INTERNET_PORT)(g_port + t->port), 0);
    wide(w, t->path, 300);
    g_req = NULL;
    { HINTERNET q = pWinHttpOpenRequest(c, *p == 'm' ? L"POST" : NULL, w, NULL, NULL, NULL, t->how & TLS ? WINHTTP_FLAG_SECURE : 0); if (!q) put(" noreq%u", GetLastError()); g_req = q; }
        while (*p) {
        char k;
        while (*p == ' ') p++;
        if (!*p) break;
        wait = TRUE;
        if (*p == '&') { wait = FALSE; p++; }
        k = *p++;
        for (n = 0; p[n] && p[n] != ' '; n++) ;                 /* the step's text */
        if (wait && k != 'W') ResetEvent(g_ev);
        SetLastError(0);
        switch (k) {
        case 'o': case 'O': case 'k': {
            v = num(&p); i = 0;
            if (*p == '=') { p++; i = num(&p); ok = pWinHttpSetOption(k == 'o' ? g_req : k == 'O' ? s : g_ws, v, &i, 4); }
            else ok = pWinHttpSetOption(k == 'o' ? g_req : k == 'O' ? s : g_ws, v, NULL, 0);
            if (!ok) put(" %c%u!%u", k, v, GetLastError());
            break; }
        case 'h': wide(w, p, n); if (!pWinHttpAddRequestHeaders(g_req, w, (DWORD)-1, WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE)) put(" h%u", GetLastError()); break;
        case 'p': break;                                        /* (done when the session was opened) */
        case 'Q': { WINHTTP_PROXY_INFO pi; WCHAR *bar;
            wide(w, p, n); for (bar = w; *bar && *bar != '|'; ) bar++;
            pi.dwAccessType = n ? WINHTTP_ACCESS_TYPE_NAMED_PROXY : WINHTTP_ACCESS_TYPE_NO_PROXY; pi.lpszProxy = n ? w : NULL; pi.lpszProxyBypass = *bar ? bar + 1 : NULL; *bar = 0;
            if (!pWinHttpSetOption(g_req, WINHTTP_OPTION_PROXY, &pi, sizeof(pi))) put(" Q%u", GetLastError());
            break; }
        case 'u': case 'P': { WCHAR *c2; wide(w, p, n); for (c2 = w; *c2 && *c2 != ':'; c2++) ; *c2 = 0;
            if (!pWinHttpSetCredentials(g_req, k == 'u' ? WINHTTP_AUTH_TARGET_SERVER : WINHTTP_AUTH_TARGET_PROXY, WINHTTP_AUTH_SCHEME_BASIC, w, c2 + 1, NULL)) put(" u%u", GetLastError());
            break; }
        case 'm': break;
        case 'S': start(k, wait); err = pWinHttpSendRequest(g_req, NULL, 0, NULL, 0, 0, 0) ? 0 : GetLastError(); finish(async, wait, err); break;
        case 'R': start(k, wait); err = pWinHttpReceiveResponse(g_req, NULL) ? 0 : GetLastError(); finish(async, wait, err); break;
        case 'C': v = 0; i = 4; if (!pWinHttpQueryHeaders(g_req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, NULL, &v, &i, NULL)) put(" C!%u", GetLastError()); else put(" %u", v); break;
        case 'H': { BOOL rq = *p == '>'; WCHAR name[80]; char a[300]; DWORD j;
            if (rq) { p++; n--; }
            wide(name, p, n); i = sizeof(w);
            if (!pWinHttpQueryHeaders(g_req, WINHTTP_QUERY_CUSTOM | (rq ? WINHTTP_QUERY_FLAG_REQUEST_HEADERS : 0), name, w, &i, NULL)) { put(" H!%u", GetLastError()); break; }
            for (j = 0; j < 299 && w[j]; j++) a[j] = (char)w[j];
            a[j] = 0; put(" [%s]", a);
            break; }
        case 'D': v = 0;
            for (;;) {
                i = 0; ResetEvent(g_ev);
                ok = pWinHttpReadData(g_req, g_buf + v, 7, async ? NULL : &i);
                if (!ok) { put(" D!%u", GetLastError()); break; }
                if (async) { if (WaitForSingleObject(g_ev, 20000)) { put(" D-never"); break; } if (g_err) break; i = g_got; }
                if (!i) break;
                v += i;
            }
            g_buf[v < 500 ? v : 500] = 0; put(" <%s>", g_buf); break;
        case 'A': { DWORD a = 0, b = 0, d = 0; if (pWinHttpQueryAuthSchemes(g_req, &a, &b, &d)) put(" A%u/%u/%u", a, b, d); else put(" A!%u", GetLastError()); break; }
        case 'U': g_ws = NULL; start(k, TRUE); { HINTERNET q = pWinHttpWebSocketCompleteUpgrade(g_req, 78); err = GetLastError(); g_ws = q; if (!q) put("!%u", err); } break;
        case 't': case 'b': case 'T': case 'B': {
            static const char kinds[] = "bBtT";
            for (i = 0; kinds[i] != k; ) i++;
            start('s', wait); err = pWinHttpWebSocketSend(g_ws, (WINHTTP_WEB_SOCKET_BUFFER_TYPE)i, n > 1 ? (void *)(p + 1) : NULL, n ? n - 1 : 0); finish(async, wait, err); break; }
        case 'l': n = 0; v = num(&p); for (i = 0; i < v; i++) g_buf[i] = pattern(i); start('s', wait); err = pWinHttpWebSocketSend(g_ws, WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE, g_buf, v); finish(async, wait, err); break;
        case 'L': n = 0; v = num(&p); p++; n = num(&p); for (i = 0; i < v; i++) g_buf[i] = pattern(i);
            for (err = 0, i = 0; i < v && !err; i += n) {
                ResetEvent(g_ev);
                err = pWinHttpWebSocketSend(g_ws, i + n < v ? WINHTTP_WEB_SOCKET_BINARY_FRAGMENT_BUFFER_TYPE : WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE, g_buf + i, i + n < v ? n : v - i);
                if (!err && async) { if (WaitForSingleObject(g_ev, 20000)) err = 9999; else err = g_err; unput(); }
            }
            n = 0; put(" L%u", err); break;
        case 'r': { WINHTTP_WEB_SOCKET_BUFFER_TYPE ty = 9; n = 0; v = num(&p); i = 0x99; vx_memset(g_buf, 0, v + 1);
            start(k, wait);
            err = pWinHttpWebSocketReceive(g_ws, g_buf, v, async ? NULL : &i, async ? NULL : &ty);
            if (!finish(async, wait, err) || !wait) break;
            if (async) { i = g_got; ty = g_type; }
            g_buf[i < 200 ? i : 200] = 0; put("=%u/%u<%s>", i, (DWORD)ty, g_buf); break; }
        case 'e': { WINHTTP_WEB_SOCKET_BUFFER_TYPE ty; DWORD want, at = 0, room; n = 0; want = num(&p); p++; room = num(&p); err = 0;
            do {
                ResetEvent(g_ev); i = 0;
                err = pWinHttpWebSocketReceive(g_ws, g_buf + at, min(room, ROOM - at), async ? NULL : &i, async ? NULL : &ty);
                if (!err && async) { if (WaitForSingleObject(g_ev, 20000)) err = 9999; else err = g_err; i = g_got; ty = g_type; unput(); }
                at += err ? 0 : i;
            } while (!err && ty == WINHTTP_WEB_SOCKET_BINARY_FRAGMENT_BUFFER_TYPE && at < ROOM);
            for (i = 0; i < at && g_buf[i] == pattern(i); i++) ;
            put(" e%u:%s%u", err, i == at && at == want ? "right" : "WRONG", at); break; }
        case 's': case 'c': v = num(&p); for (n = 0; p[n] && p[n] != ' '; n++) ;
            start(k == 's' ? 'd' : k, wait);
            err = (k == 's' ? pWinHttpWebSocketShutdown : pWinHttpWebSocketClose)(g_ws, (USHORT)v, n > 1 ? (void *)(p + 1) : NULL, n ? n - 1 : 0);
            finish(async, wait, err); break;
        case 'q': { USHORT st = 0; char why[124]; DWORD m = 0; vx_memset(why, 0, sizeof(why));
            err = pWinHttpWebSocketQueryCloseStatus(g_ws, &st, why, 123, &m);
            if (err) put(" q%u", err); else { why[m < 123 ? m : 123] = 0; put(" q=%u/%u<%s>", (DWORD)st, m, why); } break; }
        case 'x': InterlockedIncrement(&g_closing); start(k, wait); if (!pWinHttpCloseHandle(g_ws)) put("!%u", GetLastError()); break;
        case 'X': InterlockedIncrement(&g_closing); start(k, wait); if (!pWinHttpCloseHandle(g_req)) put("!%u", GetLastError()); break;
        case 'Y': pWinHttpCloseHandle(c); pWinHttpCloseHandle(s); c = s = NULL; break;
        case 'w': n = 0; Sleep(num(&p)); break;
        case 'W': start(k, TRUE); if (WaitForSingleObject(g_ev, 20000)) put("-never"); Sleep(20); break;
        default: put(" ?%c", k);
        }
        if (async) { DWORD t0 = GetTickCount(); while (g_closing > 0 && GetTickCount() - t0 < 3000 && wait) Sleep(5); if (k == 'c' || k == 'x') Sleep(10); }
        while (*p && *p != ' ') p++;
    }
    if (g_ws && !has(t->steps, "x")) pWinHttpCloseHandle(g_ws);
    if (!has(t->steps, "X")) pWinHttpCloseHandle(g_req);
    if (c) pWinHttpCloseHandle(c);
    if (s) pWinHttpCloseHandle(s);
    Sleep(async ? 30 : 0);
}

/* a script that never ends is left behind and said so */
static DWORD WINAPI run_proc(LPVOID t) { run(t); return 0; }
static void run_timed(const script *t)
{
    HANDLE h = CreateThread(NULL, 0, run_proc, (LPVOID)t, 0, NULL);
    if (WaitForSingleObject(h, 30000)) { put("-HUNG"); g_ws = g_req = NULL; g_ev = CreateEventW(NULL, FALSE, FALSE, NULL); g_buf = VirtualAlloc(NULL, ROOM + 4096, MEM_COMMIT, PAGE_READWRITE); }
    CloseHandle(h);
}

#include "scripts.h"

static BOOL add_ca(const WCHAR *file)
{
    HANDLE h = CreateFileW(file, GENERIC_READ, 1, NULL, OPEN_EXISTING, 0, NULL);
    HCERTSTORE st;
    DWORD n = 0;
    BOOL ok = FALSE;
    if (h == INVALID_HANDLE_VALUE || !ReadFile(h, g_buf, 65536, &n, NULL)) return FALSE;
    CloseHandle(h);
    if ((st = CertOpenStore(CERT_STORE_PROV_SYSTEM_W, 0, 0, CERT_SYSTEM_STORE_LOCAL_MACHINE, L"Root"))) {
        ok = CertAddEncodedCertificateToStore(st, X509_ASN_ENCODING, g_buf, n, CERT_STORE_ADD_REPLACE_EXISTING, NULL);
        CertCloseStore(st, 0);
    }
    con_print(L"test CA: %u %u\r\n", ok, ok ? 0 : GetLastError());
    return ok;
}

int wmain(int argc, WCHAR **argv)
{
    HMODULE m;
    int i, bad = 0, good = 0, first = 4, k;
    BOOL show = FALSE;
    InitializeCriticalSection(&g_cs);
    g_fmt = (void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "_vsnprintf");
    g_ev = CreateEventW(NULL, FALSE, FALSE, NULL);
    g_buf = VirtualAlloc(NULL, ROOM + 4096, MEM_COMMIT, PAGE_READWRITE);
    if (argc > 2 && !lstrcmpiW(argv[1], L"ca")) return !add_ca(argv[2]);
    if (argc > 3 && !lstrcmpiW(argv[1], L"hosts")) {
        WCHAR f[MAX_PATH]; char l[200]; DWORD n; HANDLE h;
        GetSystemDirectoryW(f, MAX_PATH); lstrcatW(f, L"\\drivers\\etc\\hosts");
        h = CreateFileW(f, FILE_APPEND_DATA, 1, NULL, OPEN_ALWAYS, 0, NULL);
        wsprintfA(l, "\r\n%S vx.test\r\n", argv[2]);
        if (h == INVALID_HANDLE_VALUE || !WriteFile(h, l, (DWORD)vx_strlen(l), &n, NULL)) con_print(L"hosts: %u\r\n", GetLastError());
        CloseHandle(h);
        return !add_ca(argv[3]);
    }
    if (argc < 3) return 2;
    m = lstrcmpiW(argv[1], L"own") ? LoadLibraryExW(argv[1], NULL, LOAD_WITH_ALTERED_SEARCH_PATH) : LoadLibraryW(L"winhttp.dll");
    if (!m) { con_print(L"no %s: %u\r\n", argv[1], GetLastError()); return 2; }
#define X(n) if (!(p##n = (void *)GetProcAddress(m, #n))) { con_print(L"no " L## #n L"\r\n"); return 3; }
    FN(X)
#undef X
    lstrcpynW(g_host, argv[2], 64);
    if (argc > 3 && argv[3][0] >= '0' && argv[3][0] <= '9') { g_port = 0; for (i = 0; argv[3][i]; i++) g_port = g_port * 10 + argv[3][i] - '0'; } else first = 3;
    if (argc > first && !lstrcmpiW(argv[first], L"show")) { show = TRUE; first++; }
    for (i = 0; i < (int)(sizeof(scripts) / sizeof(scripts[0])); i++) {
        const script *t = &scripts[i];
        char name[80];
        BOOL right;
        for (k = first; k < argc; k++) { WideCharToMultiByte(CP_ACP, 0, argv[k], -1, name, 80, NULL, NULL); if (has(t->name, name)) break; }
        if (first < argc && k == argc) continue;
        run_timed(t);
        right = fits(g_out, t->want);
        if (right) good++; else bad++;
        if (show) { line(t->name); line("@"); line(g_out); line("\r\n"); }
        else if (!right) { line("FAIL "); line(t->name); line(" ("); line(t->path); line(")\r\n   steps "); line(t->steps); line("\r\n   got  "); line(g_out); line("\r\n   want "); line(t->want); line("\r\n"); }
    }
    con_print(L"RESULT: %d passed, %d failed\r\n", good, bad);
    return bad ? 1 : 0;
}
