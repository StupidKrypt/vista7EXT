/* games.c - a warning when a game with an anti-cheat comes to the front.
 *
 * VistaExt leaves such games alone unless the user registers one. But it does add files and settings to Windows, and nobody
 * can say what an anti-cheat makes of that, so the person is told before they play on. messages.c hears from Windows that a
 * window came to the front; only the path of its program and the names of files in its folder are looked at (games.h).
 * Nothing is opened, read or changed in the game, and nothing is hidden from it. */
#include "vxtray_int.h"
#include "../common/ui.h"
#define VX_ASK_GAMES
#include "../common/games.h"
#include "../common/change.h"

#define VX_REG_GAMES L"SOFTWARE\\VistaExt\\Tray\\Games"      /* HKCU: value = the program's path: not told again */

typedef struct { HWND w; const WCHAR *guard; WCHAR exe[MAX_PATH]; } game;

/* VistaExt runs it (Memory; "watch": only followed) */
static BOOL set_up(const WCHAR *exe)
{
    HKEY k;
    WCHAR v[40];
    DWORD cb = sizeof(v) - sizeof(WCHAR), type;
    BOOL is;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_ROOT L"\\Memory", 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) return FALSE;
    vx_memset(v, 0, sizeof(v));
    is = !RegQueryValueExW(k, exe, NULL, &type, (BYTE *)v, &cb) && type == REG_SZ && vx_wcsicmp(v, L"watch");
    RegCloseKey(k);
    return is;
}

static BOOL quiet(const WCHAR *exe)
{
    HKEY k;
    BOOL is;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, VX_REG_GAMES, 0, KEY_QUERY_VALUE, &k)) return FALSE;
    is = !RegQueryValueExW(k, exe, NULL, NULL, NULL, NULL);
    RegCloseKey(k);
    return is;
}

static DWORD WINAPI tell(void *arg)
{
    game *g = arg;
    TASKDIALOGCONFIG c;
    TASKDIALOG_BUTTON b;
    WCHAR point[MAX_PATH + 60], text[1100], layer[600];
    const WCHAR *name = g->exe, *p;
    BOOL never = FALSE, runs, end;
    HKEY k;
    DWORD one = 1;
    for (p = g->exe; *p; p++) if (*p == '\\') name = p + 1;
    runs = vx_lookup_layer(g->exe, layer, 600) || set_up(g->exe);
    wsprintfW(point, L"%.80s is protected by an anti-cheat", name);
    wsprintfW(text, L"It uses %s. VistaExt changes how this Windows works, and an anti-cheat can take that for cheating. "
                    L"You could be flagged by mistake, or your account banned.\n\n%s\n\n"
                    L"If you play online, use an account you can afford to lose, or turn VistaExt off first (its icon next to the clock).",
              g->guard,
              runs ? L"This game is set up to run with VistaExt, which makes that more likely. You can take it back in VistaExt's window."
                   : L"VistaExt has not changed this game, and does not hide from its anti-cheat.");
    b.nButtonID = 100;
    b.pszButtonText = L"&Close the game";
    ui_task_init(&c, NULL, TD_WARNING_ICON, point, text);
    c.cButtons = 1;
    c.pButtons = &b;
    c.dwCommonButtons = TDCBF_OK_BUTTON;
    c.nDefaultButton = IDOK;
    c.pszVerificationText = L"&Don't warn me about this game again";
    c.pfCallback = vx_on_top;
    end = ui_task(&c, &never) == 100;
    if (never && !RegCreateKeyExW(HKEY_CURRENT_USER, VX_REG_GAMES, 0, NULL, 0, KEY_SET_VALUE, NULL, &k, NULL)) {
        RegSetValueExW(k, g->exe, 0, REG_DWORD, (const BYTE *)&one, sizeof(one));
        RegCloseKey(k);
    }
    if (end) PostMessageW(g->w, WM_CLOSE, 0, 0);             /* (as its own X does: the game may still ask) */
    HeapFree(GetProcessHeap(), 0, g);
    return 0;
}

/* a window came to the front (messages.c's thread) */
void game_front(HWND w)
{
    static struct { DWORD pid; FILETIME born; } seen[32];    /* looked at already: once for each start of a program */
    static WCHAR told[MAX_PATH];                             /* a starter and its game, one after the other: told once */
    static DWORD told_at;
    static unsigned next;
    BOOL (WINAPI *image)(HANDLE, DWORD, WCHAR *, DWORD *) = (void *)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "QueryFullProcessImageNameW");
    DWORD pid = 0, n = MAX_PATH;
    FILETIME born = { 0, 0 }, x, y, z;
    WCHAR exe[MAX_PATH];
    const WCHAR *guard;
    game *g;
    HANDLE p, t;
    unsigned i;
    BOOL ok;
    GetWindowThreadProcessId(w, &pid);
    if (!pid || !image || !vx_setting(L"Enabled", 1) || !(p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid))) return;
    GetProcessTimes(p, &born, &x, &y, &z);
    ok = image(p, 0, exe, &n);
    CloseHandle(p);
    for (i = 0; i < 32; i++) if (seen[i].pid == pid && !CompareFileTime(&seen[i].born, &born)) return;
    i = next++ % 32;
    seen[i].pid = pid; seen[i].born = born;
    if (!ok || !(guard = vx_anticheat_of(exe)) || quiet(exe)) return;
    if (!vx_wcsicmp(told, guard) && GetTickCount() - told_at < 120000) return;
    if (!(g = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*g)))) return;
    g->w = w; g->guard = guard;
    vx_wcscpyn(g->exe, exe, MAX_PATH);
    vx_wcscpyn(told, guard, MAX_PATH);
    told_at = GetTickCount();
    if ((t = CreateThread(NULL, 0, tell, g, 0, NULL))) CloseHandle(t); else HeapFree(GetProcessHeap(), 0, g);
}
