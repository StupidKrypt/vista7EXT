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

#if VX_OS < 602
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

/* Forward to kernelvx's async threadpool implementation so handles are compatible
 * across powrprof and api-ms-win-power-setting-l1-1-1, and callbacks never run
 * synchronously while the caller holds a lock. */
VX_EXPORT HRESULT WINAPI vx_PowerRegisterForEffectivePowerModeNotifications(ULONG ver, eff_mode_cb cb, void *ctx, PVOID *handle)
{
    static HRESULT (WINAPI *reg)(ULONG, PVOID, PVOID, PVOID *);
    VX_TRACE("PowerRegisterForEffectivePowerModeNotifications");
    if (!cb || !handle || ver == 0 || ver > 2) return E_INVALIDARG;
    if (!reg) reg = (HRESULT (WINAPI *)(ULONG, PVOID, PVOID, PVOID *))(void *)kvx("PowerRegisterForEffectivePowerModeNotifications");
    return reg ? reg(ver, (PVOID)cb, ctx, handle) : E_NOTIMPL;
}

VX_EXPORT HRESULT WINAPI vx_PowerUnregisterFromEffectivePowerModeNotifications(PVOID handle)
{
    static HRESULT (WINAPI *unreg)(PVOID);
    VX_TRACE("PowerUnregisterFromEffectivePowerModeNotifications");
    if (!handle) return E_INVALIDARG;
    if (!unreg) unreg = (HRESULT (WINAPI *)(PVOID))(void *)kvx("PowerUnregisterFromEffectivePowerModeNotifications");
    return unreg ? unreg(handle) : E_NOTIMPL;
}

/* Windows 10 power overlay scheme APIs (real Win32 signatures take GUID*). */
VX_EXPORT DWORD WINAPI vx_PowerGetActualOverlayScheme(GUID *actual)
{
    VX_TRACE("PowerGetActualOverlayScheme");
    if (!actual) return ERROR_INVALID_PARAMETER;
    vx_memset(actual, 0, sizeof(*actual)); /* GUID_NULL = default balanced overlay */
    return ERROR_SUCCESS;
}

VX_EXPORT DWORD WINAPI vx_PowerGetEffectiveOverlayScheme(GUID *effective)
{
    VX_TRACE("PowerGetEffectiveOverlayScheme");
    if (!effective) return ERROR_INVALID_PARAMETER;
    vx_memset(effective, 0, sizeof(*effective));
    return ERROR_SUCCESS;
}

VX_EXPORT DWORD WINAPI vx_PowerSetActiveOverlayScheme(GUID overlay)
{
    VX_TRACE("PowerSetActiveOverlayScheme");
    (void)overlay;
    return ERROR_SUCCESS;
}

#if VX_OS < 602
/* A range has a smallest value, other settings have a list. (Microsoft Learn's page says
 * "queries whether the setting represents a range", but gives the results the other way
 * round: its first sentence and the name are followed.) */
VX_EXPORT BOOLEAN WINAPI vx_PowerIsSettingRangeDefined(const GUID *group, const GUID *setting)
{
    DWORD (WINAPI *p)(HKEY, const GUID *, const GUID *, DWORD *) = (void *)vx_native(L"powrprof.dll", "PowerReadValueMin");
    DWORD v;
    VX_TRACE("PowerIsSettingRangeDefined");
    return p && !p(NULL, group, setting, &v);
}
/* the access asked for (KEY_READ, KEY_WRITE) narrows the question; before Windows 8 there
 * is only the whole one */
VX_EXPORT DWORD WINAPI vx_PowerSettingAccessCheckEx(DWORD flags, const GUID *setting, REGSAM access)
{
    DWORD (WINAPI *p)(DWORD, const GUID *) = (void *)vx_native(L"powrprof.dll", "PowerSettingAccessCheck");
    VX_TRACE("PowerSettingAccessCheckEx");
    return p ? p(flags, setting) : ERROR_PROC_NOT_FOUND;
}
#endif
