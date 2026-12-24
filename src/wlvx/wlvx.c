/* wlvx.dll - wldp.dll (Windows Lockdown Policy) for Windows Vista, 7 and 8, and what
 * 8.1's lacks.
 *
 * Script hosts ask it whether a Device Guard / App Control policy restricts what they
 * may run. Windows before 10 has no such policies (its own AppLocker and Software
 * Restriction Policies are not asked through this DLL), so the true answer to each of
 * these is the one of a PC without a policy: unlocked, everything may run. The
 * functions of Windows 11 that verify by policy (WldpCanExecuteFile and the like) say
 * "allowed" there for the same reason. */
#include "../common/vx.h"
#include <objbase.h>
#include <wldp.h>

VX_EXPORT HRESULT WINAPI vx_WldpGetLockdownPolicy(WLDP_HOST_INFORMATION *host, DWORD *state, DWORD flags)
{
    VX_TRACE("WldpGetLockdownPolicy");
    if (!state) return E_INVALIDARG;
    *state = WLDP_LOCKDOWN_DEFINED_FLAG;            /* WLDP_LOCKDOWN_IS_OFF: looked at, and nothing enforced */
    return host ? S_OK : (HRESULT)0x10000000;       /* HRESULT_FROM_NT(0), as Windows (Wine's test of it): also a success */
}

VX_EXPORT HRESULT WINAPI vx_WldpIsClassInApprovedList(REFCLSID cls, WLDP_HOST_INFORMATION *host, BOOL *approved, DWORD flags)
{
    VX_TRACE("WldpIsClassInApprovedList");
    if (!approved) return E_INVALIDARG;
    *approved = TRUE;
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_WldpQueryWindowsLockdownMode(WLDP_WINDOWS_LOCKDOWN_MODE *mode)
{
    VX_TRACE("WldpQueryWindowsLockdownMode");
    if (!mode) return E_INVALIDARG;
    *mode = WLDP_WINDOWS_LOCKDOWN_MODE_UNLOCKED;
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_WldpIsDynamicCodePolicyEnabled(BOOL *on)
{
    VX_TRACE("WldpIsDynamicCodePolicyEnabled");
    if (!on) return E_INVALIDARG;
    *on = FALSE;
    return S_OK;
}

/* exactly one of file and image (Microsoft Learn); without a policy all code is trusted */
VX_EXPORT HRESULT WINAPI vx_WldpQueryDynamicCodeTrust(HANDLE file, PVOID image, ULONG size)
{
    VX_TRACE("WldpQueryDynamicCodeTrust");
    if (!file == !image) return E_INVALIDARG;
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_WldpSetDynamicCodeTrust(HANDLE file)
{
    VX_TRACE("WldpSetDynamicCodeTrust");
    return file ? S_OK : E_INVALIDARG;
}

static HRESULT allowed(const void *what, int *result)
{
    if (!what || !result) return E_INVALIDARG;
    *result = 1;                                    /* WLDP_EXECUTION_POLICY_ALLOWED */
    return S_OK;
}
VX_EXPORT HRESULT WINAPI vx_WldpCanExecuteFile(REFGUID host, DWORD options, HANDLE file, PCWSTR audit, int *result)
{ return allowed(file, result); }
VX_EXPORT HRESULT WINAPI vx_WldpCanExecuteBuffer(REFGUID host, DWORD options, const BYTE *buffer, ULONG size, PCWSTR audit, int *result)
{ return allowed(buffer, result); }
VX_EXPORT HRESULT WINAPI vx_WldpCanExecuteStream(REFGUID host, DWORD options, IStream *stream, PCWSTR audit, int *result)
{ return allowed(stream, result); }

/* settings of applications in policies: "a policy which does not specify a value is
 * assumed to have the value false" */
VX_EXPORT HRESULT WINAPI vx_WldpGetApplicationSettingBoolean(PCWSTR id, PCWSTR setting, BOOL *result)
{
    if (!id || !setting || !result) return E_INVALIDARG;
    *result = FALSE;
    return S_OK;
}
