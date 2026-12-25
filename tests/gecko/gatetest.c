/* gatetest.c - what a program is told when it asks for a Windows 10 build the way
 * Gecko does (mfbt/WindowsVersion.h), and which of Gecko's sandbox switches it
 * finds in its environment (tests/gecko/run.sh). One line:
 *   ver=<GetVersionEx> gates=<10240 14393 16299 17763 22000, one digit each>
 *   ten=<10.0, no build asked> old=<6.1 build 7601 or later> below=<build below 16299> off=<switches found> */
#include <windows.h>
static void out(const char *s) { DWORD w; WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, lstrlenA(s), &w, NULL); }
static void num(DWORD v) { char b[12]; int n = 11; b[11] = 0; do b[--n] = (char)('0' + v % 10); while (v /= 10); out(b + n); }

static BOOL ask(DWORD maj, DWORD min, DWORD build, DWORD type, BYTE cond)
{
    static const DWORD bits[5] = { VER_MAJORVERSION, VER_MINORVERSION, VER_BUILDNUMBER, VER_SERVICEPACKMAJOR, VER_SERVICEPACKMINOR };
    OSVERSIONINFOEXW v;
    DWORDLONG m = 0;
    int i;
    for (i = 0; i < (int)sizeof(v); i++) ((volatile char *)&v)[i] = 0;
    v.dwOSVersionInfoSize = sizeof(v);
    v.dwMajorVersion = maj; v.dwMinorVersion = min; v.dwBuildNumber = build;
    for (i = 0; i < 5; i++) if (type & bits[i]) m = VerSetConditionMask(m, bits[i], cond);
    return VerifyVersionInfoW(&v, type, m);
}

void mainCRTStartup(void)
{
    static const DWORD builds[] = { 10240, 14393, 16299, 17763, 22000 };
    static const WCHAR *const off[] = { L"MOZ_DISABLE_CONTENT_SANDBOX", L"MOZ_DISABLE_GPU_SANDBOX", L"MOZ_DISABLE_RDD_SANDBOX",
        L"MOZ_DISABLE_UTILITY_SANDBOX", L"MOZ_DISABLE_GMP_SANDBOX", L"MOZ_DISABLE_VR_SANDBOX", L"MOZ_DISABLE_SOCKET_PROCESS_SANDBOX" };
    const DWORD all = VER_MAJORVERSION | VER_MINORVERSION | VER_BUILDNUMBER | VER_SERVICEPACKMAJOR | VER_SERVICEPACKMINOR;
    OSVERSIONINFOW v;
    DWORD i, n = 0;
    v.dwOSVersionInfoSize = sizeof(v);
    GetVersionExW(&v);
    out("ver="); num(v.dwMajorVersion); out("."); num(v.dwMinorVersion); out("."); num(v.dwBuildNumber);
    out(" gates=");
    for (i = 0; i < 5; i++) out(ask(10, 0, builds[i], all, VER_GREATER_EQUAL) ? "1" : "0");
    out(ask(10, 0, 0, VER_MAJORVERSION | VER_MINORVERSION, VER_GREATER_EQUAL) ? " ten=1" : " ten=0");
    out(ask(6, 1, 7601, VER_MAJORVERSION | VER_MINORVERSION | VER_BUILDNUMBER, VER_GREATER_EQUAL) ? " old=1" : " old=0");
    out(ask(10, 0, 16299, all, VER_LESS) ? " below=1" : " below=0");
    for (i = 0; i < 7; i++) if (GetEnvironmentVariableW(off[i], NULL, 0)) n++;
    out(" off="); num(n); out("\n");
    ExitProcess(0);
}
