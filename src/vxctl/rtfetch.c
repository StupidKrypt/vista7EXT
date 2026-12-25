/* rtfetch.c - `vxctl runtimes`: downloading Microsoft's files, and checking them.
 *
 * Plain HTTP through Windows' WinHTTP (Vista's has no TLS 1.2 by default, and
 * the addresses answer over HTTP); what arrives counts only if its SHA-256 is
 * the one in runtimes.h. Hashes with CryptoAPI's AES provider, which has SHA-1
 * and SHA-256 from Vista on (Microsoft Learn, "Microsoft AES Cryptographic
 * Provider"). */
#include "runtimes_int.h"
#include <winhttp.h>
#include <wincrypt.h>

/* the file at url into dest (through dest.part, so a broken download never
 * has the final name) */
BOOL rt_download(const WCHAR *url, const WCHAR *dest)
{
    URL_COMPONENTS u;
    WCHAR host[256], path[1024], part[MAX_PATH + 8];
    HINTERNET s = NULL, c = NULL, r = NULL;
    HANDLE f = INVALID_HANDLE_VALUE;
    DWORD status = 0, sz = sizeof(status), got, put;
    BYTE *buf = NULL;
    BOOL ok = FALSE;
    vx_memset(&u, 0, sizeof(u));
    u.dwStructSize = sizeof(u);
    u.lpszHostName = host; u.dwHostNameLength = 256;
    u.lpszUrlPath = path;  u.dwUrlPathLength = 1024;
    if (!WinHttpCrackUrl(url, 0, 0, &u)) return FALSE;
    vx_wcscpyn(part, dest, MAX_PATH);
    vx_wcscatn(part, L".part", MAX_PATH + 8);
    if (!(s = WinHttpOpen(L"VistaExt", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0))) goto done;
    WinHttpSetTimeouts(s, 15000, 15000, 30000, 30000);        /* (Setup waits for this: a PC that is offline soon knows) */
    if (!(c = WinHttpConnect(s, host, u.nPort, 0))) goto done;
    if (!(r = WinHttpOpenRequest(c, L"GET", path, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                 u.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0))) goto done;
    if (!WinHttpSendRequest(r, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(r, NULL)) goto done;
    if (!WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                             &status, &sz, WINHTTP_NO_HEADER_INDEX) || status != 200) goto done;
    f = CreateFileW(part, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE || !(buf = HeapAlloc(GetProcessHeap(), 0, 65536))) goto done;
    for (;;) {
        if (!WinHttpReadData(r, buf, 65536, &got)) goto done;
        if (!got) break;
        if (!WriteFile(f, buf, got, &put, NULL) || put != got) goto done;
    }
    CloseHandle(f);
    f = INVALID_HANDLE_VALUE;
    ok = MoveFileExW(part, dest, MOVEFILE_REPLACE_EXISTING);
done:
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    if (!ok) DeleteFileW(part);
    if (buf) HeapFree(GetProcessHeap(), 0, buf);
    if (r) WinHttpCloseHandle(r);
    if (c) WinHttpCloseHandle(c);
    if (s) WinHttpCloseHandle(s);
    return ok;
}

/* SHA-1 (CALG_SHA1) or SHA-256 (CALG_SHA_256) of a buffer, as lower-case hex */
BOOL rt_hash_hex(ALG_ID alg, const BYTE *d, SIZE_T n, char *hex /* 65 */)
{
    static const char digits[] = "0123456789abcdef";
    HCRYPTPROV p;
    HCRYPTHASH h;
    BYTE v[32];
    DWORD vl = sizeof(v), i;
    BOOL ok = FALSE;
    hex[0] = 0;
    if (!CryptAcquireContextW(&p, NULL, NULL, PROV_RSA_AES, CRYPT_VERIFYCONTEXT)) return FALSE;
    if (CryptCreateHash(p, alg, 0, 0, &h)) {
        ok = TRUE;
        while (ok && n) {
            DWORD part = n > 0x40000000 ? 0x40000000 : (DWORD)n;
            ok = CryptHashData(h, d, part, 0);
            d += part; n -= part;
        }
        if (ok && (ok = CryptGetHashParam(h, HP_HASHVAL, v, &vl, 0))) {
            for (i = 0; i < vl; i++) { hex[2 * i] = digits[v[i] >> 4]; hex[2 * i + 1] = digits[v[i] & 15]; }
            hex[2 * vl] = 0;
        }
        CryptDestroyHash(h);
    }
    CryptReleaseContext(p, 0);
    return ok;
}

/* is the file's SHA-256 the expected one (lower-case hex)? */
BOOL rt_sha256_ok(const WCHAR *path, const char *want)
{
    rt_buf b;
    char hex[65];
    BOOL ok;
    if (!rt_read_file(path, &b)) return FALSE;
    ok = rt_hash_hex(CALG_SHA_256, b.d, b.n, hex) && !vx_strcmp(hex, want);
    rt_buf_free(&b);
    return ok;
}
