/* uenvvx.dll - userenv companion for Windows Vista and 7. Added: the
 * AppContainer profile functions of Windows 8. AppContainers (the sandbox
 * of Store apps and of some browsers' sandboxed processes) do not exist
 * before Windows 8, so each fails cleanly with
 * HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED); no SID or path is ever handed
 * out. Microsoft Learn (userenv.h): E_INVALIDARG for a missing argument;
 * the SID of a successful call would be freed with FreeSid. */
#include "../common/vx.h"

#define UENV L"userenv.dll"
#define NOT_HERE HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED)

#if VX_OS < 602   /* Windows 8 and later have them: their .def forwards there */
VX_EXPORT HRESULT WINAPI vx_DeriveAppContainerSidFromAppContainerName(PCWSTR name, PSID *sid)
{
    VX_TRACE("DeriveAppContainerSidFromAppContainerName");
    if (sid) *sid = NULL;
    if (!name || !sid) return E_INVALIDARG;
    return NOT_HERE;
}

VX_EXPORT HRESULT WINAPI vx_CreateAppContainerProfile(PCWSTR name, PCWSTR disp, PCWSTR desc, PVOID caps, DWORD ncaps, PSID *sid)
{
    VX_TRACE("CreateAppContainerProfile");
    if (sid) *sid = NULL;
    if (!name || !disp || !desc || !sid) return E_INVALIDARG;
    return NOT_HERE;
}

VX_EXPORT HRESULT WINAPI vx_DeleteAppContainerProfile(PCWSTR name)
{
    VX_TRACE("DeleteAppContainerProfile");
    return name ? NOT_HERE : E_INVALIDARG;
}

VX_EXPORT HRESULT WINAPI vx_GetAppContainerFolderPath(PCWSTR sid, PWSTR *path)
{
    VX_TRACE("GetAppContainerFolderPath");
    if (path) *path = NULL;
    return sid && path ? NOT_HERE : E_INVALIDARG;
}

VX_EXPORT HRESULT WINAPI vx_GetAppContainerRegistryLocation(REGSAM access, HKEY *key)
{
    VX_TRACE("GetAppContainerRegistryLocation");
    if (key) *key = NULL;
    return key ? NOT_HERE : E_INVALIDARG;
}
#endif

VX_EXPORT HRESULT WINAPI vx_DeriveRestrictedAppContainerSidFromAppContainerSidAndRestrictedName(PSID app_sid, PCWSTR name, PSID *out)
{
    VX_NATIVE_UPDATE(UENV, DeriveRestrictedAppContainerSidFromAppContainerSidAndRestrictedName, HRESULT,
                     (PSID app_sid, PCWSTR name, PSID *out), (app_sid, name, out));
    if (out) *out = NULL;
    if (!app_sid || !name || !name[0] || !out) return E_INVALIDARG;
    return NOT_HERE;
}
