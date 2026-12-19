/* uiavx.dll - uiautomationcore companion: Windows 8's UiaDisconnectProvider
 * and UiaDisconnectAllProviders (for Vista and 7), and Windows 10's
 * UiaRaiseNotificationEvent (for all).
 *
 * Chromium and Electron programs (chrome.dll, Code.exe, Obsidian.exe,
 * Discord) load the disconnect calls on demand when an accessibility object
 * goes away, and stop when they are missing: a delay-loaded function that is
 * not there is an exception at the moment it is first called.
 *
 * Windows 8's release every reference UI Automation holds to a provider, so
 * that its DLL may be unloaded (Microsoft Learn, UiaDisconnectProvider).
 * Vista's and 7's UI Automation has no such call: the references go when the
 * clients (a screen reader) let go of them, as they always did there. So these
 * succeed without doing anything; what a client still holds keeps working
 * until it lets go, instead of failing with UIA_E_ELEMENTNOTAVAILABLE. A
 * program that unloads a provider's DLL while a client still holds one would
 * crash then, as on Windows 7 without this. Windows 8's own calls are used
 * there (gen.py: Windows' own one wins).
 *
 * UiaRaiseNotificationEvent (Windows 10 1709) asks screen readers to announce
 * a text. Qt 6's Windows platform plugin (qwindows.dll) imports it, so no
 * Qt 6 program could open a window (Audacity 4, MuseScore 4, qBittorrent 5,
 * Flameshot, Prism Launcher, DuckStation: 2026-12-11). These Windows' UI
 * Automation has no notification event, and their screen readers listen for
 * none: it succeeds, as on Windows 10 with no screen reader running, and the
 * announcement is not made. Everything else uiautomationcore has is
 * forwarded. */
#include "../common/vx.h"

#if VX_OS < 602
VX_EXPORT HRESULT WINAPI vx_UiaDisconnectProvider(PVOID provider)   /* IRawElementProviderSimple * */
{
    VX_TRACE("UiaDisconnectProvider");
    return provider ? S_OK : E_INVALIDARG;
}

VX_EXPORT HRESULT WINAPI vx_UiaDisconnectAllProviders(void)
{
    VX_TRACE("UiaDisconnectAllProviders");
    return S_OK;
}
#endif

VX_EXPORT HRESULT WINAPI vx_UiaRaiseNotificationEvent(PVOID provider, int kind, int processing, WCHAR *text, WCHAR *activity)   /* BSTR text, activity */
{
    VX_TRACE("UiaRaiseNotificationEvent");
    return provider ? S_OK : E_INVALIDARG;
}

VX_EXPORT HRESULT WINAPI vx_UiaRaiseTextEditTextChangedEvent(PVOID provider, int type, PVOID ranges)
{
#if VX_OS >= 602
    VX_NATIVE_UPDATE(L"uiautomationcore.dll", UiaRaiseTextEditTextChangedEvent, HRESULT, (PVOID, int, PVOID), (provider, type, ranges));
#endif
    VX_TRACE("UiaRaiseTextEditTextChangedEvent");
    return provider ? S_OK : E_INVALIDARG;
}

VX_EXPORT HRESULT WINAPI vx_UiaRaiseChangesEvent(PVOID provider, int count, PVOID changes)
{
    VX_TRACE("UiaRaiseChangesEvent");
    return provider ? S_OK : E_INVALIDARG;
}

VX_EXPORT HRESULT WINAPI vx_UiaRaiseActiveTextPositionChangedEvent(PVOID provider, PVOID range)
{
    VX_TRACE("UiaRaiseActiveTextPositionChangedEvent");
    return provider ? S_OK : E_INVALIDARG;
}
