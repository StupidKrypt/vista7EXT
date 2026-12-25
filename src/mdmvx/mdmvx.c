/* mdmvx.dll - mdmregistration.dll for Windows Vista, 7 and 8 (8.1 has one).
 *
 * Browsers ask IsDeviceRegisteredWithManagement whether a company manages the PC
 * (Mobile Device Management, Windows 8.1). Windows before that can have no such
 * registration: the documented answer is success and "no". Registering cannot work
 * here; those functions are left out. */
#include "../common/vx.h"

VX_EXPORT HRESULT WINAPI vx_IsDeviceRegisteredWithManagement(BOOL *is, DWORD cch, LPWSTR upn)
{
    VX_TRACE("IsDeviceRegisteredWithManagement");
    if (!is) return E_INVALIDARG;
    *is = FALSE;
    if (upn && cch) upn[0] = 0;
    return S_OK;
}

/* "whether MDM registration is allowed": there is nothing to register with */
VX_EXPORT HRESULT WINAPI vx_IsManagementRegistrationAllowed(BOOL *allowed)
{
    VX_TRACE("IsManagementRegistrationAllowed");
    if (!allowed) return E_INVALIDARG;
    *allowed = FALSE;
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_IsMdmUxWithoutAadAllowed(BOOL *allowed)
{
    VX_TRACE("IsMdmUxWithoutAadAllowed");
    if (!allowed) return E_INVALIDARG;
    *allowed = FALSE;
    return S_OK;
}
