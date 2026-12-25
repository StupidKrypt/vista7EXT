/* httpvx.dll - httpapi companion for Windows Vista and 7: HttpPrepareUrl (Windows 8).
 *
 * Microsoft Learn: it "parses, analyzes, and normalizes a non-normalized Unicode or
 * punycode URL so it is safe and valid to use in other HTTP functions". What those take in
 * one form only is the host's name: letters outside ASCII become punycode (IdnToAscii,
 * RFC 3490), and it is written small, as the scheme is. The path stays: http.sys decodes
 * and checks it itself. */
#include "../common/vx.h"

static WCHAR small(WCHAR c) { return c >= 'A' && c <= 'Z' ? (WCHAR)(c + 32) : c; }

VX_EXPORT ULONG WINAPI vx_HttpPrepareUrl(PVOID reserved, ULONG flags, PCWSTR url, PWSTR *out)
{
    const WCHAR *host, *end, *port;
    WCHAR *r, *d;
    SIZE_T len;
    BOOL ascii = TRUE;
    VX_TRACE("HttpPrepareUrl");
    if (reserved || flags || !url || !out) return ERROR_INVALID_PARAMETER;
    *out = NULL;
    len = vx_wcslen(url);
    if (len > 0xFFFF) return ERROR_INVALID_PARAMETER;
    if (!vx_wcsnicmp(url, L"http://", 7)) host = url + 7;
    else if (!vx_wcsnicmp(url, L"https://", 8)) host = url + 8;
    else return ERROR_INVALID_PARAMETER;
    for (end = host; *end && *end != '/' && *end != '?' && *end != '#'; end++) if (*end >= 0x80) ascii = FALSE;
    port = end;
    if (*host != '[') for (port = host; port < end && *port != ':'; port++) ;       /* ("[" starts an IPv6 address) */
    if (port == host) return ERROR_INVALID_PARAMETER;
    if (!(r = HeapAlloc(GetProcessHeap(), 0, (len + 256 + 2) * sizeof(WCHAR)))) return ERROR_NOT_ENOUGH_MEMORY;
    for (d = r; url < host; url++) *d++ = small(*url);
    if (ascii) for (; url < port; url++) *d++ = small(*url);
    else {
        int (WINAPI *to_ascii)(DWORD, LPCWSTR, int, LPWSTR, int) = (void *)vx_native(L"normaliz.dll", "IdnToAscii");
        int n = to_ascii ? to_ascii(0, host, (int)(port - host), d, 256) : 0;
        if (n <= 0) {
            DWORD e = to_ascii ? GetLastError() : ERROR_PROC_NOT_FOUND;
            HeapFree(GetProcessHeap(), 0, r);
            return e ? e : ERROR_INVALID_PARAMETER;
        }
        for (; n; n--, d++) *d = small(*d);
    }
    for (; port < end; port++) *d++ = *port;
    if (*end != '/') *d++ = '/';                    /* "http://name" is its root */
    while (*end) *d++ = *end++;
    *d = 0;
    *out = r;
    return ERROR_SUCCESS;
}
