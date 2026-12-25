/* inetget.exe <url> <times> [bytes per read]: downloads with WinINet, as many setups do (Spotify's),
 * and says how each download ended: bytes, seconds, error. It imports a function of Windows 8, so
 * VistaExt runs it on Vista and 7. The data is counted and hashed (FNV-1a), not kept. */
#include <windows.h>
#include <wininet.h>
WINBASEAPI void WINAPI GetSystemTimePreciseAsFileTime(LPFILETIME);
static void put(const char *f, ...)
{
    char b[600]; DWORD n; va_list a;
    va_start(a, f); n = wvsprintfA(b, f, a); va_end(a);
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), b, n, &n, NULL);
}
static DWORD num(const WCHAR *s) { DWORD n = 0; while (*s >= '0' && *s <= '9') n = n * 10 + *s++ - '0'; return n; }
void mainCRTStartup(void)
{
    static BYTE buf[1 << 20];
    int argc; WCHAR **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    DWORD times, i, chunk, bad = 0; FILETIME ft;
    HINTERNET s;
    GetSystemTimePreciseAsFileTime(&ft);
    if (argc < 3) ExitProcess(2);
    times = num(argv[2]); chunk = argc > 3 ? num(argv[3]) : 65536;
    s = InternetOpenW(L"Mozilla/5.0", INTERNET_OPEN_TYPE_PRECONFIG, NULL, NULL, 0);
    for (i = 1; i <= times; i++) {
        DWORD t = GetTickCount(), total = 0, n, e = 0, h = 2166136261u, len = 0, cb = sizeof(len), k, idx = 0;
        const char *where = "done";
        HINTERNET u = InternetOpenUrlW(s, argv[1], NULL, 0, INTERNET_FLAG_NO_CACHE_WRITE | INTERNET_FLAG_RELOAD, 0);
        if (!u) { e = GetLastError(); where = "open"; }
        else {
            HttpQueryInfoW(u, HTTP_QUERY_CONTENT_LENGTH | HTTP_QUERY_FLAG_NUMBER, &len, &cb, &idx);
            for (;;) {
                if (!InternetReadFile(u, buf, chunk, &n)) { e = GetLastError(); where = "read"; break; }
                if (!n) break;
                for (k = 0; k < n; k++) h = (h ^ buf[k]) * 16777619u;
                total += n;
            }
            InternetCloseHandle(u);
        }
        if (e || (len && total != len)) bad++;
        put("%lu: %s, error %lu, %lu of %lu bytes, %lu ms, hash %08lx\r\n", i, where, e, total, len, GetTickCount() - t, h);
    }
    put("downloads: %lu, not complete: %lu\r\n", times, bad);
    ExitProcess(bad ? 1 : 0);
}
