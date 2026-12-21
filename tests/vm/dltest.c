/* dltest <https address> [megabytes]: downloads with WinINet the way many
 * setups do (Spotify's: InternetOpenA, InternetOpenUrlA, InternetReadFile)
 * and says at which step it failed. (nettest.c only asks for a page's
 * header, with WinHTTP too.) For the runs with real programs
 * (tests/vm/apps.cmd, "net"), which have a network. */
#include "../../src/common/vx.h"
#include <wininet.h>
#include <shellapi.h>
#ifndef INTERNET_OPTION_SECURE_PROTOCOLS
#define INTERNET_OPTION_SECURE_PROTOCOLS 31
#endif

static void say(const WCHAR *fmt, ...)
{
    WCHAR w[1024];
    char a[1024];
    DWORD n;
    va_list ap;
    __builtin_va_start(ap, fmt);
    wvsprintfW(w, fmt, ap);
    __builtin_va_end(ap);
    n = (DWORD)WideCharToMultiByte(CP_ACP, 0, w, -1, a, sizeof(a), NULL, NULL);
    if (n) WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), a, n - 1, &n, NULL);
}

static int wininet(const WCHAR *url, DWORD want)
{
    static BYTE buf[0x4000];
    DWORD status = 0, size = 0, n = sizeof(DWORD), got, all = 0, t = GetTickCount(), prot = 0;
    HINTERNET s = InternetOpenW(L"dltest", INTERNET_OPEN_TYPE_PRECONFIG, NULL, NULL, 0), u;
    if (!s) { say(L"WinINet: InternetOpen failed, error %u\r\n", GetLastError()); return 1; }
    InternetQueryOptionW(s, INTERNET_OPTION_SECURE_PROTOCOLS, &prot, &n);
    say(L"WinINet: secure protocols 0x%X\r\n", prot);
    if (!(u = InternetOpenUrlW(s, url, NULL, 0, INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_UI, 0))) {
        say(L"WinINet: InternetOpenUrl failed, error %u after %u ms\r\n", GetLastError(), GetTickCount() - t);
        return 2;
    }
    n = sizeof(size);
    HttpQueryInfoW(u, HTTP_QUERY_FLAG_NUMBER | HTTP_QUERY_CONTENT_LENGTH, &size, &n, NULL);
    n = sizeof(status);
    HttpQueryInfoW(u, HTTP_QUERY_FLAG_NUMBER | HTTP_QUERY_STATUS_CODE, &status, &n, NULL);
    say(L"WinINet: status %u, %u bytes\r\n", status, size);
    while (InternetReadFile(u, buf, sizeof(buf), &got)) {
        all += got;
        if (!got || all >= want) { say(L"WinINet: ok, %u bytes in %u ms\r\n", all, GetTickCount() - t); return 0; }
    }
    say(L"WinINet: InternetReadFile failed after %u bytes, error %u\r\n", all, GetLastError());
    return 3;
}

void mainCRTStartup(void)
{
    int argc, r;
    WCHAR **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    DWORD want = 0;
    const WCHAR *p;
    OSVERSIONINFOW v = { sizeof(v) };
    if (argc < 2) ExitProcess(99);
    if (argc > 2) for (p = argv[2]; *p; p++) want = want * 10 + (*p - '0');
    GetVersionExW(&v);
    say(L"dltest: told Windows %u.%u.%u\r\n", v.dwMajorVersion, v.dwMinorVersion, v.dwBuildNumber);
    r = wininet(argv[1], want << 20);
    ExitProcess((UINT)r);
}
