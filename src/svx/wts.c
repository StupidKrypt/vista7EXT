/* wts.c - wtsapi32.dll: Windows 7's longer lists of sessions and processes, and the
 * "listeners" of Remote Desktop.
 *
 * Sessions: Vista tells the same for each session one by one (WTSQuerySessionInformation).
 * Processes: Vista's list, and for this PC the numbers of the second level from
 * NtQuerySystemInformation (handles, memory and times of a process on another PC are not
 * told: ERROR_NOT_SUPPORTED). Listeners: where Remote Desktop itself keeps them,
 * HKLM\SYSTEM\CurrentControlSet\Control\Terminal Server\WinStations. To make or change
 * one, WTSCreateListener and WTSSetListenerSecurity, is left out: Vista's service does not
 * take such a change from a program. (Microsoft Learn, wtsapi32.h) */
#include "../common/vx.h"
#include <wtsapi32.h>
#include <winternl.h>

#define ANY_SESSION ((DWORD)-2)

typedef struct {
    DWORD ExecEnvId;
    WTS_CONNECTSTATE_CLASS State;
    DWORD SessionId;
    void *str[5];                       /* pSessionName, pHostName, pUserName, pDomainName, pFarmName: LPWSTR or LPSTR */
} SESSION1;
enum { S_NAME, S_HOST, S_USER, S_DOMAIN, S_FARM };

typedef struct {
    DWORD SessionId, ProcessId;
    void *pProcessName;
    PSID pUserSid;
    DWORD NumberOfThreads, HandleCount, PagefileUsage, PeakPagefileUsage, WorkingSetSize, PeakWorkingSetSize;
    LARGE_INTEGER UserTime, KernelTime;
} PROCESS1;
typedef struct { DWORD SessionId, ProcessId; void *pProcessName; PSID pUserSid; } PROCESS0;      /* WTS_PROCESS_INFO */

enum { TypeProcess0, TypeProcess1, TypeSession1 };                                               /* WTS_TYPE_CLASS */

static void *take(SIZE_T n) { return LocalAlloc(LPTR, n); }

static void *copy_text(const WCHAR *s, BOOL ansi)
{
    int n;
    void *p;
    if (!s) return NULL;
    if (ansi) {
        n = WideCharToMultiByte(CP_ACP, 0, s, -1, NULL, 0, NULL, NULL);
        if (n > 0 && (p = take(n))) { WideCharToMultiByte(CP_ACP, 0, s, -1, p, n, NULL, NULL); return p; }
        return NULL;
    }
    n = (int)vx_wcslen(s) + 1;
    if ((p = take(n * sizeof(WCHAR)))) vx_memcpy(p, s, n * sizeof(WCHAR));
    return p;
}

static BOOL fail(DWORD e) { SetLastError(e); return FALSE; }

static BOOL free_ex(int type, void *p, ULONG n)
{
    ULONG i, k;
    if (!p || type < TypeProcess0 || type > TypeSession1) return fail(ERROR_INVALID_PARAMETER);
    for (i = 0; i < n; i++) {
        if (type == TypeSession1) for (k = 0; k < 5; k++) LocalFree(((SESSION1 *)p)[i].str[k]);
        else if (type == TypeProcess1) { LocalFree(((PROCESS1 *)p)[i].pProcessName); LocalFree(((PROCESS1 *)p)[i].pUserSid); }
        else { LocalFree(((PROCESS0 *)p)[i].pProcessName); LocalFree(((PROCESS0 *)p)[i].pUserSid); }
    }
    LocalFree(p);
    return TRUE;
}

VX_EXPORT BOOL WINAPI vx_WTSFreeMemoryExW(int type, void *p, ULONG n) { return free_ex(type, p, n); }
VX_EXPORT BOOL WINAPI vx_WTSFreeMemoryExA(int type, void *p, ULONG n) { return free_ex(type, p, n); }

/* the name of a session's user and so on; NULL when there is none */
static void *session_text(HANDLE server, DWORD id, WTS_INFO_CLASS what, BOOL ansi)
{
    WCHAR *s = NULL;
    void *p = NULL;
    DWORD cb;
    if (!WTSQuerySessionInformationW(server, id, what, &s, &cb)) return NULL;
    if (s && *s) p = copy_text(s, ansi);
    WTSFreeMemory(s);
    return p;
}

static BOOL sessions(HANDLE server, DWORD *level, DWORD filter, SESSION1 **out, DWORD *count, BOOL ansi)
{
    WTS_SESSION_INFOW *s = NULL;
    SESSION1 *x;
    DWORD n = 0, i;
    VX_TRACE("WTSEnumerateSessionsEx");
    if (!level || !out || !count) return fail(ERROR_INVALID_PARAMETER);
    *out = NULL;
    *count = 0;
    if (*level != 1 || filter) return fail(ERROR_INVALID_PARAMETER);
    if (!WTSEnumerateSessionsW(server, 0, 1, &s, &n)) return FALSE;
    if (!(x = take((n + 1) * sizeof(*x)))) { WTSFreeMemory(s); return fail(ERROR_NOT_ENOUGH_MEMORY); }
    for (i = 0; i < n; i++) {
        x[i].ExecEnvId = x[i].SessionId = s[i].SessionId;
        x[i].State = s[i].State;
        x[i].str[S_NAME] = copy_text(s[i].pWinStationName ? s[i].pWinStationName : L"", ansi);
        /* (pHostName and pFarmName: NULL, the server itself, which is in no virtual machine's farm) */
        x[i].str[S_USER] = session_text(server, s[i].SessionId, WTSUserName, ansi);
        if (x[i].str[S_USER]) x[i].str[S_DOMAIN] = session_text(server, s[i].SessionId, WTSDomainName, ansi);
    }
    WTSFreeMemory(s);
    *out = x;
    *count = n;
    return TRUE;
}

VX_EXPORT BOOL WINAPI vx_WTSEnumerateSessionsExW(HANDLE server, DWORD *level, DWORD filter, void *out, DWORD *count)
{
    return sessions(server, level, filter, out, count, FALSE);
}

VX_EXPORT BOOL WINAPI vx_WTSEnumerateSessionsExA(HANDLE server, DWORD *level, DWORD filter, void *out, DWORD *count)
{
    return sessions(server, level, filter, out, count, TRUE);
}

/* ---- processes ---------------------------------------------------------------- */
typedef struct {                        /* SYSTEM_PROCESS_INFORMATION (winternl.h names few of its members) */
    ULONG next, threads;
    LARGE_INTEGER spare[3], created, user, kernel;
    UNICODE_STRING name;
    LONG prio;
    HANDLE pid, parent;
    ULONG handles, session;
    ULONG_PTR key;
    SIZE_T peak_virtual, virtual_size;
    ULONG faults;
    SIZE_T peak_ws, ws, q1, q2, q3, q4, pagefile, peak_pagefile;
} SPI;

static BYTE *all_processes(ULONG *size)
{
    ULONG cb = 0x20000, need;
    BYTE *b;
    LONG st;
    for (;;) {
        if (!(b = take(cb))) return NULL;
        st = NtQuerySystemInformation(SystemProcessInformation, b, cb, &need);
        if (st >= 0) { *size = cb; return b; }
        LocalFree(b);
        if (st != (LONG)0xC0000004 || cb > 0x4000000) return NULL;
        cb = need > cb ? need + 0x8000 : cb * 2;
    }
}

static const SPI *find_pid(const BYTE *b, DWORD pid)
{
    const SPI *p = (const SPI *)b;
    for (;;) {
        if ((DWORD)(ULONG_PTR)p->pid == pid) return p;
        if (!p->next) return NULL;
        p = (const SPI *)((const BYTE *)p + p->next);
    }
}

static DWORD dw(SIZE_T v) { return v > 0xFFFFFFFF ? 0xFFFFFFFF : (DWORD)v; }

static BOOL processes(HANDLE server, DWORD *level, DWORD session, void **out, DWORD *count, BOOL ansi)
{
    WTS_PROCESS_INFOW *w = NULL;
    BYTE *all = NULL, *x;
    DWORD n = 0, i, k = 0, lv;
    ULONG size;
    SIZE_T each;
    VX_TRACE("WTSEnumerateProcessesEx");
    if (!level || !out || !count) return fail(ERROR_INVALID_PARAMETER);
    *out = NULL;
    *count = 0;
    lv = *level;
    if (lv > 1) return fail(ERROR_INVALID_PARAMETER);
    if (lv == 1 && server != WTS_CURRENT_SERVER_HANDLE) return fail(ERROR_NOT_SUPPORTED);
    if (!WTSEnumerateProcessesW(server, 0, 1, &w, &n)) return FALSE;
    each = lv ? sizeof(PROCESS1) : sizeof(PROCESS0);
    if (!(x = take((n + 1) * each)) || (lv && !(all = all_processes(&size)))) {
        LocalFree(x);
        WTSFreeMemory(w);
        return fail(ERROR_NOT_ENOUGH_MEMORY);
    }
    for (i = 0; i < n; i++) {
        PROCESS0 *p = (PROCESS0 *)(x + k * each);               /* (the longer one begins the same) */
        const SPI *s = lv ? find_pid(all, w[i].ProcessId) : NULL;
        if (session != ANY_SESSION && w[i].SessionId != session) continue;
        if (lv && !s) continue;                                 /* ended between the two lists */
        p->SessionId = w[i].SessionId;
        p->ProcessId = w[i].ProcessId;
        p->pProcessName = copy_text(w[i].pProcessName ? w[i].pProcessName : L"", ansi);
        if (w[i].pUserSid && IsValidSid(w[i].pUserSid)) {
            DWORD cb = GetLengthSid(w[i].pUserSid);
            if ((p->pUserSid = take(cb))) CopySid(cb, p->pUserSid, w[i].pUserSid);
        }
        if (s) {
            PROCESS1 *q = (PROCESS1 *)p;
            q->NumberOfThreads = s->threads;
            q->HandleCount = s->handles;
            q->PagefileUsage = dw(s->pagefile);
            q->PeakPagefileUsage = dw(s->peak_pagefile);
            q->WorkingSetSize = dw(s->ws);
            q->PeakWorkingSetSize = dw(s->peak_ws);
            q->UserTime = s->user;
            q->KernelTime = s->kernel;
        }
        k++;
    }
    LocalFree(all);
    WTSFreeMemory(w);
    *out = x;
    *count = k;
    return TRUE;
}

VX_EXPORT BOOL WINAPI vx_WTSEnumerateProcessesExW(HANDLE server, DWORD *level, DWORD session, LPWSTR *out, DWORD *count)
{
    return processes(server, level, session, (void **)out, count, FALSE);
}

VX_EXPORT BOOL WINAPI vx_WTSEnumerateProcessesExA(HANDLE server, DWORD *level, DWORD session, LPSTR *out, DWORD *count)
{
    return processes(server, level, session, (void **)out, count, TRUE);
}

/* the newer function differs only for hosts of virtual desktops, which Vista knows nothing of */
VX_EXPORT HANDLE WINAPI vx_WTSOpenServerExW(LPWSTR name) { VX_TRACE("WTSOpenServerExW"); return WTSOpenServerW(name); }
VX_EXPORT HANDLE WINAPI vx_WTSOpenServerExA(LPSTR name) { VX_TRACE("WTSOpenServerExA"); return WTSOpenServerA(name); }

/* ---- listeners ------------------------------------------------------------------ */
#define STATIONS L"SYSTEM\\CurrentControlSet\\Control\\Terminal Server\\WinStations"

/* only this PC's (pReserved, Reserved: must be none; Microsoft Learn: hServer is WTS_CURRENT_SERVER_HANDLE) */
static HKEY station(HANDLE server, void *reserved, DWORD reserved2, const WCHAR *name)
{
    HKEY root, k = NULL;
    LONG e;
    const WCHAR *s;
    if (server != WTS_CURRENT_SERVER_HANDLE || reserved || reserved2) { SetLastError(ERROR_INVALID_PARAMETER); return NULL; }
    for (s = name; s && *s; s++) if (*s == '\\') break;
    if (name && (!*name || *s || !vx_wcsicmp(name, L"Console"))) { SetLastError(ERROR_FILE_NOT_FOUND); return NULL; }
    if ((e = RegOpenKeyExW(HKEY_LOCAL_MACHINE, STATIONS, 0, KEY_READ | KEY_WOW64_64KEY, &root))) { SetLastError(e); return NULL; }
    if (!name) return root;
    e = RegOpenKeyExW(root, name, 0, KEY_READ | KEY_WOW64_64KEY, &k);
    RegCloseKey(root);
    if (e) { SetLastError(e); return NULL; }
    return k;
}

/* names: an array of 33 characters each (WTSLISTENERNAME) */
static BOOL listeners(HANDLE server, void *r1, DWORD r2, void *names, DWORD *count, BOOL ansi)
{
    HKEY root, k;
    DWORD i, n = 0, cap, cch;
    WCHAR w[64];
    VX_TRACE("WTSEnumerateListeners");
    if (!count) return fail(ERROR_INVALID_PARAMETER);
    cap = names ? *count : 0;
    if (!(root = station(server, r1, r2, NULL))) return FALSE;
    for (i = 0; cch = 64, !RegEnumKeyExW(root, i, w, &cch, NULL, NULL, NULL, NULL); i++) {
        DWORD v, cb = sizeof(v);
        LONG e;
        if (cch > 32 || !vx_wcsicmp(w, L"Console")) continue;           /* (the PC's own screen) */
        if (RegOpenKeyExW(root, w, 0, KEY_READ | KEY_WOW64_64KEY, &k)) continue;
        e = RegQueryValueExW(k, L"fEnableWinStation", NULL, NULL, (BYTE *)&v, &cb);
        RegCloseKey(k);
        if (e) continue;                                                /* no listener: some other setting */
        if (n < cap) {
            if (ansi) WideCharToMultiByte(CP_ACP, 0, w, -1, (char *)names + n * 33, 33, NULL, NULL);
            else vx_wcscpyn((WCHAR *)names + n * 33, w, 33);
        }
        n++;
    }
    RegCloseKey(root);
    *count = n;
    return !names || n <= cap ? TRUE : fail(ERROR_INSUFFICIENT_BUFFER);
}

VX_EXPORT BOOL WINAPI vx_WTSEnumerateListenersW(HANDLE server, void *r1, DWORD r2, void *names, DWORD *count)
{
    return listeners(server, r1, r2, names, count, FALSE);
}

VX_EXPORT BOOL WINAPI vx_WTSEnumerateListenersA(HANDLE server, void *r1, DWORD r2, void *names, DWORD *count)
{
    return listeners(server, r1, r2, names, count, TRUE);
}

/* WTSLISTENERCONFIG: 26 numbers, each a value of the listener's key, then five texts */
static const WCHAR *const numbers[] = {
    NULL /* version */, L"fEnableWinStation", L"MaxInstanceCount", L"fPromptForPassword", L"fInheritColorDepth", L"ColorDepth",
    L"fInheritResetBroken", L"fResetBroken", L"fDisableCpm", L"fDisableCdm", L"fDisableCcm", L"fDisableLPT", L"fDisableClip", L"fDisableCam",
    L"fDisablePNPRedir", L"fForceClientLptDef", L"LanAdapter", L"PortNumber", L"fInheritShadow", L"Shadow", L"MaxConnectionTime",
    L"MaxDisconnectionTime", L"MaxIdleTime", L"SecurityLayer", L"MinEncryptionLevel", L"UserAuthentication" };
static const struct { const WCHAR *value; DWORD cch; } texts[] = {
    { L"Comment", 61 }, { L"Username", 21 }, { L"Domain", 18 }, { L"WorkDirectory", 261 }, { L"InitialProgram", 262 } };
#define NNUMBERS (sizeof(numbers) / sizeof(*numbers))

static BOOL config(HANDLE server, void *r1, DWORD r2, const WCHAR *name, void *out, BOOL ansi)
{
    HKEY k;
    DWORD *d = out, i, cb;
    BYTE *at = (BYTE *)(d + NNUMBERS);
    WCHAR w[300];
    VX_TRACE("WTSQueryListenerConfig");
    if (!name || !out) return fail(ERROR_INVALID_PARAMETER);
    if (!(k = station(server, r1, r2, name))) return FALSE;
    d[0] = 1;                                                           /* WTSLISTENERCONFIG_VERSION */
    for (i = 1; i < NNUMBERS; i++) {
        cb = sizeof(DWORD);
        d[i] = 0;
        if (RegGetValueW(k, NULL, numbers[i], RRF_RT_REG_DWORD, NULL, &d[i], &cb)) d[i] = 0;
    }
    for (i = 0; i < 5; i++) {
        cb = sizeof(w);
        if (RegGetValueW(k, NULL, texts[i].value, RRF_RT_REG_SZ, NULL, w, &cb)) w[0] = 0;
        if (vx_wcslen(w) >= texts[i].cch) w[texts[i].cch - 1] = 0;
        vx_memset(at, 0, texts[i].cch * (ansi ? 1 : sizeof(WCHAR)));
        if (ansi) { WideCharToMultiByte(CP_ACP, 0, w, -1, (char *)at, texts[i].cch - 1, NULL, NULL); at += texts[i].cch; }
        else { vx_wcscpyn((WCHAR *)at, w, texts[i].cch); at += texts[i].cch * sizeof(WCHAR); }
    }
    RegCloseKey(k);
    return TRUE;
}

VX_EXPORT BOOL WINAPI vx_WTSQueryListenerConfigW(HANDLE server, void *r1, DWORD r2, LPWSTR name, void *out)
{
    return config(server, r1, r2, name, out, FALSE);
}

static BOOL wide33(const char *s, WCHAR *w) { return s && MultiByteToWideChar(CP_ACP, 0, s, -1, w, 64) > 0; }

VX_EXPORT BOOL WINAPI vx_WTSQueryListenerConfigA(HANDLE server, void *r1, DWORD r2, LPSTR name, void *out)
{
    WCHAR w[64];
    return wide33(name, w) ? config(server, r1, r2, w, out, TRUE) : fail(ERROR_INVALID_PARAMETER);
}

/* who may sign in there: the listener's own "Security", else what counts for all (DefaultSecurity) */
static BOOL security(HANDLE server, void *r1, DWORD r2, const WCHAR *name, SECURITY_INFORMATION what, PSECURITY_DESCRIPTOR out, DWORD len, DWORD *need)
{
    HKEY k = NULL, root;
    BYTE *sd = NULL;
    DWORD cb = 0;
    LONG e;
    BOOL ok;
    VX_TRACE("WTSGetListenerSecurity");
    if (!name || !need) return fail(ERROR_INVALID_PARAMETER);
    if (!(k = station(server, r1, r2, name))) return FALSE;
    e = RegGetValueW(k, NULL, L"Security", RRF_RT_REG_BINARY, NULL, NULL, &cb);
    if (!e && (sd = take(cb + 1))) e = RegGetValueW(k, NULL, L"Security", RRF_RT_REG_BINARY, NULL, sd, &cb);
    RegCloseKey(k);
    if (e) {
        LocalFree(sd);
        sd = NULL;
        cb = 0;
        if (!(root = station(server, NULL, 0, NULL))) return FALSE;
        e = RegGetValueW(root, NULL, L"DefaultSecurity", RRF_RT_REG_BINARY, NULL, NULL, &cb);
        if (!e && (sd = take(cb + 1))) e = RegGetValueW(root, NULL, L"DefaultSecurity", RRF_RT_REG_BINARY, NULL, sd, &cb);
        RegCloseKey(root);
    }
    if (e || !sd) { LocalFree(sd); return fail(e ? e : ERROR_NOT_ENOUGH_MEMORY); }
    if (cb < sizeof(SECURITY_DESCRIPTOR_RELATIVE) || !RtlValidRelativeSecurityDescriptor(sd, cb, 0)) { LocalFree(sd); return fail(ERROR_INVALID_SECURITY_DESCR); }
    ok = GetPrivateObjectSecurity(sd, what, out, len, need);
    e = ok ? 0 : GetLastError();
    LocalFree(sd);
    SetLastError(e);
    return ok;
}

VX_EXPORT BOOL WINAPI vx_WTSGetListenerSecurityW(HANDLE server, void *r1, DWORD r2, LPWSTR name, SECURITY_INFORMATION what,
                                                 PSECURITY_DESCRIPTOR sd, DWORD len, DWORD *need)
{
    return security(server, r1, r2, name, what, sd, len, need);
}

VX_EXPORT BOOL WINAPI vx_WTSGetListenerSecurityA(HANDLE server, void *r1, DWORD r2, LPSTR name, SECURITY_INFORMATION what,
                                                 PSECURITY_DESCRIPTOR sd, DWORD len, DWORD *need)
{
    WCHAR w[64];
    return wide33(name, w) ? security(server, r1, r2, w, what, sd, len, need) : fail(ERROR_INVALID_PARAMETER);
}
