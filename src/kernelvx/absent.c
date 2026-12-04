/* kernelvx - what a desktop program on these Windows never has: an app package, a
 * pseudo console, extra data in Windows' error reports. */
#include "kernelvx_int.h"

/* ---- app model: a Vista process is never a packaged (Store) app ---------- */
#define NO_PACKAGE 15700L   /* APPMODEL_ERROR_NO_PACKAGE */
VX_EXPORT LONG WINAPI vx_GetCurrentPackageId(UINT32 *len, BYTE *buf) { VX_TRACE("GetCurrentPackageId"); return NO_PACKAGE; }
VX_EXPORT LONG WINAPI vx_GetCurrentPackageFullName(UINT32 *len, PWSTR buf) { VX_TRACE("GetCurrentPackageFullName"); return NO_PACKAGE; }
VX_EXPORT LONG WINAPI vx_GetCurrentPackageFamilyName(UINT32 *len, PWSTR buf) { VX_TRACE("GetCurrentPackageFamilyName"); return NO_PACKAGE; }
VX_EXPORT LONG WINAPI vx_GetCurrentPackagePath(UINT32 *len, PWSTR buf) { VX_TRACE("GetCurrentPackagePath"); return NO_PACKAGE; }
VX_EXPORT LONG WINAPI vx_GetCurrentPackageInfo(UINT32 f, UINT32 *len, BYTE *buf, UINT32 *count) { VX_TRACE("GetCurrentPackageInfo"); return NO_PACKAGE; }
VX_EXPORT LONG WINAPI vx_GetCurrentApplicationUserModelId(UINT32 *len, PWSTR buf) { VX_TRACE("GetCurrentApplicationUserModelId"); return 15703L; /* NO_APPLICATION */ }
VX_EXPORT LONG WINAPI vx_GetPackageFamilyName(HANDLE p, UINT32 *len, PWSTR buf) { VX_TRACE("GetPackageFamilyName"); return NO_PACKAGE; }
VX_EXPORT LONG WINAPI vx_GetPackageFullName(HANDLE p, UINT32 *len, PWSTR buf) { VX_TRACE("GetPackageFullName"); return NO_PACKAGE; }
VX_EXPORT LONG WINAPI vx_GetApplicationUserModelId(HANDLE p, UINT32 *len, PWSTR buf) { VX_TRACE("GetApplicationUserModelId"); return 15703L; }
VX_EXPORT LONG WINAPI vx_GetPackagesByPackageFamily(PCWSTR fam, UINT32 *count, PWSTR *names, UINT32 *len, WCHAR *buf)
{
    VX_TRACE("GetPackagesByPackageFamily");
    if (count) *count = 0;
    if (len) *len = 0;
    return ERROR_SUCCESS;
}
/* Windows 10: the same question with filters (Edge imports it); no packages here either */
VX_EXPORT LONG WINAPI vx_FindPackagesByPackageFamily(PCWSTR fam, UINT32 flags, UINT32 *count, PWSTR *names, UINT32 *len, WCHAR *buf, UINT32 *props)
{
    VX_TRACE("FindPackagesByPackageFamily");
    if (!fam || !count || !len) return ERROR_INVALID_PARAMETER;
    *count = 0;
    *len = 0;
    return ERROR_SUCCESS;
}
/* takes a reference from OpenPackageInfoByFullName, which never gives one here */
VX_EXPORT LONG WINAPI vx_GetPackageApplicationIds(PVOID ref, UINT32 *len, BYTE *buf, UINT32 *count)
{
    VX_TRACE("GetPackageApplicationIds");
    if (count) *count = 0;
    return ERROR_INVALID_PARAMETER;
}

VX_EXPORT LONG WINAPI vx_GetPackagePathByFullName(PCWSTR name, UINT32 *len, PWSTR path) { VX_TRACE("GetPackagePathByFullName"); return ERROR_NOT_FOUND; }
VX_EXPORT LONG WINAPI vx_GetStagedPackagePathByFullName(PCWSTR name, UINT32 *len, PWSTR path) { VX_TRACE("GetStagedPackagePathByFullName"); return ERROR_NOT_FOUND; }
VX_EXPORT LONG WINAPI vx_GetPackagePath(const void *id, UINT32 r, UINT32 *len, PWSTR path) { VX_TRACE("GetPackagePath"); return ERROR_NOT_FOUND; }
VX_EXPORT LONG WINAPI vx_OpenPackageInfoByFullName(PCWSTR name, UINT32 r, PVOID *ref) { VX_TRACE("OpenPackageInfoByFullName"); if (ref) *ref = NULL; return ERROR_NOT_FOUND; }
VX_EXPORT LONG WINAPI vx_ClosePackageInfo(PVOID ref) { VX_TRACE("ClosePackageInfo"); return ERROR_SUCCESS; }

/* AppPolicy* (Windows 10): the answers a classic desktop program gets. */
VX_EXPORT LONG WINAPI vx_AppPolicyGetProcessTerminationMethod(HANDLE t, int *p) { VX_TRACE("AppPolicyGetProcessTerminationMethod"); *p = 0; return ERROR_SUCCESS; }
VX_EXPORT LONG WINAPI vx_AppPolicyGetThreadInitializationType(HANDLE t, int *p) { VX_TRACE("AppPolicyGetThreadInitializationType"); *p = 0; return ERROR_SUCCESS; }
VX_EXPORT LONG WINAPI vx_AppPolicyGetWindowingModel(HANDLE t, int *p) { VX_TRACE("AppPolicyGetWindowingModel"); *p = 2; /* ClassicDesktop */ return ERROR_SUCCESS; }
VX_EXPORT LONG WINAPI vx_AppPolicyGetShowDeveloperDiagnostic(HANDLE t, int *p) { VX_TRACE("AppPolicyGetShowDeveloperDiagnostic"); *p = 1; return ERROR_SUCCESS; }
VX_EXPORT LONG WINAPI vx_AppPolicyGetMediaFoundationCodecLoading(HANDLE t, int *p) { VX_TRACE("AppPolicyGetMediaFoundationCodecLoading"); *p = 0; return ERROR_SUCCESS; }
VX_EXPORT LONG WINAPI vx_AppPolicyGetCreateFileAccess(HANDLE t, int *p) { VX_TRACE("AppPolicyGetCreateFileAccess"); *p = 0; return ERROR_SUCCESS; }
VX_EXPORT LONG WINAPI vx_AppPolicyGetClrCompat(HANDLE t, int *p) { VX_TRACE("AppPolicyGetClrCompat"); *p = 1; return ERROR_SUCCESS; }
VX_EXPORT LONG WINAPI vx_AppPolicyGetLifecycleManagement(HANDLE t, int *p) { VX_TRACE("AppPolicyGetLifecycleManagement"); *p = 0; return ERROR_SUCCESS; }

/* ---- pseudo console (Windows 10 1809): not possible on Vista ------------ */
VX_EXPORT HRESULT WINAPI vx_CreatePseudoConsole(COORD size, HANDLE in, HANDLE out, DWORD flags, PVOID *pc)
{
    VX_TRACE("CreatePseudoConsole");
    if (pc) *pc = NULL;
    return E_NOTIMPL;
}
VX_EXPORT HRESULT WINAPI vx_ResizePseudoConsole(PVOID pc, COORD size) { VX_TRACE("ResizePseudoConsole"); return E_NOTIMPL; }
VX_EXPORT void WINAPI vx_ClosePseudoConsole(PVOID pc) { VX_TRACE("ClosePseudoConsole"); }

/* ---- error reporting (Windows 7+) ---------------------------------------- */
#if VX_OS < 601   /* Windows 7 and later have it: their .def forwards there */
VX_EXPORT HRESULT WINAPI vx_WerRegisterRuntimeExceptionModule(PCWSTR dll, PVOID ctx) { VX_TRACE("WerRegisterRuntimeExceptionModule"); return S_OK; }
VX_EXPORT HRESULT WINAPI vx_WerUnregisterRuntimeExceptionModule(PCWSTR dll, PVOID ctx) { VX_TRACE("WerUnregisterRuntimeExceptionModule"); return S_OK; }
#endif
VX_EXPORT HRESULT WINAPI vx_WerRegisterExcludedMemoryBlock(const void *a, DWORD s) { VX_TRACE("WerRegisterExcludedMemoryBlock"); return S_OK; }
VX_EXPORT HRESULT WINAPI vx_WerUnregisterExcludedMemoryBlock(const void *a) { VX_TRACE("WerUnregisterExcludedMemoryBlock"); return S_OK; }
VX_EXPORT HRESULT WINAPI vx_WerRegisterCustomMetadata(PCWSTR k, PCWSTR v) { VX_TRACE("WerRegisterCustomMetadata"); return S_OK; }
VX_EXPORT HRESULT WINAPI vx_WerUnregisterCustomMetadata(PCWSTR k) { VX_TRACE("WerUnregisterCustomMetadata"); return S_OK; }
