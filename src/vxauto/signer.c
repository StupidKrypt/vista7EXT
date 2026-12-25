/* signer.c - is a program Microsoft's own? */
#include "vxauto_int.h"
#include "../common/setupkind.h"
#include <wincrypt.h>
#include <wintrust.h>
#include <mscat.h>

/* a program's own signature: the PKCS#7 block the header's security
 * directory points at (a file offset). Only the headers and that block are
 * read - Windows' own CryptQueryObject on the file reads all of it, a minute
 * for a 200 MB setup on a slow disk. NULL: not signed this way. */
static BYTE *signature_block(const WCHAR *path, DWORD *len)
{
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    BYTE hdr[1024], *blob = NULL;
    DWORD got = 0, size, nt, off = 0, cb = 0;
    if (f == INVALID_HANDLE_VALUE) return NULL;
    size = GetFileSize(f, NULL);
    if (ReadFile(f, hdr, sizeof(hdr), &got, NULL) && got >= 0x100 && hdr[0] == 'M' && hdr[1] == 'Z' &&
        (nt = *(DWORD *)(hdr + 0x3C)) <= got - 0x100 && *(DWORD *)(hdr + nt) == IMAGE_NT_SIGNATURE) {
        WORD magic = *(WORD *)(hdr + nt + 24);
        /* DataDirectory[4] (security): after the optional header's fixed part */
        DWORD dd = nt + 24 + (magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC ? 112 : 96) + 4 * 8;
        if (dd + 8 <= got) { off = *(DWORD *)(hdr + dd); cb = *(DWORD *)(hdr + dd + 4); }
    }
    /* a WIN_CERTIFICATE: length, revision, type 2 (PKCS#7 signed data), the block */
    if (off && cb > 8 && cb <= (4u << 20) && off < size && cb <= size - off && (blob = HeapAlloc(GetProcessHeap(), 0, cb))) {
        if (SetFilePointer(f, (LONG)off, NULL, FILE_BEGIN) != off || !ReadFile(f, blob, cb, &got, NULL) || got != cb ||
            *(WORD *)(blob + 6) != WIN_CERT_TYPE_PKCS_SIGNED_DATA || *(DWORD *)blob < 8 || *(DWORD *)blob > cb) {
            HeapFree(GetProcessHeap(), 0, blob);
            blob = NULL;
        } else *len = *(DWORD *)blob;
    }
    CloseHandle(f);
    return blob;
}

/* the organization in a file's own (embedded) signature: 1 Microsoft,
 * 0 someone else, -1 not signed this way. The file is not hashed. */
static int embedded_by_microsoft(const WCHAR *path)
{
    HCERTSTORE store = NULL;
    HCRYPTMSG msg = NULL;
    DWORD enc = 0, ct, ft, n = 0, len = 0;
    CERT_BLOB cb;
    BYTE *blob = signature_block(path, &len);
    int r = 0;
    if (!blob) return -1;
    cb.cbData = len - 8;
    cb.pbData = blob + 8;
    if (!CryptQueryObject(CERT_QUERY_OBJECT_BLOB, &cb, CERT_QUERY_CONTENT_FLAG_PKCS7_SIGNED, CERT_QUERY_FORMAT_FLAG_BINARY,
                          0, &enc, &ct, &ft, &store, &msg, NULL)) {
        HeapFree(GetProcessHeap(), 0, blob);
        return -1;
    }
    HeapFree(GetProcessHeap(), 0, blob);
    if (CryptMsgGetParam(msg, CMSG_SIGNER_INFO_PARAM, 0, NULL, &n) && n) {
        CMSG_SIGNER_INFO *si = HeapAlloc(GetProcessHeap(), 0, n);
        if (si && CryptMsgGetParam(msg, CMSG_SIGNER_INFO_PARAM, 0, si, &n)) {
            CERT_INFO cinfo;
            PCCERT_CONTEXT c;
            vx_memset(&cinfo, 0, sizeof(cinfo));
            cinfo.Issuer = si->Issuer;
            cinfo.SerialNumber = si->SerialNumber;
            if ((c = CertFindCertificateInStore(store, enc, 0, CERT_FIND_SUBJECT_CERT, &cinfo, NULL))) {
                WCHAR org[256] = L"";
                CertGetNameStringW(c, CERT_NAME_ATTR_TYPE, 0, (void *)szOID_ORGANIZATION_NAME, org, 256);
                r = contains_ci(org, L"Microsoft");
                CertFreeCertificateContext(c);
            }
        }
        if (si) HeapFree(GetProcessHeap(), 0, si);
    }
    if (store) CertCloseStore(store, 0);
    if (msg) CryptMsgClose(msg);
    return r;
}

/* signed by Microsoft: its own signature names Microsoft, or (no signature
 * of its own) Windows' catalogs list it. The signature is looked at first:
 * the catalog lookup hashes the whole file. */
BOOL by_microsoft(const WCHAR *path)
{
    HCATADMIN ca;
    BOOL r = FALSE;
    int e = embedded_by_microsoft(path);
    if (e >= 0) return e == 1;
    if (CryptCATAdminAcquireContext(&ca, NULL, 0)) {
        HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
        if (f != INVALID_HANDLE_VALUE) {
            BYTE hash[64];
            DWORD hl = sizeof(hash);
            /* read once in 1 MB pieces first (one buffer, reused), so that
             * Windows' hash takes the file from the cache: on a slow disk its
             * own smaller reads take several times as long */
            BYTE *buf = HeapAlloc(GetProcessHeap(), 0, 1 << 20);
            DWORD got;
            if (buf) {
                while (ReadFile(f, buf, 1 << 20, &got, NULL) && got) ;
                HeapFree(GetProcessHeap(), 0, buf);
                SetFilePointer(f, 0, NULL, FILE_BEGIN);
            }
            if (CryptCATAdminCalcHashFromFileHandle(f, &hl, hash, 0)) {
                HCATINFO ci = CryptCATAdminEnumCatalogFromHash(ca, hash, hl, 0, NULL);
                if (ci) { r = TRUE; CryptCATAdminReleaseCatalogContext(ca, ci, 0); }
            }
            CloseHandle(f);
        }
        CryptCATAdminReleaseContext(ca, 0);
    }
    return r;
}

/* An update to a part of Windows itself, by Microsoft (its signature, and its name or what its
 * version information says): never run with VistaExt, also when it cannot start by itself. Not
 * the runtimes: a setup for one may need VistaExt to start. */
BOOL windows_update_part(const WCHAR *path)
{
    static const WCHAR *const words[] = { L"Windows Update", L"Update for Windows", L"Security Update", L"Hotfix", L"Service Pack",
                                    L"Windows Malicious", L"Windows Defender", L"Malware" };
    const WCHAR *b = setup_base_name(path);
    int e = embedded_by_microsoft(path), i;
    if (e == 0) return FALSE;
    if (e < 0) return by_microsoft(path);                 /* Windows' catalogs: Windows' own */
    if (!vx_wcsnicmp(b, L"KB", 2) || !vx_wcsnicmp(b, L"mpam", 4) || !vx_wcsnicmp(b, L"mpsigstub", 9) ||
        (!vx_wcsnicmp(b, L"Windows", 7) && contains_ci(b, L"-KB"))) return TRUE;
    for (i = 0; i < (int)(sizeof(words) / sizeof(words[0])); i++) if (contains_ci(b, words[i])) return TRUE;
    return version_strings_have(path, words, sizeof(words) / sizeof(words[0]));
}

/* One of Microsoft's that must see the real Windows: a part of Windows or an
 * update to it (listed in Windows' catalogs, or named so), a runtime or
 * redistributable (Visual C++, .NET, DirectX, WebView2's full package): they choose by the
 * real version what to install, and a runtime installed for another Windows
 * breaks every program using it. Microsoft's applications (VS Code's,
 * Teams', PowerToys' setups: Inno Setup, WiX) are setups like anyone
 * else's: watched, and told the version when they refuse this Windows. */
BOOL microsoft_component(const WCHAR *path)
{
    static const WCHAR *words[] = { L"Visual C++", L"vc_redist", L"vcredist", L"Redistributable", L".NET", L"dotnet",
                                    L"Runtime", L"DirectX", L"DXSETUP", L"dxweb", L"WebView2", L"Windows Installer",
                                    L"Windows Management Framework", L"Windows Update", L"Update for", L"Security Update",
                                    L"Hotfix", L"Service Pack", L"Windows Malicious", L"Windows Defender" };
    const WCHAR *b = setup_base_name(path);
    int e = embedded_by_microsoft(path), i;
    if (e == 0) return FALSE;
    if (e < 0) return by_microsoft(path);                 /* Windows' catalogs: Windows' own */
    /* Edge's and WebView2's online setup: it unpacks an updater made for Windows 10
     * and starts it, and Microsoft's server offers the program by the version told.
     * Left alone, the updater ended with 0x8007007F on Vista and 7, and with it every
     * setup that brings WebView2 along (the Epic Games Launcher's, a real Vista PC). */
    if (vxp_omaha_setup(path)) return FALSE;
    if (!vx_wcsnicmp(b, L"NDP", 3) || !vx_wcsnicmp(b, L"KB", 2) || contains_ci(b, L"-KB")) return TRUE;
    for (i = 0; i < (int)(sizeof(words) / sizeof(words[0])); i++) if (contains_ci(b, words[i])) return TRUE;
    return version_strings_have(path, words, sizeof(words) / sizeof(words[0]));
}
