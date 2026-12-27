/* appx.c - WinVerifyTrust for Windows 10's packages (.msix, .appx and their bundles), which Windows before 10 "does not know"
 * (0x800B0003; seen on Vista, 7, 8 and 8.1). Setups that download their program as a package ask it before they install (Claude's).
 *
 * Windows is given what it lacks, a "subject interface package" (Microsoft Learn: CryptSIPDllGetSignedDataMsg,
 * CryptSIPDllVerifyIndirectData), for this process only: where the signature is in such a file, and whether the
 * file is the one that was signed. Who signed, the certificates and the time stamp are judged by Windows itself.
 *
 * What is signed is "APPX" and then four letters and a SHA-256 each (found by comparing with real packages; the same as
 * osslsigncode describes them):
 *   AXPC  the file up to the signature's own entry
 *   AXCD  the zip file's directory and end records as they were before the signature was added
 *   AXCT  [Content_Types].xml, AXBM  AppxBlockMap.xml, AXCI  AppxMetadata\CodeIntegrity.cat, each unpacked
 * The signature has to be the last entry, with nothing between it and the directory, nor after the end record: so
 * every byte of the file but the signature's entry is covered. */
#include "../common/vx.h"
#include <wintrust.h>
#include <mscat.h>
#include "../msifix/msix.h"
#include "appx.h"

#define SIGNATURE L"AppxSignature.p7x"
#define P7X_MAX (4u << 20)
#define PART_MAX (128u << 20)
static const GUID g_appx = { 0x0AC5DF4B, 0xCE07, 0x4DE2, { 0xB7, 0x6E, 0x23, 0xC8, 0x39, 0xA0, 0x9F, 0xD1 } };

static WORD  u2(const BYTE *p) { return (WORD)(p[0] | p[1] << 8); }
static DWORD u4(const BYTE *p) { return u2(p) | (DWORD)u2(p + 2) << 16; }
static ULONGLONG u8(const BYTE *p) { return u4(p) | (ULONGLONG)u4(p + 4) << 32; }
static void w2(BYTE *p, DWORD v) { p[0] = (BYTE)v; p[1] = (BYTE)(v >> 8); }
static void w4(BYTE *p, DWORD v) { w2(p, v); w2(p + 2, v >> 16); }
static void w8(BYTE *p, ULONGLONG v) { w4(p, (DWORD)v); w4(p + 4, (DWORD)(v >> 32)); }

static BOOL read_at(HANDLE f, ULONGLONG at, void *d, DWORD n)
{
    LARGE_INTEGER o;
    DWORD got;
    o.QuadPart = (LONGLONG)at;
    return SetFilePointerEx(f, o, NULL, FILE_BEGIN) && ReadFile(f, d, n, &got, NULL) && got == n;
}

/* the package the caller means: its handle or its name. *own: to be closed */
static HANDLE subject(const SIP_SUBJECTINFO *s, BOOL *own, zip *z)
{
    LARGE_INTEGER size;
    HANDLE f = s->hFile;
    vx_memset(z, 0, sizeof(*z));
    *own = !f || f == INVALID_HANDLE_VALUE;
    if (*own) f = s->pwsFileName ? CreateFileW(s->pwsFileName, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL) : INVALID_HANDLE_VALUE;
    if (f == INVALID_HANDLE_VALUE) return f;
    if (GetFileSizeEx(f, &size) && zip_open(z, f, 0, (ULONGLONG)size.QuadPart)) return f;
    if (*own) CloseHandle(f);
    return INVALID_HANDLE_VALUE;
}
static void done(HANDLE f, BOOL own, zip *z)
{
    if (z->e) HeapFree(GetProcessHeap(), 0, z->e);
    if (z->names) HeapFree(GetProcessHeap(), 0, z->names);
    if (own && f != INVALID_HANDLE_VALUE) CloseHandle(f);
}

static BOOL WINAPI appx_get(SIP_SUBJECTINFO *s, DWORD *type, DWORD index, DWORD *cb, BYTE *out)
{
    zip z;
    BOOL own, ok = FALSE;
    HANDLE f;
    BYTE *p = NULL;
    DWORD n = 0, e = (DWORD)TRUST_E_NOSIGNATURE;
    if (!s || !type || !cb || index) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    f = subject(s, &own, &z);
    if (f != INVALID_HANDLE_VALUE && (p = zip_load(&z, SIGNATURE, P7X_MAX, &n)) && n > 8 && u4(p) == 0x58434B50 /* "PKCX" */) {
        n -= 4;
        *type = X509_ASN_ENCODING | PKCS_7_ASN_ENCODING;
        ok = !out || *cb >= n;
        if (out && ok) vx_memcpy(out, p + 4, n);
        *cb = n;
        e = ERROR_INSUFFICIENT_BUFFER;
    }
    if (p) HeapFree(GetProcessHeap(), 0, p);
    done(f, own, &z);
    if (!ok) SetLastError(e);
    return ok;
}

static BOOL finish(HCRYPTHASH h, BYTE *hash)
{
    DWORD n = SHA256_SIZE;
    return CryptGetHashParam(h, HP_HASHVAL, hash, &n, 0) && n == SHA256_SIZE;
}

static BOOL start_hash(HCRYPTPROV prov, HANDLE f, ULONGLONG end, BYTE *hash)
{
    HCRYPTHASH h;
    ULONGLONG at = 0;
    BYTE *b = HeapAlloc(GetProcessHeap(), 0, 1 << 20);
    BOOL ok = b && CryptCreateHash(prov, CALG_SHA_256, 0, 0, &h);
    if (ok) {
        while (ok && at < end) {
            DWORD n = end - at > 1 << 20 ? 1 << 20 : (DWORD)(end - at);
            ok = read_at(f, at, b, n) && CryptHashData(h, b, n, 0);
            at += n;
        }
        ok = ok && finish(h, hash);
        CryptDestroyHash(h);
    }
    if (b) HeapFree(GetProcessHeap(), 0, b);
    return ok;
}

/* the directory and the end records without the signature's entry, which is the last one, from <sig> to <sig_end> */
static BOOL directory_hash(HCRYPTPROV prov, HANDLE f, const zip *z, ULONGLONG sig, ULONGLONG sig_end, BYTE *hash)
{
    ULONGLONG n, dir, cb, end64 = 0, after;
    BYTE e[22], l[20], x[56], *d = NULL;
    DWORD at = 0, last = 0, k;
    BOOL ok = FALSE, big;
    HCRYPTHASH h;
    if (z->size < 22 || !read_at(f, z->size - 22, e, 22) || u4(e) != 0x06054B50 || u2(e + 20)) return FALSE;       /* (no note) */
    n = u2(e + 10); cb = u4(e + 12); dir = u4(e + 16);
    after = z->size - 22;
    big = after >= 20 && read_at(f, after - 20, l, 20) && u4(l) == 0x07064B50;
    if (!big && (n == 0xFFFF || cb == 0xFFFFFFFF || dir == 0xFFFFFFFF)) return FALSE;
    if (big) {
        after -= 20;
        end64 = u8(l + 8);
        if (after < 56 || end64 != after - 56 || !read_at(f, end64, x, 56) || u4(x) != 0x06064B50 || u8(x + 4) != 44) return FALSE;
        after = end64;
        n = u8(x + 32); cb = u8(x + 40); dir = u8(x + 48);
        if (u8(x + 24) != n) return FALSE;
        /* both say the same, or the small one says "see there" */
        if ((u2(e + 10) != 0xFFFF && u2(e + 10) != n) || (u4(e + 12) != 0xFFFFFFFF && u4(e + 12) != cb) || (u4(e + 16) != 0xFFFFFFFF && u4(e + 16) != dir)) return FALSE;
    }
    if (n != z->n || !n || cb > PART_MAX || dir > after || cb != after - dir || dir != sig_end) return FALSE;       /* nothing before or after the directory */
    if (!(d = HeapAlloc(GetProcessHeap(), 0, (SIZE_T)cb + 1)) || !read_at(f, dir, d, (DWORD)cb)) goto out;
    for (k = 0; k < n; k++) {                               /* (zip_open has checked the entries) */
        last = at;
        if (cb - at < 46) goto out;
        at += 46u + u2(d + at + 28) + u2(d + at + 30) + u2(d + at + 32);
        if (at > cb) goto out;
    }
    if (at != cb) goto out;
    n--;
    if (big) {
        w8(x + 24, n); w8(x + 32, n); w8(x + 40, last); w8(x + 48, sig);
        w8(l + 8, sig + last);
    }
    if (u2(e + 8) != 0xFFFF) w2(e + 8, (DWORD)n);
    if (u2(e + 10) != 0xFFFF) w2(e + 10, (DWORD)n);
    if (u4(e + 12) != 0xFFFFFFFF) w4(e + 12, last);
    if (u4(e + 16) != 0xFFFFFFFF) w4(e + 16, (DWORD)sig);
    if (CryptCreateHash(prov, CALG_SHA_256, 0, 0, &h)) {
        ok = (!last || CryptHashData(h, d, last, 0)) && (!big || (CryptHashData(h, x, 56, 0) && CryptHashData(h, l, 20, 0))) &&
             CryptHashData(h, e, 22, 0) && finish(h, hash);
        CryptDestroyHash(h);
    }
out:
    if (d) HeapFree(GetProcessHeap(), 0, d);
    return ok;
}

static BOOL part_hash(HCRYPTPROV prov, const zip *z, const WCHAR *name, BYTE *hash)
{
    DWORD n = 0;
    BYTE *d = zip_load(z, name, PART_MAX, &n);
    HCRYPTHASH h;
    BOOL ok = d && CryptCreateHash(prov, CALG_SHA_256, 0, 0, &h);
    if (ok) {
        ok = CryptHashData(h, d, n, 0) && finish(h, hash);
        CryptDestroyHash(h);
    }
    if (d) HeapFree(GetProcessHeap(), 0, d);
    return ok;
}

static BOOL is_signed_file(HANDLE f, const zip *z, const BYTE *want, DWORD cb)
{
    static const char tag[5][5] = { "AXPC", "AXCD", "AXCT", "AXBM", "AXCI" };
    HCRYPTPROV prov = 0;
    BYTE now[SHA256_SIZE];
    ULONGLONG data;
    DWORD i, k, seen = 0;
    int sig = zip_find(z, SIGNATURE);
    BOOL ok;
    if (sig < 0 || (DWORD)sig != z->n - 1 || cb < 4 || u4(want) != 0x58505041 /* "APPX" */ || (cb - 4) % 36) return FALSE;
    if (!zip_place(z, (DWORD)sig, &data) || !CryptAcquireContextW(&prov, NULL, NULL, PROV_RSA_AES, CRYPT_VERIFYCONTEXT)) return FALSE;
    for (ok = TRUE, i = 4; ok && i < cb; i += 36) {
        for (k = 0; k < 5 && u4(want + i) != u4((const BYTE *)tag[k]); k++) ;
        if (k == 5 || seen & 1u << k) ok = FALSE;           /* (what is not known cannot be vouched for) */
        else if (k == 0) ok = start_hash(prov, f, z->e[sig].at, now);
        else if (k == 1) ok = directory_hash(prov, f, z, z->e[sig].at, data + z->e[sig].packed, now);
        else ok = part_hash(prov, z, k == 2 ? L"[Content_Types].xml" : k == 3 ? L"AppxBlockMap.xml" : L"AppxMetadata\\CodeIntegrity.cat", now);
        seen |= 1u << k;
        for (k = 0; ok && k < SHA256_SIZE; k++) ok = now[k] == want[i + 4 + k];
    }
    CryptReleaseContext(prov, 0);
    /* a CodeIntegrity.cat that nobody signed for is not there in a real package */
    return ok && (seen & 15) == 15 && (seen & 16 || zip_find(z, L"AppxMetadata\\CodeIntegrity.cat") < 0);
}

static BOOL WINAPI appx_verify(SIP_SUBJECTINFO *s, SIP_INDIRECT_DATA *d)
{
    zip z;
    BOOL own, ok = FALSE;
    HANDLE f;
    if (!s || !d || !d->DigestAlgorithm.pszObjId || vx_stricmp(d->DigestAlgorithm.pszObjId, "2.16.840.1.101.3.4.2.1")) {
        SetLastError((DWORD)TRUST_E_BAD_DIGEST);            /* (packages are signed with SHA-256; others are not known here) */
        return FALSE;
    }
    f = subject(s, &own, &z);
    if (f != INVALID_HANDLE_VALUE) ok = is_signed_file(f, &z, d->Digest.pbData, d->Digest.cbData);
    done(f, own, &z);
    if (!ok) SetLastError((DWORD)TRUST_E_BAD_DIGEST);
    return ok;
}

/* signing packages is not done here */
static BOOL WINAPI appx_put(SIP_SUBJECTINFO *s, DWORD type, DWORD *index, DWORD cb, BYTE *d)
{ (void)s; (void)type; (void)index; (void)cb; (void)d; SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
static BOOL WINAPI appx_create(SIP_SUBJECTINFO *s, DWORD *cb, SIP_INDIRECT_DATA *d)
{ (void)s; (void)cb; (void)d; SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
static BOOL WINAPI appx_remove(SIP_SUBJECTINFO *s, DWORD index)
{ (void)s; (void)index; SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }

static BOOL CALLBACK appx_init(PINIT_ONCE once, PVOID unused, PVOID *ctx)
{
#define GUIDTEXT "{0AC5DF4B-CE07-4DE2-B76E-23C839A09FD1}"
    static const struct { const char *name; CRYPT_OID_FUNC_ENTRY e; } f[] = {
        { "CryptSIPDllGetSignedDataMsg", { GUIDTEXT, (void *)appx_get } }, { "CryptSIPDllPutSignedDataMsg", { GUIDTEXT, (void *)appx_put } },
        { "CryptSIPDllCreateIndirectData", { GUIDTEXT, (void *)appx_create } }, { "CryptSIPDllVerifyIndirectData", { GUIDTEXT, (void *)appx_verify } },
        { "CryptSIPDllRemoveSignedDataMsg", { GUIDTEXT, (void *)appx_remove } } };
    unsigned i;
    (void)once; (void)unused; (void)ctx;
    for (i = 0; i < 5; i++)
        if (!CryptInstallOIDFunctionAddress(NULL, 0, f[i].name, 1, &f[i].e, CRYPT_INSTALL_OID_FUNC_BEFORE_FLAG))
            vx_trace("WinVerifyTrust: packages could not be added");
    return TRUE;
}

/* a package, by what is in it: a zip file with the signature's entry */
static BOOL is_package(const WINTRUST_FILE_INFO *w)
{
    SIP_SUBJECTINFO s;
    LARGE_INTEGER zero = { { 0 } }, was;
    BOOL own, yes = FALSE, handle;
    BYTE b[4];
    HANDLE f;
    zip z;
    vx_memset(&s, 0, sizeof(s));
    s.hFile = w->hFile;
    s.pwsFileName = w->pcwszFilePath;
    handle = w->hFile && w->hFile != INVALID_HANDLE_VALUE;
    if (handle && !SetFilePointerEx(w->hFile, zero, &was, FILE_CURRENT)) return FALSE;
    f = handle ? w->hFile : w->pcwszFilePath ? CreateFileW(w->pcwszFilePath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL) : INVALID_HANDLE_VALUE;
    if (f == INVALID_HANDLE_VALUE) return FALSE;
    if (read_at(f, 0, b, 4) && u4(b) == 0x04034B50) {       /* (nearly every file asked about ends here) */
        s.hFile = f;
        if (subject(&s, &own, &z) != INVALID_HANDLE_VALUE) yes = zip_find(&z, SIGNATURE) >= 0;
        done(f, FALSE, &z);
    }
    if (handle) SetFilePointerEx(w->hFile, was, NULL, FILE_BEGIN);
    else CloseHandle(f);
    return yes;
}

BOOL appx_begin(WINTRUST_DATA *d)
{
    static INIT_ONCE once = INIT_ONCE_STATIC_INIT;
    if (!d || d->cbStruct < 48 || d->dwUnionChoice != WTD_CHOICE_FILE || !d->pFile || d->pFile->pgKnownSubject ||
        d->dwStateAction == WTD_STATEACTION_CLOSE || !is_package(d->pFile)) return FALSE;
    InitOnceExecuteOnce(&once, appx_init, NULL, NULL);
    d->pFile->pgKnownSubject = (GUID *)&g_appx;             /* what kind of file it is: Windows need not find out */
    return TRUE;
}

void appx_end(WINTRUST_DATA *d, BOOL begun)
{
    if (begun && d->dwStateAction != WTD_STATEACTION_VERIFY) d->pFile->pgKnownSubject = NULL;
    /* (after VERIFY it stays for the calls that go on with the same state, until this one) */
    if (d && d->cbStruct >= 48 && d->dwUnionChoice == WTD_CHOICE_FILE && d->dwStateAction == WTD_STATEACTION_CLOSE && d->pFile &&
        d->pFile->pgKnownSubject == (GUID *)&g_appx) d->pFile->pgKnownSubject = NULL;
}
