/* tls.c - one TLS connection, with BearSSL (third_party/bearssl, MIT licence).
 *
 * The caller (secvx.c) moves the bytes; BearSSL's engine turns records into
 * text and back. TLS 1.0 to 1.2 with BearSSL's whole list of cipher suites,
 * AES-GCM and ChaCha20 with forward secrecy first. A session is kept for later
 * connections to the same server for five minutes; then its certificate is
 * looked at again.
 * RFC 5246 (TLS 1.2), sections 6.2 (records) and 7.2.1 (close_notify). */
#include "secvx_int.h"

BOOLEAN NTAPI SystemFunction036(PVOID buf, ULONG n);      /* RtlGenRandom (advapi32) */

size_t strlen(const char *s) { return vx_strlen(s); }      /* (BearSSL's only need that is not in libvxcommon) */

/* ---- the cipher suites ------------------------------------------------------
 * In the order they are offered (order() may exchange the first two kinds): forward secrecy and authenticated encryption
 * first; CBC, and RSA without forward secrecy, for old servers. Not 3DES: its
 * 64-bit blocks can be broken on a long connection ("Sweet32", CVE-2016-2183),
 * and Chrome (93) and Firefox (93) dropped it. Not BearSSL's other ones
 * (static ECDH, CCM): no web server asks for those. */
enum { CHACHA, GCM128, GCM256, CBC128, CBC256 };
static const struct { const WCHAR *name; DWORD bits, block, alg; } g_cipher[] = {
    { L"CHACHA20_POLY1305", 256, 0, CALG_AES_256 },       /* (there is no CALG_ number for it) */
    { L"AES", 128, 16, CALG_AES_128 }, { L"AES", 256, 16, CALG_AES_256 },
    { L"AES", 128, 16, CALG_AES_128 }, { L"AES", 256, 16, CALG_AES_256 } };
static const WCHAR *const g_label[] = { L"CHACHA20_POLY1305", L"AES_128_GCM", L"AES_256_GCM", L"AES_128_CBC", L"AES_256_CBC" };
enum { RSA, ECDHE_RSA, ECDHE_ECDSA };
static const WCHAR *const g_kx[] = { L"RSA", L"ECDHE_RSA", L"ECDHE_ECDSA" };
static const struct { USHORT id, hash; BYTE kx, cipher; } g_suite[] = {
    { 0xCCA9, 256, ECDHE_ECDSA, CHACHA }, { 0xCCA8, 256, ECDHE_RSA, CHACHA },
    { 0xC02B, 256, ECDHE_ECDSA, GCM128 }, { 0xC02F, 256, ECDHE_RSA, GCM128 }, { 0xC02C, 384, ECDHE_ECDSA, GCM256 }, { 0xC030, 384, ECDHE_RSA, GCM256 },
    { 0xC023, 256, ECDHE_ECDSA, CBC128 }, { 0xC027, 256, ECDHE_RSA, CBC128 }, { 0xC024, 384, ECDHE_ECDSA, CBC256 }, { 0xC028, 384, ECDHE_RSA, CBC256 },
    { 0xC009, 160, ECDHE_ECDSA, CBC128 }, { 0xC013, 160, ECDHE_RSA, CBC128 }, { 0xC00A, 160, ECDHE_ECDSA, CBC256 }, { 0xC014, 160, ECDHE_RSA, CBC256 },
    { 0x009C, 256, RSA, GCM128 }, { 0x009D, 384, RSA, GCM256 }, { 0x003C, 256, RSA, CBC128 }, { 0x003D, 256, RSA, CBC256 },
    { 0x002F, 160, RSA, CBC128 }, { 0x0035, 160, RSA, CBC256 } };
#define SUITES (sizeof(g_suite) / sizeof(g_suite[0]))
enum { N_CHACHA = 2, N_GCM = 4 };                         /* (at the start of the list) */
_Static_assert(sizeof(g_suite) / sizeof(g_suite[0]) == 20, "the order below counts on the first six");

/* The order they are offered in. A processor that has AES and the multiplication of GCM as instructions (since 2010) does
 * AES-GCM eight times as fast as ChaCha20 (tests: 4900 against 600 MB/s); without them ChaCha20 is nine times as fast. */
static void order(uint16_t *ids)
{
    unsigned a = 1, b, c, d, i, first = 0;
    __asm__ volatile ("cpuid" : "+a"(a), "=b"(b), "=c"(c), "=d"(d));
    if ((c & 0x2000002) == 0x2000002) first = N_CHACHA;                       /* AES-NI, PCLMULQDQ */
    for (i = 0; i < SUITES; i++) ids[i] = g_suite[i].id;
    if (!first) return;
    for (i = 0; i < N_GCM; i++) ids[i] = g_suite[N_CHACHA + i].id;
    for (i = 0; i < N_CHACHA; i++) ids[N_GCM + i] = g_suite[i].id;
}

static unsigned suite(tls *t)
{
    unsigned i;
    for (i = 0; i < SUITES - 1 && g_suite[i].id != t->cc.eng.session.cipher_suite; i++) ;
    return i;
}

static DWORD protocol(tls *t)                             /* SP_PROT_..._CLIENT */
{
    return t->cc.eng.session.version == BR_TLS12 ? 0x800 : t->cc.eng.session.version == BR_TLS11 ? 0x200 : 0x80;
}

static BOOL is_address(const WCHAR *h)                    /* 1.2.3.4 or an IPv6 address: not for the SNI extension */
{
    BOOL digits = TRUE;
    int colons = 0;
    const WCHAR *p;
    if (!h || !h[0] || h[0] == '[') return TRUE;
    for (p = h; *p; p++) {
        if (*p == ':') { if (++colons >= 2) return TRUE; continue; }
        if (*p != '.' && (*p < '0' || *p > '9')) digits = FALSE;
    }
    return colons == 1 || digits;
}

static WCHAR *copy_clean_host(const WCHAR *host)
{
    SIZE_T n, i, port = 0;
    int colons = 0;
    WCHAR *out;
    if (!host || !host[0]) return NULL;
    n = vx_wcslen(host);
    for (i = 0; i < n; i++) if (host[i] == ':') colons++;
    /* Strip single trailing :port (host:443 or [::1]:443) for cert & SNI matching */
    if (colons == 1 || (host[0] == '[' && colons >= 2)) {
        for (i = n; i > 0 && host[i - 1] >= '0' && host[i - 1] <= '9'; i--) ;
        if (i > 0 && i < n && host[i - 1] == ':' && (colons == 1 || (i >= 2 && host[i - 2] == ']')))
            port = i - 1;
    }
    if (port) n = port;
    if (n >= 2 && host[0] == '[' && host[n - 1] == ']') { host++; n -= 2; }
    out = HeapAlloc(GetProcessHeap(), 0, (n + 1) * sizeof(WCHAR));
    if (!out) return NULL;
    vx_memcpy(out, host, n * sizeof(WCHAR));
    out[n] = 0;
    return out;
}

/* ---- 32-entry client TLS session resumption cache -------------------------- */
#define SESS_CAP 32
#define ALPN_SIG 272                            /* (all of alpn_buf: two lists that differ must not look the same) */
typedef struct {
    BOOL used;
    char key[260];
    char alpn_sig[ALPN_SIG];
    DWORD lowest, flags, tick, lru;
    PCCERT_CONTEXT leaf;
    br_ssl_session_parameters sp;
} sess_entry;
static sess_entry g_sess[SESS_CAP];
static SRWLOCK g_sess_lock = SRWLOCK_INIT;
static DWORD g_sess_clock;

static void parse_alpn(tls *t, const BYTE *blob, DWORD len)
{
    DWORD total, off = 4, buf_used = 0;
    if (!blob || len < 10) return;
    total = *(const DWORD *)blob;
    if (total > len - 4) total = len - 4;
    while (off + 6 <= 4 + total && t->alpn_count < 16) {
        DWORD ext = *(const DWORD *)(blob + off);
        WORD lsize = *(const WORD *)(blob + off + 4);
        DWORD end = off + 6 + lsize, k = off + 6;
        if (end > 4 + total) break;
        if (ext == 2 || ext == 1) {                       /* SecApplicationProtocolNegotiationExt_ALPN (or legacy 1) */
            while (k < end && t->alpn_count < 16) {
                BYTE plen = blob[k++];
                if (!plen || k + plen > end) break;
                if (plen < 64 && buf_used + plen + 1 <= sizeof(t->alpn_buf)) {
                    char *dst = t->alpn_buf + buf_used;
                    vx_memcpy(dst, blob + k, plen);
                    dst[plen] = 0;
                    t->alpn_ptrs[t->alpn_count++] = dst;
                    buf_used += plen + 1;
                }
                k += plen;
            }
            break;
        }
        off = end;
    }
}

static void build_alpn_sig(const tls *t, char *sig, DWORD cap)
{
    DWORD pos = 0;
    int i;
    for (i = 0; i < t->alpn_count && pos + 2 < cap; i++) {
        SIZE_T l = vx_strlen(t->alpn_ptrs[i]);
        if (pos + l + 2 >= cap) break;
        if (i) sig[pos++] = ',';
        vx_memcpy(sig + pos, t->alpn_ptrs[i], l);
        pos += (DWORD)l;
    }
    sig[pos] = 0;
}

static BOOL sess_lookup(const tls *t, const char *sig, br_ssl_session_parameters *sp, PCCERT_CONTEXT *leaf)
{
    DWORD now = GetTickCount(), i;
    BOOL hit = FALSE;
    *leaf = NULL;
    if (!t->sni[0] || t->certs.manual) return FALSE;
    AcquireSRWLockShared(&g_sess_lock);
    for (i = 0; i < SESS_CAP; i++) {
        const sess_entry *e = &g_sess[i];
        if (!e->used || !e->sp.session_id_len) continue;
        if (now - e->tick >= 300000U) continue;
        if (e->lowest == t->lowest && e->flags == (t->flags & 0xFFFFU) &&
            !vx_stricmp(e->key, t->sni) && !vx_strcmp(e->alpn_sig, sig)) {
            *sp = e->sp;
            if (e->leaf) *leaf = CertDuplicateCertificateContext(e->leaf);
            hit = TRUE;
            break;
        }
    }
    ReleaseSRWLockShared(&g_sess_lock);
    return hit;
}

static void sess_store(tls *t)
{
    char sig[ALPN_SIG];
    DWORD i, slot = 0, oldest = 0xFFFFFFFFU, now = GetTickCount();
    PCCERT_CONTEXT old_leaf = NULL;
    if (!t->sni[0] || t->certs.manual || !t->cc.eng.session.session_id_len) return;
    build_alpn_sig(t, sig, sizeof(sig));
    AcquireSRWLockExclusive(&g_sess_lock);
    g_sess_clock++;
    for (i = 0; i < SESS_CAP; i++)                        /* the secrets of those nobody takes again */
        if (g_sess[i].used && now - g_sess[i].tick >= 300000U) SecureZeroMemory(&g_sess[i].sp, sizeof(g_sess[i].sp));
    {
        DWORD free_slot = SESS_CAP, lru_slot = 0;
        slot = SESS_CAP;
        for (i = 0; i < SESS_CAP; i++) {
            sess_entry *e = &g_sess[i];
            if (e->used && e->lowest == t->lowest && e->flags == (t->flags & 0xFFFFU) &&
                !vx_stricmp(e->key, t->sni) && !vx_strcmp(e->alpn_sig, sig)) { slot = i; break; }
            if ((!e->used || now - e->tick >= 300000U) && free_slot == SESS_CAP) free_slot = i;
            if (e->used && e->lru < oldest) { oldest = e->lru; lru_slot = i; }
        }
        if (slot == SESS_CAP) slot = (free_slot < SESS_CAP) ? free_slot : lru_slot;
    }
    if (t->resumed && !t->certs.store) {
        /* continued, without a certificate: what is kept stays as old as it is, so that the certificate is looked at again
         * after five minutes even if there is always another connection */
        if (g_sess[slot].used && !vx_stricmp(g_sess[slot].key, t->sni)) g_sess[slot].lru = g_sess_clock;
        ReleaseSRWLockExclusive(&g_sess_lock);
        return;
    }
    old_leaf = g_sess[slot].leaf;
    g_sess[slot].used = TRUE;
    vx_strcpyn(g_sess[slot].key, t->sni, sizeof(g_sess[slot].key));
    vx_strcpyn(g_sess[slot].alpn_sig, sig, sizeof(g_sess[slot].alpn_sig));
    g_sess[slot].lowest = t->lowest;
    g_sess[slot].flags = t->flags & 0xFFFFU;
    g_sess[slot].tick = now;
    g_sess[slot].lru = g_sess_clock;
    g_sess[slot].leaf = t->certs.leaf ? CertDuplicateCertificateContext(t->certs.leaf) : NULL;
    br_ssl_engine_get_session_parameters(&t->cc.eng, &g_sess[slot].sp);
    ReleaseSRWLockExclusive(&g_sess_lock);
    if (old_leaf) CertFreeCertificateContext(old_leaf);
}

static void sess_forget(const tls *t)
{
    char sig[ALPN_SIG];
    DWORD i;
    PCCERT_CONTEXT freed = NULL;
    if (!t->sni[0]) return;
    build_alpn_sig(t, sig, sizeof(sig));
    AcquireSRWLockExclusive(&g_sess_lock);
    for (i = 0; i < SESS_CAP; i++) {
        sess_entry *e = &g_sess[i];
        if (e->used && e->lowest == t->lowest && e->flags == (t->flags & 0xFFFFU) &&
            !vx_stricmp(e->key, t->sni) && !vx_strcmp(e->alpn_sig, sig)) {
            freed = e->leaf;
            SecureZeroMemory(e, sizeof(*e));
            break;
        }
    }
    ReleaseSRWLockExclusive(&g_sess_lock);
    if (freed) CertFreeCertificateContext(freed);
}

/* The server asks for the user's certificate: none is sent, and it is noted.
 * Most servers go on without; one that does not ends the handshake. */
static void no_list(const br_ssl_client_certificate_class **p) { (void)p; }
/* (the length of the whole list is two bytes in the message, so 64 KB hold all names) */
static BYTE *names_room(tls *t, DWORD n)
{
    BYTE *b;
    if (n > 0x40000 || t->names_len > 0x40000 - n) return NULL;
    b = t->names ? HeapReAlloc(GetProcessHeap(), 0, t->names, t->names_len + n) : HeapAlloc(GetProcessHeap(), 0, n);
    if (!b) return NULL;
    t->names = b;
    t->names_len += n;
    return b + t->names_len - n;
}
static void names_begin(const br_ssl_client_certificate_class **p) { tls *t = CONTAINING_RECORD(p, tls, asker); t->names_len = t->names_n = 0; }
static void name_begin(const br_ssl_client_certificate_class **p, size_t n)
{
    tls *t = CONTAINING_RECORD(p, tls, asker);
    BYTE *b = names_room(t, sizeof(DWORD));
    DWORD none = 0;
    (void)n;                                              /* (what comes counts, not what was announced) */
    if (b) { vx_memcpy(b, &none, sizeof(none)); t->names_last = (DWORD)(b - t->names); t->names_n++; }
}
static void name_part(const br_ssl_client_certificate_class **p, const unsigned char *d, size_t n)
{
    tls *t = CONTAINING_RECORD(p, tls, asker);
    DWORD len;
    BYTE *b;
    if (!t->names_n || !(b = names_room(t, (DWORD)n))) return;
    vx_memcpy(b, d, n);
    vx_memcpy(&len, t->names + t->names_last, sizeof(len));
    len += (DWORD)n;
    vx_memcpy(t->names + t->names_last, &len, sizeof(len));
}

DWORD tls_issuers(tls *t, BYTE *out, const BYTE *at)
{
    DWORD i, from = 0, to = t->names_n * sizeof(CERT_NAME_BLOB), len;
    for (i = 0; i < t->names_n; i++) {
        vx_memcpy(&len, t->names + from, sizeof(len));
        if (out) {
            CERT_NAME_BLOB *b = (CERT_NAME_BLOB *)out + i;
            b->cbData = len;
            b->pbData = (BYTE *)at + to;
            vx_memcpy(out + to, t->names + from + sizeof(len), len);
        }
        from += sizeof(len) + len;
        to += len;
    }
    return to;
}
static void no_cert(const br_ssl_client_certificate_class **p, const br_ssl_client_context *cc, uint32_t types, br_ssl_client_certificate *c)
{
    (void)cc; (void)types;
    CONTAINING_RECORD(p, tls, asker)->asked = ASKED;
    vx_memset(c, 0, sizeof(*c));
}
/* (never called: no certificate, nothing to sign) */
static uint32_t no_keyx(const br_ssl_client_certificate_class **p, unsigned char *d, size_t *n) { (void)p; (void)d; (void)n; return 0; }
static size_t no_sign(const br_ssl_client_certificate_class **p, int hash, size_t hv, unsigned char *d, size_t n) { (void)p; (void)hash; (void)hv; (void)d; (void)n; return 0; }
static const br_ssl_client_certificate_class g_no_cert = { sizeof(void *), names_begin, name_begin, name_part, no_list, no_list, no_cert, no_keyx, no_sign };

tls *tls_new(const WCHAR *host, DWORD lowest, DWORD flags, BOOL manual, const BYTE *alpn_blob, DWORD alpn_len)
{
    tls *t = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*t));
    unsigned char seed[48];
    char sig[ALPN_SIG];
    DWORD i, n = 0;
    uint16_t ids[SUITES];
    br_ssl_session_parameters sp;
    BOOL ok, have_sess;
    if (!t) return NULL;
    InitializeCriticalSection(&t->cs);
    t->lowest = lowest;
    t->flags = flags;
    if (host && host[0] && !(t->host = copy_clean_host(host))) { tls_free(t); return NULL; }
    if (t->host && !is_address(t->host)) {
        SIZE_T hlen = vx_wcslen(t->host);
        if (hlen <= 255) {
            for (i = 0; i < hlen && t->host[i] < 128; i++) t->sni[i] = (char)t->host[i];
            t->sni[i < hlen ? 0 : i] = 0;
        }
    }
    if (alpn_blob && alpn_len) parse_alpn(t, alpn_blob, alpn_len);
    br_ssl_client_init_full(&t->cc, &t->mini, NULL, 0);
    order(ids);
    br_ssl_engine_set_suites(&t->cc.eng, ids, SUITES);
    certs_init(&t->certs, t->host ? t->host : L"", flags, manual);
    br_ssl_engine_set_x509(&t->cc.eng, &t->certs.vtable);
    br_ssl_engine_set_versions(&t->cc.eng, lowest, BR_TLS12);
    t->asker = &g_no_cert;
    br_ssl_client_set_client_certificate(&t->cc, &t->asker);
    br_ssl_engine_add_flags(&t->cc.eng, BR_OPT_NO_RENEGOTIATION);
    if (t->alpn_count > 0) br_ssl_engine_set_protocol_names(&t->cc.eng, t->alpn_ptrs, (size_t)t->alpn_count);
    br_ssl_engine_set_buffer(&t->cc.eng, t->buf, sizeof(t->buf), 1);
    ok = SystemFunction036(seed, sizeof(seed));
    if (ok) br_ssl_engine_inject_entropy(&t->cc.eng, seed, sizeof(seed));
    SecureZeroMemory(seed, sizeof(seed));
    build_alpn_sig(t, sig, sizeof(sig));
    have_sess = ok && sess_lookup(t, sig, &sp, &t->certs.leaf);
    if (have_sess) { br_ssl_engine_set_session_parameters(&t->cc.eng, &sp); t->resumed = TRUE; SecureZeroMemory(&sp, sizeof(sp)); }
    n = ok ? br_ssl_client_reset(&t->cc, t->sni[0] ? t->sni : NULL, have_sess ? 1 : 0) : 0;
    if (!n) { tls_free(t); return NULL; }
    return t;
}

void tls_free(tls *t)
{
    certs_free(&t->certs);
    if (t->host) HeapFree(GetProcessHeap(), 0, t->host);
    if (t->held) HeapFree(GetProcessHeap(), 0, t->held);
    if (t->names) HeapFree(GetProcessHeap(), 0, t->names);
    DeleteCriticalSection(&t->cs);
    SecureZeroMemory(t, sizeof(*t));                      /* (keys) */
    HeapFree(GetProcessHeap(), 0, t);
}

static SECURITY_STATUS why(tls *t)
{
    int e = br_ssl_engine_last_error(&t->cc.eng);
    if (t->failed) return t->failed;
    if (!e) return SEC_I_CONTEXT_EXPIRED;                 /* closed, as agreed */
    if (t->certs.status) return t->failed = t->certs.status;
    if (e >= BR_ERR_SEND_FATAL_ALERT) e -= BR_ERR_SEND_FATAL_ALERT;
    else if (e >= BR_ERR_RECV_FATAL_ALERT) {
        e -= BR_ERR_RECV_FATAL_ALERT;                     /* the server's alert (RFC 5246, 7.2) */
        return t->failed = e == BR_ALERT_PROTOCOL_VERSION ? SEC_E_UNSUPPORTED_FUNCTION : SEC_E_ILLEGAL_MESSAGE;
    }
    switch (e) {
    case BR_ERR_UNSUPPORTED_VERSION: case BR_ERR_BAD_VERSION: return t->failed = SEC_E_UNSUPPORTED_FUNCTION;
    case BR_ERR_BAD_MAC: return t->failed = t->done ? SEC_E_MESSAGE_ALTERED : SEC_E_DECRYPT_FAILURE;
    case BR_ERR_BAD_CIPHER_SUITE: case BR_ERR_INVALID_ALGORITHM: return t->failed = SEC_E_ALGORITHM_MISMATCH;
    case BR_ERR_NO_RANDOM: return t->failed = SEC_E_INTERNAL_ERROR;
    }
    if (e >= 32 && e < 64) return t->failed = SEC_E_CERT_UNKNOWN;
    return t->failed = t->done ? SEC_E_DECRYPT_FAILURE : SEC_E_ILLEGAL_MESSAGE;
}

/* what the engine wants to send; FALSE: no memory */
static BOOL drain(tls *t, unsigned char **out, DWORD *n)
{
    unsigned char *p, *b;
    size_t k;
    while ((p = br_ssl_engine_sendrec_buf(&t->cc.eng, &k)) != NULL) {
        b = *out ? HeapReAlloc(GetProcessHeap(), 0, *out, *n + k) : HeapAlloc(GetProcessHeap(), 0, k);
        if (!b) return FALSE;
        vx_memcpy(b + *n, p, k);
        *out = b;
        *n += (DWORD)k;
        br_ssl_engine_sendrec_ack(&t->cc.eng, k);
    }
    return TRUE;
}

/* The length of the whole record p starts with; 0: more needed; NO_RECORD: this is not TLS (RFC 5246, 6.2: a type of
 * 20 to 23, version 3.x, at most 2^14 + 2048 bytes). A web server without TLS or a hotel's sign-in page answers in plain
 * text, whose letters would be taken for a length: the program would wait for bytes that never come. */
#define NO_RECORD ((DWORD)-1)
static DWORD record(const unsigned char *p, DWORD n)
{
    DWORD k;
    if ((n && (p[0] < 20 || p[0] > 23)) || (n > 1 && p[1] != 3)) return NO_RECORD;
    if (n < 5) return 0;
    k = (DWORD)p[3] << 8 | p[4];
    if (k > 16384 + 2048) return NO_RECORD;
    return k + 5 <= n ? k + 5 : 0;
}

static BOOL feed(tls *t, const unsigned char *p, DWORD n)
{
    while (n) {
        size_t k;
        unsigned char *b = br_ssl_engine_recvrec_buf(&t->cc.eng, &k);
        if (!b) return FALSE;
        if (k > n) k = n;
        vx_memcpy(b, p, k);
        br_ssl_engine_recvrec_ack(&t->cc.eng, k);
        p += k;
        n -= (DWORD)k;
    }
    return TRUE;
}

/* the handshake is done: how much a record adds to the text */
static void sizes(tls *t)
{
    unsigned c = g_suite[suite(t)].cipher;
    size_t k = 0;
    t->header = 5;
    if (c == CHACHA) t->trailer = 16;
    else if (c == GCM128 || c == GCM256) { t->header += 8; t->trailer = 16; }      /* (half of the nonce is sent) */
    else t->trailer = 2 * (5 + 16 + 48 + 16);             /* CBC: IV, MAC and padding; TLS 1.0: two records */
    t->trailer += 5 + 8 + 2 + 48;                         /* ("no renegotiation" may go before it) */
    if (t->trailer < 96) t->trailer = 96;
    br_ssl_engine_sendapp_buf(&t->cc.eng, &k);
    t->most = k && k < 16384 ? (DWORD)k : 16384;
}

SECURITY_STATUS tls_handshake(tls *t, BOOL supplied, const unsigned char *in, DWORD n, DWORD *used, unsigned char **out, DWORD *outlen)
{
    DWORD k;
    *used = 0;
    if (t->failed) return t->failed;
    if (t->held) {                                        /* told that the server wants a certificate, the program goes on without one */
        *used = t->held_used < n ? t->held_used : n;
        *out = t->held;
        *outlen = t->held_n;
        t->held = NULL;
        return SEC_I_CONTINUE_NEEDED;
    }
    while (n > *used && !(br_ssl_engine_current_state(&t->cc.eng) & (BR_SSL_SENDAPP | BR_SSL_CLOSED))) {
        if (!(k = record(in + *used, n - *used))) {
            if (!*used) return SEC_E_INCOMPLETE_MESSAGE;
            break;                                        /* the caller gets the rest back as "extra" */
        }
        if (k == NO_RECORD || (!feed(t, in + *used, k) && !(br_ssl_engine_current_state(&t->cc.eng) & BR_SSL_CLOSED))) {
            if (t->resumed) sess_forget(t);
            return t->failed = SEC_E_ILLEGAL_MESSAGE;
        }
        *used += k;
        if (!drain(t, out, outlen)) return SEC_E_INSUFFICIENT_MEMORY;
    }
    if (!drain(t, out, outlen)) return SEC_E_INSUFFICIENT_MEMORY;
    k = br_ssl_engine_current_state(&t->cc.eng);
    if (k & BR_SSL_CLOSED) {
        if (t->resumed) sess_forget(t);
        if (!br_ssl_engine_last_error(&t->cc.eng)) t->failed = SEC_E_ILLEGAL_MESSAGE;
        else why(t);
        return t->failed;
    }
    if (t->asked == ASKED) {
        /* As SChannel (seen on Windows 7): the program is told before anything is sent. Told only after the server has
         * refused, it often saw nothing but a broken connection: the server hangs up right behind its refusal. */
        t->asked = TOLD;
        if (!supplied && *outlen) {
            t->held = *out; t->held_n = *outlen; t->held_used = *used;
            *out = NULL; *outlen = 0;
            return SEC_I_INCOMPLETE_CREDENTIALS;
        }
    }
    if (!(k & BR_SSL_SENDAPP)) return SEC_I_CONTINUE_NEEDED;
    sizes(t);
    sess_store(t);
    t->done = TRUE;
    return SEC_E_OK;
}

SECURITY_STATUS tls_close(tls *t, unsigned char **out, DWORD *outlen)
{
    br_ssl_engine_close(&t->cc.eng);
    return drain(t, out, outlen) ? SEC_E_OK : SEC_E_INSUFFICIENT_MEMORY;
}

/* The three buffers are filled one after the other, so header and data are
 * always full and only the trailer gets shorter: programs send them as one
 * block, as the documentation shows it. */
SECURITY_STATUS tls_encrypt(tls *t, SecBuffer *head, SecBuffer *data, SecBuffer *trail)
{
    unsigned char *out = NULL, *p = data->pvBuffer;
    DWORD n = 0, left = data->cbBuffer, k;
    SECURITY_STATUS st = SEC_E_OK;
    if (!t->done) return SEC_E_INVALID_HANDLE;
    if (t->failed || (br_ssl_engine_current_state(&t->cc.eng) & BR_SSL_CLOSED))
        return t->failed ? t->failed : SEC_E_CONTEXT_EXPIRED;
    if (data->cbBuffer > t->most) return SEC_E_INVALID_TOKEN;
    if (head->cbBuffer < t->header || trail->cbBuffer < t->trailer) return SEC_E_BUFFER_TOO_SMALL;
    if (!drain(t, &out, &n)) st = SEC_E_INSUFFICIENT_MEMORY;
    do {
        size_t room;
        unsigned char *b = st ? NULL : br_ssl_engine_sendapp_buf(&t->cc.eng, &room);
        if (!b) {
            /* (closed by the server: an error here. "Closed, as agreed" is a success code, after which a program would
             * send its buffer, with the text in it as it was) */
            if (!st && (st = why(t)) >= 0) st = SEC_E_CONTEXT_EXPIRED;
            break;
        }
        k = left < room ? left : (DWORD)room;
        if (k) {
            vx_memcpy(b, p, k);
            br_ssl_engine_sendapp_ack(&t->cc.eng, k);
        }
        br_ssl_engine_flush(&t->cc.eng, !k);              /* (no text: an empty record) */
        if (!drain(t, &out, &n)) st = SEC_E_INSUFFICIENT_MEMORY;
        p += k;
        left -= k;
    } while (left && !st);
    if (!st && (n < t->header + data->cbBuffer || n - t->header - data->cbBuffer > trail->cbBuffer))
        st = n < t->header ? SEC_E_INTERNAL_ERROR : SEC_E_BUFFER_TOO_SMALL;
    if (!st) {
        head->cbBuffer = t->header;
        vx_memcpy(head->pvBuffer, out, t->header);
        if (data->cbBuffer) vx_memcpy(data->pvBuffer, out + t->header, data->cbBuffer);
        trail->cbBuffer = n - t->header - data->cbBuffer;
        if (trail->cbBuffer) vx_memcpy(trail->pvBuffer, out + t->header + data->cbBuffer, trail->cbBuffer);
    }
    if (out) HeapFree(GetProcessHeap(), 0, out);
    return st;
}

SECURITY_STATUS tls_decrypt(tls *t, unsigned char *rec, DWORD n, DWORD *reclen, unsigned char **plain, DWORD *plainlen)
{
    size_t k;
    unsigned char *b;
    BOOL ok;
    *plain = rec + t->header;                             /* where SChannel leaves it: .NET 2 counts on that */
    *plainlen = 0;
    if (!t->done) return SEC_E_INVALID_HANDLE;
    if (t->failed) return t->failed;
    if (!(*reclen = record(rec, n))) return SEC_E_INCOMPLETE_MESSAGE;
    if (*reclen == NO_RECORD) { *reclen = 0; return t->failed = SEC_E_DECRYPT_FAILURE; }
    ok = feed(t, rec, *reclen);
    while ((b = br_ssl_engine_recvapp_buf(&t->cc.eng, &k)) != NULL) {
        if (t->header + *plainlen + k > *reclen) return t->failed = SEC_E_DECRYPT_FAILURE;       /* (cannot be) */
        vx_memcpy(*plain + *plainlen, b, k);
        *plainlen += (DWORD)k;
        br_ssl_engine_recvapp_ack(&t->cc.eng, k);
    }
    if (*plainlen) return SEC_E_OK;
    if (!ok || (br_ssl_engine_current_state(&t->cc.eng) & BR_SSL_CLOSED)) return why(t);
    if (rec[0] == 21 && !(br_ssl_engine_current_state(&t->cc.eng) & BR_SSL_SENDAPP)) return SEC_I_CONTEXT_EXPIRED;      /* close_notify */
    return SEC_E_OK;
}

void tls_info(tls *t, SecPkgContext_ConnectionInfo *ci)
{
    unsigned i = suite(t), h = g_suite[i].hash;
    BOOL rsa = g_suite[i].kx == RSA;
    ci->dwProtocol = protocol(t);
    ci->aiCipher = g_cipher[g_suite[i].cipher].alg;
    ci->dwCipherStrength = g_cipher[g_suite[i].cipher].bits;
    ci->aiHash = h == 384 ? CALG_SHA_384 : h == 256 ? CALG_SHA_256 : CALG_SHA1;
    ci->dwHashStrength = h;
    ci->aiExch = rsa ? CALG_RSA_KEYX : 0xAE06 /* CALG_ECDHE */;
    ci->dwExchStrength = rsa ? 2048 : 256;
}

void tls_cipher(tls *t, SecPkgContext_CipherInfo *ci)
{
    unsigned i = suite(t), h = g_suite[i].hash, c = g_suite[i].cipher;
    const WCHAR *hash = h == 384 ? L"SHA384" : h == 256 ? L"SHA256" : L"SHA1";
    BOOL rsa = g_suite[i].kx == RSA;
    vx_memset(ci, 0, sizeof(*ci));
    ci->dwVersion = 1;                                    /* SECPKGCONTEXT_CIPHERINFO_V1 */
    ci->dwProtocol = t->cc.eng.session.version;           /* (TLS's own number here, 0x303) */
    ci->dwCipherSuite = ci->dwBaseCipherSuite = g_suite[i].id;
    wsprintfW(ci->szCipherSuite, L"TLS_%s_WITH_%s_%s", g_kx[g_suite[i].kx], g_label[c], h == 160 ? L"SHA" : hash);
    vx_wcscpyn(ci->szCipher, g_cipher[c].name, SZ_ALG_MAX_SIZE);
    ci->dwCipherLen = g_cipher[c].bits;
    ci->dwCipherBlockLen = g_cipher[c].block;
    vx_wcscpyn(ci->szHash, hash, SZ_ALG_MAX_SIZE);
    ci->dwHashLen = h;
    vx_wcscpyn(ci->szExchange, rsa ? L"RSA" : L"ECDH", SZ_ALG_MAX_SIZE);
    ci->dwMinExchangeLen = rsa ? 1024 : 256;
    ci->dwMaxExchangeLen = rsa ? 16384 : 521;
    vx_wcscpyn(ci->szCertificate, g_suite[i].kx == ECDHE_ECDSA ? L"ECDSA" : L"RSA", SZ_ALG_MAX_SIZE);
}
