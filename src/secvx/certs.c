/* certs.c - the server's certificates.
 *
 * BearSSL hands them over one by one and then asks "are they good, and what is
 * the server's key?". It only reads the key here; whether the chain is good is
 * decided by Windows (crypt32: its root certificates, its rules, its updates),
 * with the same checks SChannel makes: CertGetCertificateChain and the SSL
 * policy (Microsoft Learn, "Manually Validating Schannel Credentials" and
 * CertVerifyCertificateChainPolicy, CERT_CHAIN_POLICY_SSL). A caller that
 * checks by itself (SCH_CRED_MANUAL_CRED_VALIDATION: WinINet, WinHTTP, .NET)
 * gets the certificates with SECPKG_ATTR_REMOTE_CERT_CONTEXT. */
#include "secvx_int.h"

#define ME(c) ((certs *)(void *)(c))

static void start_chain(const br_x509_class **c, const char *name)
{
    certs *x = ME(c);
    certs_free(x);
    x->store = CertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0, 0, NULL);
    x->first = TRUE;
    x->status = SEC_E_OK;
}

static void start_cert(const br_x509_class **c, uint32_t length)
{
    certs *x = ME(c);
    if (x->der) HeapFree(GetProcessHeap(), 0, x->der);
    x->der = length && length < 0x10000 ? HeapAlloc(GetProcessHeap(), 0, length) : NULL;
    x->len = length;
    x->got = 0;
    if (x->first) br_x509_decoder_init(&x->key, NULL, NULL);
}

static void append(const br_x509_class **c, const unsigned char *buf, size_t n)
{
    certs *x = ME(c);
    if (x->der && n <= x->len - x->got) { vx_memcpy(x->der + x->got, buf, n); x->got += (uint32_t)n; }
    if (x->first) br_x509_decoder_push(&x->key, buf, n);
}

static void end_cert(const br_x509_class **c)
{
    certs *x = ME(c);
    PCCERT_CONTEXT *leaf = x->first ? &x->leaf : NULL;
    if (!x->der || x->got != x->len || !x->store ||
        !CertAddEncodedCertificateToStore(x->store, X509_ASN_ENCODING, x->der, x->len, CERT_STORE_ADD_ALWAYS, leaf))
        if (!x->status) x->status = SEC_E_CERT_UNKNOWN;
    if (x->der) {
        HeapFree(GetProcessHeap(), 0, x->der);
        x->der = NULL;
    }
    x->len = x->got = 0;
    x->first = FALSE;
}

/* what Windows says about the chain, as SChannel reports it */
static SECURITY_STATUS check(certs *x)
{
    static const char sgc[] = "1.3.6.1.4.1.311.10.3.3", nsgc[] = "2.16.840.1.113730.4.1";
    LPSTR use[3] = { (LPSTR)szOID_PKIX_KP_SERVER_AUTH, (LPSTR)sgc, (LPSTR)nsgc };
    CERT_CHAIN_PARA cp;
    CERT_CHAIN_POLICY_PARA pp;
    CERT_CHAIN_POLICY_STATUS ps;
    SSL_EXTRA_CERT_CHAIN_POLICY_PARA ssl;
    PCCERT_CHAIN_CONTEXT chain = NULL;
    DWORD f = 0, e;
    vx_memset(&cp, 0, sizeof(cp));
    cp.cbSize = sizeof(cp);
    cp.RequestedUsage.dwType = USAGE_MATCH_TYPE_OR;
    cp.RequestedUsage.Usage.cUsageIdentifier = 3;
    cp.RequestedUsage.Usage.rgpszUsageIdentifier = use;
    if (x->flags & SCH_CRED_REVOCATION_CHECK_END_CERT) f |= CERT_CHAIN_REVOCATION_CHECK_END_CERT;
    if (x->flags & SCH_CRED_REVOCATION_CHECK_CHAIN) f |= CERT_CHAIN_REVOCATION_CHECK_CHAIN;
    if (x->flags & SCH_CRED_REVOCATION_CHECK_CHAIN_EXCLUDE_ROOT) f |= CERT_CHAIN_REVOCATION_CHECK_CHAIN_EXCLUDE_ROOT;
    if (x->flags & 0x4000) f |= CERT_CHAIN_REVOCATION_CHECK_CACHE_ONLY;          /* SCH_CRED_REVOCATION_CHECK_CACHE_ONLY */
    if (x->flags & 0x8000) f |= CERT_CHAIN_CACHE_ONLY_URL_RETRIEVAL;             /* SCH_CRED_CACHE_ONLY_URL_RETRIEVAL */
    if (!CertGetCertificateChain(NULL, x->leaf, NULL, x->store, &cp, f, NULL, &chain)) return SEC_E_CERT_UNKNOWN;
    vx_memset(&ssl, 0, sizeof(ssl));
    ssl.cbSize = sizeof(ssl);
    ssl.dwAuthType = AUTHTYPE_SERVER;
    /* (no name: nothing to compare with, as in SChannel) */
    ssl.pwszServerName = (x->flags & SCH_CRED_NO_SERVERNAME_CHECK) || !x->host[0] ? NULL : (WCHAR *)x->host;
    vx_memset(&pp, 0, sizeof(pp));
    pp.cbSize = sizeof(pp);
    if (x->flags & SCH_CRED_IGNORE_NO_REVOCATION_CHECK) pp.dwFlags |= CERT_CHAIN_POLICY_IGNORE_ALL_REV_UNKNOWN_FLAGS;
    if (x->flags & SCH_CRED_IGNORE_REVOCATION_OFFLINE) pp.dwFlags |= CERT_CHAIN_POLICY_IGNORE_ALL_REV_UNKNOWN_FLAGS;
    pp.pvExtraPolicyPara = &ssl;
    vx_memset(&ps, 0, sizeof(ps));
    ps.cbSize = sizeof(ps);
    e = CertVerifyCertificateChainPolicy(CERT_CHAIN_POLICY_SSL, chain, &pp, &ps) ? ps.dwError : (DWORD)CERT_E_CHAINING;
    CertFreeCertificateChain(chain);
    switch (e) {
    case 0: return SEC_E_OK;
    case (DWORD)CERT_E_UNTRUSTEDROOT:
    case (DWORD)CERT_E_UNTRUSTEDCA:
    case (DWORD)CERT_E_CHAINING: return SEC_E_UNTRUSTED_ROOT;
    case (DWORD)CERT_E_CN_NO_MATCH: return SEC_E_WRONG_PRINCIPAL;
    case (DWORD)CERT_E_EXPIRED: return SEC_E_CERT_EXPIRED;
    case (DWORD)CERT_E_WRONG_USAGE: return SEC_E_CERT_WRONG_USAGE;
    case (DWORD)CRYPT_E_REVOKED: return CRYPT_E_REVOKED;
    case (DWORD)CERT_E_REVOKED: return CRYPT_E_REVOKED;
    case (DWORD)CRYPT_E_NO_REVOCATION_CHECK: return CRYPT_E_NO_REVOCATION_CHECK;
    case (DWORD)CRYPT_E_REVOCATION_OFFLINE: return CRYPT_E_REVOCATION_OFFLINE;
    }
    return SEC_E_CERT_UNKNOWN;
}

static unsigned end_chain(const br_x509_class **c)
{
    certs *x = ME(c);
    if (!x->status && !x->leaf) x->status = SEC_E_CERT_UNKNOWN;
    if (!x->status && br_x509_decoder_last_error(&x->key)) x->status = SEC_E_CERT_UNKNOWN;
    if (!x->status && !x->manual) x->status = check(x);
    return x->status ? BR_ERR_X509_NOT_TRUSTED : 0;
}

static const br_x509_pkey *get_pkey(const br_x509_class *const *c, unsigned *usages)
{
    certs *x = ME(c);
    if (usages) *usages = BR_KEYTYPE_KEYX | BR_KEYTYPE_SIGN;
    return x->status ? NULL : br_x509_decoder_get_pkey(&x->key);
}

static const br_x509_class g_class = { sizeof(certs), start_chain, start_cert, append, end_cert, end_chain, get_pkey };

void certs_init(certs *c, const WCHAR *host, DWORD flags, BOOL manual)
{
    c->vtable = &g_class;
    c->host = host;
    c->flags = flags;
    c->manual = manual;
}

void certs_free(certs *c)
{
    if (c->der) HeapFree(GetProcessHeap(), 0, c->der);
    if (c->leaf) CertFreeCertificateContext(c->leaf);
    if (c->store) CertCloseStore(c->store, 0);
    c->der = NULL; c->leaf = NULL; c->store = NULL;
}
