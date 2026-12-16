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

/* A package full name, "Name_Version_Arch_ResourceId_PublisherId" (Microsoft
 * Learn, "Package identity overview"; ResourceId may be empty), split into
 * its five parts. Only the syntax: no package is installed on these Windows.
 * Microsoft Edge's updater (msedgeupdate.dll) imports both functions below
 * from kernel32 and could not load on Vista and 7 (error 127). */
typedef struct { const WCHAR *p[5]; SIZE_T n[5]; } pkg_parts;

static BOOL pkg_split(PCWSTR full, pkg_parts *s)
{
    int k = 0;
    const WCHAR *c;
    if (!full || !*full) return FALSE;
    s->p[0] = full;
    for (c = full; *c; c++) {
        if (*c != '_') continue;
        if (k == 4) return FALSE;                    /* a sixth part */
        s->n[k] = (SIZE_T)(c - s->p[k]);
        s->p[++k] = c + 1;
    }
    if (k != 4) return FALSE;
    s->n[4] = (SIZE_T)(c - s->p[4]);
    /* name (3-50), version, architecture, publisher id (13): not empty */
    return s->n[0] >= 3 && s->n[0] <= 50 && s->n[1] && s->n[2] && s->n[4] == 13 && s->n[3] <= 30;
}

/* "1.2.3.4": each part up to 65535 */
static BOOL pkg_version(const WCHAR *v, SIZE_T n, UINT64 *out)
{
    UINT64 r = 0;
    DWORD part = 0;
    int dots = 0, digits = 0;
    SIZE_T i;
    for (i = 0; i <= n; i++) {
        if (i == n || v[i] == '.') {
            if (!digits || part > 0xFFFF) return FALSE;
            r = (r << 16) | part;
            part = 0;
            digits = 0;
            if (i < n && ++dots > 3) return FALSE;
        } else if (v[i] >= '0' && v[i] <= '9') {
            part = part * 10 + (DWORD)(v[i] - '0');
            if (++digits > 5) return FALSE;
        } else return FALSE;
    }
    if (dots != 3) return FALSE;
    *out = r;                                        /* Major in the top 16 bits, as PACKAGE_VERSION */
    return TRUE;
}

static BOOL pkg_arch(const WCHAR *a, SIZE_T n, UINT32 *out)
{
    static const struct { const WCHAR *name; UINT32 arch; } t[] = {
        { L"x86", 0 }, { L"arm", 5 }, { L"x64", 9 }, { L"neutral", 11 }, { L"arm64", 12 }, { L"x86a64", 14 } };
    int i;
    for (i = 0; i < (int)(sizeof(t) / sizeof(t[0])); i++)
        if (vx_wcslen(t[i].name) == n && !vx_wcsnicmp(a, t[i].name, n)) { *out = t[i].arch; return TRUE; }
    return FALSE;
}

/* PACKAGE_ID (appmodel.h), followed in the buffer by its strings */
typedef struct {
    UINT32 reserved, processorArchitecture;
    UINT64 version;
    PWSTR name, publisher, resourceId, publisherId;
} vx_package_id;

VX_EXPORT LONG WINAPI vx_PackageIdFromFullName(PCWSTR full, const UINT32 flags, UINT32 *len, BYTE *buf)
{
    pkg_parts s;
    UINT64 ver;
    UINT32 arch, need;
    WCHAR *w;
    VX_TRACE("PackageIdFromFullName");
    if (!len || !pkg_split(full, &s) || !pkg_version(s.p[1], s.n[1], &ver) || !pkg_arch(s.p[2], s.n[2], &arch))
        return ERROR_INVALID_PARAMETER;
    /* PACKAGE_INFORMATION_FULL (0x100) needs the package installed: none is */
    if (flags & 0x100) return ERROR_NOT_FOUND;
    need = (UINT32)(sizeof(vx_package_id) + (s.n[0] + 1 + s.n[3] + 1 + s.n[4] + 1) * sizeof(WCHAR));
    if (!buf || *len < need) { *len = need; return ERROR_INSUFFICIENT_BUFFER; }
    {
        vx_package_id *id = (vx_package_id *)buf;
        vx_memset(id, 0, sizeof(*id));
        id->processorArchitecture = arch;
        id->version = ver;
        w = (WCHAR *)(id + 1);
        id->name = w;
        vx_memcpy(w, s.p[0], s.n[0] * sizeof(WCHAR)); w[s.n[0]] = 0; w += s.n[0] + 1;
        id->resourceId = s.n[3] ? w : NULL;
        vx_memcpy(w, s.p[3], s.n[3] * sizeof(WCHAR)); w[s.n[3]] = 0; w += s.n[3] + 1;
        id->publisherId = w;
        vx_memcpy(w, s.p[4], s.n[4] * sizeof(WCHAR)); w[s.n[4]] = 0;
    }
    *len = need;
    return ERROR_SUCCESS;
}

/* "Name_PublisherId"; the length counts the terminating zero */
VX_EXPORT LONG WINAPI vx_PackageFamilyNameFromFullName(PCWSTR full, UINT32 *len, PWSTR out)
{
    pkg_parts s;
    UINT32 need;
    VX_TRACE("PackageFamilyNameFromFullName");
    if (!len || !pkg_split(full, &s)) return ERROR_INVALID_PARAMETER;
    need = (UINT32)(s.n[0] + 1 + s.n[4] + 1);
    if (!out || *len < need) { *len = need; return ERROR_INSUFFICIENT_BUFFER; }
    vx_memcpy(out, s.p[0], s.n[0] * sizeof(WCHAR));
    out[s.n[0]] = '_';
    vx_memcpy(out + s.n[0] + 1, s.p[4], s.n[4] * sizeof(WCHAR));
    out[need - 1] = 0;
    *len = need;
    return ERROR_SUCCESS;
}

VX_EXPORT LONG WINAPI vx_GetPackagePathByFullName(PCWSTR name, UINT32 *len, PWSTR path) { VX_TRACE("GetPackagePathByFullName"); return ERROR_NOT_FOUND; }
VX_EXPORT LONG WINAPI vx_GetStagedPackagePathByFullName(PCWSTR name, UINT32 *len, PWSTR path) { VX_TRACE("GetStagedPackagePathByFullName"); return ERROR_NOT_FOUND; }
VX_EXPORT LONG WINAPI vx_GetPackagePath(const void *id, UINT32 r, UINT32 *len, PWSTR path) { VX_TRACE("GetPackagePath"); return ERROR_NOT_FOUND; }
VX_EXPORT LONG WINAPI vx_OpenPackageInfoByFullName(PCWSTR name, UINT32 r, PVOID *ref) { VX_TRACE("OpenPackageInfoByFullName"); if (ref) *ref = NULL; return ERROR_NOT_FOUND; }
VX_EXPORT LONG WINAPI vx_ClosePackageInfo(PVOID ref) { VX_TRACE("ClosePackageInfo"); return ERROR_SUCCESS; }

/* AppPolicy* (Windows 10): the answers a classic desktop program gets. */
VX_EXPORT LONG WINAPI vx_AppPolicyGetProcessTerminationMethod(HANDLE t, int *p) { VX_TRACE("AppPolicyGetProcessTerminationMethod"); if (!p) return ERROR_INVALID_PARAMETER; *p = 0; return ERROR_SUCCESS; }
VX_EXPORT LONG WINAPI vx_AppPolicyGetThreadInitializationType(HANDLE t, int *p) { VX_TRACE("AppPolicyGetThreadInitializationType"); if (!p) return ERROR_INVALID_PARAMETER; *p = 0; return ERROR_SUCCESS; }
VX_EXPORT LONG WINAPI vx_AppPolicyGetWindowingModel(HANDLE t, int *p) { VX_TRACE("AppPolicyGetWindowingModel"); if (!p) return ERROR_INVALID_PARAMETER; *p = 2; /* ClassicDesktop */ return ERROR_SUCCESS; }
VX_EXPORT LONG WINAPI vx_AppPolicyGetShowDeveloperDiagnostic(HANDLE t, int *p) { VX_TRACE("AppPolicyGetShowDeveloperDiagnostic"); if (!p) return ERROR_INVALID_PARAMETER; *p = 1; return ERROR_SUCCESS; }
VX_EXPORT LONG WINAPI vx_AppPolicyGetMediaFoundationCodecLoading(HANDLE t, int *p) { VX_TRACE("AppPolicyGetMediaFoundationCodecLoading"); if (!p) return ERROR_INVALID_PARAMETER; *p = 0; return ERROR_SUCCESS; }
VX_EXPORT LONG WINAPI vx_AppPolicyGetCreateFileAccess(HANDLE t, int *p) { VX_TRACE("AppPolicyGetCreateFileAccess"); if (!p) return ERROR_INVALID_PARAMETER; *p = 0; return ERROR_SUCCESS; }
VX_EXPORT LONG WINAPI vx_AppPolicyGetClrCompat(HANDLE t, int *p) { VX_TRACE("AppPolicyGetClrCompat"); if (!p) return ERROR_INVALID_PARAMETER; *p = 1; return ERROR_SUCCESS; }
VX_EXPORT LONG WINAPI vx_AppPolicyGetLifecycleManagement(HANDLE t, int *p) { VX_TRACE("AppPolicyGetLifecycleManagement"); if (!p) return ERROR_INVALID_PARAMETER; *p = 0; return ERROR_SUCCESS; }

/* Strip Windows 10 console VT flags (ENABLE_VIRTUAL_TERMINAL_PROCESSING 0x4
 * and ENABLE_VIRTUAL_TERMINAL_INPUT 0x200) when downlevel rejects them. */
VX_EXPORT BOOL WINAPI vx_SetConsoleMode(HANDLE h, DWORD mode)
{
    if (SetConsoleMode(h, mode)) return TRUE;
    if (GetLastError() == ERROR_INVALID_PARAMETER && (mode & 0x0204u)) {
        VX_TRACE("SetConsoleMode: stripped VT flags");
        return SetConsoleMode(h, mode & ~0x0204u);
    }
    return FALSE;
}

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
