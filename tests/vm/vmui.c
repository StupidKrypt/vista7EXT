/* vmui.exe: drives a program's windows inside a test VM (no other tool needed,
 * runs on a plain Vista). tests/vm/cases/ uses it.
 *   vmui res <width> <height>            the screen's size (0 = done)
 *   vmui wait <seconds> <title part>     until a visible window's title has it (0 = there)
 *   vmui gone <seconds> <title part>     until none has it any more (0 = gone)
 *   vmui click <title part> <x> <y>      left click, from that window's upper left corner
 *   vmui key <title part> <virtual key>  a key press, with that window in front
 *   vmui close <title part>              WM_CLOSE to it
 *   vmui watch <seconds>                 every change of the window in front
 *   vmui front                           the title of the window in front
 *   vmui list                            every visible window: process, class, size,
 *                                        title, and the texts of its child windows
 * <title part> "class:X" compares the window's class instead. */
#include "../../src/common/vx.h"
#include "../../src/common/console.h"

static const WCHAR *g_part;
static HWND g_found;

static WCHAR low(WCHAR c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

static BOOL has_part(const WCHAR *s, const WCHAR *part)
{
    int i;
    for (; *s; s++) {
        for (i = 0; part[i] && low(s[i]) == low(part[i]); i++) ;
        if (!part[i]) return TRUE;
    }
    return !*part;
}

static BOOL CALLBACK find_cb(HWND w, LPARAM lp)
{
    WCHAR t[512] = {0};
    if (!IsWindowVisible(w)) return TRUE;
    if (g_part[0] == 'c' && g_part[1] == 'l' && g_part[2] == 'a' && g_part[3] == 's' && g_part[4] == 's' && g_part[5] == ':') {
        GetClassNameW(w, t, 512);
        if (!has_part(t, g_part + 6)) return TRUE;
    } else {
        GetWindowTextW(w, t, 512);
        if (!t[0] || !has_part(t, g_part)) return TRUE;
    }
    g_found = w;
    return FALSE;
}

static HWND find(const WCHAR *part)
{
    g_part = part;
    g_found = NULL;
    EnumWindows(find_cb, 0);
    return g_found;
}

static void put_num(const WCHAR *before, int n)
{
    WCHAR b[16];
    int i = 15;
    BOOL neg = n < 0;
    unsigned u = neg ? -n : n;
    b[i] = 0;
    do { b[--i] = '0' + u % 10; u /= 10; } while (u);
    if (neg) b[--i] = '-';
    con_write(before);
    con_write(b + i);
}

/* a hung program must not hang this one: WM_GETTEXT with a time limit */
static void text_of(HWND w, WCHAR *t, int n)
{
    DWORD_PTR r = 0;
    t[0] = 0;
    if (!SendMessageTimeoutW(w, WM_GETTEXT, n, (LPARAM)t, SMTO_ABORTIFHUNG, 1000, &r)) t[0] = 0;
    t[n - 1] = 0;
}

static BOOL CALLBACK child_cb(HWND w, LPARAM lp)
{
    WCHAR t[2048], c[128] = {0};
    if (!IsWindowVisible(w)) return TRUE;
    text_of(w, t, 2048);
    if (!t[0]) return TRUE;
    GetClassNameW(w, c, 128);
    con_write(L"      ["); con_write(c); con_write(L"] "); con_write(t); con_write(L"\r\n");
    return TRUE;
}

static BOOL CALLBACK list_cb(HWND w, LPARAM lp)
{
    WCHAR t[512], c[128] = {0};
    RECT r = {0};
    DWORD pid = 0;
    if (!IsWindowVisible(w)) return TRUE;
    GetWindowRect(w, &r);
    if (r.right <= r.left || r.bottom <= r.top) return TRUE;
    text_of(w, t, 512);
    GetClassNameW(w, c, 128);
    GetWindowThreadProcessId(w, &pid);
    put_num(L"  pid ", pid);
    con_write(L" ["); con_write(c);
    put_num(L"] ", r.left); put_num(L",", r.top); put_num(L" ", r.right - r.left); put_num(L"x", r.bottom - r.top);
    con_write(L"  \""); con_write(t); con_write(L"\"\r\n");
    EnumChildWindows(w, child_cb, 0);
    return TRUE;
}

static int num(const WCHAR *s)
{
    int n = 0;
    BOOL neg = *s == '-';
    if (neg) s++;
    while (*s >= '0' && *s <= '9') n = n * 10 + *s++ - '0';
    return neg ? -n : n;
}

/* bring to the front, although this is a background process: sharing the front
 * window's input queue for a moment allows it */
static void front(HWND w)
{
    DWORD me = GetCurrentThreadId(), other = GetWindowThreadProcessId(GetForegroundWindow(), NULL);
    if (other && other != me) AttachThreadInput(me, other, TRUE);
    BringWindowToTop(w);
    SetForegroundWindow(w);
    if (other && other != me) AttachThreadInput(me, other, FALSE);
    Sleep(300);
}

static BOOL is(const WCHAR *a, const WCHAR *b)
{
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

int wmain(int argc, WCHAR **argv)
{
    if (argc == 4 && is(argv[1], L"res")) {
        DEVMODEW m = {0};
        LONG r;
        m.dmSize = sizeof(m);
        m.dmPelsWidth = num(argv[2]); m.dmPelsHeight = num(argv[3]); m.dmBitsPerPel = 32;
        m.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL;
        r = ChangeDisplaySettingsW(&m, 0);
        put_num(L"res: ", r); con_write(L"\r\n");
        return r == DISP_CHANGE_SUCCESSFUL ? 0 : 1;
    }
    if (argc == 4 && (is(argv[1], L"wait") || is(argv[1], L"gone"))) {
        BOOL want = argv[1][0] == 'w';
        int t = num(argv[2]) * 2;
        for (;;) {
            if ((find(argv[3]) != NULL) == want) return 0;
            if (t-- <= 0) return 1;
            Sleep(500);
        }
    }
    if (argc == 5 && is(argv[1], L"click")) {
        HWND w = find(argv[2]);
        RECT r;
        INPUT in[3] = {0};
        int x, y, sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
        if (!w) { con_write(L"click: no such window\r\n"); return 2; }
        front(w);
        GetWindowRect(w, &r);
        x = r.left + num(argv[3]); y = r.top + num(argv[4]);
        in[0].type = in[1].type = in[2].type = INPUT_MOUSE;
        in[0].mi.dx = (x * 65536 + sw / 2) / sw; in[0].mi.dy = (y * 65536 + sh / 2) / sh;
        in[0].mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE;
        in[1].mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
        in[2].mi.dwFlags = MOUSEEVENTF_LEFTUP;
        SendInput(1, &in[0], sizeof(INPUT)); Sleep(200);
        SendInput(1, &in[1], sizeof(INPUT)); Sleep(100);
        return SendInput(1, &in[2], sizeof(INPUT)) == 1 ? 0 : 3;
    }
    if (argc == 4 && is(argv[1], L"key")) {
        HWND w = find(argv[2]);
        INPUT in[2] = {0};
        if (!w) { con_write(L"key: no such window\r\n"); return 2; }
        front(w);
        in[0].type = in[1].type = INPUT_KEYBOARD;
        in[0].ki.wVk = in[1].ki.wVk = num(argv[3]);
        in[1].ki.dwFlags = KEYEVENTF_KEYUP;
        return SendInput(2, in, sizeof(INPUT)) == 2 ? 0 : 3;
    }
    if (argc == 2 && is(argv[1], L"desktop")) {      /* Windows key + D: away from Windows 8's Start screen */
        INPUT in[4] = {0};
        int i;
        for (i = 0; i < 4; i++) in[i].type = INPUT_KEYBOARD;
        in[0].ki.wVk = in[3].ki.wVk = VK_LWIN; in[1].ki.wVk = in[2].ki.wVk = 'D';
        in[2].ki.dwFlags = in[3].ki.dwFlags = KEYEVENTF_KEYUP;
        return SendInput(4, in, sizeof(INPUT)) == 4 ? 0 : 3;
    }
    if (argc == 3 && is(argv[1], L"close")) {
        HWND w = find(argv[2]);
        return w && PostMessageW(w, WM_CLOSE, 0, 0) ? 0 : 2;
    }
    if (argc == 3 && is(argv[1], L"watch")) {
        DWORD from = GetTickCount(), ms = 0, pid;
        const WCHAR *c;
        HWND w, last = (HWND)-1, top, lasttop = NULL;
        WCHAR t[200], k[80];
        for (c = argv[2]; *c >= '0' && *c <= '9'; c++) ms = ms * 10 + (*c - '0') * 1000;
        for (; GetTickCount() - from < ms; Sleep(15)) {
            w = GetForegroundWindow();
            /* the uppermost ordinary window */
            for (top = GetTopWindow(NULL); top; top = GetWindow(top, GW_HWNDNEXT))
                if (IsWindowVisible(top) && !(GetWindowLongW(top, GWL_EXSTYLE) & WS_EX_TOPMOST)) break;
            if (w == last && top == lasttop) continue;
            last = w; lasttop = top; pid = 0; t[0] = k[0] = 0;
            GetWindowThreadProcessId(w, &pid); GetWindowTextW(w, t, 200); GetClassNameW(w, k, 80);
            con_print(L"%u front: pid %u [%s] %s", GetTickCount() - from, pid, k, t);
            t[0] = 0; GetWindowTextW(top, t, 200);
            con_print(L"   uppermost: %s\r\n", t);
        }
        return 0;
    }
    if (argc == 2 && is(argv[1], L"front")) {
        WCHAR t[300] = L"";
        GetWindowTextW(GetForegroundWindow(), t, 300);
        con_print(L"in front: %s\r\n", t);
        return 0;
    }
    if (argc == 2 && is(argv[1], L"list")) { EnumWindows(list_cb, 0); return 0; }
    con_write(L"usage: vmui res|wait|gone|click|key|desktop|close|list ... (see vmui.c)\r\n");
    return 2;
}
