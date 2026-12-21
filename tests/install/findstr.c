/* findstr, the part install.cmd and uninstall.cmd use, for tests under Wine
 * (Wine's findstr ignores /x and cannot find a /c: string with backslashes,
 * so every update there takes every file for one an earlier version left):
 *   findstr [/i] [/x] [/m] [/l] /c:"text" [file]
 * 0 if found (prints the line, or the file's name with /m), 1 if not. */
#include <windows.h>

static WCHAR *token(WCHAR *p, WCHAR *out, int room)
{
    int n = 0, q = 0;
    while (*p == ' ' || *p == '\t') p++;
    for (; *p && (q || (*p != ' ' && *p != '\t')); p++) {
        if (*p == '"') { q = !q; continue; }
        if (n < room - 1) out[n++] = *p;
    }
    out[n] = 0;
    return n || *p ? p : NULL;
}

static char low(char c, BOOL i) { return i && c >= 'A' && c <= 'Z' ? c + 32 : c; }

static BOOL same(const char *a, const char *b, DWORD n, BOOL i)
{
    DWORD k;
    for (k = 0; k < n; k++) if (low(a[k], i) != low(b[k], i)) return FALSE;
    return TRUE;
}

void mainCRTStartup(void)
{
    WCHAR *p = GetCommandLineW(), t[1024], file[1024];
    char want[1024];
    BOOL ci = FALSE, whole = FALSE, names = FALSE, found = FALSE;
    DWORD wl = 0, size = 0, got, i, start;
    HANDLE f, out = GetStdHandle(STD_OUTPUT_HANDLE);
    static char d[64 << 20];
    file[0] = 0;
    p = token(p, t, 1024);                                  /* the program */
    while (p && (p = token(p, t, 1024)) && t[0]) {
        if (t[0] == '/' && (t[1] == 'c' || t[1] == 'C') && t[2] == ':')
            wl = WideCharToMultiByte(CP_ACP, 0, t + 3, -1, want, sizeof(want), NULL, NULL) - 1;
        else if (t[0] == '/' && (t[1] | 32) == 'i') ci = TRUE;
        else if (t[0] == '/' && (t[1] | 32) == 'x') whole = TRUE;
        else if (t[0] == '/' && (t[1] | 32) == 'm') names = TRUE;
        else if (t[0] != '/') lstrcpyW(file, t);
    }
    f = file[0] ? CreateFileW(file, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL)
                : GetStdHandle(STD_INPUT_HANDLE);
    if (f == INVALID_HANDLE_VALUE || !wl) ExitProcess(2);
    while (size < sizeof(d) && ReadFile(f, d + size, sizeof(d) - size, &got, NULL) && got) size += got;
    for (start = 0; start < size && !(found && names); start = i + 1) {
        DWORD end, k;
        for (i = start; i < size && d[i] != '\n'; i++) ;
        end = i > start && d[i - 1] == '\r' ? i - 1 : i;
        if (whole) {
            if (end - start != wl || !same(d + start, want, wl, ci)) continue;
        } else {
            for (k = start; k + wl <= end && !same(d + k, want, wl, ci); k++) ;
            if (k + wl > end) continue;
        }
        found = TRUE;
        if (!names) { WriteFile(out, d + start, i - start, &got, NULL); WriteFile(out, "\n", 1, &got, NULL); }
    }
    if (found && names) {
        char n[1024];
        DWORD l = WideCharToMultiByte(CP_ACP, 0, file, -1, n, sizeof(n), NULL, NULL);
        if (l) { WriteFile(out, n, l - 1, &got, NULL); WriteFile(out, "\r\n", 2, &got, NULL); }
    }
    ExitProcess(found ? 0 : 1);
}
