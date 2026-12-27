/* wintrvx.dll - wintrust companion.
 *
 * Vista: WinVerifyTrust learns SHA-256, see "sha2" below.
 *
 * Vista and 7: the two catalog functions of Windows 8 that let a caller choose
 * the hash. Before Windows 8 there is SHA-1 only; any other gets the
 * documented NTE_BAD_ALGID, so that the caller takes the default.
 *
 * Microsoft Learn: WinVerifyTrust, CryptCATAdminAcquireContext2,
 * CryptCATAdminCalcHashFromFileHandle2. */
#include "../common/vx.h"
#include <wintrust.h>
#include <mscat.h>
#include "appx.h"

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
 * certificate table in the data directories, and that table itself; what
 * comes after it counts. Read, not mapped: a drive that is taken away in
 * the middle is an error then, not an exception. */
static const GUID g_pe = { 0xC689AAB8, 0x8E78, 0x11D0, { 0x8C, 0x47, 0x00, 0xC0, 0x4F, 0xC2, 0x95, 0xEE } };
typedef BOOL (WINAPI *sip_verify_fn)(SIP_SUBJECTINFO *, SIP_INDIRECT_DATA *);
static sip_verify_fn g_sip;

#define PIECE 0x10000
static BOOL read_from(HANDLE f, ULONGLONG at, BYTE *b, DWORD n)
{
    LARGE_INTEGER o;
    DWORD got = 0;
    o.QuadPart = (LONGLONG)at;
    return SetFilePointerEx(f, o, NULL, FILE_BEGIN) && ReadFile(f, b, n, &got, NULL) && got == n;
}

/* p(from..to) of the file into the hash; b: PIECE bytes */
static BOOL hash_part(HCRYPTHASH h, HANDLE f, BYTE *b, ULONGLONG from, ULONGLONG to)
{
    while (from < to) {
        DWORD n = to - from < PIECE ? (DWORD)(to - from) : PIECE;
        if (!read_from(f, from, b, n) || !CryptHashData(h, b, n, 0)) return FALSE;
        from += n;
    }
    return TRUE;
}

static BOOL matches(HANDLE f, ALG_ID alg, const CRYPT_HASH_BLOB *want)
{
    LARGE_INTEGER size, zero, was;
    HCRYPTPROV prov = 0;
    HCRYPTHASH h = 0;
    BYTE got[64], *v;
    BOOL back;
    DWORD n = sizeof(got), nt = 0, sum = 0, dir = 0, tab = 0, len = 0, i, diff = 1, there;
    if (!GetFileSizeEx(f, &size) || size.QuadPart < 0x100 || !(v = HeapAlloc(GetProcessHeap(), 0, PIECE))) return FALSE;
    zero.QuadPart = 0;
    back = SetFilePointerEx(f, zero, &was, FILE_CURRENT);        /* (the caller's handle: its place is put back) */
    there = size.QuadPart > PIECE ? PIECE : (DWORD)size.QuadPart;
    if (read_from(f, 0, v, there) && v[0] == 'M' && v[1] == 'Z') {
        nt = *(const DWORD *)(v + 0x3C);
        if (nt >= 0x40 && (ULONGLONG)nt + 0x100 <= there && *(const DWORD *)(v + nt) == IMAGE_NT_SIGNATURE) {
            WORD magic = *(const WORD *)(v + nt + 24);
            sum = nt + 24 + 64;
            dir = nt + 24 + (magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC ? 112 : 96) + 8 * IMAGE_DIRECTORY_ENTRY_SECURITY;
            if (dir + 8 <= there) {
                tab = *(const DWORD *)(v + dir);
                len = *(const DWORD *)(v + dir + 4);
                if (tab < dir + 8 || len < 8 || (ULONGLONG)tab + len > (ULONGLONG)size.QuadPart) tab = 0;
            }
        }
    }
    if (tab && CryptAcquireContextW(&prov, NULL, NULL, PROV_RSA_AES, CRYPT_VERIFYCONTEXT) && CryptCreateHash(prov, alg, 0, 0, &h) &&
        hash_part(h, f, v, 0, sum) && hash_part(h, f, v, sum + 4, dir) && hash_part(h, f, v, dir + 8, tab) &&
        hash_part(h, f, v, (ULONGLONG)tab + len, (ULONGLONG)size.QuadPart) &&
        CryptGetHashParam(h, HP_HASHVAL, got, &n, 0) && n == want->cbData)
        for (diff = 0, i = 0; i < n; i++) diff |= got[i] ^ want->pbData[i];
    if (h) CryptDestroyHash(h);
    if (prov) CryptReleaseContext(prov, 0);
    if (back) SetFilePointerEx(f, was, NULL, FILE_BEGIN);
    HeapFree(GetProcessHeap(), 0, v);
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

static BOOL CALLBACK sha2_init(PINIT_ONCE once, PVOID unused, PVOID *ctx)
{
    static const char guid[] = "{C689AAB8-8E78-11D0-8C47-00C04FC295EE}";
    static const CRYPT_OID_FUNC_ENTRY e = { guid, (void *)sip_verify };
    if (!(g_sip = (sip_verify_fn)(void *)GetProcAddress(GetModuleHandleW(L"wintrust.dll"), "CryptSIPVerifyIndirectData")) ||
        !CryptInstallOIDFunctionAddress(NULL, 0, "CryptSIPDllVerifyIndirectData", 1, &e,
                                        CRYPT_INSTALL_OID_FUNC_BEFORE_FLAG))
        vx_trace("WinVerifyTrust: SHA-256 could not be added");
    return TRUE;
}

static void sha2(void)
{
    static INIT_ONCE g_sha2_once = INIT_ONCE_STATIC_INIT;
    InitOnceExecuteOnce(&g_sha2_once, sha2_init, NULL, NULL);
}

typedef struct {
    DWORD cbSize;
    DWORD dwVersion;
    BOOL  isMultiSign;
    DWORD dwReserved;
} VX_SIP_CAPSET_V2;

VX_EXPORT BOOL WINAPI vx_CryptSIPGetCaps(SIP_SUBJECTINFO *s, PVOID caps)
{
    VX_SIP_CAPSET_V2 *c = (VX_SIP_CAPSET_V2 *)caps;
    if (!s || !c || c->cbSize < sizeof(VX_SIP_CAPSET_V2)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    c->dwVersion = 2;
    c->isMultiSign = FALSE;
    c->dwReserved = 0;
    return TRUE;
}

#endif

/* (packages: appx.c) */
#if VX_OS < 602
/* bcrypt opens an algorithm for each step of a check, and asks for the provider's function each time with its own lock held;
 * GetProcAddress takes the loader's lock. A program that checks signatures inside LdrRegisterDllNotification's call (Zoom: each
 * DLL it loads) has the loader's lock there and waits for bcrypt's: with another thread in a check, both wait for ever, and
 * every other thread with them (seen on stock Vista: tests/vm/trustlock.c). In this process bcrypt therefore finds such a
 * function in the provider's export table itself, without a lock. The providers' DLLs stay loaded: their algorithms are
 * opened once, the loader's lock first as in that call, and kept. */
static FARPROC WINAPI export_of(HMODULE m, LPCSTR name)
{
    const BYTE *b = (const BYTE *)m;
    const IMAGE_NT_HEADERS *nt;
    const IMAGE_DATA_DIRECTORY *d;
    const IMAGE_EXPORT_DIRECTORY *ed;
    const DWORD *names;
    DWORD i;
    if (m && !((ULONG_PTR)m & 0xFFFF) && !IS_INTRESOURCE(name) && *(const WORD *)b == IMAGE_DOS_SIGNATURE) {
        nt = (const IMAGE_NT_HEADERS *)(b + ((const IMAGE_DOS_HEADER *)b)->e_lfanew);
        d = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
        if (nt->Signature == IMAGE_NT_SIGNATURE && d->VirtualAddress && d->Size) {
            ed = (const IMAGE_EXPORT_DIRECTORY *)(b + d->VirtualAddress);
            names = (const DWORD *)(b + ed->AddressOfNames);
            for (i = 0; i < ed->NumberOfNames; i++) {
                const char *a = (const char *)(b + names[i]), *n = name;
                DWORD at;
                while (*a && *a == *n) a++, n++;
                if (*a != *n) continue;
                at = ((const DWORD *)(b + ed->AddressOfFunctions))[((const WORD *)(b + ed->AddressOfNameOrdinals))[i]];
                if (at - d->VirtualAddress < d->Size) break;          /* (another DLL's: Windows knows how) */
                return (FARPROC)(b + at);
            }
        }
    }
    return GetProcAddress(m, name);
}

static void own_lookup(HMODULE m)
{
    BYTE *b = (BYTE *)m;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(b + ((IMAGE_DOS_HEADER *)b)->e_lfanew);
    IMAGE_DATA_DIRECTORY *d = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    IMAGE_IMPORT_DESCRIPTOR *id = (IMAGE_IMPORT_DESCRIPTOR *)(b + d->VirtualAddress);
    void *was = (void *)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetProcAddress");
    DWORD old;
    if (!d->VirtualAddress || !was) return;
    for (; id->Name; id++) {
        void **f = (void **)(b + id->FirstThunk);
        for (; *f; f++) if (*f == was && VirtualProtect(f, sizeof(*f), PAGE_READWRITE, &old)) {
            InterlockedExchangePointer(f, (void *)export_of);
            VirtualProtect(f, sizeof(*f), old, &old);
        }
    }
}

static void crypto_ready(void)
{
    static const WCHAR *const need[] = { L"MD5", L"SHA1", L"SHA256", L"SHA384", L"SHA512", L"RSA", L"ECDSA_P256", L"ECDSA_P384", L"ECDSA_P521" };
    static volatile LONG done;
    typedef LONG (WINAPI *open_fn)(void **, LPCWSTR, LPCWSTR, ULONG);
    typedef LONG (WINAPI *lock_fn)(ULONG, ULONG *, ULONG_PTR *);
    typedef LONG (WINAPI *unlock_fn)(ULONG, ULONG_PTR);
    HMODULE nt, b, self;
    lock_fn lock;
    unlock_fn unlock;
    open_fn open;
    ULONG_PTR cookie;
    ULONG how;
    void *h;
    int i;
    if (done) return;
    nt = GetModuleHandleW(L"ntdll.dll");
    lock = (lock_fn)(void *)GetProcAddress(nt, "LdrLockLoaderLock");
    unlock = (unlock_fn)(void *)GetProcAddress(nt, "LdrUnlockLoaderLock");
    if (!lock || !unlock || lock(0, &how, &cookie) < 0) return;
    if (!done) {
        if ((b = LoadLibraryW(L"bcrypt.dll")) && (open = (open_fn)(void *)GetProcAddress(b, "BCryptOpenAlgorithmProvider")) &&
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (LPCWSTR)(void *)export_of, &self)) {
            own_lookup(b);
            for (i = 0; i < (int)(sizeof(need) / sizeof(need[0])); i++) open(&h, need[i], NULL, 0);      /* (kept) */
        }
        done = 1;
    }
    unlock(0, cookie);
}
#endif

VX_EXPORT LONG WINAPI vx_WinVerifyTrust(HWND w, GUID *action, LPVOID data)
{
    BOOL p = appx_begin(data);
    LONG r;
    DWORD e;
#if VX_OS < 602
    crypto_ready();
#endif
#if VX_OS < 601
    sha2();
#endif
    r = WinVerifyTrust(w, action, data);
    e = GetLastError();
    appx_end(data, p);
    SetLastError(e);
    return r;
}

VX_EXPORT HRESULT WINAPI vx_WinVerifyTrustEx(HWND w, GUID *action, WINTRUST_DATA *data)
{
    BOOL p = appx_begin(data);
    HRESULT r;
    DWORD e;
#if VX_OS < 602
    crypto_ready();
#endif
#if VX_OS < 601
    sha2();
#endif
    r = WinVerifyTrustEx(w, action, data);
    e = GetLastError();
    appx_end(data, p);
    SetLastError(e);
    return r;
}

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
    if (!admin) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    return CryptCATAdminCalcHashFromFileHandle(file, cb, hash, flags);
}
#endif

VX_EXPORT HRESULT WINAPI vx_WTGetSignatureInfo(PCWSTR file, HANDLE f, DWORD flags, PVOID info, PVOID *ppCertContext, HANDLE *phWVTStateData)
{
    VX_NATIVE_UPDATE(L"wintrust.dll", WTGetSignatureInfo, HRESULT,
                     (PCWSTR, HANDLE, DWORD, PVOID, PVOID *, HANDLE *),
                     (file, f, flags, info, ppCertContext, phWVTStateData));
    if (ppCertContext) *ppCertContext = NULL;
    if (phWVTStateData) *phWVTStateData = NULL;
    return E_NOTIMPL;
}
