/* gamestest: the warning about games with an anti-cheat (src/common/games.h, src/vxtray/games.c).
 *   gamestest /window <title>          a window, until it is closed (exit 7) or 60 s passed: the "game"
 *   gamestest <vxtray.exe> <folder>    the checks; makes made-up games in <folder>, their files empty but for their name */
#include <windows.h>
#include <commctrl.h>
#include "../../src/common/vx.h"
#include "../../src/common/console.h"
#include "../../src/common/games.h"
static int g_bad;
static void check(const WCHAR *what, BOOL ok) { con_print(L"%s: %s\r\n", ok ? L"PASS" : L"FAIL", what); if (!ok) g_bad++; }
static WCHAR g_dir[MAX_PATH], g_text[4096];
static const WCHAR *at(const WCHAR *rel) { static WCHAR p[4][MAX_PATH]; static int n; WCHAR *o = p[n++ & 3]; vx_wcscpyn(o, g_dir, MAX_PATH); vx_wcscatn(o, rel, MAX_PATH); return o; }
static void folder(const WCHAR *rel) { WCHAR p[MAX_PATH]; int i; vx_wcscpyn(p, at(rel), MAX_PATH); for (i = 3; p[i]; i++) if (p[i] == '\\') { p[i] = 0; CreateDirectoryW(p, NULL); p[i] = '\\'; } CreateDirectoryW(p, NULL); }
static void file(const WCHAR *rel) { CloseHandle(CreateFileW(at(rel), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL)); }
static BOOL is(const WCHAR *rel, const WCHAR *want) { const WCHAR *g = vx_anticheat_of(at(rel)); if (g) con_print(L"   %s: %s\r\n", rel, g); return want ? g && !vx_wcscmp(g, want) : !g; }
static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) { if (m == WM_CLOSE || m == WM_TIMER) ExitProcess(m == WM_CLOSE ? 7 : 8); return DefWindowProcW(h, m, w, l); }
static int window(const WCHAR *title)
{
    WNDCLASSW wc; HWND h; MSG m;
    vx_memset(&wc, 0, sizeof(wc)); wc.lpfnWndProc = proc; wc.lpszClassName = L"MadeUpGame";
    RegisterClassW(&wc);
    h = CreateWindowExW(0, wc.lpszClassName, title, WS_OVERLAPPEDWINDOW | WS_VISIBLE, 50, 50, 300, 200, NULL, NULL, NULL, NULL);
    SetTimer(h, 1, 60000, NULL); SetForegroundWindow(h);
    while (GetMessageW(&m, NULL, 0, 0) > 0) DispatchMessageW(&m);
    return 0;
}
static HWND g_box; static DWORD g_tray;
static BOOL CALLBACK collect(HWND h, LPARAM l) { WCHAR t[1500]; (void)l; if (GetWindowTextW(h, t, 1500)) { vx_wcscatn(g_text, t, 4096); vx_wcscatn(g_text, L"|", 4096); } return TRUE; }
static BOOL CALLBACK find(HWND h, LPARAM l) { DWORD p; WCHAR c[40]; (void)l; GetWindowThreadProcessId(h, &p); GetClassNameW(h, c, 40); if (p == g_tray && IsWindowVisible(h) && !vx_wcscmp(c, L"#32770")) { g_box = h; return FALSE; } return TRUE; }
static BOOL warned(int tenths) { for (g_box = NULL; tenths-- && !g_box; Sleep(100)) EnumWindows(find, 0); g_text[0] = 0; if (g_box) { Sleep(300); EnumChildWindows(g_box, collect, 0); } return g_box != NULL; }
static HANDLE start(const WCHAR *exe, const WCHAR *args) { WCHAR c[700]; STARTUPINFOW si = { sizeof(si) }; PROCESS_INFORMATION pi; wsprintfW(c, L"\"%s\" %s", exe, args); if (!CreateProcessW(NULL, c, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) return NULL; g_tray = args[0] == '/' && args[1] == 'w' ? g_tray : pi.dwProcessId; return pi.hProcess; }
static DWORD ends(HANDLE p) { DWORD c = 99; WaitForSingleObject(p, 5000); GetExitCodeProcess(p, &c); if (c == STILL_ACTIVE) TerminateProcess(p, 0); return c; }
static BOOL has(const WCHAR *s, const WCHAR *w) { SIZE_T n = vx_wcslen(w); for (; *s; s++) if (!vx_wcsnicmp(s, w, n)) return TRUE; return FALSE; }
int wmain(int argc, WCHAR **argv)
{
    static const WCHAR *const copies[] = { L"Shooter\\Binaries\\Win64\\shooter.exe", L"Plain\\plain.exe", L"Second\\second.exe" };
    WCHAR me[MAX_PATH]; HANDLE tray, g; int i;
    if (argc == 3 && !vx_wcscmp(argv[1], L"/window")) return window(argv[2]);
    if (argc != 3) return 2;
    vx_wcscpyn(g_dir, argv[2], MAX_PATH); vx_wcscatn(g_dir, L"\\", MAX_PATH);
    GetModuleFileNameW(NULL, me, MAX_PATH);
    folder(L"Shooter\\EasyAntiCheat"); folder(L"Shooter\\Binaries\\Win64"); folder(L"Plain"); folder(L"Second\\BattlEye");
    folder(L"MTA San Andreas\\MTA"); file(L"MTA San Andreas\\MTA\\netc.dll"); folder(L"Tool"); file(L"Tool\\netc.dll");
    folder(L"Program Files (x86)\\EasyAntiCheat"); folder(L"Program Files (x86)\\Editor");
    folder(L"steamapps\\common\\Quiet"); folder(L"steamapps\\common\\BattlEye");
    check(L"the anti-cheat's folder lies above the program", is(L"Shooter\\Binaries\\Win64\\shooter.exe", L"Easy Anti-Cheat"));
    check(L"... and beside it", is(L"Second\\second.exe", L"BattlEye"));
    check(L"a whole folder, as it is registered", is(L"Second\\", L"BattlEye"));
    check(L"Multi Theft Auto", is(L"MTA San Andreas\\Multi Theft Auto.exe", L"Multi Theft Auto's anti-cheat"));
    check(L"another program's own netc.dll is none", is(L"Tool\\tool.exe", NULL));
    check(L"a game without one", is(L"Plain\\plain.exe", NULL));
    check(L"an anti-cheat installed for all in Program Files says nothing about the others", is(L"Program Files (x86)\\Editor\\editor.exe", NULL));
    check(L"nor one beside a Steam game's folder", is(L"steamapps\\common\\Quiet\\quiet.exe", NULL));
    check(L"known by its name", is(L"Plain\\cs2.exe", L"Valve Anti-Cheat (VAC)"));
    for (i = 0; i < 3; i++) CopyFileW(me, at(copies[i]), FALSE);
    if (!(tray = start(argv[1], L""))) { check(L"vxtray starts", FALSE); return 1; }
    Sleep(2500);
    g = start(at(copies[1]), L"/window Plain");
    check(L"no warning for a game without an anti-cheat", !warned(25)); TerminateProcess(g, 0);
    g = start(at(copies[0]), L"/window Shooter");
    check(L"a warning when a game with one comes to the front", warned(80));
    con_print(L"   %s\r\n", g_text);
    if (g_box) SendMessageW(g_box, WM_USER + 102, IDOK, 0);
    Sleep(500);
    check(L"OK: the game goes on", WaitForSingleObject(g, 0) == WAIT_TIMEOUT); TerminateProcess(g, 0);
    g = start(at(copies[2]), L"/window Second");
    check(L"another game: again", warned(80));
    if (g_box) SendMessageW(g_box, WM_USER + 113 /* TDM_CLICK_VERIFICATION */, TRUE, 0), SendMessageW(g_box, WM_USER + 102, 100, 0);
    check(L"\"Close the game\" closes it as its own X does", ends(g) == 7);
    TerminateProcess(tray, 0); Sleep(300);
    tray = start(argv[1], L""); Sleep(2500);
    g = start(at(copies[2]), L"/window Second");
    check(L"\"Don't warn me about this game again\" is kept", !warned(25)); TerminateProcess(g, 0);
    g = start(at(copies[0]), L"/window Shooter");
    check(L"... for that game only", warned(80)); TerminateProcess(g, 0);
    TerminateProcess(tray, 0);
    { WCHAR a[MAX_PATH + 40]; wsprintfW(a, L"/run \"%s\" /window Second", at(copies[2])); tray = start(argv[1], a); }
    check(L"\"Open with VistaExt\" on such a game asks first", warned(80) && has(g_text, L"it up anyway"));
    if (g_box) check(L"... above the other windows", GetWindowLongW(g_box, GWL_EXSTYLE) & WS_EX_TOPMOST);
    if (g_box) {   /* to the box itself: a key typed goes to whatever window is in front */
        GUITHREADINFO gi = { sizeof(gi) }; DWORD code;
        GetGUIThreadInfo(GetWindowThreadProcessId(g_box, NULL), &gi);
        PostMessageW(gi.hwndFocus ? gi.hwndFocus : g_box, WM_KEYDOWN, VK_RETURN, 0x001C0001);
        PostMessageW(gi.hwndFocus ? gi.hwndFocus : g_box, WM_KEYUP, VK_RETURN, 0xC01C0001);
        code = ends(tray);
        if (code != 2) con_print(L"   focus %p in box %p, exit %d\r\n", gi.hwndFocus, g_box, code);
        check(L"Enter means Cancel: nothing is started", code == 2);
    }
    con_print(g_bad ? L"%d games check(s) failed\r\n" : L"all games checks passed\r\n", g_bad);
    return g_bad != 0;
}
