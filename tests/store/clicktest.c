/* clicktest <vxcenter.exe> <words> <row> <expected in the list> <yes|no|stop> <expected at the end>
 * drives "Get a Store app" (vxcenter /store): types the words, presses Search, reads the list, chooses a row, presses
 * Install, reads the question, answers it, waits for the last status. Exit 0: every expected text was there. */
#include <windows.h>
#include <commctrl.h>
#include "../../src/common/vx.h"
#include "../../src/common/console.h"
static HWND g_wnd, g_box;
static DWORD g_pid;
static HANDLE g_proc;
static WCHAR g_text[8192];
static BOOL has(const WCHAR *s, const WCHAR *w) { SIZE_T n = vx_wcslen(w); for (; *s; s++) if (!vx_wcsnicmp(s, w, n)) return TRUE; return FALSE; }
static BOOL CALLBACK collect(HWND h, LPARAM lp)
{
    WCHAR t[2048];
    (void)lp;
    if (GetWindowTextW(h, t, 2048) > 0) { vx_wcscatn(g_text, t, 8192); vx_wcscatn(g_text, L" | ", 8192); }
    return TRUE;
}
static BOOL CALLBACK find_box(HWND h, LPARAM lp)
{
    DWORD pid = 0; WCHAR c[64];
    (void)lp;
    GetWindowThreadProcessId(h, &pid);
    GetClassNameW(h, c, 64);
    if (pid == g_pid && IsWindowVisible(h) && !vx_wcscmp(c, L"#32770")) { g_box = h; return FALSE; }
    return TRUE;
}
static int end(int r, const WCHAR *why) { con_print(L"%s\r\n", why); TerminateProcess(g_proc, 0); return r; }
/* the list's cells: a list view reads and writes only its own process's memory */
static void cell(HWND l, int row, int col, WCHAR *out)
{
    BYTE *there = VirtualAllocEx(g_proc, NULL, 4096, MEM_COMMIT, PAGE_READWRITE);
    LVITEMW it; SIZE_T n;
    out[0] = 0;
    if (!there) return;
    vx_memset(&it, 0, sizeof(it));
    it.iSubItem = col; it.pszText = (WCHAR *)(there + 512); it.cchTextMax = 200;
    WriteProcessMemory(g_proc, there, &it, sizeof(it), &n);
    SendMessageW(l, LVM_GETITEMTEXTW, row, (LPARAM)there);
    ReadProcessMemory(g_proc, there + 512, out, 400, &n);
    VirtualFreeEx(g_proc, there, 0, MEM_RELEASE);
}
static void choose(HWND l, int row)
{
    BYTE *there = VirtualAllocEx(g_proc, NULL, 4096, MEM_COMMIT, PAGE_READWRITE);
    LVITEMW it; SIZE_T n;
    vx_memset(&it, 0, sizeof(it));
    it.state = it.stateMask = LVIS_SELECTED | LVIS_FOCUSED;
    WriteProcessMemory(g_proc, there, &it, sizeof(it), &n);
    SendMessageW(l, LVM_SETITEMSTATE, row, (LPARAM)there);
    VirtualFreeEx(g_proc, there, 0, MEM_RELEASE);
}
static BOOL idle(int tenths)             /* the search button is back: nothing goes on */
{
    HWND b = GetDlgItem(g_wnd, 201);
    Sleep(200);
    for (; tenths; tenths--) { if (IsWindowEnabled(b)) return TRUE; Sleep(100); }
    return FALSE;
}
int wmain(int argc, WCHAR **argv)
{
    WCHAR cmd[MAX_PATH + 20], t[400];
    STARTUPINFOW si = { sizeof(si) };
    PROCESS_INFORMATION pi;
    HWND l, b;
    int i, k, n, row = 0;
    if (argc < 7) return 2;
    for (i = 0; argv[3][i]; i++) row = row * 10 + argv[3][i] - '0';
    wsprintfW(cmd, L"\"%s\" /store", argv[1]);
    if (!CreateProcessW(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) return 1;
    g_proc = pi.hProcess; g_pid = pi.dwProcessId;
    for (i = 0; i < 600 && !(g_wnd && IsWindowVisible(g_wnd)); i++) { Sleep(100); g_wnd = FindWindowW(L"VistaExtStore", NULL); }
    if (!g_wnd) return end(1, L"no window");
    l = GetDlgItem(g_wnd, 202); b = GetDlgItem(g_wnd, 206);
    if (IsWindowEnabled(b)) return end(1, L"Install can be pressed with nothing chosen");
    SendDlgItemMessageW(g_wnd, 200, WM_SETTEXT, 0, (LPARAM)argv[2]);
    PostMessageW(GetDlgItem(g_wnd, 201), BM_CLICK, 0, 0);
    if (!idle(600)) return end(1, L"the search does not end");
    n = (int)SendMessageW(l, LVM_GETITEMCOUNT, 0, 0);
    for (i = 0; i < n; i++) for (k = 0; k < 4; k++) { cell(l, i, k, t); vx_wcscatn(g_text, t, 8192); vx_wcscatn(g_text, k < 3 ? L"/" : L"; ", 8192); }
    con_print(L"list: %s\r\n", g_text);
    SendDlgItemMessageW(g_wnd, 204, WM_GETTEXT, 400, (LPARAM)t);
    con_print(L"state: %s\r\n", t);
    if (!has(g_text, argv[4]) && !has(t, argv[4])) return end(1, L"not what was expected in the list");
    if (!n) return end(0, L"nothing to choose");
    choose(l, row);
    Sleep(200);
    SendDlgItemMessageW(g_wnd, 203, WM_GETTEXT, 400, (LPARAM)t);
    con_print(L"about: %s\r\n", t);
    if (!vx_wcscmp(argv[5], L"no")) return end(has(t, argv[6]) && !IsWindowEnabled(b) ? 0 : 1, L"(no Install)");
    if (!IsWindowEnabled(b)) return end(1, L"Install cannot be pressed");
    PostMessageW(b, BM_CLICK, 0, 0);
    for (i = 0; i < 300 && !g_box; i++) { Sleep(100); EnumWindows(find_box, 0); }
    if (!g_box) return end(1, L"no question");
    Sleep(300);
    g_text[0] = 0;
    GetWindowTextW(g_box, g_text, 8192);
    EnumChildWindows(g_box, collect, 0);
    con_print(L"question: %s\r\n", g_text);
    SendMessageW(g_box, WM_USER + 102 /* TDM_CLICK_BUTTON */, 100, 0);
    if (!vx_wcscmp(argv[5], L"stop")) { Sleep(1500); PostMessageW(b, BM_CLICK, 0, 0); }
    if (!idle(600)) return end(1, L"the download does not end");
    Sleep(500);
    g_box = NULL; EnumWindows(find_box, 0);
    g_text[0] = 0;
    SendDlgItemMessageW(g_wnd, 204, WM_GETTEXT, 8000, (LPARAM)g_text);
    if (g_box) EnumChildWindows(g_box, collect, 0);
    con_print(L"end: %s\r\n", g_text);
    return end(has(g_text, argv[6]) ? 0 : 1, L"");
}
