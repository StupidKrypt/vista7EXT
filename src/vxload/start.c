/* start.c - the programs this one starts, and what the service is told (reports). */
#include "vxload_int.h"
#include "../common/ntpipe.h"
#include "../common/startproc.h"

/* ---- the programs it starts ------------------------------------------------------
 * A program often unpacks and starts a helper that cannot run by itself
 * (Discord's Update.exe). Every process start in Windows ends in
 * NtCreateUserProcess, also one made by Windows' own DLLs (ShellExecute, COM):
 * right before it, VistaExt's service is asked (\\.\pipe\VistaExt "PREPARE
 * [setup ]<path>") with the path Windows resolved. It registers the program if it
 * needs VistaExt - or to watch it, if it is a setup's helper that runs by itself. */
static void *g_real_cup;
BOOL g_bystander;

/* "PREPARE [setup ]<path>" to VistaExt's service; the answer means it is done.
 * It acts as this program (the file work is this user's) and bounds its own
 * work (5 s for its lock, then the registration): 30 s at most for all of it. */
static void ask_service(const WCHAR *path, SIZE_T n)
{
    WCHAR req[MAX_PATH + 32];
    ULONG k;
    if (n > MAX_PATH) return;
    k = ntpipe_add(req, 0, MAX_PATH + 32, g_setup ? L"PREPARE setup " : L"PREPARE ", 20);
    k = ntpipe_add(req, k, MAX_PATH + 32, path, (ULONG)n);
    if (!ntpipe_tell(req, k + 1, 3000, 30000, TRUE)) trace("the service did not answer", NULL, NULL);
}

/* ---- automatic error reports (the service: src/vxauto/reports.c) -------------
 * Each program VistaExt runs or watches says so when it starts ("RUNS"), so
 * that the service can wait for its end, and a setup or a program names each
 * program it has started that will not say so itself ("CHILD"). The service
 * opens the process before it answers, so even one that ends at once is seen
 * with its exit code. Nothing is sent while the reports are switched off
 * (HKLM\SOFTWARE\VistaExt "Reports" = 0), and a service that is busy or not
 * there is not waited for. */
#define TELL_MAX 900             /* characters of a message (the service takes 1023) */
static BOOL g_reports;

/* the kind of this program, in one letter: w watched only, s setup, m any other */
void reports_begin(void)
{
    static WCHAR req[TELL_MAX];                       /* (once, before the program has threads) */
    const UNICODE_STRING *c = &NtCurrentTeb()->Peb->ProcessParameters->CommandLine;
    HANDLE key = key_open(L"\\Registry\\Machine\\SOFTWARE\\VistaExt");
    ULONG on = 1, k;
    if (!key) return;
    key_dword(key, L"Reports", &on);                  /* (not there: on) */
    NtClose(key);
    if (!on) return;
    g_reports = TRUE;
    k = ntpipe_add(req, 0, TELL_MAX, g_watch ? L"RUNS w " : g_setup ? L"RUNS s " : L"RUNS m ", 8);
    k = ntpipe_add(req, k, TELL_MAX, c->Buffer, c->Length / sizeof(WCHAR));
    ntpipe_tell(req, k + 1, 200, 2000, FALSE);
}

static void tell_child(HANDLE process, const WCHAR *cmd, SIZE_T n)
{
    WCHAR req[TELL_MAX];
    ULONG k;
    PROCESS_BASIC_INFORMATION pbi;
    if (NtQueryInformationProcess(process, ProcessBasicInformation, &pbi, sizeof(pbi), NULL) < 0) return;
    k = ntpipe_add(req, 0, TELL_MAX, L"CHILD ", 6);
    k = ntpipe_num(req, k, TELL_MAX, (ULONG_PTR)pbi.UniqueProcessId);
    k = ntpipe_add(req, k, TELL_MAX, L" ", 1);
    k = ntpipe_add(req, k, TELL_MAX, cmd, (ULONG)n);
    ntpipe_tell(req, k + 1, 200, 2000, FALSE);
}

/* a text of the new process's parameters: until they are normalized, its
 * buffer is an offset from the block */
static const WCHAR *params_text(const RTL_USER_PROCESS_PARAMETERS *pp, const UNICODE_STRING *t)
{
    return pp->Flags & 1 ? t->Buffer : (const WCHAR *)((const BYTE *)pp + (ULONG_PTR)t->Buffer);
}

/* ---- "msiexec /i <package>" ---------------------------------------------------------
 * Windows Installer checks a package against the real Windows, whatever the program
 * that starts it was told. mvx.dll has msifix look at the package first; one that
 * needs a change is installed from VistaExt's copy, so msiexec gets another command
 * line. NULL: none of this; else the parameters to start it with (to be destroyed). */
static WCHAR *text_copy(const RTL_USER_PROCESS_PARAMETERS *pp, const UNICODE_STRING *t)
{
    SIZE_T n = t->Length / sizeof(WCHAR), i;
    const WCHAR *s = params_text(pp, t);
    WCHAR *c = RtlAllocateHeap(NtCurrentTeb()->Peb->ProcessHeap, 0, (n + 1) * sizeof(WCHAR));
    if (!c) return NULL;
    for (i = 0; i < n; i++) c[i] = s[i];
    c[n] = 0;
    return c;
}

static RTL_USER_PROCESS_PARAMETERS *package_params(const RTL_USER_PROCESS_PARAMETERS *pp)
{
    typedef WCHAR *(WINAPI *ask_fn)(const WCHAR *, const WCHAR *);
    HANDLE heap = NtCurrentTeb()->Peb->ProcessHeap;
    RTL_USER_PROCESS_PARAMETERS *np = NULL;
    WCHAR *cmd, *dir, *fixed = NULL;
    UNICODE_STRING us;
    ask_fn ask;
    if (!(pp->Flags & 1)) return NULL;                       /* (CreateProcess makes them with pointers) */
    cmd = text_copy(pp, &pp->CommandLine);
    dir = text_copy(pp, &pp->CurrentDirectory.DosPath);
    if (cmd && dir && (ask = (ask_fn)own_function(L"mvx.dll", "VxPackageCommand"))) fixed = ask(cmd, dir);
    if (fixed) {
        ustr(&us, fixed, wlen(fixed));
        us.MaximumLength += sizeof(WCHAR);
        /* as kernel32 makes them, then what it sets afterwards */
        if (RtlCreateProcessParametersEx(&np, &pp->ImagePathName, &pp->DllPath, &pp->CurrentDirectory.DosPath, &us,
                                         pp->Environment, &pp->WindowTitle, &pp->Desktop, &pp->ShellInfo, &pp->RuntimeInfo, 1) < 0) np = NULL;
        else {
            np->Flags = pp->Flags;
            np->DebugFlags = pp->DebugFlags;
            np->ConsoleHandle = pp->ConsoleHandle;
            np->ConsoleFlags = pp->ConsoleFlags;
            np->hStdInput = pp->hStdInput;
            np->hStdOutput = pp->hStdOutput;
            np->hStdError = pp->hStdError;
            np->CurrentDirectory.Handle = pp->CurrentDirectory.Handle;
            np->dwX = pp->dwX;
            np->dwY = pp->dwY;
            np->dwXSize = pp->dwXSize;
            np->dwYSize = pp->dwYSize;
            np->dwXCountChars = pp->dwXCountChars;
            np->dwYCountChars = pp->dwYCountChars;
            np->dwFillAttribute = pp->dwFillAttribute;
            np->dwFlags = pp->dwFlags;
            np->wShowWindow = pp->wShowWindow;
            np->EnvironmentSize = pp->EnvironmentSize;
            trace_w("msiexec gets a fixed package:", fixed, wlen(fixed));
        }
        RtlFreeHeap(heap, 0, fixed);
    }
    if (cmd) RtlFreeHeap(heap, 0, cmd);
    if (dir) RtlFreeHeap(heap, 0, dir);
    return np;
}

/* Windows' own programs and programs already registered are not asked about. (An
 * elevated start through ShellExecute "runas" is made by Windows' AppInfo
 * service, not here: shellvx asks for it.) */
static NTSTATUS NTAPI hook_cup(PHANDLE ph, PHANDLE th, ACCESS_MASK pa, ACCESS_MASK ta, PVOID poa, PVOID toa, ULONG pf,
                               ULONG tf, PVOID params, PVOID info, PVOID attrs)
{
    RTL_USER_PROCESS_PARAMETERS *pp = params, *np = NULL;
    BOOL tell = FALSE, ours = FALSE;
    NTSTATUS st;
    if (pp && pp->ImagePathName.Length) {
        const WCHAR *b = params_text(pp, &pp->ImagePathName);
        SIZE_T n = pp->ImagePathName.Length / sizeof(WCHAR), pre = vx_nt_prefix(b, n);
        b += pre;
        n -= pre;
        if (n <= 7 || b[1] != ':') ;                         /* (not on a drive) */
        else if (vx_in_windows(b, n)) {
            UNICODE_STRING us;
            ustr(&us, b, n);
            tell = g_setup;                                  /* a setup's msiexec, regsvr32, cmd ... */
            if (!g_bystander && is_file(&us, L"msiexec.exe") && (np = package_params(pp))) params = pp = np;
        }
        else if (g_bystander) ours = child_registered(b, n, FALSE);         /* (nothing is asked for it) */
        else if (child_registered(b, n, TRUE)) ours = TRUE;
        else {
            trace_w("a program about to start:", b, n);
            ask_service(b, n);
            ours = child_registered(b, n, FALSE);
            tell = !ours;                                    /* (a registered one says so itself) */
        }
    }
    /* (one made for a newer Windows starts from here as it is, without vxrun) */
    st = vx_start((vx_cup_fn)g_real_cup, ph, th, pa, ta, poa, toa, pf, tf, params, info, attrs, ours, NULL);
    /* its first thread does not run yet (Windows starts it afterwards) */
    if (st >= 0 && tell && g_reports && ph && *ph && pp && pp->CommandLine.Length) {
        const WCHAR *cl = params_text(pp, &pp->CommandLine);
        if (cl) tell_child(*ph, cl, pp->CommandLine.Length / sizeof(WCHAR));
    }
    if (np) RtlDestroyProcessParameters(np);
    return st;
}

void start_hook(void) { stub_hook("NtCreateUserProcess", (void *)hook_cup, &g_real_cup); }
