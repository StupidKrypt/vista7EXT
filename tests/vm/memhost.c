/* memhost - loads memdll.dll at start and memdll2.dll (a copy) with
 * LoadLibrary later; exit 0 when both work, 2/3 when the later one fails.
 * Then two things newer setups (Inno Setup 6.7) do and Vista gets wrong:
 *  4  its manifest has "loadFrom" for version.dll, and wants comctl32 version 6
 *     (Vista then loads version 5; vxload/os_vista_actctx.c)
 *  5  a shortcut made after SetDefaultDllDirectories (Vista's COM then cannot
 *     load shell32; vxload/os_vista_loadlib.c) */
#include "../../src/common/vx.h"
#include "../../src/common/console.h"
#include <objbase.h>
#include <shlobj.h>

int __cdecl memdll_check(void);

/* comctl32's main version, as the program gets it */
static DWORD controls(void)
{
    struct { DWORD size, major, minor, build, platform; } v = { sizeof(v) };
    HMODULE h = LoadLibraryW(L"comctl32.dll");
    HRESULT (WINAPI *get)(void *) = h ? (HRESULT (WINAPI *)(void *))GetProcAddress(h, "DllGetVersion") : NULL;
    return get && SUCCEEDED(get(&v)) ? v.major : 0;
}

static HRESULT shortcut(void)
{
    static const GUID link = { 0x00021401, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };
    static const GUID unknown = { 0, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };
    BOOL (WINAPI *dirs)(DWORD) = (BOOL (WINAPI *)(DWORD))(void *)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetDefaultDllDirectories");
    HMODULE ole;
    HRESULT (WINAPI *init)(void *);
    HRESULT (WINAPI *make)(const GUID *, void *, DWORD, const GUID *, void **);
    void *o = NULL;
    if (!dirs || !dirs(0x1000 /* LOAD_LIBRARY_SEARCH_DEFAULT_DIRS */)) return E_NOTIMPL;
    ole = LoadLibraryW(L"ole32.dll");
    init = ole ? (HRESULT (WINAPI *)(void *))(void *)GetProcAddress(ole, "CoInitialize") : NULL;
    make = ole ? (HRESULT (WINAPI *)(const GUID *, void *, DWORD, const GUID *, void **))(void *)GetProcAddress(ole, "CoCreateInstance") : NULL;
    if (!init || !make || FAILED(init(NULL))) return E_FAIL;
    return make(&link, NULL, CLSCTX_INPROC_SERVER, &unknown, &o);
}

int wmain(int argc, WCHAR **argv)
{
    DWORD cc;
    HRESULT hr;
    WCHAR p[MAX_PATH];
    SIZE_T n;
    HMODULE h;
    int (__cdecl *f)(void);
    int a = memdll_check();
    con_print(L"memhost: DLL loaded at start: %s\r\n", a ? L"works" : L"FAILS");
    GetModuleFileNameW(NULL, p, MAX_PATH);
    n = vx_wcslen(p);
    while (n && p[n - 1] != '\\') n--;
    vx_wcscpyn(p + n, L"memdll2.dll", MAX_PATH - n);
    if (!(h = LoadLibraryW(p))) { con_print(L"memhost: memdll2.dll does not load (error %u)\r\n", GetLastError()); return 2; }
    f = (int (__cdecl *)(void))GetProcAddress(h, "memdll_check");
    if (!f || !f()) { con_print(L"memhost: DLL loaded later FAILS\r\n"); return 3; }
    con_print(L"memhost: DLL loaded later: works\r\n");
    if (!a) return 1;
    cc = controls();
    con_print(L"memhost: the manifest's comctl32: version %u\r\n", cc);
    if (cc != 6) return 4;
    hr = shortcut();
    con_print(L"memhost: a shortcut object after SetDefaultDllDirectories: 0x%08X\r\n", hr);
    return hr ? 5 : 0;
}
