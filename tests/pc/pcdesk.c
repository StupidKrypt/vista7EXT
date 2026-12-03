/* pcdesk - the screen, keyboard and mouse of a test PC, from an SSH session.
 *
 * What SSH starts runs in session 0 and sees no desktop (Windows Vista and
 * later: "Session 0 isolation"). So pcdesk is also a service, started for one
 * command at a time by an administrator: it runs the command as SYSTEM in the
 * session at the screen, on the desktop that gets the input just now. That can
 * be the logon screen or the "do you want to allow this program" question too.
 * It listens to nothing, and stops after each command.
 *
 *   pcdesk install | remove         the service (as administrator)
 *   pcdesk shot <file.bmp>          picture of the whole screen
 *   pcdesk keys <key>...            ret, tab, alt-f4, ctrl-shift-esc, win-r, a...
 *   pcdesk type <text>             (or: type /x <the text as UTF-16 in hex>)
 *   pcdesk click <x> <y> [right|double]     (pixels, as in the picture)
 *   pcdesk move <x> <y>
 *   pcdesk windows                  the visible windows: place, process, class, title
 *   pcdesk front <process>          brings its topmost window to the front
 *   pcdesk run <command line>       as the user at the screen, without waiting;
 *                                   'run explorer "C:\x.exe"' is a double-click
 *
 * Sources (Microsoft Learn): "Service Changes for Windows Vista", StartService
 * (arguments go to ServiceMain), SetTokenInformation (TokenSessionId needs
 * SeTcbPrivilege), WTSQueryUserToken, OpenInputDesktop, SendInput. */
#include "../../src/common/vx.h"
#include "../../src/common/console.h"
#include <wtsapi32.h>
#include <userenv.h>

#define SVC L"pcdesk"
#ifndef CAPTUREBLT
#define CAPTUREBLT 0x40000000
#endif
static SERVICE_STATUS_HANDLE g_ssh;

/* <folder of this program>\<name> */
static void beside(WCHAR *out, const WCHAR *name)
{
    WCHAR *p, *cut = out;
    GetModuleFileNameW(NULL, out, MAX_PATH);
    for (p = out; *p; p++) if (*p == '\\') cut = p + 1;
    *cut = 0;
    vx_wcscatn(out, name, MAX_PATH);
}

/* one argument, quoted the way CommandLineToArgvW reads it back */
static void add_arg(WCHAR *cmd, SIZE_T cch, const WCHAR *a)
{
    SIZE_T n = vx_wcslen(cmd), bs = 0;
#define PUT(c) do { if (n + 1 < cch) cmd[n++] = (c); } while (0)
    PUT(' '); PUT('"');
    for (;; a++) {
        if (*a == '\\') { bs++; continue; }
        if (!*a || *a == '"') bs *= 2;
        for (; bs; bs--) PUT('\\');
        if (!*a) break;
        if (*a == '"') PUT('\\');
        PUT(*a);
    }
    PUT('"');
#undef PUT
    cmd[n] = 0;
}

/* ---- in the session at the screen, as SYSTEM -------------------------------- */

static int shot(const WCHAR *file)
{
    int w = GetSystemMetrics(SM_CXSCREEN), h = GetSystemMetrics(SM_CYSCREEN);
    HDC scr = GetDC(NULL), dc = CreateCompatibleDC(scr);
    BITMAPINFO bi;
    BITMAPFILEHEADER fh;
    void *bits = NULL;
    HBITMAP bmp;
    HANDLE f;
    DWORD sz = (DWORD)((w * 3 + 3) & ~3) * (DWORD)h, put;
    BOOL ok;
    vx_memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 24;
    bmp = CreateDIBSection(scr, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!bmp) { con_print(L"no bitmap (error %u)\r\n", GetLastError()); return 1; }
    SelectObject(dc, bmp);
    if (!BitBlt(dc, 0, 0, w, h, scr, 0, 0, SRCCOPY | CAPTUREBLT)) { con_print(L"cannot read the screen (error %u)\r\n", GetLastError()); return 1; }
    GdiFlush();
    f = CreateFileW(file, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) { con_print(L"%s: cannot write (error %u)\r\n", file, GetLastError()); return 1; }
    vx_memset(&fh, 0, sizeof(fh));
    fh.bfType = 0x4D42;
    fh.bfOffBits = sizeof(fh) + sizeof(bi.bmiHeader);
    fh.bfSize = fh.bfOffBits + sz;
    ok = WriteFile(f, &fh, sizeof(fh), &put, NULL) && WriteFile(f, &bi.bmiHeader, sizeof(bi.bmiHeader), &put, NULL) &&
         WriteFile(f, bits, sz, &put, NULL) && put == sz;
    CloseHandle(f);
    if (!ok) { con_print(L"%s: cannot write it all\r\n", file); return 1; }
    con_print(L"%dx%d\r\n", w, h);
    return 0;
}

static const struct { const WCHAR *name; BYTE vk; } g_keys[] = {
    { L"ret", VK_RETURN }, { L"enter", VK_RETURN }, { L"tab", VK_TAB }, { L"esc", VK_ESCAPE }, { L"spc", VK_SPACE }, { L"space", VK_SPACE },
    { L"up", VK_UP }, { L"down", VK_DOWN }, { L"left", VK_LEFT }, { L"right", VK_RIGHT }, { L"home", VK_HOME }, { L"end", VK_END },
    { L"pgup", VK_PRIOR }, { L"pgdn", VK_NEXT }, { L"insert", VK_INSERT }, { L"delete", VK_DELETE }, { L"backspace", VK_BACK },
    { L"menu", VK_APPS }, { L"printscreen", VK_SNAPSHOT },
    { L"alt", VK_MENU }, { L"ctrl", VK_CONTROL }, { L"shift", VK_SHIFT }, { L"win", VK_LWIN } };

static BYTE vk_of(const WCHAR *s, SIZE_T n)
{
    unsigned i, f = 0;
    for (i = 0; i < ARRAYSIZE(g_keys); i++) if (vx_wcslen(g_keys[i].name) == n && !vx_wcsnicmp(s, g_keys[i].name, n)) return g_keys[i].vk;
    if (n == 1) return (BYTE)VkKeyScanW(s[0]);
    if (n <= 3 && (s[0] == 'f' || s[0] == 'F')) {
        for (i = 1; i < n; i++) { if (s[i] < '0' || s[i] > '9') return 0; f = f * 10 + (s[i] - '0'); }
        if (f >= 1 && f <= 24) return (BYTE)(VK_F1 + f - 1);
    }
    return 0;
}

static BOOL key(BYTE vk, WCHAR uni, BOOL up)
{
    INPUT in;
    vx_memset(&in, 0, sizeof(in));
    in.type = INPUT_KEYBOARD;
    in.ki.wVk = vk;
    in.ki.wScan = uni ? uni : (WORD)MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
    in.ki.dwFlags = (uni ? KEYEVENTF_UNICODE : 0) | (up ? KEYEVENTF_KEYUP : 0) |
                    (((vk >= VK_PRIOR && vk <= VK_DOWN) || vk == VK_INSERT || vk == VK_DELETE || vk == VK_LWIN || vk == VK_APPS) ? KEYEVENTF_EXTENDEDKEY : 0);
    return SendInput(1, &in, sizeof(in)) == 1;
}

/* "ctrl-shift-esc" */
static int press(const WCHAR *k)
{
    BYTE vk[6];
    int n = 0, i;
    const WCHAR *e;
    for (; *k && n < 6; k = *e ? e + 1 : e) {
        for (e = k + 1; *e && *e != '-'; e++) ;
        if (!(vk[n] = vk_of(k, (SIZE_T)(e - k)))) { con_print(L"no such key: %s\r\n", k); return 2; }
        n++;
    }
    for (i = 0; i < n; i++) if (!key(vk[i], 0, FALSE)) { con_print(L"key refused (error %u)\r\n", GetLastError()); return 1; }
    Sleep(30);
    while (n--) key(vk[n], 0, TRUE);
    Sleep(150);
    return 0;
}

static int number(const WCHAR *s)
{
    int v = 0;
    for (; *s >= '0' && *s <= '9'; s++) v = v * 10 + (*s - '0');
    return v;
}

static int mouse(int argc, WCHAR **argv)
{
    const WCHAR *how = argc > 3 ? argv[3] : L"";
    DWORD down = !vx_wcsicmp(how, L"right") ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_LEFTDOWN, i;
    INPUT in[2];
    if (argc < 3) return 2;
    if (!SetCursorPos(number(argv[1]), number(argv[2]))) { con_print(L"mouse refused (error %u)\r\n", GetLastError()); return 1; }
    if (!vx_wcsicmp(argv[0], L"move")) return 0;
    Sleep(100);
    vx_memset(in, 0, sizeof(in));
    in[0].type = in[1].type = INPUT_MOUSE;
    in[0].mi.dwFlags = down;
    in[1].mi.dwFlags = down << 1;                     /* ..UP is the next bit */
    for (i = !vx_wcsicmp(how, L"double") ? 2 : 1; i; i--)
        if (SendInput(2, in, sizeof(INPUT)) != 2) { con_print(L"click refused (error %u)\r\n", GetLastError()); return 1; }
    return 0;
}

static BOOL CALLBACK window(HWND h, LPARAM lp)
{
    WCHAR cls[80], title[300];
    RECT r;
    DWORD pid = 0;
    if (!IsWindowVisible(h)) return TRUE;
    GetWindowRect(h, &r);
    GetWindowThreadProcessId(h, &pid);
    GetClassNameW(h, cls, 80);
    title[0] = 0;
    /* (GetWindowText asks no other process: a hung window cannot stop it) */
    GetWindowTextW(h, title, 300);
    if (r.right > r.left && r.bottom > r.top)
        con_print(L"%d,%d %dx%d  process %u  %s  %s\r\n", r.left, r.top, r.right - r.left, r.bottom - r.top, pid, cls, title);
    return TRUE;
}

static BOOL letter(WCHAR c)
{
    /* programs read Enter and Tab as keys, not as letters */
    BYTE vk = c == '\n' ? VK_RETURN : c == '\t' ? VK_TAB : 0;
    BOOL ok = key(vk, vk ? 0 : c, FALSE);
    key(vk, vk ? 0 : c, TRUE);
    Sleep(10);
    if (!ok) con_print(L"text refused (error %u)\r\n", GetLastError());
    return ok;
}

static int type(int argc, WCHAR **argv)
{
    const WCHAR *p;
    unsigned v = 0, n = 0;
    int i;
    if (argc == 3 && !vx_wcsicmp(argv[1], L"/x")) {
        for (p = argv[2]; *p; p++) {
            v = v << 4 | (*p >= 'a' ? *p - 'a' + 10u : *p >= 'A' ? *p - 'A' + 10u : *p - '0' + 0u);
            if (++n % 4 == 0 && !letter((WCHAR)v)) return 1;
        }
        return 0;
    }
    for (i = 1; i < argc; i++) {
        if (i > 1 && !letter(' ')) return 1;
        for (p = argv[i]; *p; p++) if (!letter(*p)) return 1;
    }
    return 0;
}

typedef struct { DWORD pid; HWND w; } find_t;

static BOOL CALLBACK of_process(HWND h, LPARAM lp)
{
    find_t *f = (find_t *)lp;
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid != f->pid || !IsWindowVisible(h)) return TRUE;
    f->w = h;                                         /* (the topmost comes first) */
    return FALSE;
}

static int front(HDESK d, DWORD pid)
{
    find_t f = { pid, NULL };
    EnumDesktopWindows(d, of_process, (LPARAM)&f);
    if (!f.w) { con_print(L"process %u has no visible window\r\n", pid); return 1; }
    /* Windows lets a process do this that received the last input (Microsoft
     * Learn, SetForegroundWindow); a key without a meaning makes it so */
    key(0xFF, 0, FALSE);
    key(0xFF, 0, TRUE);
    if (IsIconic(f.w)) ShowWindowAsync(f.w, SW_RESTORE);
    if (!SetForegroundWindow(f.w)) { con_print(L"refused; click on it\r\n"); return 1; }
    return 0;
}

static int do_it(int argc, WCHAR **argv)
{
    HDESK d = OpenInputDesktop(0, FALSE, GENERIC_ALL);
    int i, rc = 0;
    if (!d || !SetThreadDesktop(d)) { con_print(L"no desktop to work on (error %u)\r\n", GetLastError()); return 1; }
    SetProcessDPIAware();
    if (!vx_wcsicmp(argv[0], L"shot") && argc == 2) return shot(argv[1]);
    if (!vx_wcsicmp(argv[0], L"windows")) { EnumDesktopWindows(d, window, 0); return 0; }
    if (!vx_wcsicmp(argv[0], L"click") || !vx_wcsicmp(argv[0], L"move")) return mouse(argc, argv);
    if (!vx_wcsicmp(argv[0], L"keys")) { for (i = 1; i < argc && !rc; i++) rc = press(argv[i]); return rc; }
    if (!vx_wcsicmp(argv[0], L"front") && argc == 2) return front(d, (DWORD)number(argv[1]));
    if (!vx_wcsicmp(argv[0], L"type")) return type(argc, argv);
    con_print(L"unknown command: %s\r\n", argv[0]);
    return 2;
}

/* ---- the service ------------------------------------------------------------ */

static void say(HANDLE out, const WCHAR *what)
{
    char a[200];
    DWORD n;
    wsprintfA(a, "%S (error %u)\r\n", what, GetLastError());
    WriteFile(out, a, (DWORD)vx_strlen(a), &n, NULL);
}

static DWORD one_command(DWORD argc, WCHAR **argv)
{
    static WCHAR cmd[8000], desk[] = L"winsta0\\default", desk_in[] = L"winsta0\\winlogon";
    WCHAR out[MAX_PATH], dir[MAX_PATH];
    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    HANDLE f, tok = NULL, me = NULL;
    void *env = NULL;
    BOOL run = argc > 2 && !vx_wcsicmp(argv[1], L"run"), ok;
    DWORD sid = WTSGetActiveConsoleSessionId(), rc = 1, i, n = 0;
    beside(out, L"pcdesk.out");
    f = CreateFileW(out, GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return 1;
    if (argc < 2 || sid == 0xFFFFFFFF) { say(f, L"nothing to do, or no session at the screen"); CloseHandle(f); return 1; }
    vx_memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    si.lpDesktop = desk;
    if (run) {
        if (!WTSQueryUserToken(sid, &tok)) { say(f, L"nobody is signed in at the screen"); CloseHandle(f); return 1; }
        CreateEnvironmentBlock(&env, tok, FALSE);
        n = MAX_PATH;
        if (!GetUserProfileDirectoryW(tok, dir, &n)) GetWindowsDirectoryW(dir, MAX_PATH);
        vx_wcscpyn(cmd, argv[2], ARRAYSIZE(cmd));      /* (as it is: the client sends one argument) */
        ok = CreateProcessAsUserW(tok, NULL, cmd, NULL, NULL, FALSE, CREATE_UNICODE_ENVIRONMENT | CREATE_NEW_CONSOLE, env, dir, &si, &pi);
        if (ok) {
            char a[60];
            wsprintfA(a, "process %u\r\n", pi.dwProcessId);
            WriteFile(f, a, (DWORD)vx_strlen(a), &n, NULL);
            rc = 0;
        } else say(f, L"cannot start it");
        if (env) DestroyEnvironmentBlock(env);
    } else {
        ok = OpenProcessToken(GetCurrentProcess(), TOKEN_ALL_ACCESS, &me) &&
             DuplicateTokenEx(me, TOKEN_ALL_ACCESS, NULL, SecurityImpersonation, TokenPrimary, &tok) &&
             SetTokenInformation(tok, TokenSessionId, &sid, sizeof(sid));
        GetModuleFileNameW(NULL, dir, MAX_PATH);
        wsprintfW(cmd, L"\"%s\" /do", dir);
        for (i = 1; i < argc; i++) add_arg(cmd, ARRAYSIZE(cmd), argv[i]);
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdOutput = si.hStdError = f;
        ok = ok && CreateProcessAsUserW(tok, NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
        /* before anybody signed in there may be only the logon desktop */
        if (!ok) { si.lpDesktop = desk_in; ok = tok && CreateProcessAsUserW(tok, NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi); }
        if (!ok) say(f, L"cannot work in the session at the screen");
        else if (WaitForSingleObject(pi.hProcess, 60000) == WAIT_OBJECT_0) GetExitCodeProcess(pi.hProcess, &rc);
        else { TerminateProcess(pi.hProcess, 1); say(f, L"took too long"); }
    }
    if (ok) { CloseHandle(pi.hThread); CloseHandle(pi.hProcess); }
    if (tok) CloseHandle(tok);
    if (me) CloseHandle(me);
    CloseHandle(f);
    return rc;
}

static void state(DWORD s, DWORD code)
{
    SERVICE_STATUS st;
    vx_memset(&st, 0, sizeof(st));
    st.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
    st.dwCurrentState = s;
    if (code) { st.dwWin32ExitCode = ERROR_SERVICE_SPECIFIC_ERROR; st.dwServiceSpecificExitCode = code; }
    SetServiceStatus(g_ssh, &st);
}

static DWORD WINAPI control(DWORD c, DWORD type, void *data, void *ctx)
{
    return c == SERVICE_CONTROL_INTERROGATE ? NO_ERROR : ERROR_CALL_NOT_IMPLEMENTED;
}

static void WINAPI service_main(DWORD argc, WCHAR **argv)
{
    if (!(g_ssh = RegisterServiceCtrlHandlerExW(SVC, control, NULL))) return;
    state(SERVICE_RUNNING, 0);
    state(SERVICE_STOPPED, one_command(argc, argv));
}

/* ---- what is typed over SSH --------------------------------------------------- */

static int failed(const WCHAR *what)
{
    con_print(L"%s: error %u\r\n", what, GetLastError());
    return 1;
}

static int install(SC_HANDLE m)
{
    WCHAR path[MAX_PATH], q[MAX_PATH + 12];
    SC_HANDLE s;
    GetModuleFileNameW(NULL, path, MAX_PATH);
    wsprintfW(q, L"\"%s\" /service", path);
    s = CreateServiceW(m, SVC, L"Screen and keyboard for tests", SERVICE_ALL_ACCESS, SERVICE_WIN32_OWN_PROCESS,
                       SERVICE_DEMAND_START, SERVICE_ERROR_NORMAL, q, NULL, NULL, NULL, NULL, NULL);
    if (!s && GetLastError() != ERROR_SERVICE_EXISTS) return failed(L"cannot make the service");
    if (s) CloseServiceHandle(s);
    con_print(L"installed\r\n");
    return 0;
}

/* what follows "run " on the command line, with its own quotes */
static WCHAR *after_run(void)
{
    WCHAR *p = GetCommandLineW();
    if (*p == '"') { p++; while (*p && *p != '"') p++; if (*p) p++; } else while (*p && *p != ' ') p++;
    while (*p == ' ') p++;
    while (*p && *p != ' ') p++;
    while (*p == ' ') p++;
    return p;
}

static int ask(SC_HANDLE m, int argc, WCHAR **argv)
{
    SC_HANDLE s = OpenServiceW(m, SVC, SERVICE_START | SERVICE_QUERY_STATUS);
    SERVICE_STATUS st;
    WCHAR out[MAX_PATH], full[MAX_PATH];
    char buf[4096];
    HANDLE f;
    DWORD n, w, i;
    if (!s) return failed(L"the service is missing (pcdesk install)");
    if (!vx_wcsicmp(argv[1], L"shot") && argc == 3 && GetFullPathNameW(argv[2], MAX_PATH, full, NULL)) argv[2] = full;
    if (!vx_wcsicmp(argv[1], L"run") && argc > 2) { argv[2] = after_run(); argc = 3; }
    /* (another command may be ending) */
    for (i = 0; !StartServiceW(s, (DWORD)argc - 1, (const WCHAR **)argv + 1); i++) {
        if (GetLastError() != ERROR_SERVICE_ALREADY_RUNNING || i > 300) return failed(L"cannot start the service");
        Sleep(100);
    }
    do { Sleep(50); if (!QueryServiceStatus(s, &st)) return failed(L"cannot ask the service"); } while (st.dwCurrentState != SERVICE_STOPPED);
    beside(out, L"pcdesk.out");
    f = CreateFileW(out, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (f != INVALID_HANDLE_VALUE) {
        while (ReadFile(f, buf, sizeof(buf), &n, NULL) && n) WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), buf, n, &w, NULL);
        CloseHandle(f);
    }
    return st.dwWin32ExitCode == ERROR_SERVICE_SPECIFIC_ERROR ? (int)st.dwServiceSpecificExitCode : (int)st.dwWin32ExitCode;
}

int wmain(int argc, WCHAR **argv)
{
    static WCHAR name[] = SVC;
    SERVICE_TABLE_ENTRYW t[2] = { { name, service_main }, { NULL, NULL } };
    SC_HANDLE m, s;
    if (argc == 2 && !vx_wcsicmp(argv[1], L"/service")) return StartServiceCtrlDispatcherW(t) ? 0 : 1;
    if (argc > 2 && !vx_wcsicmp(argv[1], L"/do")) return do_it(argc - 2, argv + 2);
    if (argc < 2) { con_print(L"pcdesk shot|keys|type|click|move|windows|run|install|remove (see pcdesk.c)\r\n"); return 2; }
    m = OpenSCManagerW(NULL, NULL, !vx_wcsicmp(argv[1], L"install") ? SC_MANAGER_CREATE_SERVICE : SC_MANAGER_CONNECT);
    if (!m) return failed(L"no access to the services (administrator?)");
    if (!vx_wcsicmp(argv[1], L"install")) return install(m);
    if (!vx_wcsicmp(argv[1], L"remove")) {
        if (!(s = OpenServiceW(m, SVC, DELETE)) || !DeleteService(s)) return failed(L"cannot remove the service");
        con_print(L"removed\r\n");
        return 0;
    }
    return ask(m, argc, argv);
}
