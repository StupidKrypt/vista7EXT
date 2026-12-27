/* vxauto - VistaExt's background service ("VistaExt service"): makes newly
 * installed or updated programs compatible without any user step, and is
 * where the on/off switch and the global Windows version are changed.
 *
 *   vxauto /install      create and start the service (setup does this)
 *   vxauto /uninstall    stop and remove it
 *   vxauto /remove       remove VistaExt from Windows (uninstall.cmd runs it)
 *   vxauto /scan         make every installed program compatible now
 *   vxauto /enable       switch VistaExt on       } also work without the
 *   vxauto /disable      switch VistaExt off      } service, e.g. in Safe
 *   vxauto /status       show the state           } Mode (as administrator)
 *   vxauto /setver <v>   the Windows version programs are told: WIN7, WIN8,
 *                        WIN81, WIN10, WIN11, REAL, or VER:10.0.26100[.sp]
 *   vxauto /setups 0|1   setup programs that run as they are are told the
 *                        chosen version too (1) or not (0, the default)
 *   vxauto /reports 0|1  automatic error reports (1, the default) or none
 *   vxauto /prepare <exe>  what a starting program asks (tests)
 *   vxauto /pipe <request> a request to the running service, as the tray
 *                        icon sends it (STATUS, ENABLE, DISABLE, SETVER <v>,
 *                        SETUPS 0|1, REPORTS 0|1, OPENWITH <program>); those
 *                        of the error reports are listed in reports.c
 *   vxauto /service      (run by the service manager)
 *
 * Programs: it watches Program Files, Program Files (x86) and every user's
 * AppData\Local and AppData\Roaming. When .exe/.dll files in a program's
 * folder change, it waits until the installer or updater has been quiet for
 * 20 s (after 3 s it already sets up the new programs that certainly need it:
 * an installer's last page offers to start one), then gives the folder the
 * recommended settings (unless the user saved some) and sets up the programs
 * that cannot start on this Windows by themselves - exactly what the VistaExt
 * window's Apply does. When a program is removed, what VistaExt kept for it is
 * removed too. "Set up" is an entry in the registry that makes Windows load
 * vxload.dll into the program; no program's file is ever changed.
 *
 * Setup programs: a single .exe that appears in a user's Downloads or
 * Desktop, in their Temp folder, or in Internet Explorer's download cache is
 * looked at 2 s after it was written. If it cannot run on this Windows
 * without VistaExt (it needs functions this Windows lacks, or its header asks
 * for a newer Windows), it is set up, so that a double-click starts it like on
 * the Windows it was made for. Programs that run as they are are left alone. A
 * program VistaExt runs asks the service (named pipe \\.\pipe\VistaExt,
 * "PREPARE") before it starts another one, so a setup's own helper programs,
 * unpacked a moment before, get the same.
 *
 * Switch: "off" takes VistaExt out of Windows without a restart: the Image
 * File Execution Options of the programs it runs, the Explorer entries and the
 * .msi handler go, and VistaExt's DLLs move from System32/SysWOW64 into a
 * subfolder (VistaExt.off) where no program finds them. Programs already
 * running keep what they loaded until they are closed. "on" reverses each
 * step. Each step can be repeated, and the service finishes an interrupted
 * switch when it starts.
 *
 * Safety: Windows' own folders and VistaExt's are skipped; a name Windows has
 * a program of is never registered; game folders and anti-cheat systems are
 * left alone; HKLM\SOFTWARE\VistaExt\Auto = 0 turns the automatic part off.
 * Every change is logged to %ProgramData%\VistaExt\VistaExt.log. */
#include "vxauto_int.h"
#include "../common/console.h"
#include "../common/private.h"
#include <wtsapi32.h>
#include <stdarg.h>
#ifndef WTS_SESSION_LOGON
#define WTS_SESSION_LOGON 5           /* winuser.h; missing from the Wine headers we build with */
#define WTS_SESSION_LOGOFF 6
typedef struct { DWORD cbSize, dwSessionId; } session_note;    /* winuser.h's WTSSESSION_NOTIFICATION */
#endif

SERVICE_STATUS_HANDLE g_ssh;
static SERVICE_STATUS g_ss;
HANDLE g_stop;

static HANDLE g_logon;        /* a user signed in: watch their folders (auto-reset) */

/* ---- diagnostics report (vxauto /report <file>, from vx-diagnostics.cmd) ------
 * Every program VistaExt runs, with: who chose it, its settings,
 * whether it would start on this Windows by itself (and if not, why), and
 * what VistaExt's check finds for it now. */
static HANDLE g_rep;

static void rep_line(void *ctx, const WCHAR *line)
{
    char u8[4400];
    DWORD w;
    int n = WideCharToMultiByte(CP_UTF8, 0, line, -1, u8, sizeof(u8) - 3, NULL, NULL);
    if (n <= 0 || g_rep == INVALID_HANDLE_VALUE) return;
    u8[n - 1] = '\r'; u8[n] = '\n';
    WriteFile(g_rep, u8, (DWORD)n + 1, &w, NULL);
}

static void rep_f(const WCHAR *fmt, ...)
{
    WCHAR m[2200];
    va_list ap;
    va_start(ap, fmt);
    wvsprintfW(m, fmt, ap);
    va_end(ap);
    rep_line(NULL, m);
}

static int diag_report(const WCHAR *file)
{
    static const WCHAR *keys[] = { VX_REG_ROOT L"\\Memory", VX_REG_PATCHED_LIST };
    static const WCHAR *what[] = { L"set up", L"its file was changed by an earlier version, and is put back once it is closed" };
    unsigned k;
    DWORD w;
    g_rep = CreateFileW(file, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, 0, NULL);
    if (g_rep == INVALID_HANDLE_VALUE) return 2;
    WriteFile(g_rep, "\xEF\xBB\xBF", 3, &w, NULL);
    rep_f(L"VistaExt is %s. Programs it runs or changed, and what it finds for them now.", vxp_enabled() ? L"on" : L"off");
    rep_f(L"");
    for (k = 0; k < 2; k++) {
        WCHAR *list = list_entries(keys[k]), *p;
        if (!list) continue;
        for (p = list; *p; p += vx_wcslen(p) + 1) {
            WCHAR why[400], layer[600] = L"";
            vxp_stats st = { 0 };
            BOOL ex = GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES;
            rep_f(L"%s", p);
            rep_f(L"  how: %s%s", what[k], k == 0 && vxp_user_registered(p) ? L", chosen by the user" :
                                         k == 0 && is_setup_registration(p) ? L", a setup (or watched: nothing of it changed)" : L"");
            if (!ex) { rep_f(L"  the file is gone"); rep_f(L""); continue; }
            vx_lookup_layer(p, layer, 600);
            rep_f(L"  settings: %s", layer[0] ? layer : L"(none of its own: the global ones)");
            if (is_exe_path(p)) {
                if (vxp_runs_natively(p, why, 400)) rep_f(L"  without VistaExt: it would start (nothing it needs at start is missing)");
                else rep_f(L"  without VistaExt: it would not start (%s)", why);
            }
            rep_f(L"  VistaExt's check now:");
            vxp_process_file(p, VXP_DRYRUN, rep_line, NULL, &st);
            rep_f(L"");
        }
        HeapFree(GetProcessHeap(), 0, list);
    }
    CloseHandle(g_rep);
    return 0;
}

/* ---- service plumbing ----------------------------------------------------- */
#define STOP_HINT 30000        /* at least one sign of life in this time while stopping */

static void report(DWORD state)
{
    static volatile LONG step;
    BOOL pending = state == SERVICE_START_PENDING || state == SERVICE_STOP_PENDING;
    g_ss.dwCheckPoint = pending ? (DWORD)InterlockedIncrement(&step) : 0;
    g_ss.dwWaitHint = pending ? STOP_HINT : 0;
    g_ss.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
    g_ss.dwCurrentState = state;
    g_ss.dwControlsAccepted = state == SERVICE_RUNNING ? SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN |
                                                         SERVICE_ACCEPT_SESSIONCHANGE : 0;
    SetServiceStatus(g_ssh, &g_ss);
}

static DWORD WINAPI handler(DWORD ctl, DWORD type, LPVOID data, LPVOID ctx)
{
    if (ctl == SERVICE_CONTROL_STOP || ctl == SERVICE_CONTROL_SHUTDOWN) {
        report(SERVICE_STOP_PENDING);
        SetEvent(g_stop);
    }
    if (ctl == SERVICE_CONTROL_SESSIONCHANGE && type == WTS_SESSION_LOGON && g_logon) SetEvent(g_logon);
    if (ctl == SERVICE_CONTROL_SESSIONCHANGE && type == WTS_SESSION_LOGOFF && data) signed_out(((session_note *)data)->dwSessionId);
    if (ctl == SERVICE_CONTROL_INTERROGATE) SetServiceStatus(g_ssh, &g_ss);
    return NO_ERROR;
}

static void init_common(void)
{
    WCHAR d[MAX_PATH];
    watch_init();
    if (!vx_shared_folder(VX_FOLDER_PROGRAMDATA, d)) GetWindowsDirectoryW(d, MAX_PATH);
    vx_wcscatn(d, L"\\VistaExt", MAX_PATH);
    CreateDirectoryW(d, NULL);
    log_init(d);
    /* msifix keeps its packages here, in a folder of their own for each user:
     * made by the service, so that no user owns the folder itself */
    vx_wcscatn(d, L"\\Packages", MAX_PATH);
    CreateDirectoryW(d, NULL);
    find_roots();
}

/* The DLLs build.sh links with --delayload into the service: loaded here, before it does anything for a user
 * (and kept loaded, so their first use later finds them). */
static void load_now(void)
{
    static const WCHAR *const dlls[] = { L"\\crypt32.dll", L"\\wintrust.dll", L"\\version.dll" };
    WCHAR p[MAX_PATH];
    UINT n = GetSystemDirectoryW(p, MAX_PATH - 20);
    unsigned i;
    if (!n || n >= MAX_PATH - 20) return;
    for (i = 0; i < sizeof(dlls) / sizeof(dlls[0]); i++) {
        vx_wcscpyn(p + n, dlls[i], 20);
        LoadLibraryW(p);
    }
}

static void WINAPI svc_main(DWORD argc, LPWSTR *argv)
{
    HANDLE th[64], hs[2];
    int nth = 0, i;
    /* HKEY_CURRENT_USER is the user the service works for at the moment, not
     * the first one it was asked for (their own settings count) */
    RegDisablePredefinedCache();
    g_ssh = RegisterServiceCtrlHandlerExW(SVC_NAME, handler, NULL);
    if (!g_ssh) return;
    report(SERVICE_START_PENDING);
    g_stop = CreateEventW(NULL, TRUE, FALSE, NULL);
    g_logon = CreateEventW(NULL, FALSE, FALSE, NULL);
    load_now();
    init_common();
    report(SERVICE_RUNNING);
    reports_clean();
    logf(L"service started (VistaExt is %s)", vxp_enabled() ? L"on" : L"off");
    reconcile();                                    /* finish an interrupted switch */
    review_if_due();                                /* after an update: this version's rules */
    lock();
    vxp_cleanup_missing(log_cb, NULL);              /* programs removed while it was not running */
    vxp_arrivals_end();                             /* new programs it was looking at when it stopped (scanned again) */
    vxp_redists(TRUE);
    unlock();
    reports_start();
    if ((th[nth] = CreateThread(NULL, 0, pipe_server, NULL, 0, NULL))) nth++;
    if ((th[nth] = CreateThread(NULL, 0, event_watch, NULL, 0, NULL))) nth++;   /* diagnostics */
    find_session_roots();                           /* signed-in users' real folders */
    watch_new(th, &nth, 62);
    if ((th[nth] = CreateThread(NULL, 0, worker, NULL, 0, NULL))) nth++;
    hs[0] = g_stop; hs[1] = g_logon;
    /* a user signed in: their real folders (a new profile, a moved Downloads) */
    while (WaitForMultipleObjects(2, hs, FALSE, INFINITE) == WAIT_OBJECT_0 + 1) {
        vx_private_again();                         /* (their name is not for logs and reports) */
        find_session_roots();
        watch_new(th, &nth, 63);
    }
    /* a program being changed is finished first, however long a slow disk
     * takes; everything else stops at once */
    for (i = 0; nth && i < 20 && WaitForMultipleObjects(nth, th, TRUE, STOP_HINT / 3) == WAIT_TIMEOUT; i++)
        report(SERVICE_STOP_PENDING);
    /* the same for a request (a program that asks to be set up): each has 10 s for its answer */
    for (i = 0; i < 150 && pipe_busy(); i++) { if (!(i % 10)) report(SERVICE_STOP_PENDING); Sleep(100); }
    for (i = 0; i < nth; i++) CloseHandle(th[i]);
    reports_stop();
    CloseHandle(g_stop);
    CloseHandle(g_logon);
    vxp_arrivals_end();                             /* (vxrun would ask a service that is not there) */
    logw(L"service stopped");
    report(SERVICE_STOPPED);
}

int install_service(BOOL on)
{
    SC_HANDLE m = OpenSCManagerW(NULL, NULL, SC_MANAGER_ALL_ACCESS), s;
    WCHAR exe[MAX_PATH + 2], cmd[MAX_PATH + 32];
    SERVICE_STATUS st;
    DWORD err;
    if (!m) { con_print(L"Cannot open the service manager (error %u). Run as administrator.\r\n", GetLastError()); return 2; }
    if (!on) {
        if ((s = OpenServiceW(m, SVC_NAME, SERVICE_ALL_ACCESS))) {
            int i;
            ControlService(s, SERVICE_CONTROL_STOP, &st);
            /* (it finishes the program it is changing: svc_main gives itself 200 s for that) */
            for (i = 0; QueryServiceStatus(s, &st) && st.dwCurrentState != SERVICE_STOPPED &&
                        i < (st.dwCurrentState == SERVICE_STOP_PENDING ? 420 : 60); i++) Sleep(500);
            DeleteService(s);
            CloseServiceHandle(s);
        }
        CloseServiceHandle(m);
        con_print(L"The VistaExt service is removed.\r\n");
        return 0;
    }
    GetModuleFileNameW(NULL, exe, MAX_PATH);
    wsprintfW(cmd, L"\"%s\" /service", exe);
    s = CreateServiceW(m, SVC_NAME, L"VistaExt service", SERVICE_ALL_ACCESS, SERVICE_WIN32_OWN_PROCESS,
                       SERVICE_AUTO_START, SERVICE_ERROR_NORMAL, cmd, NULL, NULL, NULL, NULL, NULL);
    if (!s && GetLastError() == ERROR_SERVICE_EXISTS && (s = OpenServiceW(m, SVC_NAME, SERVICE_ALL_ACCESS)))
        ChangeServiceConfigW(s, SERVICE_NO_CHANGE, SERVICE_AUTO_START, SERVICE_NO_CHANGE, cmd, NULL, NULL, NULL, NULL, NULL,
                             L"VistaExt service");          /* (an earlier version's path or name) */
    if (!s) {
        err = GetLastError();
        con_print(err == ERROR_SERVICE_MARKED_FOR_DELETE
                      ? L"The old VistaExt service is still being removed. Close the Services window, restart Windows and install again.\r\n"
                      : L"The VistaExt service could not be created (error %u).\r\n", err);
        CloseServiceHandle(m);
        return 2;
    }
    {
        SERVICE_DESCRIPTIONW d = { L"Makes newly installed and updated programs run on this Windows (VistaExt)." };
        /* NOT a delayed start: programs started right after signing in need
         * it (a setup's helpers are looked at before they start; the tray
         * icon's switch; programs installed in the first minutes), and its
         * own start is small (measured: running in 10-70 ms, 4 MB, no work
         * until something changes). Turned off explicitly, for an update
         * over a build that had it on. */
        SERVICE_DELAYED_AUTO_START_INFO dl = { FALSE };
        ChangeServiceConfig2W(s, SERVICE_CONFIG_DESCRIPTION, &d);
        ChangeServiceConfig2W(s, SERVICE_CONFIG_DELAYED_AUTO_START_INFO, &dl);
    }
    {
        /* After a crash: started again after 10 s, then after a minute, then
         * not any more that day - a file that makes it crash is met again at
         * each start. (The last action repeats: so it must be "none".) */
        SC_ACTION again[3] = { { SC_ACTION_RESTART, 10000 }, { SC_ACTION_RESTART, 60000 }, { SC_ACTION_NONE, 0 } };
        SERVICE_FAILURE_ACTIONSW fa = { 24 * 3600, NULL, NULL, 3, again };
        ChangeServiceConfig2W(s, SERVICE_CONFIG_FAILURE_ACTIONS, &fa);
    }
    err = StartServiceW(s, 0, NULL) ? 0 : GetLastError();
    CloseServiceHandle(s);
    CloseServiceHandle(m);
    if (err && err != ERROR_SERVICE_ALREADY_RUNNING) {
        con_print(L"The VistaExt service is installed but did not start (error %u). Restart Windows.\r\n", err);
        return 3;
    }
    con_print(L"The VistaExt service is installed and running.\r\n");
    return 0;
}

BOOL is_elevated(void)
{
    SID_IDENTIFIER_AUTHORITY nt = { SECURITY_NT_AUTHORITY };
    PSID admins = NULL;
    BOOL r = FALSE;
    if (AllocateAndInitializeSid(&nt, 2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_ADMINS, 0, 0, 0, 0, 0, 0, &admins)) {
        if (!CheckTokenMembership(NULL, admins, &r)) r = FALSE;
        FreeSid(admins);
    }
    return r;
}

static int print_status(void)
{
    WCHAR st[512];
    status_text(st, 512);
    con_write(st);
    return 0;
}

int wmain(int argc, WCHAR **argv)
{
    BOOL pause = argc > 2 && !vx_wcsicmp(argv[argc - 1], L"/pause");
    int r = 2;
    if (argc > 1 && !vx_wcsicmp(argv[1], L"/service")) {
        SERVICE_TABLE_ENTRYW t[] = { { SVC_NAME, svc_main }, { NULL, NULL } };
        return StartServiceCtrlDispatcherW(t) ? 0 : 1;
    }
    if (argc > 1 && !vx_wcsicmp(argv[1], L"/install")) return install_service(TRUE);
    if (argc > 1 && !vx_wcsicmp(argv[1], L"/uninstall")) return install_service(FALSE);
    if (argc > 1 && !vx_wcsicmp(argv[1], L"/remove")) return remove_all();
    if (argc > 1 && !vx_wcsicmp(argv[1], L"/status")) { init_common(); return print_status(); }
    if (argc > 2 && !vx_wcsicmp(argv[1], L"/pipe")) {
        /* a request to the running service, as the tray icon sends it */
        WCHAR req[1024] = L"", rep[1024];
        for (r = 2; r < argc; r++) {
            if (r > 2) vx_wcscatn(req, L" ", 1024);
            vx_wcscatn(req, argv[r], 1024);
        }
        /* a switch can take minutes (every program VistaExt changed) */
        if (!vx_pipe_call(req, rep, 1024, 600000, TRUE)) {
            con_print(L"error=the service did not answer (error %u)\r\n", GetLastError());
            return 1;
        }
        con_write(rep);
        return vx_wcsnicmp(rep, L"error=", 6) ? 0 : 1;
    }
    if (argc > 1 && !vx_wcsicmp(argv[1], L"/tidy")) {
        int later;
        if (!is_elevated()) { con_print(L"This needs administrator rights.\r\n"); r = 5; goto out; }
        g_stop = NULL;
        init_common();
        later = tidy();
        if (later) con_print(L"%d old file(s) are in use: deleted when Windows restarts.\r\n", later);
        r = 0;
        goto out;
    }
    if (argc > 1 && !vx_wcsicmp(argv[1], L"/diagdir")) {
        /* the diagnostics folder (diag.h): its path; "/diagdir report" also
         * makes a new report-<date>-<time> folder in it and prints that */
        WCHAR d[MAX_PATH], rd[MAX_PATH + 40];
        SYSTEMTIME st;
        if (!is_elevated() || !vx_diag_dir(d)) { con_print(L"The diagnostics folder needs administrator rights.\r\n"); r = 5; goto out; }
        if (argc > 2 && !vx_wcsicmp(argv[2], L"report")) {
            GetLocalTime(&st);
            wsprintfW(rd, L"%s\\report-%04u%02u%02u-%02u%02u%02u", d, st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
            if (!CreateDirectoryW(rd, NULL) && GetLastError() != ERROR_ALREADY_EXISTS) { r = 2; goto out; }
            con_print(L"%s\r\n", rd);
        } else con_print(L"%s\r\n", d);
        r = 0;
        goto out;
    }
    if (argc > 2 && !vx_wcsicmp(argv[1], L"/report")) {
        g_stop = NULL;
        init_common();
        r = diag_report(argv[2]);
        goto out;
    }
    if (argc > 1 && !vx_wcsicmp(argv[1], L"/review")) {
        if (!is_elevated()) { con_print(L"This needs administrator rights.\r\n"); r = 5; goto out; }
        g_stop = NULL;
        init_common();
        r = review() ? 3 : 0;
        con_print(r ? L"Some programs are in use: they are looked at again when the service starts.\r\n"
                    : L"Programs set up earlier were looked at again (log: %s).\r\n", g_logpath);
        goto out;
    }
    if (argc > 1 && (!vx_wcsicmp(argv[1], L"/enable") || !vx_wcsicmp(argv[1], L"/disable") ||
                     !vx_wcsicmp(argv[1], L"/setver") || !vx_wcsicmp(argv[1], L"/redists") || !vx_wcsicmp(argv[1], L"/scan") || !vx_wcsicmp(argv[1], L"/prepare") || !vx_wcsicmp(argv[1], L"/refused") ||
                     !vx_wcsicmp(argv[1], L"/setups") || !vx_wcsicmp(argv[1], L"/reports") ||
                     !vx_wcsicmp(argv[1], L"/auto") || !vx_wcsicmp(argv[1], L"/gpu") || !vx_wcsicmp(argv[1], L"/reset"))) {
        if (!is_elevated()) {
            con_print(L"This needs administrator rights: run it from an administrator command prompt.\r\n");
            r = 5;
            goto out;
        }
        g_stop = NULL;
        init_common();
        if (!vx_wcsicmp(argv[1], L"/redists")) {               /* what the service does when it starts and ends (tests) */
            vxp_redists(argc > 2 && argv[2][0] == '1');
            r = 0;
        } else if (!vx_wcsicmp(argv[1], L"/scan")) {
            con_print(L"Making installed programs compatible (log: %s) ...\r\n", g_logpath);
            scan_all();
            r = 0;
        } else if (!vx_wcsicmp(argv[1], L"/setver")) {
            if (argc < 3 || set_version(argv[2])) {
                con_print(L"usage: vxauto /setver WIN7|WIN8|WIN81|WIN10|WIN11|REAL|VER:<major>.<minor>.<build>[.<sp>]\r\n");
                r = 2;
            } else r = print_status();
        } else if (!vx_wcsicmp(argv[1], L"/setups")) {
            set_setups(argc > 2 && argv[2][0] == '1');
            r = print_status();
        } else if (!vx_wcsicmp(argv[1], L"/reports")) {
            set_reports(argc > 2 && argv[2][0] == '1');
            r = print_status();
        } else if (!vx_wcsicmp(argv[1], L"/auto")) {
            set_auto(argc > 2 && argv[2][0] == '1');
            r = print_status();
        } else if (!vx_wcsicmp(argv[1], L"/gpu")) {
            set_gpu(argc > 2 && argv[2][0] == '1');
            r = print_status();
        } else if (!vx_wcsicmp(argv[1], L"/reset")) {
            reset_defaults();
            r = print_status();
        } else if (!vx_wcsicmp(argv[1], L"/refused")) {
            /* /refused <exe> <its words>: what the service does once a program
             * that said them has closed (tests) */
            HANDLE tok = NULL;
            BOOL ok = argc > 3 && OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY | TOKEN_DUPLICATE | TOKEN_IMPERSONATE, &tok) &&
                      said_too_old(argv[2], argv[3], tok);
            if (tok) CloseHandle(tok);
            con_print(L"%d\r\n", ok ? 1 : 0);
            r = 0;
        } else if (!vx_wcsicmp(argv[1], L"/prepare")) {
            r = argc > 2 ? handle_single(argv[2], L"asked from the command line", FROM_NONE, FALSE) : -1;
            con_print(L"%d\r\n", r);
            r = r < 0 ? 1 : 0;
        } else {
            BOOL on = !vx_wcsicmp(argv[1], L"/enable");
            BOOL restart;
            con_print(on ? L"Switching VistaExt on...\r\n" : L"Switching VistaExt off...\r\n");
            restart = do_switch(on, FALSE);
            con_print(on ? L"VistaExt is on.\r\n" : L"VistaExt is off: Windows works as it does without VistaExt. "
                                                    L"Programs that are running keep it until they are closed.\r\n");
            if (restart) con_print(L"Restart Windows to finish (some files were in use).\r\n");
            con_print(L"Log: %s\r\n", g_logpath);
            r = restart ? 3 : 0;
        }
        goto out;
    }
    con_print(L"usage: vxauto /install | /uninstall | /scan | /enable | /disable | /status | /setver <version>\r\n");
out:
    if (pause) {
        HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
        WCHAR c;
        DWORD n;
        con_print(L"\r\nPress Enter to close this window.\r\n");
        ReadConsoleW(in, &c, 1, &n, NULL);
    }
    return r;
}
