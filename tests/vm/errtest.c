/* errtest - goes wrong in every way the automatic error reports must notice.
 *   errtest /av             writes to address 8
 *   errtest /so             endless recursion (stack overflow)
 *   errtest /trap           UD2, as compilers put where a program must not come
 *   errtest /fastfail       int 29h, "fail fast" (Windows 8 knows it, Vista and 7 do not)
 *   errtest /cpp            a C++ std::runtime_error nothing catches
 *   errtest /electron       crashes in one of VistaExt's own functions, and a handler of the program's ends it
 *                           before Windows is asked (as Electron programs have around their scripts)
 *   errtest /exit:N         ends with code N
 *   errtest /early:N        asks for a function and a DLL nobody has, then ends with code N
 *   errtest /setup:N        writes a log, runs "cmd /c exit 9", shows a message box for
 *                           3 s, then ends with code N
 *   errtest /helper         starts a copy of itself from the Temp folder that crashes, ends with 5
 *   errtest /delay          ends as the Visual C++ delay-load helper does without its DLL
 *   errtest /old            runs a copy of itself that has the times of 2020 (as from an archive)
 *   errtest /task:N         shows a task dialog for 3 s, then ends with code N
 * Built windowed (errtest), as a console program (errcon), and without any
 * function Vista lacks (errnative: a setup that runs by itself; errten: one that
 * has the sentence of a setup that wants Windows 10). */
#include "../../src/common/vx.h"

#ifdef VX_SAYS_TEN
__attribute__((used)) static const char g_says[] = "This test requires Windows 10 or later. It cannot continue.";
#endif

static int number(const WCHAR *s) { int v = 0; while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0'); return v; }
static const WCHAR *option(const WCHAR *name)
{
    const WCHAR *c = GetCommandLineW();
    SIZE_T n = vx_wcslen(name);
    for (; *c; c++) if (!vx_wcsnicmp(c, name, n)) return c + n;
    return NULL;
}

static int __attribute__((noinline)) deep(volatile char *p)
{
    volatile char b[900];
    b[0] = p ? p[0] : 1;
    return deep(b) + b[0];
}

/* what the compiler makes for "throw std::runtime_error("...")", by hand */
static void cpp(void)
{
    static struct {
        DWORD ti[4], cta[3], ct1[7], ct2[7];
        struct { void *vt, *spare; char name[32]; } t1, t2;
        struct { void *vt; const char *what; } obj;
    } x;
    static const char n1[] = ".?AVruntime_error@std@@", n2[] = ".?AVexception@std@@";
    ULONG_PTR a[4], base = 0;
    int i;
#ifdef _WIN64
    base = (ULONG_PTR)&x & ~0xFFFFull;
#endif
#define AT(p) ((DWORD)((ULONG_PTR)&(p) - base))
    for (i = 0; i < (int)sizeof(n1); i++) x.t1.name[i] = n1[i];
    for (i = 0; i < (int)sizeof(n2); i++) x.t2.name[i] = n2[i];
    x.ti[3] = AT(x.cta); x.cta[0] = 2; x.cta[1] = AT(x.ct1); x.cta[2] = AT(x.ct2);
    x.ct1[1] = AT(x.t1); x.ct2[1] = AT(x.t2);
    x.obj.what = "VistaExt test: the answer is missing";
    a[0] = 0x19930520; a[1] = (ULONG_PTR)&x.obj; a[2] = (ULONG_PTR)&x.ti; a[3] = base;
    RaiseException(0xE06D7363, EXCEPTION_NONCONTINUABLE, sizeof(void *) == 8 ? 4 : 3, a);
}

static LONG CALLBACK end_now(EXCEPTION_POINTERS *ep)
{
    if (ep->ExceptionRecord->ExceptionCode == 0xC0000005) TerminateProcess(GetCurrentProcess(), 0xC0000005);
    return EXCEPTION_CONTINUE_SEARCH;
}

static void electron(void)
{
    BOOL (WINAPI *f)(HANDLE, USHORT *, USHORT *) = (void *)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "IsWow64Process2");
    AddVectoredExceptionHandler(0, end_now);                /* the last one asked */
    if (f) f(GetCurrentProcess(), (USHORT *)8, NULL);
}

static void run(WCHAR *cmd)
{
    STARTUPINFOW si = { sizeof(si) };
    PROCESS_INFORMATION pi;
    if (!CreateProcessW(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) return;
    WaitForSingleObject(pi.hProcess, 40000);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
}

static DWORD WINAPI close_box(LPVOID title)
{
    HWND w;
    Sleep(3000);
    if ((w = FindWindowW(L"#32770", title))) PostMessageW(w, WM_CLOSE, 0, 0);
    return 0;
}

static DWORD WINAPI close_task(LPVOID title)
{
    HWND w;
    Sleep(3000);
    if ((w = FindWindowW(L"#32770", title))) PostMessageW(w, WM_USER + 102 /* TDM_CLICK_BUTTON */, IDOK, 0);
    return 0;
}

/* TaskDialog is in version 6 of comctl32.dll: asked for with shell32's manifest */
static void task(void)
{
    ACTCTXW a = { sizeof(a) };
    WCHAR sh[MAX_PATH];
    ULONG_PTR ck;
    HANDLE h, t;
    HRESULT (WINAPI *td)(HWND, HINSTANCE, const WCHAR *, const WCHAR *, const WCHAR *, int, const WCHAR *, int *);
    int b;
    GetSystemDirectoryW(sh, MAX_PATH);
    lstrcatW(sh, L"\\shell32.dll");
    a.lpSource = sh;
    a.lpResourceName = (const WCHAR *)124;
    a.dwFlags = ACTCTX_FLAG_RESOURCE_NAME_VALID;
    if ((h = CreateActCtxW(&a)) == INVALID_HANDLE_VALUE || !ActivateActCtx(h, &ck)) return;
    td = (void *)GetProcAddress(LoadLibraryW(L"comctl32.dll"), "TaskDialog");
    if (!td) return;
    if ((t = CreateThread(NULL, 0, close_task, (LPVOID)L"VistaExt task test", 0, NULL))) CloseHandle(t);
    td(NULL, NULL, L"VistaExt task test", L"The main words", L"The smaller words say why.", 1, NULL, &b);
}

static int body(void)
{
    const WCHAR *o;
    WCHAR p[MAX_PATH], me[MAX_PATH], cmd[MAX_PATH * 2];
    DWORD n;
#ifndef VX_NATIVE_SETUP
    volatile LONG v = 0;
    LONG zero = 0;
    WaitOnAddress(&v, &zero, sizeof(zero), 500);           /* needs VistaExt */
#endif
    if (option(L"/av")) *(volatile int *)8 = 1;
    if (option(L"/so")) return deep(NULL);
    if (option(L"/trap")) __asm__ volatile("ud2");
    if (option(L"/fastfail")) __asm__ volatile("int $0x29" : : "c"(7));
    if (option(L"/cpp")) cpp();
    if (option(L"/electron")) electron();
    if ((o = option(L"/exit:"))) return number(o);
    if ((o = option(L"/early:"))) {
        GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "NoSuchFunctionVx");
        LoadLibraryW(L"nosuchvx.dll");
        return number(o);
    }
    if ((o = option(L"/setup:"))) {
        static const char log[] = "VistaExt test setup: the reason is here\r\n";
        HANDLE f, t;
        GetTempPathW(MAX_PATH, p);
        lstrcatW(p, L"vxerrsetup.log");
        f = CreateFileW(p, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
        if (f != INVALID_HANDLE_VALUE) { WriteFile(f, log, sizeof(log) - 1, &n, NULL); CloseHandle(f); }
        lstrcpyW(cmd, L"cmd.exe /c exit 9");
        run(cmd);
        if ((t = CreateThread(NULL, 0, close_box, (LPVOID)L"VistaExt test setup", 0, NULL))) CloseHandle(t);
        MessageBoxW(NULL, L"This setup needs the update KB1234567.", L"VistaExt test setup", MB_OK | MB_ICONERROR);
        return number(o);
    }
    if (option(L"/delay")) RaiseException(0xC06D007E, 0, 0, NULL);
    if ((o = option(L"/task:"))) { task(); return number(o); }
    if (option(L"/old")) {
        FILETIME ft = { 0, 0x01D5C000 };                    /* around New Year 2020 */
        HANDLE f;
        GetModuleFileNameW(NULL, me, MAX_PATH);
        GetTempPathW(MAX_PATH, p);
        lstrcatW(p, L"vxerrold.exe");
        CopyFileW(me, p, FALSE);
        f = CreateFileW(p, FILE_WRITE_ATTRIBUTES, 0, NULL, OPEN_EXISTING, 0, NULL);
        SetFileTime(f, &ft, &ft, &ft);
        CloseHandle(f);
        wsprintfW(cmd, L"\"%s\" /exit:0", p);
        run(cmd);
        return 0;
    }
    if (option(L"/helper")) {
        GetModuleFileNameW(NULL, me, MAX_PATH);
        GetTempPathW(MAX_PATH, p);
        lstrcatW(p, L"vxerrhelper.exe");
        CopyFileW(me, p, FALSE);
        wsprintfW(cmd, L"\"%s\" /av", p);
        run(cmd);
        return 5;
    }
    return 0;
}

void WinMainCRTStartup(void) { ExitProcess((UINT)body()); }
void mainCRTStartup(void) { ExitProcess((UINT)body()); }
