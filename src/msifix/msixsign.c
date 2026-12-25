/* msixsign.c - the signature of a package (AppxSignature.p7x): "PKCX", then PKCS #7 about a list of hashes, "APPX" and
 * then four letters and a SHA-256 each. AXBM is the block map's, which has a hash of every 64 KB of every file; AXCT is
 * that of [Content_Types].xml. (AXPC and AXCD, of the zip file's own records, say nothing about what is installed.)
 * Windows before 8 has nothing that knows this form, so it is taken apart here, with crypt32's functions. */
#include "msix.h"
#include <wincrypt.h>

BOOL msix_hash(const BYTE *d, DWORD n, BYTE *hash)
{
    static HCRYPTPROV prov;
    HCRYPTHASH h;
    DWORD cb = SHA256_SIZE;
    BOOL ok;
    if (!prov && !CryptAcquireContextW(&prov, NULL, NULL, PROV_RSA_AES, CRYPT_VERIFYCONTEXT)) { prov = 0; return FALSE; }
    if (!CryptCreateHash(prov, CALG_SHA_256, 0, 0, &h)) return FALSE;
    ok = CryptHashData(h, d, n, 0) && CryptGetHashParam(h, HP_HASHVAL, hash, &cb, 0);
    CryptDestroyHash(h);
    return ok;
}

static BOOL same(const BYTE *a, const BYTE *b, DWORD n)
{
    while (n && *a == *b) { a++; b++; n--; }
    return !n;
}

/* the hash called <tag> in what was signed */
static const BYTE *hash_of(const BYTE *d, DWORD n, const char *tag)
{
    DWORD i, k;
    for (i = 0; i + 40 <= n; i++) {
        if (!same(d + i, (const BYTE *)"APPXAX", 6)) continue;
        for (k = i + 4; k + 36 <= n && d[k] == 'A' && d[k + 1] == 'X'; k += 36)
            if (same(d + k, (const BYTE *)tag, 4)) return d + k + 4;
        return NULL;
    }
    return NULL;
}

/* spaces and quotation marks are written differently by different Windows, "S" is "ST" to some, and "OID.2.5.4.15" is "2.5.4.15" */
static const WCHAR *next_sign(const WCHAR *p, BOOL start, WCHAR *c)
{
    while (*p == ' ' || *p == '"') p++;
    *c = *p;
    if (!*p) return p;
    if (start && !vx_wcsnicmp(p, L"ST=", 3)) { *c = 'S'; return p + 2; }
    if (start && !vx_wcsnicmp(p, L"OID.", 4)) { *c = p[4]; return *c ? p + 5 : p + 4; }
    return p + 1;
}
BOOL msix_same_name(const WCHAR *a, const WCHAR *b)
{
    WCHAR x = ',', y = ',', s[2] = { 0, 0 }, t[2] = { 0, 0 };
    do {
        a = next_sign(a, x == ',', &x);
        b = next_sign(b, y == ',', &y);
        s[0] = x; t[0] = y;
        if (vx_wcsicmp(s, t)) return FALSE;
    } while (x);
    return TRUE;
}

static void *message_part(HCRYPTMSG m, DWORD what, DWORD *n)
{
    void *p;
    *n = 0;
    if (!CryptMsgGetParam(m, what, 0, NULL, n) || !*n || !(p = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, (SIZE_T)*n + 1))) return NULL;
    if (CryptMsgGetParam(m, what, 0, p, n)) return p;
    HeapFree(GetProcessHeap(), 0, p);
    return NULL;
}

/* What is signed are the signer's attributes, and one of them is the hash of the content: is it this content's? (Whether
 * CMSG_CTRL_VERIFY_SIGNATURE looks at that itself is not documented; Wine's does not.) SHA-256, like the hashes in the
 * package: Windows wants both to be the same. The hash is of the content without the few bytes in front that say what it
 * is and how long (PKCS #7, 9.3), which crypt32 may give along. */
static BOOL about_this(HCRYPTMSG m, const BYTE *content, DWORD n)
{
    CRYPT_ATTRIBUTES *a;
    ULONGLONG want[12];                 /* a blob, then its bytes */
    CRYPT_DATA_BLOB *d = (CRYPT_DATA_BLOB *)want;
    BYTE now[SHA256_SIZE], in[SHA256_SIZE];
    DWORD i, k, front = 2, found = 0;
    BOOL ok = FALSE;
    if (n < 8 || !(a = message_part(m, CMSG_SIGNER_AUTH_ATTR_PARAM, &k))) return FALSE;     /* (signtool always has them) */
    if (content[1] & 0x80) front += content[1] & 0x7F;
    if (front < n && msix_hash(content, n, now) && msix_hash(content + front, n - front, in))
        for (i = 0; i < a->cAttr; i++) {
            if (vx_strcmp(a->rgAttr[i].pszObjId, szOID_RSA_messageDigest) || found++) continue;
            k = sizeof(want);
            ok = a->rgAttr[i].cValue == 1 && CryptDecodeObject(X509_ASN_ENCODING, X509_OCTET_STRING, a->rgAttr[i].rgValue[0].pbData,
                                                               a->rgAttr[i].rgValue[0].cbData, 0, want, &k) &&
                 d->cbData == SHA256_SIZE && (same(d->pbData, now, SHA256_SIZE) || same(d->pbData, in, SHA256_SIZE));
        }
    HeapFree(GetProcessHeap(), 0, a);
    return ok && found == 1;
}

/* does this PC trust who signed it? */
static int trusted(PCCERT_CONTEXT cert, HCERTSTORE with)
{
    static char usage[] = szOID_PKIX_KP_CODE_SIGNING;
    LPSTR one = usage;
    CERT_CHAIN_PARA para;
    PCCERT_CHAIN_CONTEXT chain;
    DWORD e;
    vx_memset(&para, 0, sizeof(para));
    para.cbSize = sizeof(para);
    para.RequestedUsage.dwType = USAGE_MATCH_TYPE_AND;
    para.RequestedUsage.Usage.cUsageIdentifier = 1;
    para.RequestedUsage.Usage.rgpszUsageIdentifier = &one;
    if (!CertGetCertificateChain(NULL, cert, NULL, with, &para, CERT_CHAIN_REVOCATION_CHECK_CHAIN_EXCLUDE_ROOT, NULL, &chain)) return SIGNED_UNKNOWN;
    e = chain->TrustStatus.dwErrorStatus;
    CertFreeCertificateChain(chain);
    /* (not being able to ask whether it was withdrawn is no reason against it, as for Windows) */
    e &= ~(DWORD)(CERT_TRUST_REVOCATION_STATUS_UNKNOWN | CERT_TRUST_IS_OFFLINE_REVOCATION | CERT_TRUST_IS_NOT_TIME_NESTED);
    if (!e) return SIGNED_WELL;
    if (e & (CERT_TRUST_IS_REVOKED | 0x04000000 /* CERT_TRUST_IS_EXPLICIT_DISTRUST */)) return SIGNED_REVOKED;
    if (e & (CERT_TRUST_IS_NOT_SIGNATURE_VALID | CERT_TRUST_IS_NOT_VALID_FOR_USAGE)) return SIGNED_BADLY;
    return e == CERT_TRUST_IS_NOT_TIME_VALID ? SIGNED_EXPIRED : SIGNED_UNKNOWN;
}

int msix_signature(const BYTE *p7x, DWORD n, const BYTE *map_hash, const BYTE *types_hash, WCHAR *subject, SIZE_T csubject,
                   WCHAR *who, SIZE_T cwho)
{
    HCRYPTMSG m;
    HCERTSTORE store = NULL;
    CERT_INFO *info = NULL;
    PCCERT_CONTEXT cert = NULL;
    BYTE *content = NULL;
    const BYTE *h;
    char *type = NULL;
    DWORD k, nc;
    int r = SIGNED_BADLY;
    subject[0] = who[0] = 0;
    if (n < 8 || !same(p7x, (const BYTE *)"PKCX", 4) ||
        !(m = CryptMsgOpenToDecode(X509_ASN_ENCODING | PKCS_7_ASN_ENCODING, 0, 0, 0, NULL, NULL))) return r;
    if (CryptMsgUpdate(m, p7x + 4, n - 4, TRUE) && (type = message_part(m, CMSG_INNER_CONTENT_TYPE_PARAM, &k)) &&
        !vx_strcmp(type, "1.3.6.1.4.1.311.2.1.4") && (content = message_part(m, CMSG_CONTENT_PARAM, &nc)) &&
        (h = hash_of(content, nc, "AXBM")) && same(h, map_hash, SHA256_SIZE) &&
        (h = hash_of(content, nc, "AXCT")) && same(h, types_hash, SHA256_SIZE) &&
        (info = message_part(m, CMSG_SIGNER_CERT_INFO_PARAM, &k)) &&
        (store = CertOpenStore(CERT_STORE_PROV_MSG, X509_ASN_ENCODING | PKCS_7_ASN_ENCODING, 0, 0, m)) &&
        (cert = CertGetSubjectCertificateFromStore(store, X509_ASN_ENCODING | PKCS_7_ASN_ENCODING, info)) &&
        CryptMsgControl(m, 0, CMSG_CTRL_VERIFY_SIGNATURE, cert->pCertInfo) && about_this(m, content, nc)) {
        CertNameToStrW(X509_ASN_ENCODING, &cert->pCertInfo->Subject, CERT_X500_NAME_STR | CERT_NAME_STR_REVERSE_FLAG, subject, (DWORD)csubject);
        CertGetNameStringW(cert, CERT_NAME_SIMPLE_DISPLAY_TYPE, 0, NULL, who, (DWORD)cwho);
        r = trusted(cert, store);
    }
    if (cert) CertFreeCertificateContext(cert);
    if (store) CertCloseStore(store, 0);
    if (info) HeapFree(GetProcessHeap(), 0, info);
    if (content) HeapFree(GetProcessHeap(), 0, content);
    if (type) HeapFree(GetProcessHeap(), 0, type);
    CryptMsgClose(m);
    return r;
}
