/* private.c - see private.h. */
#include "vx.h"
#include "private.h"
#include "secrets.h"

#define MAX_NAMES 200
#define MAX_TEXT (16u * 1024 * 1024)
static WCHAR g_names[MAX_NAMES][64];
static const WCHAR *g_list[MAX_NAMES];
static volatile LONG g_n;              /* (grows only, after the name is written: read without a lock) */

/* words that say nothing about anybody, and stand in every report */
static BOOL common_word(const WCHAR *s)
{
    static const WCHAR *const w[] = { L"user", L"users", L"admin", L"administrator", L"guest", L"owner", L"public", L"default", L"home", L"test",
                                      L"desktop", L"laptop", L"windows", L"system", L"program", L"programs", L"microsoft", L"service", L"network",
                                      L"steam", L"games", L"vista", L"file", L"error", L"setup", L"told", L"with", L"this", L"what", L"process" };
    UINT i;
    if (vx_wcslen(s) < 3) return TRUE;
    for (i = 0; i < sizeof(w) / sizeof(w[0]); i++) if (!vx_wcsicmp(s, w[i])) return TRUE;
    return FALSE;
}

static void name_add(const WCHAR *s)
{
    LONG i;
    if (g_n == MAX_NAMES || common_word(s) || vx_wcslen(s) > 63) return;
    for (i = 0; i < g_n; i++) if (!vx_wcsicmp(g_names[i], s)) return;
    vx_wcscpyn(g_names[g_n], s, 64);
    g_list[g_n] = g_names[g_n];
    InterlockedIncrement(&g_n);
}

/* the PC, who is signed in, and everybody with a profile here */
static void names_read(void)
{
    static const WCHAR list[] = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\ProfileList";
    WCHAR b[MAX_PATH], sid[200];
    DWORD n = MAX_PATH, i, type;
    HKEY k, u;
    if (GetComputerNameW(b, &n)) name_add(b);
    n = MAX_PATH;
    if (GetUserNameW(b, &n)) name_add(b);
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, list, 0, KEY_READ | KEY_WOW64_64KEY, &k)) return;
    for (i = 0; n = 200, !RegEnumKeyExW(k, i, sid, &n, NULL, NULL, NULL, NULL); i++) {
        const WCHAR *s, *base = b;
        if (vx_wcsnicmp(sid, L"S-1-5-21-", 9) || RegOpenKeyExW(k, sid, 0, KEY_QUERY_VALUE, &u)) continue;
        n = sizeof(b) - sizeof(WCHAR);
        if (!RegQueryValueExW(u, L"ProfileImagePath", NULL, &type, (BYTE *)b, &n) && (type == REG_SZ || type == REG_EXPAND_SZ)) {
            b[n / sizeof(WCHAR)] = 0;
            for (s = b; *s; s++) if (*s == '\\') base = s + 1;
            name_add(base);
        }
        RegCloseKey(u);
    }
    RegCloseKey(k);
}

static BOOL CALLBACK names_init(PINIT_ONCE once, PVOID unused, PVOID *ctx) { names_read(); return TRUE; }

void vx_private_again(void)
{
    static SRWLOCK one = SRWLOCK_INIT;
    vx_private((WCHAR[]){ 0 });             /* (the first time, if that is now) */
    AcquireSRWLockExclusive(&one);
    names_read();
    ReleaseSRWLockExclusive(&one);
}

void vx_private(WCHAR *t)
{
    static INIT_ONCE once = INIT_ONCE_STATIC_INIT;
    InitOnceExecuteOnce(&once, names_init, NULL, NULL);
    vx_mask_private(t, g_list, (int)g_n);
}

WCHAR *vx_private_copy(const WCHAR *t)
{
    SIZE_T n = (vx_wcslen(t) + 1) * sizeof(WCHAR);
    WCHAR *c = HeapAlloc(GetProcessHeap(), 0, n);
    if (c) { vx_memcpy(c, t, n); vx_private(c); }
    return c;
}

int vx_private_file(const WCHAR *path)
{
    BY_HANDLE_FILE_INFORMATION fi;
    HANDLE f = CreateFileW(path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    BYTE *b = NULL, *o = NULL;
    WCHAR *w = NULL, *was;
    DWORD size, got = 0, i, put;
    UINT cp = CP_UTF8;
    int n = 0, m, r = -1;
    if (f == INVALID_HANDLE_VALUE) return -1;
    if (!GetFileInformationByHandle(f, &fi) || fi.nNumberOfLinks != 1 || (fi.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) ||
        fi.nFileSizeHigh || fi.nFileSizeLow > MAX_TEXT) goto done;
    if (!(size = fi.nFileSizeLow)) { r = 0; goto done; }
    if (!(b = HeapAlloc(GetProcessHeap(), 0, size)) || !ReadFile(f, b, size, &got, NULL) || got != size) goto done;
    if (size >= 2 && b[0] == 0xFF && b[1] == 0xFE) { cp = 1200; n = (int)(size / sizeof(WCHAR)); }
    else {
        DWORD low = 0, high = 0;                                           /* zero bytes in even and in odd places */
        for (i = 0; i < size; i++) if (!b[i]) { if (i & 1) high++; else low++; }
        if (!low && high && !(size & 1) && high >= size / 4) { cp = 1200; n = (int)(size / sizeof(WCHAR)); }     /* UTF-16 without its mark */
        else if (low || high) goto done;                                   /* not a text, or one cut by a power loss: what is in it is not known */
        else if (!(n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (char *)b, (int)size, NULL, 0)))
            n = MultiByteToWideChar(cp = CP_ACP, 0, (char *)b, (int)size, NULL, 0);
    }
    if (n <= 0 || !(w = HeapAlloc(GetProcessHeap(), 0, ((SIZE_T)n + 1) * 2 * sizeof(WCHAR)))) goto done;
    if (cp == 1200) vx_memcpy(w, b, (SIZE_T)n * sizeof(WCHAR));
    else if (MultiByteToWideChar(cp, 0, (char *)b, (int)size, w, n) != n) goto done;
    w[n] = 0;
    for (m = 0; m < n; m++) if (!w[m]) goto done;
    was = w + n + 1;
    vx_memcpy(was, w, ((SIZE_T)n + 1) * sizeof(WCHAR));
    vx_private(w);
    if (!vx_wcscmp(was, w)) { r = 0; goto done; }
    if (cp == 1200) { o = b; m = (int)(vx_wcslen(w) * sizeof(WCHAR)); vx_memcpy(o, w, (SIZE_T)m); }
    else {
        o = b;                                                             /* (never longer than it was) */
        if (!(m = WideCharToMultiByte(cp, 0, w, (int)vx_wcslen(w), (char *)o, (int)size, NULL, NULL))) goto done;
    }
    if (SetFilePointer(f, 0, NULL, FILE_BEGIN) == 0 && WriteFile(f, o, (DWORD)m, &put, NULL) && put == (DWORD)m && SetEndOfFile(f)) {
        SetFileTime(f, NULL, NULL, &fi.ftLastWriteTime);
        r = 1;
    }
done:
    if (w) HeapFree(GetProcessHeap(), 0, w);
    if (b) HeapFree(GetProcessHeap(), 0, b);
    CloseHandle(f);
    return r;
}

static BOOL text_name(const WCHAR *s)
{
    static const WCHAR *const ext[] = { L".txt", L".log", L".csv", L".old", L".json", L".xml", L".ini", L".reg", L".wer", L".nfo" };
    UINT i;
    for (i = 0; i < sizeof(ext) / sizeof(ext[0]); i++) if (vx_ends(s, s + vx_wcslen(s), ext[i])) return TRUE;
    return FALSE;
}

static int folder(const WCHAR *dir, int depth, int *failed)
{
    WIN32_FIND_DATAW fd;
    WCHAR *p = HeapAlloc(GetProcessHeap(), 0, 600 * sizeof(WCHAR));
    HANDLE h = INVALID_HANDLE_VALUE;
    int n = 0, r;
    SIZE_T at = vx_wcslen(dir);
    if (p && at < 330) {
        vx_wcscpyn(p, dir, 600);
        vx_wcscatn(p, L"\\*", 600);
        h = FindFirstFileW(p, &fd);
    }
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) || !vx_wcscmp(fd.cFileName, L".") || !vx_wcscmp(fd.cFileName, L"..")) continue;
            vx_wcscpyn(p + at + 1, fd.cFileName, 600 - at - 1);
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) { if (depth) n += folder(p, depth - 1, failed); continue; }
            if (!text_name(fd.cFileName)) continue;
            if ((r = vx_private_file(p)) > 0) n++;
            else if (r < 0) (*failed)++;
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    } else (*failed)++;
    if (p) HeapFree(GetProcessHeap(), 0, p);
    return n;
}

int vx_private_folder(const WCHAR *dir, int *failed) { *failed = 0; return folder(dir, 8, failed); }
