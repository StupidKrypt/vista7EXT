/* modtls - connections to tests/vm/tls/server.py from a VM, in each of the ways programs make them:
 *   modtls <what>      one of the names in main(); exit code 0: it worked, else a number that says where it ended
 * The answer of the server (TLS version, suite, ALPN) is printed. */
#define SECURITY_WIN32
#include "../../../src/common/vx.h"
#include "../../../src/common/console.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <sspi.h>
#include <schannel.h>
#include <wincrypt.h>
#include <winhttp.h>

#define HOST L"vx.test"
static BYTE g_buf[65536];
static BYTE g_post[200000];

static PCCERT_CONTEXT client_cert(void)
{
    WCHAR f[MAX_PATH];
    DWORD n = GetModuleFileNameW(NULL, f, MAX_PATH), got;
    CRYPT_DATA_BLOB b;
    static BYTE d[8192];
    HANDLE h;
    HCERTSTORE s;
    while (n && f[n - 1] != '\\') n--;
    lstrcpyW(f + n, L"client.pfx");
    h = CreateFileW(f, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return NULL;
    if (!ReadFile(h, d, sizeof(d), &got, NULL)) got = 0;
    CloseHandle(h);
    b.cbData = got; b.pbData = d;
    if (!(s = PFXImportCertStore(&b, L"vx", 0))) { con_print(L"  the client's certificate: error 0x%08X\r\n", GetLastError()); return NULL; }
    return CertFindCertificateInStore(s, X509_ASN_ENCODING, 0, CERT_FIND_ANY, NULL, NULL);
}

static BOOL right(const BYTE *p, DWORD n, DWORD at)
{
    DWORD i;
    for (i = 0; i < n; i++, at++) if (p[i] != (BYTE)(at * 7 + (at >> 8))) return FALSE;
    return TRUE;
}

static void show(const BYTE *p, DWORD n) { WCHAR w[300]; int k = MultiByteToWideChar(CP_ACP, 0, (const char *)p, (int)(n < 299 ? n : 299), w, 299); w[k] = 0; con_print(L"  %s\r\n", w); }

static DWORD posted(void) { DWORD i, s = 0; for (i = 0; i < sizeof(g_post); i++) s += g_post[i] = (BYTE)(i * 13); return s; }
static BOOL echoed(const BYTE *p, DWORD n)
{
    char t[60], *e;
    DWORD i;
    wsprintfA(t, "%u %u", (DWORD)sizeof(g_post), posted());
    for (e = t, i = 0; *e; e++, i++) if (i >= n || p[i] != (BYTE)*e) return FALSE;
    return i == n;
}

/* ---- WinHTTP ---- */
static int by_winhttp(WORD port, const WCHAR *path, BOOL post, BOOL cert)
{
    HINTERNET s, c, r;
    DWORD n, at = 0, tries;
    int bad = 0;
    PCCERT_CONTEXT cc = cert ? client_cert() : NULL;
    BOOL big = path[1] == 'b';
    if (cert && !cc) return 90;
    s = WinHttpOpen(L"modtls", WINHTTP_ACCESS_TYPE_NO_PROXY, NULL, NULL, 0);
    c = WinHttpConnect(s, HOST, port, 0);
    r = WinHttpOpenRequest(c, post ? L"POST" : L"GET", path, NULL, NULL, NULL, WINHTTP_FLAG_SECURE);
    if (!r) return 2;
    if (post) posted();
    for (tries = 0; ; tries++) {
        if (WinHttpSendRequest(r, NULL, 0, post ? g_post : NULL, post ? sizeof(g_post) : 0, post ? sizeof(g_post) : 0, 0) &&
            WinHttpReceiveResponse(r, NULL)) break;
        n = GetLastError();
        con_print(L"  WinHTTP: error %u\r\n", n);
        /* as programs do: the certificate only when it is asked for */
        if (!cc && !tries && n == ERROR_WINHTTP_CLIENT_AUTH_CERT_NEEDED) { WinHttpSetOption(r, WINHTTP_OPTION_CLIENT_CERT_CONTEXT, NULL /* WINHTTP_NO_CLIENT_CERT_CONTEXT */, 0); continue; }
        if (cc && tries < 2) { if (n == ERROR_WINHTTP_CLIENT_AUTH_CERT_NEEDED) WinHttpSetOption(r, WINHTTP_OPTION_CLIENT_CERT_CONTEXT, (void *)cc, sizeof(CERT_CONTEXT)); continue; }
        return 3;
    }
    for (;;) {
        if (!WinHttpReadData(r, g_buf, sizeof(g_buf), &n)) { con_print(L"  reading: error %u after %u\r\n", GetLastError(), at); return 4; }
        if (!n) break;
        if (big) { if (!right(g_buf, n, at)) bad = 5; } else if (post) { if (!echoed(g_buf, n)) bad = 6; } else show(g_buf, n);
        at += n;
    }
    if (big && at != 3000000) bad = 7;
    if (!at) bad = 8;
    WinHttpCloseHandle(r); WinHttpCloseHandle(c); WinHttpCloseHandle(s);
    return bad;
}

/* ---- WinINet (its header does not go with WinHTTP's) ---- */
typedef void *INET;
#define W(ret, name, args) __declspec(dllimport) ret WINAPI name args
W(INET, InternetOpenW, (const WCHAR *, DWORD, const WCHAR *, const WCHAR *, DWORD));
W(INET, InternetConnectW, (INET, const WCHAR *, WORD, const WCHAR *, const WCHAR *, DWORD, DWORD, DWORD_PTR));
W(INET, HttpOpenRequestW, (INET, const WCHAR *, const WCHAR *, const WCHAR *, const WCHAR *, const WCHAR **, DWORD, DWORD_PTR));
W(BOOL, HttpSendRequestW, (INET, const WCHAR *, DWORD, void *, DWORD));
W(BOOL, InternetReadFile, (INET, void *, DWORD, DWORD *));
W(BOOL, InternetSetOptionW, (INET, DWORD, void *, DWORD));
W(BOOL, InternetCloseHandle, (INET));
static int by_wininet(WORD port, const WCHAR *path, BOOL post, BOOL cert)
{
    INET s, c, r;
    DWORD n, at = 0, tries;
    int bad = 0;
    PCCERT_CONTEXT cc = cert ? client_cert() : NULL;
    BOOL big = path[1] == 'b';
    if (cert && !cc) return 90;
    s = InternetOpenW(L"modtls", 1 /* DIRECT */, NULL, NULL, 0);
    c = InternetConnectW(s, HOST, port, NULL, NULL, 3 /* HTTP */, 0, 0);
    r = HttpOpenRequestW(c, post ? L"POST" : L"GET", path, NULL, NULL, NULL, 0x80000000 | 0x00800000 | 0x04000000 /* RELOAD SECURE NO_CACHE_WRITE */, 0);
    if (!r) return 12;
    if (post) posted();
    for (tries = 0; !HttpSendRequestW(r, NULL, 0, post ? g_post : NULL, post ? sizeof(g_post) : 0); tries++) {
        n = GetLastError();
        con_print(L"  WinINet: error %u\r\n", n);
        if (cc && tries < 2) { if (n == 12044) InternetSetOptionW(r, 84 /* CLIENT_CERT_CONTEXT */, (void *)cc, sizeof(CERT_CONTEXT)); continue; }
        return 13;
    }
    for (;;) {
        if (!InternetReadFile(r, g_buf, sizeof(g_buf), &n)) { con_print(L"  reading: error %u after %u\r\n", GetLastError(), at); return 14; }
        if (!n) break;
        if (big) { if (!right(g_buf, n, at)) bad = 15; } else if (post) { if (!echoed(g_buf, n)) bad = 16; } else show(g_buf, n);
        at += n;
    }
    if (big && at != 3000000) bad = 17;
    if (!at) bad = 18;
    InternetCloseHandle(r); InternetCloseHandle(c); InternetCloseHandle(s);
    return bad;
}

/* ---- the program itself ---- */
static SOCKET dial(WORD port)
{
    struct sockaddr_in a;
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    vx_memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET; a.sin_port = htons(port); a.sin_addr.s_addr = htonl(0x0A000202);
    if (connect(s, (struct sockaddr *)&a, sizeof(a))) { closesocket(s); return INVALID_SOCKET; }
    return s;
}

/* protocols: grbitEnabledProtocols (0: none named, as FFmpeg does); alpn: offer http/1.1 and ask what was agreed on */
static int by_itself(WORD port, DWORD protocols, BOOL no_auth_data, BOOL alpn, BOOL cert)
{
    static BYTE offer[] = { 15, 0, 0, 0, 2, 0, 0, 0, 9, 0, 8, 'h', 't', 't', 'p', '/', '1', '.', '1' };
    static const char get[] = "GET / HTTP/1.1\r\nHost: vx.test\r\nConnection: close\r\n\r\n";
    SCHANNEL_CRED sc;
    CredHandle cred;
    CtxtHandle ctx;
    BOOL have = FALSE;
    TimeStamp ts;
    ULONG attr;
    DWORD n = 0;
    int k;
    SECURITY_STATUS st;
    SOCKET s = dial(port);
    PCCERT_CONTEXT cc = cert ? client_cert() : NULL;
    if (s == INVALID_SOCKET) return 21;
    if (cert && !cc) return 90;
    vx_memset(&sc, 0, sizeof(sc));
    sc.dwVersion = SCHANNEL_CRED_VERSION;
    sc.grbitEnabledProtocols = protocols;
    sc.dwFlags = SCH_CRED_MANUAL_CRED_VALIDATION | SCH_CRED_NO_DEFAULT_CREDS;
    if (cc) { sc.cCreds = 1; sc.paCred = &cc; }
    st = AcquireCredentialsHandleW(NULL, (LPWSTR)UNISP_NAME_W, SECPKG_CRED_OUTBOUND, NULL, no_auth_data ? NULL : &sc, NULL, NULL, &cred, &ts);
    if (st) { con_print(L"  AcquireCredentialsHandle: 0x%08X\r\n", st); return 22; }
    for (;;) {
        SecBuffer ob = { 0, SECBUFFER_TOKEN, NULL }, ib[2] = { { n, SECBUFFER_TOKEN, g_buf }, { 0, SECBUFFER_EMPTY, NULL } }, pb = { sizeof(offer), 18, offer };
        SecBufferDesc od = { SECBUFFER_VERSION, 1, &ob }, id = { SECBUFFER_VERSION, 2, ib }, pd = { SECBUFFER_VERSION, 1, &pb };
        st = InitializeSecurityContextW(&cred, have ? &ctx : NULL, (LPWSTR)HOST, ISC_REQ_ALLOCATE_MEMORY | ISC_REQ_CONFIDENTIALITY | ISC_REQ_STREAM | ISC_REQ_REPLAY_DETECT |
                                        ISC_REQ_SEQUENCE_DETECT | ISC_REQ_MANUAL_CRED_VALIDATION | ISC_REQ_USE_SUPPLIED_CREDS, 0, 0, have ? &id : alpn ? &pd : NULL, 0, &ctx, &od, &attr, &ts);
        if (st == SEC_I_CONTINUE_NEEDED || !st) have = TRUE;
        if (ob.cbBuffer && ob.pvBuffer) { send(s, ob.pvBuffer, (int)ob.cbBuffer, 0); FreeContextBuffer(ob.pvBuffer); }
        if (st == SEC_E_INCOMPLETE_MESSAGE) ;
        else if (st < 0) { con_print(L"  the handshake: 0x%08X\r\n", st); return 23; }
        else {
            DWORD x = n && ib[1].BufferType == SECBUFFER_EXTRA ? ib[1].cbBuffer : 0;
            memmove(g_buf, g_buf + n - x, x);
            n = x;
            if (!st) break;
            if (n) continue;
        }
        if ((k = recv(s, (char *)g_buf + n, (int)(sizeof(g_buf) - n), 0)) <= 0) { con_print(L"  the server ended the handshake\r\n"); return 24; }
        n += (DWORD)k;
    }
    if (alpn) {
        struct { DWORD status, ext; BYTE size, id[255]; } a;
        vx_memset(&a, 0, sizeof(a));
        st = QueryContextAttributesW(&ctx, 35, &a);
        con_print(L"  ALPN: 0x%08X, status %u, %u characters\r\n", st, a.status, a.size);
        if (st || a.status != 1 || a.size != 8) return 25;
    }
    {
        SecPkgContext_StreamSizes z;
        static BYTE m[2000];
        SecBuffer b[4];
        SecBufferDesc d = { SECBUFFER_VERSION, 4, b };
        if ((st = QueryContextAttributesW(&ctx, SECPKG_ATTR_STREAM_SIZES, &z))) return 26;
        k = sizeof(get) - 1;
        vx_memcpy(m + z.cbHeader, get, (SIZE_T)k);
        b[0].BufferType = SECBUFFER_STREAM_HEADER; b[0].pvBuffer = m; b[0].cbBuffer = z.cbHeader;
        b[1].BufferType = SECBUFFER_DATA; b[1].pvBuffer = m + z.cbHeader; b[1].cbBuffer = (DWORD)k;
        b[2].BufferType = SECBUFFER_STREAM_TRAILER; b[2].pvBuffer = m + z.cbHeader + k; b[2].cbBuffer = z.cbTrailer;
        b[3].BufferType = SECBUFFER_EMPTY; b[3].pvBuffer = NULL; b[3].cbBuffer = 0;
        if ((st = EncryptMessage(&ctx, 0, &d, 0))) return 27;
        send(s, (char *)m, (int)(b[0].cbBuffer + b[1].cbBuffer + b[2].cbBuffer), 0);
        for (;;) {
            int i;
            BOOL got = FALSE;
            DWORD x = 0;
            b[0].BufferType = SECBUFFER_DATA; b[0].pvBuffer = g_buf; b[0].cbBuffer = n;
            for (i = 1; i < 4; i++) { b[i].BufferType = SECBUFFER_EMPTY; b[i].pvBuffer = NULL; b[i].cbBuffer = 0; }
            st = n ? DecryptMessage(&ctx, &d, 0, NULL) : SEC_E_INCOMPLETE_MESSAGE;
            if (st == SEC_E_INCOMPLETE_MESSAGE) {
                if ((k = recv(s, (char *)g_buf + n, (int)(sizeof(g_buf) - n), 0)) <= 0) return 28;
                n += (DWORD)k;
                continue;
            }
            if (st) { con_print(L"  the answer: 0x%08X\r\n", st); return 29; }
            for (i = 1; i < 4; i++) {
                if (b[i].BufferType == SECBUFFER_DATA && b[i].cbBuffer) { const BYTE *q = b[i].pvBuffer; DWORD u; for (u = 0; u + 4 < b[i].cbBuffer; u++) if (q[u] == 'T' && q[u + 1] == 'L' && q[u + 2] == 'S') { show(q + u, b[i].cbBuffer - u); got = TRUE; break; } }
                if (b[i].BufferType == SECBUFFER_EXTRA) x = b[i].cbBuffer;
            }
            if (got) break;
            memmove(g_buf, g_buf + n - x, x);
            n = x;
        }
    }
    DeleteSecurityContext(&ctx);
    FreeCredentialsHandle(&cred);
    closesocket(s);
    return 0;
}

/* the server's list of whose certificates it takes, when it asks for one */
static int issuers(void)
{
    SCHANNEL_CRED sc;
    CredHandle cred;
    CtxtHandle ctx;
    BOOL have = FALSE;
    TimeStamp ts;
    ULONG attr;
    DWORD n = 0;
    int k;
    SECURITY_STATUS st;
    SecPkgContext_IssuerListInfoEx l;
    WCHAR w[200];
    SOCKET s = dial(8448);
    if (s == INVALID_SOCKET) return 21;
    vx_memset(&sc, 0, sizeof(sc));
    sc.dwVersion = SCHANNEL_CRED_VERSION;
    sc.grbitEnabledProtocols = 0x800;
    sc.dwFlags = SCH_CRED_MANUAL_CRED_VALIDATION | SCH_CRED_NO_DEFAULT_CREDS;
    if ((st = AcquireCredentialsHandleW(NULL, (LPWSTR)UNISP_NAME_W, SECPKG_CRED_OUTBOUND, NULL, &sc, NULL, NULL, &cred, &ts))) return 22;
    for (;;) {
        SecBuffer ob = { 0, SECBUFFER_TOKEN, NULL }, ib[2] = { { n, SECBUFFER_TOKEN, g_buf }, { 0, SECBUFFER_EMPTY, NULL } };
        SecBufferDesc od = { SECBUFFER_VERSION, 1, &ob }, id = { SECBUFFER_VERSION, 2, ib };
        st = InitializeSecurityContextW(&cred, have ? &ctx : NULL, (LPWSTR)HOST, ISC_REQ_ALLOCATE_MEMORY | ISC_REQ_CONFIDENTIALITY | ISC_REQ_STREAM | ISC_REQ_REPLAY_DETECT |
                                        ISC_REQ_SEQUENCE_DETECT | ISC_REQ_MANUAL_CRED_VALIDATION, 0, 0, have ? &id : NULL, 0, &ctx, &od, &attr, &ts);
        if (st == SEC_I_INCOMPLETE_CREDENTIALS) break;
        if (st < 0 && st != SEC_E_INCOMPLETE_MESSAGE) { con_print(L"  the handshake: 0x%08X\r\n", st); return 23; }
        if (!st) return 30;
        have = TRUE;
        if (ob.cbBuffer && ob.pvBuffer) { send(s, ob.pvBuffer, (int)ob.cbBuffer, 0); FreeContextBuffer(ob.pvBuffer); }
        if (st != SEC_E_INCOMPLETE_MESSAGE) {
            DWORD x = n && ib[1].BufferType == SECBUFFER_EXTRA ? ib[1].cbBuffer : 0;
            memmove(g_buf, g_buf + n - x, x);
            n = x;
            if (n) continue;
        }
        if ((k = recv(s, (char *)g_buf + n, (int)(sizeof(g_buf) - n), 0)) <= 0) return 24;
        n += (DWORD)k;
    }
    vx_memset(&l, 0, sizeof(l));
    st = QueryContextAttributesW(&ctx, SECPKG_ATTR_ISSUER_LIST_EX, &l);
    con_print(L"  the list: 0x%08X, %u name(s)\r\n", st, l.cIssuers);
    if (st || l.cIssuers != 1) return 31;
    w[0] = 0;
    CertNameToStrW(X509_ASN_ENCODING, &l.aIssuers[0], CERT_X500_NAME_STR, w, 200);
    con_print(L"  %s\r\n", w);
    if (lstrcmpW(w, L"CN=VistaExt test CA")) return 32;
    if (FreeContextBuffer(l.aIssuers)) return 33;
    DeleteSecurityContext(&ctx);
    FreeCredentialsHandle(&cred);
    closesocket(s);
    return 0;
}

/* The server asks for a certificate, the program has none: it is told so (once, before anything is sent) and calls again
 * with the same bytes to go on without one (Microsoft's sample client, libcurl, .NET). With ISC_REQ_USE_SUPPLIED_CREDS it
 * is not told. */
static int asked(WORD port, BOOL supplied)
{
    SCHANNEL_CRED sc;
    CredHandle cred;
    CtxtHandle ctx;
    BOOL have = FALSE;
    TimeStamp ts;
    ULONG attr;
    DWORD n = 0, told = 0;
    int k;
    SECURITY_STATUS st;
    SOCKET s = dial(port);
    if (s == INVALID_SOCKET) return 21;
    vx_memset(&sc, 0, sizeof(sc));
    sc.dwVersion = SCHANNEL_CRED_VERSION;
    sc.grbitEnabledProtocols = port == 8450 ? 0x80 : 0x800;
    sc.dwFlags = SCH_CRED_MANUAL_CRED_VALIDATION | SCH_CRED_NO_DEFAULT_CREDS;
    if ((st = AcquireCredentialsHandleW(NULL, (LPWSTR)UNISP_NAME_W, SECPKG_CRED_OUTBOUND, NULL, &sc, NULL, NULL, &cred, &ts))) return 22;
    for (;;) {
        SecBuffer ob = { 0, SECBUFFER_TOKEN, NULL }, ib[2] = { { n, SECBUFFER_TOKEN, g_buf }, { 0, SECBUFFER_EMPTY, NULL } };
        SecBufferDesc od = { SECBUFFER_VERSION, 1, &ob }, id = { SECBUFFER_VERSION, 2, ib };
        st = InitializeSecurityContextW(&cred, have ? &ctx : NULL, (LPWSTR)HOST, ISC_REQ_ALLOCATE_MEMORY | ISC_REQ_CONFIDENTIALITY | ISC_REQ_STREAM | ISC_REQ_REPLAY_DETECT |
                                        ISC_REQ_SEQUENCE_DETECT | ISC_REQ_MANUAL_CRED_VALIDATION | (supplied ? ISC_REQ_USE_SUPPLIED_CREDS : 0), 0, 0, have ? &id : NULL, 0, &ctx, &od, &attr, &ts);
        con_print(L"  in %u: 0x%08X, out %u, second buffer type %u with %u\r\n", n, st, ob.cbBuffer, ib[1].BufferType, ib[1].cbBuffer);
        if (st < 0 && st != SEC_E_INCOMPLETE_MESSAGE) return 23;
        have = TRUE;
        if (ob.cbBuffer && ob.pvBuffer) { send(s, ob.pvBuffer, (int)ob.cbBuffer, 0); FreeContextBuffer(ob.pvBuffer); }
        if (st == SEC_I_INCOMPLETE_CREDENTIALS) {
            if (ob.cbBuffer) return 40;                   /* it must not have gone on by itself */
            if (++told > 1) return 41;
            continue;                                     /* the same bytes again */
        }
        if (!st) break;
        if (st != SEC_E_INCOMPLETE_MESSAGE) {
            DWORD x = n && ib[1].BufferType == SECBUFFER_EXTRA ? ib[1].cbBuffer : 0;
            memmove(g_buf, g_buf + n - x, x);
            n = x;
            if (n) continue;
        }
        if ((k = recv(s, (char *)g_buf + n, (int)(sizeof(g_buf) - n), 0)) <= 0) return 24;
        n += (DWORD)k;
    }
    DeleteSecurityContext(&ctx);
    FreeCredentialsHandle(&cred);
    closesocket(s);
    return told == (supplied ? 0u : 1u) ? 0 : 42;
}

int wmain(int argc, WCHAR **argv)
{
    const WCHAR *w = argc > 1 ? argv[1] : L"";
    WSADATA wd;
    int r = 99;
    WSAStartup(MAKEWORD(2, 2), &wd);
#define IS(x) (!vx_wcsicmp(w, L##x))
    if (IS("winhttp")) r = by_winhttp(8443, L"/", FALSE, FALSE);
    if (IS("winhttp-big")) r = by_winhttp(8443, L"/big", FALSE, FALSE);
    if (IS("winhttp-post")) r = by_winhttp(8443, L"/echo", TRUE, FALSE);
    if (IS("winhttp-older")) r = by_winhttp(8445, L"/big", FALSE, FALSE);
    if (IS("winhttp-cert")) r = by_winhttp(8444, L"/", FALSE, TRUE);
    if (IS("winhttp-cert-optional")) r = by_winhttp(8447, L"/", FALSE, FALSE);
    if (IS("wininet")) r = by_wininet(8443, L"/", FALSE, FALSE);
    if (IS("wininet-big")) r = by_wininet(8443, L"/big", FALSE, FALSE);
    if (IS("wininet-post")) r = by_wininet(8443, L"/echo", TRUE, FALSE);
    if (IS("wininet-older")) r = by_wininet(8445, L"/big", FALSE, FALSE);
    if (IS("wininet-cert")) r = by_wininet(8444, L"/", FALSE, TRUE);
    if (IS("sspi-12")) r = by_itself(8443, 0x800, FALSE, FALSE, FALSE);
    if (IS("sspi-none")) r = by_itself(8445, 0, FALSE, FALSE, FALSE);
    if (IS("sspi-nodata")) r = by_itself(8445, 0, TRUE, FALSE, FALSE);
    if (IS("sspi-alpn")) r = by_itself(8443, 0x800, FALSE, TRUE, FALSE);
    if (IS("sspi-issuers")) r = issuers();
    if (IS("winhttp-optional-older")) r = by_winhttp(8449, L"/", FALSE, FALSE);
    if (IS("wininet-optional-older")) r = by_wininet(8449, L"/", FALSE, FALSE);
    if (IS("sspi-asked")) r = asked(8447, FALSE);
    if (IS("sspi-asked-older")) r = asked(8449, FALSE);
    if (IS("sspi-supplied")) r = asked(8447, TRUE);
    if (IS("sspi-supplied-older")) r = asked(8449, TRUE);
    if (IS("sspi-cert")) r = by_itself(8444, 0x800, FALSE, FALSE, TRUE);
    con_print(L"  secvx.dll %s\r\n", GetModuleHandleW(L"secvx.dll") ? L"in use" : L"not loaded");
    return r;
}
