/* tlstest <host>... : one TLS 1.2 handshake with each host through this
 * Windows' own SChannel, and what came of it.
 * tlstest /check <host>...: SChannel checks the certificate too, and a page is
 * fetched through EncryptMessage and DecryptMessage. Says also what Windows
 * thinks of the certificates. For wrong ones (*.badssl.com) the refusal.
 * tlstest /add: first puts the AES-GCM and SHA-256 cipher suites KB4019276
 * brings to Vista at the top of this Windows' list (BCryptAddContextFunction;
 * machine-wide, for test VMs only). Result on Vista SP2 x64: accepted, but
 * never offered to a server, not even after a restart: the SSL provider's own
 * list lacks them, and Windows does not let administrators change that one. */
#define SECURITY_WIN32
#include "../../src/common/vx.h"
#include "../../src/common/console.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <sspi.h>
#include <schannel.h>
#include <bcrypt.h>

#ifndef SP_PROT_TLS1_2_CLIENT
#define SP_PROT_TLS1_2_CLIENT 0x800
#endif

#ifndef CRYPT_PRIORITY_TOP
#define CRYPT_PRIORITY_TOP 0
#endif

static SOCKET dial(const WCHAR *host)
{
    ADDRINFOW hint = { 0 }, *ai = NULL;
    SOCKET s;
    hint.ai_family = AF_INET;
    hint.ai_socktype = SOCK_STREAM;
    if (GetAddrInfoW(host, L"443", &hint, &ai) || !ai) return INVALID_SOCKET;
    s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s != INVALID_SOCKET && connect(s, ai->ai_addr, (int)ai->ai_addrlen)) { closesocket(s); s = INVALID_SOCKET; }
    FreeAddrInfoW(ai);
    return s;
}

/* the cipher suites and extensions this Windows offers (its ClientHello) */
static void offered(const BYTE *p, DWORD n)
{
    DWORD i = 5 + 4 + 2 + 32, k, e;
    if (n < i + 1) return;
    i += 1 + p[i];                                          /* session id */
    k = (DWORD)p[i] << 8 | p[i + 1];
    con_print(L"  offers version %u.%u, suites", p[9], p[10]);
    for (i += 2; k >= 2 && i + 2 <= n; i += 2, k -= 2) con_print(L" %02X%02X", p[i], p[i + 1]);
    con_print(L"\r\n");
    if (i + 1 < n) i += 1 + p[i];                           /* compression */
    for (i += 2; i + 4 <= n; i += 4 + k) {
        e = (DWORD)p[i] << 8 | p[i + 1];
        k = (DWORD)p[i + 2] << 8 | p[i + 3];
        con_print(L"  extension %u:", e);
        if (e) for (DWORD j = 0; j < k && i + 4 + j < n; j++) con_print(L" %02X", p[i + 4 + j]);
        con_print(L"\r\n");
    }
}

static BOOL g_check;

static void chain_of(CtxtHandle *ctx, const WCHAR *host)
{
    PCCERT_CONTEXT c = NULL;
    PCCERT_CHAIN_CONTEXT ch = NULL;
    CERT_CHAIN_PARA cp = { sizeof(cp) };
    SECURITY_STATUS st = QueryContextAttributesW(ctx, SECPKG_ATTR_REMOTE_CERT_CONTEXT, &c);
    DWORD i;
    if (st) { con_print(L"    no certificate: 0x%08X\r\n", st); return; }
    if (CertGetCertificateChain(NULL, c, NULL, c->hCertStore, &cp, 0, NULL, &ch)) {
        con_print(L"    chain: errors 0x%X, info 0x%X\r\n", ch->TrustStatus.dwErrorStatus, ch->TrustStatus.dwInfoStatus);
        for (i = 0; ch->cChain && i < ch->rgpChain[0]->cElement; i++) {
            WCHAR n[128];
            PCERT_CHAIN_ELEMENT e = ch->rgpChain[0]->rgpElement[i];
            CertGetNameStringW(e->pCertContext, CERT_NAME_SIMPLE_DISPLAY_TYPE, 0, NULL, n, 128);
            con_print(L"      %s (0x%X)\r\n", n, e->TrustStatus.dwErrorStatus);
        }
        CertFreeCertificateChain(ch);
    } else con_print(L"    no chain (%u)\r\n", GetLastError());
    CertFreeCertificateContext(c);
}

/* a page: the records, whole and in parts as the server sends them */
static void page(SOCKET s, CtxtHandle *ctx, const WCHAR *host, BYTE *in, DWORD size, DWORD have)
{
    static BYTE out[32768];
    SecPkgContext_StreamSizes z = { 0 };
    SecPkgContext_CipherInfo ci = { 1 };
    SecBuffer b[4];
    SecBufferDesc d = { SECBUFFER_VERSION, 4, b };
    SECURITY_STATUS st = QueryContextAttributesW(ctx, SECPKG_ATTR_STREAM_SIZES, &z);
    DWORD n, total = 0, records = 0, sum = 0;
    char line[64] = "";
    if (!QueryContextAttributesW(ctx, SECPKG_ATTR_CIPHER_INFO, &ci)) con_print(L"    %s\r\n", ci.szCipherSuite);
    con_print(L"    sizes: header %u, trailer %u, at most %u\r\n", z.cbHeader, z.cbTrailer, z.cbMaximumMessage);
    if (st) return;
    n = (DWORD)wsprintfA((char *)out + z.cbHeader, "GET / HTTP/1.1\r\nHost: %S\r\nUser-Agent: tlstest\r\nConnection: close\r\n\r\n", host);
    b[0].BufferType = SECBUFFER_STREAM_HEADER; b[0].pvBuffer = out; b[0].cbBuffer = z.cbHeader;
    b[1].BufferType = SECBUFFER_DATA; b[1].pvBuffer = out + z.cbHeader; b[1].cbBuffer = n;
    b[2].BufferType = SECBUFFER_STREAM_TRAILER; b[2].pvBuffer = out + z.cbHeader + n; b[2].cbBuffer = z.cbTrailer;
    b[3].BufferType = SECBUFFER_EMPTY; b[3].pvBuffer = NULL; b[3].cbBuffer = 0;
    if ((st = EncryptMessage(ctx, 0, &d, 0))) { con_print(L"    EncryptMessage: 0x%08X\r\n", st); return; }
    send(s, (char *)out, (int)(b[0].cbBuffer + b[1].cbBuffer + b[2].cbBuffer), 0);
    for (;;) {
        int i, k;
        b[0].BufferType = SECBUFFER_DATA; b[0].pvBuffer = in; b[0].cbBuffer = have;
        for (i = 1; i < 4; i++) { b[i].BufferType = SECBUFFER_EMPTY; b[i].pvBuffer = NULL; b[i].cbBuffer = 0; }
        st = have ? DecryptMessage(ctx, &d, 0, NULL) : SEC_E_INCOMPLETE_MESSAGE;
        if (st == SEC_E_INCOMPLETE_MESSAGE) {
            k = have < size ? recv(s, (char *)in + have, (int)(size - have), 0) : 0;
            if (k <= 0) break;
            have += k;
            continue;
        }
        if (st) break;
        records++;
        for (i = 0, k = 0; i < 4; i++) if (b[i].BufferType == SECBUFFER_DATA) {
            BYTE *p = b[i].pvBuffer;
            for (n = 0; n < b[i].cbBuffer; n++) { sum = sum * 31 + p[n]; if (total + n < 63) line[total + n] = p[n] == '\r' ? 0 : (char)p[n]; }
            total += b[i].cbBuffer;
        }
        for (i = 0, n = 0; i < 4; i++) if (b[i].BufferType == SECBUFFER_EXTRA) { n = b[i].cbBuffer; memmove(in, b[i].pvBuffer, n); }
        have = n;
    }
    con_print(L"    %S: %u bytes in %u records, end 0x%08X\r\n", line, total, records, st);
}

static void handshake(WCHAR *host)
{
    static BYTE in[65536];
    SCHANNEL_CRED sc = { 0 };
    CredHandle cred;
    CtxtHandle ctx;
    TimeStamp ts;
    SOCKET s = dial(host);
    SECURITY_STATUS st;
    DWORD have = 0, ib_extra = 0, attr, alert = 0, cipher = 0, bits = 0;
    BOOL first = TRUE;
    if (s == INVALID_SOCKET) { con_print(L"tls %s: no connection (%d)\r\n", host, WSAGetLastError()); return; }
    sc.dwVersion = SCHANNEL_CRED_VERSION;
    sc.grbitEnabledProtocols = SP_PROT_TLS1_2_CLIENT;
    sc.dwFlags = SCH_CRED_NO_DEFAULT_CREDS | (g_check ? SCH_CRED_AUTO_CRED_VALIDATION : SCH_CRED_MANUAL_CRED_VALIDATION);
    st = AcquireCredentialsHandleW(NULL, (LPWSTR)UNISP_NAME_W, SECPKG_CRED_OUTBOUND, NULL, &sc, NULL, NULL, &cred, &ts);
    if (st) { con_print(L"tls %s: no credentials 0x%08X\r\n", host, st); closesocket(s); return; }
    for (;;) {
        SecBuffer ib[2] = { { 0 } }, ob[1] = { { 0 } };
        SecBufferDesc id = { SECBUFFER_VERSION, 2, ib }, od = { SECBUFFER_VERSION, 1, ob };
        ib[0].BufferType = SECBUFFER_TOKEN; ib[0].pvBuffer = in; ib[0].cbBuffer = have;
        ib[1].BufferType = SECBUFFER_EMPTY;
        ob[0].BufferType = SECBUFFER_TOKEN;
        st = InitializeSecurityContextW(&cred, first ? NULL : &ctx, host,
                                        ISC_REQ_ALLOCATE_MEMORY | ISC_REQ_CONFIDENTIALITY | ISC_REQ_STREAM | (g_check ? 0 : ISC_REQ_MANUAL_CRED_VALIDATION),
                                        0, 0, first ? NULL : &id, 0, first ? &ctx : NULL, &od, &attr, &ts);
        if (ob[0].pvBuffer && ob[0].cbBuffer) {
            if (first) offered(ob[0].pvBuffer, ob[0].cbBuffer);
            send(s, ob[0].pvBuffer, (int)ob[0].cbBuffer, 0);
            FreeContextBuffer(ob[0].pvBuffer);
        }
        if (st == SEC_E_INCOMPLETE_MESSAGE) ;            /* keep what is there, read more */
        else if (st != SEC_I_CONTINUE_NEEDED) { ib_extra = !first && ib[1].BufferType == SECBUFFER_EXTRA ? ib[1].cbBuffer : 0; break; }
        else if (!first && ib[1].BufferType == SECBUFFER_EXTRA && ib[1].cbBuffer) {
            memmove(in, in + have - ib[1].cbBuffer, ib[1].cbBuffer);
            have = ib[1].cbBuffer;
            continue;
        } else have = 0;
        first = FALSE;
        {
            int n = have < sizeof(in) ? recv(s, (char *)in + have, (int)(sizeof(in) - have), 0) : 0;
            if (n <= 0) { con_print(L"tls %s: closed by the server (%d)\r\n", host, WSAGetLastError()); goto out; }
            if (!have && in[0] == 21 && n >= 7) alert = in[6];
            have += n;
        }
    }
    if (!st) {
        SecPkgContext_ConnectionInfo ci = { 0 };
        if (!QueryContextAttributesW(&ctx, SECPKG_ATTR_CONNECTION_INFO, &ci)) { cipher = ci.aiCipher; bits = ci.dwCipherStrength; }
        con_print(L"tls %s: OK, cipher 0x%X, %u bits, hash 0x%X, exchange 0x%X\r\n", host, cipher, bits, ci.aiHash, ci.aiExch);
        if (g_check) {
            chain_of(&ctx, host);
            if (ib_extra) memmove(in, in + have - ib_extra, ib_extra);
            page(s, &ctx, host, in, sizeof(in), ib_extra);
        }
    } else con_print(L"tls %s: failed 0x%08X, the server's alert %u\r\n", host, st, alert);
out:
    closesocket(s);
}

int wmain(int argc, WCHAR **argv)
{
    static const WCHAR *const add[] = {
        L"TLS_ECDHE_RSA_WITH_AES_128_CBC_SHA256_P256", L"TLS_ECDHE_ECDSA_WITH_AES_128_CBC_SHA256_P256",
        L"TLS_ECDHE_ECDSA_WITH_AES_256_GCM_SHA384_P384", L"TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256_P256" };
    WSADATA wd;
    int i;
    WSAStartup(0x202, &wd);
    for (i = 1; i < argc; i++) {
        if (!lstrcmpiW(argv[i], L"/check")) g_check = TRUE;
        else if (!lstrcmpiW(argv[i], L"/add")) {
            int k;
            for (k = 0; k < 4; k++)
                con_print(L"add %s: 0x%08X\r\n", add[k],
                          BCryptAddContextFunction(CRYPT_LOCAL, L"SSL", NCRYPT_SCHANNEL_INTERFACE, add[k], CRYPT_PRIORITY_TOP));
        } else handshake(argv[i]);
    }
    return 0;
}
