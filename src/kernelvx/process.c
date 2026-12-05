/* kernelvx - starting processes: the attributes, jobs and mitigation policies these
 * Windows lack, and the programs that Windows' services start for this one. */
#include "kernelvx_int.h"
#include "../common/windir.h"

#if VX_OS < 602
/* AssignProcessToJobObject: since Windows 8 a process can be in several jobs
 * (nested jobs); on Vista and 7 the call fails with ERROR_ACCESS_DENIED for a
 * process that is in one already. Programs made for Windows 10 end the child
 * then and start it again: Chromium's network process, without end (until the
 * memory was used up) when the program was started from the Run key on Vista,
 * which keeps those in a job of its own for the first 60 seconds ("boxed").
 * A job that only ties the child's life to this program's, or limits what it
 * uses, is left out: the child runs, outside that job. One that restricts what
 * the child may do (a sandbox: user interface limits, no processes of its own)
 * is never said to work when it does not. */
VX_EXPORT BOOL WINAPI vx_AssignProcessToJobObject(HANDLE job, HANDLE process)
{
    JOBOBJECT_BASIC_UI_RESTRICTIONS ui;
    JOBOBJECT_BASIC_LIMIT_INFORMATION lim;
    BOOL in = FALSE;
    if (AssignProcessToJobObject(job, process)) return TRUE;
    if (GetLastError() != ERROR_ACCESS_DENIED) return FALSE;
    if (IsProcessInJob(process, NULL, &in) && in &&
        QueryInformationJobObject(job, JobObjectBasicUIRestrictions, &ui, sizeof(ui), NULL) && !ui.UIRestrictionsClass &&
        QueryInformationJobObject(job, JobObjectBasicLimitInformation, &lim, sizeof(lim), NULL) &&
        !(lim.LimitFlags & JOB_OBJECT_LIMIT_ACTIVE_PROCESS)) {
        VX_TRACE("AssignProcessToJobObject: already in a job, and this Windows has no nested ones; left out of the second");
        SetLastError(ERROR_SUCCESS);
        return TRUE;
    }
    SetLastError(ERROR_ACCESS_DENIED);
    return FALSE;
}
#endif

/* ---- starting child processes -----------------------------------------------
 * A program told it runs on Windows 10 asks CreateProcess for attributes that
 * only Windows 8/10 know (job lists, child-process policy, desktop-app policy,
 * the 64-bit mitigation-policy mask, ...). Vista/7 refuse them, the child is
 * never started, and programs like Chromium give up ("GPU process isn't
 * usable"). Such attributes are left out instead: the child starts without
 * those extra restrictions, as it would on this Windows anyway. With
 * VX_TRACE=1 each change is reported. */
#define VX_ATTR_MITIGATION 0x00020007

static void trace_hex(const char *what, DWORD v)
{
    char b[96];
    int n = 0, i;
    while (*what && n < 80) b[n++] = *what++;
    b[n++] = ' '; b[n++] = '0'; b[n++] = 'x';
    for (i = 7; i >= 0; i--) b[n++] = "0123456789abcdef"[(v >> (i * 4)) & 15];
    b[n] = 0;
    vx_trace(b);
}

/* the attributes this build's Windows knows (Vista: the first two; Windows
 * 7 adds processor groups, NUMA, UMS and the mitigation policy; 8 adds
 * AppContainer security capabilities) */
static BOOL attr_known_here(DWORD_PTR attr)
{
    switch (attr) {
    case 0x00020000:            /* PARENT_PROCESS */
    case 0x00020002:            /* HANDLE_LIST */
        return TRUE;
    case 0x00030003:            /* GROUP_AFFINITY */
    case 0x00020004:            /* PREFERRED_NODE */
    case 0x00030005:            /* IDEAL_PROCESSOR */
    case 0x00030006:            /* UMS_THREAD */
    case VX_ATTR_MITIGATION:
        return VX_OS >= 601;
    case 0x00020009:            /* SECURITY_CAPABILITIES */
        return VX_OS >= 602;
    default:
        return FALSE;
    }
}

LPWSTR WINAPI vx_GetCommandLineW(void);          /* main.c: with the extra arguments */

/* Only a program that runs its children without a sandbox ("--no-sandbox",
 * which VistaExt gives Chromium/Electron programs) gets the lenient
 * handling: for it these attributes are only extra hardening of children
 * that must start. A program WITH a sandbox relies on them: told "done"
 * without them, its sandboxed child notices and stops (Firefox's content
 * processes did), so there they fail exactly as on this Windows. */
static BOOL lenient_attributes(void)
{
    static int on = -1;
    if (on < 0) {
        const WCHAR *c = vx_GetCommandLineW();
        /* VX_LENIENT_CHILDREN=1 asks for it for any program (and its children) */
        on = GetEnvironmentVariableW(L"VX_LENIENT_CHILDREN", NULL, 0) != 0;
        for (; !on && c && *c; c++) if (!vx_wcsnicmp(c, L"--no-sandbox", 12)) { on = 1; break; }
    }
    return on;
}

#if VX_OS >= 601
/* A reduced mitigation mask must live on (the list keeps a pointer to it
 * until CreateProcess): a program uses only a few distinct masks, so each
 * one gets a slot here, kept for the process. NULL: the table is full. */
static void *mask_slot(ULONGLONG v)
{
    static volatile LONG used;
    static ULONGLONG slots[32];
    LONG i, n = used;
    for (i = 0; i < n && i < 32; i++)
        if (slots[i] == v) return &slots[i];
    if ((i = InterlockedIncrement(&used) - 1) >= 32) { InterlockedDecrement(&used); return NULL; }
    slots[i] = v;                     /* (a racing twin only costs a slot) */
    return &slots[i];
}
#endif

VX_EXPORT BOOL WINAPI vx_UpdateProcThreadAttribute(LPPROC_THREAD_ATTRIBUTE_LIST list, DWORD flags, DWORD_PTR attr,
                                                   PVOID value, SIZE_T size, PVOID prev, PSIZE_T retsize)
{
#if VX_OS >= 602
    /* Windows 8 takes any 8-byte mitigation mask here and checks it only in
     * CreateProcess, which then fails with ERROR_INVALID_PARAMETER for a
     * policy it does not know - measured in the test VMs (tests/vm/mitigtest,
     * build 9200, 64- and 32-bit alike): DEP, ATL thunks and SEHOP (bits 0-2)
     * and the 2-bit fields at bits 8 to 32 (forced relocation, heap
     * termination, bottom-up and high-entropy ASLR, strict handle checks,
     * win32k calls, extension points) are accepted; every field from bit 36
     * on (8.1's dynamic code and CFG, Windows 10's) is refused. So for a
     * program with the lenient handling, the policies Windows 8 knows are
     * given to Windows - from a copy, since the list keeps a pointer to the
     * value until CreateProcess - and the others are left out. (8.1 accepts
     * all of Windows 8's too.) Windows 10's 16-byte form keeps its first
     * mask. A sandboxed program gets Windows' own answer, as below. */
    if (attr == VX_ATTR_MITIGATION && value && size >= sizeof(ULONGLONG) && lenient_attributes()) {
        ULONGLONG m = *(ULONGLONG *)value & 0x333333307ULL, *keep;
        if (m != *(ULONGLONG *)value || size != sizeof(ULONGLONG))
            trace_hex("UpdateProcThreadAttribute: mitigation mask reduced to Windows 8's, was", (DWORD)*(ULONGLONG *)value);
        if (!m) { SetLastError(ERROR_SUCCESS); return TRUE; }
        if ((keep = mask_slot(m)) &&
            UpdateProcThreadAttribute(list, flags, attr, keep, sizeof(ULONGLONG), prev, retsize)) return TRUE;
    }
#endif
    if (UpdateProcThreadAttribute(list, flags, attr, value, size, prev, retsize)) return TRUE;
    if (!lenient_attributes()) return FALSE;
#if VX_OS == 601
    /* Windows 7 refuses any mask that is not 4 bytes here (error 24, also
     * measured with mitigtest) and knows DEP, ATL thunks and SEHOP only. */
    if (attr == VX_ATTR_MITIGATION && value && size > sizeof(DWORD)) {
        /* Windows 7 takes a 32-bit mask with DEP / ATL thunk / SEHOP only. The
         * list keeps a pointer to the value, so it must live on: lists are
         * few and small. */
        ULONGLONG m = *(ULONGLONG *)value & 0x7;
        void *keep;
        trace_hex("UpdateProcThreadAttribute: mitigation mask reduced to Windows 7's, was", (DWORD)*(ULONGLONG *)value);
        if (!m) { SetLastError(ERROR_SUCCESS); return TRUE; }
        /* the slot's first 4 bytes hold the 32-bit mask (x86 and x64 are little-endian) */
        if ((keep = mask_slot(m)) && UpdateProcThreadAttribute(list, flags, attr, keep, sizeof(DWORD), NULL, NULL))
            return TRUE;
    }
#endif
    if (!attr_known_here(attr) || attr == VX_ATTR_MITIGATION) {
        trace_hex("UpdateProcThreadAttribute: left out attribute this Windows lacks:", (DWORD)attr);
        SetLastError(ERROR_SUCCESS);
        return TRUE;
    }
    return FALSE;
}

/* ---- programs that Windows' services start for this one --------------------------
 * Every program that this one starts itself is looked at in vxload
 * (src/vxload/start.c). Two kinds are started by Windows' services instead: one
 * that asks for administrator rights (shellvx), and a service that this program
 * registers (advapivx). So VistaExt's service is asked about these here
 * (\\.\pipe\VistaExt "PREPARE <path>"): if it cannot run on this Windows by
 * itself, it is registered before Windows loads it. Nothing is asked for Windows'
 * own programs, for programs already registered, or when the service is not there. */
/* one candidate program name (no quotes) -> its full long path */
static BOOL resolve_name(const WCHAR *name, LPCWSTR dir, WCHAR *out);

/* The program a command line starts, found the way CreateProcess finds it
 * (Microsoft Learn, CreateProcess, lpCommandLine): a quoted first token is
 * the name; an unquoted one with spaces is tried at each space in turn
 * ("C:\Program Files\a b\c.exe -x": C:\Program.exe, C:\Program Files\a.exe,
 * C:\Program Files\a b\c.exe), the first that exists wins. */
static BOOL resolve_child(LPCWSTR file, LPCWSTR dir, WCHAR *out)
{
    WCHAR tok[MAX_PATH];
    SIZE_T n = 0;
    if (!file) return FALSE;
    while (*file == ' ' || *file == '\t') file++;
    if (*file == '"') {
        file++;
        while (*file && *file != '"' && n < MAX_PATH - 5) tok[n++] = *file++;
        tok[n] = 0;
        return n && resolve_name(tok, dir, out);
    }
    for (;;) {
        while (*file && *file != ' ' && *file != '\t' && n < MAX_PATH - 5) tok[n++] = *file++;
        tok[n] = 0;
        if (!n) return FALSE;
        if (resolve_name(tok, dir, out)) return TRUE;
        if (!*file || n >= MAX_PATH - 5) return FALSE;
        tok[n++] = *file++;                         /* the space: try the longer name */
    }
}

static BOOL resolve_name(const WCHAR *name, LPCWSTR dir, WCHAR *out)
{
    WCHAR tok[MAX_PATH], tmp[MAX_PATH];
    SIZE_T n;
    WCHAR *fp;
    vx_wcscpyn(tok, name, MAX_PATH);
    n = vx_wcslen(tok);
    if (!n) return FALSE;
    {   /* no extension: Windows tries ".exe" */
        SIZE_T i = n;
        while (i && tok[i - 1] != '.' && tok[i - 1] != '\\' && tok[i - 1] != '/') i--;
        if (!i || tok[i - 1] != '.') vx_wcscatn(tok, L".exe", MAX_PATH);
    }
    if (tok[1] == ':' || (tok[0] == '\\' && tok[1] == '\\')) {
        if (!GetFullPathNameW(tok, MAX_PATH, tmp, &fp)) return FALSE;
    } else if (dir && dir[0] && (tok[0] != '\\')) {
        WCHAR both[MAX_PATH * 2];            /* no wsprintf: kernelvx does not load user32 */
        vx_wcscpyn(both, dir, MAX_PATH * 2);
        vx_wcscatn(both, L"\\", MAX_PATH * 2);
        vx_wcscatn(both, tok, MAX_PATH * 2);
        if (GetFileAttributesW(both) == INVALID_FILE_ATTRIBUTES || !GetFullPathNameW(both, MAX_PATH, tmp, &fp))
            if (!SearchPathW(NULL, tok, NULL, MAX_PATH, tmp, &fp)) return FALSE;
    } else if (!SearchPathW(NULL, tok, NULL, MAX_PATH, tmp, &fp)) return FALSE;
    if (GetFileAttributesW(tmp) == INVALID_FILE_ATTRIBUTES) return FALSE;      /* not there: the next candidate */
    vx_real_path(tmp, out);
    return TRUE;
}

static BOOL reg_has(const WCHAR *key, const WCHAR *value, DWORD *dw)
{
    HKEY k;
    DWORD cb = sizeof(*dw), type;
    LONG r;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, key, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) return FALSE;
    r = RegQueryValueExW(k, value, NULL, &type, dw ? (BYTE *)dw : NULL, dw ? &cb : NULL);
    RegCloseKey(k);
    return !r;
}

/* this program was registered as a setup program (its registration says
 * "setup"): the new helpers it starts are told the same version */
static BOOL i_am_setup(void)
{
    static int r = -1;
    if (r < 0) {
        WCHAR me[MAX_PATH], data[16] = L"";
        HKEY k;
        DWORD cb = sizeof(data) - sizeof(WCHAR), type;
        r = 0;
        if (GetModuleFileNameW(NULL, me, MAX_PATH) && (vx_real_path(me, me), TRUE) &&
            !RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_ROOT L"\\Memory", 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) {
            if (!RegQueryValueExW(k, me, NULL, &type, (BYTE *)data, &cb) && type == REG_SZ) r = !vx_wcsicmp(data, L"setup") || !vx_wcsicmp(data, L"watch");
            RegCloseKey(k);
        }
    }
    return r;
}

static void ask_about(LPCWSTR file, LPCWSTR dir, BOOL setup)
{
    WCHAR path[MAX_PATH], req[MAX_PATH + 16], rep[64];
    SIZE_T n;
    if (!resolve_child(file, dir, path)) return;
    n = vx_wcslen(path);
    if (n < 5 || vx_wcsnicmp(path + n - 4, L".exe", 4)) return;
    if (vx_in_windows(path, n)) return;
    if (!vx_setting(L"Enabled", 1)) return;
    if (reg_has(VX_REG_ROOT L"\\Memory", path, NULL)) return;     /* already registered */
    vx_wcscpyn(req, setup ? L"PREPARE setup " : L"PREPARE ", MAX_PATH + 16);
    vx_wcscatn(req, path, MAX_PATH + 16);
    VX_TRACE("asking VistaExt's service about a program about to start");
    /* the service bounds its own work (5 s for its lock, then the
     * registration) and answers "runs as it is" when busy; 30 s at most here.
     * It acts as this program (impersonate): the file work is this user's */
    vx_pipe_call(req, rep, 64, 30000, TRUE);
}

/* A program inside an installer package is rewritten, not registered (msifix):
 * vxload is not in it and cannot ask about the programs it starts (Chrome's updater
 * unpacks one made for Windows 10). Once registered, Windows starts it by vxrun. */
static BOOL without_vxload(void)
{
    static int with = -1;
    if (with < 0) with = GetModuleHandleW(L"vxload.dll") != NULL;
    return !with;
}

static WCHAR *wide(LPCSTR s)               /* from the process heap; NULL: none */
{
    int n = s ? MultiByteToWideChar(CP_ACP, 0, s, -1, NULL, 0) : 0;
    WCHAR *w = n ? HeapAlloc(GetProcessHeap(), 0, n * sizeof(WCHAR)) : NULL;
    if (w) MultiByteToWideChar(CP_ACP, 0, s, -1, w, n);
    return w;
}

VX_EXPORT void WINAPI vx_VxPrepareChild(LPCWSTR file, LPCWSTR dir) { ask_about(file, dir, i_am_setup()); }

/* A service the program registers (advapivx): Windows' service manager starts
 * it, so nothing asks at that moment. It is there to stay, so it is never
 * taken for a setup's helper that is only watched. */
VX_EXPORT void WINAPI vx_VxPrepareService(LPCWSTR cmd) { ask_about(cmd, NULL, FALSE); }

VX_EXPORT BOOL WINAPI vx_CreateProcessA(LPCSTR app, LPSTR cmd, LPSECURITY_ATTRIBUTES pa, LPSECURITY_ATTRIBUTES ta,
                                        BOOL inherit, DWORD flags, LPVOID env, LPCSTR dir, LPSTARTUPINFOA si,
                                        LPPROCESS_INFORMATION pi)
{
    BOOL ok;
    if (without_vxload()) {
        WCHAR *name = wide(app ? app : cmd), *d = wide(dir);
        ask_about(name, d, TRUE);
        if (name) HeapFree(GetProcessHeap(), 0, name);
        if (d) HeapFree(GetProcessHeap(), 0, d);
    }
    child_begin();
    ok = CreateProcessA(app, cmd, pa, ta, inherit, flags, env, dir, si, pi);
    child_end();
    return ok;
}

VX_EXPORT BOOL WINAPI vx_CreateProcessW(LPCWSTR app, LPWSTR cmd, LPSECURITY_ATTRIBUTES pa, LPSECURITY_ATTRIBUTES ta,
                                        BOOL inherit, DWORD flags, LPVOID env, LPCWSTR dir, LPSTARTUPINFOW si,
                                        LPPROCESS_INFORMATION pi)
{
    BOOL ok;
    if (without_vxload()) ask_about(app ? app : cmd, dir, TRUE);
    child_begin();
    ok = CreateProcessW(app, cmd, pa, ta, inherit, flags, env, dir, si, pi);
    child_end();
    if (!ok) {
        DWORD e = GetLastError();
        trace_hex("CreateProcessW failed, error", e);
        SetLastError(e);
    }
    return ok;
}

/* Process mitigation policies (Windows 8). Vista and 7 can enforce only DEP
 * (SetProcessDEPPolicy, for 32-bit processes; 64-bit ones always have it).
 * Every other policy is a protection this Windows cannot give, so asking to
 * turn one on fails with ERROR_NOT_SUPPORTED: a program must not believe it
 * is protected when it is not (a sandbox that thinks dynamic code or
 * unsigned DLLs are blocked). Asking for nothing (all flags 0) is already
 * true here and succeeds. Programs that ran on Windows 7 before it had this
 * function cope with its absence, so failing is what they expect. */
VX_EXPORT BOOL WINAPI vx_SetProcessMitigationPolicy(int policy, PVOID buf, SIZE_T len)
{
    VX_TRACE("SetProcessMitigationPolicy");
    DWORD flags;
    if (!buf || len < sizeof(DWORD) || policy < 0 || policy > 20) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    flags = *(DWORD *)buf;
    if (policy == 0 /* ProcessDEPPolicy: DWORD Flags (1 Enable, 2 DisableAtlThunkEmulation); BOOLEAN Permanent */) {
        if (len < 8) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
#ifdef _WIN64
        if (flags & 1) return TRUE;                  /* always on for 64-bit processes */
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
#else
        {
            BOOL WINAPI SetProcessDEPPolicy(DWORD);  /* Vista SP1+ */
            /* PROCESS_DEP_ENABLE 1, PROCESS_DEP_DISABLE_ATL_THUNK_EMULATION 2: the same bits */
            return SetProcessDEPPolicy(flags & 1 ? flags & 3 : 0);
        }
#endif
    }
    if (!flags) return TRUE;
    VX_TRACE("SetProcessMitigationPolicy: a protection this Windows lacks was asked for");
    SetLastError(ERROR_NOT_SUPPORTED);
    return FALSE;
}

#if VX_OS >= 602
/* Which protections does this Windows have? (ProcessMitigationOptionsMask; Microsoft
 * Learn, GetProcessMitigationPolicy: one ULONG64, or an array of two.) The second
 * is Windows 10's, and Windows 8 refuses that length. Chromium's sandbox takes it
 * from 10 on and stops the program if the call fails (process_mitigations.cc:
 * Firefox's did). It has nothing of the second: 0. */
VX_EXPORT BOOL WINAPI vx_GetProcessMitigationPolicy(HANDLE h, int policy, PVOID buf, SIZE_T len)
{
    BOOL WINAPI GetProcessMitigationPolicy(HANDLE, int, PVOID, SIZE_T);
    if (GetProcessMitigationPolicy(h, policy, buf, len)) return TRUE;
    if (policy != 5 /* ProcessMitigationOptionsMask */ || !buf || len != 2 * sizeof(ULONGLONG)) return FALSE;
    if (!GetProcessMitigationPolicy(h, policy, buf, sizeof(ULONGLONG))) return FALSE;
    VX_TRACE("GetProcessMitigationPolicy: the protections this Windows has, none of Windows 10's");
    ((ULONGLONG *)buf)[1] = 0;
    return TRUE;
}
#else
/* Answers as Windows 8+ gives them for a process with no extra mitigations:
 * all off, except DEP, which is always on for 64-bit processes (and as set
 * for 32-bit ones). Programs check that DEP is on. */
VX_EXPORT BOOL WINAPI vx_GetProcessMitigationPolicy(HANDLE h, int policy, PVOID buf, SIZE_T len)
{
    VX_TRACE("GetProcessMitigationPolicy");
    if (!buf || !len || policy < 0 || policy > 20) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    vx_memset(buf, 0, len);
    if (policy == 0 /* ProcessDEPPolicy: DWORD Flags; BOOLEAN Permanent */ && len >= 8) {
#ifdef _WIN64
        *(DWORD *)buf = 1 | 2;                 /* Enable, DisableAtlThunkEmulation */
        ((BYTE *)buf)[4] = TRUE;               /* Permanent */
#else
        BOOL WINAPI GetProcessDEPPolicy(HANDLE, LPDWORD, PBOOL);   /* Vista SP1+ */
        DWORD flags = 0;
        BOOL perm = FALSE;
        if (GetProcessDEPPolicy(h, &flags, &perm)) {
            *(DWORD *)buf = (flags & 1 ? 1 : 0) | (flags & 2 ? 2 : 0);   /* ENABLE, DISABLE_ATL_THUNK_EMULATION */
            ((BYTE *)buf)[4] = (BYTE)perm;
        }
#endif
    }
    return TRUE;
}
#endif
