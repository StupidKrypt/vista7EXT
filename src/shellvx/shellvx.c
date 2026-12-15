/* shellvx.dll - shell32 companion: programs started through ShellExecute, and for
 * Vista what Windows 7 added (taskbar app IDs, SHGetKnownFolderItem, the folder
 * for programs of one user). */
#include "../common/vx.h"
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
    if (!file || !(n = vx_wcslen(file)) || n >= MAX_PATH) return;
    if (n > 2 && file[0] == '"' && file[n - 1] == '"') {                             /* already quoted */
        vx_wcscpyn(bare, file + 1, n - 1);
        file = bare;
        n -= 2;
    }
    if (n > 4 && file[n - 4] == '.' && vx_wcsicmp(file + n - 4, L".exe")) return;      /* a document, .msi, ... */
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

VX_EXPORT HRESULT WINAPI vx_SetCurrentProcessExplicitAppUserModelID(PCWSTR id)
{
    VX_TRACE("SetCurrentProcessExplicitAppUserModelID");
    if (!id || vx_wcslen(id) >= 128) return E_INVALIDARG;
    vx_wcscpyn(g_appid, id, 256);
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_GetCurrentProcessExplicitAppUserModelID(PWSTR *id)
{
    VX_TRACE("GetCurrentProcessExplicitAppUserModelID");
    SIZE_T n;
    *id = NULL;
    if (!g_appid[0]) return E_FAIL;
    n = (vx_wcslen(g_appid) + 1) * sizeof(WCHAR);
    *id = CoTaskMemAlloc(n);
    if (!*id) return E_OUTOFMEMORY;
    vx_memcpy(*id, g_appid, n);
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_SHGetPropertyStoreForWindow(HWND h, REFIID riid, void **ppv)
{
    VX_TRACE("SHGetPropertyStoreForWindow");
    *ppv = NULL;
    return E_NOTIMPL;      /* taskbar window properties: Windows 7 taskbar only */
}

VX_EXPORT HRESULT WINAPI vx_Shell_NotifyIconGetRect(const void *id, RECT *rc) { VX_TRACE("Shell_NotifyIconGetRect"); return E_NOTIMPL; }

/* Where programs go that are installed for one user only: a known folder since
 * Windows 7 (Microsoft Learn, KNOWNFOLDERID: %LOCALAPPDATA%\Programs, and Common in
 * it). Inno Setup's setups end without it ("Failed to expand shell folder
 * constant "autopf"": GIMP's, VS Code's for one user). */
static const GUID g_user_programs = { 0x5CD7AEE2, 0x2219, 0x4A67, { 0xB8, 0x5D, 0x6C, 0x9C, 0xE1, 0x56, 0x60, 0xCB } };
static const GUID g_user_common = { 0xBCBD3057, 0xCA5C, 0x4622, { 0xB4, 0x2D, 0xBC, 0x56, 0xDB, 0x0A, 0xE5, 0x16 } };
static const GUID g_local_appdata = { 0xF1B32785, 0x6FBA, 0x4FCF, { 0x9D, 0x55, 0x7B, 0x8E, 0x7F, 0x15, 0x70, 0x91 } };

VX_EXPORT HRESULT WINAPI vx_SHGetKnownFolderPath(REFKNOWNFOLDERID id, DWORD flags, HANDLE tok, PWSTR *out)
{
    BOOL common = id && IsEqualGUID(id, &g_user_common);
    PWSTR base = NULL;
    WCHAR path[MAX_PATH];
    HRESULT hr;
    SIZE_T n;
    DWORD a;
    int e;
    if (!out || !(common || (id && IsEqualGUID(id, &g_user_programs)))) return SHGetKnownFolderPath(id, flags, tok, out);
    VX_TRACE("SHGetKnownFolderPath: the folder for programs of one user");
    *out = NULL;
    hr = SHGetKnownFolderPath(&g_local_appdata, flags & (KF_FLAG_CREATE | KF_FLAG_DONT_VERIFY | KF_FLAG_DEFAULT_PATH), tok, &base);
    if (FAILED(hr)) return hr;
    n = vx_wcslen(base);
    vx_wcscpyn(path, base, MAX_PATH);
    CoTaskMemFree(base);
    if (n + 17 > MAX_PATH) return HRESULT_FROM_WIN32(ERROR_FILENAME_EXCED_RANGE);
    vx_wcscatn(path, common ? L"\\Programs\\Common" : L"\\Programs", MAX_PATH);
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

VX_EXPORT HRESULT WINAPI vx_SHGetKnownFolderItem(REFKNOWNFOLDERID id, DWORD flags, HANDLE tok, REFIID riid, void **ppv)
{
    VX_TRACE("SHGetKnownFolderItem");
    PWSTR path = NULL;
    HRESULT hr = vx_SHGetKnownFolderPath(id, flags, tok, &path);
    *ppv = NULL;
    if (SUCCEEDED(hr)) hr = SHCreateItemFromParsingName(path, NULL, riid, ppv);
    CoTaskMemFree(path);
    return hr;
}
#endif
