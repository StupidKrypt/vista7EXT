/* xinpvx.dll - xinput1_4.dll compatibility layer for Windows Vista and 7.
 * (Windows 8 and later ship native xinput1_4.dll.)
 *
 * Delegates to xinput1_3.dll (System32 first, then standard DLL search path)
 * and falls back to System32\XInput9_1_0.dll when xinput1_3.dll is absent.
 * Emulates XInput 1.4 / 1.3 entry points missing from XInput9_1_0.dll:
 *   - XInputEnable (tracks enabled state; zeroes state / skips vibration)
 *   - XInputGetBatteryInformation (reports wired/full when connected)
 *   - XInputGetKeystroke (returns ERROR_EMPTY)
 *   - XInputGetAudioDeviceIds (reports empty device IDs when connected)
 *   - XInputGetStateEx (delegates to xinput1_3 ordinal @100, else XInputGetState)
 */
#include "../common/vx.h"
#include <xinput.h>

#ifndef ERROR_EMPTY
#define ERROR_EMPTY 4306L
#endif

typedef DWORD (WINAPI *fn_get_state)(DWORD, XINPUT_STATE *);
typedef DWORD (WINAPI *fn_set_state)(DWORD, XINPUT_VIBRATION *);
typedef DWORD (WINAPI *fn_get_caps)(DWORD, DWORD, XINPUT_CAPABILITIES *);
typedef void  (WINAPI *fn_enable)(BOOL);
typedef DWORD (WINAPI *fn_get_battery)(DWORD, BYTE, XINPUT_BATTERY_INFORMATION *);
typedef DWORD (WINAPI *fn_get_keystroke)(DWORD, DWORD, PXINPUT_KEYSTROKE);

static INIT_ONCE        g_once = INIT_ONCE_STATIC_INIT;
static fn_get_state     g_get_state;
static fn_set_state     g_set_state;
static fn_get_caps      g_get_caps;
static fn_enable        g_enable;
static fn_get_battery   g_get_battery;
static fn_get_keystroke g_get_keystroke;
static fn_get_state     g_get_state_ex;

static volatile LONG    g_enabled = 1;

static HMODULE load_sys_dll(const WCHAR *name)
{
    WCHAR path[MAX_PATH + 32];
    UINT n = GetSystemDirectoryW(path, MAX_PATH);
    if (!n || n >= MAX_PATH)
        return NULL;
    if (path[n - 1] != L'\\') {
        path[n++] = L'\\';
        path[n] = 0;
    }
    vx_wcscatn(path, name, MAX_PATH + 32);
    return LoadLibraryW(path);
}

static BOOL CALLBACK init_backend(PINIT_ONCE once, PVOID param, PVOID *ctx)
{
    HMODULE m = load_sys_dll(L"xinput1_3.dll");
    BOOL is_1_3 = TRUE;

    if (!m)
        m = LoadLibraryW(L"xinput1_3.dll");
    if (!m) {
        is_1_3 = FALSE;
        m = load_sys_dll(L"XInput9_1_0.dll");
    }
    if (m) {
        g_get_state     = (fn_get_state)(void *)GetProcAddress(m, "XInputGetState");
        g_set_state     = (fn_set_state)(void *)GetProcAddress(m, "XInputSetState");
        g_get_caps      = (fn_get_caps)(void *)GetProcAddress(m, "XInputGetCapabilities");
        g_enable        = (fn_enable)(void *)GetProcAddress(m, "XInputEnable");
        g_get_battery   = (fn_get_battery)(void *)GetProcAddress(m, "XInputGetBatteryInformation");
        g_get_keystroke = (fn_get_keystroke)(void *)GetProcAddress(m, "XInputGetKeystroke");
        if (is_1_3)
            g_get_state_ex = (fn_get_state)(void *)GetProcAddress(m, (LPCSTR)(ULONG_PTR)100);
    }
    return TRUE;
}

static void ensure_backend(void)
{
    InitOnceExecuteOnce(&g_once, init_backend, NULL, NULL);
}

VX_EXPORT DWORD WINAPI vx_XInputGetState(DWORD dwUserIndex, XINPUT_STATE *pState)
{
    DWORD err;

    ensure_backend();
    if (!pState)
        return ERROR_BAD_ARGUMENTS;
    if (!g_get_state)
        return ERROR_DEVICE_NOT_CONNECTED;

    err = g_get_state(dwUserIndex, pState);
    if (err == ERROR_SUCCESS && !g_enable && !g_enabled)
        vx_memset(pState, 0, sizeof(*pState));
    return err;
}

VX_EXPORT DWORD WINAPI vx_XInputSetState(DWORD dwUserIndex, XINPUT_VIBRATION *pVibration)
{
    ensure_backend();
    if (!pVibration)
        return ERROR_BAD_ARGUMENTS;
    if (!g_set_state)
        return ERROR_DEVICE_NOT_CONNECTED;

    if (!g_enable && !g_enabled) {
        XINPUT_STATE st;
        if (!g_get_state)
            return ERROR_DEVICE_NOT_CONNECTED;
        return g_get_state(dwUserIndex, &st);
    }
    return g_set_state(dwUserIndex, pVibration);
}

VX_EXPORT DWORD WINAPI vx_XInputGetCapabilities(DWORD dwUserIndex, DWORD dwFlags, XINPUT_CAPABILITIES *pCapabilities)
{
    ensure_backend();
    if (!pCapabilities)
        return ERROR_BAD_ARGUMENTS;
    if (!g_get_caps)
        return ERROR_DEVICE_NOT_CONNECTED;
    return g_get_caps(dwUserIndex, dwFlags, pCapabilities);
}

VX_EXPORT void WINAPI vx_XInputEnable(BOOL enable)
{
    LONG prev;

    ensure_backend();
    if (g_enable) {
        g_enable(enable);
        return;
    }

    prev = InterlockedExchange(&g_enabled, enable ? 1 : 0);
    if (!enable && prev && g_set_state) {
        XINPUT_VIBRATION zero;
        DWORD i;
        zero.wLeftMotorSpeed = 0;
        zero.wRightMotorSpeed = 0;
        for (i = 0; i < XUSER_MAX_COUNT; i++)
            g_set_state(i, &zero);
    }
}

VX_EXPORT DWORD WINAPI vx_XInputGetBatteryInformation(DWORD dwUserIndex, BYTE devType, XINPUT_BATTERY_INFORMATION *pBatteryInformation)
{
    XINPUT_STATE st;
    DWORD err;

    ensure_backend();
    if (!pBatteryInformation)
        return ERROR_BAD_ARGUMENTS;
    if (g_get_battery)
        return g_get_battery(dwUserIndex, devType, pBatteryInformation);

    pBatteryInformation->BatteryType = BATTERY_TYPE_DISCONNECTED;
    pBatteryInformation->BatteryLevel = BATTERY_LEVEL_EMPTY;

    if (!g_get_state)
        return ERROR_DEVICE_NOT_CONNECTED;

    err = g_get_state(dwUserIndex, &st);
    if (err != ERROR_SUCCESS)
        return err;

    if (devType == BATTERY_DEVTYPE_GAMEPAD) {
        pBatteryInformation->BatteryType = BATTERY_TYPE_WIRED;
        pBatteryInformation->BatteryLevel = BATTERY_LEVEL_FULL;
    }
    return ERROR_SUCCESS;
}

VX_EXPORT DWORD WINAPI vx_XInputGetKeystroke(DWORD dwUserIndex, DWORD dwReserved, PXINPUT_KEYSTROKE pKeystroke)
{
    ensure_backend();
    if (!pKeystroke)
        return ERROR_BAD_ARGUMENTS;
    if (g_get_keystroke)
        return g_get_keystroke(dwUserIndex, dwReserved, pKeystroke);

    if (dwUserIndex >= XUSER_MAX_COUNT && dwUserIndex != XUSER_INDEX_ANY)
        return ERROR_BAD_ARGUMENTS;
    vx_memset(pKeystroke, 0, sizeof(*pKeystroke));
    return ERROR_EMPTY;
}

VX_EXPORT DWORD WINAPI vx_XInputGetAudioDeviceIds(DWORD dwUserIndex, LPWSTR pRenderDeviceId, UINT *pRenderCount,
                                                 LPWSTR pCaptureDeviceId, UINT *pCaptureCount)
{
    XINPUT_STATE st;
    DWORD err;

    err = vx_XInputGetState(dwUserIndex, &st);
    if (err != ERROR_SUCCESS)
        return err;

    if (pRenderDeviceId && pRenderCount && *pRenderCount > 0)
        pRenderDeviceId[0] = 0;
    if (pRenderCount)
        *pRenderCount = 0;
    if (pCaptureDeviceId && pCaptureCount && *pCaptureCount > 0)
        pCaptureDeviceId[0] = 0;
    if (pCaptureCount)
        *pCaptureCount = 0;
    return ERROR_SUCCESS;
}

VX_EXPORT DWORD WINAPI vx_XInputGetStateEx(DWORD dwUserIndex, XINPUT_STATE *pState)
{
    ensure_backend();
    if (!pState)
        return ERROR_BAD_ARGUMENTS;
    if (g_get_state_ex) {
        DWORD err = g_get_state_ex(dwUserIndex, pState);
        if (err == ERROR_SUCCESS && !g_enable && !g_enabled)
            vx_memset(pState, 0, sizeof(*pState));
        return err;
    }
    return vx_XInputGetState(dwUserIndex, pState);
}
