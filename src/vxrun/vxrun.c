/* vxrun.exe, vxrunc.exe - starts a program whose header asks for a newer
 * Windows, for whoever wants to start it.
 *
 * A program that VistaExt runs starts others by itself (vxload). Explorer, the
 * service manager, a scheduled task or the "run as administrator" service are
 * Windows' own, and VistaExt does not go into those. For them the program has
 *   Image File Execution Options\<name>.exe
 *       Debugger = "...\VistaExt\vxrun.exe" "<name>.exe"
 * - Windows' documented way to have another program started in its place (meant
 * for debuggers; also for a service's: Microsoft Learn, "Preparing to Debug the
 * Service Application"). Windows looks at it before it refuses the program. This
 * program then starts the real one, with the answer corrected (startproc.h) and
 * with all that it was given itself: command line, folder, environment, handles,
 * window state, console. It waits, and ends with the same exit code, because
 * whoever started it has only this process to wait for.
 *
 * vxrun.exe is for programs with windows, vxrunc.exe the same for console
 * programs (Windows gives a program a console by the kind in its header).
 *
 * The entry goes by the file's name alone, so also a program of the same name
 * that VistaExt does not run comes here. It is started exactly as it would have
 * been: Windows' own refusal included. */
#include "../common/vx.h"
#include <winternl.h>
#include <shellapi.h>
#include <objbase.h>
#define VX_STARTPROC_VXRUN
#include "../common/startproc.h"
#include "../common/toolpath.h"

static BOOL g_console;                  /* vxrunc.exe */
static HANDLE g_child;

/* ---- NtCreateUserProcess, as this process' own kernel32 calls it ------------ */
static vx_cup_fn g_real;
static BOOL g_ours, g_fixed;            /* the program is one VistaExt runs; its header was corrected */

static NTSTATUS NTAPI start_hook(PHANDLE ph, PHANDLE th, ACCESS_MASK pa, ACCESS_MASK ta, PVOID poa, PVOID toa, ULONG pf, ULONG tf,
                                 PVOID params, PVOID info, PVOID attrs)
{
    return vx_start(g_real, ph, th, pa, ta, poa, toa, pf, tf, params, info, attrs, g_ours, &g_fixed);
}

static void hook_import(const WCHAR *dll)
{
    BYTE *base = (BYTE *)GetModuleHandleW(dll);
    IMAGE_NT_HEADERS *nh;
    IMAGE_IMPORT_DESCRIPTOR *id;
    DWORD rva, old;
    if (!base) return;                  /* (Vista has no kernelbase) */
    nh = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    if (!(rva = nh->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress)) return;
    for (id = (void *)(base + rva); id->Name; id++) {
        IMAGE_THUNK_DATA *n = (void *)(base + id->OriginalFirstThunk);
        void **f = (void **)(base + id->FirstThunk);
        if (!id->OriginalFirstThunk) continue;
        for (; n->u1.AddressOfData; n++, f++) {
            void *hook = (void *)start_hook;
            if (IMAGE_SNAP_BY_ORDINAL(n->u1.Ordinal) ||
                vx_stricmp((const char *)((IMAGE_IMPORT_BY_NAME *)(base + n->u1.AddressOfData))->Name, "NtCreateUserProcess")) continue;
            /* (a 32-bit kernel32 has its imports in the same pages as code, also
             * that of VirtualProtect: it must stay executable) */
            if (!VirtualProtect(f, sizeof(*f), PAGE_EXECUTE_READWRITE, &old)) return;
            if (*f != hook) g_real = (vx_cup_fn)*f;
            *f = hook;
            VirtualProtect(f, sizeof(*f), old, &old);
        }
    }
}

/* ---- which program is meant? ----------------------------------------------- */
static BOOL is_file(const WCHAR *p)
{
    DWORD a = GetFileAttributesW(p);
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static const WCHAR *file_part(const WCHAR *p)
{
    const WCHAR *b = p;
    for (; *p; p++) if (*p == '\\' || *p == '/' || *p == ':') b = p + 1;
    return b;
}

/* ---- a name without a folder -------------------------------------------------
 * CreateProcess(L"C:\\App\\tool.exe", L"tool.exe /x") reaches this program only as
 * "tool.exe /x". What is guessed then runs with the caller's rights, so a guess
 * may only be a file that nobody with fewer rights could have put there. */

/* the program that asked for this one (it could have ended, and its number be
 * used again: then it is younger); NULL: not known */
static HANDLE caller(DWORD access)
{
    typedef NTSTATUS (NTAPI *query_fn)(HANDLE, ULONG, PVOID, ULONG, PULONG);
    query_fn query = (query_fn)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationProcess");
    PROCESS_BASIC_INFORMATION bi;
    FILETIME c1, c2, x;
    HANDLE p;
    if (!query || query(GetCurrentProcess(), 0, &bi, sizeof(bi), NULL) < 0) return NULL;
    /* (winternl.h: Reserved3 is InheritedFromUniqueProcessId) */
    if (!(p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | access, FALSE, (DWORD)(ULONG_PTR)bi.Reserved3))) return NULL;
    if (GetProcessTimes(p, &c1, &x, &x, &x) && GetProcessTimes(GetCurrentProcess(), &c2, &x, &x, &x) && CompareFileTime(&c1, &c2) <= 0) return p;
    CloseHandle(p);
    return NULL;
}

static BOOL caller_image(WCHAR *out)
{
    HANDLE p = caller(0);
    DWORD n = MAX_PATH;
    BOOL ok = p && QueryFullProcessImageNameW(p, 0, out, &n);
    if (p) CloseHandle(p);
    return ok;
}

/* does this process have more rights than the user's other programs? (not known: yes) */
static BOOL elevated(void)
{
    HANDLE t;
    TOKEN_ELEVATION e = { 1 };
    DWORD n;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t)) return TRUE;
    if (!GetTokenInformation(t, TokenElevation, &e, sizeof(e), &n)) e.TokenIsElevated = 1;
    CloseHandle(t);
    return e.TokenIsElevated != 0;
}

static BOOL below(const WCHAR *path, const WCHAR *dir)
{
    SIZE_T n = vx_wcslen(dir);
    while (n && dir[n - 1] == '\\') n--;
    return n > 2 && !vx_wcsnicmp(path, dir, n) && path[n] == '\\';
}

/* a folder only administrators write to (from the registry: the environment is
 * the user's), or, without more rights than the user, the user's own */
static BOOL safe_place(const WCHAR *path)
{
    static const WCHAR *const names[] = { L"ProgramFilesDir", L"ProgramFilesDir (x86)" };
    WCHAR real[MAX_PATH], dir[MAX_PATH];
    HKEY k;
    DWORD i, n, type;
    BOOL ok = FALSE;
    vx_real_path(path, real);
    if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion", 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) {
        for (i = 0; i < 2 && !ok; i++) {
            n = sizeof(dir) - sizeof(WCHAR);
            if (RegQueryValueExW(k, names[i], NULL, &type, (BYTE *)dir, &n) || type != REG_SZ) continue;
            dir[n / sizeof(WCHAR)] = 0;
            ok = below(real, dir);
        }
        RegCloseKey(k);
    }
    if (!ok && (n = GetSystemWindowsDirectoryW(dir, MAX_PATH - 16)) && n < MAX_PATH - 16 && below(real, dir)) {
        vx_wcscatn(dir, L"\\Temp", MAX_PATH);         /* (every user may put files there) */
        ok = !below(real, dir);
    }
    if (!ok && !elevated() && (n = GetEnvironmentVariableW(L"USERPROFILE", dir, MAX_PATH)) && n < MAX_PATH) ok = below(real, dir);
    return ok;
}

static BOOL is_cmd(const WCHAR *image)
{
    WCHAR dir[MAX_PATH];
    UINT n = GetSystemWindowsDirectoryW(dir, MAX_PATH);
    return n && n < MAX_PATH && below(image, dir) && !vx_wcsicmp(file_part(image), L"cmd.exe");
}

/* As CreateProcess looks for it: beside the program that starts it, then where
 * SearchPath finds it. The command prompt takes what is in the current folder,
 * and whoever types a name there means that file. */
static BOOL by_name(const WCHAR *name, WCHAR *out)
{
    WCHAR caller[MAX_PATH], *f;
    BOOL known = caller_image(caller), cmd = known && is_cmd(caller);
    if (known && !cmd) {
        WCHAR *b = (WCHAR *)file_part(caller);
        *b = 0;
        vx_wcscpyn(out, caller, MAX_PATH);
        vx_wcscatn(out, name, MAX_PATH);
        if (is_file(out)) return TRUE;
    }
    return SearchPathW(NULL, name, NULL, MAX_PATH, out, &f) && !vx_wcsicmp(file_part(out), name) && (cmd || safe_place(out));
}

/* <text> (n characters) as a path to the file <name>: with a folder, or just
 * the name, also without ".exe" */
static BOOL as_path(const WCHAR *text, SIZE_T n, const WCHAR *name, WCHAR *out)
{
    WCHAR t[MAX_PATH], *f;
    if (!n || n > MAX_PATH - 5) return FALSE;
    vx_wcscpyn(t, text, n + 1);
    if (vx_wcsicmp(file_part(t), name)) {
        vx_wcscatn(t, L".exe", MAX_PATH);
        if (vx_wcsicmp(file_part(t), name)) return FALSE;
    }
    if (file_part(t) == t) return by_name(t, out);
    n = GetFullPathNameW(t, MAX_PATH, out, &f);
    return n && n < MAX_PATH && is_file(out);
}

/* path: does VistaExt run this one? Without it, out: the program VistaExt runs
 * under this name, if there is exactly one in a place it can be trusted in */
static BOOL registered(const WCHAR *path, const WCHAR *name, WCHAR *out)
{
    HKEY k;
    WCHAR v[MAX_PATH], lp[MAX_PATH];
    DWORD i, n;
    BOOL found = FALSE, two = FALSE;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_ROOT L"\\Memory", 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) return FALSE;
    if (path) {
        vx_real_path(path, lp);
        found = !RegQueryValueExW(k, path, NULL, NULL, NULL, NULL) || !RegQueryValueExW(k, lp, NULL, NULL, NULL, NULL);
    } else {
        for (i = 0; !two; i++) {
            LONG e;
            n = MAX_PATH;
            if ((e = RegEnumValueW(k, i, v, &n, NULL, NULL, NULL, NULL)) == ERROR_MORE_DATA) continue;
            if (e) break;
            if (vx_wcsicmp(file_part(v), name) || !is_file(v) || !safe_place(v)) continue;
            if (found) two = TRUE;                 /* which one is meant cannot be known */
            else { vx_wcscpyn(out, v, MAX_PATH); found = TRUE; }
        }
        if (two) found = FALSE;
    }
    RegCloseKey(k);
    return found;
}

/* Windows hands over the command line the program was started with, but not
 * which file was meant when that says something else ("cmd" starts C:\x\tool.exe
 * with the command line "tool"). cmd: that command line; *args: what follows the
 * program in it. */
static BOOL find_program(const WCHAR *name, const WCHAR *cmd, WCHAR *out, const WCHAR **args, BOOL *quote)
{
    SIZE_T i;
    *quote = FALSE;
    if (*cmd == '"') {
        for (i = 1; cmd[i] && cmd[i] != '"'; i++) ;
        *args = cmd + i + (cmd[i] != 0);
        if (as_path(cmd + 1, i - 1, name, out)) return TRUE;
    } else {
        /* without quotes, a path with spaces: as CreateProcess does, the
         * shortest beginning that is the file */
        for (i = 0; ; i++)
            if ((!cmd[i] || cmd[i] == ' ' || cmd[i] == '\t') && as_path(cmd, i, name, out)) {
                SIZE_T k;
                for (k = 0; k < i; k++) if (cmd[k] == ' ') *quote = TRUE;
                *args = cmd + i;
                return TRUE;
            } else if (!cmd[i]) break;
        for (i = 0; cmd[i] && cmd[i] != ' ' && cmd[i] != '\t'; i++) ;
        *args = cmd + i;
    }
    return registered(NULL, name, out);
}

/* ---- starting it ------------------------------------------------------------- */
static WCHAR *copy_line(const WCHAR *a, const WCHAR *b, const WCHAR *c)
{
    SIZE_T n = vx_wcslen(a) + vx_wcslen(b) + vx_wcslen(c) + 3;
    WCHAR *m = HeapAlloc(GetProcessHeap(), 0, n * sizeof(WCHAR));
    if (!m) return NULL;
    vx_wcscpyn(m, a, n);
    vx_wcscatn(m, b, n);
    vx_wcscatn(m, c, n);
    return m;
}

/* Whoever started this program has been told that it runs, so nobody else says
 * why it does not. */
static void say_error(const WCHAR *path, DWORD err)
{
    WCHAR *t = NULL;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                   NULL, err, 0, (WCHAR *)&t, 0, NULL);
    if (t) {                                       /* ("%1 is not a valid Win32 application.") */
        WCHAR m[MAX_PATH + 600];
        const WCHAR *s = t;
        SIZE_T n = 0;
        for (; *s && n < 560; s++)
            if (s[0] == '%' && s[1] == '1') { m[n] = 0; vx_wcscatn(m, path, MAX_PATH + 600); n = vx_wcslen(m); s++; }
            else m[n++] = *s;
        m[n] = 0;
        if (g_console) {
            char a[1800];
            DWORD put;
            int c = WideCharToMultiByte(GetConsoleOutputCP(), 0, m, (int)n, a, sizeof(a), NULL, NULL);
            WriteFile(GetStdHandle(STD_ERROR_HANDLE), a, c, &put, NULL);
        } else MessageBoxW(NULL, m, path, MB_OK | MB_ICONERROR | MB_SETFOREGROUND);
        LocalFree(t);
    }
}

/* Ctrl+C and Ctrl+Break go to every program of the console: the program decides
 * what they do, this one only waits for it. Closing the window or logging off
 * gives each a few seconds: as long as the program needs of them. */
static BOOL WINAPI on_ctrl(DWORD what)
{
    if (what != CTRL_C_EVENT && what != CTRL_BREAK_EVENT && g_child) WaitForSingleObject(g_child, INFINITE);
    return what == CTRL_C_EVENT || what == CTRL_BREAK_EVENT;
}

/* it needs administrator rights, and whoever started it did not ask for them */
static DWORD start_elevated(const WCHAR *path, const WCHAR *args, int show)
{
    SHELLEXECUTEINFOW se;
    while (*args == ' ' || *args == '\t') args++;
    vx_memset(&se, 0, sizeof(se));
    se.cbSize = sizeof(se);
    se.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    se.lpVerb = L"runas";
    se.lpFile = path;
    se.lpParameters = args;
    se.nShow = show;
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    if (!ShellExecuteExW(&se)) return GetLastError();
    g_child = se.hProcess;
    return 0;
}

/* Waits for the program. First until it waits for input itself; then this
 * process says the same of itself: that ends the busy cursor, and the wait of
 * whoever started it (WaitForInputIdle). */
static void wait_for_child(void)
{
    MSG m;
    if (g_console) { WaitForSingleObject(g_child, INFINITE); return; }
    WaitForInputIdle(g_child, 60000);
    PostThreadMessageW(GetCurrentThreadId(), WM_NULL, 0, 0);
    GetMessageW(&m, NULL, 0, 0);
    while (MsgWaitForMultipleObjects(1, &g_child, FALSE, INFINITE, QS_ALLINPUT) == WAIT_OBJECT_0 + 1)
        while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
}

/* ---- Vista's box ---------------------------------------------------------------
 * Vista's Explorer starts what is in the Run key inside a
 * job, to hold it back for the first minute after a sign-in, and what is in that
 * job may not leave it and stays in it (measured: tests/vxtest.c). Before Windows 8
 * a process can be in one job only, so such a program can put no child into a job
 * of its own: none of a browser's sandboxed children starts, and Discord, Spotify
 * or Brave, which like to start at sign-in, end.
 * So the program gets Explorer itself as its parent, and starts as it would from
 * the Start menu: Microsoft Learn, UpdateProcThreadAttribute, PROC_THREAD_ATTRIBUTE_
 * PARENT_PROCESS: "Attributes inherited from the specified process include handles, the
 * device map, processor affinity, priority, quotas, the process token, and job
 * object". Only when it is Explorer that started this program, with the same rights: any
 * other program's job is meant to hold what is in it. */
#if VX_OS < 601
static BOOL same_logon(HANDLE p)
{
    TOKEN_STATISTICS a, b;
    HANDLE t;
    DWORD n;
    BOOL ok = FALSE;
    if (OpenProcessToken(p, TOKEN_QUERY, &t)) {
        ok = GetTokenInformation(t, TokenStatistics, &a, sizeof(a), &n);
        CloseHandle(t);
    }
    if (!ok || !OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t)) return FALSE;
    /* (with administrator rights it is another logon; a restricted token is not) */
    ok = GetTokenInformation(t, TokenStatistics, &b, sizeof(b), &n) && !IsTokenRestricted(t) &&
         a.AuthenticationId.LowPart == b.AuthenticationId.LowPart && a.AuthenticationId.HighPart == b.AuthenticationId.HighPart;
    CloseHandle(t);
    return ok;
}

static HANDLE explorer_outside(void)
{
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION x;
    WCHAR image[MAX_PATH], explorer[MAX_PATH];
    BOOL in = FALSE;
    UINT n = GetSystemWindowsDirectoryW(explorer, MAX_PATH);
    HANDLE p;
    if (!IsProcessInJob(GetCurrentProcess(), NULL, &in) || !in ||
        !QueryInformationJobObject(NULL, JobObjectExtendedLimitInformation, &x, sizeof(x), NULL) ||
        (x.BasicLimitInformation.LimitFlags & (JOB_OBJECT_LIMIT_BREAKAWAY_OK | JOB_OBJECT_LIMIT_SILENT_BREAKAWAY_OK)))
        return NULL;
    if (!n || n > MAX_PATH - 16 || !caller_image(image)) return NULL;
    vx_wcscatn(explorer, L"\\explorer.exe", MAX_PATH);
    if (vx_wcsicmp(image, explorer) || !(p = caller(PROCESS_CREATE_PROCESS | PROCESS_QUERY_INFORMATION))) return NULL;
    if (IsProcessInJob(p, NULL, &in) && !in && same_logon(p)) return p;
    CloseHandle(p);
    return NULL;
}

/* (Explorer gives a program of these no handles, and its low priority is the box's) */
static BOOL start_outside(HANDLE explorer, const WCHAR *path, WCHAR *line, const STARTUPINFOW *si, PROCESS_INFORMATION *pi)
{
    ULONG_PTR room[32];
    STARTUPINFOEXW ex;
    SIZE_T size = sizeof(room);
    ex.StartupInfo = *si;
    ex.StartupInfo.cb = sizeof(ex);
    ex.StartupInfo.dwFlags &= ~STARTF_USESTDHANDLES;
    ex.lpAttributeList = (LPPROC_THREAD_ATTRIBUTE_LIST)room;
    return InitializeProcThreadAttributeList(ex.lpAttributeList, 1, 0, &size) &&
           UpdateProcThreadAttribute(ex.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_PARENT_PROCESS, &explorer, sizeof(explorer), NULL, NULL) &&
           CreateProcessW(path, line, NULL, NULL, FALSE, NORMAL_PRIORITY_CLASS | EXTENDED_STARTUPINFO_PRESENT, NULL, NULL, &ex.StartupInfo, pi);
}
#else                                                        /* (7's Explorer has no such job) */
static HANDLE explorer_outside(void) { return NULL; }
static BOOL start_outside(HANDLE explorer, const WCHAR *path, WCHAR *line, const STARTUPINFOW *si, PROCESS_INFORMATION *pi) { return FALSE; }
#endif

/* ---- Vista: a Visual C++ setup of Microsoft's that refuses it ---------------------
 * vc_redist.x64.exe and its kind from 14.30 on end with 1 on Vista, and so does
 * the setup that brought it along. What it would install, VistaExt has for the
 * programs it runs (vxctl runtimes): that is put in place instead, and only when it
 * is there is the answer "done". Otherwise Microsoft's own runs, and says what it says. */
#if VX_OS < 601
static BOOL has_word(const WCHAR *s, const WCHAR *w)
{
    SIZE_T n = vx_wcslen(w);
    for (; *s; s++) if (!vx_wcsnicmp(s, w, n)) return TRUE;
    return FALSE;
}

static BOOL too_new_redist(const WCHAR *path)
{
    DWORD (WINAPI *size_fn)(LPCWSTR, LPDWORD);
    BOOL (WINAPI *info_fn)(LPCWSTR, DWORD, DWORD, LPVOID);
    BOOL (WINAPI *query_fn)(LPCVOID, LPCWSTR, LPVOID *, PUINT);
    WCHAR dll[MAX_PATH], q[80], *name;
    struct { WORD lang, cp; } *tr;
    VS_FIXEDFILEINFO *fi;
    HMODULE m;
    DWORD h, size;
    BYTE *d;
    UINT n;
    BOOL r = FALSE;
    if (!GetSystemDirectoryW(dll, MAX_PATH - 16)) return FALSE;
    vx_wcscatn(dll, L"\\version.dll", MAX_PATH);
    if (!(m = LoadLibraryW(dll))) return FALSE;
    size_fn = (void *)GetProcAddress(m, "GetFileVersionInfoSizeW");
    info_fn = (void *)GetProcAddress(m, "GetFileVersionInfoW");
    query_fn = (void *)GetProcAddress(m, "VerQueryValueW");
    if (!size_fn || !info_fn || !query_fn || !(size = size_fn(path, &h)) || size > 1 << 20 ||
        !(d = HeapAlloc(GetProcessHeap(), 0, size))) return FALSE;
    if (info_fn(path, 0, size, d) && query_fn(d, L"\\", (void **)&fi, &n) && n >= sizeof(*fi) &&
        fi->dwFileVersionMS >= ((14u << 16) | 30u) && fi->dwFileVersionMS < (15u << 16) &&
        query_fn(d, L"\\VarFileInfo\\Translation", (void **)&tr, &n) && n >= 4) {
        wsprintfW(q, L"\\StringFileInfo\\%04x%04x\\ProductName", tr->lang, tr->cp);
        r = query_fn(d, q, (void **)&name, &n) && n && has_word(name, L"Microsoft Visual C++") && has_word(name, L"Redistributable");
    }
    HeapFree(GetProcessHeap(), 0, d);
    return r;
}

static DWORD wait_code(HANDLE p)
{
    DWORD code = 1;
    WaitForSingleObject(p, INFINITE);
    GetExitCodeProcess(p, &code);
    CloseHandle(p);
    return code;
}

/* TRUE: the runtime is there */
static BOOL redist(const WCHAR *path, const WCHAR *args)
{
    static const WCHAR what[] = L"runtimes get --only vcredist";
    static const WCHAR *const not_ours[] = { L"/uninstall", L"-uninstall", L"/layout", L"-layout", L"/?", L"-?", L"/help", L"-help" };
    WCHAR ctl[MAX_PATH], line[MAX_PATH + 48];
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    DWORD maj, min, code;
    unsigned i;
    vx_real_version(&maj, &min);
    if (maj != 6 || min != 0) return FALSE;
    for (i = 0; i < sizeof(not_ours) / sizeof(not_ours[0]); i++) if (has_word(args, not_ours[i])) return FALSE;
    if (!too_new_redist(path) || !tool_path(L"vxctl.exe", ctl)) return FALSE;
    wsprintfW(line, L"\"%s\" %s", ctl, what);
    vx_memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    if (!CreateProcessW(ctl, line, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) return FALSE;
    CloseHandle(pi.hThread);
    if ((code = wait_code(pi.hProcess)) == 5) {                /* it needs administrator rights, as Microsoft's asks for them */
        if (start_elevated(ctl, what, SW_HIDE) || !g_child) return FALSE;
        code = wait_code(g_child);
        g_child = NULL;
    }
    if (code) return FALSE;
    if (!has_word(args, L"/q") && !has_word(args, L"-q") && !has_word(args, L"/passive") && !has_word(args, L"-passive") &&
        !has_word(args, L"/s") && !has_word(args, L"-s"))
        MessageBoxW(NULL, L"This version of Microsoft's setup does not install on Windows Vista.\n\nVistaExt has put the newest Visual C++ "
                          L"runtime in place itself, for the programs it runs.", L"VistaExt", MB_OK | MB_ICONINFORMATION | MB_SETFOREGROUND);
    return TRUE;
}
#else
static BOOL redist(const WCHAR *path, const WCHAR *args) { (void)path; (void)args; return FALSE; }
#endif

static DWORD run(void)
{
    WCHAR name[MAX_PATH], path[MAX_PATH], req[MAX_PATH + 16], rep[128];
    const WCHAR *c = GetCommandLineW(), *args, *e;
    WCHAR *line;
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    DWORD flags, err, code = 0;
    HANDLE explorer;
    BOOL quote, outside;
    /* past this program's own name, then the program's: "<name>.exe" */
    if (*c == '"') {
        for (c++; *c && *c != '"'; c++) ;
        if (*c) c++;
    } else while (*c && *c != ' ') c++;
    while (*c == ' ') c++;
    if (*c != '"') return ERROR_INVALID_PARAMETER;
    for (e = ++c; *e && *e != '"'; e++) ;
    if (!*e || e == c || e - c >= MAX_PATH) return ERROR_INVALID_PARAMETER;
    vx_wcscpyn(name, c, (SIZE_T)(e - c) + 1);
    for (c = e + 1; *c == ' '; c++) ;

    if (!find_program(name, c, path, &args, &quote)) { say_error(name, ERROR_FILE_NOT_FOUND); return ERROR_FILE_NOT_FOUND; }
    if (redist(path, args)) return 0;
    g_ours = registered(path, NULL, NULL);
    if (!g_ours) {                                 /* a new one of that name? the service knows */
        vx_wcscpyn(req, L"PREPARE ", MAX_PATH + 16);
        vx_wcscatn(req, path, MAX_PATH + 16);
        vx_pipe_call(req, rep, 128, 30000, TRUE);
        g_ours = registered(path, NULL, NULL);
    }
    hook_import(L"kernel32.dll");
    hook_import(L"kernelbase.dll");
    if (!g_real) { say_error(path, ERROR_NOT_SUPPORTED); return ERROR_NOT_SUPPORTED; }       /* (without it: vxrun again, and so on) */
    line = quote ? copy_line(L"\"", path, L"\"") : copy_line(c, L"", L"");
    if (quote && line) {
        WCHAR *full_line = copy_line(line, args, L"");
        HeapFree(GetProcessHeap(), 0, line);
        line = full_line;
    }
    if (!line) return ERROR_NOT_ENOUGH_MEMORY;

    /* what this process was given goes on: the start information as it is
     * (shortcut, window state, the C runtime's files), and every handle */
    GetStartupInfoW(&si);
    flags = GetPriorityClass(GetCurrentProcess());
    if (g_console) {
        if (!GetConsoleCP()) flags |= DETACHED_PROCESS;             /* without a console, as whoever started it wanted */
        SetConsoleCtrlHandler(on_ctrl, TRUE);
    }
    explorer = g_ours && !g_console ? explorer_outside() : NULL;
    outside = explorer && start_outside(explorer, path, line, &si, &pi);
    if (explorer) CloseHandle(explorer);
    if (!outside && !CreateProcessW(path, line, NULL, NULL, TRUE, flags, NULL, NULL, &si, &pi)) {
        HeapFree(GetProcessHeap(), 0, line);
        err = GetLastError();
        if (err == ERROR_ELEVATION_REQUIRED)
            err = start_elevated(path, args, si.dwFlags & STARTF_USESHOWWINDOW ? si.wShowWindow : SW_SHOWNORMAL);
        if (err) {
            if (err != ERROR_CANCELLED) say_error(path, err);
            return err;
        }
        if (!g_child) return 0;                    /* (handed to a running program) */
    } else {
        HeapFree(GetProcessHeap(), 0, line);
        g_child = pi.hProcess;
        if (!g_console) AllowSetForegroundWindow(pi.dwProcessId);
        CloseHandle(pi.hThread);
    }
    /* the program has its own: a pipe must end when the program closes it */
    if (si.dwFlags & STARTF_USESTDHANDLES) {
        HANDLE h[3];
        int i;
        h[0] = si.hStdInput; h[1] = si.hStdOutput; h[2] = si.hStdError;
        for (i = 0; i < 3; i++)
            if (h[i] && h[i] != INVALID_HANDLE_VALUE && (i < 1 || h[i] != h[0]) && (i < 2 || h[i] != h[1]))
                CloseHandle(h[i]);
    }
    wait_for_child();
    GetExitCodeProcess(g_child, &code);
    return code;
}

void WinMainCRTStartup(void) { ExitProcess(run()); }
void mainCRTStartup(void) { g_console = TRUE; ExitProcess(run()); }
