/* clicktest <vxcenter.exe> <expected words> - presses "Check for updates" in
 * VistaExt's window (started hidden; VX_UPDATE_URL in the environment goes on
 * to vxupd.exe) and waits for the answer's box: exit 0 if a box of
 * vxcenter's shows up within 90 seconds and its text has the expected words. */
#include <windows.h>
#include "../../src/common/vx.h"
#include "../../src/common/console.h"

static WCHAR g_all[8192];
static DWORD g_pid;

static BOOL CALLBACK collect(HWND h, LPARAM lp)
{
    WCHAR t[2048];
    (void)lp;
    if (GetWindowTextW(h, t, 2048) > 0) { vx_wcscatn(g_all, t, 8192); vx_wcscatn(g_all, L" | ", 8192); }
    return TRUE;
}

static HWND g_box, g_main;
static BOOL CALLBACK find_box(HWND h, LPARAM lp)
{
    DWORD pid = 0;
    WCHAR cls[64];
    (void)lp;
    GetWindowThreadProcessId(h, &pid);
    if (pid != g_pid || !IsWindowVisible(h) || h == g_main) return TRUE;
    GetClassNameW(h, cls, 64);
    if (!vx_wcscmp(cls, L"#32770")) { g_box = h; return FALSE; }
    return TRUE;
}

static BOOL has(const WCHAR *s, const WCHAR *w)
{
    SIZE_T n = vx_wcslen(w);
    for (; *s; s++) if (!vx_wcsnicmp(s, w, n)) return TRUE;
    return FALSE;
}

int wmain(int argc, WCHAR **argv)
{
    WCHAR cmd[MAX_PATH + 8];
    STARTUPINFOW si = { sizeof(si) };
    PROCESS_INFORMATION pi;
    HWND b = NULL;
    int i;
    if (argc < 3) return 2;
    wsprintfW(cmd, L"\"%s\"", argv[1]);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    if (!CreateProcessW(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) { con_print(L"vxcenter does not start\r\n"); return 1; }
    g_pid = pi.dwProcessId;
    for (i = 0; i < 600 && !b; i++) {                       /* (the window first, its buttons a moment later) */
        Sleep(100);
        g_main = FindWindowExW(NULL, NULL, L"VistaExtCenter", NULL);
        if (g_main) b = FindWindowExW(g_main, NULL, L"Button", L"Check for &updates");
    }
    if (!b) { con_print(L"no \"Check for updates\" button\r\n"); TerminateProcess(pi.hProcess, 0); return 1; }
    PostMessageW(b, BM_CLICK, 0, 0);
    for (i = 0; i < 900 && !g_box; i++) { Sleep(100); EnumWindows(find_box, 0); }
    if (!g_box) { con_print(L"no answer within 90 seconds\r\n"); TerminateProcess(pi.hProcess, 0); return 1; }
    Sleep(300);
    GetWindowTextW(g_box, g_all, 8192);
    vx_wcscatn(g_all, L" | ", 8192);
    EnumChildWindows(g_box, collect, 0);
    con_print(L"box: %s\r\n", g_all);
    TerminateProcess(pi.hProcess, 0);
    return has(g_all, argv[2]) ? 0 : 1;
}
