/* cryvx.dll - crypt32.dll companion for Windows Vista and 7.
 *
 * CERT_CHAIN_ENGINE_CONFIG has grown twice: Windows 7 added hExclusiveRoot and
 * hExclusiveTrustedPeople, Windows 8 dwExclusiveFlags (Microsoft Learn). An older
 * Windows takes no size but its own and answers E_INVALIDARG. Programs made for
 * Windows 10 pass the newest size, with zeros in what they do not use: the
 * certificate check that Rust programs share (rustls-platform-verifier) makes its
 * engine so, and none of their HTTPS connections worked: "unexpected error: The
 * parameter is incorrect. (os error -2147024809)" (Discord's Phoenix client).
 *
 * Here the same request goes to Windows once more, in the size it knows, if nothing
 * is lost by that. Vista has no engine that trusts the program's own roots
 * (hExclusiveRoot). It gets one that trusts those of them that Windows trusts too
 * (hRestrictedRoot, "a proper subset of the certificates in the root store"): never
 * more than was asked, sometimes less. rustls-platform-verifier asks it only where
 * Windows' own engine has said no. */
#include "../common/vx.h"
#include <wincrypt.h>
#include <stddef.h>

#if VX_OS < 602
#define SIZE_VISTA offsetof(CERT_CHAIN_ENGINE_CONFIG, hExclusiveRoot)
#define SIZE_7     offsetof(CERT_CHAIN_ENGINE_CONFIG, dwExclusiveFlags)

#if VX_OS < 601
/* the certificates of a store that are among Windows' trusted roots, in a store of their own */
static HCERTSTORE trusted_ones(HCERTSTORE roots, DWORD flags)
{
    HCERTSTORE sys = CertOpenStore(CERT_STORE_PROV_SYSTEM_W, 0, 0, CERT_STORE_READONLY_FLAG | CERT_STORE_OPEN_EXISTING_FLAG |
                                   ((flags & CERT_CHAIN_USE_LOCAL_MACHINE_STORE) ? CERT_SYSTEM_STORE_LOCAL_MACHINE : CERT_SYSTEM_STORE_CURRENT_USER), L"Root");
    HCERTSTORE both = CertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0, CERT_STORE_CREATE_NEW_FLAG, NULL);
    PCCERT_CONTEXT c = NULL, k;
    BOOL ok = sys && both;
    while (ok && (c = CertEnumCertificatesInStore(roots, c))) {
        if (!(k = CertFindCertificateInStore(sys, X509_ASN_ENCODING | PKCS_7_ASN_ENCODING, 0, CERT_FIND_EXISTING, c, NULL))) continue;
        ok = CertAddCertificateContextToStore(both, k, CERT_STORE_ADD_ALWAYS, NULL);
        CertFreeCertificateContext(k);
    }
    if (c) CertFreeCertificateContext(c);
    if (sys) CertCloseStore(sys, 0);
    if (ok) return both;
    if (both) CertCloseStore(both, 0);
    return NULL;
}
#endif

VX_EXPORT BOOL WINAPI vx_CertCreateCertificateChainEngine(PCERT_CHAIN_ENGINE_CONFIG cfg, HCERTCHAINENGINE *engine)
{
    CERT_CHAIN_ENGINE_CONFIG c;
    DWORD err;
    BOOL ok;
    if (CertCreateCertificateChainEngine(cfg, engine)) return TRUE;
    err = GetLastError();
    if ((err != (DWORD)E_INVALIDARG && err != ERROR_INVALID_PARAMETER) || !cfg || !engine ||
        (cfg->cbSize != sizeof(c) && cfg->cbSize != SIZE_7)) return FALSE;
    vx_memset(&c, 0, sizeof(c));
    vx_memcpy(&c, cfg, cfg->cbSize);
    if (!c.dwExclusiveFlags) {
#if VX_OS >= 601
        c.cbSize = SIZE_7;
        ok = CertCreateCertificateChainEngine(&c, engine);
#else
        HCERTSTORE mine = NULL;
        ok = !c.hExclusiveTrustedPeople;
        if (ok && c.hExclusiveRoot) {
            ok = !c.hRestrictedRoot && (mine = trusted_ones(c.hExclusiveRoot, c.dwFlags));
            c.hRestrictedRoot = mine;
        }
        c.cbSize = SIZE_VISTA;
        ok = ok && CertCreateCertificateChainEngine(&c, engine);
        if (mine) CertCloseStore(mine, 0);              /* (the engine keeps its own hold on it) */
#endif
        if (ok) { VX_TRACE("CertCreateCertificateChainEngine: in the size this Windows knows"); return TRUE; }
    }
    VX_TRACE("CertCreateCertificateChainEngine: this Windows cannot do what is asked");
    SetLastError(err);
    return FALSE;
}
#endif

BOOL WINAPI DllMainCRTStartup(HINSTANCE inst, DWORD reason, LPVOID reserved)
{
    if (reason == DLL_PROCESS_ATTACH) DisableThreadLibraryCalls(inst);
    return TRUE;
}
