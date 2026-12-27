/* package.c - CryptQueryObject for Windows 10's packages (.msix, .appx). A setup that has just downloaded one looks there who
 * signed it, before it installs it (Claude's); Windows before 10 finds no signature in such a file (CRYPT_E_NO_MATCH).
 * The signature is an ordinary PKCS #7 message behind four letters, in the entry AppxSignature.p7x: Windows is
 * asked about that. Whether it is valid, and for this file, is WinVerifyTrust's to say (src/wintrvx/appx.c). */
#include "../common/vx.h"
#include <wincrypt.h>
#include "../msifix/msix.h"

VX_EXPORT BOOL WINAPI vx_CryptQueryObject(DWORD kind, const void *obj, DWORD contents, DWORD formats, DWORD flags, DWORD *enc,
                                          DWORD *content, DWORD *format, HCERTSTORE *store, HCRYPTMSG *msg, const void **ctx)
{
    LARGE_INTEGER size;
    HANDLE f;
    BYTE *p = NULL;
    DWORD e, n = 0;
    CRYPT_DATA_BLOB b;
    BOOL ok = CryptQueryObject(kind, obj, contents, formats, flags, enc, content, format, store, msg, ctx);
    zip z;
    z.e = NULL; z.names = NULL;
    if (ok || kind != CERT_QUERY_OBJECT_FILE || !obj || !(contents & CERT_QUERY_CONTENT_FLAG_PKCS7_SIGNED_EMBED)) return ok;
    e = GetLastError();
    f = CreateFileW(obj, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (f != INVALID_HANDLE_VALUE) {
        if (GetFileSizeEx(f, &size)) {
            if (zip_open(&z, f, 0, (ULONGLONG)size.QuadPart)) p = zip_load(&z, L"AppxSignature.p7x", 4u << 20, &n);
            if (z.e) HeapFree(GetProcessHeap(), 0, z.e);
            if (z.names) HeapFree(GetProcessHeap(), 0, z.names);
        }
        CloseHandle(f);
    }
    if (p && n > 8 && *(DWORD UNALIGNED *)p == 0x58434B50) {
        b.pbData = p + 4; b.cbData = n - 4;
        ok = CryptQueryObject(CERT_QUERY_OBJECT_BLOB, &b, CERT_QUERY_CONTENT_FLAG_PKCS7_SIGNED, CERT_QUERY_FORMAT_FLAG_BINARY, 0, enc, content, format, store, msg, ctx);
        if (ok && content) *content = CERT_QUERY_CONTENT_PKCS7_SIGNED_EMBED;
    }
    if (p) HeapFree(GetProcessHeap(), 0, p);
    if (!ok) SetLastError(e);
    return ok;
}
