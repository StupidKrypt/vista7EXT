/* errtest - goes wrong in every way the automatic error reports must notice.
 *   errtest /av             writes to address 8
 *   errtest /so             endless recursion (stack overflow)
 *   errtest /trap           UD2, as compilers put where a program must not come
 *   errtest /cpp            a C++ std::runtime_error nothing catches
 *   errtest /exit:N         ends with code N
 *   errtest /early:N        asks for a function and a DLL nobody has, then ends with code N
 *   errtest /setup:N        writes a log, runs "cmd /c exit 9", shows a message box for
 *                           3 s, then ends with code N
 *   errtest /helper         starts a copy of itself from the Temp folder that crashes, ends with 5
 * Built windowed (errtest), as a console program (errcon), and without any
 * function Vista lacks (errnative: a setup that runs by itself). */
#include "../../src/common/vx.h"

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
    if ((w = FindWindowW(L"#32770", title))) PostMessageW(w, WM_COMMAND, IDOK, 0);
    return 0;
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
    if (option(L"/cpp")) cpp();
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
