/* bcrypt: key derivation from a password through a key (Windows 8; .NET does it so), and the
 * check of a ChaCha20-Poly1305 message without text */
#include "bp.h"
#include <bcrypt.h>
#define bc L"bcrypt.dll"
#define ST(call) ((DWORD)(call))
static int differ(const BYTE *a, const BYTE *b, int n) { while (n--) if (*a++ != *b++) return 1; return 0; }

static void t_pbkdf2(void)
{
    FN(bc, BCryptOpenAlgorithmProvider, NTSTATUS, (PVOID *, PCWSTR, PCWSTR, ULONG));
    FN(bc, BCryptGenerateSymmetricKey, NTSTATUS, (PVOID, PVOID *, PUCHAR, ULONG, PUCHAR, ULONG, ULONG));
    FN(bc, BCryptKeyDerivation, NTSTATUS, (PVOID, BCryptBufferDesc *, PUCHAR, ULONG, ULONG *, ULONG));
    FN(bc, BCryptDestroyKey, NTSTATUS, (PVOID));
    FN(bc, BCryptCloseAlgorithmProvider, NTSTATUS, (PVOID, ULONG));
    static const struct { const WCHAR *hash; ULONGLONG n; BYTE want[8]; } v[] = {       /* RFC 6070; RFC 7914 11; both "password"/"salt" */
        { L"SHA1", 1, { 0x0c, 0x60, 0xc8, 0x0f, 0x96, 0x1f, 0x0e, 0x71 } },
        { L"SHA1", 4096, { 0x4b, 0x00, 0x79, 0x01, 0xb7, 0x65, 0x48, 0x9a } },
        { L"SHA256", 1, { 0x12, 0x0f, 0xb6, 0xcf, 0xfc, 0xf8, 0xb3, 0x2c } },
        { L"SHA512", 1, { 0x86, 0x7f, 0x70, 0xcf, 0x1a, 0xde, 0x02, 0xcf } },
    };
    PVOID a = NULL, k = NULL;
    BCryptBuffer b[3];
    BCryptBufferDesc d = { 0, 3, b };
    ULONGLONG n;
    BYTE out[100];
    ULONG got = 0;
    int i, pseudo;
    if (!pBCryptOpenAlgorithmProvider || !pBCryptGenerateSymmetricKey || !pBCryptKeyDerivation || !pBCryptDestroyKey || !pBCryptCloseAlgorithmProvider) return;
    EQ(pBCryptOpenAlgorithmProvider(&a, L"PBKDF2", NULL, 0), 0);
    if (!a) return;
    for (pseudo = 0; pseudo < (bp_vx ? 2 : 1); pseudo++) {      /* 0x331: Windows 10's ready-made handle */
        PVOID alg = pseudo ? (PVOID)(ULONG_PTR)0x331 : a;
        EQ(pBCryptGenerateSymmetricKey(alg, &k, NULL, 0, (PUCHAR)"password", 8, 0), 0);
        for (i = 0; i < 4; i++) {
            b[0].BufferType = 0;    b[0].pvBuffer = (PVOID)v[i].hash; b[0].cbBuffer = (lstrlenW(v[i].hash) + 1) * 2;     /* KDF_HASH_ALGORITHM */
            b[1].BufferType = 0xF;  b[1].pvBuffer = (PVOID)"salt";    b[1].cbBuffer = 4;                                /* KDF_SALT */
            b[2].BufferType = 0x10; b[2].pvBuffer = &n;               b[2].cbBuffer = 8; n = v[i].n;                    /* KDF_ITERATION_COUNT */
            vx_memset(out, 0, sizeof(out));
            EQ(pBCryptKeyDerivation(k, &d, out, sizeof(out), &got, 0), 0); EQ(got, sizeof(out));
            OK(!differ(out, v[i].want, 8));
        }
        d.cBuffers = 1;
        INFO(L"  without salt and rounds: %x\r\n", ST(pBCryptKeyDerivation(k, &d, out, 20, &got, 0)));
        d.cBuffers = 2;
        INFO(L"  without rounds: %x\r\n", ST(pBCryptKeyDerivation(k, &d, out, 20, &got, 0)));
        d.cBuffers = 3; b[0].pvBuffer = L"NOHASH"; b[0].cbBuffer = 14;
        INFO(L"  no such hash: %x\r\n", ST(pBCryptKeyDerivation(k, &d, out, 20, &got, 0)));
        n = 0; b[0].pvBuffer = L"SHA1"; b[0].cbBuffer = 10;
        INFO(L"  0 rounds: %x\r\n", ST(pBCryptKeyDerivation(k, &d, out, 20, &got, 0)));
        EQ(pBCryptDestroyKey(k), 0);
        k = NULL;
    }
    EQ(pBCryptGenerateSymmetricKey(a, &k, NULL, 0, (PUCHAR)"", 0, 0), 0);       /* an empty password is one */
    if (k) EQ(pBCryptDestroyKey(k), 0);
    EQ(pBCryptCloseAlgorithmProvider(a, 0), 0);
}

static void t_empty(void)
{
    FN(bc, BCryptOpenAlgorithmProvider, NTSTATUS, (PVOID *, PCWSTR, PCWSTR, ULONG));
    FN(bc, BCryptGenerateSymmetricKey, NTSTATUS, (PVOID, PVOID *, PUCHAR, ULONG, PUCHAR, ULONG, ULONG));
    FN(bc, BCryptEncrypt, NTSTATUS, (PVOID, PUCHAR, ULONG, PVOID, PUCHAR, ULONG, PUCHAR, ULONG, ULONG *, ULONG));
    FN(bc, BCryptDecrypt, NTSTATUS, (PVOID, PUCHAR, ULONG, PVOID, PUCHAR, ULONG, PUCHAR, ULONG, ULONG *, ULONG));
    FN(bc, BCryptDestroyKey, NTSTATUS, (PVOID));
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO ai;
    BYTE key[32] = { 1, 2, 3 }, nonce[12] = { 7 }, tag[16] = { 0 }, zero[16] = { 0 }, room[4];
    PVOID a = NULL, k = NULL;
    ULONG n = 9;
    int with;
    if (!bp_vx) return;         /* Windows has it since 10 */
    if (pBCryptOpenAlgorithmProvider(&a, L"CHACHA20_POLY1305", NULL, 0)) { OK(!"CHACHA20_POLY1305 opens"); return; }
    EQ(pBCryptGenerateSymmetricKey(a, &k, NULL, 0, key, 32, 0), 0);
    for (with = 0; with < 2; with++) {          /* the place for the text: none, or some */
        BYTE *out = with ? room : NULL;
        vx_memset(&ai, 0, sizeof(ai));
        ai.cbSize = sizeof(ai); ai.dwInfoVersion = 1; ai.pbNonce = nonce; ai.cbNonce = 12; ai.pbTag = tag; ai.cbTag = 16;
        ai.pbAuthData = (PUCHAR)"header"; ai.cbAuthData = 6;
        vx_memset(tag, 0, 16);
        EQ(pBCryptEncrypt(k, NULL, 0, &ai, NULL, 0, out, with ? 4 : 0, &n, 0), 0); EQ(n, 0);
        OK(differ(tag, zero, 16) != 0);
        EQ(pBCryptDecrypt(k, NULL, 0, &ai, NULL, 0, out, with ? 4 : 0, &n, 0), 0);
        tag[3] ^= 1;
        EQ(ST(pBCryptDecrypt(k, NULL, 0, &ai, NULL, 0, out, with ? 4 : 0, &n, 0)), 0xC000A002);
    }
    EQ(pBCryptEncrypt(k, key, 32, NULL, NULL, 0, NULL, 0, &n, 0), 0); EQ(n, 32);        /* only the size */
    EQ(pBCryptDestroyKey(k), 0);
}

void t_crypt(void)
{
    t_pbkdf2();
    t_empty();
}
