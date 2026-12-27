/* secctx.c - secur32's QueryContextAttributesExA and W (Windows 10; sspi.h):
 * QueryContextAttributes with the size of the caller's buffer. The attributes
 * these Windows know have fixed sizes, so a buffer that is too small for one is
 * refused, and the rest is the old function. (Part of svx on Vista, of netvx on
 * 7 and 8: secur32 has only one companion on each.) */
#define SECURITY_WIN32
#include "../common/vx.h"
#include <sspi.h>
#include <schannel.h>

static ULONG size_of(ULONG attribute)
{
    switch (attribute) {
    case SECPKG_ATTR_SIZES: return sizeof(SecPkgContext_Sizes);
    case SECPKG_ATTR_STREAM_SIZES: return sizeof(SecPkgContext_StreamSizes);
    case SECPKG_ATTR_CONNECTION_INFO: return sizeof(SecPkgContext_ConnectionInfo);
    case SECPKG_ATTR_LIFESPAN: return sizeof(SecPkgContext_Lifespan);
    case SECPKG_ATTR_CIPHER_INFO: return sizeof(SecPkgContext_CipherInfo);
    case SECPKG_ATTR_ISSUER_LIST_EX: return sizeof(SecPkgContext_IssuerListInfoEx);
    case 25: case 26: return sizeof(SecPkgContext_Bindings);           /* SECPKG_ATTR_UNIQUE_BINDINGS, _ENDPOINT_BINDINGS */
    case 35: return 2 * sizeof(DWORD) + 256;                           /* SECPKG_ATTR_APPLICATION_PROTOCOL: two numbers, the length, the name */
    case SECPKG_ATTR_NAMES: case SECPKG_ATTR_PACKAGE_INFO: case SECPKG_ATTR_REMOTE_CERT_CONTEXT: case SECPKG_ATTR_LOCAL_CERT_CONTEXT: return sizeof(void *);
    }
    return 1;
}

VX_EXPORT SECURITY_STATUS WINAPI vx_QueryContextAttributesExW(PCtxtHandle ctx, ULONG attribute, PVOID buf, ULONG size)
{
    VX_TRACE("QueryContextAttributesExW");
    if (!buf || size < size_of(attribute)) return SEC_E_BUFFER_TOO_SMALL;
    return QueryContextAttributesW(ctx, attribute, buf);
}

VX_EXPORT SECURITY_STATUS WINAPI vx_QueryContextAttributesExA(PCtxtHandle ctx, ULONG attribute, PVOID buf, ULONG size)
{
    VX_TRACE("QueryContextAttributesExA");
    if (!buf || size < size_of(attribute)) return SEC_E_BUFFER_TOO_SMALL;
    return QueryContextAttributesA(ctx, attribute, buf);
}
