/* shellvx.dll - shell32 companion: programs started through ShellExecute, and for
 * Vista what Windows 7 added (taskbar app IDs, SHGetKnownFolderItem, the folder
 * for programs of one user). */
#include "../common/vx.h"
#include "../common/packapp.h"
#include <objbase.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <shellapi.h>

/* ---- starting programs ---------------------------------------------------------
 * A setup that restarts itself with administrator rights, or starts its
 * helper, through ShellExecute: VistaExt's service is asked first, like for
 * CreateProcess (kernelvx VxPrepareChild), so the program it starts can run
 * on this Windows too. Documents and other files are not looked at. */
static void prepare(LPCWSTR file, LPCWSTR dir)
{
    static void (WINAPI *p)(LPCWSTR, LPCWSTR);
    SIZE_T n;
    DWORD e = GetLastError();
    WCHAR bare[MAX_PATH];
    const WCHAR *dot;
    if (!file || !(n = vx_wcslen(file)) || n >= MAX_PATH) return;
    if (n > 2 && file[0] == '"' && file[n - 1] == '"') {                             /* already quoted */
        vx_wcscpyn(bare, file + 1, n - 1);
        file = bare;
        n -= 2;
    }
    for (dot = file + n; dot > file && dot[-1] != '\\' && dot[-1] != '/' && dot[-1] != '.'; dot--) ;
    if (dot > file && dot[-1] == '.' && vx_wcsicmp(dot, L"exe")) return;             /* a document, .msi, ... */
    if (!p) {
        HMODULE k = GetModuleHandleW(L"kernelvx.dll");
        p = k ? (void (WINAPI *)(LPCWSTR, LPCWSTR))(void *)GetProcAddress(k, "VxPrepareChild") : NULL;
    }
    if (p) {
        WCHAR q[MAX_PATH + 2];
        wsprintfW(q, L"\"%s\"", file);                /* one token, even with spaces */
        p(q, dir);
    }
    SetLastError(e);
}

/* shell:AppsFolder\<package>!<program>, as the file or behind explorer.exe: the program's file (packapp.h) */
static BOOL package_file(const WCHAR *text, WCHAR *out /* MAX_PATH + 4 */, BOOL quoted)
{
    WCHAR exe[MAX_PATH];
    const WCHAR *at;
    if (!text || !package_text(text, &at, exe) || at > text + 1) return FALSE;
    wsprintfW(out, quoted ? L"\"%s\"" : L"%s", exe);
    return TRUE;
}

static void child_mode(BOOL begin)
{
    static void (WINAPI *b)(void), (WINAPI *e)(void);
    static LONG init;
    DWORD err = GetLastError();
    if (!init) {
        HMODULE k = GetModuleHandleW(L"kernelvx.dll");
        if (k) {
            b = (void (WINAPI *)(void))(void *)GetProcAddress(k, "VxChildBegin");
            e = (void (WINAPI *)(void))(void *)GetProcAddress(k, "VxChildEnd");
        }
        init = 1;
    }
    if (begin && b) b();
    else if (!begin && e) e();
    SetLastError(err);
}

VX_EXPORT BOOL WINAPI vx_ShellExecuteExW(SHELLEXECUTEINFOW *i)
{
    BOOL r;
    SHELLEXECUTEINFOW p;
    WCHAR buf[MAX_PATH + 4];
    if (i && i->cbSize == sizeof(p) && !i->lpIDList && (package_file(i->lpFile, buf, FALSE) || package_file(i->lpParameters, buf, TRUE))) {
        p = *i;
        if (buf[0] == '"') p.lpParameters = buf; else p.lpFile = buf;
        r = vx_ShellExecuteExW(&p);
        i->hProcess = p.hProcess; i->hInstApp = p.hInstApp;
        return r;
    }
    if (i && i->cbSize >= sizeof(*i) && !(i->fMask & SEE_MASK_INVOKEIDLIST) && !i->lpIDList) prepare(i->lpFile, i->lpDirectory);
    child_mode(TRUE);
    r = ShellExecuteExW(i);
    child_mode(FALSE);
    return r;
}

VX_EXPORT BOOL WINAPI vx_ShellExecuteExA(SHELLEXECUTEINFOA *i)
{
    WCHAR f[MAX_PATH], d[MAX_PATH];
    BOOL r;
    if (i && i->cbSize >= sizeof(*i) && !(i->fMask & SEE_MASK_INVOKEIDLIST) && !i->lpIDList && i->lpFile &&
        MultiByteToWideChar(CP_ACP, 0, i->lpFile, -1, f, MAX_PATH))
        prepare(f, i->lpDirectory && MultiByteToWideChar(CP_ACP, 0, i->lpDirectory, -1, d, MAX_PATH) ? d : NULL);
    child_mode(TRUE);
    r = ShellExecuteExA(i);
    child_mode(FALSE);
    return r;
}

VX_EXPORT HINSTANCE WINAPI vx_ShellExecuteW(HWND h, LPCWSTR op, LPCWSTR file, LPCWSTR params, LPCWSTR dir, INT show)
{
    HINSTANCE r;
    WCHAR buf[MAX_PATH + 4];
    if (package_file(file, buf, FALSE)) file = buf; else if (package_file(params, buf, TRUE)) params = buf;
    prepare(file, dir);
    child_mode(TRUE);
    r = ShellExecuteW(h, op, file, params, dir, show);
    child_mode(FALSE);
    return r;
}

VX_EXPORT HINSTANCE WINAPI vx_ShellExecuteA(HWND h, LPCSTR op, LPCSTR file, LPCSTR params, LPCSTR dir, INT show)
{
    WCHAR f[MAX_PATH], d[MAX_PATH];
    HINSTANCE r;
    if (file && MultiByteToWideChar(CP_ACP, 0, file, -1, f, MAX_PATH))
        prepare(f, dir && MultiByteToWideChar(CP_ACP, 0, dir, -1, d, MAX_PATH) ? d : NULL);
    child_mode(TRUE);
    r = ShellExecuteA(h, op, file, params, dir, show);
    child_mode(FALSE);
    return r;
}

#if VX_OS < 601   /* Windows 7 and later have it: their .def forwards there */
static WCHAR g_appid[256];
static SRWLOCK g_applock = SRWLOCK_INIT;

VX_EXPORT HRESULT WINAPI vx_SetCurrentProcessExplicitAppUserModelID(PCWSTR id)
{
    VX_TRACE("SetCurrentProcessExplicitAppUserModelID");
    if (!id || vx_wcslen(id) >= 128) return E_INVALIDARG;
    AcquireSRWLockExclusive(&g_applock);
    vx_wcscpyn(g_appid, id, 256);
    ReleaseSRWLockExclusive(&g_applock);
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_GetCurrentProcessExplicitAppUserModelID(PWSTR *id)
{
    VX_TRACE("GetCurrentProcessExplicitAppUserModelID");
    SIZE_T n;
    if (!id) return E_INVALIDARG;
    *id = NULL;
    AcquireSRWLockShared(&g_applock);
    if (!g_appid[0]) { ReleaseSRWLockShared(&g_applock); return E_FAIL; }
    n = (vx_wcslen(g_appid) + 1) * sizeof(WCHAR);
    *id = CoTaskMemAlloc(n);
    if (*id) vx_memcpy(*id, g_appid, n);
    ReleaseSRWLockShared(&g_applock);
    return *id ? S_OK : E_OUTOFMEMORY;
}

VX_EXPORT HRESULT WINAPI vx_SHGetPropertyStoreForWindow(HWND h, REFIID riid, void **ppv)
{
    VX_TRACE("SHGetPropertyStoreForWindow");
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    return E_NOTIMPL;      /* taskbar window properties: Windows 7 taskbar only */
}

VX_EXPORT HRESULT WINAPI vx_Shell_NotifyIconGetRect(const void *id, RECT *rc) { VX_TRACE("Shell_NotifyIconGetRect"); return E_NOTIMPL; }
#endif

/* Known folder synthesis for folders added in Windows 7/8/10 */
static const GUID g_user_programs = { 0x5CD7AEE2, 0x2219, 0x4A67, { 0xB8, 0x5D, 0x6C, 0x9C, 0xE1, 0x56, 0x60, 0xCB } };
static const GUID g_user_common = { 0xBCBD3057, 0xCA5C, 0x4622, { 0xB4, 0x2D, 0xBC, 0x56, 0xDB, 0x0A, 0xE5, 0x16 } };
static const GUID g_local_appdata = { 0xF1B32785, 0x6FBA, 0x4FCF, { 0x9D, 0x55, 0x7B, 0x8E, 0x7F, 0x15, 0x70, 0x91 } };
static const GUID g_roaming_appdata = { 0x3EB685DB, 0x65F9, 0x4CF6, { 0xA0, 0x3A, 0xE3, 0xEF, 0x65, 0x72, 0x9F, 0x3D } };
static const GUID g_pictures = { 0x33E28130, 0x4E1E, 0x4676, { 0x83, 0x5A, 0x98, 0x39, 0x5C, 0x3B, 0xC3, 0xBB } };
static const GUID g_profile = { 0x5E6C858F, 0x0E22, 0x4760, { 0x9A, 0xFE, 0xEA, 0x33, 0x17, 0xB6, 0x71, 0x73 } };
static const GUID g_screenshots = { 0xB7BEDE81, 0xDF94, 0x4682, { 0xA7, 0xD8, 0x57, 0xA5, 0x26, 0x20, 0xB8, 0x6F } };
static const GUID g_cameraroll = { 0xAB5FB87B, 0x7CE2, 0x4F83, { 0x91, 0x5D, 0x55, 0x08, 0x46, 0xC9, 0x53, 0x7B } };
static const GUID g_savedpics = { 0x3B193882, 0xD3AD, 0x4EAB, { 0x96, 0x5A, 0x69, 0x82, 0x9D, 0x1F, 0xB5, 0x9F } };
static const GUID g_objects3d = { 0x31C0DD25, 0x9439, 0x4F12, { 0xBF, 0x41, 0x7F, 0xF4, 0xED, 0xA3, 0x87, 0x22 } };
static const GUID g_acctpics = { 0x008CA0B1, 0x55B4, 0x4C56, { 0xB8, 0xA8, 0x4D, 0xE4, 0xB2, 0x99, 0xD3, 0xBE } };
static const GUID g_appshortcuts = { 0xA3918781, 0xE5F2, 0x4890, { 0xB3, 0xD9, 0xA7, 0xE5, 0x43, 0x32, 0x32, 0x8C } };
static const GUID g_roamedtile = { 0xAAA8D5A5, 0xF1D6, 0x4259, { 0xBA, 0xA8, 0x78, 0xE7, 0xEF, 0x60, 0x83, 0x5E } };
static const GUID g_onedrive = { 0xA52BBA46, 0xE9E1, 0x435F, { 0xB3, 0xD9, 0x28, 0xDA, 0xA6, 0x48, 0xC0, 0xF6 } };
#if VX_OS < 601
/* Windows 7 Libraries -> fall back to the corresponding Vista user folders. */
static const GUID g_documents = { 0xFDD39AD0, 0x238F, 0x46AF, { 0xAD, 0xB4, 0x6C, 0x85, 0x48, 0x03, 0x69, 0xC7 } };
static const GUID g_music     = { 0x4BD8D571, 0x6D19, 0x48D3, { 0xBE, 0x97, 0x42, 0x22, 0x20, 0x08, 0x0E, 0x43 } };
static const GUID g_videos    = { 0x18989B1D, 0x99B5, 0x455B, { 0x84, 0x1C, 0xAB, 0x7C, 0x74, 0xE4, 0xDD, 0xFC } };
static const GUID g_docs_lib  = { 0x7B0DB17D, 0x9CD2, 0x4A93, { 0x97, 0x33, 0x46, 0xCC, 0x89, 0x02, 0x2E, 0x7C } };
static const GUID g_pics_lib  = { 0xA990AE9F, 0xA03B, 0x4E80, { 0x94, 0xBC, 0x99, 0x12, 0xD7, 0x50, 0x41, 0x04 } };
static const GUID g_mus_lib   = { 0x2112AB0A, 0xC86A, 0x4FFE, { 0xA3, 0x68, 0x0D, 0xE9, 0x6E, 0x47, 0x01, 0x2E } };
static const GUID g_vid_lib   = { 0x491E922F, 0x5643, 0x4AF4, { 0xA7, 0xEB, 0x4E, 0x7A, 0x13, 0x8D, 0x81, 0x74 } };
#endif

static const struct {
    const GUID *id;
    const GUID *parent;
    const WCHAR *sub;
} g_kf_map[] = {
    { &g_user_programs, &g_local_appdata, L"\\Programs" },
    { &g_user_common,   &g_local_appdata, L"\\Programs\\Common" },
    { &g_screenshots,   &g_pictures,      L"\\Screenshots" },
    { &g_cameraroll,    &g_pictures,      L"\\Camera Roll" },
    { &g_savedpics,     &g_pictures,      L"\\Saved Pictures" },
    { &g_objects3d,     &g_profile,       L"\\3D Objects" },
    { &g_acctpics,      &g_roaming_appdata, L"\\Microsoft\\Windows\\AccountPictures" },
    { &g_appshortcuts,  &g_local_appdata, L"\\Microsoft\\Windows\\Application Shortcuts" },
    { &g_roamedtile,    &g_local_appdata, L"\\Microsoft\\Windows\\RoamedTileImages" },
    { &g_onedrive,      &g_profile,       L"\\OneDrive" },
#if VX_OS < 601
    { &g_docs_lib,      &g_documents,     L"" },
    { &g_pics_lib,      &g_pictures,      L"" },
    { &g_mus_lib,       &g_music,         L"" },
    { &g_vid_lib,       &g_videos,        L"" },
#endif
};

VX_EXPORT HRESULT WINAPI vx_SHGetKnownFolderPath(REFKNOWNFOLDERID id, DWORD flags, HANDLE tok, PWSTR *out)
{
    HRESULT hr = SHGetKnownFolderPath(id, flags, tok, out);
    unsigned i;
    PWSTR base = NULL;
    WCHAR path[MAX_PATH];
    SIZE_T n;
    DWORD a;
    int e;
    if (SUCCEEDED(hr) || !id || !out) return hr;
    for (i = 0; i < sizeof(g_kf_map) / sizeof(g_kf_map[0]); i++) {
        if (!IsEqualGUID(id, g_kf_map[i].id)) continue;
        *out = NULL;
        hr = SHGetKnownFolderPath(g_kf_map[i].parent, flags & (KF_FLAG_CREATE | KF_FLAG_DONT_VERIFY | KF_FLAG_DEFAULT_PATH), tok, &base);
        if (FAILED(hr)) return hr;
        n = vx_wcslen(base);
        vx_wcscpyn(path, base, MAX_PATH);
        CoTaskMemFree(base);
        if (n + vx_wcslen(g_kf_map[i].sub) + 1 > MAX_PATH) return HRESULT_FROM_WIN32(ERROR_FILENAME_EXCED_RANGE);
        vx_wcscatn(path, g_kf_map[i].sub, MAX_PATH);
        if (flags & KF_FLAG_CREATE) {
            e = SHCreateDirectoryExW(NULL, path, NULL);
            if (e && e != ERROR_ALREADY_EXISTS && e != ERROR_FILE_EXISTS) return HRESULT_FROM_WIN32(e);
        } else if (!(flags & KF_FLAG_DONT_VERIFY)) {
            a = GetFileAttributesW(path);
            if (a == INVALID_FILE_ATTRIBUTES || !(a & FILE_ATTRIBUTE_DIRECTORY)) return HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
        }
        n = (vx_wcslen(path) + 1) * sizeof(WCHAR);
        if (!(*out = CoTaskMemAlloc(n))) return E_OUTOFMEMORY;
        vx_memcpy(*out, path, n);
        return S_OK;
    }
    return hr;
}

#if VX_OS < 601
VX_EXPORT HRESULT WINAPI vx_SHGetKnownFolderItem(REFKNOWNFOLDERID id, DWORD flags, HANDLE tok, REFIID riid, void **ppv)
{
    VX_TRACE("SHGetKnownFolderItem");
    PIDLIST_ABSOLUTE pidl = NULL;
    PWSTR path = NULL;
    HRESULT hr;
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    hr = SHGetKnownFolderIDList(id, flags, tok, &pidl);
    if (SUCCEEDED(hr) && pidl) {
        hr = SHCreateItemFromIDList(pidl, riid, ppv);
        CoTaskMemFree(pidl);
        return hr;
    }
    hr = vx_SHGetKnownFolderPath(id, flags, tok, &path);
    if (SUCCEEDED(hr)) hr = SHCreateItemFromParsingName(path, NULL, riid, ppv);
    CoTaskMemFree(path);
    return hr;
}
#endif
