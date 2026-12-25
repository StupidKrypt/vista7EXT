/* advapivx.dll - advapi32 companion for Windows Vista (event tracing, 7/8). */
#include "../common/vx.h"
#include <evntprov.h>
#include <wincrypt.h>
#include <winsafer.h>
WINADVAPI BOOL WINAPI SaferComputeTokenFromLevel(SAFER_LEVEL_HANDLE, HANDLE, HANDLE *, DWORD, LPVOID);  /* (not in Wine's header) */
WINADVAPI BOOL WINAPI SaferCloseLevel(SAFER_LEVEL_HANDLE);

#if VX_OS < 602
VX_EXPORT ULONG WINAPI vx_EventSetInformation(REGHANDLE h, int cls, PVOID info, ULONG len)
{
    VX_TRACE("EventSetInformation");
    return ERROR_NOT_SUPPORTED;   /* provider traits etc.: callers ignore this */
}
#endif

#if VX_OS < 602
/* RegNotifyChangeKeyValue with REG_NOTIFY_THREAD_AGNOSTIC: "the lifetime of the
 * registration must not be tied to the lifetime of the thread issuing the
 * call ... only supported in Windows 8 and later" (Microsoft Learn). Chromium
 * always passes it (base/win/registry.cc, RegKey::Watcher::StartWatching), so
 * on Vista and 7 every registry watch of a Chromium program failed ("DNS
 * registry watch failed to start", measured). Without the flag, "if the thread
 * that called RegNotifyChangeKeyValue exits, the event is signaled": so the
 * call is made from a thread of VistaExt's that never ends, which is what the
 * flag promises. That thread does nothing but wait for these calls (APCs). */
#define THREAD_AGNOSTIC 0x10000000
typedef struct { HKEY key; BOOL sub; DWORD filter; HANDLE ev, done; LONG r; } notify_call;
static INIT_ONCE g_notifier_once = INIT_ONCE_STATIC_INIT;
static HANDLE g_notifier;

static DWORD WINAPI notifier(LPVOID unused) { for (;;) SleepEx(INFINITE, TRUE); }
static void CALLBACK notify_there(ULONG_PTR p)
{
    notify_call *c = (notify_call *)p;
    c->r = RegNotifyChangeKeyValue(c->key, c->sub, c->filter, c->ev, TRUE);
    SetEvent(c->done);
}

static BOOL CALLBACK make_notifier(PINIT_ONCE once, PVOID unused, PVOID *ctx)
{
    g_notifier = CreateThread(NULL, 64 * 1024, notifier, NULL, STACK_SIZE_PARAM_IS_A_RESERVATION, NULL);
    return TRUE;                        /* (no thread: the calls are made directly, without the flag) */
}
static HANDLE notifier_thread(void)
{
    InitOnceExecuteOnce(&g_notifier_once, make_notifier, NULL, NULL);
    return g_notifier;
}

VX_EXPORT LONG WINAPI vx_RegNotifyChangeKeyValue(HKEY key, BOOL sub, DWORD filter, HANDLE ev, BOOL async)
{
    notify_call c;
    HANDLE t;
    if (!(filter & THREAD_AGNOSTIC)) return RegNotifyChangeKeyValue(key, sub, filter, ev, async);
    filter &= ~THREAD_AGNOSTIC;
    VX_TRACE("RegNotifyChangeKeyValue: thread-agnostic, from VistaExt's own thread");
    if (!async || !(t = notifier_thread()) || !(c.done = CreateEventW(NULL, FALSE, FALSE, NULL)))
        return RegNotifyChangeKeyValue(key, sub, filter, ev, async);
    c.key = key; c.sub = sub; c.filter = filter; c.ev = ev; c.r = ERROR_SUCCESS;
    if (!QueueUserAPC(notify_there, t, (ULONG_PTR)&c)) {
        CloseHandle(c.done);
        return RegNotifyChangeKeyValue(key, sub, filter, ev, async);
    }
    WaitForSingleObject(c.done, INFINITE);
    CloseHandle(c.done);
    return c.r;
}
#endif

#if VX_OS < 601   /* Windows 7 and later have them, and need no help: their .def forwards there */
/* AddConditionalAce (Windows 7): an access right with a condition. Vista's access
 * check knows none, so the list is left as it is and the program is told so.
 * (Chromium programs import it and would end at the call.) */
VX_EXPORT BOOL WINAPI vx_AddConditionalAce(PACL acl, DWORD rev, DWORD flags, UCHAR type, DWORD access, PSID sid, PWCHAR cond, DWORD *len)
{
    VX_TRACE("AddConditionalAce");
    SetLastError(ERROR_NOT_SUPPORTED);
    return FALSE;
}

ULONG WINAPI EventActivityIdControl(ULONG code, GUID *id);
#define ACTIVITY_SET     2              /* EVENT_ACTIVITY_CTRL_SET_ID */
#define ACTIVITY_GET_SET 4              /* EVENT_ACTIVITY_CTRL_GET_SET_ID: the old one comes back */

/* Vista's EventWriteTransfer refuses an event without a related activity (error 87,
 * measured), which is an ordinary event since Windows 7. EventWrite takes the
 * activity from the thread, so it is set there for the call. */
VX_EXPORT ULONG WINAPI vx_EventWriteTransfer(REGHANDLE h, PCEVENT_DESCRIPTOR d, LPCGUID act, LPCGUID rel,
        ULONG n, PEVENT_DATA_DESCRIPTOR data)
{
    GUID id;
    ULONG e;
    if (rel) return EventWriteTransfer(h, d, act, rel, n, data);
    VX_TRACE("EventWriteTransfer");
    if (!act) return EventWrite(h, d, n, data);
    id = *act;
    if (EventActivityIdControl(ACTIVITY_GET_SET, &id)) return EventWrite(h, d, n, data);
    e = EventWrite(h, d, n, data);
    EventActivityIdControl(ACTIVITY_SET, &id);
    return e;
}

VX_EXPORT ULONG WINAPI vx_EventWriteEx(REGHANDLE h, PCEVENT_DESCRIPTOR d, ULONG64 filter, ULONG flags,
        LPCGUID act, LPCGUID rel, ULONG n, PEVENT_DATA_DESCRIPTOR data)
{
    VX_TRACE("EventWriteEx");
    return vx_EventWriteTransfer(h, d, act, rel, n, data);
}

VX_EXPORT ULONG WINAPI vx_TraceSetInformation(ULONG64 h, int cls, PVOID info, ULONG len) { VX_TRACE("TraceSetInformation"); return ERROR_NOT_SUPPORTED; }

/* EnableTraceEx2 (Windows 7) through Vista's EnableTraceEx, which it replaced.
 * Microsoft Learn, EnableTraceEx, shows how the arguments of one become the
 * other's. Without a counterpart on Vista: asking a provider for its state
 * and more than one filter (refused), waiting for the provider (it is
 * always started without waiting, as with Timeout 0), and the properties
 * added later (left out: less extra data per event). Discord's
 * discord_utils imports it and does not load without it. */
typedef struct {
    ULONG Version, EnableProperty, ControlFlags;
    GUID SourceId;
    void *EnableFilterDesc;
    ULONG FilterDescCount;              /* version 2 */
} vx_trace_params;
ULONG WINAPI EnableTraceEx(const GUID *, const GUID *, ULONG64, ULONG, UCHAR, ULONGLONG, ULONGLONG, ULONG, void *);

VX_EXPORT ULONG WINAPI vx_EnableTraceEx2(ULONG64 h, const GUID *provider, ULONG code, UCHAR level, ULONGLONG any, ULONGLONG all,
                                         ULONG timeout, const vx_trace_params *p)
{
    void *filter = NULL;
    (void)timeout;
    VX_TRACE("EnableTraceEx2");
    if (!h || !provider) return ERROR_INVALID_PARAMETER;
    if (p && p->Version != 1 && p->Version != 2) return ERROR_INVALID_PARAMETER;
    if (code > 1) return code == 2 ? ERROR_NOT_SUPPORTED : ERROR_INVALID_PARAMETER;      /* 2: capture state */
    if (p && p->Version == 2 && p->FilterDescCount > 1) return ERROR_NOT_SUPPORTED;
    if (p && (p->Version == 1 || p->FilterDescCount)) filter = p->EnableFilterDesc;
    return EnableTraceEx(provider, p ? &p->SourceId : NULL, h, code, level, any, all, p ? p->EnableProperty & 3 : 0, filter);
}
#endif
#if VX_OS < 602
VX_EXPORT ULONG WINAPI vx_TraceQueryInformation(ULONG64 h, int cls, PVOID info, ULONG len, PULONG ret) { VX_TRACE("TraceQueryInformation"); return ERROR_NOT_SUPPORTED; }
#endif

/* ---- drivers that start with Windows -------------------------------------------
 * A setup told another Windows version (VistaExt's setting) may pick files
 * made for that Windows. For a driver Windows loads while it starts (boot or
 * system start), that could keep this Windows from starting at all. So a
 * program told another version is not allowed to create one, or to set one
 * to start that way; the call fails with "access denied", which setups
 * report as a failed install. The program is then set to see this Windows'
 * real version (for this user), so running it again gives it the truth. */
static BOOL version_told(WCHAR *label, SIZE_T cch)
{
    typedef void (NTAPI *fn)(DWORD *, DWORD *, DWORD *);
    static fn real;
    DWORD rmaj = 0, rmin = 0, rbld = 0, maj, min, bld;
    if (!real) real = (fn)(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetNtVersionNumbers");
    if (!real) return FALSE;
    real(&rmaj, &rmin, &rbld);
    vx_peb_version(&maj, &min, &bld);
    if (maj == rmaj && min == rmin && bld == (rbld & 0xFFFF)) return FALSE;
    {   /* "10.0.19045" without wsprintf (no user32 here) */
        label[0] = 0;
        vx_cat_num(label, cch, maj); vx_wcscatn(label, L".", cch);
        vx_cat_num(label, cch, min); vx_wcscatn(label, L".", cch);
        vx_cat_num(label, cch, bld);
    }
    return TRUE;
}

static BOOL boot_driver(DWORD type, DWORD start)
{
    return type != SERVICE_NO_CHANGE && (type & (SERVICE_KERNEL_DRIVER | SERVICE_FILE_SYSTEM_DRIVER)) &&
           (start == SERVICE_BOOT_START || start == SERVICE_SYSTEM_START);
}

/* Can somebody see and answer a message? Not in a service (its window station
 * is not a visible one, and session 0 is nobody's) and not in a silent
 * install: the program would wait for ever. */
static BOOL somebody_there(HMODULE u)
{
    static const WCHAR *const quiet[] = { L"s", L"q", L"qn", L"qb", L"quiet", L"silent", L"verysilent", L"passive" };
    HWINSTA (WINAPI *station)(void) = (HWINSTA (WINAPI *)(void))(void *)GetProcAddress(u, "GetProcessWindowStation");
    BOOL (WINAPI *info)(HANDLE, int, PVOID, DWORD, LPDWORD) =
        (BOOL (WINAPI *)(HANDLE, int, PVOID, DWORD, LPDWORD))(void *)GetProcAddress(u, "GetUserObjectInformationW");
    USEROBJECTFLAGS f;
    DWORD session = 0, n;
    const WCHAR *c = GetCommandLineW();
    unsigned i;
    if (!ProcessIdToSessionId(GetCurrentProcessId(), &session) || !session) return FALSE;
    if (!station || !info || !info(station(), UOI_FLAGS, &f, sizeof(f), &n) || !(f.dwFlags & WSF_VISIBLE)) return FALSE;
    for (; *c; c++) {
        if ((*c != '/' && *c != '-') || (c != GetCommandLineW() && c[-1] != ' ' && c[-1] != '-')) continue;
        for (i = 0; i < sizeof(quiet) / sizeof(quiet[0]); i++) {
            SIZE_T l = vx_wcslen(quiet[i]);
            if (!vx_wcsnicmp(c + 1, quiet[i], l) && (!c[1 + l] || c[1 + l] == ' ')) return FALSE;
        }
    }
    return TRUE;
}

static BOOL refuse_driver(const WCHAR *service)
{
    WCHAR ver[40], exe[MAX_PATH], m[1200];
    HKEY k;
    if (!version_told(ver, 40)) return FALSE;
    GetModuleFileNameW(NULL, exe, MAX_PATH);
    vx_real_path(exe, exe);
    VX_TRACE("refused: a driver that starts with Windows, from a program told another version");
    OutputDebugStringW(L"VistaExt: refused to install a driver that starts with Windows (the program is told another Windows version)\n");
    /* the next run sees the real version */
    if (!RegCreateKeyExW(HKEY_CURRENT_USER, VX_REG_LAYERS, 0, NULL, 0, KEY_SET_VALUE | VX_REG_VIEW, NULL, &k, NULL)) {
        RegSetValueExW(k, exe, 0, REG_SZ, (const BYTE *)L"REAL", sizeof(L"REAL"));
        RegCloseKey(k);
    }
    {
        HMODULE u = LoadLibraryW(L"user32.dll");
        int (WINAPI *mb)(HWND, LPCWSTR, LPCWSTR, UINT) =
            u ? (int (WINAPI *)(HWND, LPCWSTR, LPCWSTR, UINT))(void *)GetProcAddress(u, "MessageBoxW") : NULL;
        m[0] = 0;
        vx_wcscatn(m, L"VistaExt stopped this setup from installing a driver that Windows loads while it starts (\"", 1200);
        vx_wcscatn(m, service ? service : L"?", 1200);
        vx_wcscatn(m, L"\").\n\nThe setup was told it runs on Windows ", 1200);
        vx_wcscatn(m, ver, 1200);
        vx_wcscatn(m, L", and a driver made for that Windows could keep this one from starting.\n\n"
                      L"Run the setup again: it now sees this Windows' real version. If it then refuses this Windows, "
                      L"the program is not made for it.\n\n", 1200);
        vx_wcscatn(m, exe, 1200);
        if (mb && !GetEnvironmentVariableW(L"VX_NO_DIALOGS", NULL, 0) && somebody_there(u))
            mb(NULL, m, L"VistaExt", 0x30 | 0x10000 /* MB_ICONWARNING | MB_SETFOREGROUND */);
        if (u) FreeLibrary(u);
    }
    SetLastError(ERROR_ACCESS_DENIED);
    return TRUE;
}

/* A setup that registers a service often starts it at once (Chrome's updater
 * does, through COM). Windows' service manager starts it, not the setup, so
 * the folder watch was too late: the first start failed, and the setup with
 * it. VistaExt's service looks at the program as soon as it is registered. */
static void prepare_service(DWORD type, LPCWSTR path)
{
    static void (WINAPI *volatile p)(LPCWSTR);
    DWORD e = GetLastError();
    if (!path || !path[0] || type == SERVICE_NO_CHANGE || !(type & SERVICE_WIN32)) return;
    if (!p) {
        HMODULE k = GetModuleHandleW(L"kernelvx.dll");
        p = k ? (void (WINAPI *)(LPCWSTR))(void *)GetProcAddress(k, "VxPrepareService") : NULL;
    }
    if (p) p(path);
    SetLastError(e);
}

static void prepare_service_a(DWORD type, LPCSTR path)
{
    WCHAR w[MAX_PATH * 2];
    if (path && MultiByteToWideChar(CP_ACP, 0, path, -1, w, MAX_PATH * 2)) prepare_service(type, w);
}

/* Chromium's sandbox starts each sandboxed child with CreateProcessAsUserW and
 * a job list, which only Windows 10 knows: kernelvx keeps the list and puts
 * the child into its jobs (src/kernelvx/process.c, start_with_jobs). */
VX_EXPORT BOOL WINAPI vx_CreateProcessAsUserW(HANDLE token, LPCWSTR app, LPWSTR cmd, LPSECURITY_ATTRIBUTES pa,
                                              LPSECURITY_ATTRIBUTES ta, BOOL inherit, DWORD flags, LPVOID env,
                                              LPCWSTR dir, LPSTARTUPINFOW si, LPPROCESS_INFORMATION pi)
{
    typedef BOOL (WINAPI *fn)(HANDLE, LPCWSTR, LPWSTR, LPSECURITY_ATTRIBUTES, LPSECURITY_ATTRIBUTES, BOOL, DWORD, LPVOID,
                              LPCWSTR, LPSTARTUPINFOW, LPPROCESS_INFORMATION);
    static fn volatile p;
    if (!p) {
        HMODULE k = GetModuleHandleW(L"kernelvx.dll");
        fn f = k ? (fn)(void *)GetProcAddress(k, "CreateProcessAsUserW") : NULL;
        p = f ? f : CreateProcessAsUserW;
    }
    return p(token, app, cmd, pa, ta, inherit, flags, env, dir, si, pi);
}

#if VX_OS < 602
/* CreateProcessWithTokenW: Windows' Secondary Logon service starts the program, and
 * on Vista and 7 puts it in a job that its children cannot leave (measured with
 * tests/vm/seclogon). These have no nested jobs, so no child gets a job of its own:
 * no sandboxed process of a browser started so ever ran. WebView2 starts its browser
 * this way when an administrator runs the program ("GPU process isn't usable").
 * For a token of this user it is started from here instead, outside any such job and
 * never with more rights than the token has: with this program's own rights if the
 * token is of the same sign-in and has them all, else with an ordinary user's, at the
 * token's integrity level. Anything else is left to Windows. */
static BOOL token_info(HANDLE t, TOKEN_INFORMATION_CLASS c, void *buf, DWORD cb)
{
    DWORD n;
    return GetTokenInformation(t, c, buf, cb, &n);
}

static DWORD integrity(HANDLE t)
{
    union { TOKEN_MANDATORY_LABEL l; BYTE b[128]; } u;
    if (!token_info(t, TokenIntegrityLevel, &u, sizeof(u))) return 0;
    return *GetSidSubAuthority(u.l.Label.Sid, *GetSidSubAuthorityCount(u.l.Label.Sid) - 1);
}

/* 1: the token's groups say administrator, 0: not, -1: cannot tell */
static int administrator(HANDLE t)
{
    SID_IDENTIFIER_AUTHORITY nt = { SECURITY_NT_AUTHORITY };
    PSID sid = NULL;
    HANDLE i = NULL;
    BOOL in = FALSE;
    int r = -1;
    if (AllocateAndInitializeSid(&nt, 2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_ADMINS, 0, 0, 0, 0, 0, 0, &sid) &&
        DuplicateToken(t, SecurityIdentification, &i) && CheckTokenMembership(i, sid, &in)) r = in != 0;
    if (i) CloseHandle(i);
    if (sid) FreeSid(sid);
    return r;
}

/* This program's token with an ordinary user's rights, at integrity level <il> */
static HANDLE ordinary_token(DWORD il)
{
    SID_IDENTIFIER_AUTHORITY auth = { SECURITY_MANDATORY_LABEL_AUTHORITY };
    TOKEN_MANDATORY_LABEL l;
    SAFER_LEVEL_HANDLE lv;
    HANDLE t = NULL;
    BOOL ok;
    if (!SaferCreateLevel(SAFER_SCOPEID_USER, SAFER_LEVELID_NORMALUSER, SAFER_LEVEL_OPEN, &lv, NULL)) return NULL;
    ok = SaferComputeTokenFromLevel(lv, NULL, &t, 0, NULL);
    SaferCloseLevel(lv);
    if (!ok) return NULL;
    l.Label.Attributes = SE_GROUP_INTEGRITY;
    l.Label.Sid = NULL;
    ok = AllocateAndInitializeSid(&auth, 1, il, 0, 0, 0, 0, 0, 0, 0, &l.Label.Sid) &&
         SetTokenInformation(t, TokenIntegrityLevel, &l, sizeof(l) + GetLengthSid(l.Label.Sid)) && administrator(t) == 0;
    if (l.Label.Sid) FreeSid(l.Label.Sid);
    if (ok) return t;
    CloseHandle(t);
    return NULL;
}

/* What to start the program with: 0 Windows' way, 1 this program's own rights, 2 *as */
static int start_with(HANDLE token, HANDLE *as)
{
    union { TOKEN_USER u; BYTE b[128]; } a, b;
    TOKEN_STATISTICS sa, sb;
    DWORD ia, ib, na, nb;
    HANDLE me;
    int r = 0, admin, mine;
    *as = NULL;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY | TOKEN_DUPLICATE, &me)) return 0;
    if (token_info(me, TokenUser, &a, sizeof(a)) && token_info(token, TokenUser, &b, sizeof(b)) && EqualSid(a.u.User.Sid, b.u.User.Sid) &&
        token_info(me, TokenSessionId, &na, sizeof(na)) && token_info(token, TokenSessionId, &nb, sizeof(nb)) && na == nb &&
        token_info(me, TokenStatistics, &sa, sizeof(sa)) && token_info(token, TokenStatistics, &sb, sizeof(sb)) &&
        !IsTokenRestricted(token) && (ia = integrity(me)) != 0 && (ib = integrity(token)) != 0 && ib <= ia &&
        (admin = administrator(token)) >= 0 && (mine = administrator(me)) >= 0 && admin <= mine) {
        if (admin == mine && ib == ia && sa.PrivilegeCount <= sb.PrivilegeCount && sa.GroupCount <= sb.GroupCount &&
            sa.AuthenticationId.LowPart == sb.AuthenticationId.LowPart && sa.AuthenticationId.HighPart == sb.AuthenticationId.HighPart) r = 1;
        else if (!admin && (*as = ordinary_token(ib))) r = 2;
    }
    CloseHandle(me);
    return r;
}

VX_EXPORT BOOL WINAPI vx_CreateProcessWithTokenW(HANDLE token, DWORD logon, LPCWSTR app, LPWSTR cmd, DWORD flags, LPVOID env,
                                                 LPCWSTR dir, LPSTARTUPINFOW si, LPPROCESS_INFORMATION pi)
{
    HANDLE as;
    int how = !si || !pi || (logon & LOGON_NETCREDENTIALS_ONLY) || (si->dwFlags & STARTF_USESTDHANDLES) ? 0 : start_with(token, &as);
    if (how) {
        /* (what Windows adds by itself for a program started so) */
        DWORD f = flags | CREATE_NEW_CONSOLE | CREATE_DEFAULT_ERROR_MODE | CREATE_NEW_PROCESS_GROUP;
        BOOL ok;
        if (flags & (CREATE_NO_WINDOW | DETACHED_PROCESS)) f &= ~CREATE_NEW_CONSOLE;
        VX_TRACE("CreateProcessWithTokenW: started from here, not in the Secondary Logon service's job");
        ok = how == 1 ? CreateProcessW(app, cmd, NULL, NULL, FALSE, f, env, dir, si, pi)
                      : vx_CreateProcessAsUserW(as, app, cmd, NULL, NULL, FALSE, f, env, dir, si, pi);
        if (as) CloseHandle(as);
        if (ok) return TRUE;
    }
    return CreateProcessWithTokenW(token, logon, app, cmd, flags, env, dir, si, pi);
}
#endif

static WCHAR *ansi_to_wide_dup(LPCSTR s)
{
    int n;
    WCHAR *w;
    if (!s) return NULL;
    n = MultiByteToWideChar(CP_ACP, 0, s, -1, NULL, 0);
    if (n <= 0 || !(w = HeapAlloc(GetProcessHeap(), 0, (SIZE_T)n * sizeof(WCHAR)))) return NULL;
    if (!MultiByteToWideChar(CP_ACP, 0, s, -1, w, n)) { HeapFree(GetProcessHeap(), 0, w); return NULL; }
    return w;
}

VX_EXPORT BOOL WINAPI vx_CreateProcessAsUserA(HANDLE token, LPCSTR app, LPSTR cmd, LPSECURITY_ATTRIBUTES pa,
                                              LPSECURITY_ATTRIBUTES ta, BOOL inherit, DWORD flags, LPVOID env,
                                              LPCSTR dir, LPSTARTUPINFOA si, LPPROCESS_INFORMATION pi)
{
    WCHAR *wapp = NULL, *wcmd = NULL, *wdir = NULL, *wdesk = NULL, *wtitle = NULL;
    BOOL r = FALSE;
    if (!(flags & EXTENDED_STARTUPINFO_PRESENT))
        return CreateProcessAsUserA(token, app, cmd, pa, ta, inherit, flags, env, dir, si, pi);
    if ((app && !(wapp = ansi_to_wide_dup(app))) ||
        (cmd && !(wcmd = ansi_to_wide_dup(cmd))) ||
        (dir && !(wdir = ansi_to_wide_dup(dir))) ||
        (si && si->lpDesktop && !(wdesk = ansi_to_wide_dup(si->lpDesktop))) ||
        (si && si->lpTitle && !(wtitle = ansi_to_wide_dup(si->lpTitle)))) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        goto out;
    }
    {
        typedef struct { STARTUPINFOA si; LPPROC_THREAD_ATTRIBUTE_LIST attrs; } siex_a;
        typedef struct { STARTUPINFOW si; LPPROC_THREAD_ATTRIBUTE_LIST attrs; } siex_w;
        siex_w wex;
        vx_memset(&wex, 0, sizeof(wex));
        wex.si.cb = sizeof(wex);
        if (si) {
            wex.si.lpDesktop = wdesk; wex.si.lpTitle = wtitle;
            wex.si.dwX = si->dwX; wex.si.dwY = si->dwY;
            wex.si.dwXSize = si->dwXSize; wex.si.dwYSize = si->dwYSize;
            wex.si.dwXCountChars = si->dwXCountChars; wex.si.dwYCountChars = si->dwYCountChars;
            wex.si.dwFillAttribute = si->dwFillAttribute; wex.si.dwFlags = si->dwFlags;
            wex.si.wShowWindow = si->wShowWindow;
            wex.si.hStdInput = si->hStdInput; wex.si.hStdOutput = si->hStdOutput; wex.si.hStdError = si->hStdError;
            if (si->cb >= sizeof(siex_a)) wex.attrs = ((const siex_a *)si)->attrs;
        }
        r = vx_CreateProcessAsUserW(token, wapp, wcmd, pa, ta, inherit, flags, env, wdir, &wex.si, pi);
    }
out:
    if (wapp) HeapFree(GetProcessHeap(), 0, wapp);
    if (wcmd) HeapFree(GetProcessHeap(), 0, wcmd);
    if (wdir) HeapFree(GetProcessHeap(), 0, wdir);
    if (wdesk) HeapFree(GetProcessHeap(), 0, wdesk);
    if (wtitle) HeapFree(GetProcessHeap(), 0, wtitle);
    return r;
}

VX_EXPORT BOOL WINAPI vx_GetTokenInformation(HANDLE tok, TOKEN_INFORMATION_CLASS cls, LPVOID info, DWORD len, PDWORD ret)
{
    BOOL ok = GetTokenInformation(tok, cls, info, len, ret);
    DWORD err;
    if (ok) return TRUE;
    err = GetLastError();
    if (err != ERROR_INVALID_PARAMETER && err != ERROR_INVALID_FUNCTION) return FALSE;
    if ((DWORD)cls == 29 /* TokenIsAppContainer */ || (DWORD)cls == 32 /* TokenAppContainerNumber */ ||
        (DWORD)cls == 44 /* TokenPrivateNameSpace */ || (DWORD)cls == 46 /* TokenIsLessPrivilegedAppContainer */) {
        if (ret) *ret = sizeof(DWORD);
        if (!info || len < sizeof(DWORD)) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return FALSE; }
        *(DWORD *)info = 0;
        SetLastError(ERROR_SUCCESS);
        return TRUE;
    }
    if ((DWORD)cls == 30 /* TokenCapabilities */) {
        DWORD need = (DWORD)sizeof(TOKEN_GROUPS);
        if (ret) *ret = need;
        if (!info || len < need) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return FALSE; }
        vx_memset(info, 0, need);
        SetLastError(ERROR_SUCCESS);
        return TRUE;
    }
    if ((DWORD)cls == 31 /* TokenAppContainerSid */ || (DWORD)cls == 41 /* TokenProcessTrustLevel */) {
        if (ret) *ret = sizeof(PSID);
        if (!info || len < sizeof(PSID)) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return FALSE; }
        *(PSID *)info = NULL;
        SetLastError(ERROR_SUCCESS);
        return TRUE;
    }
    SetLastError(err);
    return FALSE;
}

/* RegGetValueW/A: translate Win10 1607 RRF_SUBKEY_WOW6464KEY (0x10000) and
 * RRF_SUBKEY_WOW6432KEY (0x20000) by opening the subkey with KEY_WOW64_*KEY. */
VX_EXPORT LONG WINAPI vx_RegGetValueW(HKEY hkey, LPCWSTR subkey, LPCWSTR value, DWORD flags,
                                      LPDWORD type, PVOID data, LPDWORD pcb)
{
    LONG r;
    if ((flags & 0x00030000u) == 0x00030000u) return ERROR_INVALID_PARAMETER;
    if ((flags & 0x00030000u) && (!subkey || !*subkey)) return ERROR_INVALID_PARAMETER;
    r = RegGetValueW(hkey, subkey, value, flags, type, data, pcb);
    if (r == ERROR_INVALID_PARAMETER && (flags & 0x00030000u)) {
        REGSAM sam = KEY_QUERY_VALUE | ((flags & 0x10000u) ? KEY_WOW64_64KEY : KEY_WOW64_32KEY);
        HKEY sub = NULL;
        r = RegOpenKeyExW(hkey, subkey, 0, sam, &sub);
        if (r) return r;
        r = RegGetValueW(sub, NULL, value, flags & ~0x00030000u, type, data, pcb);
        RegCloseKey(sub);
    }
    return r;
}

VX_EXPORT LONG WINAPI vx_RegGetValueA(HKEY hkey, LPCSTR subkey, LPCSTR value, DWORD flags,
                                      LPDWORD type, PVOID data, LPDWORD pcb)
{
    LONG r;
    if ((flags & 0x00030000u) == 0x00030000u) return ERROR_INVALID_PARAMETER;
    if ((flags & 0x00030000u) && (!subkey || !*subkey)) return ERROR_INVALID_PARAMETER;
    r = RegGetValueA(hkey, subkey, value, flags, type, data, pcb);
    if (r == ERROR_INVALID_PARAMETER && (flags & 0x00030000u)) {
        REGSAM sam = KEY_QUERY_VALUE | ((flags & 0x10000u) ? KEY_WOW64_64KEY : KEY_WOW64_32KEY);
        HKEY sub = NULL;
        r = RegOpenKeyExA(hkey, subkey, 0, sam, &sub);
        if (r) return r;
        r = RegGetValueA(sub, NULL, value, flags & ~0x00030000u, type, data, pcb);
        RegCloseKey(sub);
    }
    return r;
}

VX_EXPORT BOOL WINAPI vx_CheckTokenCapability(HANDLE tok, PSID cap_sid, PBOOL has_cap)
{
    VX_NATIVE_UPDATE(L"advapi32.dll", CheckTokenCapability, BOOL, (HANDLE, PSID, PBOOL), (tok, cap_sid, has_cap));
    VX_TRACE("CheckTokenCapability");
    if (!cap_sid || !has_cap) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    *has_cap = FALSE;
    return TRUE;
}

VX_EXPORT BOOL WINAPI vx_DeriveCapabilitySidsFromName(LPCWSTR cap_name, PSID **group_sids, DWORD *group_cnt,
                                                     PSID **cap_sids, DWORD *cap_cnt)
{
    HCRYPTPROV prov = 0;
    HCRYPTHASH h = 0;
    BYTE hash[32];
    DWORD hlen = 32, i;
    DWORD *sid_cap, *sid_grp;
    PSID *arr_cap, *arr_grp;
    WCHAR *upper;
    SIZE_T nlen;
    SID_IDENTIFIER_AUTHORITY app_auth = { { 0, 0, 0, 0, 0, 15 } };
    SID_IDENTIFIER_AUTHORITY nt_auth = SECURITY_NT_AUTHORITY;
    VX_NATIVE_UPDATE(L"advapi32.dll", DeriveCapabilitySidsFromName, BOOL,
                     (LPCWSTR cap_name, PSID **group_sids, DWORD *group_cnt, PSID **cap_sids, DWORD *cap_cnt),
                     (cap_name, group_sids, group_cnt, cap_sids, cap_cnt));
    if (!cap_name || !cap_name[0] || !group_sids || !group_cnt || !cap_sids || !cap_cnt) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    /* Windows 10 uppercases the UTF-16LE capability name before hashing with SHA-256. */
    nlen = vx_wcslen(cap_name);
    upper = (WCHAR *)HeapAlloc(GetProcessHeap(), 0, (nlen + 1) * sizeof(WCHAR));
    if (!upper) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return FALSE; }
    for (i = 0; i < nlen; i++) {
        WCHAR c = cap_name[i];
        upper[i] = (c >= 'a' && c <= 'z') ? (WCHAR)(c - 32) : c;
    }
    upper[nlen] = 0;
    if (!CryptAcquireContextW(&prov, NULL, NULL, PROV_RSA_AES, CRYPT_VERIFYCONTEXT) ||
        !CryptCreateHash(prov, CALG_SHA_256, 0, 0, &h) ||
        !CryptHashData(h, (const BYTE *)upper, (DWORD)(nlen * sizeof(WCHAR)), 0) ||
        !CryptGetHashParam(h, HP_HASHVAL, hash, &hlen, 0)) {
        HeapFree(GetProcessHeap(), 0, upper);
        if (h) CryptDestroyHash(h);
        if (prov) CryptReleaseContext(prov, 0);
        return FALSE;
    }
    HeapFree(GetProcessHeap(), 0, upper);
    CryptDestroyHash(h);
    CryptReleaseContext(prov, 0);
    /* Capability SID: S-1-15-3-1024-<8 SHA-256 DWORDs> (10 sub-authorities).
     * Group SID:      S-1-5-32-<8 SHA-256 DWORDs> (9 sub-authorities, matching Windows 10). */
    sid_cap = LocalAlloc(LPTR, GetSidLengthRequired(10));
    sid_grp = LocalAlloc(LPTR, GetSidLengthRequired(9));
    arr_cap = LocalAlloc(LPTR, sizeof(PSID));
    arr_grp = LocalAlloc(LPTR, sizeof(PSID));
    if (!sid_cap || !sid_grp || !arr_cap || !arr_grp) {
        if (sid_cap) LocalFree(sid_cap);
        if (sid_grp) LocalFree(sid_grp);
        if (arr_cap) LocalFree(arr_cap);
        if (arr_grp) LocalFree(arr_grp);
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    InitializeSid(sid_cap, &app_auth, 10);
    *GetSidSubAuthority(sid_cap, 0) = 3;
    *GetSidSubAuthority(sid_cap, 1) = 1024;
    for (i = 0; i < 8; i++)
        *GetSidSubAuthority(sid_cap, 2 + i) = ((const DWORD *)hash)[i];
    InitializeSid(sid_grp, &nt_auth, 9);
    *GetSidSubAuthority(sid_grp, 0) = 32;
    for (i = 0; i < 8; i++)
        *GetSidSubAuthority(sid_grp, 1 + i) = ((const DWORD *)hash)[i];
    arr_cap[0] = sid_cap;
    arr_grp[0] = sid_grp;
    *cap_sids = arr_cap;
    *cap_cnt = 1;
    *group_sids = arr_grp;
    *group_cnt = 1;
    return TRUE;
}

VX_EXPORT SC_HANDLE WINAPI vx_CreateServiceW(SC_HANDLE m, LPCWSTR name, LPCWSTR disp, DWORD access, DWORD type, DWORD start,
                                             DWORD err, LPCWSTR path, LPCWSTR group, LPDWORD tag, LPCWSTR deps,
                                             LPCWSTR user, LPCWSTR pw)
{
    if (boot_driver(type, start) && refuse_driver(name)) return NULL;
    prepare_service(type, path);
    return CreateServiceW(m, name, disp, access, type, start, err, path, group, tag, deps, user, pw);
}

VX_EXPORT SC_HANDLE WINAPI vx_CreateServiceA(SC_HANDLE m, LPCSTR name, LPCSTR disp, DWORD access, DWORD type, DWORD start,
                                             DWORD err, LPCSTR path, LPCSTR group, LPDWORD tag, LPCSTR deps,
                                             LPCSTR user, LPCSTR pw)
{
    if (boot_driver(type, start)) {
        WCHAR w[256] = L"";
        if (name) MultiByteToWideChar(CP_ACP, 0, name, -1, w, 256);
        if (refuse_driver(w)) return NULL;
    }
    prepare_service_a(type, path);
    return CreateServiceA(m, name, disp, access, type, start, err, path, group, tag, deps, user, pw);
}

/* "no change" for the type: ask the service what it is */
static BOOL service_is_driver(SC_HANDLE h, DWORD type)
{
    QUERY_SERVICE_CONFIGW *c;
    DWORD need = 0;
    BOOL r = TRUE;                                  /* unknown: careful */
    if (type != SERVICE_NO_CHANGE) return (type & (SERVICE_KERNEL_DRIVER | SERVICE_FILE_SYSTEM_DRIVER)) != 0;
    QueryServiceConfigW(h, NULL, 0, &need);
    if (need && (c = HeapAlloc(GetProcessHeap(), 0, need))) {
        if (QueryServiceConfigW(h, c, need, &need)) r = (c->dwServiceType & (SERVICE_KERNEL_DRIVER | SERVICE_FILE_SYSTEM_DRIVER)) != 0;
        HeapFree(GetProcessHeap(), 0, c);
    }
    return r;
}

VX_EXPORT BOOL WINAPI vx_ChangeServiceConfigW(SC_HANDLE h, DWORD type, DWORD start, DWORD err, LPCWSTR path, LPCWSTR group,
                                              LPDWORD tag, LPCWSTR deps, LPCWSTR user, LPCWSTR pw, LPCWSTR disp)
{
    if ((start == SERVICE_BOOT_START || start == SERVICE_SYSTEM_START) && service_is_driver(h, type) && refuse_driver(disp))
        return FALSE;
    if (path && !service_is_driver(h, type)) prepare_service(SERVICE_WIN32, path);
    return ChangeServiceConfigW(h, type, start, err, path, group, tag, deps, user, pw, disp);
}

VX_EXPORT BOOL WINAPI vx_ChangeServiceConfigA(SC_HANDLE h, DWORD type, DWORD start, DWORD err, LPCSTR path, LPCSTR group,
                                              LPDWORD tag, LPCSTR deps, LPCSTR user, LPCSTR pw, LPCSTR disp)
{
    if ((start == SERVICE_BOOT_START || start == SERVICE_SYSTEM_START) && service_is_driver(h, type) && refuse_driver(NULL))
        return FALSE;
    if (path && !service_is_driver(h, type)) prepare_service_a(SERVICE_WIN32, path);
    return ChangeServiceConfigA(h, type, start, err, path, group, tag, deps, user, pw, disp);
}

#if VX_OS < 602
/* Windows 8+: CheckTokenMembershipEx (flags: 0 or CTMF_INCLUDE_APPCONTAINER=1). */
VX_EXPORT BOOL WINAPI vx_CheckTokenMembershipEx(HANDLE tok, PSID sid, DWORD flags, PBOOL is_member)
{
    VX_TRACE("CheckTokenMembershipEx");
    if (flags & ~1u) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    return CheckTokenMembership(tok, sid, is_member);
}
#endif

#if VX_OS < 602
/* LsaLookupSids with options for accounts of Internet identity providers (Windows 8's
 * Microsoft accounts): without such accounts every option gives the same names. */
VX_EXPORT NTSTATUS WINAPI vx_LsaLookupSids2(PVOID policy, ULONG options, ULONG n, PSID *sids, PVOID *domains, PVOID *names)
{
    NTSTATUS (WINAPI *p)(PVOID, ULONG, PSID *, PVOID *, PVOID *) = (void *)vx_native(L"advapi32.dll", "LsaLookupSids");
    VX_TRACE("LsaLookupSids2");
    return p ? p(policy, n, sids, domains, names) : (NTSTATUS)0xC0000002;       /* STATUS_NOT_IMPLEMENTED */
}

/* Central access policies (Windows 8's Dynamic Access Control): none applies here */
VX_EXPORT NTSTATUS WINAPI vx_LsaGetAppliedCAPIDs(PVOID system, PSID **ids, ULONG *n)
{
    VX_TRACE("LsaGetAppliedCAPIDs");
    if (!ids || !n) return (NTSTATUS)0xC000000D;    /* STATUS_INVALID_PARAMETER */
    *ids = NULL;
    *n = 0;
    if (system) return (NTSTATUS)0xC00000BB;        /* another PC might have some: STATUS_NOT_SUPPORTED */
    return 0;
}
VX_EXPORT NTSTATUS WINAPI vx_LsaQueryCAPs(PSID *ids, ULONG n, PVOID *caps, ULONG *count)
{
    VX_TRACE("LsaQueryCAPs");
    if (!caps || !count || (n && !ids)) return (NTSTATUS)0xC000000D;
    *caps = NULL;
    *count = 0;
    return 0;
}

/* the next entry of an access list for app packages or a capability (S-1-15-2-...,
 * S-1-15-3-...): a file made on a newer Windows may have one */
VX_EXPORT BOOL WINAPI vx_GetAppContainerAce(PACL acl, DWORD from, PVOID *ace, DWORD *index)
{
    ACE_HEADER *h;
    DWORD i;
    VX_TRACE("GetAppContainerAce");
    if (!acl || !ace || !IsValidAcl(acl)) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    *ace = NULL;
    for (i = from; i < acl->AceCount && GetAce(acl, i, (void **)&h); i++) {
        const BYTE *sid = (BYTE *)h + sizeof(ACE_HEADER) + sizeof(ACCESS_MASK);
        if (h->AceType != ACCESS_ALLOWED_ACE_TYPE && h->AceType != ACCESS_DENIED_ACE_TYPE) continue;
        if (h->AceSize < sizeof(ACE_HEADER) + sizeof(ACCESS_MASK) + 12 || !sid[1]) continue;
        if (sid[2] || sid[3] || sid[4] || sid[5] || sid[6] || sid[7] != 15) continue;
        if (*(const DWORD *)(sid + 8) != 2 && *(const DWORD *)(sid + 8) != 3) continue;
        *ace = h;
        if (index) *index = i;
        return TRUE;
    }
    SetLastError(ERROR_NOT_FOUND);
    return FALSE;
}
#endif
