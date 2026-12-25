/* ethernet.c - network card addresses as text (Windows 7; Microsoft Learn, ip2string.h,
 * mstcpip.h): "AB-01-2C-00-FF-09" and back. What is a wrong text, and where reading stops, is as in
 * Windows 7's; that takes a text with too few numbers and leaves the rest of the
 * address to chance, which is an error here. */
#include "../common/vx.h"
#include <winternl.h>

#define BAD ((NTSTATUS)0xC000000D)      /* STATUS_INVALID_PARAMETER */

static int digit(WCHAR c)
{
    if (c >= '0' && c <= '9') return c - '0';
    c |= 32;
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

#define BOTH(X, T) \
VX_EXPORT T *NTAPI vx_RtlEthernetAddressToString##X(const BYTE *a, T *s) \
{ \
    static const char hex[] = "0123456789ABCDEF"; \
    int i; \
    for (i = 0; i < 6; i++) { \
        if (i) *s++ = '-'; \
        *s++ = hex[a[i] >> 4]; \
        *s++ = hex[a[i] & 15]; \
    } \
    *s = 0; \
    return s;                   /* where it ends */ \
} \
VX_EXPORT NTSTATUS NTAPI vx_RtlEthernetStringToAddress##X(const T *s, const T **end, BYTE *a) \
{ \
    BYTE b[6]; \
    int i = 0, n = 0, d; \
    NTSTATUS st = BAD; \
    for (;; s++) { \
        if ((d = *s < 128 ? digit(*s) : -1) >= 0) { \
            if (n == 2) break; \
            b[i] = (BYTE)(n++ ? b[i] << 4 | d : d); \
        } else if (*s == '-' && i < 5) { \
            if (n < 2) { s++; break; } \
            i++; \
            n = 0; \
        } else { \
            if (n == 2 && i == 5 && *s != '-') st = 0; \
            break; \
        } \
    } \
    *end = s; \
    if (!st) vx_memcpy(a, b, 6); \
    return st; \
}
typedef unsigned char uchar;
BOTH(A, uchar)
BOTH(W, WCHAR)
