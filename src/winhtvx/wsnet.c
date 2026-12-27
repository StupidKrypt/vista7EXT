/* wsnet.c - a connection for WebSockets: sockets, TLS by way of SSPI, the
 * server's certificate. (ws_int.h says why it is not WinHTTP's.)
 *
 * TLS is Windows' own on 7 and secvx.dll's on Vista, as for WinHTTP: vxload
 * points secur32's functions there. The certificate is checked as Microsoft
 * Learn describes it ("Manually Validating Schannel Credentials"): the chain to
 * a trusted root, and the SSL policy with the server's name. Only what the
 * program itself allowed (WINHTTP_OPTION_SECURITY_FLAGS) is let through.
 *
 * One thread reads and one writes at a time (Learn, EncryptMessage: they may
 * do so at once). Reads and writes that wait are overlapped and end when
 * <stop> is set, so no thread is left behind on a connection. */
#include "ws_int.h"
#include <mswsock.h>
#if VX_OS < 602

void *ws_alloc(SIZE_T n) { return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n); }
void ws_free(void *p) { if (p) HeapFree(GetProcessHeap(), 0, p); }
WCHAR *ws_dup(const WCHAR *s)
{
    SIZE_T n = s ? (vx_wcslen(s) + 1) * sizeof(WCHAR) : 0;
    WCHAR *d = n ? ws_alloc(n) : NULL;
    if (d) vx_memcpy(d, s, n);
    return d;
}

conn *conn_new(void)
{
    static volatile LONG started;
    conn *c;
    if (!started) {
        WSADATA d;
        if (WSAStartup(MAKEWORD(2, 2), &d)) return NULL;
        if (InterlockedExchange(&started, 1)) WSACleanup();
    }
    if (!(c = ws_alloc(sizeof(*c)))) return NULL;
    c->s = INVALID_SOCKET;
    c->send_ms = c->recv_ms = INFINITE;
    c->stop = CreateEventW(NULL, TRUE, FALSE, NULL);
    c->rev = CreateEventW(NULL, TRUE, FALSE, NULL);
    c->wev = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!c->stop || !c->rev || !c->wev) { conn_free(c); return NULL; }
    return c;
}

void conn_free(conn *c)
{
    if (!c) return;
    if (c->has_ctx) DeleteSecurityContext(&c->ctx);
    if (c->has_cred) FreeCredentialsHandle(&c->cred);
    if (c->cert) CertFreeCertificateContext(c->cert);
    if (c->s != INVALID_SOCKET) closesocket(c->s);
    if (c->stop) CloseHandle(c->stop);
    if (c->rev) CloseHandle(c->rev);
    if (c->wev) CloseHandle(c->wev);
    if (c->enc) { SecureZeroMemory(c->enc, c->enc_room); ws_free(c->enc); }
    ws_free(c->back);
    ws_free(c);
}

/* ---- the socket ---------------------------------------------------------------- */
static DWORD net_error(int e)
{
    return e == WSAETIMEDOUT ? ERR_TIMEOUT : e == WSA_OPERATION_ABORTED ? ERR_CANCEL : ERR_CONN;
}

/* waits for an overlapped operation; ends it when the time is over or <stop> is set */
static DWORD settle(conn *c, SOCKET s, WSAOVERLAPPED *o, DWORD ms, DWORD *n)
{
    HANDLE h[2];
    DWORD r, flags = 0;
    h[0] = o->hEvent;
    h[1] = c->stop;
    r = WaitForMultipleObjects(2, h, FALSE, ms);
    if (r != WAIT_OBJECT_0) {
        CancelIoEx((HANDLE)s, o);
        WSAGetOverlappedResult(s, o, n, TRUE, &flags);     /* (the buffer is free again only now) */
        return r == WAIT_TIMEOUT ? ERR_TIMEOUT : ERR_CANCEL;
    }
    if (!WSAGetOverlappedResult(s, o, n, TRUE, &flags)) return net_error(WSAGetLastError());
    return 0;
}

static DWORD raw_read(conn *c, void *buf, DWORD n, DWORD *got)
{
    WSAOVERLAPPED o;
    WSABUF b;
    DWORD flags = 0;
    *got = 0;
    if (conn_stopped(c)) return ERR_CANCEL;
    vx_memset(&o, 0, sizeof(o));
    o.hEvent = c->rev;
    ResetEvent(c->rev);
    b.buf = buf;
    b.len = n;
    if (WSARecv(c->s, &b, 1, NULL, &flags, &o, NULL) && WSAGetLastError() != WSA_IO_PENDING) return net_error(WSAGetLastError());
    return settle(c, c->s, &o, c->recv_ms, got);
}

DWORD conn_send(conn *c, const BYTE *p, DWORD n, DWORD *sent)
{
    WSAOVERLAPPED o;
    WSABUF b;
    *sent = 0;
    if (conn_stopped(c)) return ERR_CANCEL;
    vx_memset(&o, 0, sizeof(o));
    o.hEvent = c->wev;
    ResetEvent(c->wev);
    b.buf = (char *)p;
    b.len = n;
    if (WSASend(c->s, &b, 1, NULL, 0, &o, NULL) && WSAGetLastError() != WSA_IO_PENDING) return net_error(WSAGetLastError());
    return settle(c, c->s, &o, c->send_ms, sent);
}

DWORD conn_try(conn *c, const BYTE *p, DWORD n, DWORD *sent)
{
    int r;
    *sent = 0;
    if (conn_stopped(c)) return ERR_CANCEL;
    r = send(c->s, (const char *)p, (int)n, 0);            /* (the socket does not block) */
    if (r >= 0) { *sent = (DWORD)r; return 0; }
    return WSAGetLastError() == WSAEWOULDBLOCK ? 0 : net_error(WSAGetLastError());
}

static void address_text(const SOCKADDR *a, int len, WCHAR *out)
{
    DWORD n = 64, i;
    if (WSAAddressToStringW((SOCKADDR *)a, (DWORD)len, NULL, out, &n)) { out[0] = 0; return; }
    if (a->sa_family == AF_INET) for (i = 0; out[i]; i++) if (out[i] == ':') { out[i] = 0; break; }
}

DWORD conn_open(conn *c, const WCHAR *host, INTERNET_PORT port, DWORD ms, conn_tell tell, void *who)
{
    ADDRINFOW want, *all = NULL, *a;
    GUID id = WSAID_CONNECTEX;
    LPFN_CONNECTEX connect_ex = NULL;
    WCHAR service[8], text[64];
    DWORD err = ERROR_WINHTTP_CANNOT_CONNECT, n;
    vx_memset(&want, 0, sizeof(want));
    want.ai_socktype = SOCK_STREAM;
    want.ai_protocol = IPPROTO_TCP;
    want.ai_family = AF_UNSPEC;
    wsprintfW(service, L"%u", port);
    tell(who, WINHTTP_CALLBACK_STATUS_RESOLVING_NAME, host);
    if (GetAddrInfoW(host, service, &want, &all) || !all) return ERROR_WINHTTP_NAME_NOT_RESOLVED;
    address_text(all->ai_addr, (int)all->ai_addrlen, text);
    tell(who, WINHTTP_CALLBACK_STATUS_NAME_RESOLVED, text);
    for (a = all; a; a = a->ai_next) {
        SOCKADDR_STORAGE any;
        WSAOVERLAPPED o;
        SOCKET s;
        u_long on = 1;
        BOOL yes = TRUE;
        int len;
        if (conn_stopped(c)) { err = ERR_CANCEL; break; }
        if (a->ai_family != AF_INET && a->ai_family != AF_INET6) continue;
        address_text(a->ai_addr, (int)a->ai_addrlen, text);
        tell(who, WINHTTP_CALLBACK_STATUS_CONNECTING_TO_SERVER, text);
        if ((s = WSASocketW(a->ai_family, SOCK_STREAM, IPPROTO_TCP, NULL, 0, WSA_FLAG_OVERLAPPED)) == INVALID_SOCKET) continue;
        SetHandleInformation((HANDLE)s, HANDLE_FLAG_INHERIT, 0);
        vx_memset(&any, 0, sizeof(any));
        any.ss_family = (ADDRESS_FAMILY)a->ai_family;
        vx_memset(&o, 0, sizeof(o));
        o.hEvent = c->rev;
        ResetEvent(c->rev);
        if (bind(s, (SOCKADDR *)&any, a->ai_family == AF_INET ? sizeof(SOCKADDR_IN) : sizeof(SOCKADDR_IN6)) ||
            WSAIoctl(s, SIO_GET_EXTENSION_FUNCTION_POINTER, &id, sizeof(id), &connect_ex, sizeof(connect_ex), &n, NULL, NULL) || !connect_ex ||
            (!connect_ex(s, a->ai_addr, (int)a->ai_addrlen, NULL, 0, NULL, &o) && WSAGetLastError() != ERROR_IO_PENDING)) {
            closesocket(s);
            continue;
        }
        err = settle(c, s, &o, ms, &n);
        if (err) {
            closesocket(s);
            if (err == ERR_CANCEL) break;
            err = err == ERR_TIMEOUT ? ERR_TIMEOUT : ERROR_WINHTTP_CANNOT_CONNECT;
            continue;
        }
        setsockopt(s, SOL_SOCKET, SO_UPDATE_CONNECT_CONTEXT, NULL, 0);
        setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char *)&yes, sizeof(yes));
        ioctlsocket(s, FIONBIO, &on);
        len = sizeof(c->local); getsockname(s, (SOCKADDR *)&c->local, &len);
        len = sizeof(c->remote); getpeername(s, (SOCKADDR *)&c->remote, &len);
        c->s = s;
        tell(who, WINHTTP_CALLBACK_STATUS_CONNECTED_TO_SERVER, text);
        break;
    }
    FreeAddrInfoW(all);
    return c->s != INVALID_SOCKET ? 0 : err;
}

/* ---- TLS ----------------------------------------------------------------------- */
#define ISC_WANT (ISC_REQ_SEQUENCE_DETECT | ISC_REQ_REPLAY_DETECT | ISC_REQ_CONFIDENTIALITY | ISC_REQ_ALLOCATE_MEMORY | ISC_REQ_STREAM | \
                  ISC_REQ_USE_SUPPLIED_CREDS | ISC_REQ_MANUAL_CRED_VALIDATION)
#define ENC_START 0x5000                /* a whole record and a little */
#define ENC_MOST  0x40000

/* more from the socket behind what is there; 0 bytes: the other side has ended */
static DWORD fill(conn *c, DWORD *got)
{
    DWORD e;
    if (c->enc_n == c->enc_room) {
        DWORD room = c->enc_room ? c->enc_room * 2 : ENC_START;
        BYTE *p;
        if (room > ENC_MOST) return ERR_ANSWER;
        if (!(p = ws_alloc(room))) return ERROR_NOT_ENOUGH_MEMORY;
        if (c->enc) { vx_memcpy(p, c->enc, c->enc_n); SecureZeroMemory(c->enc, c->enc_room); ws_free(c->enc); }
        c->enc = p;
        c->enc_room = room;
    }
    e = raw_read(c, c->enc + c->enc_n, c->enc_room - c->enc_n, got);
    if (!e) c->enc_n += *got;
    return e;
}

static DWORD send_all(conn *c, const BYTE *p, DWORD n)
{
    DWORD e = 0, k;
    while (n && !(e = conn_send(c, p, n, &k))) {
        if (!k) return ERR_CONN;
        p += k;
        n -= k;
    }
    return e;
}

/* the handshake; what the server sent behind it stays in c->enc */
static DWORD handshake(conn *c, const WCHAR *host)
{
    SECURITY_STATUS st;
    SecBuffer in[2], out[1];
    SecBufferDesc di = { SECBUFFER_VERSION, 2, in }, dout = { SECBUFFER_VERSION, 1, out };
    DWORD attrs, e, n;
    TimeStamp ts;
    BOOL first = TRUE, need = TRUE, asked = FALSE;
    for (;;) {
        out[0].BufferType = SECBUFFER_TOKEN; out[0].pvBuffer = NULL; out[0].cbBuffer = 0;
        if (first) {
            st = InitializeSecurityContextW(&c->cred, NULL, (SEC_WCHAR *)host, ISC_WANT, 0, 0, NULL, 0, &c->ctx, &dout, &attrs, &ts);
            if (st == SEC_I_CONTINUE_NEEDED || st == SEC_E_OK) c->has_ctx = TRUE;
        } else {
            if (need) {
                if ((e = fill(c, &n))) return e == ERR_CONN ? ERROR_WINHTTP_SECURE_FAILURE : e;
                if (!n) return ERROR_WINHTTP_SECURE_FAILURE;
            }
            in[0].BufferType = SECBUFFER_TOKEN; in[0].pvBuffer = c->enc; in[0].cbBuffer = c->enc_n;
            in[1].BufferType = SECBUFFER_EMPTY; in[1].pvBuffer = NULL; in[1].cbBuffer = 0;
            st = InitializeSecurityContextW(&c->cred, &c->ctx, (SEC_WCHAR *)host, ISC_WANT, 0, 0, &di, 0, NULL, &dout, &attrs, &ts);
            if (st == SEC_E_INCOMPLETE_MESSAGE) { need = TRUE; continue; }
            /* the server would like a certificate and the program gave none: on without one */
            if (st == SEC_I_INCOMPLETE_CREDENTIALS && !asked) {
                if (out[0].pvBuffer) FreeContextBuffer(out[0].pvBuffer);
                asked = TRUE; need = FALSE;
                continue;
            }
        }
        if (out[0].pvBuffer) {
            e = out[0].cbBuffer ? send_all(c, out[0].pvBuffer, out[0].cbBuffer) : 0;
            FreeContextBuffer(out[0].pvBuffer);
            if (e) return e;
        }
        if (st != SEC_E_OK && st != SEC_I_CONTINUE_NEEDED) return ERROR_WINHTTP_SECURE_FAILURE;
        if (!first) {                                       /* what was not used lies at the end */
            if (in[1].BufferType == SECBUFFER_EXTRA && in[1].cbBuffer && in[1].cbBuffer <= c->enc_n) {
                ws_move(c->enc, c->enc + c->enc_n - in[1].cbBuffer, in[1].cbBuffer);
                c->enc_n = in[1].cbBuffer;
            } else c->enc_n = 0;
        }
        first = FALSE;
        need = c->enc_n == 0;
        if (st == SEC_E_OK) return 0;
    }
}

/* the chain and the name: 0, or what is wrong (WINHTTP_CALLBACK_STATUS_FLAG_...) */
static DWORD wrong_with(PCCERT_CONTEXT cert, const WCHAR *host, const tls_how *how)
{
    static const char *const usage[] = { szOID_PKIX_KP_SERVER_AUTH, szOID_SERVER_GATED_CRYPTO, szOID_SGC_NETSCAPE };
    CERT_CHAIN_PARA para;
    PCCERT_CHAIN_CONTEXT chain = NULL;
    HTTPSPolicyCallbackData ssl;
    CERT_CHAIN_POLICY_PARA pp;
    CERT_CHAIN_POLICY_STATUS ps;
    DWORD bad = 0;
    vx_memset(&para, 0, sizeof(para));
    para.cbSize = sizeof(para);
    para.RequestedUsage.dwType = USAGE_MATCH_TYPE_OR;
    para.RequestedUsage.Usage.cUsageIdentifier = 3;
    para.RequestedUsage.Usage.rgpszUsageIdentifier = (LPSTR *)usage;
    if (!CertGetCertificateChain(NULL, cert, NULL, cert->hCertStore, &para, how->revocation ? CERT_CHAIN_REVOCATION_CHECK_CHAIN_EXCLUDE_ROOT : 0, NULL, &chain))
        return WINHTTP_CALLBACK_STATUS_FLAG_INVALID_CERT;
    vx_memset(&ssl, 0, sizeof(ssl));
    ssl.cbStruct = sizeof(ssl);
    ssl.dwAuthType = AUTHTYPE_SERVER;
    ssl.fdwChecks = how->ignore;                            /* (SECURITY_FLAG_IGNORE_...: the same numbers) */
    ssl.pwszServerName = (WCHAR *)host;
    vx_memset(&pp, 0, sizeof(pp));
    pp.cbSize = sizeof(pp);
    pp.pvExtraPolicyPara = &ssl;
    vx_memset(&ps, 0, sizeof(ps));
    ps.cbSize = sizeof(ps);
    if (!CertVerifyCertificateChainPolicy(CERT_CHAIN_POLICY_SSL, chain, &pp, &ps)) bad = WINHTTP_CALLBACK_STATUS_FLAG_SECURITY_CHANNEL_ERROR;
    else switch (ps.dwError) {
    case 0: break;
    case CERT_E_CN_NO_MATCH: bad = WINHTTP_CALLBACK_STATUS_FLAG_CERT_CN_INVALID; break;
    case CERT_E_EXPIRED: case CERT_E_VALIDITYPERIODNESTING: bad = WINHTTP_CALLBACK_STATUS_FLAG_CERT_DATE_INVALID; break;
    case CERT_E_UNTRUSTEDROOT: case CERT_E_CHAINING: case CERT_E_UNTRUSTEDCA: case CERT_E_UNTRUSTEDTESTROOT: bad = WINHTTP_CALLBACK_STATUS_FLAG_INVALID_CA; break;
    case CERT_E_REVOKED: case CRYPT_E_REVOKED: bad = WINHTTP_CALLBACK_STATUS_FLAG_CERT_REVOKED; break;
    case CERT_E_REVOCATION_FAILURE: case CRYPT_E_NO_REVOCATION_CHECK: case CRYPT_E_REVOCATION_OFFLINE: bad = WINHTTP_CALLBACK_STATUS_FLAG_CERT_REV_FAILED; break;
    case CERT_E_WRONG_USAGE: bad = WINHTTP_CALLBACK_STATUS_FLAG_CERT_WRONG_USAGE; break;
    default: bad = WINHTTP_CALLBACK_STATUS_FLAG_INVALID_CERT;
    }
    CertFreeCertificateChain(chain);
    return bad;
}

DWORD conn_tls(conn *c, const WCHAR *host, const tls_how *how)
{
    SCHANNEL_CRED sc;
    TimeStamp ts;
    DWORD e;
    vx_memset(&sc, 0, sizeof(sc));
    sc.dwVersion = SCHANNEL_CRED_VERSION;
    /* TLS 1.3 only: 1.2, as WinHttpSetOption does for requests (winhtvx.c) */
    sc.grbitEnabledProtocols = how->proto && !(how->proto & (0x08 | 0x20 | 0x80 | 0x200 | 0x800)) ? 0x800 : how->proto;
                                                            /* (WINHTTP_FLAG_SECURE_PROTOCOL_...: the same numbers) */
    sc.dwFlags = SCH_CRED_MANUAL_CRED_VALIDATION | SCH_CRED_NO_DEFAULT_CREDS;
    if (how->client) { sc.cCreds = 1; sc.paCred = (PCCERT_CONTEXT *)&how->client; }
    if (AcquireCredentialsHandleW(NULL, (SEC_WCHAR *)UNISP_NAME_W, SECPKG_CRED_OUTBOUND, NULL, &sc, NULL, NULL, &c->cred, &ts) != SEC_E_OK) {
        c->secure = WINHTTP_CALLBACK_STATUS_FLAG_SECURITY_CHANNEL_ERROR;
        return ERROR_WINHTTP_SECURE_FAILURE;
    }
    c->has_cred = TRUE;
    if ((e = handshake(c, host))) {
        if (e == ERROR_WINHTTP_SECURE_FAILURE) c->secure = WINHTTP_CALLBACK_STATUS_FLAG_SECURITY_CHANNEL_ERROR;
        return e;
    }
    if (QueryContextAttributesW(&c->ctx, SECPKG_ATTR_REMOTE_CERT_CONTEXT, (PVOID)&c->cert) != SEC_E_OK || !c->cert) {
        c->cert = NULL;
        c->secure = WINHTTP_CALLBACK_STATUS_FLAG_INVALID_CERT;
        return ERROR_WINHTTP_SECURE_FAILURE;
    }
    if ((c->secure = wrong_with(c->cert, host, how))) return ERROR_WINHTTP_SECURE_FAILURE;
    if (QueryContextAttributesW(&c->ctx, SECPKG_ATTR_STREAM_SIZES, &c->sz) != SEC_E_OK) return ERROR_WINHTTP_SECURE_FAILURE;
    c->tls = TRUE;
    return 0;
}

/* ---- reading ------------------------------------------------------------------- */
BOOL conn_unread(conn *c, const void *buf, DWORD n)
{
    if (!n) return TRUE;
    ws_free(c->back);
    c->back_at = 0;
    c->back_n = 0;
    if (!(c->back = ws_alloc(n))) return FALSE;
    vx_memcpy(c->back, buf, n);
    c->back_n = n;
    return TRUE;
}

DWORD conn_read(conn *c, void *buf, DWORD n, DWORD *got)
{
    SecBuffer b[4];
    SecBufferDesc d = { SECBUFFER_VERSION, 4, b };
    SECURITY_STATUS st;
    DWORD e, i, k;
    *got = 0;
    if (c->back_n) {
        k = min(n, c->back_n);
        vx_memcpy(buf, c->back + c->back_at, k);
        c->back_at += k;
        if (!(c->back_n -= k)) { ws_free(c->back); c->back = NULL; }
        *got = k;
        return 0;
    }
    if (c->eof) return 0;
    if (!c->tls) {
        e = raw_read(c, buf, n, got);
        if (!e && !*got) c->eof = TRUE;
        return e;
    }
    for (;;) {
        if (c->plain_n) {
            k = min(n, c->plain_n);
            vx_memcpy(buf, c->plain, k);
            c->plain += k;
            c->plain_n -= k;
            *got = k;
            return 0;
        }
        if (c->plain) {                                      /* taken: what lay behind it moves to the front */
            if (c->extra_n) ws_move(c->enc, c->extra, c->extra_n);
            c->enc_n = c->extra_n;
            c->plain = NULL;
            c->extra_n = 0;
        }
        st = SEC_E_INCOMPLETE_MESSAGE;
        if (c->enc_n) {
            b[0].BufferType = SECBUFFER_DATA; b[0].pvBuffer = c->enc; b[0].cbBuffer = c->enc_n;
            for (i = 1; i < 4; i++) { b[i].BufferType = SECBUFFER_EMPTY; b[i].pvBuffer = NULL; b[i].cbBuffer = 0; }
            st = DecryptMessage(&c->ctx, &d, 0, NULL);
        }
        if (st == SEC_E_INCOMPLETE_MESSAGE) {
            if ((e = fill(c, &k))) return e;
            if (!k) {                                        /* ended, with or without a goodbye: a frame cut off is noticed above */
                c->eof = TRUE;
                return 0;
            }
            continue;
        }
        if (st == SEC_I_CONTEXT_EXPIRED) { c->eof = TRUE; return 0; }
        /* a server that wants to begin anew in the middle (SEC_I_RENEGOTIATE) is not followed:
         * its certificate would have to be checked again, and TLS 1.3 did away with it */
        if (st != SEC_E_OK) return ERR_CONN;
        c->extra_n = 0;
        c->plain = c->enc;
        c->plain_n = 0;
        for (i = 1; i < 4; i++) {
            if (b[i].BufferType == SECBUFFER_DATA && b[i].cbBuffer) { c->plain = b[i].pvBuffer; c->plain_n = b[i].cbBuffer; }
            if (b[i].BufferType == SECBUFFER_EXTRA && b[i].cbBuffer) { c->extra = c->enc + c->enc_n - b[i].cbBuffer; c->extra_n = b[i].cbBuffer; }
        }
    }
}

/* ---- writing ------------------------------------------------------------------- */
DWORD conn_front(const conn *c) { return c->tls ? c->sz.cbHeader : 0; }
DWORD conn_piece(const conn *c) { return c->tls ? min(c->sz.cbMaximumMessage, 0x4000) : 0x4000; }
DWORD conn_room(const conn *c) { return conn_piece(c) + (c->tls ? c->sz.cbHeader + c->sz.cbTrailer : 0); }

DWORD conn_seal(conn *c, BYTE *out, DWORD n, DWORD *len)
{
    SecBuffer b[4];
    SecBufferDesc d = { SECBUFFER_VERSION, 4, b };
    *len = n;
    if (!c->tls) return 0;
    b[0].BufferType = SECBUFFER_STREAM_HEADER; b[0].pvBuffer = out; b[0].cbBuffer = c->sz.cbHeader;
    b[1].BufferType = SECBUFFER_DATA; b[1].pvBuffer = out + c->sz.cbHeader; b[1].cbBuffer = n;
    b[2].BufferType = SECBUFFER_STREAM_TRAILER; b[2].pvBuffer = out + c->sz.cbHeader + n; b[2].cbBuffer = c->sz.cbTrailer;
    b[3].BufferType = SECBUFFER_EMPTY; b[3].pvBuffer = NULL; b[3].cbBuffer = 0;
    if (EncryptMessage(&c->ctx, 0, &d, 0) != SEC_E_OK) return ERR_CONN;
    /* (the trailer can be shorter than the room for it) */
    *len = b[0].cbBuffer + b[1].cbBuffer + b[2].cbBuffer;
    return 0;
}

DWORD conn_write(conn *c, const void *p, DWORD n)
{
    BYTE *out = ws_alloc(conn_room(c));
    DWORD e = 0, k, len;
    if (!out) return ERROR_NOT_ENOUGH_MEMORY;
    while (n && !e) {
        k = min(n, conn_piece(c));
        vx_memcpy(out + conn_front(c), p, k);
        if (!(e = conn_seal(c, out, k, &len))) e = send_all(c, out, len);
        p = (const BYTE *)p + k;
        n -= k;
    }
    ws_free(out);
    return e;
}

void conn_bye(conn *c)
{
    if (c->tls && !conn_stopped(c)) {
        DWORD type = SCHANNEL_SHUTDOWN, attrs, sent;
        SecBuffer b = { sizeof(type), SECBUFFER_TOKEN, &type };
        SecBufferDesc d = { SECBUFFER_VERSION, 1, &b };
        TimeStamp ts;
        if (ApplyControlToken(&c->ctx, &d) == SEC_E_OK) {
            b.pvBuffer = NULL; b.cbBuffer = 0; b.BufferType = SECBUFFER_TOKEN;
            InitializeSecurityContextW(&c->cred, &c->ctx, NULL, ISC_WANT, 0, 0, NULL, 0, NULL, &d, &attrs, &ts);
            if (b.pvBuffer) { conn_try(c, b.pvBuffer, b.cbBuffer, &sent); FreeContextBuffer(b.pvBuffer); }
        }
    }
    if (c->s != INVALID_SOCKET) shutdown(c->s, SD_SEND);
}
#endif
