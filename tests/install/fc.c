/* fc /b a b: 0 if the two files are the same, 1 if not (Wine's fc cannot
 * do /b). Only for tests under Wine. */
#include <windows.h>
static WCHAR *arg(WCHAR *p, WCHAR **out)
{
    while (*p == ' ') p++;
    if (*p == '"') { *out = ++p; while (*p && *p != '"') p++; }
    else { *out = p; while (*p && *p != ' ') p++; }
    if (*p) *p++ = 0;
    return p;
}
void mainCRTStartup(void)
{
    WCHAR *p = GetCommandLineW(), *a[4];
    HANDLE f[2];
    static BYTE x[65536], y[65536];
    DWORD n, m, i, r = 1;
    for (i = 0; i < 4; i++) p = arg(p, &a[i]);
    f[0] = CreateFileW(a[2], GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    f[1] = CreateFileW(a[3], GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (f[0] == INVALID_HANDLE_VALUE || f[1] == INVALID_HANDLE_VALUE) ExitProcess(2);
    for (;;) {
        if (!ReadFile(f[0], x, sizeof(x), &n, NULL) || !ReadFile(f[1], y, sizeof(y), &m, NULL) || n != m) break;
        for (i = 0; i < n && x[i] == y[i]; i++) ;
        if (i < n) break;
        if (!n) { r = 0; break; }
    }
    ExitProcess(r);
}
