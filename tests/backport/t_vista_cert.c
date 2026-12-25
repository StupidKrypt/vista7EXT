/* crypt32: CertSelectCertificateChains, CertFreeCertificateChainList, CryptExportPublicKeyInfoFromBCryptKeyHandle.
 * What is expected is what Windows 7's own crypt32.dll chose among these certificates. */
#include "bp.h"
#include <wincrypt.h>
#include <bcrypt.h>
#include "certs.h"
#define cr L"crypt32.dll"

typedef struct { DWORD type, n; void **p; } CRIT;
typedef struct { HCERTCHAINENGINE e; FILETIME *t; HCERTSTORE add; void *para; DWORD flags; } HOW;
typedef BOOL (WINAPI *sel_t)(const GUID *, DWORD, const HOW *, DWORD, const CRIT *, HCERTSTORE, DWORD *, PCCERT_CHAIN_CONTEXT **);
static sel_t g_sel;
static void (WINAPI *g_freelist)(PCCERT_CHAIN_CONTEXT *);
static typeof(CertGetNameStringW) *g_name;
static typeof(CertFreeCertificateChain) *g_freechain;
static WCHAR g_got[400];

/* who is chosen, the first letters of the names in order; 'e' and so on */
static const WCHAR *chosen(DWORD flags, const HOW *how, DWORD n, const CRIT *q, HCERTSTORE st)
{
    PCCERT_CHAIN_CONTEXT *l = NULL;
    DWORD k = 0xEE, i, at = 0;
    if (!g_sel(NULL, flags, how, n, q, st, &k, &l)) return L"(failed)";
    if (!l) return L"(no list)";
    for (i = 0; i < k; i++) {
        WCHAR w[64];
        g_name(l[i]->rgpChain[0]->rgpElement[0]->pCertContext, CERT_NAME_SIMPLE_DISPLAY_TYPE, 0, NULL, w, 64);
        if (at < 390) { g_got[at++] = w[0]; if (w[0] == 't') g_got[at++] = w[4]; }
        g_freechain(l[i]);
    }
    g_got[at] = 0;
    g_freelist(l);
    return g_got;
}
static void expect(int line, const WCHAR *got, const WCHAR *want)
{
    if (vx_wcscmp(got, want)) INFO(L"  line %d: '%s', not '%s'\r\n", line, got, want);
    bp_check(!vx_wcscmp(got, want), "the right certificates", line, 0);
}
#define IS(call, want) expect(__LINE__, call, want)

static void t_select(void)
{
#define C(n) { c_##n, sizeof(c_##n) }
    /* V: the root, a, d d, s: made by itself, b, e, g: expired; o: from 2050 on */
    static const struct { const BYTE *b; DWORD n; } all[] = { C(eps), C(ca), C(gamma), C(dold), C(alpha), C(dnew), C(self), C(beta) };
    static const struct { const BYTE *b; DWORD n; } tw[] = { C(w1a), C(w1b), C(w2a), C(w2b), C(w3a), C(w3b), C(w4a), C(w4b), C(w5a), C(w5b), C(w6a), C(w6b), C(w7a), C(w7b), C(w8a), C(w8b), C(w9a), C(w9b) };
    static const struct { DWORD flags; const WCHAR *who; } fl[] = { { 0, L"Vaddsbe" }, { 1, L"Vaddsbeg" }, { 2, L"" }, { 4, L"addbe" }, { 8, L"ab" }, { 0x10, L"a" }, { 0x20, L"b" }, { 0x40, L"" }, { 0x80, L"Vaddsbe" }, { 0x18, L"a" }, { 0x30, L"" } };
    FN(cr, CertOpenStore, HCERTSTORE, (LPCSTR, DWORD, HCRYPTPROV_LEGACY, DWORD, const void *));
    FN(cr, CertCloseStore, BOOL, (HCERTSTORE, DWORD));
    FN(cr, CertAddEncodedCertificateToStore, BOOL, (HCERTSTORE, DWORD, const BYTE *, DWORD, DWORD, PCCERT_CONTEXT *));
    FN(cr, CertSetCertificateContextProperty, BOOL, (PCCERT_CONTEXT, DWORD, DWORD, const void *));
    FN(cr, CertGetNameStringW, DWORD, (PCCERT_CONTEXT, DWORD, DWORD, void *, LPWSTR, DWORD));
    FN(cr, CertFreeCertificateChain, void, (PCCERT_CHAIN_CONTEXT));
    FN(cr, CertSelectCertificateChains, BOOL, (const GUID *, DWORD, const HOW *, DWORD, const CRIT *, HCERTSTORE, DWORD *, PCCERT_CHAIN_CONTEXT **));
    FN(cr, CertFreeCertificateChainList, void, (PCCERT_CHAIN_CONTEXT *));
    PCCERT_CONTEXT cc[8];
    HCERTSTORE st, t;
    PCCERT_CHAIN_CONTEXT *l = (void *)0x11;
    void *a[2], *b[1];
    CRIT q[2];
    CRYPT_KEY_PROV_INFO k = { L"c", L"VX No Provider", PROV_RSA_FULL, 0, 0, NULL, AT_SIGNATURE };
    BYTE bits[2] = { 0, 0 }, der[] = { 3, 2, 7, 0x80 };
    CERT_EXTENSION e = { "2.5.29.15", TRUE, { 1, bits } };
    CERT_RDN_ATTR at[2];
    CERT_RDN rdn = { 1, at };
    CERT_NAME_BLOB name;
    CERT_PUBLIC_KEY_INFO pub;
    struct { WORD n; WORD *p; } sig;
    WORD s[2];
    DWORD n = 0xEE;
    unsigned i;
    BYTE para[128];
    HOW how = { NULL, NULL, NULL, para, 0 };
    if (!pCertSelectCertificateChains || !pCertFreeCertificateChainList || (bp_builtin(cr) && !bp_vx)) return;
    g_sel = pCertSelectCertificateChains; g_freelist = pCertFreeCertificateChainList; g_name = (void *)pCertGetNameStringW; g_freechain = (void *)pCertFreeCertificateChain;
    st = pCertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0, CERT_STORE_CREATE_NEW_FLAG, NULL);
    for (i = 0; i < 8; i++) OK(pCertAddEncodedCertificateToStore(st, X509_ASN_ENCODING, all[i].b, all[i].n, CERT_STORE_ADD_ALWAYS, &cc[i]));
    OK(pCertSetCertificateContextProperty(cc[4], CERT_KEY_PROV_INFO_PROP_ID, 0, &k));
    k.dwKeySpec = AT_KEYEXCHANGE; k.pwszProvName = L"Microsoft Enhanced RSA and AES Cryptographic Provider"; k.dwProvType = PROV_RSA_AES;
    OK(pCertSetCertificateContextProperty(cc[7], CERT_KEY_PROV_INFO_PROP_ID, 0, &k));
    for (i = 0; i < sizeof(fl) / sizeof(*fl); i++) IS(chosen(fl[i].flags, NULL, 0, NULL, st), fl[i].who);
#define ONE(t, x) (a[0] = (void *)(x), q[0].type = t, q[0].n = 1, q[0].p = a, chosen(0x81, NULL, 1, q, st))
    IS(ONE(1, "1.3.6.1.5.5.7.3.2"), L"Vaddseg"); IS(ONE(1, "1.3.6.1.5.5.7.3.3"), L"Vddsbeg"); IS(ONE(1, "1.2.3"), L"Vddseg");
    bits[0] = 0x80; IS(ONE(2, &e), L"addseg"); IS(ONE(5, &e), L""); bits[0] = 0x20; IS(ONE(2, &e), L"ddsbeg"); bits[0] = 0xA0; IS(ONE(2, &e), L"ddseg");
    e.Value.cbData = 0; IS(ONE(2, &e), L"Vaddsbeg"); IS(ONE(5, &e), L"Vab");
    e.Value.cbData = 4; e.Value.pbData = der; IS(ONE(5, &e), L"a"); e.fCritical = FALSE; IS(ONE(5, &e), L"a");
    e.pszObjId = "2.5.29.32"; e.Value.cbData = 0; IS(ONE(5, &e), L"b"); e.fCritical = TRUE; IS(ONE(5, &e), L""); e.pszObjId = "1.2.3"; IS(ONE(5, &e), L"");
    IS(ONE(4, L"vx no provider"), L"a"); IS(ONE(4, L"nobody"), L"");
    if (!bp_builtin(cr)) { IS(ONE(3, "1.2.3.4"), L"Vsb"); IS(ONE(3, "1.2.3.5"), L"Vs"); }
    IS(ONE(6, L"ALPHA.VXTEST"), L"a"); IS(ONE(6, L"x.wild.vxtest"), L"a"); IS(ONE(6, L"x.y.wild.vxtest"), L""); IS(ONE(6, L"beta.vxtest"), L"b"); IS(ONE(6, L"other.test"), L"");
    if (!bp_builtin(cr)) IS(ONE(6, L"delta"), L"dd");
    vx_memset(at, 0, sizeof(at));
    at[0].pszObjId = "2.5.4.10"; at[0].Value.pbData = (BYTE *)L"Fruit"; at[0].Value.cbData = 10;
    if (!bp_builtin(cr)) {
        IS(ONE(8, &rdn), L"ab"); at[0].dwValueType = CERT_RDN_UTF8_STRING; IS(ONE(8, &rdn), L"ab"); at[0].dwValueType = CERT_RDN_PRINTABLE_STRING; IS(ONE(8, &rdn), L""); at[0].dwValueType = 0;
        at[0].Value.pbData = (BYTE *)L"fruit"; IS(ONE(8, &rdn), L"");
        at[0].Value.pbData = (BYTE *)L"VistaExt"; at[0].Value.cbData = 16; IS(ONE(8, &rdn), L"V"); IS(ONE(7, &rdn), L"Vaddbeg");
    }
    name = cc[1]->pCertInfo->Subject; IS(ONE(9, &name), L"Vaddbeg"); name = cc[6]->pCertInfo->Subject; IS(ONE(9, &name), L"s"); name = cc[4]->pCertInfo->Subject; IS(ONE(9, &name), L"");
    pub = cc[7]->pCertInfo->SubjectPublicKeyInfo; IS(ONE(10, &pub), L"b");
    sig.n = 1; sig.p = s; s[0] = 0x0104; IS(ONE(11, &sig), L"Vaddsbeg"); s[0] = 0x0401; IS(ONE(11, &sig), L""); s[0] = 0x0102; IS(ONE(11, &sig), L""); s[1] = 0x0104; sig.n = 2; IS(ONE(11, &sig), L"Vaddsbeg"); sig.n = 0; IS(ONE(11, &sig), L"Vaddsbeg");
    /* one of several values, all of several criteria */
    a[0] = "1.3.6.1.5.5.7.3.2"; a[1] = "1.3.6.1.5.5.7.3.3"; q[0].type = 1; q[0].n = 2; IS(chosen(0, NULL, 1, q, st), L"Vaddsbe");
    b[0] = L"alpha.vxtest"; q[1].type = 6; q[1].n = 1; q[1].p = b; IS(chosen(0, NULL, 2, q, st), L"a");
    q[0].n = 0; q[0].p = NULL; IS(chosen(0, NULL, 1, q, st), L"Vddse");
    /* our own way to build the chains */
    vx_memset(para, 0, sizeof(para)); *(DWORD *)para = sizeof(CERT_CHAIN_PARA);
    IS(chosen(0, &how, 0, NULL, st), L"Vaddsbe");
    if (bp_vx && bp_vista_only()) { *(DWORD *)para = sizeof(para); *(void **)(para + (sizeof(void *) == 8 ? 80 : 44)) = para; FAILS(g_sel(NULL, 0, &how, 0, NULL, st, &n, &l), ERROR_NOT_SUPPORTED); }
    /* the renewed form of a certificate counts once: with a template, the same one, for the same names */
    t = pCertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0, CERT_STORE_CREATE_NEW_FLAG, NULL);
    IS(chosen(0, NULL, 0, NULL, t), L"");
    for (i = 0; i < sizeof(tw) / sizeof(*tw); i++) OK(pCertAddEncodedCertificateToStore(t, X509_ASN_ENCODING, tw[i].b, tw[i].n, CERT_STORE_ADD_ALWAYS, NULL));
    chosen(0x80, NULL, 0, NULL, t); EQ(vx_wcslen(g_got), 36);
    chosen(0, NULL, 0, NULL, t); EQ(vx_wcslen(g_got), 26); EQ(g_got[1], '9');
    for (i = 1; i <= 9; i++) { unsigned j, c = 0; for (j = 1; j < 26; j += 2) if (g_got[j] == '0' + (WCHAR)i) c++; EQ(c, i == 1 || i == 3 || i == 7 || i == 8 ? 2 : 1); }
    pCertCloseStore(t, 0);
    t = pCertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0, CERT_STORE_CREATE_NEW_FLAG, NULL);
    OK(pCertAddEncodedCertificateToStore(t, X509_ASN_ENCODING, c_soon, sizeof(c_soon), CERT_STORE_ADD_ALWAYS, NULL));
    IS(chosen(0, NULL, 0, NULL, t), L""); IS(chosen(1, NULL, 0, NULL, t), L"s"); pCertCloseStore(t, 0);       /* not valid yet */
    n = 0xEE;
    FAILS(g_sel(NULL, 0x100, NULL, 0, NULL, st, &n, &l), ERROR_INVALID_PARAMETER); q[0].type = 99; FAILS(g_sel(NULL, 0, NULL, 1, q, st, &n, &l), ERROR_INVALID_PARAMETER);
    FAILS(g_sel(NULL, 0, NULL, 0, NULL, NULL, &n, &l), ERROR_INVALID_PARAMETER); EQ(n, 0xEE); EQ(l, 0x11);
    /* real roots are trusted ones */
    if (!bp_wine && (t = pCertOpenStore(CERT_STORE_PROV_SYSTEM_W, 0, 0, CERT_STORE_READONLY_FLAG | CERT_SYSTEM_STORE_LOCAL_MACHINE, L"Root"))) {
        n = 0; l = NULL; if (!g_sel(NULL, 2, NULL, 0, NULL, t, &n, &l)) { INFO(L"  real roots: %x\r\n", GetLastError()); n = 0; } else OK(n);          /* (7 to 8.1 refuse the whole store: a root with an old algorithm) */
        for (i = 0; i < n; i++) { OK(!(l[i]->TrustStatus.dwErrorStatus & 0x10021)); g_freechain(l[i]); }
        if (l) g_freelist(l);
        pCertCloseStore(t, 0);
    }
    pCertCloseStore(st, 0);
}

static void t_export(void)
{
    static const struct { const WCHAR *alg; ULONG bits; const char *oid; DWORD par, key; BYTE first; } t[] = { { L"RSA", 1024, "1.2.840.113549.1.1.1", 0, 140, 0x30 }, { L"ECDSA_P256", 256, "1.2.840.10045.2.1", 10, 65, 4 },
        { L"ECDSA_P384", 384, "1.2.840.10045.2.1", 7, 97, 4 }, { L"ECDH_P521", 521, "1.2.840.10045.2.1", 7, 133, 4 }, { L"RSA", 2048, "1.2.840.113549.1.1.1", 0, 270, 0x30 } };
    FN(cr, CryptExportPublicKeyInfoFromBCryptKeyHandle, BOOL, (BCRYPT_KEY_HANDLE, DWORD, const char *, DWORD, void *, CERT_PUBLIC_KEY_INFO *, DWORD *));
    HMODULE m = LoadLibraryW(L"bcrypt.dll");
    typeof(BCryptOpenAlgorithmProvider) *open = (void *)GetProcAddress(m, "BCryptOpenAlgorithmProvider");
    typeof(BCryptGenerateKeyPair) *make = (void *)GetProcAddress(m, "BCryptGenerateKeyPair");
    typeof(BCryptFinalizeKeyPair) *done = (void *)GetProcAddress(m, "BCryptFinalizeKeyPair");
    typeof(BCryptExportKey) *out = (void *)GetProcAddress(m, "BCryptExportKey");
    unsigned i, j;
    if (!pCryptExportPublicKeyInfoFromBCryptKeyHandle || (bp_wine && !bp_vx)) return;
    for (i = 0; i < sizeof(t) / sizeof(*t); i++) {
        BCRYPT_ALG_HANDLE a = NULL;
        BCRYPT_KEY_HANDLE k = NULL;
        BYTE raw[600], buf[600];
        CERT_PUBLIC_KEY_INFO *pi = (void *)buf;
        ULONG nr = 0;
        DWORD n = 0, full;
        if (open(&a, t[i].alg, NULL, 0) || make(a, &k, t[i].bits, 0) || done(k, 0)) { INFO(L"  no %s key here\r\n", t[i].alg); continue; }
        OK(pCryptExportPublicKeyInfoFromBCryptKeyHandle(k, X509_ASN_ENCODING, t[i].oid, 0, NULL, NULL, &n)); full = n; OK(n >= sizeof(*pi) + t[i].key);
        n--; FAILS(pCryptExportPublicKeyInfoFromBCryptKeyHandle(k, X509_ASN_ENCODING, t[i].oid, 0, NULL, pi, &n), ERROR_MORE_DATA); EQ(n, full);
        n = sizeof(buf); OK(pCryptExportPublicKeyInfoFromBCryptKeyHandle(k, X509_ASN_ENCODING, t[i].oid, 0, NULL, pi, &n)); EQ(n, full);
        OK(!vx_strcmp(pi->Algorithm.pszObjId, t[i].oid)); if (bp_vx || t[i].par) EQ(pi->Algorithm.Parameters.cbData, t[i].par);
        EQ(pi->PublicKey.cbData, t[i].key); EQ(pi->PublicKey.pbData[0], t[i].first); EQ(pi->PublicKey.cUnusedBits, 0);
        /* the key itself is in there */
        EQ(out(k, NULL, t[i].par ? L"ECCPUBLICBLOB" : L"RSAPUBLICBLOB", raw, sizeof(raw), &nr, 0), 0);
        { const BYTE *p = t[i].par ? raw + 8 : raw + 24 + ((ULONG *)raw)[2], *q = pi->PublicKey.pbData + (t[i].par ? 1 : t[i].bits == 1024 ? 7 : 9); DWORD len = t[i].par ? t[i].key - 1 : t[i].bits / 8; for (j = 0; j < len && p[j] == q[j]; j++) { } EQ(j, len); }
        if (!bp_wine && bp_vx) { OK(pCryptExportPublicKeyInfoFromBCryptKeyHandle(k, X509_ASN_ENCODING, NULL, 0, NULL, NULL, &n)); EQ(n, full); OK(!pCryptExportPublicKeyInfoFromBCryptKeyHandle(k, X509_ASN_ENCODING, t[i].par ? "1.2.840.113549.1.1.1" : "1.2.840.10045.2.1", 0, NULL, NULL, &n)); }
        FAILS(pCryptExportPublicKeyInfoFromBCryptKeyHandle(k, X509_ASN_ENCODING, "1.3.6.1.4.1.311.10.99", 0, NULL, NULL, &n), ERROR_NOT_SUPPORTED);
    }
    if (bp_vx && bp_vista_only()) FAILS(pCryptExportPublicKeyInfoFromBCryptKeyHandle(NULL, X509_ASN_ENCODING, NULL, 0, NULL, NULL, NULL), ERROR_INVALID_PARAMETER);
}

void t_cert(void) { t_select(); t_export(); }
