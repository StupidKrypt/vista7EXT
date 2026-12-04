/* wintrvx.dll - wintrust companion: signatures of files whose header VistaExt
 * had to change.
 *
 * Windows does not start a program whose header asks for a newer Windows, so
 * VistaExt lowers that version in the file (patchlib.c) and keeps the original
 * beside it as <file>.vxorig. The file's signature no longer matches then, and
 * a program that checks itself or its parts stops: Spotify ("WinVerifyTrust
 * failed: the digital signature of the object did not verify") and everything
 * else built on CEF's bootstrap.
 *
 * In programs VistaExt runs, WinVerifyTrust is given the original for such a
 * file. The check itself stays Windows' own and complete: the original is used
 * only if the file is the same byte for byte except for VistaExt's two header
 * fields (version and checksum). A file changed in any other way is checked as
 * it is, and fails as it should.
 *
 * On Vista, WinVerifyTrust also learns SHA-256: see "sha2" below.
 *
 * Also added: the two catalog functions of Windows 8 that let a caller choose
 * the hash. Before Windows 8 there is SHA-1 only; any other gets the
 * documented NTE_BAD_ALGID, so that the caller takes the default.
 *
 * Microsoft Learn: WinVerifyTrust, WINTRUST_DATA, WINTRUST_FILE_INFO ("hFile:
 * optional, file handle to the open file to be verified"),
 * CryptCATAdminAcquireContext2, CryptCATAdminCalcHashFromFileHandle2. */
#include "../common/vx.h"
#include <wintrust.h>
#include <mscat.h>

#define CHUNK 0x10000

static DWORD read_at(HANDLE f, BYTE *b, DWORD n)
{
    DWORD got = 0, all = 0;
    while (all < n && ReadFile(f, b + all, n - all, &got, NULL) && got) all += got;
    return all;
}

/* b: the file's first n bytes. Where the header version is (the checksum is
 * 16 bytes after it, PE32 and PE32+ alike); 0: not a program file */
static DWORD version_field(const BYTE *b, DWORD n)
{
    DWORD nt;
    if (n < 0x200 || b[0] != 'M' || b[1] != 'Z') return 0;
    nt = *(const DWORD *)(b + 0x3C);
    if (nt > n - 0x100 || *(const DWORD *)(b + nt) != IMAGE_NT_SIGNATURE) return 0;
    return nt + 24 + 48;
}

/* The original of a file VistaExt changed, open for reading, if nothing but
 * the two fields differs; else INVALID_HANDLE_VALUE. */
static HANDLE original_of(const WCHAR *path, WCHAR *orig, SIZE_T cch)
{
    HANDLE f, o;
    LARGE_INTEGER a, b;
    BYTE *m = NULL, *n;
    DWORD got, i, at = 0;
    BOOL same = FALSE, first = TRUE;
    if (!path || vx_wcslen(path) + 8 > cch) return INVALID_HANDLE_VALUE;
    vx_wcscpyn(orig, path, cch);
    vx_wcscatn(orig, L".vxorig", cch);
    o = CreateFileW(orig, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (o == INVALID_HANDLE_VALUE) return o;
    f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (f != INVALID_HANDLE_VALUE) {
        if (GetFileSizeEx(f, &a) && GetFileSizeEx(o, &b) && a.QuadPart == b.QuadPart &&
            (m = HeapAlloc(GetProcessHeap(), 0, 2 * CHUNK))) {
            n = m + CHUNK;
            for (same = TRUE; same; first = FALSE) {
                got = read_at(f, m, CHUNK);
                if (read_at(o, n, CHUNK) != got) { same = FALSE; break; }
                if (first) {
                    if (!(at = version_field(n, got))) { same = FALSE; break; }
                    for (i = 0; i < 4; i++) { m[at + i] = n[at + i]; m[at + 16 + i] = n[at + 16 + i]; }
                }
                for (i = 0; i < got && m[i] == n[i]; i++) ;
                if (i < got) same = FALSE;
                a.QuadPart -= got;
                if (got < CHUNK) break;
            }
            if (a.QuadPart) same = FALSE;                     /* (not read to the end) */
            HeapFree(GetProcessHeap(), 0, m);
        }
        CloseHandle(f);
    }
    a.QuadPart = 0;
    if (same && SetFilePointerEx(o, a, NULL, FILE_BEGIN)) return o;
    CloseHandle(o);
    return INVALID_HANDLE_VALUE;
}

#if VX_OS < 601
/* ---- sha2: program files signed with SHA-256, on Vista -------------------------
 * Vista's wintrust hashes program files with MD5 and SHA-1 only; every file
 * signed since 2016 (SHA-256) "did not verify" (0x80096010, seen in its code:
 * CertOIDToAlgId knows no CryptoAPI number for SHA-256, and its image hash has
 * room for 20 bytes). Programs that check their own files then stop: Spotify,
 * everything on CEF, updaters.
 *
 * Windows lets a program supply that one step for itself, without a change of
 * the registry: CryptInstallOIDFunctionAddress for the function wintrust asks
 * "does this file match the hash in its signature?"
 * (CryptSIPDllVerifyIndirectData, for the subject type "program file").
 * Only for SHA-256, 384 and 512 it is answered here; all else goes on to
 * Windows' own. Who signed, the certificates, their purpose and the time stamp
 * are checked by Windows as before.
 *
 * The hash: Microsoft, "Windows Authenticode Portable Executable Signature
 * Format": the whole file without the header's checksum, the entry of the
 * certificate table in the data directories, and that table itself. It has to
 * be the last thing in the file here: otherwise the answer is "no". */
static const GUID g_pe = { 0xC689AAB8, 0x8E78, 0x11D0, { 0x8C, 0x47, 0x00, 0xC0, 0x4F, 0xC2, 0x95, 0xEE } };
typedef BOOL (WINAPI *sip_verify_fn)(SIP_SUBJECTINFO *, SIP_INDIRECT_DATA *);
static sip_verify_fn g_sip;

/* p(from..to) of the file into the hash */
static BOOL hash_part(HCRYPTHASH h, HANDLE map, ULONGLONG from, ULONGLONG to)
{
    while (from < to) {
        ULONGLONG at = from & ~(ULONGLONG)0xFFFF;
        SIZE_T n = (SIZE_T)(to - at < 0x1000000 ? to - at : 0x1000000);
        const BYTE *v = MapViewOfFile(map, FILE_MAP_READ, (DWORD)(at >> 32), (DWORD)at, n);
        BOOL ok = v && CryptHashData(h, v + (from - at), (DWORD)(n - (SIZE_T)(from - at)), 0);
        if (v) UnmapViewOfFile(v);
        if (!ok) return FALSE;
        from = at + n;
    }
    return TRUE;
}

static BOOL matches(HANDLE f, ALG_ID alg, const CRYPT_HASH_BLOB *want)
{
    LARGE_INTEGER size;
    HANDLE map = NULL;
    const BYTE *v = NULL;
    HCRYPTPROV prov = 0;
    HCRYPTHASH h = 0;
    BYTE got[64];
    DWORD n = sizeof(got), nt, sum, dir, tab = 0, len = 0, i, diff = 1;
    if (!GetFileSizeEx(f, &size) || size.QuadPart < 0x400 || !(map = CreateFileMappingW(f, NULL, PAGE_READONLY, 0, 0, NULL))) return FALSE;
    if ((v = MapViewOfFile(map, FILE_MAP_READ, 0, 0, 0x400))) {
        nt = *(const DWORD *)(v + 0x3C);
        if (v[0] == 'M' && v[1] == 'Z' && nt <= 0x400 - 0x100 && *(const DWORD *)(v + nt) == IMAGE_NT_SIGNATURE) {
            WORD magic = *(const WORD *)(v + nt + 24);
            sum = nt + 24 + 64;
            dir = nt + 24 + (magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC ? 112 : 96) + 8 * IMAGE_DIRECTORY_ENTRY_SECURITY;
            tab = *(const DWORD *)(v + dir);
            len = *(const DWORD *)(v + dir + 4);
            if (tab < dir + 8 || len < 8 || (ULONGLONG)tab + len != (ULONGLONG)size.QuadPart) tab = 0;
        }
        UnmapViewOfFile(v);
    }
    if (tab && CryptAcquireContextW(&prov, NULL, NULL, PROV_RSA_AES, CRYPT_VERIFYCONTEXT) && CryptCreateHash(prov, alg, 0, 0, &h) &&
        hash_part(h, map, 0, sum) && hash_part(h, map, sum + 4, dir) && hash_part(h, map, dir + 8, tab) &&
        CryptGetHashParam(h, HP_HASHVAL, got, &n, 0) && n == want->cbData)
        for (diff = 0, i = 0; i < n; i++) diff |= got[i] ^ want->pbData[i];
    if (h) CryptDestroyHash(h);
    if (prov) CryptReleaseContext(prov, 0);
    CloseHandle(map);
    return !diff;
}

static BOOL WINAPI sip_verify(SIP_SUBJECTINFO *s, SIP_INDIRECT_DATA *d)
{
    static const struct { const char *oid; ALG_ID alg; } a[] = {
        { "2.16.840.1.101.3.4.2.1", CALG_SHA_256 }, { "2.16.840.1.101.3.4.2.2", CALG_SHA_384 }, { "2.16.840.1.101.3.4.2.3", CALG_SHA_512 } };
    ALG_ID alg = 0;
    HANDLE f;
    BOOL own, ok;
    unsigned i;
    if (s && d && d->DigestAlgorithm.pszObjId && s->pgSubjectType && IsEqualGUID(s->pgSubjectType, &g_pe))
        for (i = 0; i < 3; i++) if (!vx_stricmp(d->DigestAlgorithm.pszObjId, a[i].oid)) alg = a[i].alg;
    if (!alg) return g_sip(s, d);
    f = s->hFile;
    own = !f || f == INVALID_HANDLE_VALUE;
    if (own) f = s->pwsFileName ? CreateFileW(s->pwsFileName, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL) : INVALID_HANDLE_VALUE;
    if (f == INVALID_HANDLE_VALUE) return FALSE;
    ok = matches(f, alg, &d->Digest);
    if (own) CloseHandle(f);
    if (!ok) SetLastError((DWORD)TRUST_E_BAD_DIGEST);
    return ok;
}

static void sha2(void)
{
    static const char guid[] = "{C689AAB8-8E78-11D0-8C47-00C04FC295EE}";
    static const CRYPT_OID_FUNC_ENTRY e = { guid, (void *)sip_verify };
    static volatile LONG once;
    if (InterlockedCompareExchange(&once, 1, 0)) return;
    if (!(g_sip = (sip_verify_fn)(void *)GetProcAddress(GetModuleHandleW(L"wintrust.dll"), "CryptSIPVerifyIndirectData")) ||
        !CryptInstallOIDFunctionAddress(NULL, 0, "CryptSIPDllVerifyIndirectData", 1, &e,
                                        CRYPT_INSTALL_OID_FUNC_BEFORE_FLAG))
        vx_trace("WinVerifyTrust: SHA-256 could not be added");
}
#else
#define sha2() ((void)0)
#endif

typedef LONG (WINAPI *wvt_fn)(HWND, GUID *, void *);

static LONG verify(wvt_fn real, HWND w, GUID *action, WINTRUST_DATA *d)
{
    WINTRUST_FILE_INFO fi, *own;
    WCHAR orig[MAX_PATH + 8];
    HANDLE o = INVALID_HANDLE_VALUE;
    LONG r;
    DWORD err;
    sha2();
    if (d && d->cbStruct > FIELD_OFFSET(WINTRUST_DATA, dwStateAction) + sizeof(DWORD) && d->dwUnionChoice == WTD_CHOICE_FILE &&
        d->dwStateAction != WTD_STATEACTION_CLOSE && d->pFile && d->pFile->cbStruct >= FIELD_OFFSET(WINTRUST_FILE_INFO, pgKnownSubject))
        o = original_of(d->pFile->pcwszFilePath, orig, MAX_PATH + 8);
    if (o == INVALID_HANDLE_VALUE) return real(w, action, d);
    vx_trace("WinVerifyTrust: the original of a file whose header VistaExt changed");
    own = d->pFile;
    ZeroMemory(&fi, sizeof(fi));
    memcpy(&fi, own, own->cbStruct < sizeof(fi) ? own->cbStruct : sizeof(fi));
    fi.pcwszFilePath = orig;
    fi.hFile = o;                        /* ours, so Windows opens (and later closes) none itself */
    d->pFile = &fi;
    r = real(w, action, d);
    err = GetLastError();
    d->pFile = own;
    CloseHandle(o);
    SetLastError(err);                   /* (callers ask for it: "not signed" or "unknown") */
    return r;
}

VX_EXPORT LONG WINAPI vx_WinVerifyTrust(HWND w, GUID *action, LPVOID data)
{ return verify((wvt_fn)(void *)WinVerifyTrust, w, action, data); }

VX_EXPORT HRESULT WINAPI vx_WinVerifyTrustEx(HWND w, GUID *action, WINTRUST_DATA *data)
{ return verify((wvt_fn)(void *)WinVerifyTrustEx, w, action, data); }

#if VX_OS < 602   /* Windows 8 and later have them: their .def forwards there */
#define TRUST L"wintrust.dll"
#ifndef NTE_BAD_ALGID
#define NTE_BAD_ALGID ((HRESULT)0x80090008)
#endif

/* (_UPDATE: an update can add them to Windows 7) */
VX_EXPORT BOOL WINAPI vx_CryptCATAdminAcquireContext2(HCATADMIN *out, const GUID *subsystem, PCWSTR alg, const void *policy, DWORD flags)
{ VX_NATIVE_UPDATE(TRUST, CryptCATAdminAcquireContext2, BOOL, (HCATADMIN *out, const GUID *subsystem, PCWSTR alg, const void *policy, DWORD flags),
                   (out, subsystem, alg, policy, flags));
    if (!out || flags) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    *out = NULL;
    if (policy || (alg && vx_wcsicmp(alg, L"SHA1"))) { SetLastError((DWORD)NTE_BAD_ALGID); return FALSE; }
    return CryptCATAdminAcquireContext(out, subsystem, 0);
}

VX_EXPORT BOOL WINAPI vx_CryptCATAdminCalcHashFromFileHandle2(HCATADMIN admin, HANDLE file, DWORD *cb, BYTE *hash, DWORD flags)
{ VX_NATIVE_UPDATE(TRUST, CryptCATAdminCalcHashFromFileHandle2, BOOL, (HCATADMIN admin, HANDLE file, DWORD *cb, BYTE *hash, DWORD flags),
                   (admin, file, cb, hash, flags));
    return CryptCATAdminCalcHashFromFileHandle(file, cb, hash, flags);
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
