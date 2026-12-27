/* log.c - VistaExt.log and the diagnostics folder's decisions.log. */
#include "vxauto_int.h"
#include "../common/private.h"
#include <stdarg.h>

static CRITICAL_SECTION g_logcs;
WCHAR g_logpath[MAX_PATH];                    /* "": no log (vxauto /remove, which deletes it): nothing is written */

/* dir: VistaExt's folder in ProgramData */
void log_init(const WCHAR *dir)
{
    InitializeCriticalSection(&g_logcs);
    vx_wcscpyn(g_logpath, dir, MAX_PATH);
    vx_wcscatn(g_logpath, L"\\VistaExt.log", MAX_PATH);
}

/* Users can create files in ProgramData: a file that is a link (its content
 * is another file's) is not VistaExt's log and is never written to. */
static HANDLE open_log(DWORD access, DWORD how)
{
    BY_HANDLE_FILE_INFORMATION fi;
    HANDLE h = CreateFileW(g_logpath, access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, how, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (h == INVALID_HANDLE_VALUE) return h;
    if (GetFileInformationByHandle(h, &fi) && fi.nNumberOfLinks == 1 && !(fi.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
        return h;
    CloseHandle(h);
    return INVALID_HANDLE_VALUE;
}

/* The log stays open (opened as the service, appending), so a line costs
 * one write, not an open, a write and a close with an impersonation round
 * trip; it is opened again when it is started afresh (above 4 MB) or a write
 * fails (removed, disk trouble). */
static HANDLE g_logh = INVALID_HANDLE_VALUE;

void logw(const WCHAR *line)
{
    char buf[4400];                                   /* a line of 1400 characters in UTF-8 fits */
    SYSTEMTIME t;
    int n;
    DWORD put, hi = 0;
    int tries;
    WCHAR *mine;
    if (!g_logpath[0] || !(mine = vx_private_copy(line))) return;
    EnterCriticalSection(&g_logcs);
    GetLocalTime(&t);
    n = wsprintfA(buf, "%04u-%02u-%02u %02u:%02u:%02u ", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    n += WideCharToMultiByte(CP_UTF8, 0, mine, -1, buf + n, (int)sizeof(buf) - n - 3, NULL, NULL) - 1;
    if (n > 0) { buf[n++] = '\r'; buf[n++] = '\n'; }
    for (tries = 0; tries < 2 && n > 0; tries++) {
        if (g_logh == INVALID_HANDLE_VALUE) {
            HANDLE imp = vxp_unimpersonate();          /* the log is written as the service */
            g_logh = open_log(FILE_APPEND_DATA | FILE_READ_ATTRIBUTES, OPEN_ALWAYS);
            if (g_logh != INVALID_HANDLE_VALUE && GetFileSize(g_logh, &hi) > 4 * 1024 * 1024) {     /* keep it small */
                CloseHandle(g_logh);
                g_logh = open_log(GENERIC_WRITE | FILE_READ_ATTRIBUTES, OPEN_EXISTING);
                if (g_logh != INVALID_HANDLE_VALUE) {
                    SetEndOfFile(g_logh);              /* (at its start: empties it) */
                    CloseHandle(g_logh);
                    g_logh = open_log(FILE_APPEND_DATA | FILE_READ_ATTRIBUTES, OPEN_ALWAYS);
                }
            }
            vxp_reimpersonate(imp);
            if (g_logh == INVALID_HANDLE_VALUE) break;
        }
        if (WriteFile(g_logh, buf, (DWORD)n, &put, NULL) && put == (DWORD)n) {
            if (GetFileSize(g_logh, &hi) > 4 * 1024 * 1024 || hi) { CloseHandle(g_logh); g_logh = INVALID_HANDLE_VALUE; }
            break;
        }
        CloseHandle(g_logh);                          /* failed: opened afresh once */
        g_logh = INVALID_HANDLE_VALUE;
    }
    LeaveCriticalSection(&g_logcs);
    HeapFree(GetProcessHeap(), 0, mine);
}

/* the end of a piece of work: the log is closed, so that it can be copied
 * (Save diagnostics) while the service waits for the next */
void log_close(void)
{
    if (!g_logpath[0]) return;
    EnterCriticalSection(&g_logcs);
    if (g_logh != INVALID_HANDLE_VALUE) { CloseHandle(g_logh); g_logh = INVALID_HANDLE_VALUE; }
    LeaveCriticalSection(&g_logcs);
}

void log_cb(void *ctx, const WCHAR *line) { logw(line); }

void logf(const WCHAR *fmt, ...)
{
    WCHAR b[1100];
    va_list ap;
    va_start(ap, fmt);
    wvsprintfW(b, fmt, ap);
    va_end(ap);
    logw(b);
}

/* one line in the diagnostics folder's decisions.log (and VistaExt.log) */
void decided(const WCHAR *fmt, ...)
{
    WCHAR m[1400], e[1500];
    SYSTEMTIME st;
    va_list ap;
    va_start(ap, fmt);
    wvsprintfW(m, fmt, ap);
    va_end(ap);
    logw(m);
    GetLocalTime(&st);
    wsprintfW(e, L"%04u-%02u-%02u %02u:%02u:%02u  %s\r\n", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute,
              st.wSecond, m);
    {   /* as the service, also while working for a user */
        HANDLE imp = vxp_unimpersonate();
        vx_diag_append(L"decisions.log", e);
        vxp_reimpersonate(imp);
    }
}
