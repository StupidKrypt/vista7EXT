/* netvx.dll - netapi32 companion for Windows Vista, 7 and 8: Windows 10's
 * NetGetAadJoinInformation and NetFreeAadJoinInformation.
 *
 * Chromium (chrome.dll, msedge.dll, the Epic Games Launcher's libcef.dll)
 * loads them on demand to learn whether the PC is joined to Azure AD (Entra
 * ID); Steam's web helper asked for them on a real Windows 7 PC. These
 * Windows know no Azure AD join, so the answer is Windows 10's for a PC that
 * is not joined and has no work account: S_OK and no join information
 * (Microsoft Learn, NetGetAadJoinInformation: "If this parameter is NULL,
 * the device is not joined to Azure AD and the current user added no Azure
 * AD work accounts"). Everything else netapi32 has is forwarded. */
#include "../common/vx.h"

VX_EXPORT HRESULT WINAPI vx_NetGetAadJoinInformation(LPCWSTR tenant, PVOID *info)
{
    VX_TRACE("NetGetAadJoinInformation");
    if (!info) return E_INVALIDARG;
    *info = NULL;
    return S_OK;
}

/* nothing was ever given out, so there is nothing to free (NULL included) */
VX_EXPORT void WINAPI vx_NetFreeAadJoinInformation(PVOID info)
{
    VX_TRACE("NetFreeAadJoinInformation");
}
