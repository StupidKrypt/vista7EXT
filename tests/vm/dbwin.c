/* dbwin.exe <file> [seconds]: writes down what programs say with
 * OutputDebugString (VistaExt's traces: VX_TRACE=1), without being their
 * debugger: it reads the mailbox Windows has for this (a section DBWIN_BUFFER and
 * two events), as DebugView does. Of this session, and of session 0 (services).
 * Each line: time, process id, program, text. 0 = ended by itself after the time. */
#include "../../src/common/vx.h"
#include "../../src/common/console.h"
#include <sddl.h>

static HANDLE g_out;
static CRITICAL_SECTION g_cs;

typedef struct { const WCHAR *prefix; HANDLE ready, data; BYTE *buf; } box;

static void line(DWORD pid, const char *text)
{
    static DWORD lastpid;
    static WCHAR lastname[80];
    char b[4600];
    WCHAR path[MAX_PATH];
    SYSTEMTIME t;
    DWORD n = MAX_PATH, k;
    if (pid != lastpid || !lastname[0]) {
        HANDLE p = OpenProcess(0x1000 /* PROCESS_QUERY_LIMITED_INFORMATION */, FALSE, pid);
        const WCHAR *base = path;
        path[0] = '?'; path[1] = 0;
        if (p && QueryFullProcessImageNameW(p, 0, path, &n)) for (k = 0; path[k]; k++) if (path[k] == '\\') base = path + k + 1;
        if (p) CloseHandle(p);
        vx_wcscpyn(lastname, base, 80);
        lastpid = pid;
    }
    GetLocalTime(&t);
    k = (DWORD)vx_wsprintfA(b, "%02u:%02u:%02u.%03u %5u ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, pid);
    k += (DWORD)WideCharToMultiByte(CP_UTF8, 0, lastname, -1, b + k, 100, NULL, NULL) - 1;
    b[k++] = ':'; b[k++] = ' ';
    while (*text && k < sizeof(b) - 3) { char c = *text++; if (c == '\r') continue; if (c == '\n') { if (!*text) break; c = '|'; } b[k++] = c; }
    b[k++] = '\r'; b[k++] = '\n';
    WriteFile(g_out, b, k, &n, NULL);
}

static BOOL make(box *b, const WCHAR *prefix, SECURITY_ATTRIBUTES *sa)
{
    WCHAR n[64];
    HANDLE sec;
    b->prefix = prefix;
    vx_wcscpyn(n, prefix, 64); vx_wcscatn(n, L"DBWIN_BUFFER_READY", 64);
    b->ready = CreateEventW(sa, FALSE, FALSE, n);
    vx_wcscpyn(n, prefix, 64); vx_wcscatn(n, L"DBWIN_DATA_READY", 64);
    b->data = CreateEventW(sa, FALSE, FALSE, n);
    vx_wcscpyn(n, prefix, 64); vx_wcscatn(n, L"DBWIN_BUFFER", 64);
    sec = CreateFileMappingW(INVALID_HANDLE_VALUE, sa, PAGE_READWRITE, 0, 4096, n);
    b->buf = sec ? MapViewOfFile(sec, FILE_MAP_READ, 0, 0, 4096) : NULL;
    return b->ready && b->data && b->buf;
}

static DWORD WINAPI reader(void *arg)
{
    box *b = arg;
    for (;;) {
        SetEvent(b->ready);
        if (WaitForSingleObject(b->data, INFINITE) != WAIT_OBJECT_0) return 1;
        EnterCriticalSection(&g_cs);
        line(*(DWORD *)b->buf, (const char *)b->buf + 4);
        LeaveCriticalSection(&g_cs);
    }
}

int wmain(int argc, WCHAR **argv)
{
    static box mine, zero;
    SECURITY_ATTRIBUTES sa = { sizeof(sa) };
    int sec = 0;
    const WCHAR *p;
    if (argc < 2) { con_write(L"usage: dbwin <file> [seconds]\r\n"); return 2; }
    for (p = argc > 2 ? argv[2] : L"0"; *p >= '0' && *p <= '9'; p++) sec = sec * 10 + *p - '0';
    InitializeCriticalSection(&g_cs);
    g_out = CreateFileW(argv[1], FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_ALWAYS, 0, NULL);
    if (g_out == INVALID_HANDLE_VALUE) { con_print(L"cannot write %s (%u)\r\n", argv[1], GetLastError()); return 1; }
    /* everybody, also programs of low integrity and with a restricted token (sandboxes) */
    ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:(A;;GA;;;WD)(A;;GA;;;RC)S:(ML;;NW;;;LW)", SDDL_REVISION_1, &sa.lpSecurityDescriptor, NULL);
    if (!make(&mine, L"", &sa)) { con_print(L"another program reads the debug output (%u)\r\n", GetLastError()); return 1; }
    CloseHandle(CreateThread(NULL, 0, reader, &mine, 0, NULL));
    if (make(&zero, L"Global\\", &sa)) CloseHandle(CreateThread(NULL, 0, reader, &zero, 0, NULL));
    else con_print(L"session 0's output is not read (%u)\r\n", GetLastError());
    Sleep(sec ? (DWORD)sec * 1000 : INFINITE);
    return 0;
}
