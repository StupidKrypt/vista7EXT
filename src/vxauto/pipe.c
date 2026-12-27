/* pipe.c - the named pipe: requests of the tray icon, and of programs VistaExt runs
 * that are about to start another one. */
#include "../common/pipename.h"
#include "vxauto_int.h"
#include <sddl.h>

#define PIPE_NAME L"\\\\.\\pipe\\VistaExt"

static BOOL client_is_admin(HANDLE pipe)
{
    HANDLE tok = NULL;
    BYTE ubuf[256];
    TOKEN_GROUPS *g = NULL;
    DWORD got = 0, i;
    BOOL r = FALSE;
    SID_IDENTIFIER_AUTHORITY nt = { SECURITY_NT_AUTHORITY };
    PSID admins = NULL, system = NULL;
    if (!ImpersonateNamedPipeClient(pipe)) return FALSE;
    if (!OpenThreadToken(GetCurrentThread(), TOKEN_QUERY, TRUE, &tok)) tok = NULL;
    RevertToSelf();
    if (!tok) { logf(L"a change was asked for, but who asked could not be checked (error %u)", GetLastError()); return FALSE; }
    AllocateAndInitializeSid(&nt, 2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_ADMINS, 0, 0, 0, 0, 0, 0, &admins);
    AllocateAndInitializeSid(&nt, 1, SECURITY_LOCAL_SYSTEM_RID, 0, 0, 0, 0, 0, 0, 0, &system);
    /* an administrator, also while UAC runs their programs without the
     * rights (the group is then "deny only"): VistaExt's own switch, like a
     * driver's tray tool. The group list is as long as it is (a domain user
     * can be in hundreds): asked for its size first. */
    GetTokenInformation(tok, TokenGroups, NULL, 0, &got);
    if (admins && got && (g = HeapAlloc(GetProcessHeap(), 0, got)) && GetTokenInformation(tok, TokenGroups, g, got, &got))
        for (i = 0; i < g->GroupCount && !r; i++)
            if (EqualSid(g->Groups[i].Sid, admins) && (g->Groups[i].Attributes & (SE_GROUP_ENABLED | SE_GROUP_USE_FOR_DENY_ONLY)))
                r = TRUE;
    if (g) HeapFree(GetProcessHeap(), 0, g);
    if (!r && system && GetTokenInformation(tok, TokenUser, ubuf, sizeof(ubuf), &got)) r = EqualSid(((TOKEN_USER *)ubuf)->User.Sid, system);
    if (admins) FreeSid(admins);
    if (system) FreeSid(system);
    CloseHandle(tok);
    return r;
}

/* Is the program asking one VistaExt runs (or watches)? Only those
 * ask before a program they start (kernelvx, vxload, shellvx), so only those
 * may make the service set one up: anyone else could otherwise have any
 * program set up for every user of this PC. */
static BOOL client_is(HANDLE pipe, const WCHAR *copy, BOOL *itself, BOOL *told)
{
    ULONG pid = 0;
    HANDLE p;
    WCHAR img[MAX_PATH];
    DWORD n = MAX_PATH;
    BOOL ok = FALSE;
    if (!GetNamedPipeClientProcessId(pipe, &pid) || !(p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)))
        return FALSE;
    if (QueryFullProcessImageNameW(p, 0, img, &n)) {
        vx_real_path(img, img);
        ok = vxp_memory_registered(img);
        *told = ok && vxp_memory_setup(img);                   /* a setup that is told the version */
        *itself = *told && copy && vxp_same_setup(img, copy);
    }
    CloseHandle(p);
    return ok;
}

/* VistaExt's own vxrun, which Windows started in place of a program arriving
 * in Downloads or on the Desktop (vxp_arrive): it may ask about that program,
 * which the service looks at anyway a moment later. Nothing else is let in. */
static BOOL client_is_runner(HANDLE pipe)
{
    ULONG pid = 0;
    HANDLE p;
    WCHAR img[MAX_PATH];
    DWORD n = MAX_PATH;
    BOOL ok = FALSE;
    if (!GetNamedPipeClientProcessId(pipe, &pid) || !(p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)))
        return FALSE;
    if (QueryFullProcessImageNameW(p, 0, img, &n)) {
        vx_real_path(img, img);
        ok = vxp_is_runner(img);
    }
    CloseHandle(p);
    return ok;
}

BOOL client_runs_with_vistaext(HANDLE pipe)
{
    BOOL itself = FALSE, told = FALSE;
    return client_is(pipe, NULL, &itself, &told);
}

static BOOL client_is_low_integrity(HANDLE pipe)
{
    HANDLE tok = NULL;
    BYTE buf[128];
    DWORD got = 0;
    BOOL low = TRUE; /* fail closed if integrity cannot be verified */
    if (!ImpersonateNamedPipeClient(pipe)) return TRUE;
    if (OpenThreadToken(GetCurrentThread(), TOKEN_QUERY, TRUE, &tok)) {
        if (GetTokenInformation(tok, TokenIntegrityLevel, buf, sizeof(buf), &got)) {
            PSID sid = ((TOKEN_MANDATORY_LABEL *)buf)->Label.Sid;
            PUCHAR cnt = sid ? GetSidSubAuthorityCount(sid) : NULL;
            if (cnt && *cnt > 0 && *GetSidSubAuthority(sid, (DWORD)(*cnt - 1)) >= SECURITY_MANDATORY_MEDIUM_RID)
                low = FALSE;
        }
        CloseHandle(tok);
    }
    RevertToSelf();
    return low;
}

static void handle_request(HANDLE pipe, WCHAR *req, WCHAR *rep, SIZE_T cch)
{
    WCHAR *arg = req;
    while (*arg && *arg != ' ') arg++;
    if (*arg) *arg++ = 0;
    if (!vx_wcsicmp(req, L"STATUS")) { status_text(rep, cch); return; }
    if (reports_request(pipe, req, arg, rep, cch)) return;
    if (client_is_low_integrity(pipe)) {
        vx_wcscpyn(rep, L"error=access denied at low integrity\n", cch);
        return;
    }
    if (!vx_wcsicmp(req, L"PREPARE")) {
        /* "PREPARE [setup ]<path>": "setup" when the program asking was
         * registered as a setup program */
        int r = 0;
        BOOL from_setup = !vx_wcsnicmp(arg, L"setup ", 6), itself = FALSE, told = FALSE, ours, arriving;
        if (from_setup) arg += 6;
        ours = client_is(pipe, arg, &itself, &told);
        arriving = vxp_arriving(arg);
        if (!ours && !client_is_admin(pipe) && !(arriving && client_is_runner(pipe))) {
            logf(L"%s: asked about by a program VistaExt does not run; not looked at", arg);
            wsprintfW(rep, L"0\n");
            return;
        }
        if (vxp_enabled() && auto_on() && ImpersonateNamedPipeClient(pipe)) {
            /* A setup that is told the version (the user opened it with
             * VistaExt, or it refused this Windows): a helper it unpacked
             * just now is told it as well, whatever its name, unless it is
             * Microsoft's or a driver package (handle_single_ looks; a helper
             * not written in the last hour is not a part of it). NVIDIA's
             * setup unpacks NVAPP2\setup.exe, which checks the version
             * itself and refused 7 while only watched (a real PC, 2026-12-11). */
            itself = itself || told;
            r = handle_single(arg, from_setup ? L"started by a setup" : arriving ? L"new file, started at once" : L"about to start",
                              itself ? FROM_ITSELF : from_setup ? FROM_SETUP : ours ? FROM_PROGRAM : FROM_NONE, TRUE);
            RevertToSelf();
        }
        if (arriving) vxp_arrive(arg, FALSE);           /* looked at now */
        wsprintfW(rep, L"%d\n", r);
        return;
    }
    if (!vx_wcsicmp(req, L"LOOK")) {
        if (vxp_enabled() && auto_on() && client_runs_with_vistaext(pipe)) early_look(TRUE);
        wsprintfW(rep, L"0\n");
        return;
    }
    if (!vx_wcsicmp(req, L"ENABLE") || !vx_wcsicmp(req, L"DISABLE") || !vx_wcsicmp(req, L"SETVER") ||
        !vx_wcsicmp(req, L"SETUPS") || !vx_wcsicmp(req, L"REPORTS") || !vx_wcsicmp(req, L"OPENWITH") ||
        !vx_wcsicmp(req, L"AUTO") || !vx_wcsicmp(req, L"GPU") || !vx_wcsicmp(req, L"RESET")) {
        if (!client_is_admin(pipe)) { vx_wcscpyn(rep, L"error=only an administrator can change this\n", cch); return; }
        if (!vx_wcsicmp(req, L"OPENWITH")) { wsprintfW(rep, L"open=%d\n", open_with(pipe, arg)); return; }
        if (!vx_wcsicmp(req, L"REPORTS")) set_reports(arg[0] == '1');
        else if (!vx_wcsicmp(req, L"SETUPS")) set_setups(arg[0] == '1');
        else if (!vx_wcsicmp(req, L"AUTO")) set_auto(arg[0] == '1');
        else if (!vx_wcsicmp(req, L"GPU")) set_gpu(arg[0] == '1');
        else if (!vx_wcsicmp(req, L"RESET")) reset_defaults();
        else if (!vx_wcsicmp(req, L"SETVER")) {
            int r = set_version(arg);
            if (r == ERROR_INVALID_PARAMETER) { wsprintfW(rep, L"error=not a version VistaExt knows: %.60s\n", arg); return; }
            if (r) { wsprintfW(rep, L"error=the setting could not be saved (error %d)\n", r); return; }
        } else
            do_switch(!vx_wcsicmp(req, L"ENABLE"), FALSE);
        status_text(rep, cch);
        return;
    }
    vx_wcscpyn(rep, L"error=unknown request\n", cch);
}

/* the pipe is opened for overlapped I/O (so that the service can stop while
 * waiting for a client); each read and write waits for itself, <ms> at most */
static BOOL pipe_io(HANDLE h, void *buf, DWORD len, DWORD *done, BOOL write, DWORD ms)
{
    OVERLAPPED ov;
    BOOL ok;
    vx_memset(&ov, 0, sizeof(ov));
    if (!(ov.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL))) return FALSE;
    ok = write ? WriteFile(h, buf, len, NULL, &ov) : ReadFile(h, buf, len, NULL, &ov);
    if (!ok && GetLastError() == ERROR_IO_PENDING) {
        if (WaitForSingleObject(ov.hEvent, ms) != WAIT_OBJECT_0) CancelIo(h);
        ok = GetOverlappedResult(h, &ov, done, TRUE);
    } else if (ok) ok = GetOverlappedResult(h, &ov, done, TRUE);
    CloseHandle(ov.hEvent);
    return ok;
}

/* Requests being served: 64 at most, 16 of one program (one that opens the pipe and says nothing would
 * otherwise keep all others out). who: its process; 0: the place is free */
enum { CLIENTS = 64, OF_ONE = 16 };
static struct { HANDLE pipe; volatile LONG who; } g_client[CLIENTS];

BOOL pipe_busy(void)
{
    int i;
    for (i = 0; i < CLIENTS; i++) if (g_client[i].who) return TRUE;
    return FALSE;
}

static DWORD WINAPI pipe_client(LPVOID p)
{
    int me = (int)(INT_PTR)p;
    HANDLE h = g_client[me].pipe;
    WCHAR req[1024], rep[1024];
    DWORD got = 0, put;
    if (pipe_io(h, req, sizeof(req) - sizeof(WCHAR), &got, FALSE, 4000) && got >= sizeof(WCHAR)) {
        req[got / sizeof(WCHAR)] = 0;
        rep[0] = 0;
        handle_request(h, req, rep, 1024);
        log_close();
        /* the answer is thrown away when the pipe is disconnected, so the
         * client gets 10 s to read it and close its end (the read then ends);
         * FlushFileBuffers would wait for ever for one that never reads */
        if (pipe_io(h, rep, (DWORD)((vx_wcslen(rep) + 1) * sizeof(WCHAR)), &put, TRUE, 10000))
            pipe_io(h, req, sizeof(req), &got, FALSE, 10000);
    }
    DisconnectNamedPipe(h);
    CloseHandle(h);
    InterlockedExchange(&g_client[me].who, 0);
    return 0;
}

/* Several instances wait for a client at the same time, so that programs
 * starting at the same moment (a browser's helpers) need not wait for the
 * next one to be made. */
#define LISTENING 4
typedef struct { HANDLE pipe; OVERLAPPED ov; BOOL waiting; } listener;

/* each request on its own thread: a switch takes a moment, and programs that
 * are starting must not wait behind it */
static void serve(HANDLE h)
{
    HANDLE th = NULL;
    ULONG pid = 0;
    int i, place = -1, same = 0;
    if (!GetNamedPipeClientProcessId(h, &pid) || !pid) pid = ~0u;
    for (i = 0; i < CLIENTS; i++) {                      /* (only this thread gives places out) */
        if (!g_client[i].who) place = i;
        else if (g_client[i].who == (LONG)pid) same++;
    }
    if (place >= 0 && same < OF_ONE) {
        g_client[place].pipe = h;
        InterlockedExchange(&g_client[place].who, (LONG)pid);
        if ((th = CreateThread(NULL, 0, pipe_client, (void *)(INT_PTR)place, 0, NULL))) { CloseHandle(th); return; }
        InterlockedExchange(&g_client[place].who, 0);
    }
    DisconnectNamedPipe(h);
    CloseHandle(h);
}

/* a new instance, waiting; FALSE: none can be made now */
static BOOL listen_again(listener *l, SECURITY_ATTRIBUTES *sa, BOOL first)
{
    for (;;) {
        l->pipe = CreateNamedPipeW(PIPE_NAME, PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | (first ? FILE_FLAG_FIRST_PIPE_INSTANCE : 0),
                                   PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | 0x8 /* reject remote */,
                                   PIPE_UNLIMITED_INSTANCES, 2048, 2048, 0, sa);
        if (l->pipe == INVALID_HANDLE_VALUE) return FALSE;
        ResetEvent(l->ov.hEvent);
        if (!ConnectNamedPipe(l->pipe, &l->ov)) {
            DWORD e = GetLastError();
            if (e == ERROR_IO_PENDING) return l->waiting = TRUE;
            if (e != ERROR_PIPE_CONNECTED) { CloseHandle(l->pipe); return FALSE; }
        }
        serve(l->pipe);                              /* a client was there already */
        first = FALSE;
    }
}

DWORD WINAPI pipe_server(LPVOID unused)
{
    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, FALSE };
    listener l[LISTENING];
    HANDLE hs[LISTENING + 1];
    BOOL first = TRUE, said = FALSE;
    DWORD w, x;
    int i;
    /* owned by SYSTEM (clients check that before they send anything, see
     * src/common/pipeclient.c); SYSTEM and administrators; any signed-in
     * user may ask (the requests check who is asking), including low-integrity
     * Chromium/Electron children via S:(ML;;NW;;;LW). Ask, not answer: users
     * cannot add an instance (pipename.h). */
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"O:SYD:(A;;GA;;;SY)(A;;GA;;;BA)(A;;" VX_PIPE_ASK_SDDL L";;;AU)S:(ML;;NW;;;LW)", SDDL_REVISION_1,
                                                              &sa.lpSecurityDescriptor, NULL)) return 0;
    vx_memset(l, 0, sizeof(l));
    hs[LISTENING] = g_stop;
    for (i = 0; i < LISTENING; i++) if (!(hs[i] = l[i].ov.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL))) return 0;
    do {
        BOOL all = TRUE;
        for (i = 0; i < LISTENING; i++) {
            if (l[i].waiting) continue;
            /* the first instance must be the first of that name: one that is
             * there already is not VistaExt's (the clients refuse it anyway) */
            if (listen_again(&l[i], &sa, first)) { first = FALSE; continue; }
            ResetEvent(hs[i]);
            all = FALSE;
            if (first) {
                if (!said) logf(L"another program holds VistaExt's pipe name (error %u); tried again every second", GetLastError());
                said = TRUE;
                break;
            }
        }
        w = WaitForMultipleObjects(LISTENING + 1, hs, FALSE, all ? INFINITE : 1000);
        if (w < WAIT_OBJECT_0 + LISTENING) {
            i = (int)(w - WAIT_OBJECT_0);
            ResetEvent(hs[i]);
            l[i].waiting = FALSE;
            if (GetOverlappedResult(l[i].pipe, &l[i].ov, &x, FALSE)) serve(l[i].pipe);
            else CloseHandle(l[i].pipe);
        }
    } while (w != WAIT_OBJECT_0 + LISTENING && w != WAIT_FAILED);
    for (i = 0; i < LISTENING; i++) {
        if (l[i].waiting) {
            CancelIo(l[i].pipe);
            GetOverlappedResult(l[i].pipe, &l[i].ov, &x, TRUE);
            CloseHandle(l[i].pipe);
        }
        CloseHandle(hs[i]);
    }
    LocalFree(sa.lpSecurityDescriptor);
    return 0;
}
