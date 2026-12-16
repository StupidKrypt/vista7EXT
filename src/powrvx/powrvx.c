/* powrvx.dll - powrprof companion for Windows Vista and 7: Windows 8's
 * PowerRegisterSuspendResumeNotification and
 * PowerUnregisterSuspendResumeNotification.
 *
 * Microsoft Learn: Flags must be DEVICE_NOTIFY_CALLBACK, Recipient a
 * DEVICE_NOTIFY_SUBSCRIBE_PARAMETERS, and the callback is called with
 * PBT_APMSUSPEND, PBT_APMRESUMESUSPEND or PBT_APMRESUMEAUTOMATIC; the answer
 * is ERROR_SUCCESS or an error code. Vista and 7 tell top-level windows
 * (WM_POWERBROADCAST) instead: kernelvx already turns that into callbacks for
 * user32's RegisterSuspendResumeNotification (power.c), and these use the
 * same. Claude's setup asked for it on a real Windows 7 PC; the Windows App
 * SDK (Microsoft.WindowsAppRuntime.dll) imports it. Everything else powrprof
 * has is forwarded. */
#include "../common/vx.h"

#define DEVICE_NOTIFY_CALLBACK_ 2

#if VX_OS < 602
static FARPROC kvx(const char *name)
{
    HMODULE k = GetModuleHandleW(L"kernelvx.dll");
    if (!k) {                                   /* System32's (VistaExt's), never another file of that name */
        WCHAR p[MAX_PATH];
        UINT n = GetSystemDirectoryW(p, MAX_PATH);
        if (n && n < MAX_PATH - 16) { vx_wcscatn(p, L"\\kernelvx.dll", MAX_PATH); k = LoadLibraryW(p); }
    }
    return k ? GetProcAddress(k, name) : NULL;
}

VX_EXPORT DWORD WINAPI vx_PowerRegisterSuspendResumeNotification(DWORD flags, HANDLE recipient, PVOID *handle)
{
    VX_TRACE("PowerRegisterSuspendResumeNotification");
    static DWORD (WINAPI *reg)(PVOID, PVOID *);
    if (flags != DEVICE_NOTIFY_CALLBACK_ || !recipient || !handle) return ERROR_INVALID_PARAMETER;
    if (!reg && !(reg = (DWORD (WINAPI *)(PVOID, PVOID *))(void *)kvx("VxSuspendResumeRegister"))) return ERROR_NOT_SUPPORTED;
    return reg(recipient, handle);
}

VX_EXPORT DWORD WINAPI vx_PowerUnregisterSuspendResumeNotification(PVOID handle)
{
    VX_TRACE("PowerUnregisterSuspendResumeNotification");
    static DWORD (WINAPI *unreg)(PVOID);
    if (!handle) return ERROR_INVALID_HANDLE;
    if (!unreg && !(unreg = (DWORD (WINAPI *)(PVOID))(void *)kvx("VxSuspendResumeUnregister"))) return ERROR_INVALID_HANDLE;
    return unreg(handle);
}
#endif

typedef void (CALLBACK *eff_mode_cb)(int mode, void *ctx);

VX_EXPORT HRESULT WINAPI vx_PowerRegisterForEffectivePowerModeNotifications(ULONG ver, eff_mode_cb cb, void *ctx, PVOID *handle)
{
    VX_TRACE("PowerRegisterForEffectivePowerModeNotifications");
    if (!cb || !handle || ver > 2) return E_INVALIDARG;
    *handle = (PVOID)cb;
    cb(2 /* EffectivePowerModeBalanced */, ctx);
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_PowerUnregisterFromEffectivePowerModeNotifications(PVOID handle)
{
    VX_TRACE("PowerUnregisterFromEffectivePowerModeNotifications");
    return handle ? S_OK : E_INVALIDARG;
}

VX_EXPORT DWORD WINAPI vx_PowerGetActualOverlayPowerMode(void)
{
    VX_TRACE("PowerGetActualOverlayPowerMode");
    return 0;
}
