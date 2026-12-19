/* ncryvx.dll - ncrypt companion. Added: key attestation ("claims") of
 * Windows 10. It proves that a key lives in a TPM or in the part of Windows 10
 * that is separated by virtualization; no older Windows can do that, so both
 * say NTE_NOT_SUPPORTED. Chrome's setup imports NCryptCreateClaim and does not
 * start without it. Microsoft Learn: NCryptCreateClaim, NCryptVerifyClaim
 * (ncrypt.h, Windows 10). */
#include "../common/vx.h"

#define NCRY L"ncrypt.dll"
#define NO_CLAIMS ((LONG)0x80090029)                      /* NTE_NOT_SUPPORTED */

/* (asked of Windows first: its ncrypt.dll may have them by an update) */
VX_EXPORT LONG WINAPI vx_NCryptCreateClaim(ULONG_PTR subject, ULONG_PTR authority, DWORD type, PVOID params, PBYTE blob, DWORD cb, DWORD *need, DWORD flags)
{ VX_NATIVE_UPDATE(NCRY, NCryptCreateClaim, LONG, (ULONG_PTR, ULONG_PTR, DWORD, PVOID, PBYTE, DWORD, DWORD *, DWORD),
                   (subject, authority, type, params, blob, cb, need, flags));
    if (need) *need = 0;
    return NO_CLAIMS;
}

VX_EXPORT LONG WINAPI vx_NCryptVerifyClaim(ULONG_PTR subject, ULONG_PTR authority, DWORD type, PVOID params, PBYTE blob, DWORD cb, PVOID out, DWORD flags)
{ VX_NATIVE_UPDATE(NCRY, NCryptVerifyClaim, LONG, (ULONG_PTR, ULONG_PTR, DWORD, PVOID, PBYTE, DWORD, PVOID, DWORD),
                   (subject, authority, type, params, blob, cb, out, flags));
    return NO_CLAIMS;
}

#if VX_OS < 602
/* Windows 8 DPAPI-NG / NCryptKeyDerivation stubs (fail cleanly with NTE_NOT_SUPPORTED
 * so .NET Data Protection, MSAL, and Chromium OSCrypt fall back to classic DPAPI). */
VX_EXPORT LONG WINAPI vx_NCryptCreateProtectionDescriptor(LPCWSTR desc, DWORD flags, PVOID *out)
{
    VX_TRACE("NCryptCreateProtectionDescriptor");
    (void)desc; (void)flags;
    if (out) *out = NULL;
    return NO_CLAIMS;
}

VX_EXPORT LONG WINAPI vx_NCryptCloseProtectionDescriptor(PVOID h)
{
    (void)h;
    return 0;
}

VX_EXPORT LONG WINAPI vx_NCryptProtectSecret(PVOID desc, DWORD flags, const BYTE *data, ULONG cb,
                                             const void *mem, HWND hwnd, BYTE **out, ULONG *cb_out)
{
    VX_TRACE("NCryptProtectSecret");
    (void)desc; (void)flags; (void)data; (void)cb; (void)mem; (void)hwnd;
    if (out) *out = NULL;
    if (cb_out) *cb_out = 0;
    return NO_CLAIMS;
}

VX_EXPORT LONG WINAPI vx_NCryptUnprotectSecret(PVOID *desc, DWORD flags, const BYTE *data, ULONG cb,
                                               const void *mem, HWND hwnd, BYTE **out, ULONG *cb_out)
{
    VX_TRACE("NCryptUnprotectSecret");
    (void)flags; (void)data; (void)cb; (void)mem; (void)hwnd;
    if (desc) *desc = NULL;
    if (out) *out = NULL;
    if (cb_out) *cb_out = 0;
    return NO_CLAIMS;
}

VX_EXPORT LONG WINAPI vx_NCryptKeyDerivation(ULONG_PTR key, PVOID params, PBYTE out, DWORD cb, DWORD *res, DWORD flags)
{
    VX_TRACE("NCryptKeyDerivation");
    (void)key; (void)params; (void)out; (void)cb; (void)flags;
    if (res) *res = 0;
    return NO_CLAIMS;
}
#endif
