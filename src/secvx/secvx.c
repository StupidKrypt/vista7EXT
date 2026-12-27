/* secvx.dll - TLS 1.2 with modern cipher suites for the programs VistaExt runs.
 *
 * Vista's SChannel ends at TLS 1.0; with Microsoft's KB4019276 it has 1.2, but
 * none of the AES-GCM suites most servers ask for, and WinINet and WinHTTP do
 * not use it (REVIEW.md, tests/vm/tlstest.c). Downloads of Discord, Steam,
 * Spotify and many others then fail. Every user of SChannel - WinINet,
 * WinHTTP, .NET, the program itself - calls the SSPI functions of secur32.dll
 * (also by way of security.dll and InitSecurityInterface). vxload points those
 * here, in the programs VistaExt runs only.
 *
 * Answered here: outgoing TLS connections without a client certificate
 * (AcquireCredentialsHandle for SChannel, SECPKG_CRED_OUTBOUND, cCreds 0).
 * Everything else - NTLM, Kerberos, servers, client certificates - goes to
 * Windows unchanged: a handle made here is recognised by its first half.
 *
 * Windows 7, 8 and 8.1: their SChannel has TLS 1.2, but no ECDHE_RSA cipher
 * suite with AES-GCM (Microsoft Learn, "TLS Cipher Suites in Windows 7", "...
 * 8", "... 8.1"), and servers that accept only those refuse it: Steam's store
 * through WinHTTP ends with error 12175. Windows 7 also offers TLS 1.0 only to
 * a program that names no version. So there the outgoing connections are made
 * here as on Vista, and what goes to Windows passes newcred.c's translation
 * first (SCH_CREDENTIALS, ALPN). VX_SCHANNEL=1 (environment) or the program's
 * setting "No TLS shim" keeps Windows' own, with the translation only.
 *
 * A server that asks for the user's certificate: the program is told so as
 * SChannel does (SEC_I_INCOMPLETE_CREDENTIALS), before anything is sent. It asks
 * the user and begins again with a certificate, which goes to Windows, or calls
 * again with the same bytes and goes on without one.
 *
 * Microsoft Learn: "Creating a Secure Connection Using Schannel",
 * InitializeSecurityContext (Schannel), "Extra Buffers Returned by Schannel",
 * EncryptMessage and DecryptMessage (Schannel), QueryContextAttributes
 * (Schannel), SetContextAttributes (Schannel), SCHANNEL_CRED, SCH_CREDENTIALS. */
#include "secvx_int.h"
#include "newcred.h"

#if VX_OS >= 601
#define SEC_LIST "sspicli8.inc"
#else
#define SEC_LIST "secur32.inc"
#endif

/* ---- Windows' own functions, in the order of vxload's table (SEC_LIST) ---- */
#define SEC_FN(name, ret, params, args) typedef ret (WINAPI *name##_fn) params;
#include SEC_LIST
#undef SEC_FN
static struct {
#define SEC_FN(name, ret, params, args) name##_fn name;
#include SEC_LIST
#undef SEC_FN
} g_real;

/* ---- handles --------------------------------------------------------------- */
static const char g_cred_mark, g_ctx_mark;
typedef struct { DWORD flags, lowest; } cred;      /* lowest: BR_TLS.. */

static cred *my_cred(PCredHandle h) { return h && h->dwLower == (ULONG_PTR)&g_cred_mark ? (cred *)h->dwUpper : NULL; }
static tls *my_ctx(PCtxtHandle h) { return h && h->dwLower == (ULONG_PTR)&g_ctx_mark ? (tls *)h->dwUpper : NULL; }

/* buffers given to the program (ISC_REQ_ALLOCATE_MEMORY): FreeContextBuffer
 * must know them from Windows' own */
typedef struct given { struct given *next, **prev; ULONG_PTR pad[2]; } given;
static given *g_given;
static CRITICAL_SECTION g_cs;

static void *give(const void *p, DWORD n)
{
    given *g = HeapAlloc(GetProcessHeap(), 0, sizeof(*g) + n);
    if (!g) return NULL;
    vx_memcpy(g + 1, p, n);
    EnterCriticalSection(&g_cs);
    if ((g->next = g_given)) g->next->prev = &g->next;
    g->prev = &g_given;
    g_given = g;
    LeaveCriticalSection(&g_cs);
    return g + 1;
}

static BOOL take_back(void *p)
{
    given *g;
    EnterCriticalSection(&g_cs);
    for (g = g_given; g && (void *)(g + 1) != p; g = g->next) ;
    if (g) { *g->prev = g->next; if (g->next) g->next->prev = g->prev; }
    LeaveCriticalSection(&g_cs);
    if (g) HeapFree(GetProcessHeap(), 0, g);
    return g != NULL;
}

static SecBuffer *find(PSecBufferDesc d, DWORD type)
{
    DWORD i;
    for (i = 0; d && i < d->cBuffers; i++) if ((d->pBuffers[i].BufferType & ~SECBUFFER_ATTRMASK) == type) return &d->pBuffers[i];
    return NULL;
}

/* ---- credentials ----------------------------------------------------------- */
/* The newest version is always TLS 1.2, also when the program names older ones
 * only (it does not know better: Vista had none). The oldest is the program's:
 * one that asks for TLS 1.2 gets nothing less. */
static DWORD lowest(DWORD on)
{
    if (!on || on & (0x80 | 0x20 | 0x08)) return BR_TLS10;       /* SP_PROT_TLS1_0_CLIENT, SSL3, SSL2 */
    return on & 0x200 ? BR_TLS11 : BR_TLS12;
}

/* TRUE: these credentials are VistaExt's */
static BOOL acquire(const void *package, BOOL wide, ULONG use, void *auth, PCredHandle h, PTimeStamp life, SECURITY_STATUS *st)
{
    cred *c;
    DWORD flags = 0, low = BR_TLS10;
    if (vx_shim_off(VX_SHIM_NO_TLS)) return FALSE;
    if (!h || use != SECPKG_CRED_OUTBOUND || !is_schannel(package, wide)) return FALSE;
    if (auth) {
        const SCHANNEL_CRED *a = auth;
        const new_cred *b = auth;
        DWORD on = 0;
        if (a->dwVersion == SCHANNEL_CRED_VERSION) {
            if (a->cCreds) return FALSE;                  /* a client certificate: Windows has its key */
            flags = a->dwFlags;
            on = a->grbitEnabledProtocols;
        } else if (a->dwVersion == 5) {
            if (b->creds) return FALSE;
            flags = b->flags;
            if (b->tlss && b->tls) {
                on = ~b->tls->disabled & (0x80 | 0x200 | 0x800 | 0x2000);
                if (!on) { *st = SEC_E_ALGORITHM_MISMATCH; return TRUE; }          /* (every version forbidden is not "no choice") */
            }
        } else return FALSE;
        /* only versions VistaExt has not (TLS 1.3 only): Windows refuses them,
         * as it does on 7 and 8 (newcred.c), instead of a silent TLS 1.2 */
        if (on && !(on & (0x80 | 0x200 | 0x800 | 0x20 | 0x08))) return FALSE;
        low = lowest(on);
    }
    if (!(c = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*c)))) { *st = SEC_E_INSUFFICIENT_MEMORY; return TRUE; }
    c->flags = flags;
    c->lowest = low;
    h->dwLower = (ULONG_PTR)&g_cred_mark;
    h->dwUpper = (ULONG_PTR)c;
    if (life) { life->LowPart = 0xFFFFFFFF; life->HighPart = 0x7FFFFFFF; }
    *st = SEC_E_OK;
    return TRUE;
}

static SECURITY_STATUS WINAPI my_AcquireCredentialsHandleA(LPSTR who, LPSTR package, ULONG use, PVOID id, PVOID auth, SEC_GET_KEY_FN f, PVOID arg, PCredHandle h, PTimeStamp life)
{
    SECURITY_STATUS st;
    return acquire(package, FALSE, use, auth, h, life, &st) ? st : g_real.AcquireCredentialsHandleA(who, package, use, id, auth, f, arg, h, life);
}

static SECURITY_STATUS WINAPI my_AcquireCredentialsHandleW(LPWSTR who, LPWSTR package, ULONG use, PVOID id, PVOID auth, SEC_GET_KEY_FN f, PVOID arg, PCredHandle h, PTimeStamp life)
{
    SECURITY_STATUS st;
    return acquire(package, TRUE, use, auth, h, life, &st) ? st : g_real.AcquireCredentialsHandleW(who, package, use, id, auth, f, arg, h, life);
}

static SECURITY_STATUS WINAPI my_FreeCredentialsHandle(PCredHandle h)
{
    cred *c = my_cred(h);
    if (!c) return g_real.FreeCredentialsHandle(h);
    h->dwLower = h->dwUpper = 0;
    HeapFree(GetProcessHeap(), 0, c);
    return SEC_E_OK;
}

static SECURITY_STATUS cred_attr(ULONG attr, void *out)
{
    if (!out) return SEC_E_INVALID_TOKEN;
    switch (attr) {
    case SECPKG_ATTR_CIPHER_STRENGTHS: ((SecPkgCred_CipherStrengths *)out)->dwMinimumCipherStrength = 112;
                                       ((SecPkgCred_CipherStrengths *)out)->dwMaximumCipherStrength = 256; return SEC_E_OK;
    case SECPKG_ATTR_SUPPORTED_PROTOCOLS: ((SecPkgCred_SupportedProtocols *)out)->grbitProtocol = 0x80 | 0x200 | 0x800; return SEC_E_OK;
    }
    return SEC_E_UNSUPPORTED_FUNCTION;
}

static SECURITY_STATUS WINAPI my_QueryCredentialsAttributesA(PCredHandle h, ULONG attr, PVOID out)
{
    return my_cred(h) ? cred_attr(attr, out) : g_real.QueryCredentialsAttributesA(h, attr, out);
}

static SECURITY_STATUS WINAPI my_QueryCredentialsAttributesW(PCredHandle h, ULONG attr, PVOID out)
{
    return my_cred(h) ? cred_attr(attr, out) : g_real.QueryCredentialsAttributesW(h, attr, out);
}

/* ---- the handshake --------------------------------------------------------- */
/* what goes to the server, into the program's buffer or one of ours */
static SECURITY_STATUS put_token(PSecBufferDesc out, ULONG req, unsigned char *p, DWORD n)
{
    SecBuffer *b = find(out, SECBUFFER_TOKEN);
    if (!b) b = find(out, SECBUFFER_EMPTY);
    if (!b) return n ? SEC_E_INVALID_TOKEN : SEC_E_OK;
    b->BufferType = SECBUFFER_TOKEN;
    if (req & ISC_REQ_ALLOCATE_MEMORY) {
        b->pvBuffer = n ? give(p, n) : NULL;
        b->cbBuffer = b->pvBuffer ? n : 0;
        return n && !b->pvBuffer ? SEC_E_INSUFFICIENT_MEMORY : SEC_E_OK;
    }
    if (n > b->cbBuffer) { b->cbBuffer = n; return SEC_E_BUFFER_TOO_SMALL; }
    if (n) vx_memcpy(b->pvBuffer, p, n);
    b->cbBuffer = n;
    return SEC_E_OK;
}

static SECURITY_STATUS handshake(cred *c, PCtxtHandle h, const WCHAR *host, ULONG req, PSecBufferDesc in, PCtxtHandle nh, PSecBufferDesc out,
                                 ULONG *attr, PTimeStamp life)
{
    tls *t = my_ctx(h);
    unsigned char *p = NULL;
    DWORD n = 0, used = 0;
    SECURITY_STATUS st, st2;
    SecBuffer *tok = t ? find(in, SECBUFFER_TOKEN) : NULL, *rest;
    BOOL first = !t;
    if (first) {
        SecBuffer *alpn = find(in, SECBUFFER_APPLICATION_PROTOCOLS);
        const BYTE *ab = (alpn && alpn->pvBuffer && alpn->cbBuffer >= 10) ? (const BYTE *)alpn->pvBuffer : NULL;
        if (!nh) return SEC_E_INVALID_HANDLE;
        if (!(t = tls_new(host, c->lowest, c->flags,
                          (c->flags & SCH_CRED_MANUAL_CRED_VALIDATION) || (req & ISC_REQ_MANUAL_CRED_VALIDATION),
                          ab, ab ? alpn->cbBuffer : 0)))
            return SEC_E_INTERNAL_ERROR;
    }
    EnterCriticalSection(&t->cs);
    if (!first && req & ISC_REQ_MANUAL_CRED_VALIDATION) t->certs.manual = TRUE;
    if (t->closing) st = tls_close(t, &p, &n);
    else if (t->done) st = SEC_E_OK;                      /* (nothing more to agree on) */
    else if (!first && !tok && !t->held) st = SEC_E_INCOMPLETE_MESSAGE;
    else st = tls_handshake(t, (req & ISC_REQ_USE_SUPPLIED_CREDS) != 0, tok ? tok->pvBuffer : NULL, tok ? tok->cbBuffer : 0, &used, &p, &n);
    /* (the bytes come again after SEC_I_INCOMPLETE_CREDENTIALS: nothing is said of them) */
    if (tok && st != SEC_E_INCOMPLETE_MESSAGE && st != SEC_I_INCOMPLETE_CREDENTIALS && (rest = find(in, SECBUFFER_EMPTY))) {
        /* what belongs to the next message, or already to the text */
        if (st >= 0 && tok->cbBuffer > used) { rest->BufferType = SECBUFFER_EXTRA; rest->cbBuffer = tok->cbBuffer - used; rest->pvBuffer = (BYTE *)tok->pvBuffer + used; }
        else rest->cbBuffer = 0;
    }
    if (st >= 0) { st2 = put_token(out, req, p, n); if (st2) st = t->failed = st2; }
    LeaveCriticalSection(&t->cs);
    if (p) HeapFree(GetProcessHeap(), 0, p);
    if (first) {
        if (st < 0) { tls_free(t); return st; }
        nh->dwLower = (ULONG_PTR)&g_ctx_mark;
        nh->dwUpper = (ULONG_PTR)t;
    } else if (nh && nh != h) *nh = *h;
    /* (libcurl compares them with what it asked for and ends the connection where one is missing:
     * ISC_REQ_USE_SUPPLIED_CREDS, it goes without a client certificate; so it is here) */
    if (attr) *attr = req & (ISC_REQ_USE_SUPPLIED_CREDS | ISC_REQ_REPLAY_DETECT | ISC_REQ_SEQUENCE_DETECT | ISC_REQ_CONFIDENTIALITY | ISC_REQ_ALLOCATE_MEMORY | ISC_REQ_EXTENDED_ERROR |
                             ISC_REQ_STREAM | ISC_REQ_MANUAL_CRED_VALIDATION);
    if (life) { life->LowPart = 0xFFFFFFFF; life->HighPart = 0x7FFFFFFF; }
    return st;
}

static SECURITY_STATUS WINAPI my_InitializeSecurityContextW(PCredHandle c, PCtxtHandle h, LPWSTR host, ULONG req, ULONG r1, ULONG rep, PSecBufferDesc in,
                                                            ULONG r2, PCtxtHandle nh, PSecBufferDesc out, ULONG *attr, PTimeStamp life)
{
    if (my_ctx(h) || (my_cred(c) && !h)) return handshake(my_cred(c), h, host, req, in, nh, out, attr, life);
    if (my_cred(c)) return SEC_E_INVALID_HANDLE;
    return g_real.InitializeSecurityContextW(c, h, host, req, r1, rep, in, r2, nh, out, attr, life);
}

static SECURITY_STATUS WINAPI my_InitializeSecurityContextA(PCredHandle c, PCtxtHandle h, LPSTR host, ULONG req, ULONG r1, ULONG rep, PSecBufferDesc in,
                                                            ULONG r2, PCtxtHandle nh, PSecBufferDesc out, ULONG *attr, PTimeStamp life)
{
    WCHAR w[260], *dyn = NULL;
    const WCHAR *use_host = NULL;
    SECURITY_STATUS st;
    if (my_ctx(h) || (my_cred(c) && !h)) {
        if (host && host[0]) {
            if (MultiByteToWideChar(CP_ACP, 0, host, -1, w, 260)) use_host = w;
            else {
                int need = MultiByteToWideChar(CP_ACP, 0, host, -1, NULL, 0);
                if (need <= 0 || !(dyn = HeapAlloc(GetProcessHeap(), 0, (SIZE_T)need * sizeof(WCHAR))) ||
                    !MultiByteToWideChar(CP_ACP, 0, host, -1, dyn, need)) {
                    if (dyn) HeapFree(GetProcessHeap(), 0, dyn);
                    return SEC_E_INVALID_TOKEN;
                }
                use_host = dyn;
            }
        }
        st = handshake(my_cred(c), h, use_host ? use_host : L"", req, in, nh, out, attr, life);
        if (dyn) HeapFree(GetProcessHeap(), 0, dyn);
        return st;
    }
    if (my_cred(c)) return SEC_E_INVALID_HANDLE;
    return g_real.InitializeSecurityContextA(c, h, host, req, r1, rep, in, r2, nh, out, attr, life);
}

static SECURITY_STATUS WINAPI my_DeleteSecurityContext(PCtxtHandle h)
{
    tls *t = my_ctx(h);
    if (!t) return g_real.DeleteSecurityContext(h);
    h->dwLower = h->dwUpper = 0;
    EnterCriticalSection(&t->cs);
    LeaveCriticalSection(&t->cs);
    tls_free(t);
    return SEC_E_OK;
}

static SECURITY_STATUS WINAPI my_ApplyControlToken(PCtxtHandle h, PSecBufferDesc in)
{
    tls *t = my_ctx(h);
    SecBuffer *b;
    if (!t) return g_real.ApplyControlToken(h, in);
    if (!(b = find(in, SECBUFFER_TOKEN)) || b->cbBuffer < sizeof(DWORD) || !b->pvBuffer) return SEC_E_INVALID_TOKEN;
    EnterCriticalSection(&t->cs);
    if (*(DWORD *)b->pvBuffer == SCHANNEL_SHUTDOWN) t->closing = TRUE;      /* the next InitializeSecurityContext gives the message */
    LeaveCriticalSection(&t->cs);
    return SEC_E_OK;                                      /* (alerts and session settings: nothing to do) */
}

static SECURITY_STATUS WINAPI my_FreeContextBuffer(PVOID p)
{
    return take_back(p) ? SEC_E_OK : g_real.FreeContextBuffer(p);
}

/* ---- the text -------------------------------------------------------------- */
static SECURITY_STATUS WINAPI my_EncryptMessage(PCtxtHandle h, ULONG qop, PSecBufferDesc d, ULONG seq)
{
    tls *t = my_ctx(h);
    SecBuffer *a, *b, *c;
    SECURITY_STATUS st;
    if (!t) return g_real.EncryptMessage(h, qop, d, seq);
    a = find(d, SECBUFFER_STREAM_HEADER); b = find(d, SECBUFFER_DATA); c = find(d, SECBUFFER_STREAM_TRAILER);
    /* the older way, WinHTTP's and WinINet's on Vista: a "token" before the text and one after it */
    if (b && !a && b > d->pBuffers && (b[-1].BufferType & ~SECBUFFER_ATTRMASK) == SECBUFFER_TOKEN) a = b - 1;
    if (b && !c && b + 1 < d->pBuffers + d->cBuffers && (b[1].BufferType & ~SECBUFFER_ATTRMASK) == SECBUFFER_TOKEN) c = b + 1;
    if (!a || !b || !c) return SEC_E_INVALID_TOKEN;
    EnterCriticalSection(&t->cs);
    if (a->cbBuffer < t->header || c->cbBuffer < t->trailer) {
        LeaveCriticalSection(&t->cs);
        return SEC_E_BUFFER_TOO_SMALL;
    }
    st = tls_encrypt(t, a, b, c);
    LeaveCriticalSection(&t->cs);
    return st;
}

static SECURITY_STATUS WINAPI my_DecryptMessage(PCtxtHandle h, PSecBufferDesc d, ULONG seq, PULONG qop)
{
    tls *t = my_ctx(h);
    SecBuffer *b, *e;
    unsigned char *rec, *plain;
    DWORD n, reclen = 0, len = 0;
    SECURITY_STATUS st;
    if (!t) return g_real.DecryptMessage(h, d, seq, qop);
    if (!(b = find(d, SECBUFFER_DATA)) || d->cBuffers < 4) return SEC_E_INVALID_TOKEN;
    rec = b->pvBuffer; n = b->cbBuffer;
    EnterCriticalSection(&t->cs);
    st = tls_decrypt(t, rec, n, &reclen, &plain, &len);
    LeaveCriticalSection(&t->cs);
    if (st == SEC_E_INCOMPLETE_MESSAGE) {
        /* (also when not even the record's header is there: WinINet reads on by this number) */
        if ((e = find(d, SECBUFFER_EMPTY))) {
            e->BufferType = SECBUFFER_MISSING;
            e->cbBuffer = n < 5 ? 5 - n : 5 + ((DWORD)rec[3] << 8 | rec[4]) - n;
        }
        return st;
    }
    if (st < 0) return st;
    if (qop) *qop = 0;
    if ((DWORD)(plain - rec) > reclen) plain = rec + reclen;             /* (a short alert) */
    b->BufferType = SECBUFFER_STREAM_HEADER; b->cbBuffer = (DWORD)(plain - rec);
    if ((e = find(d, SECBUFFER_EMPTY))) { e->BufferType = SECBUFFER_DATA; e->pvBuffer = plain; e->cbBuffer = len; }
    if ((e = find(d, SECBUFFER_EMPTY))) { e->BufferType = SECBUFFER_STREAM_TRAILER; e->pvBuffer = plain + len; e->cbBuffer = reclen - (DWORD)(plain - rec) - len; }
    if (n > reclen && (e = find(d, SECBUFFER_EMPTY))) { e->BufferType = SECBUFFER_EXTRA; e->pvBuffer = rec + reclen; e->cbBuffer = n - reclen; }
    return st;
}

static SECURITY_STATUS WINAPI my_SealMessage(PCtxtHandle h, ULONG qop, PSecBufferDesc d, ULONG seq)
{
    return my_ctx(h) ? my_EncryptMessage(h, qop, d, seq) : g_real.SealMessage(h, qop, d, seq);
}

static SECURITY_STATUS WINAPI my_UnsealMessage(PCtxtHandle h, PSecBufferDesc d, ULONG seq, PULONG qop)
{
    return my_ctx(h) ? my_DecryptMessage(h, d, seq, qop) : g_real.UnsealMessage(h, d, seq, qop);
}

/* ---- questions about a connection ------------------------------------------ */
static SECURITY_STATUS ctx_attr(tls *t, ULONG attr, void *out)
{
    if (!out) return SEC_E_INVALID_TOKEN;
    /* SECPKG_ATTR_REMOTE_CERT_CHAIN (0x67): Windows 8's WinHTTP (webio.dll)
     * asks for it first, and for REMOTE_CERT_CONTEXT when the answer is
     * SEC_E_UNSUPPORTED_FUNCTION (read from its code) - also before the
     * handshake is done */
    if (attr == 0x67) return SEC_E_UNSUPPORTED_FUNCTION;
    if (attr == SECPKG_ATTR_REMOTE_CERT_CONTEXT) {        /* (also asked while the handshake goes on) */
        if (!t->certs.leaf) return SEC_E_INVALID_HANDLE;
        *(PCCERT_CONTEXT *)out = CertDuplicateCertificateContext(t->certs.leaf);
        return SEC_E_OK;
    }
    if (attr == SECPKG_ATTR_ISSUER_LIST_EX && t->asked) { /* whose certificates the server takes (WinINet asks before it asks its program for one) */
        SecPkgContext_IssuerListInfoEx *l = out;
        DWORD n = tls_issuers(t, NULL, NULL);
        BYTE *p, *q;
        l->aIssuers = NULL;
        l->cIssuers = 0;
        if (!n) return SEC_E_OK;
        if (!(p = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n))) return SEC_E_INSUFFICIENT_MEMORY;
        if ((q = give(p, n))) { tls_issuers(t, q, q); l->aIssuers = (PCERT_NAME_BLOB)q; l->cIssuers = t->names_n; }
        HeapFree(GetProcessHeap(), 0, p);
        return q ? SEC_E_OK : SEC_E_INSUFFICIENT_MEMORY;
    }
    if (!t->done) return SEC_E_INVALID_HANDLE;
    switch (attr) {
    case SECPKG_ATTR_STREAM_SIZES: {
        SecPkgContext_StreamSizes *s = out;
        s->cbHeader = t->header; s->cbTrailer = t->trailer; s->cbMaximumMessage = t->most; s->cBuffers = 4; s->cbBlockSize = 1;
        return SEC_E_OK; }
    case SECPKG_ATTR_SIZES: {
        SecPkgContext_Sizes *s = out;
        s->cbMaxToken = 16384 + 1024; s->cbMaxSignature = 0; s->cbBlockSize = 1; s->cbSecurityTrailer = t->header + t->trailer;
        return SEC_E_OK; }
    case SECPKG_ATTR_CONNECTION_INFO: tls_info(t, out); return SEC_E_OK;
    case SECPKG_ATTR_CIPHER_INFO: tls_cipher(t, out); return SEC_E_OK;
    case SECPKG_ATTR_LOCAL_CERT_CONTEXT: *(PCCERT_CONTEXT *)out = NULL; return SEC_E_NO_CREDENTIALS;
    case SECPKG_ATTR_LIFESPAN: {
        SecPkgContext_Lifespan *l = out;
        l->tsStart.LowPart = 0; l->tsStart.HighPart = 0; l->tsExpiry.LowPart = 0xFFFFFFFF; l->tsExpiry.HighPart = 0x7FFFFFFF;
        return SEC_E_OK; }
    case 26: {                                            /* SECPKG_ATTR_ENDPOINT_BINDINGS (RFC 5929 tls-server-end-point) */
        SecPkgContext_Bindings *b = out;
        static const char prefix[] = "tls-server-end-point:";
        const char *oid;
        BYTE digest[64];
        DWORD dlen = 32, total;
        BYTE *buf;
        SEC_CHANNEL_BINDINGS *cb;
        if (!t->certs.leaf) return SEC_E_UNSUPPORTED_FUNCTION;
        oid = t->certs.leaf->pCertInfo->SignatureAlgorithm.pszObjId;
        if (oid && (!vx_strcmp(oid, "1.2.840.113549.1.1.12") || !vx_strcmp(oid, "1.2.840.10045.4.3.3"))) {
            br_sha384_context sc;
            br_sha384_init(&sc);
            br_sha384_update(&sc, t->certs.leaf->pbCertEncoded, t->certs.leaf->cbCertEncoded);
            br_sha384_out(&sc, digest);
            dlen = 48;
        } else if (oid && (!vx_strcmp(oid, "1.2.840.113549.1.1.13") || !vx_strcmp(oid, "1.2.840.10045.4.3.4"))) {
            br_sha512_context sc;
            br_sha512_init(&sc);
            br_sha512_update(&sc, t->certs.leaf->pbCertEncoded, t->certs.leaf->cbCertEncoded);
            br_sha512_out(&sc, digest);
            dlen = 64;
        } else {
            br_sha256_context sc;
            br_sha256_init(&sc);
            br_sha256_update(&sc, t->certs.leaf->pbCertEncoded, t->certs.leaf->cbCertEncoded);
            br_sha256_out(&sc, digest);
            dlen = 32;
        }
        total = sizeof(*cb) + 21 + dlen;
        if (!(buf = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, total))) return SEC_E_INSUFFICIENT_MEMORY;
        cb = (SEC_CHANNEL_BINDINGS *)buf;
        cb->cbApplicationDataLength = 21 + dlen;
        cb->dwApplicationDataOffset = sizeof(*cb);
        vx_memcpy(buf + sizeof(*cb), prefix, 21);
        vx_memcpy(buf + sizeof(*cb) + 21, digest, dlen);
        b->Bindings = give(buf, total);
        HeapFree(GetProcessHeap(), 0, buf);
        if (!b->Bindings) return SEC_E_INSUFFICIENT_MEMORY;
        b->BindingsLength = total;
        return SEC_E_OK; }
    case 35: {                                            /* SECPKG_ATTR_APPLICATION_PROTOCOL */
        alpn_answer *a = out;
        const char *sel = br_ssl_engine_get_selected_protocol(&t->cc.eng);      /* (this handshake's answer, also of a continued one: RFC 7301) */
        vx_memset(a, 0, sizeof(*a));
        if (sel && sel[0]) {
            SIZE_T sl = vx_strlen(sel);
            if (sl <= 255) {
                a->status = 1;                            /* SecApplicationProtocolNegotiationStatus_Success */
                a->extension = 2;                         /* SecApplicationProtocolNegotiationExt_ALPN */
                a->size = (BYTE)sl;
                vx_memcpy(a->id, sel, sl);
            }
        }
        return SEC_E_OK; }
    }
    return SEC_E_UNSUPPORTED_FUNCTION;
}

static SECURITY_STATUS WINAPI my_QueryContextAttributesA(PCtxtHandle h, ULONG attr, PVOID out)
{
    tls *t = my_ctx(h);
    SECURITY_STATUS st;
    if (!t) return g_real.QueryContextAttributesA(h, attr, out);
    EnterCriticalSection(&t->cs);
    st = ctx_attr(t, attr, out);
    LeaveCriticalSection(&t->cs);
    return st;
}

static SECURITY_STATUS WINAPI my_QueryContextAttributesW(PCtxtHandle h, ULONG attr, PVOID out)
{
    tls *t = my_ctx(h);
    SECURITY_STATUS st;
    if (!t) return g_real.QueryContextAttributesW(h, attr, out);
    EnterCriticalSection(&t->cs);
    st = ctx_attr(t, attr, out);
    LeaveCriticalSection(&t->cs);
    return st;
}

#if VX_OS >= 601
/* Windows 8's WinINet sets two things on each TLS connection: a window for
 * questions to the user (SECPKG_ATTR_UI_INFO, 0x68 in the SDK's sspi.h) and whether to send data
 * before the handshake ends (SECPKG_ATTR_EARLY_START, 0x69; Microsoft Learn,
 * SetContextAttributes (Schannel)). Neither changes a connection made here:
 * it asks the user nothing and never starts early. */
static SECURITY_STATUS set_attr(ULONG attr)
{
    return attr == 0x68 || attr == 0x69 ? SEC_E_OK : SEC_E_UNSUPPORTED_FUNCTION;
}

static SECURITY_STATUS WINAPI my_SetContextAttributesA(PCtxtHandle h, ULONG attr, PVOID p, ULONG n)
{
    return my_ctx(h) ? set_attr(attr) : g_real.SetContextAttributesA(h, attr, p, n);
}

static SECURITY_STATUS WINAPI my_SetContextAttributesW(PCtxtHandle h, ULONG attr, PVOID p, ULONG n)
{
    return my_ctx(h) ? set_attr(attr) : g_real.SetContextAttributesW(h, attr, p, n);
}
#define SWAP_SET(AW) if (t.SetContextAttributes##AW) t.SetContextAttributes##AW = my_SetContextAttributes##AW
#else
#define SWAP_SET(AW) (void)0
#endif

/* ---- the table of functions (WinINet, WinHTTP) ----------------------------- */
#define SWAP(f) t.f = my_##f
#define SWAP_AW(x, AW) t.AcquireCredentialsHandle##AW = (void *)my_AcquireCredentialsHandle##AW; t.InitializeSecurityContext##AW = my_InitializeSecurityContext##AW; \
    t.QueryContextAttributes##AW = my_QueryContextAttributes##AW; t.QueryCredentialsAttributes##AW = my_QueryCredentialsAttributes##AW; \
    SWAP(FreeCredentialsHandle); SWAP(DeleteSecurityContext); SWAP(ApplyControlToken); SWAP(FreeContextBuffer); SWAP(EncryptMessage); SWAP(DecryptMessage); \
    if (t.Reserved3) t.Reserved3 = my_SealMessage; if (t.Reserved4) t.Reserved4 = my_UnsealMessage; SWAP_SET(AW)
static PSecurityFunctionTableA WINAPI my_InitSecurityInterfaceA(void)
{
    static SecurityFunctionTableA t;
    static volatile LONG ready;
    PSecurityFunctionTableA r = g_real.InitSecurityInterfaceA();
    if (!r) return NULL;
    EnterCriticalSection(&g_cs);
    if (!ready) { t = *r; SWAP_AW(0, A); ready = 1; }
    LeaveCriticalSection(&g_cs);
    return &t;
}

static PSecurityFunctionTableW WINAPI my_InitSecurityInterfaceW(void)
{
    static SecurityFunctionTableW t;
    static volatile LONG ready;
    PSecurityFunctionTableW r = g_real.InitSecurityInterfaceW();
    if (!r) return NULL;
    EnterCriticalSection(&g_cs);
    if (!ready) { t = *r; SWAP_AW(0, W); ready = 1; }
    LeaveCriticalSection(&g_cs);
    return &t;
}

/* ---- Windows 7 and later: Windows' own behind newcred.c ---------------------- */
#if VX_OS >= 601
void newcred_attach(void);
const void *const *newcred_init(void *const *real);
enum {
#define SEC_FN(name, ret, params, args) MY_##name,
#include SEC_LIST
#undef SEC_FN
    MY_COUNT
};

/* 7, 8 and 8.1 (Windows 10 has the suites itself), unless VX_SCHANNEL is set */
static BOOL own_tls(void)
{
    DWORD major, minor;
    WCHAR v[4];
    vx_real_version(&major, &minor);
    return major == 6 && !GetEnvironmentVariableW(L"VX_SCHANNEL", v, 4) && !vx_shim_off(VX_SHIM_NO_TLS);
}

/* (under g_cs) what g_real calls for Windows' own: newcred.c's functions
 * where it has one, so that what goes to Windows is said the way it knows */
static void behind_newcred(void *const *real)
{
    void *pick[] = {
#define SEC_FN(name, ret, params, args) real[MY_##name],
#include "sspicli.inc"
#undef SEC_FN
    };
    const void *const *nc = newcred_init(pick);
    unsigned k = 0;
#define SEC_FN(name, ret, params, args) vx_memcpy(&g_real.name, &nc[k++], sizeof(void *));
#include "sspicli.inc"
#undef SEC_FN
}
#endif

/* ---- vxload asks for the functions ----------------------------------------- */
VX_EXPORT const void *const *WINAPI VxSecInit(void *const *real);
VX_EXPORT const void *const *WINAPI VxSecInit(void *const *real)
{
    static const void *const mine[] = {
#define SEC_FN(name, ret, params, args) (const void *)my_##name,
#include SEC_LIST
#undef SEC_FN
    };
#if VX_OS >= 601
    static const void *windows[MY_COUNT];                 /* Windows' own, translated */
    BOOL own = own_tls();
#endif
    vx_pin(real[0]);                  /* Windows' DLL stays from now on: a program can load, use and drop it again and again */
    EnterCriticalSection(&g_cs);
    vx_memcpy(&g_real, real, sizeof(g_real));
#if VX_OS >= 601
    behind_newcred(real);
    if (!own) vx_memcpy(windows, &g_real, sizeof(windows));
#endif
    LeaveCriticalSection(&g_cs);
#if VX_OS >= 601
    VX_TRACE(own ? "TLS: VistaExt's own" : "TLS: Windows' own");
    if (!own) return windows;
#endif
    return mine;
}

BOOL WINAPI DllMainCRTStartup(HINSTANCE inst, DWORD reason, LPVOID reserved)
{
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(inst);
        InitializeCriticalSection(&g_cs);
#if VX_OS >= 601
        newcred_attach();
#endif
        vx_pin((void *)DllMainCRTStartup);                /* its functions are in others' tables */
    }
    return TRUE;
}
