/* kernelvx - what a desktop program on these Windows never has: an app package, a
 * pseudo console, extra data in Windows' error reports. */
#include "kernelvx_int.h"
#include "../common/publisherid.h"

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
    if (!fam || !count || !len) return ERROR_INVALID_PARAMETER;
    *count = 0;
    *len = 0;
    return ERROR_SUCCESS;
}
/* Windows 10: the same question with filters (Edge imports it); no packages here either */
VX_EXPORT LONG WINAPI vx_FindPackagesByPackageFamily(PCWSTR fam, UINT32 flags, UINT32 *count, PWSTR *names, UINT32 *len, WCHAR *buf, UINT32 *props)
{
#if VX_OS >= 602
    VX_NATIVE_UPDATE(K32, FindPackagesByPackageFamily, LONG, (PCWSTR, UINT32, UINT32 *, PWSTR *, UINT32 *, WCHAR *, UINT32 *), (fam, flags, count, names, len, buf, props));
#endif
    VX_TRACE("FindPackagesByPackageFamily");
    if (!fam || !count || !len) return ERROR_INVALID_PARAMETER;
    *count = 0;
    *len = 0;
    return ERROR_SUCCESS;
}
/* takes a reference from OpenPackageInfoByFullName, which never gives one here */
VX_EXPORT LONG WINAPI vx_GetPackageApplicationIds(PVOID ref, UINT32 *len, BYTE *buf, UINT32 *count)
{
#if VX_OS >= 602
    VX_NATIVE_UPDATE(K32, GetPackageApplicationIds, LONG, (PVOID, UINT32 *, BYTE *, UINT32 *), (ref, len, buf, count));
#endif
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
    UINT64 ver;
    UINT32 arch, need;
    VX_TRACE("PackageFamilyNameFromFullName");
    if (!len || !pkg_split(full, &s) || !pkg_version(s.p[1], s.n[1], &ver) || !pkg_arch(s.p[2], s.n[2], &arch))
        return ERROR_INVALID_PARAMETER;
    need = (UINT32)(s.n[0] + 1 + s.n[4] + 1);
    if (!out || *len < need) { *len = need; return ERROR_INSUFFICIENT_BUFFER; }
    vx_memcpy(out, s.p[0], s.n[0] * sizeof(WCHAR));
    out[s.n[0]] = '_';
    vx_memcpy(out + s.n[0] + 1, s.p[4], s.n[4] * sizeof(WCHAR));
    out[need - 1] = 0;
    *len = need;
    return ERROR_SUCCESS;
}

VX_EXPORT LONG WINAPI vx_GetPackagePathByFullName(PCWSTR name, UINT32 *len, PWSTR path)
{
#if VX_OS >= 602
    VX_NATIVE_UPDATE(K32, GetPackagePathByFullName, LONG, (PCWSTR, UINT32 *, PWSTR), (name, len, path));
#endif
    VX_TRACE("GetPackagePathByFullName");
    return ERROR_NOT_FOUND;
}
VX_EXPORT LONG WINAPI vx_GetStagedPackagePathByFullName(PCWSTR name, UINT32 *len, PWSTR path)
{
#if VX_OS >= 602
    VX_NATIVE_UPDATE(K32, GetStagedPackagePathByFullName, LONG, (PCWSTR, UINT32 *, PWSTR), (name, len, path));
#endif
    VX_TRACE("GetStagedPackagePathByFullName");
    return ERROR_NOT_FOUND;
}
VX_EXPORT LONG WINAPI vx_GetPackagePath(const void *id, UINT32 r, UINT32 *len, PWSTR path) { VX_TRACE("GetPackagePath"); return ERROR_NOT_FOUND; }
VX_EXPORT LONG WINAPI vx_GetPackageFamilyNameFromToken(HANDLE t, UINT32 *len, PWSTR buf) { VX_TRACE("GetPackageFamilyNameFromToken"); (void)t; (void)len; (void)buf; return NO_PACKAGE; }
VX_EXPORT LONG WINAPI vx_GetPackageFullNameFromToken(HANDLE t, UINT32 *len, PWSTR buf) { VX_TRACE("GetPackageFullNameFromToken"); (void)t; (void)len; (void)buf; return NO_PACKAGE; }
VX_EXPORT LONG WINAPI vx_OpenPackageInfoByFullName(PCWSTR name, UINT32 r, PVOID *ref) { VX_TRACE("OpenPackageInfoByFullName"); if (ref) *ref = NULL; return ERROR_NOT_FOUND; }
VX_EXPORT LONG WINAPI vx_ClosePackageInfo(PVOID ref) { VX_TRACE("ClosePackageInfo"); return ERROR_SUCCESS; }
VX_EXPORT LONG WINAPI vx_GetPackageInfo(PVOID ref, const UINT32 flags, UINT32 *len, BYTE *buf, UINT32 *count)
{
    VX_TRACE("GetPackageInfo");
    (void)ref; (void)flags; (void)len; (void)buf;
    if (count) *count = 0;
    return ERROR_INVALID_PARAMETER;
}

VX_EXPORT LONG WINAPI vx_PackageFamilyNameFromId(const vx_package_id *id, UINT32 *len, PWSTR out)
{
    SIZE_T nl, pl;
    UINT32 need;
    WCHAR of[PUBLISHER_ID];
    const WCHAR *pub;
    VX_TRACE("PackageFamilyNameFromId");
    if (!id || !len || !id->name || !id->name[0] || ((!id->publisherId || !id->publisherId[0]) && (!id->publisher || !id->publisher[0])))
        return ERROR_INVALID_PARAMETER;
    if (id->publisherId && id->publisherId[0]) pub = id->publisherId;
    else { publisher_id(id->publisher, of); pub = of; }        /* (Claude's setup gives only this) */
    nl = vx_wcslen(id->name);
    pl = vx_wcslen(pub);
    need = (UINT32)(nl + 1 + pl + 1);
    if (!out || *len < need) { *len = need; return ERROR_INSUFFICIENT_BUFFER; }
    vx_memcpy(out, id->name, nl * sizeof(WCHAR));
    out[nl] = '_';
    vx_memcpy(out + nl + 1, pub, pl * sizeof(WCHAR));
    out[need - 1] = 0;
    *len = need;
    return ERROR_SUCCESS;
}

VX_EXPORT LONG WINAPI vx_VerifyPackageFullName(PCWSTR full)
{
    pkg_parts s;
    UINT64 ver;
    UINT32 arch;
    VX_TRACE("VerifyPackageFullName");
    if (!pkg_split(full, &s) || !pkg_version(s.p[1], s.n[1], &ver) || !pkg_arch(s.p[2], s.n[2], &arch))
        return ERROR_INVALID_PARAMETER;
    return ERROR_SUCCESS;
}

VX_EXPORT LONG WINAPI vx_VerifyPackageFamilyName(PCWSTR fam)
{
    const WCHAR *u = NULL, *c;
    SIZE_T nl, pl;
    VX_TRACE("VerifyPackageFamilyName");
    if (!fam || !*fam) return ERROR_INVALID_PARAMETER;
    for (c = fam; *c; c++) {
        if (*c == '_') {
            if (u) return ERROR_INVALID_PARAMETER;
            u = c;
        }
    }
    if (!u) return ERROR_INVALID_PARAMETER;
    nl = (SIZE_T)(u - fam);
    pl = (SIZE_T)(c - (u + 1));
    if (nl < 3 || nl > 50 || pl != 13) return ERROR_INVALID_PARAMETER;
    return ERROR_SUCCESS;
}

#if VX_OS < 602
VX_EXPORT BOOL WINAPI vx_GetAppContainerNamedObjectPath(HANDLE tok, PSID sid, ULONG len, LPWSTR out, PULONG ret)
{
    VX_TRACE("GetAppContainerNamedObjectPath");
    (void)tok; (void)len; (void)out;
    if (!ret) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    *ret = 0;
    SetLastError(sid ? ERROR_NOT_SUPPORTED : ERROR_NOT_FOUND);
    return FALSE;
}

VX_EXPORT BOOL WINAPI vx_GetCachedSigningLevel(HANDLE file, PULONG flags, PULONG level,
                                               PUCHAR thumb, PULONG thumb_sz, PULONG alg)
{
    VX_TRACE("GetCachedSigningLevel");
    (void)file; (void)flags; (void)level; (void)thumb; (void)thumb_sz; (void)alg;
    SetLastError(ERROR_NOT_SUPPORTED);
    return FALSE;
}

VX_EXPORT BOOL WINAPI vx_SetCachedSigningLevel(PHANDLE files, ULONG count, ULONG flags, HANDLE src)
{
    VX_TRACE("SetCachedSigningLevel");
    (void)files; (void)count; (void)flags; (void)src;
    SetLastError(ERROR_NOT_SUPPORTED);
    return FALSE;
}
#endif

VX_EXPORT BOOL WINAPI vx_QuirkIsEnabled(ULONG id)
{
    VX_TRACE("QuirkIsEnabled");
    (void)id;
    return FALSE;
}

VX_EXPORT BOOL WINAPI vx_QuirkIsEnabled3(PVOID unk, ULONG id)
{
    VX_TRACE("QuirkIsEnabled3");
    (void)unk; (void)id;
    return FALSE;
}

/* AppPolicy* (Windows 10): the answers a classic desktop program gets. */
VX_EXPORT LONG WINAPI vx_AppPolicyGetProcessTerminationMethod(HANDLE t, int *p) { VX_TRACE("AppPolicyGetProcessTerminationMethod"); if (!p) return ERROR_INVALID_PARAMETER; *p = 0; return ERROR_SUCCESS; }
VX_EXPORT LONG WINAPI vx_AppPolicyGetThreadInitializationType(HANDLE t, int *p) { VX_TRACE("AppPolicyGetThreadInitializationType"); if (!p) return ERROR_INVALID_PARAMETER; *p = 0; return ERROR_SUCCESS; }
VX_EXPORT LONG WINAPI vx_AppPolicyGetWindowingModel(HANDLE t, int *p) { VX_TRACE("AppPolicyGetWindowingModel"); if (!p) return ERROR_INVALID_PARAMETER; *p = 2; /* ClassicDesktop */ return ERROR_SUCCESS; }
VX_EXPORT LONG WINAPI vx_AppPolicyGetShowDeveloperDiagnostic(HANDLE t, int *p) { VX_TRACE("AppPolicyGetShowDeveloperDiagnostic"); if (!p) return ERROR_INVALID_PARAMETER; *p = 1; return ERROR_SUCCESS; }
VX_EXPORT LONG WINAPI vx_AppPolicyGetMediaFoundationCodecLoading(HANDLE t, int *p) { VX_TRACE("AppPolicyGetMediaFoundationCodecLoading"); if (!p) return ERROR_INVALID_PARAMETER; *p = 0; return ERROR_SUCCESS; }
VX_EXPORT LONG WINAPI vx_AppPolicyGetCreateFileAccess(HANDLE t, int *p) { VX_TRACE("AppPolicyGetCreateFileAccess"); if (!p) return ERROR_INVALID_PARAMETER; *p = 0; return ERROR_SUCCESS; }
VX_EXPORT LONG WINAPI vx_AppPolicyGetClrCompat(HANDLE t, int *p) { VX_TRACE("AppPolicyGetClrCompat"); if (!p) return ERROR_INVALID_PARAMETER; *p = 1; return ERROR_SUCCESS; }
VX_EXPORT LONG WINAPI vx_AppPolicyGetLifecycleManagement(HANDLE t, int *p) { VX_TRACE("AppPolicyGetLifecycleManagement"); if (!p) return ERROR_INVALID_PARAMETER; *p = 0; return ERROR_SUCCESS; }

/* (SetConsoleMode and Windows 10's screen codes: vt.c) */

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
VX_EXPORT HRESULT WINAPI vx_WerRegisterExcludedMemoryBlock(const void *a, DWORD s)
{
#if VX_OS >= 602
    VX_NATIVE_UPDATE(K32, WerRegisterExcludedMemoryBlock, HRESULT, (const void *, DWORD), (a, s));
#endif
    VX_TRACE("WerRegisterExcludedMemoryBlock");
    return a ? S_OK : E_INVALIDARG;
}
VX_EXPORT HRESULT WINAPI vx_WerUnregisterExcludedMemoryBlock(const void *a)
{
#if VX_OS >= 602
    VX_NATIVE_UPDATE(K32, WerUnregisterExcludedMemoryBlock, HRESULT, (const void *), (a));
#endif
    VX_TRACE("WerUnregisterExcludedMemoryBlock");
    return a ? S_OK : E_INVALIDARG;
}
VX_EXPORT HRESULT WINAPI vx_WerRegisterCustomMetadata(PCWSTR k, PCWSTR v) { VX_TRACE("WerRegisterCustomMetadata"); return (k && v) ? S_OK : E_INVALIDARG; }
VX_EXPORT HRESULT WINAPI vx_WerUnregisterCustomMetadata(PCWSTR k) { VX_TRACE("WerUnregisterCustomMetadata"); return k ? S_OK : E_INVALIDARG; }
VX_EXPORT HRESULT WINAPI vx_WerRegisterAdditionalProcess(DWORD pid, DWORD tid) { VX_TRACE("WerRegisterAdditionalProcess"); (void)tid; return pid ? S_OK : E_INVALIDARG; }
VX_EXPORT HRESULT WINAPI vx_WerUnregisterAdditionalProcess(DWORD pid) { VX_TRACE("WerUnregisterAdditionalProcess"); return pid ? S_OK : E_INVALIDARG; }
VX_EXPORT HRESULT WINAPI vx_WerRegisterAppLocalDump(PCWSTR path) { VX_TRACE("WerRegisterAppLocalDump"); return path ? S_OK : E_INVALIDARG; }
VX_EXPORT HRESULT WINAPI vx_WerUnregisterAppLocalDump(void) { VX_TRACE("WerUnregisterAppLocalDump"); return S_OK; }

/* ---- more app-model names (Windows 8 / 8.1): only the syntax, no package is
 * ever installed or running here ------------------------------------------- */
VX_EXPORT LONG WINAPI vx_GetPackageId(HANDLE proc, UINT32 *len, BYTE *buf)
{
    VX_TRACE("GetPackageId");
    (void)proc; (void)buf;
    if (!len) return ERROR_INVALID_PARAMETER;
    return NO_PACKAGE;
}

/* "Name_1.2.3.4_x64_ResourceId_PublisherId" from a PACKAGE_ID */
VX_EXPORT LONG WINAPI vx_PackageFullNameFromId(const vx_package_id *id, UINT32 *len, PWSTR out)
{
    static const struct { UINT32 arch; const WCHAR *name; } t[] = {
        { 0, L"x86" }, { 5, L"arm" }, { 9, L"x64" }, { 11, L"neutral" }, { 12, L"arm64" }, { 14, L"x86a64" } };
    WCHAR buf[50 + 1 + 23 + 1 + 7 + 1 + 30 + 1 + 13 + 1];
    const WCHAR *arch = NULL;
    SIZE_T nl, rl, pl;
    UINT32 need;
    int i;
    VX_TRACE("PackageFullNameFromId");
    if (!id || !len || !id->name || !id->publisherId) return ERROR_INVALID_PARAMETER;
    for (i = 0; i < (int)(sizeof(t) / sizeof(t[0])); i++)
        if (t[i].arch == id->processorArchitecture) arch = t[i].name;
    nl = vx_wcslen(id->name);
    pl = vx_wcslen(id->publisherId);
    rl = id->resourceId ? vx_wcslen(id->resourceId) : 0;
    if (!arch || nl < 3 || nl > 50 || pl != 13 || rl > 30) return ERROR_INVALID_PARAMETER;
    buf[0] = 0;
    vx_wcscatn(buf, id->name, ARRAYSIZE(buf));
    for (i = 3; i >= 0; i--) {
        vx_wcscatn(buf, i == 3 ? L"_" : L".", ARRAYSIZE(buf));
        vx_cat_num(buf, ARRAYSIZE(buf), (ULONG_PTR)((id->version >> (16 * i)) & 0xFFFF));
    }
    vx_wcscatn(buf, L"_", ARRAYSIZE(buf));
    vx_wcscatn(buf, arch, ARRAYSIZE(buf));
    vx_wcscatn(buf, L"_", ARRAYSIZE(buf));
    if (rl) vx_wcscatn(buf, id->resourceId, ARRAYSIZE(buf));
    vx_wcscatn(buf, L"_", ARRAYSIZE(buf));
    vx_wcscatn(buf, id->publisherId, ARRAYSIZE(buf));
    need = (UINT32)vx_wcslen(buf) + 1;
    if (!out || *len < need) { *len = need; return ERROR_INSUFFICIENT_BUFFER; }
    vx_memcpy(out, buf, need * sizeof(WCHAR));
    *len = need;
    return ERROR_SUCCESS;
}

/* copies n characters and a zero if *len allows; the lengths count the zero */
static BOOL put_part(const WCHAR *s, SIZE_T n, UINT32 *len, PWSTR out)
{
    BOOL fits = out && *len >= n + 1;
    if (fits) { vx_memcpy(out, s, n * sizeof(WCHAR)); out[n] = 0; }
    *len = (UINT32)(n + 1);
    return fits;
}

/* "Name_PublisherId" -> its two parts */
VX_EXPORT LONG WINAPI vx_PackageNameAndPublisherIdFromFamilyName(PCWSTR fam, UINT32 *nlen, PWSTR name,
                                                                 UINT32 *plen, PWSTR pubid)
{
    const WCHAR *u;
    BOOL a, b;
    VX_TRACE("PackageNameAndPublisherIdFromFamilyName");
    if (!nlen || !plen || vx_VerifyPackageFamilyName(fam) != ERROR_SUCCESS) return ERROR_INVALID_PARAMETER;
    for (u = fam; *u != '_'; u++) ;
    a = put_part(fam, (SIZE_T)(u - fam), nlen, name);
    b = put_part(u + 1, vx_wcslen(u + 1), plen, pubid);
    return a && b ? ERROR_SUCCESS : ERROR_INSUFFICIENT_BUFFER;
}

/* "Family!AppId": an application user model id (Windows 8.1; 8.0 lacks these) */
static BOOL app_id_ok(const WCHAR *app, SIZE_T n)
{
    SIZE_T i;
    if (!n || n > 64) return FALSE;
    for (i = 0; i < n; i++)
        if (!((app[i] >= 'A' && app[i] <= 'Z') || (app[i] >= 'a' && app[i] <= 'z') ||
              (app[i] >= '0' && app[i] <= '9') || (i && app[i] == '.')))
            return FALSE;
    return TRUE;
}

VX_EXPORT LONG WINAPI vx_FormatApplicationUserModelId(PCWSTR fam, PCWSTR app, UINT32 *len, PWSTR out)
{
    SIZE_T fl, al;
    UINT32 need;
#if VX_OS >= 602
    VX_NATIVE_UPDATE(K32, FormatApplicationUserModelId, LONG, (PCWSTR, PCWSTR, UINT32 *, PWSTR), (fam, app, len, out));
#endif
    VX_TRACE("FormatApplicationUserModelId");
    if (!len || !app || vx_VerifyPackageFamilyName(fam) != ERROR_SUCCESS) return ERROR_INVALID_PARAMETER;
    fl = vx_wcslen(fam);
    al = vx_wcslen(app);
    if (!app_id_ok(app, al)) return ERROR_INVALID_PARAMETER;
    need = (UINT32)(fl + 1 + al + 1);
    if (!out || *len < need) { *len = need; return ERROR_INSUFFICIENT_BUFFER; }
    vx_memcpy(out, fam, fl * sizeof(WCHAR));
    out[fl] = '!';
    vx_memcpy(out + fl + 1, app, al * sizeof(WCHAR));
    out[need - 1] = 0;
    *len = need;
    return ERROR_SUCCESS;
}

VX_EXPORT LONG WINAPI vx_ParseApplicationUserModelId(PCWSTR aumid, UINT32 *flen, PWSTR fam, UINT32 *alen, PWSTR app)
{
    WCHAR famcopy[50 + 1 + 13 + 1];
    const WCHAR *bang = NULL, *c;
    SIZE_T fl;
    BOOL a, b;
#if VX_OS >= 602
    VX_NATIVE_UPDATE(K32, ParseApplicationUserModelId, LONG, (PCWSTR, UINT32 *, PWSTR, UINT32 *, PWSTR), (aumid, flen, fam, alen, app));
#endif
    VX_TRACE("ParseApplicationUserModelId");
    if (!aumid || !flen || !alen) return ERROR_INVALID_PARAMETER;
    for (c = aumid; *c; c++)
        if (*c == '!') { if (bang) return ERROR_INVALID_PARAMETER; bang = c; }
    if (!bang) return ERROR_INVALID_PARAMETER;
    fl = (SIZE_T)(bang - aumid);
    if (fl >= ARRAYSIZE(famcopy) || !app_id_ok(bang + 1, vx_wcslen(bang + 1))) return ERROR_INVALID_PARAMETER;
    vx_memcpy(famcopy, aumid, fl * sizeof(WCHAR));
    famcopy[fl] = 0;
    if (vx_VerifyPackageFamilyName(famcopy) != ERROR_SUCCESS) return ERROR_INVALID_PARAMETER;
    a = put_part(aumid, fl, flen, fam);
    b = put_part(bang + 1, vx_wcslen(bang + 1), alen, app);
    return a && b ? ERROR_SUCCESS : ERROR_INSUFFICIENT_BUFFER;
}

/* ---- the same questions for a package with several folders (Windows 10 1903) ------------
 * PackagePathType: 0 install, 1 mutable (a package has none here), 2 effective, ... */
#define NO_FOLDER(type) ((type) == 1 || (type) >= 3)     /* mutable, or outside the package */
#define FOUND(e) (!(e) || (e) == ERROR_INSUFFICIENT_BUFFER)
VX_EXPORT LONG WINAPI vx_GetCurrentPackagePath2(INT type, UINT32 *len, PWSTR path)
{
    VX_TRACE("GetCurrentPackagePath2");
#if VX_OS >= 602
    {
        LONG (WINAPI *p)(UINT32 *, PWSTR) = (void *)vx_native(K32, "GetCurrentPackagePath");
        LONG e = p ? p(len, path) : NO_PACKAGE;
        return FOUND(e) && NO_FOLDER(type) ? ERROR_NOT_FOUND : e;
    }
#else
    return NO_PACKAGE;
#endif
}
VX_EXPORT LONG WINAPI vx_GetCurrentPackageInfo2(UINT32 flags, INT type, UINT32 *len, BYTE *buf, UINT32 *count)
{
    VX_TRACE("GetCurrentPackageInfo2");
#if VX_OS >= 602
    {
        LONG (WINAPI *p)(UINT32, UINT32 *, BYTE *, UINT32 *) = (void *)vx_native(K32, "GetCurrentPackageInfo");
        LONG e = p ? p(flags, len, buf, count) : NO_PACKAGE;
        return FOUND(e) && NO_FOLDER(type) ? ERROR_NOT_FOUND : e;
    }
#else
    return NO_PACKAGE;
#endif
}
VX_EXPORT LONG WINAPI vx_GetPackageInfo2(PVOID ref, UINT32 flags, INT type, UINT32 *len, BYTE *buf, UINT32 *count)
{
    VX_TRACE("GetPackageInfo2");
#if VX_OS >= 602
    {
        LONG (WINAPI *p)(PVOID, UINT32, UINT32 *, BYTE *, UINT32 *) = (void *)vx_native(K32, "GetPackageInfo");
        LONG e = p ? p(ref, flags, len, buf, count) : ERROR_INVALID_PARAMETER;
        return FOUND(e) && NO_FOLDER(type) ? ERROR_NOT_FOUND : e;
    }
#else
    return vx_GetPackageInfo(ref, flags, len, buf, count);
#endif
}
VX_EXPORT LONG WINAPI vx_GetPackagePathByFullName2(PCWSTR name, INT type, UINT32 *len, PWSTR path)
{
    LONG e = vx_GetPackagePathByFullName(name, len, path);
    return FOUND(e) && NO_FOLDER(type) ? ERROR_NOT_FOUND : e;
}
VX_EXPORT LONG WINAPI vx_GetStagedPackagePathByFullName2(PCWSTR name, INT type, UINT32 *len, PWSTR path)
{
    LONG e = vx_GetStagedPackagePathByFullName(name, len, path);
    return FOUND(e) && NO_FOLDER(type) ? ERROR_NOT_FOUND : e;
}
/* of an app's token: no desktop program's is one (Windows 8.1's token does not tell which app of a package it is) */
VX_EXPORT LONG WINAPI vx_GetApplicationUserModelIdFromToken(HANDLE token, UINT32 *len, PWSTR out)
{
    VX_TRACE("GetApplicationUserModelIdFromToken");
#if VX_OS >= 602
    {
        LONG (WINAPI *p)(HANDLE, UINT32 *, PWSTR) = (void *)vx_native(K32, "GetPackageFamilyNameFromToken");
        UINT32 n = 0;
        LONG e = p ? p(token, &n, NULL) : NO_PACKAGE;
        if (e == ERROR_INSUFFICIENT_BUFFER) return ERROR_NOT_SUPPORTED;
        if (e && e != NO_PACKAGE) return e;
    }
#endif
    return 15703L;                                  /* APPMODEL_ERROR_NO_APPLICATION */
}
VX_EXPORT LONG WINAPI vx_GetStagedPackageOrigin(PCWSTR full, INT *origin)
{
    UINT32 n = 0;
    LONG e;
#if VX_OS >= 602
    VX_NATIVE_UPDATE(K32, GetStagedPackageOrigin, LONG, (PCWSTR, INT *), (full, origin));
#endif
    VX_TRACE("GetStagedPackageOrigin");
    if (!origin || vx_VerifyPackageFullName(full)) return ERROR_INVALID_PARAMETER;
    e = vx_GetStagedPackagePathByFullName(full, &n, NULL);
    if (!FOUND(e)) return e;
    *origin = 0;                                    /* PackageOrigin_Unknown: Windows 8.0 does not keep it */
    return ERROR_SUCCESS;
}

/* syntax only: "ERROR_SUCCESS if the input is syntactically valid; otherwise ERROR_INVALID_PARAMETER" */
VX_EXPORT LONG WINAPI vx_VerifyPackageRelativeApplicationId(PCWSTR app)
{
    VX_TRACE("VerifyPackageRelativeApplicationId");
    return app && app_id_ok(app, vx_wcslen(app)) ? ERROR_SUCCESS : ERROR_INVALID_PARAMETER;
}
VX_EXPORT LONG WINAPI vx_VerifyApplicationUserModelId(PCWSTR aumid)
{
    UINT32 a = 0, b = 0;
    LONG e = vx_ParseApplicationUserModelId(aumid, &a, NULL, &b, NULL);
    VX_TRACE("VerifyApplicationUserModelId");
    return e == ERROR_INSUFFICIENT_BUFFER ? ERROR_SUCCESS : e;
}
VX_EXPORT LONG WINAPI vx_VerifyPackageId(const vx_package_id *id)
{
    UINT32 n = 0;
    VX_TRACE("VerifyPackageId");
    return vx_PackageFullNameFromId(id, &n, NULL) == ERROR_INSUFFICIENT_BUFFER ? ERROR_SUCCESS : ERROR_INVALID_PARAMETER;
}
