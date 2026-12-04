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

BOOL WINAPI DllMainCRTStartup(HINSTANCE h, DWORD r, LPVOID p)
{
    if (r == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(h);
        vx_pin((void *)DllMainCRTStartup);
    }
    return TRUE;
}
