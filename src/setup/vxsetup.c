/* VistaExtSetup.exe - installs or removes VistaExt.
 *
 *   VistaExtSetup.exe              the setup wizard:
 *                                  0. if VistaExt is installed already: its
 *                                     version, and Update (or Reinstall) or
 *                                     Uninstall,
 *                                  1. a warning (Accept / Decline: Decline
 *                                     changes nothing; not for an update),
 *                                  2. backup: a System Restore point (checked
 *                                     by default) and a way to Windows Backup,
 *                                  3. install: the build for this Windows and
 *                                     architecture, the service, the tray
 *                                     icon and its autostart,
 *                                  4. finish: start the tray icon now.
 *   VistaExtSetup.exe /uninstall   remove (Programs and Features and the Start
 *                                  menu run this): a warning that lists the
 *                                  programs that need VistaExt (they stay
 *                                  installed but stop starting), then a System
 *                                  Restore point, then VistaExt is switched
 *                                  off, then every file it added is removed
 *   /quiet                         no screens, no questions (deployment, tests);
 *                                  /restorepoint makes the restore point there too
 *   /noauto                        install without the VistaExt service
 *
 * The release folder is packed at the end of this file (tools/mkpayload.py:
 * entries "u16 path length, UTF-16 path, u32 size, data", then a trailer
 * "VXPAYLD2" + u64 offset of the first entry). Installing unpacks it to a
 * temporary folder and runs its install.cmd /quiet, hidden; its output is
 * kept as %ProgramData%\VistaExt\setup.log. Nothing is unpacked or changed
 * before the user has accepted the warning and chosen the backup. */
#include "../common/vx.h"
#include "../common/diag.h"
#include <sddl.h>
#include "../common/userrun.h"
#include "../common/ui.h"
#include "../common/prereq.h"
#include <commctrl.h>
#include <shlobj.h>
#include <shellapi.h>
#include <objbase.h>
#include <exdisp.h>
#include <shldisp.h>
#include <servprov.h>
#include <shlguid.h>

/* this release; build.sh checks that it matches version.rci and
 * install.cmd's DisplayVersion */
#define VX_THIS_VERSION L"1.3.1"
#define VX_ARP_KEY L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\VistaExt"

static BOOL g_quiet;
static HWND g_wnd;
static WCHAR g_log[MAX_PATH];
static const WCHAR *TITLE = L"VistaExt Setup";

static void msg(const WCHAR *text, UINT icon)
{
    if (!g_quiet) MessageBoxW(g_wnd, text, TITLE, icon | MB_SETFOREGROUND);
}

/* ---- a small "please wait" window (uninstall) ------------------------------------ */
static HWND g_progtext;
static void show_progress(const WCHAR *text)
{
    const int W = 450, H = 100, PAD = 16;
    if (g_quiet) return;
    if (g_wnd && g_progtext) { SetWindowTextW(g_progtext, text); UpdateWindow(g_wnd); return; }
    g_wnd = CreateWindowExW(WS_EX_DLGMODALFRAME | WS_EX_TOPMOST, L"STATIC", TITLE, WS_POPUP | WS_CAPTION, 0, 0, 0, 0,
                            NULL, NULL, GetModuleHandleW(NULL), NULL);
    if (!g_wnd) return;
    g_progtext = ui_add(g_wnd, L"STATIC", text, WS_VISIBLE | SS_CENTER, 0, PAD, PAD, W - 2 * PAD, H - 2 * PAD, -1,
                        ui_font(100, FALSE));
    ui_fit_and_center(g_wnd, W, H);
    ShowWindow(g_wnd, SW_SHOWNORMAL);
    UpdateWindow(g_wnd);
}

static void close_progress(void)
{
    if (g_wnd) DestroyWindow(g_wnd);
    g_wnd = g_progtext = NULL;
}

/* wait for a process while keeping the window responsive */
static DWORD wait_pumping(HANDLE h)
{
    DWORD code = 1;
    MSG m;
    while (MsgWaitForMultipleObjects(1, &h, FALSE, INFINITE, QS_ALLINPUT) != WAIT_OBJECT_0)
        while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
    GetExitCodeProcess(h, &code);
    return code;
}

/* run a command line hidden, output to g_log (appended, or a new log) */
static DWORD run_hidden(WCHAR *cmd, BOOL append)
{
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
    HANDLE out = CreateFileW(g_log, append ? FILE_APPEND_DATA : GENERIC_WRITE, FILE_SHARE_READ, &sa,
                             append ? OPEN_ALWAYS : CREATE_ALWAYS, 0, NULL), nul;
    DWORD code;
    nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, NULL);
    vx_memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdInput = nul;
    si.hStdOutput = si.hStdError = out;
    if (!CreateProcessW(NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        if (out != INVALID_HANDLE_VALUE) CloseHandle(out);
        if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
        return 9009;
    }
    CloseHandle(pi.hThread);
    code = wait_pumping(pi.hProcess);
    CloseHandle(pi.hProcess);
    if (out != INVALID_HANDLE_VALUE) CloseHandle(out);
    if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
    return code;
}

/* "cmd /c <script> <args>" (a new log, or appended to it) */
static DWORD run_script_ex(const WCHAR *script, const WCHAR *args, BOOL append)
{
    WCHAR cmd[MAX_PATH * 3], sys[MAX_PATH];
    GetSystemDirectoryW(sys, MAX_PATH);
    wsprintfW(cmd, L"\"%s\\cmd.exe\" /c \"\"%s\" %s\"", sys, script, args);
    return run_hidden(cmd, append);
}

static DWORD run_script(const WCHAR *script, const WCHAR *args) { return run_script_ex(script, args, FALSE); }

/* the first log line containing <what>, as text (the whole log is read:
 * the summary lines come last, after one line per file) */
static BOOL log_line(const char *what, WCHAR *out, int cch)
{
    HANDLE h = CreateFileW(g_log, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    DWORD size, got = 0, i, wl = (DWORD)vx_strlen(what);
    char *buf;
    BOOL ok = FALSE;
    out[0] = 0;
    if (h == INVALID_HANDLE_VALUE) return FALSE;
    size = GetFileSize(h, NULL);
    if (size == INVALID_FILE_SIZE || size > (16u << 20) || !(buf = HeapAlloc(GetProcessHeap(), 0, size + 1))) {
        CloseHandle(h);
        return FALSE;
    }
    if (!ReadFile(h, buf, size, &got, NULL)) got = 0;
    CloseHandle(h);
    buf[got] = 0;
    for (i = 0; i + wl <= got && !ok; i++) {
        if (memcmp(buf + i, what, wl)) continue;
        {
            DWORD s = i, e = i;
            while (s && buf[s - 1] != '\n') s--;
            while (e < got && buf[e] != '\r' && buf[e] != '\n') e++;
            while (s < e && buf[s] == ' ') s++;
            buf[e] = 0;
            MultiByteToWideChar(CP_OEMCP, 0, buf + s, -1, out, cch);
            ok = TRUE;
        }
    }
    HeapFree(GetProcessHeap(), 0, buf);
    return ok;
}

/* ---- payload ------------------------------------------------------------------ */
static BOOL make_dirs(WCHAR *path)          /* creates the folders of a file path */
{
    WCHAR *p;
    for (p = path + 3; *p; p++)
        if (*p == '\\') { *p = 0; CreateDirectoryW(path, NULL); *p = '\\'; }
    return TRUE;
}

static BOOL extract(const WCHAR *dest)
{
    WCHAR self[MAX_PATH], path[MAX_PATH * 2];
    HANDLE f, o;
    LARGE_INTEGER sz, pos;
    char tail[16];
    ULONGLONG off;
    DWORD got;
    BYTE *buf = HeapAlloc(GetProcessHeap(), 0, 1 << 20);
    BOOL ok = FALSE;
    if (!buf) return FALSE;
    GetModuleFileNameW(NULL, self, MAX_PATH);
    f = CreateFileW(self, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) goto done;
    GetFileSizeEx(f, &sz);
    pos.QuadPart = sz.QuadPart - 16;
    SetFilePointerEx(f, pos, NULL, FILE_BEGIN);
    if (!ReadFile(f, tail, 16, &got, NULL) || got != 16 || memcmp(tail, "VXPAYLD2", 8)) goto done;
    off = *(ULONGLONG *)(tail + 8);
    pos.QuadPart = (LONGLONG)off;
    SetFilePointerEx(f, pos, NULL, FILE_BEGIN);
    for (;;) {
        WORD pl;
        DWORD size, left;
        WCHAR rel[MAX_PATH];
        if (!ReadFile(f, &pl, 2, &got, NULL) || got != 2) goto done;
        if (!pl) break;
        if (pl >= MAX_PATH || !ReadFile(f, rel, pl * 2, &got, NULL) || got != pl * 2u) goto done;
        rel[pl] = 0;
        if (!ReadFile(f, &size, 4, &got, NULL) || got != 4) goto done;
        wsprintfW(path, L"%s\\%s", dest, rel);
        make_dirs(path);
        if (size == 0xFFFFFFFF) {           /* the same file as an earlier one: copy that */
            WCHAR same[MAX_PATH], from[MAX_PATH * 2];
            if (!ReadFile(f, &pl, 2, &got, NULL) || got != 2 || !pl || pl >= MAX_PATH ||
                !ReadFile(f, same, pl * 2, &got, NULL) || got != pl * 2u) goto done;
            same[pl] = 0;
            wsprintfW(from, L"%s\\%s", dest, same);
            if (!CopyFileW(from, path, FALSE)) goto done;
            continue;
        }
        o = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
        if (o == INVALID_HANDLE_VALUE) goto done;
        for (left = size; left; ) {
            DWORD n = left > (1u << 20) ? (1u << 20) : left, put;
            if (!ReadFile(f, buf, n, &got, NULL) || got != n || !WriteFile(o, buf, n, &put, NULL)) { CloseHandle(o); goto done; }
            left -= n;
        }
        CloseHandle(o);
    }
    ok = TRUE;
done:
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    HeapFree(GetProcessHeap(), 0, buf);
    return ok;
}

static void remove_tree(const WCHAR *dir)
{
    WCHAR pat[MAX_PATH * 2], p[MAX_PATH * 2];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    wsprintfW(pat, L"%s\\*", dir);
    if ((h = FindFirstFileW(pat, &fd)) != INVALID_HANDLE_VALUE) {
        do {
            if (fd.cFileName[0] == '.' && (!fd.cFileName[1] || (fd.cFileName[1] == '.' && !fd.cFileName[2]))) continue;
            wsprintfW(p, L"%s\\%s", dir, fd.cFileName);
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
                RemoveDirectoryW(p);                      /* a link: only the link goes, never what it points to */
            else if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) remove_tree(p);
            else { SetFileAttributesW(p, FILE_ATTRIBUTE_NORMAL); DeleteFileW(p); }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    RemoveDirectoryW(dir);
}

/* A new folder in <base> only SYSTEM and Administrators can change (owner
 * Administrators, nothing inherited from Temp): what the setup unpacks and
 * then runs as administrator cannot be swapped by a program running without
 * those rights in the meantime. A name that exists already is never used.
 * FALSE: none could be made. */
static BOOL private_dir(const WCHAR *base, const WCHAR *prefix, WCHAR *out)
{
    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, FALSE };
    BOOL ok = FALSE;
    int i;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"O:BAD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)", SDDL_REVISION_1,
                                                              &sa.lpSecurityDescriptor, NULL)) return FALSE;
    for (i = 0; i < 16 && !ok; i++) {
        wsprintfW(out, L"%s%s.%u.%u", base, prefix, GetCurrentProcessId(), GetTickCount() + (DWORD)i);
        ok = CreateDirectoryW(out, &sa);
    }
    LocalFree(sa.lpSecurityDescriptor);
    return ok;
}

/* ---- checks ------------------------------------------------------------------ */
/* Vista needs Service Pack 2 and 7 needs Service Pack 1: VistaExt's DLLs are
 * made for those. FALSE, and what to do, if it is missing. */
static BOOL service_pack_ok(WCHAR *why, SIZE_T cch)
{
    RTL_OSVERSIONINFOEXW v;
    LONG (WINAPI *get)(RTL_OSVERSIONINFOEXW *) =
        (LONG (WINAPI *)(RTL_OSVERSIONINFOEXW *))(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
    vx_memset(&v, 0, sizeof(v));
    v.dwOSVersionInfoSize = sizeof(v);
    if (!get || get(&v) || v.dwMajorVersion != 6) return TRUE;
    if (v.dwMinorVersion == 0 && v.wServicePackMajor < 2)
        vx_wcscpyn(why, L"VistaExt needs Windows Vista with Service Pack 2, which is not installed on this PC.\n\n"
                        L"Install Service Pack 2 (KB948465), then run this setup again. Service Pack 1 has to be "
                        L"installed before it.\n\nNothing was changed.", cch);
    else if (v.dwMinorVersion == 1 && v.wServicePackMajor < 1)
        vx_wcscpyn(why, L"VistaExt needs Windows 7 with Service Pack 1, which is not installed on this PC.\n\n"
                        L"Install Service Pack 1 (KB976932), then run this setup again.\n\nNothing was changed.", cch);
    else return TRUE;
    return FALSE;
}

static void setup_log_path(void)
{
    WCHAR d[MAX_PATH];
    if (!vx_shared_folder(VX_FOLDER_PROGRAMDATA, d)) GetTempPathW(MAX_PATH, d);
    vx_wcscatn(d, L"\\VistaExt", MAX_PATH);
    CreateDirectoryW(d, NULL);
    wsprintfW(g_log, L"%s\\setup.log", d);
}

/* VistaExt's folder (the 64-bit Program Files on 64-bit Windows) */
static void vx_folder(WCHAR *out)
{
    GetEnvironmentVariableW(L"ProgramW6432", out, MAX_PATH) || GetEnvironmentVariableW(L"ProgramFiles", out, MAX_PATH);
    vx_wcscatn(out, L"\\VistaExt", MAX_PATH);
}

/* Is VistaExt installed? Its version from Programs and Features
 * ("1.3.0 (Beta 1.3)"), or "" if that entry is missing but its files are there */
static BOOL installed_version(WCHAR *ver, DWORD cch)
{
    HKEY k;
    WCHAR p[MAX_PATH + 20];
    BOOL found = FALSE;
    ver[0] = 0;
    if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_ARP_KEY, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) {
        DWORD t = 0, n = (cch - 1) * sizeof(WCHAR);
        if (RegQueryValueExW(k, L"DisplayVersion", NULL, &t, (BYTE *)ver, &n) || t != REG_SZ) ver[0] = 0;
        else ver[n / sizeof(WCHAR) < cch ? n / sizeof(WCHAR) : cch - 1] = 0;
        RegCloseKey(k);
        found = TRUE;
    }
    vx_folder(p);
    vx_wcscatn(p, L"\\uninstall.cmd", MAX_PATH + 20);
    if (GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES) found = TRUE;
    return found;
}

/* "1.0.0 (Beta 1)" against "1.3.0": <0 older, 0 the same, >0 newer; an
 * unreadable version counts as older */
static int cmp_version(const WCHAR *a, const WCHAR *b)
{
    int i;
    for (i = 0; i < 4; i++) {
        unsigned x = 0, y = 0;
        BOOL hx = FALSE;
        while (*a >= '0' && *a <= '9') { x = x * 10 + (unsigned)(*a++ - '0'); hx = TRUE; }
        while (*b >= '0' && *b <= '9') y = y * 10 + (unsigned)(*b++ - '0');
        if (!hx && i == 0) return -1;
        if (x != y) return x < y ? -1 : 1;
        if (*a == '.') a++;
        if (*b == '.') b++;
    }
    return 0;
}

/* Files the log says a running program still had (install: "<name>.vxoldN",
 * the old copy an update set aside; uninstall: VistaExt's files): deleted
 * when Windows restarts. With <and_off>, also the copy the switch moves into
 * VistaExt.off at the restart (switched off just before, while in use). The
 * paths in the log are the 64-bit ones, and this setup is 32-bit: file
 * system redirection is off meanwhile. Returns how many. */
static int delete_logged_at_restart(const char *key, BOOL and_off)
{
    HANDLE h = CreateFileW(g_log, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    DWORD size = h != INVALID_HANDLE_VALUE ? GetFileSize(h, NULL) : 0, got = 0, i, kl = (DWORD)vx_strlen(key);
    char *b = size && size < (8u << 20) ? HeapAlloc(GetProcessHeap(), 0, size + 1) : NULL;
    int later = 0;
    BOOL (WINAPI *off)(PVOID *) = (BOOL (WINAPI *)(PVOID *))(void *)GetProcAddress(GetModuleHandleW(L"kernel32.dll"),
                                                                                "Wow64DisableWow64FsRedirection");
    BOOL (WINAPI *on)(PVOID) = (BOOL (WINAPI *)(PVOID))(void *)GetProcAddress(GetModuleHandleW(L"kernel32.dll"),
                                                                           "Wow64RevertWow64FsRedirection");
    PVOID redir = NULL;
    BOOL wow = FALSE;
    IsWow64Process(GetCurrentProcess(), &wow);
    if (wow && off && !off(&redir)) wow = FALSE;
    if (b && ReadFile(h, b, size, &got, NULL)) {
        b[got] = 0;
        for (i = 0; i + kl < got; i++) {
            DWORD e;
            WCHAR w[MAX_PATH], o[MAX_PATH + 20];
            if (memcmp(b + i, key, kl)) continue;
            i += kl;
            for (e = i; e < got && b[e] != '\r' && b[e] != '\n'; e++) ;
            b[e] = 0;
            if (MultiByteToWideChar(CP_OEMCP, 0, b + i, -1, w, MAX_PATH) && MoveFileExW(w, NULL, MOVEFILE_DELAY_UNTIL_REBOOT)) {
                later++;
                if (and_off) {
                    SIZE_T n = vx_wcslen(w);
                    while (n && w[n - 1] != '\\') n--;
                    /* (not for a file that is in VistaExt.off already) */
                    if (n >= 14 && !vx_wcsnicmp(w + n - 14, L"\\VistaExt.off\\", 14)) n = 0;
                    if (n) {
                        vx_memcpy(o, w, n * sizeof(WCHAR));
                        o[n] = 0;
                        vx_wcscatn(o, L"VistaExt.off\\", MAX_PATH + 20);
                        vx_wcscatn(o, w + n, MAX_PATH + 20);
                        MoveFileExW(o, NULL, MOVEFILE_DELAY_UNTIL_REBOOT);
                    }
                }
            }
            i = e;
        }
    }
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    if (b) HeapFree(GetProcessHeap(), 0, b);
    if (wow && on) on(redir);
    return later;
}

/* ---- the install --------------------------------------------------------------- */
typedef struct {
    BOOL noauto;
    DWORD code;              /* install.cmd's exit code (0: done, 1: nothing changed, 2: some files
                              * could not be replaced); 5: unpacking failed, nothing changed */
    WCHAR line[300];         /* its summary line */
    int inuse;               /* files in use, replaced: the old copies go at the restart */
    BOOL noservice;          /* the service could not be set up or started */
    BOOL off;                /* VistaExt was switched off before this update, and stays off */
    WCHAR offline[300];
} install_job;

static DWORD WINAPI install_thread(LPVOID p)
{
    install_job *j = p;
    WCHAR tmp[MAX_PATH], dir[MAX_PATH], script[MAX_PATH + 32], self[MAX_PATH], to[MAX_PATH + 32];
    setup_log_path();
    GetTempPathW(MAX_PATH, tmp);
    if (!private_dir(tmp, L"VistaExtSetup", dir)) { j->code = 5; return 0; }
    if (!extract(dir)) { remove_tree(dir); j->code = 5; return 0; }
    /* a copy of this setup goes with it, for uninstalling from Programs and Features */
    GetModuleFileNameW(NULL, self, MAX_PATH);
    wsprintfW(to, L"%s\\VistaExtSetup.exe", dir);
    CopyFileW(self, to, FALSE);
    wsprintfW(script, L"%s\\install.cmd", dir);
    j->code = run_script(script, j->noauto ? L"/quiet /force /noauto" : L"/quiet /force");
    remove_tree(dir);
    log_line("file(s) added", j->line, 300);
    j->noservice = log_line("service is not running", j->offline, 300);
    /* an update: the old copies running programs still have go at the restart */
    j->inuse = delete_logged_at_restart("old copy deleted at restart: ", FALSE);
    j->off = log_line("is switched off", j->offline, 300);
    return 0;
}

/* ---- System Restore ---------------------------------------------------------------- */
/* srrestoreptapi.h's structures, which are byte-packed */
#pragma pack(push, 1)
typedef struct { DWORD dwEventType, dwRestorePtType; INT64 llSequenceNumber; WCHAR szDescription[256]; } rp_info;
typedef struct { DWORD nStatus; INT64 llSequenceNumber; } rp_status;
#pragma pack(pop)
typedef BOOL (WINAPI *srset_fn)(rp_info *, rp_status *);
static INT64 g_rp_seq;
static srset_fn g_srset;
static BOOL g_rp_uninstall;   /* the restore point is for removing VistaExt */

/* 0: done; otherwise a Windows error code. At the end (not <begin>), a
 * restore point that is not worth keeping (nothing was changed) is deleted:
 * that is what CANCELLED_OPERATION does. */
static DWORD restore_point(BOOL begin, BOOL keep)
{
    rp_info ri;
    rp_status st;
    if (!g_srset) {
        WCHAR p[MAX_PATH];
        HMODULE h = NULL;
        UINT n = GetSystemDirectoryW(p, MAX_PATH);          /* System32's, never one next to the setup */
        if (n && n < MAX_PATH - 16) { vx_wcscatn(p, L"\\srclient.dll", MAX_PATH); h = LoadLibraryW(p); }
        if (!h || !(g_srset = (srset_fn)(void *)GetProcAddress(h, "SRSetRestorePointW"))) return ERROR_SERVICE_DISABLED;
    }
    vx_memset(&ri, 0, sizeof(ri));
    vx_memset(&st, 0, sizeof(st));
    ri.dwEventType = begin ? 100 /* BEGIN_SYSTEM_CHANGE */ : 101 /* END_SYSTEM_CHANGE */;
    ri.dwRestorePtType = keep ? (g_rp_uninstall ? 1 /* APPLICATION_UNINSTALL */ : 0 /* APPLICATION_INSTALL */)
                            : 13 /* CANCELLED_OPERATION */;
    if (begin) ri.dwRestorePtType = g_rp_uninstall ? 1 : 0;
    ri.llSequenceNumber = begin ? 0 : g_rp_seq;
    vx_wcscpyn(ri.szDescription, g_rp_uninstall ? L"Before removing VistaExt" : L"Before installing VistaExt", 256);
    if (!g_srset(&ri, &st)) return st.nStatus ? st.nStatus : ERROR_GEN_FAILURE;
    if (begin) g_rp_seq = st.llSequenceNumber;
    return 0;
}

static const WCHAR *rp_reason(DWORD e)
{
    switch (e) {
    case ERROR_SERVICE_DISABLED: return L"System Restore is turned off on this PC (Control Panel > System > System Protection).";
    case ERROR_DISK_FULL:        return L"There is not enough free disk space for a restore point.";
    case ERROR_ACCESS_DENIED:    return L"Windows refused (access denied).";
    case ERROR_TIMEOUT:          return L"Windows did not answer in time.";
    }
    return L"Windows reported an error.";
}

/* ---- starting the tray icon as the signed-in user (setup runs as administrator) ---- */

static void start_tray(void)
{
    WCHAR exe[MAX_PATH];
    vx_folder(exe);
    vx_wcscatn(exe, L"\\vxtray.exe", MAX_PATH);
    if (!vx_run_as_user(exe, NULL, NULL)) ShellExecuteW(NULL, NULL, exe, NULL, NULL, SW_SHOWNORMAL);
}

/* ---- the wizard --------------------------------------------------------------------- */
enum { P_EXISTING, P_WARN, P_BACKUP, P_INSTALL, P_FINISH, P_UPDATES };
enum { ID_BACK = 10, ID_NEXT, ID_CANCEL, ID_RP, ID_BACKUP, ID_TRAY, ID_PROGRESS, ID_UPDATE, ID_REMOVE };
#define WM_DONE (WM_APP + 1)
static HWND g_band, g_title, g_text, g_line;              /* on every page */
static HWND g_back, g_next, g_cancel;                     /* the buttons at the bottom */
static HWND g_rp, g_bk, g_tray, g_prog, g_upd, g_rem;     /* one page's own (page_controls) */
static BOOL g_existing;          /* VistaExt is installed already */
static WCHAR g_oldver[64];       /* its version ("" if unknown) */
static int g_cmp;                /* it against this one: <0 older, 0 the same, >0 newer */
static BOOL g_go_uninstall;      /* the user chose Uninstall on the first page */
static HFONT g_font;
static int g_page;
static install_job g_job;
static BOOL g_noauto, g_rp_made;
static DWORD g_maj, g_min;
static int g_result = 4;      /* exit code: 4 = declined/cancelled */
static WCHAR g_missing[1600];    /* the Microsoft updates this Windows lacks */

/* (1: install.cmd refused, 5: not unpacked, 9009: install.cmd not started) */
static BOOL changed_anything(void) { return g_job.code != 1 && g_job.code != 5 && g_job.code != 9009; }

/* ---- layout: the text as high as it needs to be, the page's own controls
 * below it, the buttons at the bottom; the window grows when a page needs it */
#define WIZ_W    560
#define WIZ_H    420                      /* at least */
#define WIZ_PAD  20
#define WIZ_BAND 64                       /* the white band with the title */
#define WIZ_BAR  56                       /* the buttons at the bottom */
#define WIZ_TEXT (WIZ_W - 2 * WIZ_PAD)

static void layout(const WCHAR *text)
{
    struct { HWND wnd; int w, h; } own[] = {
        { g_prog, WIZ_TEXT, 18 }, { g_rp, WIZ_TEXT, 22 }, { g_upd, WIZ_TEXT, 22 }, { g_rem, WIZ_TEXT, 22 },
        { g_bk, 200, 28 }, { g_tray, WIZ_TEXT, 22 },
    };
    static int height;
    int y = WIZ_BAND + 16, h = ui_text_height(text, g_font, WIZ_TEXT), bar;
    unsigned i;
    ui_move(g_text, WIZ_PAD, y, WIZ_TEXT, h);
    y += h + 16;
    for (i = 0; i < sizeof(own) / sizeof(own[0]); i++) {
        if (!(GetWindowLongW(own[i].wnd, GWL_STYLE) & WS_VISIBLE)) continue;
        ui_move(own[i].wnd, WIZ_PAD, y, own[i].w, own[i].h);
        y += own[i].h + 6;
    }
    h = y + 10 + WIZ_BAR > WIZ_H ? y + 10 + WIZ_BAR : WIZ_H;
    bar = h - WIZ_BAR;
    ui_move(g_line, 0, bar, WIZ_W, 2);
    ui_move(g_back, WIZ_W - WIZ_PAD - 300, bar + 14, 90, 28);
    ui_move(g_next, WIZ_W - WIZ_PAD - 190, bar + 14, 90, 28);
    ui_move(g_cancel, WIZ_W - WIZ_PAD - 90, bar + 14, 90, 28);
    if (h != height) ui_fit_and_center(g_wnd, WIZ_W, h);
    height = h;
}

static void show(HWND c, BOOL on) { ShowWindow(c, on ? SW_SHOW : SW_HIDE); }

/* which controls the page has */
static void page_controls(int p)
{
    show(g_upd,    p == P_EXISTING);
    show(g_rem,    p == P_EXISTING);
    show(g_rp,     p == P_BACKUP);
    show(g_bk,     p == P_BACKUP);
    show(g_prog,   p == P_INSTALL);
    show(g_tray,   p == (g_missing[0] ? P_UPDATES : P_FINISH) && !g_job.code);
    show(g_back,   p == P_BACKUP);
    show(g_next,   p != P_INSTALL);
    show(g_cancel, p == P_EXISTING || p == P_WARN || p == P_BACKUP);
}

static void page_texts(const WCHAR *title, const WCHAR *text)
{
    SetWindowTextW(g_title, title);
    SetWindowTextW(g_text, text);
    layout(text);
}

static void page_buttons(const WCHAR *next, const WCHAR *cancel, HWND focus)
{
    SetWindowTextW(g_next, next);
    if (cancel) SetWindowTextW(g_cancel, cancel);
    SetFocus(focus);
}

/* VistaExt is installed already: update, reinstall or go back, or uninstall */
static void page_existing(void)
{
    const WCHAR *installed = g_oldver[0] ? g_oldver : L"(an earlier version)";
    WCHAR title[160], t[1600];
    if (g_cmp < 0) {
        wsprintfW(title, L"VistaExt %s is installed", installed);
        vx_wcscpyn(t, L"This setup has VistaExt " VX_THIS_VERSION L", a newer version.\n\n"
                      L"Updating keeps your settings, whether VistaExt is on or off, and the programs it made "
                      L"compatible.\n\n"
                      L"Programs that are running keep the old version until they are closed; restart Windows "
                      L"after the update if some are.", 1600);
        SetWindowTextW(g_upd, L"&Update VistaExt to " VX_THIS_VERSION L" (recommended)");
    } else if (g_cmp == 0) {
        vx_wcscpyn(title, L"VistaExt " VX_THIS_VERSION L" is already installed", 160);
        vx_wcscpyn(t, L"Reinstalling puts back any of VistaExt's files that are missing or damaged. It keeps your "
                      L"settings and the programs VistaExt made compatible.", 1600);
        SetWindowTextW(g_upd, L"&Reinstall VistaExt " VX_THIS_VERSION);
    } else {
        wsprintfW(title, L"A newer VistaExt is installed (%s)", installed);
        vx_wcscpyn(t, L"This setup has VistaExt " VX_THIS_VERSION L", which is older than the installed one. Settings "
                      L"made only for the newer version may do nothing in the older one.\n\n"
                      L"Unless you have a reason to go back, click Cancel and keep the version you have.", 1600);
        SetWindowTextW(g_upd, L"&Replace it with the older version " VX_THIS_VERSION);
    }
    vx_wcscatn(t, L"\n\nUninstalling removes VistaExt completely (a System Restore point is made first). "
                  L"Programs you installed stay installed, but those made for newer Windows stop starting.", 1600);
    SetWindowTextW(g_rem, L"U&ninstall VistaExt");
    page_texts(title, t);
    page_buttons(L"&Next >", L"Cancel", g_next);
}

static void page_warn(void)
{
    page_texts(L"Before you install: VistaExt is experimental",
        L"VistaExt is still in development. It adds files to Windows (it never replaces Windows' own) and "
        L"changes how programs made for newer Windows start on this PC.\n\n"
        L"It could damage your Windows installation: programs may behave wrongly or lose data, and in the worst "
        L"case Windows may need to be repaired or reinstalled. Use it at your own risk, on a PC whose important "
        L"files are backed up.\n\n"
        L"VistaExt is free software and comes with no warranty (GNU General Public License 2).\n\n"
        L"Do you accept this risk?");
    page_buttons(L"&Accept", L"&Decline", g_cancel);
}

static void page_backup(void)
{
    page_texts(L"Back up first",
        L"A System Restore point lets you put Windows' system files and settings back to how they are now, "
        L"if something goes wrong (Control Panel > Recovery, or from the Windows DVD's repair options).\n\n"
        L"A restore point does not save your own files. For a full copy of the PC (a system image) or of your "
        L"files, use Windows Backup.");
    page_buttons(L"&Install", L"Cancel", g_next);
}

static void page_install(void)
{
    const WCHAR *os = g_min == 0 ? L"Vista" : g_min == 1 ? L"7" : g_min == 2 ? L"8" : L"8 (on 8.1)";
    BOOL wow = FALSE;
    WCHAR t[300];
    IsWow64Process(GetCurrentProcess(), &wow);              /* (setup itself is 32-bit) */
    wsprintfW(t, L"%s the VistaExt build for Windows %s (%s), the background service and the tray icon.\n\n"
                 L"This takes a minute.", g_existing ? L"Updating to" : L"Installing", os,
              wow || sizeof(void *) == 8 ? L"64-bit" : L"32-bit");
    page_texts(g_existing ? L"Updating VistaExt" : L"Installing VistaExt", t);
}

static void page_failed(void)
{
    WCHAR t[1400];
    if (changed_anything()) {
        vx_wcscpyn(t, L"Some of VistaExt's files could not be replaced, because a running program or a virus scanner "
                      L"holds them or the Windows disk is full.\n\n"
                      L"Restart Windows, check that the disk has free space, and run this setup again. Until then VistaExt "
                      L"may not work correctly.\n\n", 1400);
        vx_wcscatn(t, g_job.line, 1400);
        vx_wcscatn(t, L"\n\nDetails: ", 1400);
        vx_wcscatn(t, g_log, 1400);
        if (g_rp_made) vx_wcscatn(t, L"\n\nThe restore point made before installing is kept.", 1400);
        page_texts(L"VistaExt is only partly installed", t);
        return;
    }
    if (g_job.code == 5)
        vx_wcscpyn(t, L"Setup could not unpack its files. Nothing was changed.\n\n"
                      L"Check that the Windows disk has free space. If it has, this setup file is probably damaged: "
                      L"download it again.", 1400);
    else {
        vx_wcscpyn(t, L"Setup stopped before it changed anything.\n\n"
                      L"Restart Windows and run setup again. If it stops again, the reason is in this file:\n", 1400);
        vx_wcscatn(t, g_log, 1400);
    }
    page_texts(L"VistaExt was not installed", t);
}

static void page_installed(void)
{
    WCHAR t[2600];
    vx_wcscpyn(t, g_existing ? L"Your settings and the programs VistaExt made compatible are kept."
                             : L"Programs made for Windows 8, 10 and 11 that you install or download from now on are "
                               L"made compatible by themselves: double-click them as usual. \"VistaExt\" in the Start menu "
                               L"(and its icon next to the clock) turns it on or off and sets the Windows version programs "
                               L"are told.", 2600);
    if (g_job.inuse)
        vx_wcscatn(t, L"\n\nSome of VistaExt's files were in use by running programs. They keep the old version "
                      L"until they are closed: restart Windows to finish.", 2600);
    if (g_job.off)
        vx_wcscatn(t, L"\n\nVistaExt is switched off, as it was before. Turn it on in \"VistaExt\" (Start menu).", 2600);
    if (g_job.noservice)
        vx_wcscatn(t, L"\n\nThe VistaExt service did not start. Restart Windows. If new programs are still not made "
                      L"compatible after that, run this setup again and choose Reinstall.", 2600);
    page_texts(g_existing ? L"VistaExt is updated to " VX_THIS_VERSION : L"VistaExt is installed", t);
}

static void page_updates(void)
{
    WCHAR t[2200];
    vx_wcscpyn(t, L"VistaExt is installed. Many programs also need these updates from Microsoft, which this PC does "
                  L"not have:\n\n", 2200);
    vx_wcscatn(t, g_missing, 2200);
    vx_wcscatn(t, L"\n\n" PREREQ_WHERE L" You can see this list again in VistaExt's window.", 2200);
    page_texts(L"Updates to install next", t);
}

static void page(int p)
{
    g_page = p;
    page_controls(p);
    switch (p) {
    case P_EXISTING: page_existing(); break;
    case P_WARN:     page_warn(); break;
    case P_BACKUP:   page_backup(); break;
    case P_INSTALL:  page_install(); break;
    case P_FINISH:
        if (g_job.code) page_failed(); else page_installed();
        page_buttons(!g_job.code && g_missing[0] ? L"&Next >" : L"&Finish", NULL, g_next);
        break;
    case P_UPDATES:
        page_updates();
        page_buttons(L"&Finish", NULL, g_next);
        break;
    }
}

/* creating the restore point takes a minute or two: in its own thread,
 * so the window keeps drawing and answering meanwhile */
typedef struct { BOOL begin, ok; DWORD result; } rp_job;
static DWORD WINAPI rp_thread(LPVOID p)
{
    rp_job *j = p;
    j->result = restore_point(j->begin, j->ok);
    return 0;
}

static DWORD restore_point_pumping(BOOL begin, BOOL ok)
{
    rp_job j = { begin, ok, 0 };
    HANDLE th = CreateThread(NULL, 0, rp_thread, &j, 0, NULL);
    if (!th) return restore_point(begin, ok);
    wait_pumping(th);
    CloseHandle(th);
    return j.result;
}

static void begin_install(void)
{
    HANDLE th;
    if (IsDlgButtonChecked(g_wnd, ID_RP) == BST_CHECKED) {
        DWORD e;
        HCURSOR c = SetCursor(LoadCursorW(NULL, (LPCWSTR)IDC_WAIT));
        show(g_rp, FALSE);
        show(g_bk, FALSE);
        page_texts(L"Creating a restore point...", L"Windows is saving a System Restore point. This can take a minute or two.");
        EnableWindow(g_next, FALSE); EnableWindow(g_back, FALSE); EnableWindow(g_cancel, FALSE);
        UpdateWindow(g_wnd);
        e = restore_point_pumping(TRUE, TRUE);
        SetCursor(c);
        EnableWindow(g_next, TRUE); EnableWindow(g_back, TRUE); EnableWindow(g_cancel, TRUE);
        if (e) {
            WCHAR m[600];
            wsprintfW(m, L"The restore point could not be created.\n\n%s (code %u)\n\nInstall VistaExt without a restore "
                         L"point?", rp_reason(e), e);
            if (MessageBoxW(g_wnd, m, TITLE, MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) { page(P_BACKUP); return; }
        } else g_rp_made = TRUE;
    }
    page(P_INSTALL);
    SendMessageW(g_prog, PBM_SETMARQUEE, TRUE, 40);
    g_job.noauto = g_noauto;
    if ((th = CreateThread(NULL, 0, (LPTHREAD_START_ROUTINE)(void *)install_thread, &g_job, 0, NULL))) {
        /* the window waits for it without freezing */
        HANDLE w = th;
        MSG m;
        while (MsgWaitForMultipleObjects(1, &w, FALSE, INFINITE, QS_ALLINPUT) != WAIT_OBJECT_0)
            while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) {
                if (m.message == WM_KEYDOWN || m.message == WM_SYSKEYDOWN) continue;   /* no closing mid-install */
                TranslateMessage(&m); DispatchMessageW(&m);
            }
        CloseHandle(th);
    } else g_job.code = 9009;
    if (g_rp_made) restore_point_pumping(FALSE, changed_anything());
    g_result = (int)g_job.code;
    if (!g_job.code) {
        CheckDlgButton(g_wnd, ID_TRAY, BST_CHECKED);
        prereq_missing(g_missing, sizeof(g_missing) / sizeof(WCHAR));
    }
    page(P_FINISH);
}

static LRESULT CALLBACK wizproc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case ID_NEXT:
            if (g_page == P_EXISTING) {
                if (IsDlgButtonChecked(h, ID_REMOVE) == BST_CHECKED) {
                    g_go_uninstall = TRUE;          /* after this window: the uninstall's own steps */
                    DestroyWindow(h);
                } else page(P_BACKUP);
            } else if (g_page == P_WARN) page(P_BACKUP);
            else if (g_page == P_BACKUP) begin_install();
            else if (g_page == P_FINISH && !g_job.code && g_missing[0]) page(P_UPDATES);
            else if (g_page == P_FINISH || g_page == P_UPDATES) {
                if (!g_job.code && IsDlgButtonChecked(h, ID_TRAY) == BST_CHECKED) start_tray();
                DestroyWindow(h);
            }
            return 0;
        case ID_BACK:
            if (g_page == P_BACKUP) page(g_existing ? P_EXISTING : P_WARN);
            return 0;
        case ID_CANCEL:
            DestroyWindow(h);                      /* Decline / Cancel: nothing was changed */
            return 0;
        case ID_BACKUP: {
            /* Windows Backup: "Backup and Restore (Center)" on both Vista and 7 */
            WCHAR p[MAX_PATH];
            GetSystemDirectoryW(p, MAX_PATH);
            vx_wcscatn(p, L"\\sdclt.exe", MAX_PATH);
            if ((INT_PTR)ShellExecuteW(h, NULL, p, NULL, NULL, SW_SHOWNORMAL) <= 32)
                MessageBoxW(h, L"Windows Backup could not be opened. Find it in Control Panel under \"Backup and Restore\".",
                            TITLE, MB_ICONINFORMATION);
            return 0;
        }
        }
        break;
    case WM_CLOSE:
        if (g_page == P_INSTALL || !IsWindowEnabled(g_cancel)) return 0;   /* not while installing or saving a restore point */
        DestroyWindow(h);
        return 0;
    case WM_CTLCOLORSTATIC:
        if ((HWND)lp == g_title) { SetBkColor((HDC)wp, GetSysColor(COLOR_WINDOW)); return (LRESULT)GetSysColorBrush(COLOR_WINDOW); }
        break;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

/* (the order is the Tab key's order) */
static void make_controls(void)
{
    HFONT big = ui_font(150, TRUE);
#define MK(cls, text, style, id) ui_add(g_wnd, cls, text, style, 0, 0, 0, 0, 0, id, g_font)
    g_band   = MK(L"STATIC", L"", WS_VISIBLE | SS_WHITERECT, -1);
    g_title  = ui_add(g_wnd, L"STATIC", L"", WS_VISIBLE | SS_NOPREFIX, 0, WIZ_PAD, 18, WIZ_TEXT, 32, -1, big);
    ui_move(MK(L"STATIC", L"", WS_VISIBLE | SS_ETCHEDHORZ, -1), 0, WIZ_BAND, WIZ_W, 2);
    g_text   = MK(L"STATIC", L"", WS_VISIBLE | SS_NOPREFIX, -1);
    g_rp     = MK(L"BUTTON", L"Create a System Restore point before installing (recommended)", WS_TABSTOP | BS_AUTOCHECKBOX, ID_RP);
    g_upd    = MK(L"BUTTON", L"", WS_TABSTOP | WS_GROUP | BS_AUTORADIOBUTTON, ID_UPDATE);
    g_rem    = MK(L"BUTTON", L"", BS_AUTORADIOBUTTON, ID_REMOVE);
    g_bk     = MK(L"BUTTON", L"Open Windows Backup...", WS_TABSTOP, ID_BACKUP);
    g_tray   = MK(L"BUTTON", L"Start VistaExt's tray icon now", WS_TABSTOP | BS_AUTOCHECKBOX, ID_TRAY);
    g_prog   = MK(PROGRESS_CLASSW, L"", PBS_MARQUEE, ID_PROGRESS);
    g_line   = MK(L"STATIC", L"", WS_VISIBLE | SS_ETCHEDHORZ, -1);
    g_back   = MK(L"BUTTON", L"< &Back", WS_TABSTOP, ID_BACK);
    g_next   = MK(L"BUTTON", L"", WS_TABSTOP | BS_DEFPUSHBUTTON, ID_NEXT);
    g_cancel = MK(L"BUTTON", L"", WS_TABSTOP, ID_CANCEL);
#undef MK
    ui_move(g_band, 0, 0, WIZ_W, WIZ_BAND);
    CheckDlgButton(g_wnd, ID_RP, BST_CHECKED);
    CheckDlgButton(g_wnd, ID_UPDATE, BST_CHECKED);
}

static int wizard(BOOL noauto)
{
    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_PROGRESS_CLASS };
    HINSTANCE inst = GetModuleHandleW(NULL);
    WNDCLASSW wc;
    g_noauto = noauto;
    InitCommonControlsEx(&icc);
    g_font = ui_font(100, FALSE);
    vx_memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = wizproc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.hbrBackground = GetSysColorBrush(COLOR_BTNFACE);
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.lpszClassName = L"VistaExtSetup";
    RegisterClassW(&wc);
    g_wnd = CreateWindowExW(WS_EX_DLGMODALFRAME, wc.lpszClassName, TITLE, WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                            0, 0, 0, 0, NULL, NULL, inst, NULL);
    if (!g_wnd) return 1;
    make_controls();
    page(g_existing ? P_EXISTING : P_WARN);
    ShowWindow(g_wnd, SW_SHOWNORMAL);
    SetForegroundWindow(g_wnd);
    ui_run(g_wnd);
    return g_result;
}

static int do_uninstall(BOOL fromtemp, BOOL rp);

static int do_install(BOOL noauto, BOOL rp)
{
    int r;
    vx_real_version(&g_maj, &g_min);
    if (!(g_maj == 6 && g_min <= 3)) {
        if (g_quiet) return 3;
        if (MessageBoxW(NULL, L"VistaExt is made for Windows Vista, 7, 8 and 8.1. This Windows is newer and "
                              L"already has what VistaExt adds.\n\nInstall anyway?", TITLE,
                        MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return 3;
    }
    {
        WCHAR why[500];
        if (!service_pack_ok(why, 500)) { msg(why, MB_ICONWARNING); return 3; }
    }
    g_existing = installed_version(g_oldver, 64);
    g_cmp = g_existing ? cmp_version(g_oldver, VX_THIS_VERSION) : -1;
    if (!g_quiet) {
        r = wizard(noauto);
        if (g_go_uninstall) { g_wnd = NULL; return do_uninstall(FALSE, TRUE); }
        return r;
    }
    /* /quiet: the same steps, without screens */
    if (rp && restore_point(TRUE, TRUE) == 0) g_rp_made = TRUE;
    g_job.noauto = noauto;
    install_thread(&g_job);
    if (g_rp_made) restore_point(FALSE, changed_anything());
    return (int)g_job.code;
}

/* The programs that need VistaExt: files it patched, programs registered
 * for the in-memory mode, and those it put back when it was switched off
 * (to patch them again when it is switched on). Shown by their folder
 * ("Mozilla Firefox"), each once; at most <max>. Returns how many there are. */
static int affected_programs(WCHAR *out, SIZE_T cch, int max)
{
    static const WCHAR *keys[] = { VX_REG_ROOT L"\\Patched", VX_REG_ROOT L"\\Memory", VX_REG_ROOT L"\\Repatch" };
    WCHAR seen[40][64], name[MAX_PATH + 8];
    int nseen = 0, total = 0;
    unsigned i;
    out[0] = 0;
    for (i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
        HKEY k;
        DWORD idx, n;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, keys[i], 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) continue;
        for (idx = 0; ; idx++) {
            WCHAR *e, *f, label[64];
            int j;
            n = MAX_PATH + 8;
            if (RegEnumValueW(k, idx, name, &n, NULL, NULL, NULL, NULL)) break;
            if (n < 4 || name[1] != ':') continue;
            if (name[n - 1] == '\\') name[--n] = 0;            /* a folder */
            else {                                               /* a file: its folder */
                for (e = name + n; e > name && e[-1] != '\\'; e--) ;
                if (e > name) e[-1] = 0;
            }
            for (f = name + vx_wcslen(name); f > name && f[-1] != '\\'; f--) ;
            if (!*f) continue;
            vx_wcscpyn(label, f, 64);
            for (j = 0; j < nseen && vx_wcsicmp(seen[j], label); j++) ;
            if (j < nseen) continue;
            if (nseen < 40) vx_wcscpyn(seen[nseen++], label, 64);
            if (++total <= max) {
                vx_wcscatn(out, L"\n    - ", cch);
                vx_wcscatn(out, label, cch);
            }
        }
        RegCloseKey(k);
    }
    if (total > max) {
        WCHAR more[64];
        wsprintfW(more, L"\n    - and %d more", total - max);
        vx_wcscatn(out, more, cch);
    }
    return total;
}

/* Removing VistaExt: a warning, a System Restore point (the backup), the
 * switch off, then uninstall.cmd removes every file VistaExt added and puts
 * back every program file it changed. Programs the user installed are not
 * removed: they stay, and those made for newer Windows stop starting. */
static int do_uninstall(BOOL fromtemp, BOOL rp)
{
    WCHAR vx[MAX_PATH], self[MAX_PATH], script[MAX_PATH + 32], m[3000], progs[1500], exe[MAX_PATH + 32], cmd[MAX_PATH + 64];
    DWORD code;
    int nprogs, later;
    BOOL rp_made = FALSE;
    vx_folder(vx);
    GetModuleFileNameW(NULL, self, MAX_PATH);
    if (!fromtemp && !vx_wcsnicmp(self, vx, vx_wcslen(vx))) {
        /* running from the folder that is about to be removed: continue from a
         * temporary copy, which Windows deletes at the next restart */
        WCHAR tmp[MAX_PATH], pdir[MAX_PATH + 40], copy[MAX_PATH + 80], c[MAX_PATH + 120];
        STARTUPINFOW si;
        PROCESS_INFORMATION pi;
        GetTempPathW(MAX_PATH, tmp);
        /* in a folder only administrators can change: the copy runs as
         * administrator, and loads DLLs from its own folder first */
        if (private_dir(tmp, L"VistaExtUninstall", pdir) &&
            (wsprintfW(copy, L"%s\\VistaExtSetup.exe", pdir), CopyFileW(self, copy, FALSE))) {
            wsprintfW(c, L"\"%s\" /uninstall /fromtemp%s%s", copy, g_quiet ? L" /quiet" : L"", rp ? L" /restorepoint" : L"");
            vx_memset(&si, 0, sizeof(si));
            si.cb = sizeof(si);
            if (CreateProcessW(NULL, c, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
                MoveFileExW(copy, NULL, MOVEFILE_DELAY_UNTIL_REBOOT);
                MoveFileExW(pdir, NULL, MOVEFILE_DELAY_UNTIL_REBOOT);   /* after the file: then empty */
                CloseHandle(pi.hThread);
                CloseHandle(pi.hProcess);
                return 0;
            }
        }
    }
    wsprintfW(script, L"%s\\uninstall.cmd", vx);
    if (GetFileAttributesW(script) == INVALID_FILE_ATTRIBUTES) {
        msg(L"VistaExt is not installed (uninstall.cmd was not found).", MB_ICONINFORMATION);
        return 0;
    }
    nprogs = affected_programs(progs, 1500, 12);
    if (!g_quiet) {
        wsprintfW(m, L"Uninstall VistaExt?\n\n"
                     L"Everything VistaExt installed is removed, with its settings, and programs it changed are put "
                     L"back as they were. A System Restore point is created first.\n\n"
                     L"Your programs are not removed. Those that need VistaExt will no longer start.");
        if (nprogs) {
            vx_wcscatn(m, L" These use it now:", 3000);
            vx_wcscatn(m, progs, 3000);
        }
        vx_wcscatn(m, L"\n\nClose those programs before you continue.", 3000);
        if (MessageBoxW(NULL, m, L"Uninstall VistaExt", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2 | MB_SETFOREGROUND) != IDYES)
            return 4;
    }
    setup_log_path();
    { HANDLE h = CreateFileW(g_log, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL); if (h != INVALID_HANDLE_VALUE) CloseHandle(h); }

    /* 1. the backup */
    if (!g_quiet || rp) {
        DWORD e;
        show_progress(L"Creating a System Restore point (a backup of Windows' system files and settings)...\n\n"
                      L"This can take a minute or two.");
        g_rp_uninstall = TRUE;
        if ((e = restore_point_pumping(TRUE, TRUE))) {
            WCHAR q[600];
            wsprintfW(q, L"The restore point could not be created.\n\n%s (code %u)\n\nUninstall VistaExt without a restore "
                         L"point?", rp_reason(e), e);
            if (!g_quiet && MessageBoxW(g_wnd, q, L"Uninstall VistaExt", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) {
                close_progress();
                return 4;
            }
        } else rp_made = TRUE;
    }

    /* 2. off: programs stop getting VistaExt, patched files are put back, its
     * system files move aside (also those of a VistaExt without this step
     * are then removed by uninstall.cmd the same way) */
    show_progress(L"Turning VistaExt off...");
    wsprintfW(exe, L"%s\\vxauto.exe", vx);
    if (GetFileAttributesW(exe) != INVALID_FILE_ATTRIBUTES) {
        wsprintfW(cmd, L"\"%s\" /disable", exe);
        run_hidden(cmd, TRUE);
    }

    /* 3. remove */
    show_progress(L"Removing VistaExt and putting changed programs back...");
    code = run_script_ex(script, L"/quiet", TRUE);
    /* uninstall.cmd deletes itself last when everything is gone, and cmd
     * then ends with an error of its own (the script it was reading is
     * gone): what counts is what it reported. It stops before removing
     * anything when a changed program is running ("Nothing has been
     * removed"), or without administrator rights. */
    {
        WCHAR l[300];
        if (log_line("Nothing has been removed", l, 300) || log_line("Run as administrator", l, 300)) { if (!code) code = 1; }
        else if (log_line("VistaExt has been removed", l, 300) || log_line("are in use. Restart Windows", l, 300)) code = 0;
    }
    if (rp_made) restore_point_pumping(FALSE, TRUE);         /* (switched off at least) */
    close_progress();
    if (code) {
        WCHAR l[300];
        wsprintfW(m, L"VistaExt is turned off, but it was not removed: %s.\n\nDetails: %s",
                  log_line("because they are running", l, 300)
                      ? L"some programs it changed are running.\n\nClose them (or restart Windows) and uninstall VistaExt again"
                      : L"putting the changed programs back did not finish.\n\nRestart Windows and uninstall VistaExt again", g_log);
        msg(m, MB_ICONWARNING);
        return (int)code;
    }
    /* files a running program still had loaded ("still in use" in the log):
     * deleted when Windows restarts, with what uninstall.cmd kept for a retry */
    later = delete_logged_at_restart("still in use: ", TRUE);
    if (later) {
        static const WCHAR *left[] = { L"installed.txt", L"uninstall.cmd", L"vxauto.exe", L"VistaExtSetup.exe", NULL };
        WCHAR f[MAX_PATH + 32], d[MAX_PATH + 32];
        int k;
        BOOL (WINAPI *off)(PVOID *) = (BOOL (WINAPI *)(PVOID *))(void *)GetProcAddress(GetModuleHandleW(L"kernel32.dll"),
                                                                                    "Wow64DisableWow64FsRedirection");
        BOOL (WINAPI *on)(PVOID) = (BOOL (WINAPI *)(PVOID))(void *)GetProcAddress(GetModuleHandleW(L"kernel32.dll"),
                                                                               "Wow64RevertWow64FsRedirection");
        PVOID redir = NULL;
        BOOL wow = FALSE;
        IsWow64Process(GetCurrentProcess(), &wow);
        if (wow && off && !off(&redir)) wow = FALSE;
        for (k = 0; left[k]; k++) {
            wsprintfW(f, L"%s\\%s", vx, left[k]);
            if (GetFileAttributesW(f) != INVALID_FILE_ATTRIBUTES) MoveFileExW(f, NULL, MOVEFILE_DELAY_UNTIL_REBOOT);
        }
        MoveFileExW(vx, NULL, MOVEFILE_DELAY_UNTIL_REBOOT);           /* the folder, once empty */
        {   /* VistaExt's folders in the system folders, once empty */
            static const WCHAR *dirs[] = { L"\\System32\\VistaExt.off", L"\\SysWOW64\\VistaExt.off" };
            for (k = 0; k < (int)(sizeof(dirs) / sizeof(dirs[0])); k++) {
                GetWindowsDirectoryW(d, MAX_PATH);
                vx_wcscatn(d, dirs[k], MAX_PATH + 32);
                if (GetFileAttributesW(d) != INVALID_FILE_ATTRIBUTES) MoveFileExW(d, NULL, MOVEFILE_DELAY_UNTIL_REBOOT);
            }
        }
        if (wow && on) on(redir);
    }
    {   /* the last trace: setup.log (this removal's own log) and the folder go
         * when Windows restarts (Windows Installer packages msifix kept, if
         * any, stay: removing them would break repairing those programs) */
        WCHAR d[MAX_PATH];
        MoveFileExW(g_log, NULL, MOVEFILE_DELAY_UNTIL_REBOOT);
        if (vx_shared_folder(VX_FOLDER_PROGRAMDATA, d)) {
            vx_wcscatn(d, L"\\VistaExt", MAX_PATH);
            MoveFileExW(d, NULL, MOVEFILE_DELAY_UNTIL_REBOOT);
        }
    }
    vx_wcscpyn(m, L"VistaExt has been removed.", 3000);
    if (rp_made) vx_wcscatn(m, L"\n\nA System Restore point \"Before removing VistaExt\" was created.", 3000);
    if (later) vx_wcscatn(m, L"\n\nSome of its files were still in use by running programs: they are deleted when "
                             L"Windows restarts.", 3000);
    if (nprogs) vx_wcscatn(m, L"\n\nThe programs you installed are still installed. Those made for newer Windows no "
                              L"longer start; remove them in Programs and Features if you do not need them.", 3000);
    vx_wcscatn(m, L"\n\nThe diagnostics folder (%ProgramData%\\VistaExt Diagnostics) is kept, so you can still send "
                  L"it. Delete it when you no longer need it.", 3000);
    msg(m, MB_ICONINFORMATION);
    return 0;
}

/* DLLs that Windows' own DLLs load by name come from System32 only, never
 * from the setup's folder (Downloads): Microsoft Learn, "Dynamic-Link Library
 * Security". SetDefaultDllDirectories is on Windows 8, and on Vista and 7
 * with KB2533623; without it, SetDllDirectory("") at least takes the current
 * folder out of the search. */
static void safe_dll_search(void)
{
    BOOL (WINAPI *sdd)(DWORD) = (BOOL (WINAPI *)(DWORD))(void *)GetProcAddress(GetModuleHandleW(L"kernel32.dll"),
                                                                             "SetDefaultDllDirectories");
    if (!sdd || !sdd(0x00000800 /* LOAD_LIBRARY_SEARCH_SYSTEM32 */)) SetDllDirectoryW(L"");
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, LPWSTR cl, int show)
{
    int argc = 0, i;
    WCHAR **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    BOOL uninstall = FALSE, noauto = FALSE, fromtemp = FALSE, rp = FALSE;
    safe_dll_search();
    for (i = 1; argv && i < argc; i++) {
        if (!vx_wcsicmp(argv[i], L"/quiet") || !vx_wcsicmp(argv[i], L"/S")) g_quiet = TRUE;
        else if (!vx_wcsicmp(argv[i], L"/uninstall")) uninstall = TRUE;
        else if (!vx_wcsicmp(argv[i], L"/noauto")) noauto = TRUE;
        else if (!vx_wcsicmp(argv[i], L"/fromtemp")) fromtemp = TRUE;
        else if (!vx_wcsicmp(argv[i], L"/restorepoint")) rp = TRUE;
    }
    /* System Restore and Explorer are reached through COM */
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    CoInitializeSecurity(NULL, -1, NULL, NULL, RPC_C_AUTHN_LEVEL_PKT_PRIVACY, RPC_C_IMP_LEVEL_IMPERSONATE, NULL,
                         EOAC_DYNAMIC_CLOAKING, NULL);
    return uninstall ? do_uninstall(fromtemp, rp) : do_install(noauto, rp);
}

void WinMainCRTStartup(void)
{
    ExitProcess((UINT)wWinMain(GetModuleHandleW(NULL), NULL, GetCommandLineW(), SW_SHOWDEFAULT));
}
