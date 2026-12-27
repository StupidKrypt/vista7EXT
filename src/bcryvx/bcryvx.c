/* bcryvx.dll - bcrypt companion for Windows Vista, 7 and 8.
 *
 * Added / enhanced:
 *   - Windows 10 algorithm pseudo-handles (0x1..0x401)
 *   - BCryptHash (one-shot)
 *   - Vista: object buffer allocation (pbHashObject/pbKeyObject NULL) &
 *     BCryptDeriveKeyPBKDF2 + BCryptDeriveKeyCapi
 *   - Vista/7: BCRYPT_HASH_REUSABLE_FLAG (0x20) emulation
 *   - Vista/7/8: L"CHACHA20_POLY1305" AEAD (RFC 8439), L"HKDF", and
 *     BCryptKeyDerivation (HKDF / HASH / HMAC / SP800_56A_CONCAT / TLS_PRF / TRUNCATE)
 *   - Vista/7/8.0: BCryptCreateMultiHash, BCryptProcessMultiOperations (one after another) */
#include "../common/vx.h"
#include <bcrypt.h>

#define ST_NOT_FOUND         ((NTSTATUS)0xC0000225L)
#define ST_NOT_SUPPORTED     ((NTSTATUS)0xC00000BBL)
#define ST_INVALID_PARAMETER ((NTSTATUS)0xC000000DL)
#define ST_BUFFER_TOO_SMALL  ((NTSTATUS)0xC0000023L)
#define ST_INVALID_HANDLE    ((NTSTATUS)0xC0000008L)
#define ST_NO_MEMORY         ((NTSTATUS)0xC0000017L)
#ifndef KDF_ITERATION_COUNT
#define KDF_ITERATION_COUNT 0x10
#endif
#ifndef STATUS_AUTH_TAG_MISMATCH
#define STATUS_AUTH_TAG_MISMATCH ((NTSTATUS)0xC000A002L)
#endif
#ifndef BCRYPT_CHACHA20_POLY1305_ALGORITHM
#define BCRYPT_CHACHA20_POLY1305_ALGORITHM L"CHACHA20_POLY1305"
#endif

/* ---- synthetic handle table (HKDF, CHACHA20_POLY1305, reusable hashes) ----- */
enum {
    SYN_ALG_CHACHA = 1,
    SYN_ALG_HKDF,
    SYN_KEY_CHACHA,
    SYN_KEY_HKDF,
    SYN_HASH_REUSABLE,
    SYN_ALG_REUSABLE,
    SYN_ALG_PBKDF2,
    SYN_KEY_PBKDF2,
    SYN_HASH_MULTI
};

typedef struct syn_obj {
    struct syn_obj *next;
    DWORD kind;
    /* CHACHA20_POLY1305 key */
    BYTE key[32];
    /* HKDF key; PBKDF2 key: the password */
    BYTE *ikm;
    ULONG ikm_len;
    WCHAR hash_alg[32];
    BYTE prk[64];
    ULONG prk_len;
    BOOL prk_ready;
    /* Reusable hash / reusable alg wrapper (Vista/7) */
    BCRYPT_ALG_HANDLE real_alg;
    BCRYPT_HASH_HANDLE cur, init_copy;
    /* multi-hash: each a reusable hash */
    BCRYPT_HASH_HANDLE *hashes;
    ULONG nhashes;
} syn_obj;

static syn_obj *g_syn;
static SRWLOCK g_syn_lock = SRWLOCK_INIT;

static syn_obj *syn_alloc(DWORD kind)
{
    syn_obj *o = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*o));
    if (!o) return NULL;
    o->kind = kind;
    AcquireSRWLockExclusive(&g_syn_lock);
    o->next = g_syn;
    g_syn = o;
    ReleaseSRWLockExclusive(&g_syn_lock);
    return o;
}

static syn_obj *syn_find(BCRYPT_HANDLE h)
{
    syn_obj *o;
    if (!h || (ULONG_PTR)h < 0x10000) return NULL;
    AcquireSRWLockShared(&g_syn_lock);
    for (o = g_syn; o && (BCRYPT_HANDLE)o != h; o = o->next) ;
    ReleaseSRWLockShared(&g_syn_lock);
    return o;
}

static syn_obj *syn_take(BCRYPT_HANDLE h)
{
    syn_obj **pp, *o = NULL;
    if (!h || (ULONG_PTR)h < 0x10000) return NULL;
    AcquireSRWLockExclusive(&g_syn_lock);
    for (pp = &g_syn; *pp; pp = &(*pp)->next) {
        if ((BCRYPT_HANDLE)*pp == h) {
            o = *pp;
            *pp = o->next;
            break;
        }
    }
    ReleaseSRWLockExclusive(&g_syn_lock);
    return o;
}

static void syn_free(syn_obj *o)
{
    if (!o) return;
    if (o->ikm) { SecureZeroMemory(o->ikm, o->ikm_len); HeapFree(GetProcessHeap(), 0, o->ikm); }
    SecureZeroMemory(o, sizeof(*o));
    HeapFree(GetProcessHeap(), 0, o);
}

/* A row of hashes takes no place in the caller's buffer, but the size asked for has to be
 * one a program can multiply and allocate. */
#ifndef BCRYPT_MULTI_FLAG
#define BCRYPT_MULTI_FLAG 0x40
#endif
#define MULTI_OBJECT  64
#define MULTI_ELEMENT 64

/* Windows' own (8.1), which 8.0 lacks: the two go together */
static BOOL native_multi(void)
{
#if VX_OS >= 602
    static volatile LONG st;            /* 1: has it, 2: has not */
    if (!st) st = vx_native(L"bcrypt.dll", "BCryptCreateMultiHash") ? 1 : 2;
    return st == 1;
#else
    return FALSE;
#endif
}

/* forward decls needed for pseudo-handles */
VX_EXPORT NTSTATUS WINAPI vx_BCryptOpenAlgorithmProvider(BCRYPT_ALG_HANDLE *out, LPCWSTR alg, LPCWSTR impl, ULONG flags);
VX_EXPORT NTSTATUS WINAPI vx_BCryptSetProperty(BCRYPT_HANDLE h, LPCWSTR name, PUCHAR in, ULONG size, ULONG flags);
VX_EXPORT NTSTATUS WINAPI vx_BCryptDestroyHash(BCRYPT_HASH_HANDLE h);
VX_EXPORT NTSTATUS WINAPI vx_BCryptDeriveKeyPBKDF2(BCRYPT_ALG_HANDLE a, PUCHAR pw, ULONG npw, PUCHAR salt, ULONG nsalt, ULONGLONG rounds,
                                                   PUCHAR out, ULONG nout, ULONG flags);

/* ---- pseudo-handles ---------------------------------------------------------- */
#define HMAC 1
#define EC   2                              /* the curve comes with the key */
static const struct { WORD n; BYTE kind; const WCHAR *alg, *mode; } g_alg[] = {     /* n: the number without its last digit, 1 */
    { 0x00, 0, L"MD2", NULL },    { 0x01, 0, L"MD4", NULL },    { 0x02, 0, L"MD5", NULL },
    { 0x03, 0, L"SHA1", NULL },   { 0x04, 0, L"SHA256", NULL }, { 0x05, 0, L"SHA384", NULL }, { 0x06, 0, L"SHA512", NULL },
    { 0x07, 0, L"RC4", NULL },    { 0x08, 0, L"RNG", NULL },
    { 0x09, HMAC, L"MD5", NULL },    { 0x0A, HMAC, L"SHA1", NULL },   { 0x0B, HMAC, L"SHA256", NULL },
    { 0x0C, HMAC, L"SHA384", NULL }, { 0x0D, HMAC, L"SHA512", NULL }, { 0x12, HMAC, L"MD2", NULL }, { 0x13, HMAC, L"MD4", NULL },
    { 0x0E, 0, L"RSA", NULL },    { 0x0F, EC, L"ECDSA_P", NULL },
    { 0x10, 0, L"AES-CMAC", NULL }, { 0x11, 0, L"AES-GMAC", NULL },
    { 0x14, 0, L"3DES", L"ChainingModeCBC" },     { 0x15, 0, L"3DES", L"ChainingModeECB" },     { 0x16, 0, L"3DES", L"ChainingModeCFB" },
    { 0x17, 0, L"3DES_112", L"ChainingModeCBC" }, { 0x18, 0, L"3DES_112", L"ChainingModeECB" }, { 0x19, 0, L"3DES_112", L"ChainingModeCFB" },
    { 0x1A, 0, L"AES", L"ChainingModeCBC" },      { 0x1B, 0, L"AES", L"ChainingModeECB" },      { 0x1C, 0, L"AES", L"ChainingModeCFB" },
    { 0x1D, 0, L"AES", L"ChainingModeCCM" },      { 0x1E, 0, L"AES", L"ChainingModeGCM" },
    { 0x1F, 0, L"DES", L"ChainingModeCBC" },      { 0x20, 0, L"DES", L"ChainingModeECB" },      { 0x21, 0, L"DES", L"ChainingModeCFB" },
    { 0x22, 0, L"DESX", L"ChainingModeCBC" },     { 0x23, 0, L"DESX", L"ChainingModeECB" },     { 0x24, 0, L"DESX", L"ChainingModeCFB" },
    { 0x25, 0, L"RC2", L"ChainingModeCBC" },      { 0x26, 0, L"RC2", L"ChainingModeECB" },      { 0x27, 0, L"RC2", L"ChainingModeCFB" },
    { 0x28, 0, L"DH", NULL },     { 0x29, EC, L"ECDH_P", NULL },
    { 0x2A, 0, L"ECDH_P256", NULL },  { 0x2B, 0, L"ECDH_P384", NULL },  { 0x2C, 0, L"ECDH_P521", NULL }, { 0x2D, 0, L"DSA", NULL },
    { 0x2E, 0, L"ECDSA_P256", NULL }, { 0x2F, 0, L"ECDSA_P384", NULL }, { 0x30, 0, L"ECDSA_P521", NULL },
    { 0x31, 0, L"RSA_SIGN", NULL }, { 0x32, 0, L"CAPI_KDF", NULL }, { 0x33, 0, L"PBKDF2", NULL },
    { 0x34, 0, L"SP800_108_CTR_HMAC", NULL }, { 0x35, 0, L"SP800_56A_CONCAT", NULL },
    { 0x36, 0, L"TLS1_1_KDF", NULL }, { 0x37, 0, L"TLS1_2_KDF", NULL }, { 0x38, 0, L"XTS-AES", NULL }, { 0x39, 0, L"HKDF", NULL },
    { 0x3A, 0, L"CHACHA20_POLY1305", NULL },
    { 0x3B, 0, L"SHA3-256", NULL }, { 0x3C, 0, L"SHA3-384", NULL }, { 0x3D, 0, L"SHA3-512", NULL },
    { 0x3E, HMAC, L"SHA3-256", NULL }, { 0x3F, HMAC, L"SHA3-384", NULL }, { 0x40, HMAC, L"SHA3-512", NULL },
};
#define NALG (sizeof(g_alg) / sizeof(g_alg[0]))
static void * volatile g_open[NALG + 6];    /* one per entry; then the curves: ECDSA and ECDH, 256, 384 and 521 bits */

static BOOL is_pseudo(BCRYPT_ALG_HANDLE h) { return (ULONG_PTR)h < 0x1000 && ((ULONG_PTR)h & 0xF) == 1; }

static NTSTATUS open_once(unsigned slot, const WCHAR *alg, const WCHAR *mode, ULONG flags, BCRYPT_ALG_HANDLE *out)
{
    BCRYPT_ALG_HANDLE h = NULL;
    void *had;
    NTSTATUS st;
    if ((*out = g_open[slot])) return 0;
    if ((st = vx_BCryptOpenAlgorithmProvider(&h, alg, NULL, flags)) < 0) return st;
    if (mode && (st = vx_BCryptSetProperty(h, BCRYPT_CHAINING_MODE, (PUCHAR)mode, (ULONG)(vx_wcslen(mode) + 1) * sizeof(WCHAR), 0)) < 0) {
        syn_obj *o = syn_take(h);
        if (o) {
            if (o->kind == SYN_ALG_REUSABLE && o->real_alg) BCryptCloseAlgorithmProvider(o->real_alg, 0);
            syn_free(o);
        } else BCryptCloseAlgorithmProvider(h, 0);
        return st;
    }
    if ((had = InterlockedCompareExchangePointer(&g_open[slot], h, NULL))) {        /* another thread was first */
        syn_obj *o = syn_take(h);
        if (o) syn_free(o);
        else BCryptCloseAlgorithmProvider(h, 0);
        h = had;
    }
    *out = h;
    return 0;
}

static NTSTATUS real_alg(BCRYPT_ALG_HANDLE *h, ULONG bits)
{
    unsigned i, n = (unsigned)((ULONG_PTR)*h >> 4);
    if (!is_pseudo(*h)) return 0;
    for (i = 0; i < NALG && g_alg[i].n != n; i++) ;
    if (i == NALG) return ST_NOT_FOUND;
    if (g_alg[i].kind == EC) {
        WCHAR name[16];
        unsigned c = bits == 256 ? 0 : bits == 384 ? 1 : bits == 521 ? 2 : 3;
        if (c == 3) return ST_NOT_SUPPORTED;
        vx_wcscpyn(name, g_alg[i].alg, 16);
        vx_wcscatn(name, c == 0 ? L"256" : c == 1 ? L"384" : L"521", 16);
        return open_once((unsigned)NALG + (n == 0x0F ? 0 : 3) + c, name, NULL, 0, h);
    }
    return open_once(i, g_alg[i].alg, g_alg[i].mode, g_alg[i].kind == HMAC ? BCRYPT_ALG_HANDLE_HMAC_FLAG : 0, h);
}
#define REAL(h, bits) do { NTSTATUS st_ = real_alg(&(h), bits); if (st_ < 0) return st_; } while (0)

/* ---- Pure-C RFC 8439 ChaCha20-Poly1305 AEAD --------------------------------- */
static DWORD load32_le(const BYTE *p)
{
    return (DWORD)p[0] | ((DWORD)p[1] << 8) | ((DWORD)p[2] << 16) | ((DWORD)p[3] << 24);
}

static void store32_le(BYTE *p, DWORD v)
{
    p[0] = (BYTE)v; p[1] = (BYTE)(v >> 8); p[2] = (BYTE)(v >> 16); p[3] = (BYTE)(v >> 24);
}

static void store64_le(BYTE *p, ULONG64 v)
{
    store32_le(p, (DWORD)v);
    store32_le(p + 4, (DWORD)(v >> 32));
}

#define ROTL32(x, n) (((x) << (n)) | ((x) >> (32 - (n))))
#define QR(a, b, c, d) do { \
    a += b; d ^= a; d = ROTL32(d, 16); \
    c += d; b ^= c; b = ROTL32(b, 12); \
    a += b; d ^= a; d = ROTL32(d, 8);  \
    c += d; b ^= c; b = ROTL32(b, 7);  \
} while (0)

static void chacha20_block(const BYTE key[32], DWORD counter, const BYTE nonce[12], BYTE out[64])
{
    DWORD x[16], init[16];
    int i;
    init[0] = 0x61707865u; init[1] = 0x3320646Eu; init[2] = 0x79622D32u; init[3] = 0x6B206574u;
    for (i = 0; i < 8; i++) init[4 + i] = load32_le(key + i * 4);
    init[12] = counter;
    for (i = 0; i < 3; i++) init[13 + i] = load32_le(nonce + i * 4);
    for (i = 0; i < 16; i++) x[i] = init[i];
    for (i = 0; i < 10; i++) {
        QR(x[0], x[4], x[8], x[12]); QR(x[1], x[5], x[9], x[13]);
        QR(x[2], x[6], x[10], x[14]); QR(x[3], x[7], x[11], x[15]);
        QR(x[0], x[5], x[10], x[15]); QR(x[1], x[6], x[11], x[12]);
        QR(x[2], x[7], x[8], x[13]); QR(x[3], x[4], x[9], x[14]);
    }
    for (i = 0; i < 16; i++) store32_le(out + i * 4, x[i] + init[i]);
    SecureZeroMemory(x, sizeof(x));
}

static void chacha20_xor(const BYTE key[32], DWORD counter, const BYTE nonce[12], const BYTE *in, BYTE *out, DWORD len)
{
    BYTE blk[64];
    DWORD off = 0;
    while (off < len) {
        DWORD i, chunk = len - off < 64 ? len - off : 64;
        chacha20_block(key, counter++, nonce, blk);
        for (i = 0; i < chunk; i++) out[off + i] = in[off + i] ^ blk[i];
        off += chunk;
    }
    SecureZeroMemory(blk, sizeof(blk));
}

typedef struct {
    DWORD r[5], h[5], pad[4];
    BYTE buf[16];
    DWORD left;
} poly1305_st;

static void poly_blocks(poly1305_st *st, const BYTE *m, DWORD bytes, DWORD hibit)
{
    DWORD r0 = st->r[0], r1 = st->r[1], r2 = st->r[2], r3 = st->r[3], r4 = st->r[4];
    DWORD s1 = r1 * 5, s2 = r2 * 5, s3 = r3 * 5, s4 = r4 * 5;
    DWORD h0 = st->h[0], h1 = st->h[1], h2 = st->h[2], h3 = st->h[3], h4 = st->h[4];
    while (bytes >= 16) {
        ULONG64 d0, d1, d2, d3, d4;
        DWORD c;
        h0 += load32_le(m + 0) & 0x3FFFFFFu;
        h1 += (load32_le(m + 3) >> 2) & 0x3FFFFFFu;
        h2 += (load32_le(m + 6) >> 4) & 0x3FFFFFFu;
        h3 += (load32_le(m + 9) >> 6) & 0x3FFFFFFu;
        h4 += (load32_le(m + 12) >> 8) | hibit;
        d0 = (ULONG64)h0 * r0 + (ULONG64)h1 * s4 + (ULONG64)h2 * s3 + (ULONG64)h3 * s2 + (ULONG64)h4 * s1;
        d1 = (ULONG64)h0 * r1 + (ULONG64)h1 * r0 + (ULONG64)h2 * s4 + (ULONG64)h3 * s3 + (ULONG64)h4 * s2;
        d2 = (ULONG64)h0 * r2 + (ULONG64)h1 * r1 + (ULONG64)h2 * r0 + (ULONG64)h3 * s4 + (ULONG64)h4 * s3;
        d3 = (ULONG64)h0 * r3 + (ULONG64)h1 * r2 + (ULONG64)h2 * r1 + (ULONG64)h3 * r0 + (ULONG64)h4 * s4;
        d4 = (ULONG64)h0 * r4 + (ULONG64)h1 * r3 + (ULONG64)h2 * r2 + (ULONG64)h3 * r1 + (ULONG64)h4 * r0;
        c = (DWORD)(d0 >> 26); h0 = (DWORD)d0 & 0x3FFFFFFu; d1 += c;
        c = (DWORD)(d1 >> 26); h1 = (DWORD)d1 & 0x3FFFFFFu; d2 += c;
        c = (DWORD)(d2 >> 26); h2 = (DWORD)d2 & 0x3FFFFFFu; d3 += c;
        c = (DWORD)(d3 >> 26); h3 = (DWORD)d3 & 0x3FFFFFFu; d4 += c;
        c = (DWORD)(d4 >> 26); h4 = (DWORD)d4 & 0x3FFFFFFu; h0 += c * 5;
        c = h0 >> 26; h0 &= 0x3FFFFFFu; h1 += c;
        m += 16; bytes -= 16;
    }
    st->h[0] = h0; st->h[1] = h1; st->h[2] = h2; st->h[3] = h3; st->h[4] = h4;
}

static void poly_init(poly1305_st *st, const BYTE otk[32])
{
    vx_memset(st, 0, sizeof(*st));
    st->r[0] = (load32_le(otk + 0)) & 0x3FFFFFFu;
    st->r[1] = (load32_le(otk + 3) >> 2) & 0x3FFFF03u;
    st->r[2] = (load32_le(otk + 6) >> 4) & 0x3FFC0FFu;
    st->r[3] = (load32_le(otk + 9) >> 6) & 0x3F03FFFu;
    st->r[4] = (load32_le(otk + 12) >> 8) & 0x00FFFFFu;
    st->pad[0] = load32_le(otk + 16); st->pad[1] = load32_le(otk + 20);
    st->pad[2] = load32_le(otk + 24); st->pad[3] = load32_le(otk + 28);
}

static void poly_update(poly1305_st *st, const BYTE *m, DWORD bytes)
{
    if (st->left) {
        DWORD want = 16 - st->left;
        if (bytes < want) want = bytes;
        vx_memcpy(st->buf + st->left, m, want);
        st->left += want; m += want; bytes -= want;
        if (st->left < 16) return;
        poly_blocks(st, st->buf, 16, 1u << 24);
        st->left = 0;
    }
    if (bytes >= 16) {
        DWORD bulk = bytes & ~15u;
        poly_blocks(st, m, bulk, 1u << 24);
        m += bulk; bytes -= bulk;
    }
    if (bytes) { vx_memcpy(st->buf, m, bytes); st->left = bytes; }
}

static void poly_pad16(poly1305_st *st)
{
    if (st->left) {
        BYTE z[16];
        DWORD pad = 16 - st->left;
        vx_memset(z, 0, pad);
        poly_update(st, z, pad);
    }
}

static void poly_finish(poly1305_st *st, BYTE mac[16])
{
    DWORD h0, h1, h2, h3, h4, c, g0, g1, g2, g3, g4, mask;
    ULONG64 f;
    if (st->left) {
        DWORD i = st->left;
        st->buf[i++] = 1;
        while (i < 16) st->buf[i++] = 0;
        poly_blocks(st, st->buf, 16, 0);
    }
    h0 = st->h[0]; h1 = st->h[1]; h2 = st->h[2]; h3 = st->h[3]; h4 = st->h[4];
    c = h1 >> 26; h1 &= 0x3FFFFFFu; h2 += c;
    c = h2 >> 26; h2 &= 0x3FFFFFFu; h3 += c;
    c = h3 >> 26; h3 &= 0x3FFFFFFu; h4 += c;
    c = h4 >> 26; h4 &= 0x3FFFFFFu; h0 += c * 5;
    c = h0 >> 26; h0 &= 0x3FFFFFFu; h1 += c;
    g0 = h0 + 5; c = g0 >> 26; g0 &= 0x3FFFFFFu;
    g1 = h1 + c; c = g1 >> 26; g1 &= 0x3FFFFFFu;
    g2 = h2 + c; c = g2 >> 26; g2 &= 0x3FFFFFFu;
    g3 = h3 + c; c = g3 >> 26; g3 &= 0x3FFFFFFu;
    g4 = h4 + c - (1u << 26);
    mask = (g4 >> 31) - 1;
    g0 &= mask; g1 &= mask; g2 &= mask; g3 &= mask; g4 &= mask;
    mask = ~mask;
    h0 = (h0 & mask) | g0; h1 = (h1 & mask) | g1; h2 = (h2 & mask) | g2;
    h3 = (h3 & mask) | g3; h4 = (h4 & mask) | g4;
    h0 = (h0) | (h1 << 26); h1 = (h1 >> 6) | (h2 << 20);
    h2 = (h2 >> 12) | (h3 << 14); h3 = (h3 >> 18) | (h4 << 8);
    f = (ULONG64)h0 + st->pad[0]; h0 = (DWORD)f;
    f = (ULONG64)h1 + st->pad[1] + (f >> 32); h1 = (DWORD)f;
    f = (ULONG64)h2 + st->pad[2] + (f >> 32); h2 = (DWORD)f;
    f = (ULONG64)h3 + st->pad[3] + (f >> 32); h3 = (DWORD)f;
    store32_le(mac + 0, h0); store32_le(mac + 4, h1);
    store32_le(mac + 8, h2); store32_le(mac + 12, h3);
    SecureZeroMemory(st, sizeof(*st));
}

static void chacha_aead_tag(const BYTE key[32], const BYTE nonce[12], const BYTE *aad, DWORD aad_len,
                            const BYTE *ct, DWORD ct_len, BYTE tag[16])
{
    BYTE blk0[64], lens[16];
    poly1305_st pst;
    chacha20_block(key, 0, nonce, blk0);
    poly_init(&pst, blk0);
    if (aad && aad_len) { poly_update(&pst, aad, aad_len); poly_pad16(&pst); }
    if (ct && ct_len) { poly_update(&pst, ct, ct_len); poly_pad16(&pst); }
    store64_le(lens, aad_len);
    store64_le(lens + 8, ct_len);
    poly_update(&pst, lens, 16);
    poly_finish(&pst, tag);
    SecureZeroMemory(blk0, sizeof(blk0));
}

/* ---- HKDF & KDF helpers ----------------------------------------------------- */
static NTSTATUS open_hmac_alg(const WCHAR *alg_name, BCRYPT_ALG_HANDLE *out, ULONG *hlen)
{
    BCRYPT_ALG_HANDLE a = NULL;
    ULONG got = 0;
    NTSTATUS st = BCryptOpenAlgorithmProvider(&a, alg_name && alg_name[0] ? alg_name : BCRYPT_SHA256_ALGORITHM,
                                              NULL, BCRYPT_ALG_HANDLE_HMAC_FLAG);
    if (st < 0) return st;
    st = BCryptGetProperty(a, BCRYPT_HASH_LENGTH, (PUCHAR)hlen, sizeof(*hlen), &got, 0);
    if (st < 0 || !*hlen || *hlen > 64) { BCryptCloseAlgorithmProvider(a, 0); return st < 0 ? st : ST_INVALID_PARAMETER; }
    *out = a;
    return 0;
}

static NTSTATUS hmac_oneshot(BCRYPT_ALG_HANDLE a, const BYTE *key, ULONG klen,
                             const BYTE *d1, ULONG l1, const BYTE *d2, ULONG l2,
                             const BYTE *d3, ULONG l3, BYTE *out, ULONG out_len)
{
    BCRYPT_HASH_HANDLE h = NULL;
    ULONG objsz = 0, got = 0;
    BYTE *obj = NULL;
    NTSTATUS st = BCryptGetProperty(a, BCRYPT_OBJECT_LENGTH, (PUCHAR)&objsz, sizeof(objsz), &got, 0);
    if (st < 0) return st;
    if (!(obj = HeapAlloc(GetProcessHeap(), 0, objsz))) return ST_NO_MEMORY;
    st = BCryptCreateHash(a, &h, obj, objsz, (PUCHAR)key, klen, 0);
    if (st >= 0 && l1) st = BCryptHashData(h, (PUCHAR)d1, l1, 0);
    if (st >= 0 && l2) st = BCryptHashData(h, (PUCHAR)d2, l2, 0);
    if (st >= 0 && l3) st = BCryptHashData(h, (PUCHAR)d3, l3, 0);
    if (st >= 0) st = BCryptFinishHash(h, out, out_len, 0);
    if (h) BCryptDestroyHash(h);
    SecureZeroMemory(obj, objsz);
    HeapFree(GetProcessHeap(), 0, obj);
    return st;
}

static NTSTATUS hkdf_extract(const WCHAR *alg_name, const BYTE *salt, ULONG salt_len,
                             const BYTE *ikm, ULONG ikm_len, BYTE prk[64], ULONG *prk_len)
{
    BCRYPT_ALG_HANDLE a = NULL;
    BYTE zero_salt[64];
    NTSTATUS st = open_hmac_alg(alg_name, &a, prk_len);
    if (st < 0) return st;
    if (!salt || !salt_len) { vx_memset(zero_salt, 0, *prk_len); salt = zero_salt; salt_len = *prk_len; }
    st = hmac_oneshot(a, salt, salt_len, ikm, ikm_len, NULL, 0, NULL, 0, prk, *prk_len);
    BCryptCloseAlgorithmProvider(a, 0);
    return st;
}

static NTSTATUS hkdf_expand(const WCHAR *alg_name, const BYTE *prk, ULONG prk_len,
                            const BYTE *info, ULONG info_len, BYTE *out, ULONG out_len)
{
    BCRYPT_ALG_HANDLE a = NULL;
    ULONG hlen = 0, pos = 0;
    BYTE t[64], cnt = 1;
    NTSTATUS st;
    if (!out_len) return 0;
    st = open_hmac_alg(alg_name, &a, &hlen);
    if (st < 0) return st;
    if (out_len > hlen * 255u) { BCryptCloseAlgorithmProvider(a, 0); return ST_INVALID_PARAMETER; }
    while (pos < out_len) {
        ULONG prev = pos ? hlen : 0;
        ULONG cp = out_len - pos < hlen ? out_len - pos : hlen;
        st = hmac_oneshot(a, prk, prk_len, t, prev, info, info_len, &cnt, 1, t, hlen);
        if (st < 0) break;
        vx_memcpy(out + pos, t, cp);
        pos += cp;
        cnt++;
    }
    SecureZeroMemory(t, sizeof(t));
    BCryptCloseAlgorithmProvider(a, 0);
    return st;
}

/* ---- public exports -------------------------------------------------------- */
VX_EXPORT NTSTATUS WINAPI vx_BCryptOpenAlgorithmProvider(BCRYPT_ALG_HANDLE *out, LPCWSTR alg, LPCWSTR impl, ULONG flags)
{
    syn_obj *o;
    if (!out || !alg) return ST_INVALID_PARAMETER;
    if (!vx_wcsicmp(alg, BCRYPT_CHACHA20_POLY1305_ALGORITHM)) {
        if (!(o = syn_alloc(SYN_ALG_CHACHA))) return ST_NO_MEMORY;
        *out = (BCRYPT_ALG_HANDLE)o;
        return 0;
    }
    if (!vx_wcsicmp(alg, BCRYPT_HKDF_ALGORITHM)) {
        if (!(o = syn_alloc(SYN_ALG_HKDF))) return ST_NO_MEMORY;
        vx_wcscpyn(o->hash_alg, BCRYPT_SHA256_ALGORITHM, 32);
        *out = (BCRYPT_ALG_HANDLE)o;
        return 0;
    }
#if VX_OS < 602                 /* Windows 8 has it as an algorithm of its own (BCryptKeyDerivation) */
    if (!vx_wcsicmp(alg, L"PBKDF2")) {
        if (!(o = syn_alloc(SYN_ALG_PBKDF2))) return ST_NO_MEMORY;
        *out = (BCRYPT_ALG_HANDLE)o;
        return 0;
    }
#endif
    {
        NTSTATUS st;
        if (!native_multi()) flags &= ~(ULONG)BCRYPT_MULTI_FLAG;        /* (unknown there; every algorithm can be used in a row) */
        st = BCryptOpenAlgorithmProvider(out, alg, impl, flags);
#if VX_OS < 602
        if (st == ST_INVALID_PARAMETER && (flags & BCRYPT_HASH_REUSABLE_FLAG)) {
            BCRYPT_ALG_HANDLE ra = NULL;
            st = BCryptOpenAlgorithmProvider(&ra, alg, impl, flags & ~BCRYPT_HASH_REUSABLE_FLAG);
            if (st >= 0 && ra) {
                syn_obj *o = syn_alloc(SYN_ALG_REUSABLE);
                if (!o) { BCryptCloseAlgorithmProvider(ra, 0); return ST_NO_MEMORY; }
                o->real_alg = ra;
                *out = (BCRYPT_ALG_HANDLE)o;
            }
        }
#endif
        return st;
    }
}

VX_EXPORT NTSTATUS WINAPI vx_BCryptGenRandom(BCRYPT_ALG_HANDLE h, PUCHAR buf, ULONG n, ULONG flags)
{
    if ((ULONG_PTR)h == 0x81) { h = NULL; flags = (flags & 1u) | 2u /* BCRYPT_USE_SYSTEM_PREFERRED_RNG */; }
    else REAL(h, 0);
    return BCryptGenRandom(h, buf, n, flags);
}

VX_EXPORT NTSTATUS WINAPI vx_BCryptCloseAlgorithmProvider(BCRYPT_ALG_HANDLE h, ULONG flags)
{
    syn_obj *o;
    if (is_pseudo(h)) return 0;
    if ((o = syn_take(h))) {
        NTSTATUS st = 0;
        if (o->kind == SYN_ALG_REUSABLE && o->real_alg) st = BCryptCloseAlgorithmProvider(o->real_alg, flags);
        syn_free(o);
        return st;
    }
    return BCryptCloseAlgorithmProvider(h, flags);
}

VX_EXPORT NTSTATUS WINAPI vx_BCryptGetProperty(BCRYPT_HANDLE h, LPCWSTR name, PUCHAR out, ULONG size, ULONG *got, ULONG flags)
{
    syn_obj *o;
    if (!name || !got) return ST_INVALID_PARAMETER;
    REAL(h, 0);
    if ((o = syn_find(h))) {
        if (o->kind == SYN_ALG_CHACHA || o->kind == SYN_KEY_CHACHA) {
            if (!vx_wcscmp(name, BCRYPT_OBJECT_LENGTH)) {
                *got = sizeof(DWORD);
                if (!out) return 0;
                if (size < sizeof(DWORD)) return ST_BUFFER_TOO_SMALL;
                *(DWORD *)out = 64;
                return 0;
            }
            if (!vx_wcscmp(name, BCRYPT_KEY_LENGTH) || !vx_wcscmp(name, BCRYPT_KEY_STRENGTH)) {
                *got = sizeof(DWORD);
                if (!out) return 0;
                if (size < sizeof(DWORD)) return ST_BUFFER_TOO_SMALL;
                *(DWORD *)out = 256;
                return 0;
            }
            if (!vx_wcscmp(name, BCRYPT_BLOCK_LENGTH)) {
                *got = sizeof(DWORD);
                if (!out) return 0;
                if (size < sizeof(DWORD)) return ST_BUFFER_TOO_SMALL;
                *(DWORD *)out = 1;
                return 0;
            }
            if (!vx_wcscmp(name, BCRYPT_KEY_LENGTHS)) {
                BCRYPT_KEY_LENGTHS_STRUCT s = { 256, 256, 0 };
                *got = sizeof(s);
                if (!out) return 0;
                if (size < sizeof(s)) return ST_BUFFER_TOO_SMALL;
                vx_memcpy(out, &s, sizeof(s));
                return 0;
            }
            if (!vx_wcscmp(name, BCRYPT_AUTH_TAG_LENGTH)) {
                BCRYPT_AUTH_TAG_LENGTHS_STRUCT s = { 16, 16, 0 };
                *got = sizeof(s);
                if (!out) return 0;
                if (size < sizeof(s)) return ST_BUFFER_TOO_SMALL;
                vx_memcpy(out, &s, sizeof(s));
                return 0;
            }
            return ST_NOT_SUPPORTED;
        }
        if (o->kind == SYN_ALG_HKDF || o->kind == SYN_KEY_HKDF || o->kind == SYN_ALG_PBKDF2 || o->kind == SYN_KEY_PBKDF2) {
            if (!vx_wcscmp(name, BCRYPT_OBJECT_LENGTH)) {
                *got = sizeof(DWORD);
                if (!out) return 0;
                if (size < sizeof(DWORD)) return ST_BUFFER_TOO_SMALL;
                *(DWORD *)out = 64;
                return 0;
            }
            return ST_NOT_SUPPORTED;
        }
        if (o->kind == SYN_HASH_REUSABLE) h = o->cur;
        else if (o->kind == SYN_ALG_REUSABLE) h = o->real_alg;
        else if (o->kind == SYN_HASH_MULTI) return vx_BCryptGetProperty(o->hashes[0], name, out, size, got, flags);
    }
    if (!native_multi() && !vx_wcscmp(name, L"MultiObjectLength")) {
        ULONG s[2] = { MULTI_OBJECT, MULTI_ELEMENT }, len, n;
        NTSTATUS st = BCryptGetProperty(h, BCRYPT_HASH_LENGTH, (PUCHAR)&len, sizeof(len), &n, 0);
        if (st < 0) return st;                      /* not a hash */
        *got = sizeof(s);
        if (!out) return 0;
        if (size < sizeof(s)) return ST_BUFFER_TOO_SMALL;
        vx_memcpy(out, s, sizeof(s));
        return 0;
    }
    return BCryptGetProperty(h, name, out, size, got, flags);
}

VX_EXPORT NTSTATUS WINAPI vx_BCryptSetProperty(BCRYPT_HANDLE h, LPCWSTR name, PUCHAR in, ULONG size, ULONG flags)
{
    syn_obj *o;
    if (is_pseudo(h)) return ST_NOT_SUPPORTED;
    if (!name) return ST_INVALID_PARAMETER;
    if ((o = syn_find(h))) {
        if (o->kind == SYN_KEY_HKDF) {
            if (!vx_wcscmp(name, BCRYPT_HKDF_HASH_ALGORITHM)) {
                SIZE_T wlen, i;
                if (!in || size < sizeof(WCHAR)) return ST_INVALID_PARAMETER;
                wlen = size / sizeof(WCHAR);
                if (wlen > 31) wlen = 31;
                for (i = 0; i < wlen && ((const WCHAR *)in)[i]; i++) o->hash_alg[i] = ((const WCHAR *)in)[i];
                o->hash_alg[i] = 0;
                return 0;
            }
            if (!vx_wcscmp(name, BCRYPT_HKDF_SALT_AND_FINALIZE)) {
                NTSTATUS st = hkdf_extract(o->hash_alg, in, size, o->ikm, o->ikm_len, o->prk, &o->prk_len);
                if (st >= 0) o->prk_ready = TRUE;
                return st;
            }
            if (!vx_wcscmp(name, BCRYPT_HKDF_PRK_AND_FINALIZE)) {
                if (!in && size > 0) return ST_INVALID_PARAMETER;
                if (in && size > 0) {
                    if (size > sizeof(o->prk)) return ST_INVALID_PARAMETER;
                    vx_memcpy(o->prk, in, size);
                    o->prk_len = size;
                } else {
                    /* Spec: pbInput==NULL, cbInput==0 means the key secret itself is the PRK */
                    if (!o->ikm || o->ikm_len > sizeof(o->prk)) return ST_INVALID_PARAMETER;
                    vx_memcpy(o->prk, o->ikm, o->ikm_len);
                    o->prk_len = o->ikm_len;
                }
                o->prk_ready = TRUE;
                return 0;
            }
        }
        if (o->kind == SYN_ALG_CHACHA || o->kind == SYN_KEY_CHACHA) {
            if (!vx_wcscmp(name, BCRYPT_CHAINING_MODE)) return 0;
            return ST_NOT_SUPPORTED;
        }
        if (o->kind == SYN_HASH_REUSABLE) h = o->cur;
        else if (o->kind == SYN_ALG_REUSABLE) h = o->real_alg;
    }
    return BCryptSetProperty(h, name, in, size, flags);
}

/* ---- Vista: objects without a buffer ------------------------------------------
 * Windows 7 allocates the object when the program gives none. On Vista the
 * memory is got here, and given back when the object is destroyed. */
#if VX_OS < 601
typedef struct owned { struct owned *next; void *h; ULONG size; } owned;        /* the object's memory follows */
#define OWNED_HEAD 32
#define NBUCKET 61
static owned *g_owned[NBUCKET];
static SRWLOCK g_olock = SRWLOCK_INIT;

static void owned_add(owned *o, void *h)
{
    owned **b = &g_owned[((ULONG_PTR)h >> 4) % NBUCKET];
    o->h = h;
    AcquireSRWLockExclusive(&g_olock);
    o->next = *b;
    *b = o;
    ReleaseSRWLockExclusive(&g_olock);
}

static owned *owned_take(void *h)
{
    owned **pp, *o;
    AcquireSRWLockExclusive(&g_olock);
    for (pp = &g_owned[((ULONG_PTR)h >> 4) % NBUCKET]; (o = *pp) && o->h != h; pp = &o->next) ;
    if (o) *pp = o->next;
    ReleaseSRWLockExclusive(&g_olock);
    return o;
}

static void owned_free(owned *o)
{
    if (!o) return;
    SecureZeroMemory((BYTE *)o + OWNED_HEAD, o->size);          /* it may hold a key */
    HeapFree(GetProcessHeap(), 0, o);
}

static NTSTATUS owned_new(BCRYPT_HANDLE h, owned **o, ULONG *size)
{
    ULONG got = 0;
    NTSTATUS st = BCryptGetProperty(h, BCRYPT_OBJECT_LENGTH, (PUCHAR)size, sizeof(*size), &got, 0);
    if (st < 0) {
        /* On Vista, BCRYPT_OBJECT_LENGTH can fail on hash/key handles during DuplicateHash/Key;
         * look up the object's size in g_owned first. */
        owned *cur;
        AcquireSRWLockShared(&g_olock);
        for (cur = g_owned[((ULONG_PTR)h >> 4) % NBUCKET]; cur && cur->h != h; cur = cur->next) ;
        if (cur) { *size = cur->size; st = 0; }
        ReleaseSRWLockShared(&g_olock);
        if (st < 0) return st;
    }
    if (!(*o = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, OWNED_HEAD + *size))) return ST_NO_MEMORY;
    (*o)->size = *size;
    return 0;
}

#define WITH_OBJECT(alg, obj, objsize, out, call) do { \
        if (!(obj) && !(objsize) && (out)) { \
            owned *o_ = NULL; \
            NTSTATUS s_ = owned_new(alg, &o_, &(objsize)); \
            if (s_ < 0) return s_; \
            (obj) = (PUCHAR)o_ + OWNED_HEAD; \
            s_ = (call); \
            if (s_ >= 0) owned_add(o_, *(out)); else owned_free(o_); \
            return s_; \
        } } while (0)

static NTSTATUS raw_destroy_hash(BCRYPT_HASH_HANDLE h)
{
    owned *o = h ? owned_take(h) : NULL;
    NTSTATUS st = BCryptDestroyHash(h);
    owned_free(o);
    return st;
}
static NTSTATUS raw_destroy_key(BCRYPT_KEY_HANDLE h)
{
    owned *o = h ? owned_take(h) : NULL;
    NTSTATUS st = BCryptDestroyKey(h);
    owned_free(o);
    return st;
}
static NTSTATUS raw_dup_hash(BCRYPT_HASH_HANDLE h, BCRYPT_HASH_HANDLE *out, PUCHAR obj, ULONG size, ULONG flags)
{
    WITH_OBJECT(h, obj, size, out, BCryptDuplicateHash(h, out, obj, size, flags));
    return BCryptDuplicateHash(h, out, obj, size, flags);
}
static NTSTATUS raw_create_hash(BCRYPT_ALG_HANDLE a, BCRYPT_HASH_HANDLE *out, PUCHAR obj, ULONG size,
                                PUCHAR secret, ULONG nsecret, ULONG flags)
{
    WITH_OBJECT(a, obj, size, out, BCryptCreateHash(a, out, obj, size, secret, nsecret, flags));
    return BCryptCreateHash(a, out, obj, size, secret, nsecret, flags);
}
#else
#define WITH_OBJECT(alg, obj, objsize, out, call) do { } while (0)
static NTSTATUS raw_destroy_hash(BCRYPT_HASH_HANDLE h) { return BCryptDestroyHash(h); }
static NTSTATUS raw_destroy_key(BCRYPT_KEY_HANDLE h) { return BCryptDestroyKey(h); }
static NTSTATUS raw_dup_hash(BCRYPT_HASH_HANDLE h, BCRYPT_HASH_HANDLE *out, PUCHAR obj, ULONG size, ULONG flags)
{
    return BCryptDuplicateHash(h, out, obj, size, flags);
}
static NTSTATUS raw_create_hash(BCRYPT_ALG_HANDLE a, BCRYPT_HASH_HANDLE *out, PUCHAR obj, ULONG size,
                                PUCHAR secret, ULONG nsecret, ULONG flags)
{
    return BCryptCreateHash(a, out, obj, size, secret, nsecret, flags);
}
#endif

VX_EXPORT NTSTATUS WINAPI vx_BCryptDuplicateKey(BCRYPT_KEY_HANDLE h, BCRYPT_KEY_HANDLE *out, PUCHAR obj, ULONG size, ULONG flags)
{
    syn_obj *o = syn_find(h);
    if (o && (o->kind == SYN_KEY_CHACHA || o->kind == SYN_KEY_HKDF || o->kind == SYN_KEY_PBKDF2)) {
        syn_obj *dup;
        if (!out) return ST_INVALID_PARAMETER;
        if (!(dup = syn_alloc(o->kind))) return ST_NO_MEMORY;
        vx_memcpy(dup->key, o->key, sizeof(dup->key));
        vx_wcscpyn(dup->hash_alg, o->hash_alg, 32);
        if (o->ikm && o->ikm_len) {
            if (!(dup->ikm = HeapAlloc(GetProcessHeap(), 0, o->ikm_len))) {
                syn_take((BCRYPT_HANDLE)dup);
                syn_free(dup);
                return ST_NO_MEMORY;
            }
            vx_memcpy(dup->ikm, o->ikm, o->ikm_len);
            dup->ikm_len = o->ikm_len;
        }
        vx_memcpy(dup->prk, o->prk, sizeof(dup->prk));
        dup->prk_len = o->prk_len;
        dup->prk_ready = o->prk_ready;
        *out = (BCRYPT_KEY_HANDLE)dup;
        return 0;
    }
    WITH_OBJECT(h, obj, size, out, BCryptDuplicateKey(h, out, obj, size, flags));
    return BCryptDuplicateKey(h, out, obj, size, flags);
}

/* ---- hash APIs (including BCRYPT_HASH_REUSABLE_FLAG on Vista/7) ------------ */
VX_EXPORT NTSTATUS WINAPI vx_BCryptCreateHash(BCRYPT_ALG_HANDLE a, BCRYPT_HASH_HANDLE *out, PUCHAR obj, ULONG size,
                                              PUCHAR secret, ULONG nsecret, ULONG flags)
{
    syn_obj *o;
    BCRYPT_HASH_HANDLE init_copy = NULL, cur = NULL;
    NTSTATUS st;
    REAL(a, 0);
    if (!out) return ST_INVALID_PARAMETER;
    if ((o = syn_find(a))) {
        if (o->kind == SYN_ALG_CHACHA || o->kind == SYN_ALG_HKDF || o->kind == SYN_ALG_PBKDF2) return ST_NOT_SUPPORTED;
        if (o->kind == SYN_ALG_REUSABLE) {
            a = o->real_alg;
            flags |= BCRYPT_HASH_REUSABLE_FLAG;
        }
    }
#if VX_OS < 602
    if (flags & BCRYPT_HASH_REUSABLE_FLAG) {
        ULONG real_flags = flags & ~BCRYPT_HASH_REUSABLE_FLAG;
        st = raw_create_hash(a, out, obj, size, secret, nsecret, flags);
        if (st >= 0) return st;
        /* Emulate BCRYPT_HASH_REUSABLE_FLAG via an untouched init_copy */
        st = raw_create_hash(a, &init_copy, NULL, 0, secret, nsecret, real_flags);
        if (st < 0) return st;
        st = raw_dup_hash(init_copy, &cur, NULL, 0, 0);
        if (st < 0) { raw_destroy_hash(init_copy); return st; }
        if (!(o = syn_alloc(SYN_HASH_REUSABLE))) {
            raw_destroy_hash(cur);
            raw_destroy_hash(init_copy);
            return ST_NO_MEMORY;
        }
        o->init_copy = init_copy;
        o->cur = cur;
        *out = (BCRYPT_HASH_HANDLE)o;
        return 0;
    }
#endif
    return raw_create_hash(a, out, obj, size, secret, nsecret, flags);
}

VX_EXPORT NTSTATUS WINAPI vx_BCryptHashData(BCRYPT_HASH_HANDLE h, PUCHAR in, ULONG nin, ULONG flags)
{
    syn_obj *o = syn_find(h);
    BYTE empty = 0;
    if (o && o->kind == SYN_HASH_REUSABLE) h = o->cur;
    if (!in && !nin) in = &empty;
    return BCryptHashData(h, in, nin, flags);
}

VX_EXPORT NTSTATUS WINAPI vx_BCryptFinishHash(BCRYPT_HASH_HANDLE h, PUCHAR out, ULONG nout, ULONG flags)
{
    syn_obj *o = syn_find(h);
    NTSTATUS st;
    if (o && o->kind == SYN_HASH_REUSABLE) {
        BCRYPT_HASH_HANDLE next_cur = NULL;
        if (!o->cur) return ST_INVALID_HANDLE;
        st = BCryptFinishHash(o->cur, out, nout, flags);
        if (st >= 0) {
            NTSTATUS st2 = raw_dup_hash(o->init_copy, &next_cur, NULL, 0, 0);
            if (st2 >= 0) {
                raw_destroy_hash(o->cur);
                o->cur = next_cur;
            } else {
                raw_destroy_hash(o->cur);
                o->cur = NULL;
                st = st2;
            }
        }
        return st;
    }
    return BCryptFinishHash(h, out, nout, flags);
}

static syn_obj *multi_alloc(ULONG n)
{
    BCRYPT_HASH_HANDLE *a;
    syn_obj *o;
    if (n > 0x7FFFFFFF / sizeof(*a) || !(a = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n * sizeof(*a)))) return NULL;
    if (!(o = syn_alloc(SYN_HASH_MULTI))) { HeapFree(GetProcessHeap(), 0, a); return NULL; }
    o->hashes = a;
    o->nhashes = n;
    return o;
}

VX_EXPORT NTSTATUS WINAPI vx_BCryptDuplicateHash(BCRYPT_HASH_HANDLE h, BCRYPT_HASH_HANDLE *out, PUCHAR obj, ULONG size, ULONG flags)
{
    syn_obj *o = syn_find(h);
    if (o && o->kind == SYN_HASH_REUSABLE) {
        syn_obj *dup;
        BCRYPT_HASH_HANDLE cur_dup = NULL, init_dup = NULL;
        NTSTATUS st;
        if (!out) return ST_INVALID_PARAMETER;
        if ((st = raw_dup_hash(o->cur, &cur_dup, NULL, 0, 0)) < 0) return st;
        if ((st = raw_dup_hash(o->init_copy, &init_dup, NULL, 0, 0)) < 0) { raw_destroy_hash(cur_dup); return st; }
        if (!(dup = syn_alloc(SYN_HASH_REUSABLE))) {
            raw_destroy_hash(cur_dup); raw_destroy_hash(init_dup);
            return ST_NO_MEMORY;
        }
        dup->cur = cur_dup;
        dup->init_copy = init_dup;
        *out = (BCRYPT_HASH_HANDLE)dup;
        return 0;
    }
    if (o && o->kind == SYN_HASH_MULTI) {
        syn_obj *dup;
        ULONG i;
        if (!out) return ST_INVALID_PARAMETER;
        if (!(dup = multi_alloc(o->nhashes))) return ST_NO_MEMORY;
        for (i = 0; i < o->nhashes; i++) {
            NTSTATUS st = vx_BCryptDuplicateHash(o->hashes[i], &dup->hashes[i], NULL, 0, 0);
            if (st < 0) { vx_BCryptDestroyHash((BCRYPT_HASH_HANDLE)dup); return st; }
        }
        *out = (BCRYPT_HASH_HANDLE)dup;
        return 0;
    }
    return raw_dup_hash(h, out, obj, size, flags);
}

VX_EXPORT NTSTATUS WINAPI vx_BCryptDestroyHash(BCRYPT_HASH_HANDLE h)
{
    syn_obj *o = syn_take(h);
    if (o && o->kind == SYN_HASH_MULTI) {
        ULONG i;
        for (i = 0; i < o->nhashes; i++) if (o->hashes[i]) vx_BCryptDestroyHash(o->hashes[i]);
        HeapFree(GetProcessHeap(), 0, o->hashes);
        syn_free(o);
        return 0;
    }
    if (o && o->kind == SYN_HASH_REUSABLE) {
        if (o->cur) raw_destroy_hash(o->cur);
        if (o->init_copy) raw_destroy_hash(o->init_copy);
        syn_free(o);
        return 0;
    }
    return raw_destroy_hash(h);
}

/* ---- hashes in a row (Windows 8.1) -----------------------------------------------------
 * Microsoft Learn: "equivalent to performing, for each element in the multi-object state,
 * the computations specified in the operations array for that element, one at a time, in
 * order": done just so. Windows computes several at once for SHA-256, -384 and -512; only
 * that speed is missing. */
typedef struct { ULONG hash; int op; PUCHAR buf; ULONG n; } multi_op;      /* BCRYPT_MULTI_HASH_OPERATION */

VX_EXPORT NTSTATUS WINAPI vx_BCryptCreateMultiHash(BCRYPT_ALG_HANDLE a, BCRYPT_HASH_HANDLE *out, ULONG n, PUCHAR obj, ULONG size,
                                                   PUCHAR secret, ULONG nsecret, ULONG flags)
{
    syn_obj *o;
    ULONG i;
#if VX_OS >= 602
    /* (a pseudo-handle is Windows 10's: 8.1's own would not know it) */
    if (!is_pseudo(a)) VX_NATIVE_UPDATE(L"bcrypt.dll", BCryptCreateMultiHash, NTSTATUS, (BCRYPT_ALG_HANDLE, BCRYPT_HASH_HANDLE *, ULONG, PUCHAR, ULONG, PUCHAR, ULONG, ULONG),
                                        (a, out, n, obj, size, secret, nsecret, flags));
#endif
    VX_TRACE("BCryptCreateMultiHash");
    if (!out || !n || (flags & ~(ULONG)BCRYPT_HASH_REUSABLE_FLAG)) return ST_INVALID_PARAMETER;
    if (!obj && size) return ST_INVALID_PARAMETER;
    if (obj && (ULONGLONG)size < MULTI_OBJECT + (ULONGLONG)n * MULTI_ELEMENT) return ST_BUFFER_TOO_SMALL;
    if (!(o = multi_alloc(n))) return ST_NO_MEMORY;
    for (i = 0; i < n; i++) {
        NTSTATUS st = vx_BCryptCreateHash(a, &o->hashes[i], NULL, 0, secret, nsecret, BCRYPT_HASH_REUSABLE_FLAG);
        if (st < 0) { o->hashes[i] = NULL; vx_BCryptDestroyHash((BCRYPT_HASH_HANDLE)o); return st; }
    }
    *out = (BCRYPT_HASH_HANDLE)o;
    return 0;
}

VX_EXPORT NTSTATUS WINAPI vx_BCryptProcessMultiOperations(BCRYPT_HANDLE h, int type, PVOID ops, ULONG size, ULONG flags)
{
    syn_obj *o = syn_find(h);
    const multi_op *p = ops;
    ULONG i, n = size / sizeof(*p);
    if (!o || o->kind != SYN_HASH_MULTI) {
#if VX_OS >= 602
        VX_NATIVE_UPDATE(L"bcrypt.dll", BCryptProcessMultiOperations, NTSTATUS, (BCRYPT_HANDLE, int, PVOID, ULONG, ULONG), (h, type, ops, size, flags));
#endif
        return ST_INVALID_HANDLE;
    }
    VX_TRACE("BCryptProcessMultiOperations");
    if (type != 1 || flags || size % sizeof(*p) || (n && !p)) return ST_INVALID_PARAMETER;      /* BCRYPT_OPERATION_TYPE_HASH */
    for (i = 0; i < n; i++) if (p[i].hash >= o->nhashes || (p[i].op != 1 && p[i].op != 2)) return ST_INVALID_PARAMETER;
    for (i = 0; i < n; i++) {
        BCRYPT_HASH_HANDLE one = o->hashes[p[i].hash];
        NTSTATUS st = p[i].op == 1 ? vx_BCryptHashData(one, p[i].buf, p[i].n, 0) : vx_BCryptFinishHash(one, p[i].buf, p[i].n, 0);
        if (st < 0) return st;
    }
    return 0;
}

/* ---- key & cipher APIs ----------------------------------------------------- */
VX_EXPORT NTSTATUS WINAPI vx_BCryptGenerateSymmetricKey(BCRYPT_ALG_HANDLE a, BCRYPT_KEY_HANDLE *out, PUCHAR obj, ULONG size,
                                                        PUCHAR secret, ULONG nsecret, ULONG flags)
{
    syn_obj *ao;
    REAL(a, 0);
    if ((ao = syn_find(a))) {
        syn_obj *ko;
        if (!out || !secret) return ST_INVALID_PARAMETER;
        if (ao->kind == SYN_ALG_CHACHA) {
            if (nsecret != 32) return ST_INVALID_PARAMETER;
            if (!(ko = syn_alloc(SYN_KEY_CHACHA))) return ST_NO_MEMORY;
            vx_memcpy(ko->key, secret, 32);
            *out = (BCRYPT_KEY_HANDLE)ko;
            return 0;
        }
        if (ao->kind == SYN_ALG_HKDF || ao->kind == SYN_ALG_PBKDF2) {
            if (!(ko = syn_alloc(ao->kind == SYN_ALG_HKDF ? SYN_KEY_HKDF : SYN_KEY_PBKDF2))) return ST_NO_MEMORY;
            if (nsecret) {
                if (!(ko->ikm = HeapAlloc(GetProcessHeap(), 0, nsecret))) {
                    syn_take((BCRYPT_HANDLE)ko);
                    syn_free(ko);
                    return ST_NO_MEMORY;
                }
                vx_memcpy(ko->ikm, secret, nsecret);
                ko->ikm_len = nsecret;
            }
            vx_wcscpyn(ko->hash_alg, ao->hash_alg, 32);
            *out = (BCRYPT_KEY_HANDLE)ko;
            return 0;
        }
        if (ao->kind == SYN_ALG_REUSABLE) a = ao->real_alg;
    }
    WITH_OBJECT(a, obj, size, out, BCryptGenerateSymmetricKey(a, out, obj, size, secret, nsecret, flags));
    return BCryptGenerateSymmetricKey(a, out, obj, size, secret, nsecret, flags);
}

VX_EXPORT NTSTATUS WINAPI vx_BCryptDestroyKey(BCRYPT_KEY_HANDLE h)
{
    syn_obj *o = syn_take(h);
    if (o && (o->kind == SYN_KEY_CHACHA || o->kind == SYN_KEY_HKDF || o->kind == SYN_KEY_PBKDF2)) {
        syn_free(o);
        return 0;
    }
    return raw_destroy_key(h);
}

VX_EXPORT NTSTATUS WINAPI vx_BCryptEncrypt(BCRYPT_KEY_HANDLE h, PUCHAR in, ULONG nin, void *pad,
                                           PUCHAR iv, ULONG niv, PUCHAR out, ULONG nout, ULONG *res, ULONG flags)
{
    syn_obj *o = syn_find(h);
    if (o && o->kind == SYN_KEY_CHACHA) {
        const BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO *ai = (const BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO *)pad;
        if (!res) return ST_INVALID_PARAMETER;
        /* no place for the text asks for its size; without text (only a header) there is a
         * tag to make or to check all the same */
        if (!out && (nin || !ai || !ai->pbTag)) { *res = nin; return 0; }
        if (!ai || ai->cbSize < sizeof(*ai) || !ai->pbNonce || ai->cbNonce != 12 || !ai->pbTag || ai->cbTag != 16)
            return ST_INVALID_PARAMETER;
        if (ai->dwFlags & 0x1 /* BCRYPT_AUTH_MODE_CHAIN_CALLS_FLAG */) return ST_NOT_SUPPORTED;
        if (nout < nin) { *res = nin; return ST_BUFFER_TOO_SMALL; }
        if (nin && (!in || !out)) return ST_INVALID_PARAMETER;
        chacha20_xor(o->key, 1, ai->pbNonce, in, out, nin);
        chacha_aead_tag(o->key, ai->pbNonce, ai->pbAuthData, ai->cbAuthData, out, nin, ai->pbTag);
        *res = nin;
        return 0;
    }
    return BCryptEncrypt(h, in, nin, pad, iv, niv, out, nout, res, flags);
}

VX_EXPORT NTSTATUS WINAPI vx_BCryptDecrypt(BCRYPT_KEY_HANDLE h, PUCHAR in, ULONG nin, void *pad,
                                           PUCHAR iv, ULONG niv, PUCHAR out, ULONG nout, ULONG *res, ULONG flags)
{
    syn_obj *o = syn_find(h);
    if (o && o->kind == SYN_KEY_CHACHA) {
        const BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO *ai = (const BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO *)pad;
        BYTE expected[16];
        DWORD i, diff = 0;
        if (!res) return ST_INVALID_PARAMETER;
        /* no place for the text asks for its size; without text (only a header) there is a
         * tag to make or to check all the same */
        if (!out && (nin || !ai || !ai->pbTag)) { *res = nin; return 0; }
        if (!ai || ai->cbSize < sizeof(*ai) || !ai->pbNonce || ai->cbNonce != 12 || !ai->pbTag || ai->cbTag != 16)
            return ST_INVALID_PARAMETER;
        if (ai->dwFlags & 0x1 /* BCRYPT_AUTH_MODE_CHAIN_CALLS_FLAG */) return ST_NOT_SUPPORTED;
        if (nout < nin) { *res = nin; return ST_BUFFER_TOO_SMALL; }
        if (nin && (!in || !out)) return ST_INVALID_PARAMETER;
        chacha_aead_tag(o->key, ai->pbNonce, ai->pbAuthData, ai->cbAuthData, in, nin, expected);
        for (i = 0; i < 16; i++) diff |= expected[i] ^ ai->pbTag[i];
        if (diff) return STATUS_AUTH_TAG_MISMATCH;
        chacha20_xor(o->key, 1, ai->pbNonce, in, out, nin);
        *res = nin;
        return 0;
    }
    return BCryptDecrypt(h, in, nin, pad, iv, niv, out, nout, res, flags);
}

VX_EXPORT NTSTATUS WINAPI vx_BCryptImportKey(BCRYPT_ALG_HANDLE a, BCRYPT_KEY_HANDLE with, LPCWSTR type, BCRYPT_KEY_HANDLE *out,
                                             PUCHAR obj, ULONG size, PUCHAR in, ULONG nin, ULONG flags)
{
    syn_obj *ao;
    REAL(a, 0);
    if ((ao = syn_find(a)) && ao->kind == SYN_ALG_REUSABLE) a = ao->real_alg;
    if ((ao = syn_find(a)) && (ao->kind == SYN_ALG_CHACHA || ao->kind == SYN_ALG_HKDF || ao->kind == SYN_ALG_PBKDF2)) {
        if (!type || vx_wcscmp(type, BCRYPT_KEY_DATA_BLOB) || !in || nin < sizeof(BCRYPT_KEY_DATA_BLOB_HEADER))
            return ST_INVALID_PARAMETER;
        {
            const BCRYPT_KEY_DATA_BLOB_HEADER *hdr = (const BCRYPT_KEY_DATA_BLOB_HEADER *)in;
            if (hdr->dwMagic != BCRYPT_KEY_DATA_BLOB_MAGIC || hdr->dwVersion != BCRYPT_KEY_DATA_BLOB_VERSION1 ||
                sizeof(*hdr) + hdr->cbKeyData > nin)
                return ST_INVALID_PARAMETER;
            return vx_BCryptGenerateSymmetricKey(a, out, obj, size, in + sizeof(*hdr), hdr->cbKeyData, flags);
        }
    }
    WITH_OBJECT(a, obj, size, out, BCryptImportKey(a, with, type, out, obj, size, in, nin, flags));
    return BCryptImportKey(a, with, type, out, obj, size, in, nin, flags);
}

VX_EXPORT NTSTATUS WINAPI vx_BCryptImportKeyPair(BCRYPT_ALG_HANDLE a, BCRYPT_KEY_HANDLE with, LPCWSTR type, BCRYPT_KEY_HANDLE *out,
                                                 PUCHAR in, ULONG nin, ULONG flags)
{
    ULONG bytes = in && nin >= 8 ? ((ULONG *)in)[1] : 0;        /* BCRYPT_ECCKEY_BLOB: dwMagic, cbKey */
    REAL(a, bytes == 32 ? 256 : bytes == 48 ? 384 : bytes == 66 ? 521 : 0);
    return BCryptImportKeyPair(a, with, type, out, in, nin, flags);
}

VX_EXPORT NTSTATUS WINAPI vx_BCryptGenerateKeyPair(BCRYPT_ALG_HANDLE a, BCRYPT_KEY_HANDLE *out, ULONG bits, ULONG flags)
{
    REAL(a, bits);
    return BCryptGenerateKeyPair(a, out, bits, flags);
}

#if VX_OS >= 601
VX_EXPORT NTSTATUS WINAPI vx_BCryptDeriveKeyPBKDF2(BCRYPT_ALG_HANDLE a, PUCHAR pw, ULONG npw, PUCHAR salt, ULONG nsalt, ULONGLONG rounds,
                                                   PUCHAR out, ULONG nout, ULONG flags)
{
    syn_obj *ao = syn_find(a);
    if (ao && ao->kind == SYN_ALG_REUSABLE) a = ao->real_alg;
    REAL(a, 0);
    return BCryptDeriveKeyPBKDF2(a, pw, npw, salt, nsalt, rounds, out, nout, flags);
}

VX_EXPORT NTSTATUS WINAPI vx_BCryptDeriveKeyCapi(BCRYPT_HASH_HANDLE h, BCRYPT_ALG_HANDLE a, PUCHAR out, ULONG nout, ULONG flags)
{
    syn_obj *o = syn_find(h), *ao = syn_find(a);
    if (o && o->kind == SYN_HASH_REUSABLE) h = o->cur;
    if (ao && ao->kind == SYN_ALG_REUSABLE) a = ao->real_alg;
    REAL(a, 0);
    return BCryptDeriveKeyCapi(h, a, out, nout, flags);
}
#endif

static const BCryptBuffer *find_kdf_buf(const BCryptBufferDesc *desc, ULONG type)
{
    ULONG i;
    if (!desc || !desc->pBuffers) return NULL;
    for (i = 0; i < desc->cBuffers; i++)
        if (desc->pBuffers[i].BufferType == type) return &desc->pBuffers[i];
    return NULL;
}

/* Windows 8+ BCryptKeyDerivation + HKDF */
VX_EXPORT NTSTATUS WINAPI vx_BCryptKeyDerivation(BCRYPT_KEY_HANDLE key, BCryptBufferDesc *params, PUCHAR out,
                                                ULONG nout, ULONG *res, ULONG flags)
{
    syn_obj *o = syn_find(key);
    const BCryptBuffer *info_b = find_kdf_buf(params, KDF_HKDF_INFO);
    if (!out || !res) return ST_INVALID_PARAMETER;
    if (o && o->kind == SYN_KEY_HKDF) {
        BYTE tmp_prk[64];
        const BYTE *prk_ptr = o->prk;
        DWORD prk_len = o->prk_len;
        NTSTATUS st;
        if (!o->prk_ready) {
            const BCryptBuffer *salt_b = find_kdf_buf(params, KDF_SALT);
            st = hkdf_extract(o->hash_alg, salt_b ? (const BYTE *)salt_b->pvBuffer : NULL, salt_b ? salt_b->cbBuffer : 0,
                              o->ikm, o->ikm_len, tmp_prk, &prk_len);
            if (st < 0) return st;
            prk_ptr = tmp_prk;
        }
        st = hkdf_expand(o->hash_alg, prk_ptr, prk_len,
                         info_b ? (const BYTE *)info_b->pvBuffer : NULL, info_b ? info_b->cbBuffer : 0, out, nout);
        SecureZeroMemory(tmp_prk, sizeof(tmp_prk));
        if (st >= 0) *res = nout;
        return st;
    }
    if (o && o->kind == SYN_KEY_PBKDF2) {
        const BCryptBuffer *hash = find_kdf_buf(params, KDF_HASH_ALGORITHM), *salt = find_kdf_buf(params, KDF_SALT),
                           *n = find_kdf_buf(params, KDF_ITERATION_COUNT);
        BCRYPT_ALG_HANDLE a;
        WCHAR name[32];
        ULONG hlen;
        NTSTATUS st;
        if (!hash || !hash->pvBuffer || !salt || !n || n->cbBuffer != sizeof(ULONGLONG) || flags) return ST_INVALID_PARAMETER;
        vx_memset(name, 0, sizeof(name));
        vx_memcpy(name, hash->pvBuffer, hash->cbBuffer < sizeof(name) - 2 ? hash->cbBuffer : sizeof(name) - 2);
        if ((st = open_hmac_alg(name, &a, &hlen)) < 0) return st;
        st = vx_BCryptDeriveKeyPBKDF2(a, o->ikm, o->ikm_len, salt->pvBuffer, salt->cbBuffer, *(ULONGLONG *)n->pvBuffer, out, nout, 0);
        BCryptCloseAlgorithmProvider(a, 0);
        if (st >= 0) *res = nout;
        return st;
    }
#if VX_OS >= 602
    return BCryptKeyDerivation(key, params, out, nout, res, flags);
#else
    return ST_NOT_SUPPORTED;
#endif
}

/* Windows 10: one call for all of it */
VX_EXPORT NTSTATUS WINAPI vx_BCryptHash(BCRYPT_ALG_HANDLE a, PUCHAR secret, ULONG nsecret, PUCHAR in, ULONG nin, PUCHAR out, ULONG nout)
{
    BCRYPT_HASH_HANDLE h = NULL;
    NTSTATUS st;
    VX_TRACE("BCryptHash");
    if ((st = vx_BCryptCreateHash(a, &h, NULL, 0, secret, nsecret, 0)) < 0) return st;
    if ((st = vx_BCryptHashData(h, in, nin, 0)) >= 0) st = vx_BCryptFinishHash(h, out, nout, 0);
    vx_BCryptDestroyHash(h);
    return st;
}

#if VX_OS < 601
/* CryptoAPI CryptDeriveKey key-stretching (MS-CAPI / CNG BCryptDeriveKeyCapi) */
VX_EXPORT NTSTATUS WINAPI vx_BCryptDeriveKeyCapi(BCRYPT_HASH_HANDLE h, BCRYPT_ALG_HANDLE a, PUCHAR out, ULONG nout, ULONG flags)
{
    syn_obj *ho = syn_find(h), *ao = syn_find(a);
    BCRYPT_HASH_HANDLE real_h = (ho && ho->kind == SYN_HASH_REUSABLE) ? ho->cur : h;
    if (ao && ao->kind == SYN_ALG_REUSABLE) a = ao->real_alg;
    BCRYPT_HASH_HANDLE hdup = NULL, hd = NULL;
    BCRYPT_ALG_HANDLE alg_h = NULL;
    WCHAR name_buf[64];
    BYTE digest[64], ipad[64], opad[64], d1[64], d2[64];
    ULONG hlen = 0, got = 0, i;
    NTSTATUS st;
    (void)a;
    if (!out || !nout || flags) return ST_INVALID_PARAMETER;
    if ((st = BCryptGetProperty(real_h, BCRYPT_HASH_LENGTH, (PUCHAR)&hlen, sizeof(hlen), &got, 0)) < 0 || !hlen || hlen > 64)
        return st < 0 ? st : ST_INVALID_PARAMETER;
    if ((st = BCryptGetProperty(real_h, BCRYPT_ALGORITHM_NAME, (PUCHAR)name_buf, sizeof(name_buf), &got, 0)) < 0) {
        const WCHAR *fb = hlen == 16 ? L"MD5" : hlen == 20 ? L"SHA1" : hlen == 32 ? L"SHA256" : hlen == 48 ? L"SHA384" : hlen == 64 ? L"SHA512" : NULL;
        if (!fb) return st;
        vx_wcscpyn(name_buf, fb, 64);
    }
    if ((st = raw_dup_hash(real_h, &hdup, NULL, 0, 0)) < 0) return st;
    st = BCryptFinishHash(hdup, digest, hlen, 0);
    raw_destroy_hash(hdup);
    if (st < 0) return st;
    if (nout <= hlen) {
        vx_memcpy(out, digest, nout);
        SecureZeroMemory(digest, sizeof(digest));
        return 0;
    }
    if ((st = BCryptOpenAlgorithmProvider(&alg_h, name_buf, NULL, 0)) < 0) {
        SecureZeroMemory(digest, sizeof(digest));
        return st;
    }
    for (i = 0; i < 64; i++) {
        BYTE b = i < hlen ? digest[i] : 0;
        ipad[i] = (BYTE)(b ^ 0x36u);
        opad[i] = (BYTE)(b ^ 0x5Cu);
    }
    st = raw_create_hash(alg_h, &hd, NULL, 0, NULL, 0, 0);
    if (st >= 0) st = BCryptHashData(hd, ipad, 64, 0);
    if (st >= 0) st = BCryptFinishHash(hd, d1, hlen, 0);
    if (hd) { raw_destroy_hash(hd); hd = NULL; }
    if (st >= 0) st = raw_create_hash(alg_h, &hd, NULL, 0, NULL, 0, 0);
    if (st >= 0) st = BCryptHashData(hd, opad, 64, 0);
    if (st >= 0) st = BCryptFinishHash(hd, d2, hlen, 0);
    if (hd) raw_destroy_hash(hd);
    BCryptCloseAlgorithmProvider(alg_h, 0);
    if (st >= 0) {
        for (i = 0; i < nout && i < hlen * 2; i++)
            out[i] = i < hlen ? d1[i] : d2[i - hlen];
        if (nout > hlen * 2) st = ST_INVALID_PARAMETER;
    }
    SecureZeroMemory(digest, sizeof(digest));
    SecureZeroMemory(ipad, sizeof(ipad));
    SecureZeroMemory(opad, sizeof(opad));
    SecureZeroMemory(d1, sizeof(d1));
    SecureZeroMemory(d2, sizeof(d2));
    return st;
}

VX_EXPORT NTSTATUS WINAPI vx_BCryptDeriveKeyPBKDF2(BCRYPT_ALG_HANDLE a, PUCHAR pw, ULONG npw, PUCHAR salt, ULONG nsalt, ULONGLONG rounds,
                                                   PUCHAR out, ULONG nout, ULONG flags)
{
    BCRYPT_HASH_HANDLE keyed = NULL, h = NULL;
    BYTE u[64], t[64], be[4], *copy = NULL;
    ULONG len = 0, size = 0, got, block = 1, i, n;
    ULONGLONG r;
    NTSTATUS st;
    syn_obj *ao;
    VX_TRACE("BCryptDeriveKeyPBKDF2");
    if (!rounds || !out || !nout || flags) return ST_INVALID_PARAMETER;
    ao = syn_find(a);
    if (ao && ao->kind == SYN_ALG_REUSABLE) a = ao->real_alg;
    REAL(a, 0);
    if ((st = BCryptGetProperty(a, BCRYPT_HASH_LENGTH, (PUCHAR)&len, 4, &got, 0)) < 0) return st;
    if (!len || len > sizeof(u)) return ST_INVALID_PARAMETER;
    if ((st = BCryptGetProperty(a, BCRYPT_OBJECT_LENGTH, (PUCHAR)&size, 4, &got, 0)) < 0) return st;
    if (!(copy = HeapAlloc(GetProcessHeap(), 0, size))) return ST_NO_MEMORY;
    st = vx_BCryptCreateHash(a, &keyed, NULL, 0, pw, npw, 0);
    for (; st >= 0 && nout; block++, out += n, nout -= n) {
        be[0] = (BYTE)(block >> 24); be[1] = (BYTE)(block >> 16); be[2] = (BYTE)(block >> 8); be[3] = (BYTE)block;
        for (r = 0; st >= 0 && r < rounds; r++) {
            if ((st = BCryptDuplicateHash(keyed, &h, copy, size, 0)) < 0) break;
            if (r) st = BCryptHashData(h, u, len, 0);
            else {
                if (nsalt) st = BCryptHashData(h, salt, nsalt, 0);
                if (st >= 0) st = BCryptHashData(h, be, 4, 0);
            }
            if (st >= 0) st = BCryptFinishHash(h, u, len, 0);
            BCryptDestroyHash(h);
            for (i = 0; i < len; i++) t[i] = r ? (BYTE)(t[i] ^ u[i]) : u[i];
        }
        n = nout < len ? nout : len;
        if (st >= 0) CopyMemory(out, t, n);
    }
    if (keyed) vx_BCryptDestroyHash(keyed);
    SecureZeroMemory(u, sizeof(u));
    SecureZeroMemory(t, sizeof(t));
    SecureZeroMemory(copy, size);
    HeapFree(GetProcessHeap(), 0, copy);
    return st;
}
#endif
