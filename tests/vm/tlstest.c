/* tlstest <host>... : one TLS 1.2 handshake with each host through this
 * Windows' own SChannel, and what came of it.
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

static void handshake(WCHAR *host)
{
    static BYTE in[65536];
    SCHANNEL_CRED sc = { 0 };
    CredHandle cred;
    CtxtHandle ctx;
    TimeStamp ts;
    SOCKET s = dial(host);
    SECURITY_STATUS st;
    DWORD have = 0, attr, alert = 0, cipher = 0, bits = 0;
    BOOL first = TRUE;
    if (s == INVALID_SOCKET) { con_print(L"tls %s: no connection (%d)\r\n", host, WSAGetLastError()); return; }
    sc.dwVersion = SCHANNEL_CRED_VERSION;
    sc.grbitEnabledProtocols = SP_PROT_TLS1_2_CLIENT;
    sc.dwFlags = SCH_CRED_NO_DEFAULT_CREDS | SCH_CRED_MANUAL_CRED_VALIDATION;
    st = AcquireCredentialsHandleW(NULL, (LPWSTR)UNISP_NAME_W, SECPKG_CRED_OUTBOUND, NULL, &sc, NULL, NULL, &cred, &ts);
    if (st) { con_print(L"tls %s: no credentials 0x%08X\r\n", host, st); closesocket(s); return; }
    for (;;) {
        SecBuffer ib[2] = { { 0 } }, ob[1] = { { 0 } };
        SecBufferDesc id = { SECBUFFER_VERSION, 2, ib }, od = { SECBUFFER_VERSION, 1, ob };
        ib[0].BufferType = SECBUFFER_TOKEN; ib[0].pvBuffer = in; ib[0].cbBuffer = have;
        ib[1].BufferType = SECBUFFER_EMPTY;
        ob[0].BufferType = SECBUFFER_TOKEN;
        st = InitializeSecurityContextW(&cred, first ? NULL : &ctx, host,
                                        ISC_REQ_ALLOCATE_MEMORY | ISC_REQ_CONFIDENTIALITY | ISC_REQ_STREAM | ISC_REQ_MANUAL_CRED_VALIDATION,
                                        0, 0, first ? NULL : &id, 0, first ? &ctx : NULL, &od, &attr, &ts);
        if (ob[0].pvBuffer && ob[0].cbBuffer) {
            if (first) offered(ob[0].pvBuffer, ob[0].cbBuffer);
            send(s, ob[0].pvBuffer, (int)ob[0].cbBuffer, 0);
            FreeContextBuffer(ob[0].pvBuffer);
        }
        if (st == SEC_E_INCOMPLETE_MESSAGE) ;            /* keep what is there, read more */
        else if (st != SEC_I_CONTINUE_NEEDED) break;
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
        if (!lstrcmpiW(argv[i], L"/add")) {
            int k;
            for (k = 0; k < 4; k++)
                con_print(L"add %s: 0x%08X\r\n", add[k],
                          BCryptAddContextFunction(CRYPT_LOCAL, L"SSL", NCRYPT_SCHANNEL_INTERFACE, add[k], CRYPT_PRIORITY_TOP));
        } else handshake(argv[i]);
    }
    return 0;
}
