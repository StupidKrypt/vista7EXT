/* tlslocal - both ends of a TLS connection in one program, without a network.
 * The server is Windows' own SChannel with a certificate made here for
 * "vx.test"; the client is what the program gets: Windows' own as well, or
 * secvx.dll for a program VistaExt runs on Vista.
 *   tlslocal [/secvx]     /secvx: it must be secvx.dll
 * Exit code: the number of failures. */
#define SECURITY_WIN32
#include "../../src/common/vx.h"
#include "../../src/common/console.h"
#include <sspi.h>
#include <schannel.h>
#include <wincrypt.h>
#include "../../src/secvx/newcred.h"

static int g_bad;
static void check(const WCHAR *what, BOOL ok, DWORD code)
{
    con_print(L"  %s: %s (0x%08X)\r\n", ok ? L"ok  " : L"FAIL", what, code);
    if (!ok) g_bad++;
}

static PCCERT_CONTEXT make_cert(HCRYPTPROV *prov)
{
    static const WCHAR box[] = L"VistaExt tlslocal";
    BYTE name[128];
    DWORD n = sizeof(name);
    CERT_NAME_BLOB nb;
    CRYPT_KEY_PROV_INFO ki;
    CRYPT_ALGORITHM_IDENTIFIER alg;
    HCRYPTKEY key;
    PCCERT_CONTEXT c;
    CryptAcquireContextW(prov, box, MS_ENH_RSA_AES_PROV_W, PROV_RSA_AES, CRYPT_DELETEKEYSET | CRYPT_MACHINE_KEYSET);
    if (!CryptAcquireContextW(prov, box, MS_ENH_RSA_AES_PROV_W, PROV_RSA_AES, CRYPT_NEWKEYSET | CRYPT_MACHINE_KEYSET)) return NULL;
    if (!CryptGenKey(*prov, AT_KEYEXCHANGE, (2048 << 16) | CRYPT_EXPORTABLE, &key)) return NULL;
    CryptDestroyKey(key);
    if (!CertStrToNameW(X509_ASN_ENCODING, L"CN=vx.test", CERT_X500_NAME_STR, NULL, name, &n, NULL)) return NULL;
    nb.cbData = n; nb.pbData = name;
    vx_memset(&ki, 0, sizeof(ki));
    ki.pwszContainerName = (LPWSTR)box; ki.pwszProvName = (LPWSTR)MS_ENH_RSA_AES_PROV_W; ki.dwProvType = PROV_RSA_AES;
    ki.dwFlags = CRYPT_MACHINE_KEYSET; ki.dwKeySpec = AT_KEYEXCHANGE;
    vx_memset(&alg, 0, sizeof(alg));
    alg.pszObjId = (LPSTR)szOID_RSA_SHA1RSA;
    c = CertCreateSelfSignCertificate(0, &nb, 0, &ki, &alg, NULL, NULL, NULL);
    return c;
}

typedef struct { CredHandle cred; CtxtHandle ctx; BOOL have, done; BYTE in[70000]; DWORD n; SECURITY_STATUS st; } side;

/* one step of one side; what it says is put into the other's input */
static BOOL g_offer;
static void step(side *me, side *other, BOOL server, DWORD req)
{
    SecBuffer ib[2], ob[1];
    SecBufferDesc id = { SECBUFFER_VERSION, 2, ib }, od = { SECBUFFER_VERSION, 1, ob };
    ULONG attr;
    TimeStamp ts;
    /* SEC_APPLICATION_PROTOCOLS: one list of 11 bytes, ALPN, "http/1.1" */
    static BYTE alpn[] = { 15, 0, 0, 0, 2, 0, 0, 0, 9, 0, 8, 'h', 't', 't', 'p', '/', '1', '.', '1' };
    SecBuffer pb = { sizeof(alpn), 18 /* SECBUFFER_APPLICATION_PROTOCOLS */, alpn };
    SecBufferDesc offer = { SECBUFFER_VERSION, 1, &pb };
    ib[0].BufferType = SECBUFFER_TOKEN; ib[0].pvBuffer = me->in; ib[0].cbBuffer = me->n;
    ib[1].BufferType = SECBUFFER_EMPTY; ib[1].pvBuffer = NULL; ib[1].cbBuffer = 0;
    ob[0].BufferType = SECBUFFER_TOKEN; ob[0].pvBuffer = NULL; ob[0].cbBuffer = 0;
    if (server) me->st = AcceptSecurityContext(&me->cred, me->have ? &me->ctx : NULL, &id, ASC_REQ_ALLOCATE_MEMORY | ASC_REQ_STREAM | ASC_REQ_CONFIDENTIALITY,
                                               0, me->have ? NULL : &me->ctx, &od, &attr, &ts);
    else me->st = InitializeSecurityContextW(&me->cred, me->have ? &me->ctx : NULL, (LPWSTR)L"vx.test", ISC_REQ_ALLOCATE_MEMORY | ISC_REQ_STREAM | ISC_REQ_CONFIDENTIALITY | req,
                                             0, 0, me->have ? &id : g_offer ? &offer : NULL, 0, me->have ? NULL : &me->ctx, &od, &attr, &ts);
    if (me->st == SEC_E_INCOMPLETE_MESSAGE) return;
    if (me->st >= 0) me->have = TRUE;
    if (me->st >= 0 && ib[1].BufferType == SECBUFFER_EXTRA) { memmove(me->in, me->in + me->n - ib[1].cbBuffer, ib[1].cbBuffer); me->n = ib[1].cbBuffer; }
    else me->n = 0;
    if (ob[0].pvBuffer) {
        if (other->n + ob[0].cbBuffer <= sizeof(other->in)) { vx_memcpy(other->in + other->n, ob[0].pvBuffer, ob[0].cbBuffer); other->n += ob[0].cbBuffer; }
        FreeContextBuffer(ob[0].pvBuffer);
    }
    if (me->st == SEC_E_OK) me->done = TRUE;
}

static SECURITY_STATUS shake(side *c, side *s, DWORD req)
{
    int i;
    for (i = 0; i < 30 && !(c->done && s->done); i++) {
        if (!c->done && (c->n || !c->have)) { step(c, s, FALSE, req); if (c->st < 0 && c->st != SEC_E_INCOMPLETE_MESSAGE) return c->st; }
        if (!s->done && s->n) { step(s, c, TRUE, 0); if (s->st < 0 && s->st != SEC_E_INCOMPLETE_MESSAGE) return s->st; }
    }
    return c->done && s->done ? SEC_E_OK : SEC_E_INTERNAL_ERROR;
}

/* n bytes from a to b; FALSE: they did not arrive as they were */
static BOOL send_text(side *a, side *b, DWORD n, BOOL old_way)
{
    static BYTE rec[40000], got[20000];
    SecPkgContext_StreamSizes z;
    SecBuffer x[4];
    SecBufferDesc d = { SECBUFFER_VERSION, 4, x };
    DWORD i, g = 0;
    SECURITY_STATUS st = QueryContextAttributesW(&a->ctx, SECPKG_ATTR_STREAM_SIZES, &z);
    if (st || n > z.cbMaximumMessage) { con_print(L"  sizes: 0x%08X\r\n", st); return FALSE; }
    for (i = 0; i < n; i++) rec[z.cbHeader + i] = (BYTE)(i * 7 + (i >> 8) + n);
    x[0].BufferType = old_way ? SECBUFFER_TOKEN : SECBUFFER_STREAM_HEADER; x[0].pvBuffer = rec; x[0].cbBuffer = z.cbHeader;
    x[1].BufferType = SECBUFFER_DATA; x[1].pvBuffer = rec + z.cbHeader; x[1].cbBuffer = n;
    x[2].BufferType = old_way ? SECBUFFER_TOKEN : SECBUFFER_STREAM_TRAILER; x[2].pvBuffer = rec + z.cbHeader + n; x[2].cbBuffer = z.cbTrailer;
    x[3].BufferType = SECBUFFER_EMPTY; x[3].pvBuffer = NULL; x[3].cbBuffer = 0;
    if (old_way) d.cBuffers = 3;
    if ((st = EncryptMessage(&a->ctx, 0, &d, 0))) { con_print(L"  EncryptMessage(%u): 0x%08X\r\n", n, st); return FALSE; }
    i = x[0].cbBuffer + x[1].cbBuffer + x[2].cbBuffer;
    vx_memcpy(b->in + b->n, rec, i);
    b->n += i;
    while (b->n) {
        BOOL part = !g && b->n == 5u + (b->in[3] << 8 | b->in[4]);       /* one record: first without its last byte */
        /* the first bytes of a record only: how much more there must be (WinINet reads on by that:
         * without it, long downloads broke off wherever a block ended inside a record's header) */
        if (part) {
            static const DWORD have[] = { 1, 2, 4, 5, 6 };
            DWORD k, want, says;
            for (k = 0; k < sizeof(have) / sizeof(have[0]); k++) {
                x[0].BufferType = SECBUFFER_DATA; x[0].pvBuffer = b->in; x[0].cbBuffer = have[k];
                for (i = 1; i < 4; i++) { x[i].BufferType = SECBUFFER_EMPTY; x[i].pvBuffer = NULL; x[i].cbBuffer = 0; }
                d.cBuffers = 4;
                st = DecryptMessage(&b->ctx, &d, 0, NULL);
                want = b->n - have[k];                     /* (Windows 7 names less: up to the 21 bytes a record has at least) */
                for (says = 0, i = 0; i < 4; i++) if (x[i].BufferType == SECBUFFER_MISSING) says = x[i].cbBuffer;
                if (n == 1 && !old_way) con_print(L"  info: %u bytes of a record of %u: %u missing\r\n", have[k], b->n, says);
                if (st == SEC_E_INCOMPLETE_MESSAGE && says && says <= want) continue;
                con_print(L"  %u bytes of a record: 0x%08X, %u missing (it is %u)\r\n", have[k], st, says, want);
                return FALSE;
            }
        }
        for (;;) {
            x[0].BufferType = SECBUFFER_DATA; x[0].pvBuffer = b->in; x[0].cbBuffer = b->n - part;
            for (i = 1; i < 4; i++) { x[i].BufferType = SECBUFFER_EMPTY; x[i].pvBuffer = NULL; x[i].cbBuffer = 0; }
            d.cBuffers = 4;
            st = DecryptMessage(&b->ctx, &d, 0, NULL);
            if (!part) break;
            if (st != SEC_E_INCOMPLETE_MESSAGE) { con_print(L"  a part of a record: 0x%08X\r\n", st); return FALSE; }
            part = FALSE;
        }
        if (st) { con_print(L"  DecryptMessage(%u): 0x%08X\r\n", n, st); return FALSE; }
        for (i = 0; i < 4; i++) if (x[i].BufferType == SECBUFFER_DATA && g + x[i].cbBuffer <= sizeof(got)) { vx_memcpy(got + g, x[i].pvBuffer, x[i].cbBuffer); g += x[i].cbBuffer; }
        for (i = 0; i < 4 && x[i].BufferType != SECBUFFER_EXTRA; i++) ;
        if (i < 4) { DWORD e = x[i].cbBuffer; memmove(b->in, b->in + b->n - e, e); b->n = e; } else b->n = 0;
    }
    if (g != n) { con_print(L"  %u bytes sent, %u arrived\r\n", n, g); return FALSE; }
    for (i = 0; i < n; i++) if (got[i] != (BYTE)(i * 7 + (i >> 8) + n)) { con_print(L"  byte %u of %u is wrong\r\n", i, n); return FALSE; }
    return TRUE;
}

/* the Windows 10 way: SCH_CREDENTIALS, ALPN (src/secvx/newcred.h) */
static void new_way(side *c, side *s)
{
    new_cred nc;
    new_tls nt;
    alpn_answer a;
    SECURITY_STATUS st;
    SecPkgContext_ConnectionInfo ci;
    vx_memset(&nc, 0, sizeof(nc));
    vx_memset(&nt, 0, sizeof(nt));
    nc.version = 5; nc.flags = SCH_CRED_NO_DEFAULT_CREDS | SCH_CRED_MANUAL_CRED_VALIDATION; nc.tlss = 1; nc.tls = &nt;
    nt.disabled = 0x80000000u;
    FreeCredentialsHandle(&c->cred);
    st = AcquireCredentialsHandleW(NULL, (LPWSTR)UNISP_NAME_W, SECPKG_CRED_OUTBOUND, NULL, &nc, NULL, NULL, &c->cred, NULL);
    check(L"client credentials the Windows 10 way (SCH_CREDENTIALS)", !st, st);
    if (st) return;
    g_offer = TRUE;
    st = shake(c, s, ISC_REQ_MANUAL_CRED_VALIDATION);
    g_offer = FALSE;
    check(L"a connection with them, with ALPN offered", !st, st);
    if (st) return;
    vx_memset(&a, 0xFF, sizeof(a));
    st = QueryContextAttributesW(&c->ctx, 35 /* SECPKG_ATTR_APPLICATION_PROTOCOL */, &a);
    check(L"... no protocol was agreed on, and it says so", !st && !a.status && !a.size, st);
    st = QueryContextAttributesW(&c->ctx, SECPKG_ATTR_CONNECTION_INFO, &ci);
    check(L"... other questions still work", !st, st);
    check(L"... text arrives", send_text(c, s, 1400, FALSE) && send_text(s, c, 1400, FALSE), 0);
}

static void end(side *x) { if (x->have) DeleteSecurityContext(&x->ctx); x->have = x->done = FALSE; x->n = 0; }

int wmain(int argc, WCHAR **argv)
{
    static side c, s;
    static const DWORD len[] = { 1, 5, 15, 16, 17, 255, 1000, 1400, 8192, 16000, 16384 };
    HCRYPTPROV prov = 0;
    PCCERT_CONTEXT cert = make_cert(&prov), got = NULL;
    SCHANNEL_CRED sc;
    SecPkgContext_ConnectionInfo ci;
    SecBuffer x[4];
    SecBufferDesc d = { SECBUFFER_VERSION, 1, x };
    DWORD kill = SCHANNEL_SHUTDOWN, i;
    SECURITY_STATUS st;
    BOOL ok;
    check(L"a certificate", cert != NULL, GetLastError());
    if (!cert) return g_bad;
    vx_memset(&sc, 0, sizeof(sc));
    sc.dwVersion = SCHANNEL_CRED_VERSION; sc.cCreds = 1; sc.paCred = &cert;
    st = AcquireCredentialsHandleW(NULL, (LPWSTR)UNISP_NAME_W, SECPKG_CRED_INBOUND, NULL, &sc, NULL, NULL, &s.cred, NULL);
    check(L"server credentials (Windows')", !st, st);
    vx_memset(&sc, 0, sizeof(sc));
    sc.dwVersion = SCHANNEL_CRED_VERSION; sc.dwFlags = SCH_CRED_NO_DEFAULT_CREDS | SCH_CRED_AUTO_CRED_VALIDATION;
    st = AcquireCredentialsHandleW(NULL, (LPWSTR)UNISP_NAME_W, SECPKG_CRED_OUTBOUND, NULL, &sc, NULL, NULL, &c.cred, NULL);
    check(L"client credentials", !st, st);
    if (argc > 1) check(L"secvx.dll is there", GetModuleHandleW(L"secvx.dll") != NULL, 0);

    st = shake(&c, &s, 0);
    check(L"a certificate nobody trusts is refused", st == SEC_E_UNTRUSTED_ROOT, st);
    end(&c); end(&s);

    st = shake(&c, &s, ISC_REQ_MANUAL_CRED_VALIDATION);
    check(L"the handshake, when the program checks by itself", !st, st);
    if (st) return g_bad;
    st = QueryContextAttributesW(&c.ctx, SECPKG_ATTR_REMOTE_CERT_CONTEXT, &got);
    check(L"the server's certificate", !st && got && got->cbCertEncoded == cert->cbCertEncoded && !memcmp(got->pbCertEncoded, cert->pbCertEncoded, got->cbCertEncoded), st);
    if (got) CertFreeCertificateContext(got);
    st = QueryContextAttributesW(&c.ctx, SECPKG_ATTR_CONNECTION_INFO, &ci);
    check(L"both ends agree on the protocol", !st, ci.dwProtocol);
    for (i = 0, ok = TRUE; i < sizeof(len) / sizeof(len[0]); i++) ok = ok && send_text(&c, &s, len[i], i & 1);
    check(L"text to the server, 1 to 16384 bytes", ok, 0);
    for (i = 0, ok = TRUE; i < sizeof(len) / sizeof(len[0]); i++) ok = ok && send_text(&s, &c, len[i], FALSE);
    check(L"text from the server", ok, 0);

    /* a changed byte must be noticed */
    {
        SecPkgContext_StreamSizes z;
        static BYTE rec[1000];
        QueryContextAttributesW(&s.ctx, SECPKG_ATTR_STREAM_SIZES, &z);
        d.cBuffers = 4;
        x[0].BufferType = SECBUFFER_STREAM_HEADER; x[0].pvBuffer = rec; x[0].cbBuffer = z.cbHeader;
        x[1].BufferType = SECBUFFER_DATA; x[1].pvBuffer = rec + z.cbHeader; x[1].cbBuffer = 100;
        x[2].BufferType = SECBUFFER_STREAM_TRAILER; x[2].pvBuffer = rec + z.cbHeader + 100; x[2].cbBuffer = z.cbTrailer;
        x[3].BufferType = SECBUFFER_EMPTY; x[3].pvBuffer = NULL; x[3].cbBuffer = 0;
        EncryptMessage(&s.ctx, 0, &d, 0);
        i = x[0].cbBuffer + x[1].cbBuffer + x[2].cbBuffer;
        rec[z.cbHeader + 50] ^= 1;
        x[0].BufferType = SECBUFFER_DATA; x[0].cbBuffer = i;
        x[1].BufferType = x[2].BufferType = SECBUFFER_EMPTY; x[1].cbBuffer = x[2].cbBuffer = 0;
        st = DecryptMessage(&c.ctx, &d, 0, NULL);
        check(L"a changed byte is noticed", st == SEC_E_MESSAGE_ALTERED || st == SEC_E_DECRYPT_FAILURE, st);
    }
    end(&c); end(&s);

    /* the end: "close notify" */
    st = shake(&c, &s, ISC_REQ_MANUAL_CRED_VALIDATION);
    check(L"a second connection", !st, st);
    d.cBuffers = 1; x[0].BufferType = SECBUFFER_TOKEN; x[0].pvBuffer = &kill; x[0].cbBuffer = sizeof(kill);
    st = ApplyControlToken(&c.ctx, &d);
    step(&c, &s, FALSE, 0);
    check(L"the client closes", !st && s.n > 0, c.st);
    d.cBuffers = 4;
    x[0].BufferType = SECBUFFER_DATA; x[0].pvBuffer = s.in; x[0].cbBuffer = s.n;
    for (i = 1; i < 4; i++) { x[i].BufferType = SECBUFFER_EMPTY; x[i].pvBuffer = NULL; x[i].cbBuffer = 0; }
    st = DecryptMessage(&s.ctx, &d, 0, NULL);
    check(L"and the server hears it", st == SEC_I_CONTEXT_EXPIRED, st);
    end(&c); end(&s);
    /* the server closes */
    shake(&c, &s, ISC_REQ_MANUAL_CRED_VALIDATION);
    d.cBuffers = 1; x[0].BufferType = SECBUFFER_TOKEN; x[0].pvBuffer = &kill; x[0].cbBuffer = sizeof(kill);
    ApplyControlToken(&s.ctx, &d);
    step(&s, &c, TRUE, 0);
    d.cBuffers = 4;
    x[0].BufferType = SECBUFFER_DATA; x[0].pvBuffer = c.in; x[0].cbBuffer = c.n;
    for (i = 1; i < 4; i++) { x[i].BufferType = SECBUFFER_EMPTY; x[i].pvBuffer = NULL; x[i].cbBuffer = 0; }
    st = DecryptMessage(&c.ctx, &d, 0, NULL);
    check(L"the server closes, the client hears it", st == SEC_I_CONTEXT_EXPIRED, st);
    end(&c); end(&s);
    if (argc > 1) { new_way(&c, &s); end(&c); end(&s); }
    st = FreeCredentialsHandle(&c.cred);
    check(L"the credentials go", !st && !FreeCredentialsHandle(&s.cred), st);

    CertFreeCertificateContext(cert);
    if (prov) CryptReleaseContext(prov, 0);
    CryptAcquireContextW(&prov, L"VistaExt tlslocal", MS_ENH_RSA_AES_PROV_W, PROV_RSA_AES, CRYPT_DELETEKEYSET | CRYPT_MACHINE_KEYSET);
    con_print(L"%d failed\r\n", g_bad);
    return g_bad;
}
