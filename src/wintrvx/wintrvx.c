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

typedef LONG (WINAPI *wvt_fn)(HWND, GUID *, void *);

static LONG verify(wvt_fn real, HWND w, GUID *action, WINTRUST_DATA *d)
{
    WINTRUST_FILE_INFO fi, *own;
    WCHAR orig[MAX_PATH + 8];
    HANDLE o = INVALID_HANDLE_VALUE;
    LONG r;
    DWORD err;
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
