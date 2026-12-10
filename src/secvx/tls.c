/* tls.c - one TLS connection, with BearSSL (third_party/bearssl, MIT licence).
 *
 * The caller (secvx.c) moves the bytes; BearSSL's engine turns records into
 * text and back. TLS 1.0 to 1.2 with BearSSL's whole list of cipher suites,
 * AES-GCM and ChaCha20 with forward secrecy first. No session is kept for a
 * later connection: the server's certificates are looked at every time.
 * RFC 5246 (TLS 1.2), sections 6.2 (records) and 7.2.1 (close_notify). */
#include "secvx_int.h"

BOOLEAN NTAPI SystemFunction036(PVOID buf, ULONG n);      /* RtlGenRandom (advapi32) */

size_t strlen(const char *s) { return vx_strlen(s); }      /* (BearSSL's only need that is not in libvxcommon) */

/* ---- the cipher suites ------------------------------------------------------
 * In the order they are offered: forward secrecy and authenticated encryption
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
    const WCHAR *p;
    for (p = h; *p; p++) {
        if (*p == ':') return TRUE;
        if (*p != '.' && (*p < '0' || *p > '9')) digits = FALSE;
    }
    return digits;
}

tls *tls_new(const WCHAR *host, DWORD lowest, DWORD flags, BOOL manual)
{
    tls *t = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*t));
    unsigned char seed[48];
    char sni[260];
    DWORD i;
    uint16_t ids[SUITES];
    BOOL ok;
    if (!t) return NULL;
    InitializeCriticalSection(&t->cs);
    if (host) vx_wcscpyn(t->host, host, 260);
    for (i = 0; t->host[i] && t->host[i] < 128; i++) sni[i] = (char)t->host[i];
    if (t->host[i]) i = 0;                                /* (a name must be ASCII: "xn--...") */
    sni[i] = 0;
    br_ssl_client_init_full(&t->cc, &t->mini, NULL, 0);
    for (i = 0; i < SUITES; i++) ids[i] = g_suite[i].id;
    br_ssl_engine_set_suites(&t->cc.eng, ids, SUITES);
    certs_init(&t->certs, t->host, flags, manual);
    br_ssl_engine_set_x509(&t->cc.eng, &t->certs.vtable);
    br_ssl_engine_set_versions(&t->cc.eng, lowest, BR_TLS12);
    br_ssl_engine_add_flags(&t->cc.eng, BR_OPT_NO_RENEGOTIATION);
    br_ssl_engine_set_buffer(&t->cc.eng, t->buf, sizeof(t->buf), 1);
    ok = SystemFunction036(seed, sizeof(seed));
    if (ok) br_ssl_engine_inject_entropy(&t->cc.eng, seed, sizeof(seed));
    SecureZeroMemory(seed, sizeof(seed));
    if (!ok || !br_ssl_client_reset(&t->cc, sni[0] && !is_address(t->host) ? sni : NULL, 0)) { tls_free(t); return NULL; }
    return t;
}

void tls_free(tls *t)
{
    certs_free(&t->certs);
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

static DWORD record(const unsigned char *p, DWORD n)      /* the length of the whole record p starts with; 0: more needed */
{
    DWORD k;
    if (n < 5) return 0;
    k = 5 + ((DWORD)p[3] << 8 | p[4]);
    return k <= n ? k : 0;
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
    br_ssl_engine_sendapp_buf(&t->cc.eng, &k);
    t->most = k && k < 16384 ? (DWORD)k : 16384;
}

SECURITY_STATUS tls_handshake(tls *t, const unsigned char *in, DWORD n, DWORD *used, unsigned char **out, DWORD *outlen)
{
    DWORD k;
    *used = 0;
    if (t->failed) return t->failed;
    while (n > *used && !(br_ssl_engine_current_state(&t->cc.eng) & (BR_SSL_SENDAPP | BR_SSL_CLOSED))) {
        if (!(k = record(in + *used, n - *used))) {
            if (!*used) return SEC_E_INCOMPLETE_MESSAGE;
            break;                                        /* the caller gets the rest back as "extra" */
        }
        if (!feed(t, in + *used, k) && !(br_ssl_engine_current_state(&t->cc.eng) & BR_SSL_CLOSED)) return t->failed = SEC_E_ILLEGAL_MESSAGE;
        *used += k;
        if (!drain(t, out, outlen)) return SEC_E_INSUFFICIENT_MEMORY;
    }
    if (!drain(t, out, outlen)) return SEC_E_INSUFFICIENT_MEMORY;
    k = br_ssl_engine_current_state(&t->cc.eng);
    if (k & BR_SSL_CLOSED) return br_ssl_engine_last_error(&t->cc.eng) ? why(t) : (t->failed = SEC_E_ILLEGAL_MESSAGE);
    if (!(k & BR_SSL_SENDAPP)) return SEC_I_CONTINUE_NEEDED;
    sizes(t);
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
    if (data->cbBuffer > t->most) return SEC_E_INVALID_TOKEN;
    if (!drain(t, &out, &n)) st = SEC_E_INSUFFICIENT_MEMORY;
    do {
        size_t room;
        unsigned char *b = st ? NULL : br_ssl_engine_sendapp_buf(&t->cc.eng, &room);
        if (!b) { if (!st) st = why(t); break; }
        k = left < room ? left : (DWORD)room;
        vx_memcpy(b, p, k);
        if (k) br_ssl_engine_sendapp_ack(&t->cc.eng, k);
        br_ssl_engine_flush(&t->cc.eng, !k);              /* (no text: an empty record) */
        if (!drain(t, &out, &n)) st = SEC_E_INSUFFICIENT_MEMORY;
        p += k;
        left -= k;
    } while (left && !st);
    if (!st && (n < head->cbBuffer + data->cbBuffer || n - head->cbBuffer - data->cbBuffer > trail->cbBuffer)) st = SEC_E_BUFFER_TOO_SMALL;
    if (!st) {
        vx_memcpy(head->pvBuffer, out, head->cbBuffer);
        vx_memcpy(data->pvBuffer, out + head->cbBuffer, data->cbBuffer);
        trail->cbBuffer = n - head->cbBuffer - data->cbBuffer;
        vx_memcpy(trail->pvBuffer, out + head->cbBuffer + data->cbBuffer, trail->cbBuffer);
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
