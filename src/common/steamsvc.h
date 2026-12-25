/* steamsvc.h - Steam's service (Common Files\\Steam). Since Steam's update of
 * December 2026 it needs a function Vista lacks, and Windows says "Steam
 * Client Service has stopped working" at every start of Steam. VistaExt has
 * the function, but Valve's anti-cheat runs in that service: only the user
 * may decide it (the icon next to the clock asks). It is then told this
 * Windows' real version. */
#ifndef VX_STEAMSVC_H
#define VX_STEAMSVC_H
#define VX_STEAM_ID L"SteamServiceId"          /* HKLM\\SOFTWARE\\VistaExt: it failed again (a new number each time) */

static inline BOOL vx_steam_service(const WCHAR *app)
{
    return !vx_wcsicmp(app, L"SteamService.exe") || !vx_wcsicmp(app, L"SteamServiceTmp.exe");
}
#endif
