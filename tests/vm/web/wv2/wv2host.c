/* wv2host.exe [/user] <data folder> <url>   (/user: starts itself again without an
 * administrator's rights, as Explorer starts programs with UAC on): a window with a WebView2 in it, as programs make one:
 * WebView2Loader.dll (Microsoft's, beside this program) finds the runtime, starts it, and
 * the page's title becomes the window's (the case looks for the test page's in vmui list).
 * The interfaces are written out by their order (WebView2.h's), only what is called has a type. */
#define COBJMACROS
#include <windows.h>
#include <winsafer.h>
WINADVAPI BOOL WINAPI SaferComputeTokenFromLevel(SAFER_LEVEL_HANDLE, HANDLE, HANDLE *, DWORD, void *);

typedef void *PP;
typedef struct { const PP *v; } Obj;
#define CALL(o, n, t) ((t)((Obj *)(o))->v[n])
typedef HRESULT (WINAPI *Create_t)(LPCWSTR, LPCWSTR, void *, void *);

static HWND g_wnd;
static void *g_ctl, *g_web;
static WCHAR g_url[1024];

static void put(const char *f, ...)
{
    char b[1025];                                          /* (wvsprintfA writes at most 1024) */
    DWORD n;
    va_list a;
    va_start(a, f); n = wvsprintfA(b, f, a); va_end(a);
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), b, n, &n, NULL);
}
static void say(const char *what, HRESULT hr) { put("%s: 0x%08lX\r\n", what, hr); }

static HRESULT WINAPI h_qi(void *me, REFIID iid, void **out) { (void)iid; *out = me; return S_OK; }
static ULONG WINAPI h_ref(void *me) { (void)me; return 1; }

static void fit(void)
{
    RECT r;
    if (g_ctl && GetClientRect(g_wnd, &r)) CALL(g_ctl, 6, HRESULT (WINAPI *)(void *, RECT))(g_ctl, r);
}
static HRESULT WINAPI on_title(void *me, void *web, void *args)
{
    WCHAR *t = NULL;
    (void)me; (void)args;
    if (CALL(web, 48, HRESULT (WINAPI *)(void *, WCHAR **))(web, &t) == S_OK && t) { SetWindowTextW(g_wnd, t); CoTaskMemFree(t); }
    return S_OK;
}
static const PP title_v[] = { h_qi, h_ref, h_ref, on_title };
static Obj title_h = { title_v };

static HRESULT WINAPI on_failed(void *me, void *web, void *args)
{
    int kind = -1;
    (void)me; (void)web;
    CALL(args, 3, HRESULT (WINAPI *)(void *, int *))(args, &kind);
    say("a process of the runtime ended, kind", kind);
    return S_OK;
}
static const PP failed_v[] = { h_qi, h_ref, h_ref, on_failed };
static Obj failed_h = { failed_v };

static HRESULT WINAPI on_ctl(void *me, HRESULT hr, void *ctl)
{
    INT64 token;
    (void)me;
    say("controller", hr);
    if (FAILED(hr) || !ctl) { SetWindowTextW(g_wnd, L"VXWEB BAD: no controller"); return S_OK; }
    g_ctl = ctl; CALL(ctl, 1, ULONG (WINAPI *)(void *))(ctl);
    say("web view", CALL(ctl, 25, HRESULT (WINAPI *)(void *, void **))(ctl, &g_web));
    fit();
    say("title event", CALL(g_web, 46, HRESULT (WINAPI *)(void *, void *, INT64 *))(g_web, &title_h, &token));
    say("process event", CALL(g_web, 25, HRESULT (WINAPI *)(void *, void *, INT64 *))(g_web, &failed_h, &token));
    say("navigate", CALL(g_web, 5, HRESULT (WINAPI *)(void *, LPCWSTR))(g_web, g_url));
    return S_OK;
}
static const PP ctl_v[] = { h_qi, h_ref, h_ref, on_ctl };
static Obj ctl_h = { ctl_v };

static HRESULT WINAPI on_env(void *me, HRESULT hr, void *env)
{
    (void)me;
    say("environment", hr);
    if (FAILED(hr) || !env) { SetWindowTextW(g_wnd, L"VXWEB BAD: no environment"); return S_OK; }
    say("make controller", CALL(env, 3, HRESULT (WINAPI *)(void *, HWND, void *))(env, g_wnd, &ctl_h));
    return S_OK;
}
static const PP env_v[] = { h_qi, h_ref, h_ref, on_env };
static Obj env_h = { env_v };

static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM b)
{
    if (m == WM_SIZE) fit();
    if (m == WM_DESTROY) PostQuitMessage(0);
    return DefWindowProcW(w, m, a, b);
}

static void as_user(void)
{
    static WCHAR line[2048];
    static STARTUPINFOW si;
    SID_IDENTIFIER_AUTHORITY label = { SECURITY_MANDATORY_LABEL_AUTHORITY };
    TOKEN_MANDATORY_LABEL tl;
    TOKEN_ELEVATION e = { 1 };
    PROCESS_INFORMATION pi;
    SAFER_LEVEL_HANDLE lv;
    HANDLE t;
    DWORD n, code = 1;
    WCHAR *u;
    lstrcpynW(line, GetCommandLineW(), 2048);
    for (u = line; *u && !(u[0] == '/' && u[1] == 'u' && u[2] == 's' && u[3] == 'e' && u[4] == 'r'); u++) ;
    for (n = 0; *u && n < 5; n++) u[n] = ' ';
    if (!SaferCreateLevel(SAFER_SCOPEID_USER, SAFER_LEVELID_NORMALUSER, SAFER_LEVEL_OPEN, &lv, NULL) ||
        !SaferComputeTokenFromLevel(lv, NULL, &t, 0, NULL) ||
        !AllocateAndInitializeSid(&label, 1, SECURITY_MANDATORY_MEDIUM_RID, 0, 0, 0, 0, 0, 0, 0, &tl.Label.Sid)) { say("user token", GetLastError()); ExitProcess(3); }
    tl.Label.Attributes = SE_GROUP_INTEGRITY;
    if (!SetTokenInformation(t, TokenIntegrityLevel, &tl, sizeof(tl) + GetLengthSid(tl.Label.Sid))) { say("integrity", GetLastError()); ExitProcess(3); }
    GetTokenInformation(t, TokenElevation, &e, sizeof(e), &n);
    put("as a normal user (elevated: %lu)\r\n", e.TokenIsElevated);
    si.cb = sizeof(si); si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE); si.hStdOutput = si.hStdError = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!CreateProcessAsUserW(t, NULL, line, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi)) { say("start", GetLastError()); ExitProcess(3); }
    WaitForSingleObject(pi.hProcess, INFINITE); GetExitCodeProcess(pi.hProcess, &code);
    ExitProcess(code);
}

void mainCRTStartup(void)
{
    static WNDCLASSW c;
    WCHAR *data, v[1024];
    HMODULE l;
    Create_t create;
    HRESULT hr;
    MSG msg;
    int argc;
    WCHAR **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argc > 1 && !lstrcmpW(argv[1], L"/user")) as_user();
    if (argc < 3) { put("wv2host <data folder> <url>\r\n"); ExitProcess(2); }
    data = argv[1]; lstrcpynW(g_url, argv[2], 1024);
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    if (GetEnvironmentVariableW(L"WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS", v, 1024)) put("arguments: %ls\r\n", v);
    if (GetEnvironmentVariableW(L"WEBVIEW2_BROWSER_EXECUTABLE_FOLDER", v, 1024)) put("runtime: %ls\r\n", v);
    c.lpfnWndProc = proc; c.hInstance = GetModuleHandleW(NULL); c.lpszClassName = L"wv2host";
    c.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1); c.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    RegisterClassW(&c);
    g_wnd = CreateWindowW(L"wv2host", L"wv2host starting", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 20, 20, 1100, 700, NULL, NULL, c.hInstance, NULL);
    if (!(l = LoadLibraryW(L"WebView2Loader.dll")) || !(create = (Create_t)(void *)GetProcAddress(l, "CreateCoreWebView2EnvironmentWithOptions"))) {
        say("WebView2Loader.dll", HRESULT_FROM_WIN32(GetLastError()));
        SetWindowTextW(g_wnd, L"VXWEB BAD: no loader");
    } else if (FAILED(hr = create(NULL, data, NULL, &env_h))) {
        say("make environment", hr);
        SetWindowTextW(g_wnd, L"VXWEB BAD: no runtime");
    }
    while (GetMessageW(&msg, NULL, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    ExitProcess(0);
}
