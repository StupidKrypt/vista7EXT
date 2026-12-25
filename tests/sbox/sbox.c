/* sbox.exe - plays Chromium's sandbox, without Chromium: the browser side
 * ("broker") and the sandboxed child ("target"), with the same calls in the
 * same order (Chromium 158.0.8127.37, sandbox/win/src: broker_services.cc,
 * startup_information_helper.cc, restricted_token_utils.cc, job.cc,
 * target_services.cc, process_mitigations.cc; sandbox/policy/win/sandbox_win.cc
 * for the levels; base/memory/platform_shared_memory_region_win.cc).
 *
 *   sbox             a renderer (USER_LOCKDOWN) and a GPU process (USER_LIMITED)
 *   sbox /target ... the child
 *
 * In a VM: registered with VistaExt and told Windows 10, as a browser is. In
 * Wine (tests/sbox/run.sh) it checks the mechanics only: Wine has no
 * restricting SIDs and one integrity level, so nothing is really locked there.
 * Each line says PASS or FAIL; the exit code is the number of failures. */
#include "../../src/common/vx.h"
#include "../../src/common/console.h"
#include <aclapi.h>
#include <winternl.h>

#define ATTR_COMPONENT_FILTER 0x0002001A
#define ATTR_CHILD_POLICY     0x0002000E
#define ATTR_JOB_LIST         0x0002000D
#define ATTR_HANDLE_LIST      0x00020002

/* (not in Wine's headers) */
WINBASEAPI BOOL WINAPI SetProcessMitigationPolicy(PROCESS_MITIGATION_POLICY, PVOID, SIZE_T);
WINBASEAPI BOOL WINAPI GetProcessMitigationPolicy(HANDLE, PROCESS_MITIGATION_POLICY, PVOID, SIZE_T);
#define UILIMIT_ALL         0xFF           /* JOB_OBJECT_UILIMIT_* */
#define UILIMIT_LIMITEDUSER 0xD8           /* SYSTEMPARAMETERS, DISPLAYSETTINGS, DESKTOP, EXITWINDOWS */

/* what the child found, in memory both see (it can write nothing else) */
enum { MAXR = 40 };
typedef struct {
    volatile LONG n;
    HANDLE ro;                             /* its read-only section */
    struct { WCHAR what[100]; int ok; DWORD err; } r[MAXR];
} report;

static report *g_rep;
static int g_fail;

static BOOL on_wine(void) { return GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version") != NULL; }

static void check(BOOL ok, const WCHAR *what)
{
    DWORD e = GetLastError();
    if (ok) con_print(L"  PASS  %s\r\n", what);
    else { con_print(L"  FAIL  %s (error %u)\r\n", what, e); g_fail++; }
}

/* ---- the child ------------------------------------------------------------- */
static void tell(int ok, const WCHAR *what)           /* ok: 1 pass, 0 fail, 2 only said */
{
    DWORD e = GetLastError();
    LONG i = g_rep->n;
    if (i >= MAXR) return;
    vx_wcscpyn(g_rep->r[i].what, what, 100);
    g_rep->r[i].ok = ok;
    g_rep->r[i].err = e;
    InterlockedIncrement(&g_rep->n);
}

static BOOL g_window;
static LRESULT CALLBACK cbt(int code, WPARAM w, LPARAM l)
{
    if (code == HCBT_CREATEWND) g_window = TRUE;
    return CallNextHookEx(NULL, code, w, l);
}

static DWORD WINAPI thread(LPVOID p) { *(volatile LONG *)p = 1; return 7; }

/* Chromium's memory for everything it shares: no name, an empty access list,
 * and then a handle that only reads. Whoever gets that one checks that it
 * cannot be turned into one that writes. */
static HANDLE read_only_section(void)
{
    ACL acl;
    SECURITY_DESCRIPTOR sd;
    SECURITY_ATTRIBUTES sa = { sizeof(sa), &sd, FALSE };
    HANDLE h, h2 = NULL, ro = NULL, me = GetCurrentProcess();
    if (!InitializeAcl(&acl, sizeof(acl), ACL_REVISION) || !InitializeSecurityDescriptor(&sd, SECURITY_DESCRIPTOR_REVISION) ||
        !SetSecurityDescriptorDacl(&sd, TRUE, &acl, FALSE)) return NULL;
    if (!(h = CreateFileMappingW(INVALID_HANDLE_VALUE, &sa, PAGE_READWRITE, 0, 65536, NULL))) return NULL;
    DuplicateHandle(me, h, me, &h2, FILE_MAP_READ | FILE_MAP_WRITE | SECTION_QUERY | READ_CONTROL, FALSE, 0);
    CloseHandle(h);
    if (!h2) return NULL;
    DuplicateHandle(me, h2, me, &ro, FILE_MAP_READ | SECTION_QUERY, FALSE, 0);
    CloseHandle(h2);
    return ro;
}

static BOOL can_write(HANDLE process, HANDLE section)
{
    HANDLE h = NULL;
    BOOL ok = DuplicateHandle(process, section, GetCurrentProcess(), &h, FILE_MAP_WRITE, FALSE, 0);
    if (ok) CloseHandle(h);
    return ok;
}

static BOOL set_level(HANDLE token, DWORD rid)
{
    SID_IDENTIFIER_AUTHORITY auth = SECURITY_MANDATORY_LABEL_AUTHORITY;
    TOKEN_MANDATORY_LABEL l;
    PSID sid;
    BOOL ok;
    if (!AllocateAndInitializeSid(&auth, 1, rid, 0, 0, 0, 0, 0, 0, 0, &sid)) return FALSE;
    l.Label.Sid = sid;
    l.Label.Attributes = SE_GROUP_INTEGRITY;
    ok = SetTokenInformation(token, TokenIntegrityLevel, &l, sizeof(l));
    FreeSid(sid);
    return ok;
}

static int target(HANDLE shared, BOOL locked)
{
    BOOL (WINAPI *prng)(PBYTE, SIZE_T);
    BOOL (WINAPI *wait)(volatile VOID *, PVOID, SIZE_T, DWORD);
    void (WINAPI *wake)(PVOID);
    HMODULE m;
    HANDLE t, h;
    WCHAR name[LOCALE_NAME_MAX_LENGTH];
    BYTE rnd[16];
    volatile LONG word = 0, old = 0;
    ULONGLONG two[2] = { 0, 0 };
    DWORD code = 0, one = 1, k;
    BOOL wine = on_wine(), told = !wine || GetEnvironmentVariableW(L"SBOX_LOCKED", NULL, 0);     /* does this process know that it is locked in? */
    if (!(g_rep = MapViewOfFile(shared, FILE_MAP_WRITE, 0, 0, sizeof(*g_rep)))) return 90;

    /* before the token goes: what Chromium loads and warms up */
    /* (not the random numbers: Chrome asks for them now, Steam's and Spotify's Chromium only when
     * the sandbox is closed; Windows 10 has the DLL in every process) */
    {   /* (a 32-bit program on 64-bit 7 was told 4, and Chromium ends itself at that) */
        int p;
        SetThreadPriority(GetCurrentThread(), 0x00010000 /* THREAD_MODE_BACKGROUND_BEGIN */);
        p = GetThreadPriority(GetCurrentThread());
        SetThreadPriority(GetCurrentThread(), 0x00020000 /* ..._END */);
        tell(p < 3 ? 1 : 0, L"before: the priority of a thread in background mode");
    }
    LoadLibraryW(L"user32.dll");                           /* (winmm.dll brings it into every renderer) */
    SetWindowsHookExW(WH_CBT, cbt, NULL, GetCurrentThreadId());
    if (GetModuleHandleW(L"kernelvx.dll"))
        tell(GetModuleHandleW(L"vxapi.dll") ? 1 : told ? 0 : 2, L"before: VistaExt's API sets are in the process");

    /* TargetServicesBase::LowerToken */
    tell(OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_DEFAULT, &t) &&
         set_level(t, locked ? 0 /* untrusted */ : 0x1000 /* low */), L"LowerToken: integrity level");
    tell(RevertToSelf(), L"LowerToken: RevertToSelf");
    tell(RegDisablePredefinedCache() == ERROR_SUCCESS, L"LowerToken: RegDisablePredefinedCache");
    tell(GetUserDefaultLocaleName(name, LOCALE_NAME_MAX_LENGTH) != 0, L"LowerToken: locale");
    tell(SetDefaultDllDirectories(0x800 | 0x400), L"LowerToken: SetDefaultDllDirectories (system, added folders)");
    tell(!g_window ? 1 : told ? 0 : 2, L"... and no window was made for it");
    if (!wine || GetModuleHandleW(L"kernelvx.dll")) {
        DWORD on = 3;
        tell(SetProcessMitigationPolicy(ProcessStrictHandleCheckPolicy, &on, sizeof(on)) &&
             SetProcessMitigationPolicy(ProcessSignaturePolicy, &one, sizeof(one)) &&
             SetProcessMitigationPolicy(ProcessImageLoadPolicy, &on, sizeof(on)) &&
             SetProcessMitigationPolicy(ProcessFontDisablePolicy, &one, sizeof(one)),
             L"LowerToken: the protections are not refused");
        /* "only DLLs signed by Microsoft": 8.1 has it only from a process's start, where vxload
         * could not come in with it: not there, and said so when asked (KNOWN_RISKS.md) */
        on = 0;
        tell(GetProcessMitigationPolicy(GetCurrentProcess(), ProcessSignaturePolicy, &on, sizeof(on)) && (on & 1) ? 1 : 2,
             L"LowerToken: only DLLs signed by Microsoft from here on");
    }

    /* is it a sandbox? */
    GetSystemWindowsDirectoryW(name, 60);
    vx_wcscatn(name, L"\\win.ini", LOCALE_NAME_MAX_LENGTH);
    h = CreateFileW(name, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (locked) tell(h == INVALID_HANDLE_VALUE ? 1 : wine ? 2 : 0, L"locked: no file can be opened");
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    {
        STARTUPINFOW si;
        PROCESS_INFORMATION pi;
        WCHAR cmd[MAX_PATH];
        GetSystemDirectoryW(cmd, MAX_PATH - 20);
        vx_wcscatn(cmd, L"\\cmd.exe /c exit", MAX_PATH);
        vx_memset(&si, 0, sizeof(si));
        si.cb = sizeof(si);
        if (CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
            CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
            tell(wine ? 2 : 0, L"locked: no program can be started");
        } else tell(1, L"locked: no program can be started");
    }

    /* what a page needs afterwards */
    m = LoadLibraryExA("api-ms-win-core-synch-l1-2-0.dll", NULL, 0x800 /* LOAD_LIBRARY_SEARCH_SYSTEM32 */);
    wait = m ? (void *)GetProcAddress(m, "WaitOnAddress") : NULL;
    wake = m ? (void *)GetProcAddress(m, "WakeByAddressAll") : NULL;
    tell(wait != NULL && wake != NULL, L"after: WaitOnAddress from its API set (Chromium asks when it first needs it)");
    if (wait && wake) {
        wake((void *)&word);
        tell(!wait(&word, (void *)&old, sizeof(word), 1) && GetLastError() == ERROR_TIMEOUT, L"after: ... and it waits");
    }
    m = LoadLibraryW(L"bcryptprimitives.dll");
    prng = m ? (BOOL (WINAPI *)(PBYTE, SIZE_T))(void *)GetProcAddress(m, "ProcessPrng") : NULL;
    tell(prng != NULL, L"after: random numbers, first asked for now (bcryptprimitives.dll)");
    tell(prng && prng(rnd, sizeof(rnd)), L"after: ... and it gives them (ProcessPrng)");
    h = CreateThread(NULL, 0, thread, (void *)&word, 0, NULL);
    tell(h && WaitForSingleObject(h, 10000) == WAIT_OBJECT_0 && GetExitCodeThread(h, &code) && code == 7 && word == 1, L"after: a new thread");
    h = read_only_section();
    tell(h != NULL, L"after: shared memory (no name, an empty access list)");
    if (h) {
        tell(!can_write(GetCurrentProcess(), h), L"after: ... its read-only handle stays read-only");
        g_rep->ro = h;
        h = read_only_section();                           /* (more than one) */
        tell(h && !can_write(GetCurrentProcess(), h), L"after: ... the next one's, too");
    }
    tell(GetProcessMitigationPolicy(GetCurrentProcess(), ProcessSystemCallDisablePolicy, &two, sizeof(DWORD)) ? 1 : wine ? 2 : 0,
         L"after: may it make windows? (GetProcessMitigationPolicy answers)");
    for (k = 0; k < 100 && g_rep->ro; k++) Sleep(100);     /* until the broker has looked at it */
    return 7;
}

/* ---- the browser side ------------------------------------------------------- */
static void *info(HANDLE token, TOKEN_INFORMATION_CLASS c)
{
    DWORD n = 0;
    void *p;
    GetTokenInformation(token, c, NULL, 0, &n);
    if (!n || !(p = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n))) return NULL;
    return GetTokenInformation(token, c, p, n, &n) ? p : NULL;
}

enum { SAME_ACCESS, LIMITED, LOCKDOWN };

/* CreateRestrictedToken (restricted_token_utils.cc) */
static HANDLE restricted(int level, BOOL impersonation)
{
    SID_IDENTIFIER_AUTHORITY nul = SECURITY_NULL_SID_AUTHORITY, world = SECURITY_WORLD_SID_AUTHORITY, nt = SECURITY_NT_AUTHORITY;
    static SID_AND_ATTRIBUTES deny[200], restr[200];
    HANDLE t, r = NULL, i = NULL;
    TOKEN_GROUPS *g;
    TOKEN_USER *u;
    PSID n_sid, w_sid, users, code, inter;
    DWORD nd = 0, nr = 0, k;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ALL_ACCESS, &t)) return NULL;
    g = info(t, TokenGroups);
    u = info(t, TokenUser);
    if (!g || !u) return NULL;
    AllocateAndInitializeSid(&nul, 1, SECURITY_NULL_RID, 0, 0, 0, 0, 0, 0, 0, &n_sid);
    AllocateAndInitializeSid(&world, 1, SECURITY_WORLD_RID, 0, 0, 0, 0, 0, 0, 0, &w_sid);
    AllocateAndInitializeSid(&nt, 2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_USERS, 0, 0, 0, 0, 0, 0, &users);
    AllocateAndInitializeSid(&nt, 1, SECURITY_RESTRICTED_CODE_RID, 0, 0, 0, 0, 0, 0, 0, &code);
    AllocateAndInitializeSid(&nt, 1, SECURITY_INTERACTIVE_RID, 0, 0, 0, 0, 0, 0, 0, &inter);
    if (level == LOCKDOWN) restr[nr++].Sid = n_sid;
    if (level == LIMITED) { restr[nr++].Sid = users; restr[nr++].Sid = w_sid; restr[nr++].Sid = code; }
    if (level == SAME_ACCESS) restr[nr++].Sid = u->User.Sid;
    if (level == LOCKDOWN) deny[nd++].Sid = u->User.Sid;
    for (k = 0; k < g->GroupCount && nd < 200 && nr < 200; k++) {
        DWORD a = g->Groups[k].Attributes;
        PSID s = g->Groups[k].Sid;
        if (a & SE_GROUP_INTEGRITY) continue;
        if (level == SAME_ACCESS) restr[nr++].Sid = s;
        else if ((a & SE_GROUP_LOGON_ID) == SE_GROUP_LOGON_ID) { if (level == LIMITED) restr[nr++].Sid = s; }
        else if (level == LOCKDOWN || !(EqualSid(s, users) || EqualSid(s, w_sid) || EqualSid(s, inter))) deny[nd++].Sid = s;
    }
    for (k = 0; k < nr; k++) restr[k].Attributes = 0;
    if (!CreateRestrictedToken(t, level == SAME_ACCESS ? 0 : DISABLE_MAX_PRIVILEGE, nd, nd ? deny : NULL, 0, NULL, nr, restr, &r)) return NULL;
    if (level == LOCKDOWN) AdjustTokenPrivileges(r, TRUE, NULL, 0, NULL, NULL);
    if (!set_level(r, 0x1000)) return NULL;
    if (!impersonation) return r;
    return DuplicateTokenEx(r, TOKEN_ALL_ACCESS, NULL, SecurityImpersonation, TokenImpersonation, &i) ? i : NULL;
}

/* another window station and desktop, the desktop with a low label
 * (window.cc, alternate_desktop.cc) */
static BOOL other_desktop(WCHAR *name, SIZE_T cch)
{
    static HWINSTA w;                                      /* (kept open, as Chromium keeps them) */
    static HDESK d;
    HWINSTA was = GetProcessWindowStation();
    SID_IDENTIFIER_AUTHORITY auth = SECURITY_MANDATORY_LABEL_AUTHORITY;
    WCHAR a[100], b[100];
    DWORD n;
    PSID low;
    struct { ACL acl; BYTE room[64]; } sacl;
    if (!d) {
        if (!(w = CreateWindowStationW(NULL, 0, GENERIC_READ | WINSTA_CREATEDESKTOP, NULL)) || !SetProcessWindowStation(w)) return FALSE;
        d = CreateDesktopW(L"sbox_alternate_desktop", NULL, NULL, 0, DESKTOP_CREATEWINDOW | DESKTOP_READOBJECTS | READ_CONTROL | WRITE_DAC | WRITE_OWNER, NULL);
        SetProcessWindowStation(was);
        if (!d) return FALSE;
        if (!on_wine()) {
            BOOL (WINAPI *add)(PACL, DWORD, DWORD, DWORD, PSID) =
                (BOOL (WINAPI *)(PACL, DWORD, DWORD, DWORD, PSID))(void *)GetProcAddress(GetModuleHandleW(L"advapi32.dll"), "AddMandatoryAce");
            AllocateAndInitializeSid(&auth, 1, 0x1000, 0, 0, 0, 0, 0, 0, 0, &low);
            if (!add || !InitializeAcl(&sacl.acl, sizeof(sacl), ACL_REVISION) || !add(&sacl.acl, ACL_REVISION, 0, 1 /* NO_WRITE_UP */, low) ||
                SetSecurityInfo(d, SE_WINDOW_OBJECT, 0x10 /* LABEL_SECURITY_INFORMATION */, NULL, NULL, NULL, &sacl.acl)) return FALSE;
        }
    }
    if (!GetUserObjectInformationW(w, UOI_NAME, a, sizeof(a), &n) || !GetUserObjectInformationW(d, UOI_NAME, b, sizeof(b), &n)) return FALSE;
    vx_wcscpyn(name, a, cch);
    vx_wcscatn(name, L"\\", cch);
    vx_wcscatn(name, b, cch);
    return TRUE;
}

/* Vista and 7 have no jobs within jobs: in one that its children may not leave
 * (Vista's Explorer starts the Run key's programs in one) no sandbox can work */
static BOOL boxed_in(void)
{
    const volatile ULONG *kuser = (const volatile ULONG *)(ULONG_PTR)0x7FFE0000;
    BOOL nested = kuser[0x26C / 4] > 6 || (kuser[0x26C / 4] == 6 && kuser[0x270 / 4] >= 2), in = FALSE;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION x;
    return !nested && IsProcessInJob(GetCurrentProcess(), NULL, &in) && in &&
           !(QueryInformationJobObject(NULL, JobObjectExtendedLimitInformation, &x, sizeof(x), NULL) &&
             (x.BasicLimitInformation.LimitFlags & (JOB_OBJECT_LIMIT_BREAKAWAY_OK | JOB_OBJECT_LIMIT_SILENT_BREAKAWAY_OK)));
}

/* Chromium has it from advapi32; since Windows 7 it is kernel32's, and an API
 * set's: whichever name a program uses, the child must be in its job */
typedef BOOL (WINAPI *create_fn)(HANDLE, LPCWSTR, LPWSTR, LPSECURITY_ATTRIBUTES, LPSECURITY_ATTRIBUTES, BOOL, DWORD, LPVOID,
                                 LPCWSTR, LPSTARTUPINFOW, LPPROCESS_INFORMATION);

static void run_target(const WCHAR *kind, BOOL locked)
{
    create_fn create = locked ? NULL : (create_fn)(void *)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "CreateProcessAsUserW");
    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION jeli;
    JOBOBJECT_BASIC_UI_RESTRICTIONS jbur;
    JOBOBJECT_ASSOCIATE_COMPLETION_PORT port;
    STARTUPINFOEXW si;
    PROCESS_INFORMATION pi;
    PROCESS_BASIC_INFORMATION pbi;
    WCHAR exe[MAX_PATH], cmd[MAX_PATH + 64], desk[220];
    HANDLE first, last, job, shared, list[1];
    ULONGLONG masks[2] = { 0, 0 }, keep[2] = { 0, 0 };
    DWORD count = 4, policy = 1 /* PROCESS_CREATION_CHILD_PROCESS_RESTRICTED */, code = 0, err;
    struct { ULONG flags; } filter = { 1 /* COMPONENT_KTM */ };
    SIZE_T size = 0, n;
    BOOL in = FALSE;
    LONG i;
    if (!create) create = CreateProcessAsUserW;
    con_print(L"### %s\r\n", kind);

    if (!GetProcessMitigationPolicy(GetCurrentProcess(), ProcessMitigationOptionsMask, masks, sizeof(masks)))
        check(GetProcessMitigationPolicy(GetCurrentProcess(), ProcessMitigationOptionsMask, masks, sizeof(masks[0])) || on_wine(),
              L"which protections does this Windows have? (GetSupportedMitigations)");
    keep[0] = (0x100ULL | 0x1000ULL | 0x100000000ULL | (1ULL << 44) | (1ULL << 52)) & masks[0];

    last = restricted(locked ? LOCKDOWN : LIMITED, FALSE);
    check(last != NULL, L"the token it keeps");
    first = restricted(SAME_ACCESS, TRUE);
    check(first != NULL, L"the token it starts with");
    desk[0] = 0;
    if (locked) check(other_desktop(desk, 220), L"a desktop of its own");

    job = CreateJobObjectW(NULL, NULL);
    vx_memset(&jeli, 0, sizeof(jeli));
    jeli.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_ACTIVE_PROCESS | JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE |
                                            (locked ? JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION : 0);
    jeli.BasicLimitInformation.ActiveProcessLimit = 1;
    jbur.UIRestrictionsClass = locked ? UILIMIT_ALL : UILIMIT_LIMITEDUSER;
    check(job && SetInformationJobObject(job, JobObjectExtendedLimitInformation, &jeli, sizeof(jeli)) &&
          SetInformationJobObject(job, JobObjectBasicUIRestrictions, &jbur, sizeof(jbur)), L"its job");

    shared = CreateFileMappingW(INVALID_HANDLE_VALUE, &sa, PAGE_READWRITE, 0, sizeof(report), NULL);
    g_rep = shared ? MapViewOfFile(shared, FILE_MAP_WRITE, 0, 0, sizeof(report)) : NULL;
    if (!g_rep) { check(FALSE, L"shared memory for the results"); return; }

    /* StartupInformationHelper::BuildStartupInformation */
    if (keep[0]) count++;
    InitializeProcThreadAttributeList(NULL, count, 0, &size);
    con_print(L"  info  %u attributes wanted, %u bytes\r\n", count, (DWORD)size);
    vx_memset(&si, 0, sizeof(si));
    si.StartupInfo.cb = sizeof(si);
    si.lpAttributeList = size ? HeapAlloc(GetProcessHeap(), 0, size) : NULL;
    if (!si.lpAttributeList || !InitializeProcThreadAttributeList(si.lpAttributeList, count, 0, &size)) {
        check(FALSE, L"InitializeProcThreadAttributeList: a list for what the child is to have");
        return;
    }
    check(TRUE, L"InitializeProcThreadAttributeList: a list for what the child is to have");
    if (keep[0]) check(UpdateProcThreadAttribute(si.lpAttributeList, 0, 0x20007, keep, sizeof(keep[0]), NULL, NULL), L"UpdateProcThreadAttribute: protections");
    check(UpdateProcThreadAttribute(si.lpAttributeList, 0, ATTR_COMPONENT_FILTER, &filter, sizeof(filter), NULL, NULL) ||
          GetLastError() == ERROR_NOT_SUPPORTED, L"UpdateProcThreadAttribute: component filter, or \"not supported\"");
    check(UpdateProcThreadAttribute(si.lpAttributeList, 0, ATTR_CHILD_POLICY, &policy, sizeof(policy), NULL, NULL),
          L"UpdateProcThreadAttribute: no children");
    list[0] = shared;
    check(UpdateProcThreadAttribute(si.lpAttributeList, 0, ATTR_HANDLE_LIST, list, sizeof(list), NULL, NULL), L"UpdateProcThreadAttribute: handles");
    check(UpdateProcThreadAttribute(si.lpAttributeList, 0, ATTR_JOB_LIST, &job, sizeof(job), NULL, NULL), L"UpdateProcThreadAttribute: job");
    si.StartupInfo.dwFlags = STARTF_FORCEOFFFEEDBACK | STARTF_USESTDHANDLES;
    si.StartupInfo.lpDesktop = desk[0] ? desk : NULL;

    /* CreateSandboxProcess */
    GetModuleFileNameW(NULL, exe, MAX_PATH);
    wsprintfW(cmd, L"\"%s\" /target %u %u", exe, (DWORD)(ULONG_PTR)shared, locked);
    vx_memset(&pi, 0, sizeof(pi));
    if (!create(last, exe, cmd, NULL, NULL, TRUE,
                CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT | DETACHED_PROCESS | EXTENDED_STARTUPINFO_PRESENT,
                NULL, NULL, &si.StartupInfo, &pi)) {
        err = GetLastError();
        if (boxed_in()) {
            con_print(L"  info  this program is in a job its children cannot leave: error %u, no child outside its job\r\n", err);
            return;
        }
        SetLastError(err);
        check(FALSE, L"CreateProcessAsUserW");
        return;
    }
    check(TRUE, L"CreateProcessAsUserW");
    check(IsProcessInJob(pi.hProcess, job, &in) && in, L"the child is in its job");
    check(SetThreadToken(&pi.hThread, first), L"SetThreadToken: more rights for the start");
    jeli.BasicLimitInformation.ActiveProcessLimit = 0;
    check(SetInformationJobObject(job, JobObjectExtendedLimitInformation, &jeli, sizeof(jeli)), L"its job allows no more processes");
    /* (a word of its PEB, as it is: the size 0 is refused by Windows itself) */
    check(NtQueryInformationProcess(pi.hProcess, ProcessBasicInformation, &pbi, sizeof(pbi), NULL) >= 0 &&
          ReadProcessMemory(pi.hProcess, (BYTE *)pbi.PebBaseAddress + (sizeof(void *) == 8 ? 0x2D8 : 0x1E8), &masks[1], 4, &n) &&
          WriteProcessMemory(pi.hProcess, (BYTE *)pbi.PebBaseAddress + (sizeof(void *) == 8 ? 0x2D8 : 0x1E8), &masks[1], 4, &n),
          L"its memory can be written to");
    port.CompletionKey = &port;
    port.CompletionPort = CreateIoCompletionPort(INVALID_HANDLE_VALUE, NULL, 0, 0);
    check(SetInformationJobObject(job, JobObjectAssociateCompletionPortInformation, &port, sizeof(port)), L"its job tells about it");
    ResumeThread(pi.hThread);

    for (i = 0; i < 300 && !g_rep->ro && WaitForSingleObject(pi.hProcess, 100) == WAIT_TIMEOUT; i++) ;
    if (g_rep->ro) {                                       /* as the browser takes it over */
        HANDLE ro = NULL;
        BOOL got = DuplicateHandle(pi.hProcess, g_rep->ro, GetCurrentProcess(), &ro, 0, FALSE, DUPLICATE_SAME_ACCESS);
        check(got && !can_write(GetCurrentProcess(), ro), L"the browser side finds its read-only memory read-only");
        if (ro) CloseHandle(ro);
        g_rep->ro = NULL;
    }
    if (WaitForSingleObject(pi.hProcess, 30000) != WAIT_OBJECT_0) TerminateProcess(pi.hProcess, 99);
    WaitForSingleObject(pi.hProcess, 5000);
    GetExitCodeProcess(pi.hProcess, &code);
    for (i = 0; i < g_rep->n && i < MAXR; i++) {
        con_print(L"  %s  %s: %s", g_rep->r[i].ok == 1 ? L"PASS" : g_rep->r[i].ok ? L"info" : L"FAIL", kind, g_rep->r[i].what);
        if (g_rep->r[i].ok == 1) con_print(L"\r\n");
        else con_print(L" (%s, error %u)\r\n", g_rep->r[i].ok ? L"not so here" : L"no", g_rep->r[i].err);
        if (!g_rep->r[i].ok) g_fail++;
    }
    SetLastError(code);
    check(code == 7, L"the child ran to its end (else \"error\" is its exit code)");
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    CloseHandle(job);
    DeleteProcThreadAttributeList(si.lpAttributeList);
    UnmapViewOfFile(g_rep);
    CloseHandle(shared);
}

static DWORD number(const WCHAR *s) { DWORD v = 0; while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0'); return v; }

int wmain(int argc, WCHAR **argv)
{
    if (argc > 3 && !vx_wcsicmp(argv[1], L"/target")) return target((HANDLE)(ULONG_PTR)number(argv[2]), number(argv[3]) != 0);
    con_print(L"### VistaExt here: %s\r\n", GetModuleHandleW(L"kernelvx.dll") ? L"yes" : L"no");
    run_target(L"renderer", TRUE);
    run_target(L"GPU process", FALSE);
    con_print(g_fail ? L"RESULT: %u failed\r\n" : L"RESULT: all passed\r\n", g_fail);
    return g_fail;
}
