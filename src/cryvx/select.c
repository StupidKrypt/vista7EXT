/* select.c - crypt32: Windows 7's CertSelectCertificateChains, CertFreeCertificateChainList and
 * CryptExportPublicKeyInfoFromBCryptKeyHandle, for Vista.
 *
 * Microsoft Learn (wincrypt.h: CertSelectCertificateChains, CERT_SELECT_CRITERIA) says what is chosen
 * and in which order. Where it is silent this does as Windows 7's own did with the same
 * certificates: one without a key usage extension is good for any; "expired" goes by
 * today, whatever time the chain is asked for, and "not valid yet" is the same; an unknown flag or criterion is an error. */
#include "../common/vx.h"
#include <wincrypt.h>
#include <bcrypt.h>
#include <ncrypt.h>

#if VX_OS < 601
#define NCRYPT_IMPL_HARDWARE_FLAG  1
#define NCRYPT_IMPL_REMOVABLE_FLAG 8
#ifndef CRYPT_IMPL_REMOVABLE
#define CRYPT_IMPL_REMOVABLE 8
#endif
typedef struct {                                        /* all of Vista's CERT_CHAIN_PARA; Windows 8 adds to it */
    DWORD cbSize;
    CERT_USAGE_MATCH usage, policy;
    DWORD timeout;
    BOOL fresh;
    DWORD freshness;
    FILETIME *resync;
} chain_para;
enum { ALLOW_EXPIRED = 1, TRUSTED_ROOT = 2, NOT_SELFSIGNED = 4, HAS_KEY = 8, KEY_SIGNS = 0x10, KEY_EXCHANGES = 0x20, HARDWARE = 0x40, DUPLICATES = 0x80, ALL_FLAGS = 0xFF };
enum { BY_EKU = 1, BY_KEY_USAGE, BY_POLICY, BY_PROVIDER, BY_EXTENSION, BY_HOST, BY_ISSUER_ATTR, BY_SUBJECT_ATTR, BY_ISSUER, BY_PUBLIC_KEY, BY_TLS };
#define ASN (X509_ASN_ENCODING | PKCS_7_ASN_ENCODING)
typedef struct { DWORD type, n; void **p; } criterion;
typedef struct { HCERTCHAINENGINE engine; FILETIME *time; HCERTSTORE more; CERT_CHAIN_PARA *para; DWORD flags; } chain_how;
typedef struct { WORD n; const WORD *p; } tls_sigs;                     /* SecPkgContext_SupportedSignatures */
typedef struct { PCCERT_CHAIN_CONTEXT chain; BOOL card; } found;

static BOOL same(const CRYPT_DATA_BLOB *a, const CRYPT_DATA_BLOB *b)
{
    DWORD i;
    if (a->cbData != b->cbData) return FALSE;
    for (i = 0; i < a->cbData; i++) if (a->pbData[i] != b->pbData[i]) return FALSE;
    return TRUE;
}

static void *property_of(PCCERT_CONTEXT c, DWORD id)
{
    DWORD n = 0;
    void *p;
    if (!CertGetCertificateContextProperty(c, id, NULL, &n) || !(p = LocalAlloc(LPTR, n))) return NULL;
    if (CertGetCertificateContextProperty(c, id, p, &n)) return p;
    LocalFree(p);
    return NULL;
}

/* ---- the private key's provider ---- */
static FARPROC ncrypt(const char *name)
{
    static HMODULE m;
    if (!m) m = LoadLibraryW(L"ncrypt.dll");
    return m ? GetProcAddress(m, name) : NULL;
}
#define NC(fn) typeof(fn) *p##fn = (void *)ncrypt(#fn)

/* a number that the CNG provider (container NULL) or the key says of itself */
static DWORD cng_says(const CRYPT_KEY_PROV_INFO *k, BOOL key, const WCHAR *what)
{
    NC(NCryptOpenStorageProvider); NC(NCryptOpenKey); NC(NCryptGetProperty); NC(NCryptFreeObject);
    NCRYPT_PROV_HANDLE prov = 0;
    NCRYPT_KEY_HANDLE h = 0;
    DWORD v = 0, n;
    if (!pNCryptOpenStorageProvider || !pNCryptOpenKey || !pNCryptGetProperty || !pNCryptFreeObject) return 0;
    if (pNCryptOpenStorageProvider(&prov, k->pwszProvName, 0)) return 0;
    if (!key || !pNCryptOpenKey(prov, &h, k->pwszContainerName, 0, NCRYPT_SILENT_FLAG | ((k->dwFlags & CRYPT_MACHINE_KEYSET) ? NCRYPT_MACHINE_KEY_FLAG : 0)))
        if (pNCryptGetProperty(key ? h : prov, what, (BYTE *)&v, sizeof(v), &n, 0)) v = 0;
    if (h) pNCryptFreeObject(h);
    pNCryptFreeObject(prov);
    return v;
}

static BOOL is_cng(const CRYPT_KEY_PROV_INFO *k) { return !k->dwProvType || k->dwKeySpec == 0xFFFFFFFF; }

/* 1: hardware, 2: something one takes out, a smart card */
static int hardware(const CRYPT_KEY_PROV_INFO *k)
{
    HCRYPTPROV p;
    DWORD v = 0, n = sizeof(v);
    if (is_cng(k)) {
        v = cng_says(k, FALSE, NCRYPT_IMPL_TYPE_PROPERTY);
        return (v & NCRYPT_IMPL_REMOVABLE_FLAG) ? 2 : (v & NCRYPT_IMPL_HARDWARE_FLAG) != 0;
    }
    if (!CryptAcquireContextW(&p, NULL, k->pwszProvName, k->dwProvType, CRYPT_VERIFYCONTEXT | CRYPT_SILENT)) return 0;
    if (!CryptGetProvParam(p, PP_IMPTYPE, (BYTE *)&v, &n, 0)) v = 0;
    CryptReleaseContext(p, 0);
    return (v & CRYPT_IMPL_REMOVABLE) ? 2 : v == CRYPT_IMPL_HARDWARE;
}

static BOOL key_fits(const CRYPT_KEY_PROV_INFO *k, DWORD flags)
{
    DWORD use;
    if (!(flags & (KEY_SIGNS | KEY_EXCHANGES))) return TRUE;
    if (!is_cng(k)) return (!(flags & KEY_SIGNS) || k->dwKeySpec == AT_SIGNATURE) && (!(flags & KEY_EXCHANGES) || k->dwKeySpec == AT_KEYEXCHANGE);
    use = cng_says(k, TRUE, NCRYPT_KEY_USAGE_PROPERTY);
    return (!(flags & KEY_SIGNS) || (use & NCRYPT_ALLOW_SIGNING_FLAG)) &&
           (!(flags & KEY_EXCHANGES) || (use & (NCRYPT_ALLOW_DECRYPT_FLAG | NCRYPT_ALLOW_KEY_AGREEMENT_FLAG)));
}

/* ---- one criterion ---- */
static BOOL eku(PCCERT_CONTEXT c, void **p, DWORD n)
{
    CERT_ENHKEY_USAGE *u;
    DWORD cb = 0, i, j;
    BOOL hit = FALSE;
    if (!CertGetEnhancedKeyUsage(c, 0, NULL, &cb) || !(u = LocalAlloc(LPTR, cb))) return FALSE;
    SetLastError(0);
    if (CertGetEnhancedKeyUsage(c, 0, u, &cb)) {
        if (!u->cUsageIdentifier) hit = GetLastError() == (DWORD)CRYPT_E_NOT_FOUND;       /* good for all, or for nothing */
        for (i = 0; i < u->cUsageIdentifier && !hit; i++) for (j = 0; j < n; j++) if (!vx_strcmp(u->rgpszUsageIdentifier[i], p[j])) hit = TRUE;
    }
    LocalFree(u);
    return hit;
}

static BOOL key_usage(PCCERT_CONTEXT c, void **p, DWORD n)
{
    BYTE have[4] = { 0 };
    DWORD i, j;
    SetLastError(0);
    if (!CertGetIntendedKeyUsage(ASN, c->pCertInfo, have, sizeof(have))) return !GetLastError();      /* (no error: the certificate does not say) */
    for (i = 0; i < n; i++) {
        const CRYPT_DATA_BLOB *want = (const void *)&((CERT_EXTENSION *)p[i])->Value;
        for (j = 0; j < want->cbData; j++) if (want->pbData[j] & ~(j < sizeof(have) ? have[j] : 0)) break;
        if (j == want->cbData) return TRUE;
    }
    return FALSE;
}

static BOOL extension(PCCERT_CONTEXT c, const CERT_EXTENSION *want)
{
    CERT_EXTENSION *e = CertFindExtension(want->pszObjId, c->pCertInfo->cExtension, c->pCertInfo->rgExtension);
    return e && (e->fCritical || !want->fCritical) && (!want->Value.cbData || same((void *)&e->Value, (void *)&want->Value));
}

/* the same comparison as for a TLS server, all but the name left out */
static BOOL host(PCCERT_CHAIN_CONTEXT given, WCHAR *name)
{
    CERT_CHAIN_PARA how;
    PCCERT_CHAIN_CONTEXT ch;
    PCCERT_CONTEXT leaf = given->rgpChain[0]->rgpElement[0]->pCertContext;
    BOOL fits;
    SSL_EXTRA_CERT_CHAIN_POLICY_PARA ssl;
    CERT_CHAIN_POLICY_PARA para;
    CERT_CHAIN_POLICY_STATUS st;
    vx_memset(&ssl, 0, sizeof(ssl));
    ssl.cbSize = sizeof(ssl);
    ssl.dwAuthType = 2;                 /* AUTHTYPE_SERVER */
    ssl.fdwChecks = 0x80 | 0x100 | 0x200 | 0x2000;      /* SECURITY_FLAG_IGNORE_REVOCATION, _UNKNOWN_CA, _WRONG_USAGE, _CERT_DATE_INVALID */
    ssl.pwszServerName = name;
    vx_memset(&para, 0, sizeof(para));
    para.cbSize = sizeof(para);
    para.pvExtraPolicyPara = &ssl;
    vx_memset(&st, 0, sizeof(st));
    st.cbSize = sizeof(st);
    /* (a chain made without asking about revocation: Vista's comparison ends at "not known" before it comes to the name) */
    vx_memset(&how, 0, sizeof(how));
    how.cbSize = sizeof(how);
    if (!CertGetCertificateChain(NULL, leaf, NULL, leaf->hCertStore, &how, CERT_CHAIN_CACHE_ONLY_URL_RETRIEVAL, NULL, &ch)) return FALSE;
    fits = CertVerifyCertificateChainPolicy(CERT_CHAIN_POLICY_SSL, ch, &para, &st) && !st.dwError;
    CertFreeCertificateChain(ch);
    return fits;
}

static BOOL tls(PCCERT_CONTEXT c, const tls_sigs *want)
{
    static const struct { const char *oid; WORD sig; } t[] = {          /* hash, and signature * 256 (RFC 5246, 7.4.1.4.1) */
        { "1.2.840.113549.1.1.4", 0x0101 }, { "1.2.840.113549.1.1.5", 0x0102 }, { "1.3.14.3.2.29", 0x0102 }, { "1.2.840.113549.1.1.11", 0x0104 },
        { "1.2.840.113549.1.1.12", 0x0105 }, { "1.2.840.113549.1.1.13", 0x0106 }, { "1.2.840.10040.4.3", 0x0202 }, { "1.2.840.10045.4.1", 0x0302 },
        { "1.2.840.10045.4.3.2", 0x0304 }, { "1.2.840.10045.4.3.3", 0x0305 }, { "1.2.840.10045.4.3.4", 0x0306 } };
    unsigned i, j;
    if (!want->n) return TRUE;
    for (i = 0; i < ARRAYSIZE(t); i++) if (!vx_strcmp(c->pCertInfo->SignatureAlgorithm.pszObjId, t[i].oid))
        for (j = 0; j < want->n; j++) if (want->p[j] == t[i].sig) return TRUE;
    return FALSE;
}

static BOOL meets(PCCERT_CHAIN_CONTEXT ch, const CRYPT_KEY_PROV_INFO *key, const criterion *q)
{
    const CERT_SIMPLE_CHAIN *s = ch->rgpChain[0];
    PCCERT_CONTEXT c = s->rgpElement[0]->pCertContext;
    const CERT_ENHKEY_USAGE *u = s->rgpElement[0]->pIssuanceUsage;
    DWORD i, j;
    if (q->type == BY_EKU) return eku(c, q->p, q->n);
    if (q->type == BY_KEY_USAGE) return key_usage(c, q->p, q->n);
    if (q->type == BY_POLICY && !u) return TRUE;                        /* any policy */
    for (i = 0; i < q->n; i++) {
        void *p = q->p[i];
        switch (q->type) {
        case BY_POLICY:       for (j = 0; j < u->cUsageIdentifier; j++) if (!vx_strcmp(u->rgpszUsageIdentifier[j], p)) return TRUE; break;
        case BY_PROVIDER:     if (key && key->pwszProvName && !vx_wcsicmp(key->pwszProvName, p)) return TRUE; break;
        case BY_EXTENSION:    if (extension(c, p)) return TRUE; break;
        case BY_HOST:         if (host(ch, p)) return TRUE; break;
        case BY_SUBJECT_ATTR: if (CertIsRDNAttrsInCertificateName(ASN, 0, &c->pCertInfo->Subject, p)) return TRUE; break;
        case BY_ISSUER_ATTR:  for (j = 0; j < s->cElement; j++) if (CertIsRDNAttrsInCertificateName(ASN, 0, &s->rgpElement[j]->pCertContext->pCertInfo->Issuer, p)) return TRUE; break;
        case BY_ISSUER:       for (j = 0; j < s->cElement; j++) if (CertCompareCertificateName(ASN, &s->rgpElement[j]->pCertContext->pCertInfo->Issuer, p)) return TRUE; break;
        case BY_PUBLIC_KEY:   if (CertComparePublicKeyInfo(ASN, &c->pCertInfo->SubjectPublicKeyInfo, p)) return TRUE; break;
        case BY_TLS:          if (tls(c, p)) return TRUE; break;
        }
    }
    return FALSE;
}

/* ---- order and twins ---- */
static BOOL better(const found *a, const found *b)
{
    const CERT_INFO *x = a->chain->rgpChain[0]->rgpElement[0]->pCertContext->pCertInfo, *y = b->chain->rgpChain[0]->rgpElement[0]->pCertContext->pCertInfo;
    LONG d;
    if (a->card != b->card) return a->card;
    if ((d = CompareFileTime(&x->NotAfter, &y->NotAfter))) return d > 0;
    if ((d = CompareFileTime(&x->NotBefore, &y->NotBefore))) return d > 0;
    return a->chain->rgpChain[0]->cElement < b->chain->rgpChain[0]->cElement;
}

/* 1: both have this extension, the same; 0: neither has it; -1: they differ */
static int both(const CERT_INFO *a, const CERT_INFO *b, const char *oid)
{
    CERT_EXTENSION *x = CertFindExtension(oid, a->cExtension, a->rgExtension), *y = CertFindExtension(oid, b->cExtension, b->rgExtension);
    if (!x && !y) return 0;
    return x && y && same((void *)&x->Value, (void *)&y->Value) ? 1 : -1;
}

/* the renewed form of the same certificate: from the same template, for the same names */
static BOOL twins(PCCERT_CHAIN_CONTEXT a, PCCERT_CHAIN_CONTEXT b)
{
    CERT_INFO *x = a->rgpChain[0]->rgpElement[0]->pCertContext->pCertInfo, *y = b->rgpChain[0]->rgpElement[0]->pCertContext->pCertInfo;
    int one = both(x, y, szOID_ENROLL_CERTTYPE_EXTENSION), two = both(x, y, szOID_CERTIFICATE_TEMPLATE);
    return one >= 0 && two >= 0 && one + two > 0 && both(x, y, szOID_SUBJECT_ALT_NAME2) >= 0 && CertCompareCertificateName(ASN, &x->Subject, &y->Subject);
}

VX_EXPORT BOOL WINAPI vx_CertSelectCertificateChains(const GUID *context, DWORD flags, const chain_how *how, DWORD nq, const criterion *q, HCERTSTORE store, DWORD *count, PCCERT_CHAIN_CONTEXT **list)
{
    const DWORD bad = CERT_TRUST_IS_UNTRUSTED_ROOT | CERT_TRUST_IS_PARTIAL_CHAIN | CERT_TRUST_IS_NOT_TIME_VALID | CERT_TRUST_INVALID_POLICY_CONSTRAINTS |
                      CERT_TRUST_INVALID_BASIC_CONSTRAINTS | CERT_TRUST_INVALID_NAME_CONSTRAINTS;
    const DWORD vista = sizeof(chain_para);       /* what comes after it is Windows 8's */
    chain_para para;
    chain_how h = { NULL, NULL, NULL, (CERT_CHAIN_PARA *)&para, CERT_CHAIN_REVOCATION_CHECK_CHAIN_EXCLUDE_ROOT | CERT_CHAIN_REVOCATION_CHECK_CACHE_ONLY };
    PCCERT_CONTEXT c = NULL;
    PCCERT_CHAIN_CONTEXT ch, *out;
    CRYPT_KEY_PROV_INFO *key = NULL;
    found *f = NULL, *g, t;
    DWORD n = 0, room = 0, i, j, k, err = 0;
    BOOL net = (flags & TRUSTED_ROOT) != 0, ok;
    VX_TRACE("CertSelectCertificateChains");
    if ((flags & ~ALL_FLAGS) || !store || !count || !list || (nq && !q)) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    for (i = 0; i < nq; i++) {
        if (q[i].type < BY_EKU || q[i].type > BY_TLS || (q[i].n && !q[i].p)) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
        if (q[i].type == BY_POLICY || q[i].type == BY_ISSUER_ATTR || q[i].type == BY_ISSUER) net = TRUE;
    }
    vx_memset(&para, 0, sizeof(para));
    para.cbSize = vista;
    if (!net) h.flags |= CERT_CHAIN_CACHE_ONLY_URL_RETRIEVAL;           /* as documented: only these look for issuers on the network */
    if (how) {
        CERT_CHAIN_PARA *asked = how->para;
        h = *how;
        h.para = (CERT_CHAIN_PARA *)&para;
        if (asked) {
            /* strong signatures only (Windows 8): Vista cannot check that, and must not seem to */
            if (asked->cbSize >= vista + sizeof(void *) && *(void **)((BYTE *)asked + vista)) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
            vx_memcpy(&para, asked, asked->cbSize < vista ? asked->cbSize : vista);
            if (asked->cbSize < vista) para.cbSize = asked->cbSize;
        }
    }
    while ((c = CertEnumCertificatesInStore(store, c))) {
        if (!(flags & ALLOW_EXPIRED) && CertVerifyTimeValidity(NULL, c->pCertInfo)) continue;
        key = property_of(c, CERT_KEY_PROV_INFO_PROP_ID);
        ch = NULL;
        ok = !(flags & (HAS_KEY | KEY_SIGNS | KEY_EXCHANGES | HARDWARE)) || (key && key_fits(key, flags));
        t.card = FALSE;
        if (ok && key) {
            i = hardware(key);
            t.card = i == 2;
            if ((flags & HARDWARE) && !i) ok = FALSE;
        }
        if (ok) {
            if (!CertGetCertificateChain(h.engine, c, h.time, h.more, h.para, h.flags, NULL, &ch)) { err = GetLastError(); ch = NULL; if (!err) err = ERROR_INVALID_PARAMETER; }
            ok = ch && ch->cChain && ch->rgpChain[0]->cElement;
        }
        if (ok && (flags & TRUSTED_ROOT) && (ch->TrustStatus.dwErrorStatus & bad)) ok = FALSE;
        if (ok && (flags & NOT_SELFSIGNED) && (ch->rgpChain[0]->rgpElement[0]->TrustStatus.dwInfoStatus & CERT_TRUST_IS_SELF_SIGNED)) ok = FALSE;
        for (i = 0; ok && i < nq; i++) ok = meets(ch, key, &q[i]);
        if (ok && n == room) {
            g = f ? LocalReAlloc(f, (room + 64) * sizeof(*f), LMEM_MOVEABLE) : LocalAlloc(LPTR, 64 * sizeof(*f));
            if (g) { f = g; room += 64; } else { err = ERROR_NOT_ENOUGH_MEMORY; ok = FALSE; }
        }
        if (key) LocalFree(key);
        if (ok) {
            t.chain = ch;
            for (i = n++; i && better(&t, &f[i - 1]); i--) f[i] = f[i - 1];
            f[i] = t;
        } else if (ch) CertFreeCertificateChain(ch);
        if (err) { CertFreeCertificateContext(c); break; }
    }
    if (!(flags & DUPLICATES)) for (i = 0; i < n; i++) for (j = i + 1; j < n; ) {
        if (!twins(f[i].chain, f[j].chain)) { j++; continue; }
        CertFreeCertificateChain(f[j].chain);
        for (k = j + 1; k < n; k++) f[k - 1] = f[k];
        n--;
    }
    out = err ? NULL : LocalAlloc(LPTR, (n + 1) * sizeof(*out));
    if (!out && !err) err = ERROR_NOT_ENOUGH_MEMORY;
    for (i = 0; i < n; i++) if (out) out[i] = f[i].chain; else CertFreeCertificateChain(f[i].chain);
    if (f) LocalFree(f);
    if (!out) { SetLastError(err); return FALSE; }
    *count = n;
    *list = out;
    return TRUE;
}

VX_EXPORT void WINAPI vx_CertFreeCertificateChainList(PCCERT_CHAIN_CONTEXT *list) { if (list) LocalFree((void *)list); }

/* ---- a CNG key's public half, as it stands in a certificate (RFC 3279, 5480) ---- */
static DWORD der_head(BYTE *b, BYTE tag, DWORD n)
{
    b[0] = tag;
    if (n < 0x80) { b[1] = (BYTE)n; return 2; }
    if (n < 0x100) { b[1] = 0x81; b[2] = (BYTE)n; return 3; }
    b[1] = 0x82; b[2] = (BYTE)(n >> 8); b[3] = (BYTE)n;
    return 4;
}

static DWORD der_int(BYTE *b, const BYTE *v, DWORD n)
{
    DWORD at, pad;
    while (n > 1 && !*v) { v++; n--; }
    pad = *v >> 7;
    at = der_head(b, 2, n + pad);
    if (pad) b[at++] = 0;
    vx_memcpy(b + at, v, n);
    return at + n;
}

VX_EXPORT BOOL WINAPI vx_CryptExportPublicKeyInfoFromBCryptKeyHandle(BCRYPT_KEY_HANDLE key, DWORD enc, const char *want, DWORD flags, void *aux, CERT_PUBLIC_KEY_INFO *info, DWORD *size)
{
    static const struct { ULONG magic; BYTE n, oid[10]; } curves[] = {
        { BCRYPT_ECDSA_PUBLIC_P256_MAGIC, 10, { 6, 8, 0x2A, 0x86, 0x48, 0xCE, 0x3D, 3, 1, 7 } }, { BCRYPT_ECDH_PUBLIC_P256_MAGIC, 10, { 6, 8, 0x2A, 0x86, 0x48, 0xCE, 0x3D, 3, 1, 7 } },
        { BCRYPT_ECDSA_PUBLIC_P384_MAGIC, 7, { 6, 5, 0x2B, 0x81, 4, 0, 0x22 } }, { BCRYPT_ECDH_PUBLIC_P384_MAGIC, 7, { 6, 5, 0x2B, 0x81, 4, 0, 0x22 } },
        { BCRYPT_ECDSA_PUBLIC_P521_MAGIC, 7, { 6, 5, 0x2B, 0x81, 4, 0, 0x23 } }, { BCRYPT_ECDH_PUBLIC_P521_MAGIC, 7, { 6, 5, 0x2B, 0x81, 4, 0, 0x23 } } };
    typeof(BCryptExportKey) *out = (void *)GetProcAddress(LoadLibraryW(L"bcrypt.dll"), "BCryptExportKey");      /* (the key's own DLL, it stays) */
    typeof(BCryptGetProperty) *ask = (void *)GetProcAddress(GetModuleHandleW(L"bcrypt.dll"), "BCryptGetProperty");
    const WCHAR *form = BCRYPT_PUBLIC_KEY_BLOB;
    WCHAR alg[32] = { 0 };
    const char *oid = NULL;
    const BYTE *par = NULL;
    BYTE *b, *k = NULL, *at;
    DWORD n = 0, nk = 0, np = 0, no, all, i, have, err = ERROR_NOT_SUPPORTED;
    LONG st = 0;
    VX_TRACE("CryptExportPublicKeyInfoFromBCryptKeyHandle");
    if (!size) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (want) {                                         /* the caller knows the kind */
        BOOL ec = (ULONG_PTR)want >= 0x10000 && !vx_strcmp(want, szOID_ECC_PUBLIC_KEY);
        if (!ec && ((ULONG_PTR)want < 0x10000 || vx_strcmp(want, szOID_RSA_RSA))) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
        form = ec ? BCRYPT_ECCPUBLIC_BLOB : BCRYPT_RSAPUBLIC_BLOB;
    } else if (ask && !ask(key, BCRYPT_ALGORITHM_NAME, (BYTE *)alg, sizeof(alg) - 2, &n, 0)) form = alg[0] == 'E' ? BCRYPT_ECCPUBLIC_BLOB : BCRYPT_RSAPUBLIC_BLOB;
    n = 0;
    if (out) st = out(key, NULL, form, NULL, 0, &n, 0);
    if (!out || st) { SetLastError(out ? (DWORD)st : ERROR_NOT_SUPPORTED); return FALSE; }
    if (!(b = LocalAlloc(LPTR, n * 2 + 32))) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return FALSE; }
    if ((st = out(key, NULL, form, b, n, &n, 0))) { LocalFree(b); SetLastError((DWORD)st); return FALSE; }
    if (*(ULONG *)b == BCRYPT_RSAPUBLIC_MAGIC) {                        /* RSAPublicKey: both numbers */
        BCRYPT_RSAKEY_BLOB *r = (void *)b;
        const BYTE *e = (BYTE *)(r + 1);
        BYTE *t = b + n + 8;
        oid = szOID_RSA_RSA;
        nk = der_int(t, e + r->cbPublicExp, r->cbModulus);
        nk += der_int(t + nk, e, r->cbPublicExp);
        i = nk < 0x80 ? 2 : nk < 0x100 ? 3 : 4;
        k = t - i;
        der_head(k, 0x30, nk);
        nk += i;
    } else for (i = 0; i < ARRAYSIZE(curves); i++) if (*(ULONG *)b == curves[i].magic) {
        BCRYPT_ECCKEY_BLOB *e = (void *)b;
        oid = szOID_ECC_PUBLIC_KEY;
        par = curves[i].oid;
        np = curves[i].n;
        nk = e->cbKey * 2 + 1;
        k = (BYTE *)(e + 1) - 1;
        *k = 4;                                                         /* both coordinates follow, uncompressed */
    }
    if (!oid || (want && vx_strcmp(want, oid))) goto fail;
    no = lstrlenA(oid) + 1;
    all = sizeof(*info) + ((no + 7) & ~7u) + ((np + 7) & ~7u) + nk;
    have = *size;
    *size = all;
    if (!info) { LocalFree(b); return TRUE; }
    err = ERROR_MORE_DATA;
    if (have < all) goto fail;
    at = (BYTE *)(info + 1);
    vx_memset(info, 0, sizeof(*info));
    info->Algorithm.pszObjId = vx_memcpy(at, oid, no);
    at += (no + 7) & ~7u;
    if (np) { info->Algorithm.Parameters.cbData = np; info->Algorithm.Parameters.pbData = vx_memcpy(at, par, np); at += (np + 7) & ~7u; }
    info->PublicKey.cbData = nk;
    info->PublicKey.pbData = vx_memcpy(at, k, nk);
    LocalFree(b);
    return TRUE;
fail:
    LocalFree(b);
    SetLastError(err);
    return FALSE;
}
#endif
