/* vxcenter.exe - the command line of VistaExt's window:
 *   vxcenter [program or folder]        the window (window.c)
 *   vxcenter /uses <program or folder>  the window, asking where to save what it uses
 *   vxcenter /store [words]             the window, and "Get a Store app" (store.c)
 *   vxcenter /run <program> [arguments] "Open with VistaExt", as administrator:
 *                                       where the service cannot do it (vxtray/run.c)
 *   vxcenter /register, /unregister     Explorer's entries and the Start menu
 *                                       folder (the installer)
 *   vxcenter /job ...                   this program's own helper (jobs.c) */
#include "center_int.h"
#include "../common/change.h"
#include "../common/userrun.h"
#include "../common/diag.h"
#include "../common/ui.h"
#include "../common/setupkind.h"
#include "../common/openwith.h"
#include <shlobj.h>
#include <shellapi.h>
#include <objbase.h>

/* ---- Explorer integration ------------------------------------------------ */
/* Start menu (all users): a folder "VistaExt" with two entries - VistaExt
 * (this window: the on/off switch, also in Safe Mode, and the settings; it
 * starts the tray icon) and its uninstaller. Earlier versions put their
 * shortcuts straight into Programs: those are removed. */
static const WCHAR *g_old_links[] = {
    L"VistaExt Center.lnk", L"VistaExt tray icon.lnk", L"Turn off VistaExt (also in Safe Mode).lnk",
};
#define SM_FOLDER L"VistaExt"

static void link_path(const WCHAR *sub, const WCHAR *name, WCHAR *out)
{
    out[0] = 0;
    vx_shared_folder(VX_FOLDER_COMMON_PROGRAMS, out);
    if (sub) { vx_wcscatn(out, L"\\", MAX_PATH); vx_wcscatn(out, sub, MAX_PATH); }
    if (name) { vx_wcscatn(out, L"\\", MAX_PATH); vx_wcscatn(out, name, MAX_PATH); }
}

static void make_link(const WCHAR *lnk, const WCHAR *target, const WCHAR *args, const WCHAR *desc, const WCHAR *icon)
{
    IShellLinkW *sl;
    IPersistFile *pf;
    if (FAILED(CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void **)&sl))) return;
    sl->lpVtbl->SetPath(sl, target);
    sl->lpVtbl->SetArguments(sl, args);
    sl->lpVtbl->SetDescription(sl, desc);
    if (icon) sl->lpVtbl->SetIconLocation(sl, icon, 0);
    if (SUCCEEDED(sl->lpVtbl->QueryInterface(sl, &IID_IPersistFile, (void **)&pf))) {
        pf->lpVtbl->Save(pf, lnk, TRUE);
        pf->lpVtbl->Release(pf);
    }
    sl->lpVtbl->Release(sl);
}

/* the Explorer entries and .msi double-click (patchlib, shared with the
 * on/off switch: added only while VistaExt is on, so an update over a
 * switched-off VistaExt leaves it off), and the Start menu folder */
static int do_register(BOOL on)
{
    WCHAR exe[MAX_PATH], dir[MAX_PATH], lnk[MAX_PATH], target[MAX_PATH], sys[MAX_PATH], args[MAX_PATH + 40];
    SIZE_T n;
    unsigned i;
    GetModuleFileNameW(NULL, exe, MAX_PATH);
    vx_wcscpyn(dir, exe, MAX_PATH);
    n = vx_wcslen(dir);
    while (n && dir[n - 1] != '\\') n--;
    dir[n] = 0;
    vxp_shell_entries(on && vx_setting(L"Enabled", 1) != 0, dir);
    for (i = 0; i < sizeof(g_old_links) / sizeof(g_old_links[0]); i++) {
        link_path(NULL, g_old_links[i], lnk);
        DeleteFileW(lnk);
    }
    link_path(SM_FOLDER, L"VistaExt.lnk", lnk);
    DeleteFileW(lnk);
    link_path(SM_FOLDER, L"Uninstall VistaExt.lnk", lnk);
    DeleteFileW(lnk);
    link_path(SM_FOLDER, NULL, lnk);
    if (!on) { RemoveDirectoryW(lnk); return 0; }
    CreateDirectoryW(lnk, NULL);
    link_path(SM_FOLDER, L"VistaExt.lnk", lnk);
    make_link(lnk, exe, L"", L"Turn VistaExt on or off, and set up programs made for newer Windows", NULL);
    /* the uninstaller: VistaExtSetup.exe (it asks for administrator rights
     * itself), or uninstall.cmd where VistaExt was installed without it */
    vx_wcscpyn(target, dir, MAX_PATH);
    vx_wcscatn(target, L"VistaExtSetup.exe", MAX_PATH);
    link_path(SM_FOLDER, L"Uninstall VistaExt.lnk", lnk);
    if (GetFileAttributesW(target) != INVALID_FILE_ATTRIBUTES)
        make_link(lnk, target, L"/uninstall", L"Remove VistaExt from this PC", target);
    else {
        vx_wcscpyn(target, dir, MAX_PATH);
        vx_wcscatn(target, L"uninstall.cmd", MAX_PATH);
        GetSystemDirectoryW(sys, MAX_PATH);
        vx_wcscatn(sys, L"\\cmd.exe", MAX_PATH);
        wsprintfW(args, L"/c \"\"%s\"\"", target);
        if (GetFileAttributesW(target) != INVALID_FILE_ATTRIBUTES) {
            IShellLinkW *sl;
            make_link(lnk, sys, args, L"Remove VistaExt from this PC (run as administrator)", exe);
            /* uninstall.cmd needs administrator rights: "Run as administrator" */
            if (SUCCEEDED(CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void **)&sl))) {
                IPersistFile *pf;
                IShellLinkDataList *dl;
                if (SUCCEEDED(sl->lpVtbl->QueryInterface(sl, &IID_IPersistFile, (void **)&pf))) {
                    if (SUCCEEDED(pf->lpVtbl->Load(pf, lnk, STGM_READWRITE)) &&
                        SUCCEEDED(sl->lpVtbl->QueryInterface(sl, &IID_IShellLinkDataList, (void **)&dl))) {
                        DWORD f = 0;
                        dl->lpVtbl->GetFlags(dl, &f);
                        dl->lpVtbl->SetFlags(dl, f | SLDF_RUNAS_USER);
                        dl->lpVtbl->Release(dl);
                        pf->lpVtbl->Save(pf, lnk, TRUE);
                    }
                    pf->lpVtbl->Release(pf);
                }
                sl->lpVtbl->Release(sl);
            }
        }
    }
    return 0;
}

/* "Open with VistaExt" (Explorer's right-click menu, on a
 * program or a shortcut to one): the program's saved settings or the
 * recommended ones, patch or register it, then start it - as the signed-in
 * user, through Explorer, like a double-click (this runs as administrator;
 * a program that needs administrator rights asks for them itself). A
 * shortcut is followed: its program, arguments and folder. */
/* A shortcut made by Windows Installer ("advertised": Office and many others)
 * has no path in it, only the product and component; Windows Installer knows
 * where that is. (MsiGetShortcutTarget, MsiGetComponentPath) */
static BOOL installer_target(const WCHAR *lnk, WCHAR *target)
{
    WCHAR product[39], feature[39], component[39], path[MAX_PATH], dll[MAX_PATH];
    DWORD n = MAX_PATH;
    HMODULE m;
    BOOL ok = FALSE;
    UINT (WINAPI *shortcut)(LPCWSTR, LPWSTR, LPWSTR, LPWSTR);
    int (WINAPI *where)(LPCWSTR, LPCWSTR, LPWSTR, DWORD *);
    GetSystemDirectoryW(dll, MAX_PATH);
    vx_wcscatn(dll, L"\\msi.dll", MAX_PATH);
    if (!(m = LoadLibraryW(dll))) return FALSE;
    shortcut = (UINT (WINAPI *)(LPCWSTR, LPWSTR, LPWSTR, LPWSTR))(void *)GetProcAddress(m, "MsiGetShortcutTargetW");
    where = (int (WINAPI *)(LPCWSTR, LPCWSTR, LPWSTR, DWORD *))(void *)GetProcAddress(m, "MsiGetComponentPathW");
    if (shortcut && where && !shortcut(lnk, product, feature, component) &&
        where(product, component, path, &n) == 3 /* INSTALLSTATE_LOCAL */ && path[0]) {
        vx_wcscpyn(target, path, MAX_PATH);
        ok = TRUE;
    }
    FreeLibrary(m);
    return ok;
}

BOOL read_shortcut(const WCHAR *lnk, WCHAR *target, WCHAR *args, int cargs, WCHAR *dir)
{
    IShellLinkW *sl;
    IPersistFile *pf;
    BOOL ok = FALSE;
    target[0] = args[0] = dir[0] = 0;
    if (FAILED(CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void **)&sl))) return FALSE;
    if (SUCCEEDED(sl->lpVtbl->QueryInterface(sl, &IID_IPersistFile, (void **)&pf))) {
        if (SUCCEEDED(pf->lpVtbl->Load(pf, lnk, STGM_READ))) {
            ok = sl->lpVtbl->GetPath(sl, target, MAX_PATH, NULL, 0) == S_OK && target[0];
            sl->lpVtbl->GetArguments(sl, args, cargs);
            sl->lpVtbl->GetWorkingDirectory(sl, dir, MAX_PATH);
        }
        pf->lpVtbl->Release(pf);
    }
    sl->lpVtbl->Release(sl);
    if (!ok && installer_target(lnk, target)) ok = TRUE;
    return ok;
}

BOOL ends_with_i(const WCHAR *s, const WCHAR *end)
{
    SIZE_T n = vx_wcslen(s), e = vx_wcslen(end);
    return n >= e && !vx_wcsicmp(s + n - e, end);
}

static int do_run(const WCHAR *file, const WCHAR *given)
{
    WCHAR full[MAX_PATH], dir[MAX_PATH], args[1024];
    SIZE_T n;
    int r;
    if (!vxp_full_path(file, full)) return 2;
    dir[0] = 0;
    vx_wcscpyn(args, given, 1024);
    if (ends_with_i(full, L".lnk")) {
        WCHAR lnk[MAX_PATH];
        vx_wcscpyn(lnk, full, MAX_PATH);
        if (!read_shortcut(lnk, full, args, 1024, dir)) {
            ui_tell(NULL, TD_WARNING_ICON, L"This shortcut does not lead to a file on this PC", lnk);
            return 2;
        }
    }
    r = vxp_open_with(full, is_setup(full));
    if (r != VXP_OPEN_READY) {
        openwith_tell(r, full);
        if (r != VXP_OPEN_FAILED) return 2;
    }
    if (!dir[0]) {
        vx_wcscpyn(dir, full, MAX_PATH);
        n = vx_wcslen(dir);
        while (n && dir[n - 1] != '\\') n--;
        if (n > 3) n--;
        dir[n] = 0;
    }
#if VX_OS == 600
    {   /* (Vista's own question about a downloaded program fails: vxtray/marked.c) */
        static WCHAR line[MAX_PATH + 1100];
        WCHAR tray[MAX_PATH];
        vx_tool_path(L"vxtray.exe", tray);
        wsprintfW(line, L"/start \"%s\" ", full);
        vx_wcscatn(line, args, MAX_PATH + 1100);
        if (GetFileAttributesW(tray) != INVALID_FILE_ATTRIBUTES && vx_run_as_user(tray, line, dir)) return 0;
    }
#endif
    if (vx_run_as_user(full, args, dir)) return 0;
    /* no Explorer to ask (another shell): started from here */
    return (INT_PTR)ShellExecuteW(NULL, NULL, full, args[0] ? args : NULL, dir, SW_SHOWNORMAL) > 32 ? 0 : 1;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, LPWSTR cmdline, int show)
{
    int argc = 0;
    WCHAR **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    if (!argv) argc = 0;
    if (argc > 1 && !vx_wcsicmp(argv[1], L"/register")) return do_register(TRUE);
    if (argc > 1 && !vx_wcsicmp(argv[1], L"/unregister")) return do_register(FALSE);
    if (argc > 1 && !vx_wcsicmp(argv[1], L"/job")) return job_child();
    if (argc > 2 && !vx_wcsicmp(argv[1], L"/run")) return do_run(argv[2], rest_of_line(3));
    if (argc > 1 && !vx_wcsicmp(argv[1], L"/store")) return center_window(rest_of_line(2), OPEN_STORE, show);
    return center_window(argc > 1 ? argv[argc - 1] : NULL, argc > 2 && !vx_wcsicmp(argv[1], L"/uses") ? OPEN_USES : OPEN_PATH, show);
}

void WinMainCRTStartup(void)
{
    STARTUPINFOW si;
    si.cb = sizeof(si);
    GetStartupInfoW(&si);
    ExitProcess((UINT)wWinMain(GetModuleHandleW(NULL), NULL, GetCommandLineW(),
                               si.dwFlags & STARTF_USESHOWWINDOW ? si.wShowWindow : SW_SHOWDEFAULT));
}
