/* CertCreateCertificateChainEngine with Windows 8's size of CERT_CHAIN_ENGINE_CONFIG and roots of
 * the program's own, and what such an engine trusts:
 *   crypttest own          Windows' function (reference: Windows 8 and later)
 *   crypttest cryvx.dll    VistaExt's
 * other.h: a root nobody trusts, made by build.sh. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wincrypt.h>
#include <shellapi.h>
#include "other.h"
void *memset(void *p, int c, size_t n) { char *b = p; while (n--) *b++ = (char)c; return p; }
static int bad;
static void say(const char *f, ...) { char b[600]; DWORD n; va_list a; va_start(a, f); wvsprintfA(b, f, a); va_end(a); WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), b, lstrlenA(b), &n, 0); }
static void check(BOOL ok, const char *what, DWORD v) { say("%s %s (0x%x)\r\n", ok ? "  ok   " : "  FAIL ", what, v); if (!ok) bad++; }
typedef BOOL (WINAPI *make_t)(PCERT_CHAIN_ENGINE_CONFIG, HCERTCHAINENGINE *);
static make_t make;
static HCERTSTORE mem(void) { return CertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0, CERT_STORE_CREATE_NEW_FLAG, 0); }
/* the error bits of a chain for this certificate; ~0: no engine or no chain */
static DWORD trust(HCERTSTORE exclusive, DWORD exflags, PCCERT_CONTEXT cert)
{
    CERT_CHAIN_ENGINE_CONFIG c; CERT_CHAIN_PARA p; HCERTCHAINENGINE e = 0; PCCERT_CHAIN_CONTEXT ch = 0; DWORD st = ~0u;
    ZeroMemory(&c, sizeof(c)); c.cbSize = sizeof(c); c.hExclusiveRoot = exclusive; c.dwExclusiveFlags = exflags; c.dwFlags = CERT_CHAIN_CACHE_ONLY_URL_RETRIEVAL;
    if (!make(&c, &e)) { static DWORD said; if (GetLastError() != said) say("        no engine: 0x%x\r\n", said = GetLastError()); return st; }
    ZeroMemory(&p, sizeof(p)); p.cbSize = sizeof(p);
    if (CertGetCertificateChain(e, cert, 0, 0, &p, CERT_CHAIN_CACHE_ONLY_URL_RETRIEVAL, 0, &ch)) { st = ch->TrustStatus.dwErrorStatus; CertFreeCertificateChain(ch); }
    CertFreeCertificateChainEngine(e);
    return st;
}
#define NOT_TRUSTED (CERT_TRUST_IS_UNTRUSTED_ROOT | CERT_TRUST_IS_PARTIAL_CHAIN)
void mainCRTStartup(void)
{
    int n; WCHAR **v = CommandLineToArgvW(GetCommandLineW(), &n);
    BOOL own = n < 2 || !lstrcmpiW(v[1], L"own");
    HMODULE m = own ? GetModuleHandleW(L"crypt32.dll") : LoadLibraryW(v[1]);
    DWORD ver = GetVersion(), os = LOBYTE(ver) * 100 + HIBYTE(LOWORD(ver)), st;
    HCERTSTORE sys = CertOpenSystemStoreW(0, L"Root"), none = mem(), one = mem(), two = mem(), foreign = mem();
    PCCERT_CONTEXT c = 0, a = 0, b = 0, other;
    CERT_CHAIN_ENGINE_CONFIG cfg; HCERTCHAINENGINE e;
    if (!m || !(make = (make_t)GetProcAddress(m, "CertCreateCertificateChainEngine"))) { say("RESULT: FAILED (no function, %u)\r\n", GetLastError()); ExitProcess(2); }
    other = CertCreateCertificateContext(X509_ASN_ENCODING, other_der, sizeof(other_der));
    /* two roots Windows trusts now */
    make = (make_t)GetProcAddress(m, "CertCreateCertificateChainEngine");
    while ((c = CertEnumCertificatesInStore(sys, c))) {
        if (CertVerifyTimeValidity(0, c->pCertInfo) || !CertCompareCertificateName(X509_ASN_ENCODING, &c->pCertInfo->Subject, &c->pCertInfo->Issuer) || (trust(0, 0, c) & ~CERT_TRUST_REVOCATION_STATUS_UNKNOWN)) continue;
        if (!a) a = CertDuplicateCertificateContext(c); else if (!b) b = CertDuplicateCertificateContext(c);
    }
    check(a && b && other, "two trusted roots of Windows, and another one", 0);
    if (a && b && other) {
        CertAddCertificateContextToStore(one, a, CERT_STORE_ADD_ALWAYS, 0);
        CertAddCertificateContextToStore(two, a, CERT_STORE_ADD_ALWAYS, 0); CertAddCertificateContextToStore(two, other, CERT_STORE_ADD_ALWAYS, 0);
        CertAddCertificateContextToStore(foreign, other, CERT_STORE_ADD_ALWAYS, 0);
        check(!(trust(0, 0, a) & NOT_TRUSTED), "no roots of its own: Windows' root is trusted", trust(0, 0, a));
        check(trust(0, 0, other) != ~0u && (trust(0, 0, other) & NOT_TRUSTED), "no roots of its own: the other is not", trust(0, 0, other));
        st = trust(none, 0, a); check(st != ~0u && (st & NOT_TRUSTED), "an empty list: Windows' root is NOT trusted", st);
        st = trust(one, 0, a); check(!(st & NOT_TRUSTED), "a list with this root: trusted", st);
        st = trust(one, 0, b); check(st != ~0u && (st & NOT_TRUSTED), "a list with this root: another root of Windows is NOT", st);
        st = trust(two, 0, a); check(!(st & NOT_TRUSTED), "a list with this and a foreign root: trusted", st);
        st = trust(foreign, 0, a); check(st != ~0u && (st & NOT_TRUSTED), "a list with a foreign root: Windows' root is NOT trusted", st);
        st = trust(foreign, 0, other); check(st != ~0u && (os >= 601 ? !(st & NOT_TRUSTED) : (st & NOT_TRUSTED)), os >= 601 ? "a list with a foreign root: that one is" : "a list with a foreign root: Vista does not trust it (stricter)", st);
        if (os < 602) check(trust(one, 1, a) == ~0u, "dwExclusiveFlags: refused, not left out", 0);
        ZeroMemory(&cfg, sizeof(cfg)); cfg.cbSize = 7;
        check(!make(&cfg, &e), "a size nobody knows: refused", GetLastError());
    }
    say("RESULT: %s\r\n", bad ? "FAILED" : "passed"); ExitProcess(bad);
}
