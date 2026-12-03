/* bcryvx.dll - bcrypt companion for Windows Vista, 7 and 8.
 *
 * Added, from Windows 10:
 *   - the algorithm pseudo-handles (BCRYPT_RNG_ALG_HANDLE 0x81, SHA-256 0x41,
 *     AES-GCM 0x1E1 ...): fixed numbers that stand for an algorithm wherever a
 *     handle is asked for. Windows before 10 takes such a number for a pointer
 *     and crashes (Steam, in BCryptGenRandom). Each one becomes a real
 *     algorithm provider, opened the first time it is used and kept.
 *   - BCryptHash: create, hash, finish and destroy in one call.
 * Added, from Windows 7, on Vista: hash and key objects without a buffer of the
 * program's ("pbHashObject NULL, cbHashObject 0"), and BCryptDeriveKeyPBKDF2.
 *
 * Microsoft Learn: "CNG Algorithm Pseudo-handles", and the pages of the
 * functions in bcrypt.h. An algorithm this Windows does not have (SHA-3,
 * ChaCha20-Poly1305, on Vista and 7 CMAC) says so: STATUS_NOT_FOUND.
 * Not there: BCRYPT_HASH_REUSABLE_FLAG on Vista and 7 (the flag fails as it
 * does in Windows). Everything else is forwarded to bcrypt. */
#include "../common/vx.h"
#include <bcrypt.h>

#define ST_NOT_FOUND         ((NTSTATUS)0xC0000225L)
#define ST_NOT_SUPPORTED     ((NTSTATUS)0xC00000BBL)
#define ST_INVALID_PARAMETER ((NTSTATUS)0xC000000DL)
#define ST_NO_MEMORY         ((NTSTATUS)0xC0000017L)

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
    if ((st = BCryptOpenAlgorithmProvider(&h, alg, NULL, flags)) < 0) return st;
    if (mode && (st = BCryptSetProperty(h, BCRYPT_CHAINING_MODE, (PUCHAR)mode, (ULONG)(vx_wcslen(mode) + 1) * sizeof(WCHAR), 0)) < 0) {
        BCryptCloseAlgorithmProvider(h, 0);
        return st;
    }
    if ((had = InterlockedCompareExchangePointer(&g_open[slot], h, NULL))) {        /* another thread was first */
        BCryptCloseAlgorithmProvider(h, 0);
        h = had;
    }
    *out = h;
    return 0;
}

/* The handle to use for *h (bits: the key's size, for ECDSA and ECDH without
 * a curve in their name; 0: not known). */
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

VX_EXPORT NTSTATUS WINAPI vx_BCryptGenRandom(BCRYPT_ALG_HANDLE h, PUCHAR buf, ULONG n, ULONG flags)
{
    if ((ULONG_PTR)h == 0x81) { h = NULL; flags = 2 /* BCRYPT_USE_SYSTEM_PREFERRED_RNG */; }
    else REAL(h, 0);
    return BCryptGenRandom(h, buf, n, flags);
}

VX_EXPORT NTSTATUS WINAPI vx_BCryptCloseAlgorithmProvider(BCRYPT_ALG_HANDLE h, ULONG flags)
{
    return is_pseudo(h) ? 0 : BCryptCloseAlgorithmProvider(h, flags);       /* shared: never closed */
}

VX_EXPORT NTSTATUS WINAPI vx_BCryptGetProperty(BCRYPT_HANDLE h, LPCWSTR name, PUCHAR out, ULONG size, ULONG *got, ULONG flags)
{
    REAL(h, 0);
    return BCryptGetProperty(h, name, out, size, got, flags);
}

VX_EXPORT NTSTATUS WINAPI vx_BCryptSetProperty(BCRYPT_HANDLE h, LPCWSTR name, PUCHAR in, ULONG size, ULONG flags)
{
    return is_pseudo(h) ? ST_NOT_SUPPORTED : BCryptSetProperty(h, name, in, size, flags);       /* "any call fails" */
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

/* memory for an object of this algorithm, hash or key ("ObjectLength") */
static NTSTATUS owned_new(BCRYPT_HANDLE h, owned **o, ULONG *size)
{
    ULONG got = 0;
    NTSTATUS st = BCryptGetProperty(h, BCRYPT_OBJECT_LENGTH, (PUCHAR)size, sizeof(*size), &got, 0);
    if (st < 0) return st;
    if (!(*o = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, OWNED_HEAD + *size))) return ST_NO_MEMORY;
    (*o)->size = *size;
    return 0;
}

/* call: an expression using OBJ and OBJSIZE, and setting *out */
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

VX_EXPORT NTSTATUS WINAPI vx_BCryptDestroyHash(BCRYPT_HASH_HANDLE h)
{
    owned *o = h ? owned_take(h) : NULL;
    NTSTATUS st = BCryptDestroyHash(h);
    owned_free(o);
    return st;
}
VX_EXPORT NTSTATUS WINAPI vx_BCryptDestroyKey(BCRYPT_KEY_HANDLE h)
{
    owned *o = h ? owned_take(h) : NULL;
    NTSTATUS st = BCryptDestroyKey(h);
    owned_free(o);
    return st;
}
VX_EXPORT NTSTATUS WINAPI vx_BCryptDuplicateHash(BCRYPT_HASH_HANDLE h, BCRYPT_HASH_HANDLE *out, PUCHAR obj, ULONG size, ULONG flags)
{
    WITH_OBJECT(h, obj, size, out, BCryptDuplicateHash(h, out, obj, size, flags));
    return BCryptDuplicateHash(h, out, obj, size, flags);
}
VX_EXPORT NTSTATUS WINAPI vx_BCryptDuplicateKey(BCRYPT_KEY_HANDLE h, BCRYPT_KEY_HANDLE *out, PUCHAR obj, ULONG size, ULONG flags)
{
    WITH_OBJECT(h, obj, size, out, BCryptDuplicateKey(h, out, obj, size, flags));
    return BCryptDuplicateKey(h, out, obj, size, flags);
}
#define DESTROY_HASH vx_BCryptDestroyHash
#else
#define WITH_OBJECT(alg, obj, objsize, out, call) do { } while (0)
#define DESTROY_HASH BCryptDestroyHash
#endif

/* ---- functions that take an algorithm ------------------------------------------ */
VX_EXPORT NTSTATUS WINAPI vx_BCryptCreateHash(BCRYPT_ALG_HANDLE a, BCRYPT_HASH_HANDLE *out, PUCHAR obj, ULONG size,
                                              PUCHAR secret, ULONG nsecret, ULONG flags)
{
    REAL(a, 0);
    WITH_OBJECT(a, obj, size, out, BCryptCreateHash(a, out, obj, size, secret, nsecret, flags));
    return BCryptCreateHash(a, out, obj, size, secret, nsecret, flags);
}

VX_EXPORT NTSTATUS WINAPI vx_BCryptGenerateSymmetricKey(BCRYPT_ALG_HANDLE a, BCRYPT_KEY_HANDLE *out, PUCHAR obj, ULONG size,
                                                        PUCHAR secret, ULONG nsecret, ULONG flags)
{
    REAL(a, 0);
    WITH_OBJECT(a, obj, size, out, BCryptGenerateSymmetricKey(a, out, obj, size, secret, nsecret, flags));
    return BCryptGenerateSymmetricKey(a, out, obj, size, secret, nsecret, flags);
}

VX_EXPORT NTSTATUS WINAPI vx_BCryptImportKey(BCRYPT_ALG_HANDLE a, BCRYPT_KEY_HANDLE with, LPCWSTR type, BCRYPT_KEY_HANDLE *out,
                                             PUCHAR obj, ULONG size, PUCHAR in, ULONG nin, ULONG flags)
{
    REAL(a, 0);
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
    REAL(a, 0);
    return BCryptDeriveKeyPBKDF2(a, pw, npw, salt, nsalt, rounds, out, nout, flags);
}

VX_EXPORT NTSTATUS WINAPI vx_BCryptDeriveKeyCapi(BCRYPT_HASH_HANDLE h, BCRYPT_ALG_HANDLE a, PUCHAR out, ULONG nout, ULONG flags)
{
    REAL(a, 0);
    return BCryptDeriveKeyCapi(h, a, out, nout, flags);
}
#endif

/* Windows 10: one call for all of it (the output's size must be the hash's) */
VX_EXPORT NTSTATUS WINAPI vx_BCryptHash(BCRYPT_ALG_HANDLE a, PUCHAR secret, ULONG nsecret, PUCHAR in, ULONG nin, PUCHAR out, ULONG nout)
{
    BCRYPT_HASH_HANDLE h = NULL;
    NTSTATUS st;
    VX_TRACE("BCryptHash");
    if ((st = vx_BCryptCreateHash(a, &h, NULL, 0, secret, nsecret, 0)) < 0) return st;
    if ((st = BCryptHashData(h, in, nin, 0)) >= 0) st = BCryptFinishHash(h, out, nout, 0);
    DESTROY_HASH(h);
    return st;
}

#if VX_OS < 601
/* PBKDF2 (RFC 8018, 5.2): each block is the exclusive or of "rounds" keyed
 * hashes, each of the one before; the first is of the salt and the block's
 * number. The keyed hash of the password is made once and copied. */
VX_EXPORT NTSTATUS WINAPI vx_BCryptDeriveKeyPBKDF2(BCRYPT_ALG_HANDLE a, PUCHAR pw, ULONG npw, PUCHAR salt, ULONG nsalt, ULONGLONG rounds,
                                                   PUCHAR out, ULONG nout, ULONG flags)
{
    BCRYPT_HASH_HANDLE keyed = NULL, h = NULL;
    BYTE u[64], t[64], be[4], *copy = NULL;
    ULONG len = 0, size = 0, got, block = 1, i, n;
    ULONGLONG r;
    NTSTATUS st;
    VX_TRACE("BCryptDeriveKeyPBKDF2");
    if (!rounds || !out || !nout || flags) return ST_INVALID_PARAMETER;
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

BOOL WINAPI DllMainCRTStartup(HINSTANCE h, DWORD r, LPVOID p)
{
    if (r == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(h);
        vx_pin((void *)DllMainCRTStartup);
    }
    return TRUE;
}
