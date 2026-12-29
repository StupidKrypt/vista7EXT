/* kernelvx - starting processes: the attributes, jobs and mitigation policies these
 * Windows lack, and the programs that Windows' services start for this one. */
#include "kernelvx_int.h"
#include "../common/packapp.h"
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
 * is never said to work when it does not. Nor is one that reports to a completion
 * port: the program waits there for the message that all processes have ended,
 * which would never come. (A program that only counts the job's processes is
 * still told of none.) */
static HANDLE g_port_jobs[64];
static volatile LONG g_port_count;

/* (Windows gives a closed job's handle value to a later one, which has no port) */
static HANDLE new_job(HANDLE job, BOOL named)
{
    int i;
    if (named && GetLastError() == ERROR_ALREADY_EXISTS) return job;
    for (i = 0; job && i < 64; i++) InterlockedCompareExchangePointer(&g_port_jobs[i], NULL, job);
    return job;
}
VX_EXPORT HANDLE WINAPI vx_CreateJobObjectW(LPSECURITY_ATTRIBUTES sa, LPCWSTR name) { return new_job(CreateJobObjectW(sa, name), name != NULL); }
VX_EXPORT HANDLE WINAPI vx_CreateJobObjectA(LPSECURITY_ATTRIBUTES sa, LPCSTR name) { return new_job(CreateJobObjectA(sa, name), name != NULL); }

VX_EXPORT BOOL WINAPI vx_SetInformationJobObject(HANDLE job, JOBOBJECTINFOCLASS cls, LPVOID info, DWORD len)
{
    BOOL ok = SetInformationJobObject(job, cls, info, len);
    if (ok && cls == JobObjectAssociateCompletionPortInformation)
        g_port_jobs[(DWORD)(InterlockedIncrement(&g_port_count) - 1) % 64] = job;
    return ok;
}

static BOOL has_port(HANDLE job)
{
    int i;
    for (i = 0; i < 64; i++) if (g_port_jobs[i] == job) return TRUE;
    return FALSE;
}

VX_EXPORT BOOL WINAPI vx_AssignProcessToJobObject(HANDLE job, HANDLE process)
{
    JOBOBJECT_BASIC_UI_RESTRICTIONS ui;
    JOBOBJECT_BASIC_LIMIT_INFORMATION lim;
    BOOL in = FALSE;
    if (AssignProcessToJobObject(job, process)) return TRUE;
    if (GetLastError() != ERROR_ACCESS_DENIED) return FALSE;
    if (!has_port(job) && IsProcessInJob(process, NULL, &in) && in &&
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
 * usable"). With VX_TRACE=1 each change below is reported.
 *
 * A sandbox (Chromium's, which Firefox and Electron programs use too) asks
 * for three of them; each is given what this Windows has, so the sandbox
 * can stay on (Chromium source, sandbox/win/src, startup_information_helper.cc
 * and broker_services.cc, 2026-12-05):
 *  - the job list (PROC_THREAD_ATTRIBUTE_JOB_LIST, Windows 10) is the only way
 *    Chromium puts a sandboxed child into its job, the limits that keep it
 *    from starting processes and from touching the desktop. VistaExt keeps
 *    the list and puts the child, still suspended, into those jobs itself
 *    right after CreateProcess; if that fails, the child is ended and the
 *    start fails, so a sandboxed child never runs outside its job;
 *  - the child-process policy (Windows 10) only repeats what the job's
 *    limit of one process already does: left out;
 *  - the mitigation mask is cut to the protections this Windows has
 *    (Chromium asks for those it is told Windows has, GetSupportedMitigations;
 *    others ask for more): Windows 10's own protections are not there, as in
 *    Chrome 109 on Windows 7, the last made for it.
 * AppContainer (security capabilities, Windows 8) cannot be made on Vista or
 * 7 and stays refused. */
#define VX_ATTR_MITIGATION   0x00020007
#define VX_ATTR_JOB_LIST     0x0002000D
#define VX_ATTR_CHILD_POLICY 0x0002000E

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
    static volatile LONG state = -1;
    LONG s = state;
    if (s < 0) {
        DWORD e = GetLastError();             /* (asked after a failure: Windows' error is the answer) */
        const WCHAR *c = vx_GetCommandLineW();
        LONG val = GetEnvironmentVariableW(L"VX_LENIENT_CHILDREN", NULL, 0) != 0 ? 1 : 0;
        for (; !val && c && *c; c++) if (!vx_wcsnicmp(c, L"--no-sandbox", 12)) { val = 1; break; }
        SetLastError(e);
        InterlockedCompareExchange(&state, val, -1);
        s = state;
    }
    return s != 0;
}

#if VX_OS >= 601
/* A reduced mitigation mask must live on (the list keeps a pointer to it
 * until CreateProcess): a program uses only a few distinct masks, so each
 * one gets a slot here, kept for the process. NULL: the table is full. */
static SRWLOCK g_mask_lock = SRWLOCK_INIT;
static ULONGLONG g_mask_slots[32];
static LONG g_mask_used;

static void *mask_slot(ULONGLONG v)
{
    LONG i;
    AcquireSRWLockExclusive(&g_mask_lock);
    for (i = 0; i < g_mask_used; i++) {
        if (g_mask_slots[i] == v) { ReleaseSRWLockExclusive(&g_mask_lock); return &g_mask_slots[i]; }
    }
    if (g_mask_used >= 32) { ReleaseSRWLockExclusive(&g_mask_lock); return NULL; }
    g_mask_slots[g_mask_used] = v;
    i = g_mask_used++;
    ReleaseSRWLockExclusive(&g_mask_lock);
    return &g_mask_slots[i];
}
#endif

/* The job lists given to attribute lists, until CreateProcess takes them. A
 * program has few lists at a time (Chromium: one per child it starts). */
#define VX_MAX_JOBS 4
static struct joblist { LPPROC_THREAD_ATTRIBUTE_LIST list; DWORD n; HANDLE jobs[VX_MAX_JOBS]; } g_joblists[16];
static SRWLOCK g_joblists_lock = SRWLOCK_INIT;

static BOOL keep_jobs(LPPROC_THREAD_ATTRIBUTE_LIST list, const HANDLE *jobs, SIZE_T size)
{
    DWORD n = (DWORD)(size / sizeof(HANDLE)), i, free_slot = 16;
    BOOL ok = FALSE;
    if (!list || !jobs || !n || n > VX_MAX_JOBS || size % sizeof(HANDLE)) return FALSE;
    AcquireSRWLockExclusive(&g_joblists_lock);
    for (i = 0; i < 16; i++) {
        if (g_joblists[i].list == list) { free_slot = i; break; }
        if (!g_joblists[i].list && free_slot == 16) free_slot = i;
    }
    if (free_slot < 16) {
        g_joblists[free_slot].list = list;
        g_joblists[free_slot].n = n;
        vx_memcpy(g_joblists[free_slot].jobs, jobs, n * sizeof(HANDLE));
        ok = TRUE;
    }
    ReleaseSRWLockExclusive(&g_joblists_lock);
    return ok;
}

/* the jobs kept for this list; only cleared when Delete/Initialize resets the list */
static DWORD take_jobs(LPPROC_THREAD_ATTRIBUTE_LIST list, HANDLE *jobs, BOOL remove)
{
    DWORD i, n = 0;
    if (!list) return 0;
    AcquireSRWLockExclusive(&g_joblists_lock);
    for (i = 0; i < 16; i++)
        if (g_joblists[i].list == list) {
            n = g_joblists[i].n;
            vx_memcpy(jobs, g_joblists[i].jobs, n * sizeof(HANDLE));
            if (remove) g_joblists[i].list = NULL;
            break;
        }
    ReleaseSRWLockExclusive(&g_joblists_lock);
    return n;
}

#if VX_OS >= 602
/* "Only DLLs signed by Microsoft" from a child's first moment (bits 44 and 45 of the
 * mitigation mask; 8.1 knows it, 8.0 does not): Chrome asks for it for its renderers.
 * vxload is none, and Windows loads it before anything else: the child ended with
 * STATUS_DLL_INIT_FAILED ("Aw, Snap!" for every page, seen on 8.1 with Chrome 158). So
 * a child that VistaExt runs is started without it, and stays without it: a running
 * process cannot turn it on in 8.1 (error 87, tests/sbox), as in 8.0 and 7. It is a
 * second line behind the token, the job and the integrity level, which are all there.
 * Any other child gets it as asked. The mask that Windows reads in CreateProcess is
 * here, one for each list. */
#define VX_SIGNED_ONLY (3ULL << 44)
static struct { LPPROC_THREAD_ATTRIBUTE_LIST list; ULONGLONG want, mask; } g_signed[16];

static void *signed_slot(LPPROC_THREAD_ATTRIBUTE_LIST list, ULONGLONG m)
{
    DWORD i, at = 16;
    AcquireSRWLockExclusive(&g_joblists_lock);
    for (i = 0; i < 16; i++) {
        if (g_signed[i].list == list) { at = i; break; }
        if (!g_signed[i].list && at == 16) at = i;
    }
    if (at < 16) { g_signed[at].list = list; g_signed[at].want = g_signed[at].mask = m; }
    ReleaseSRWLockExclusive(&g_joblists_lock);
    return at < 16 ? &g_signed[at].mask : NULL;
}

static void signed_forget(LPPROC_THREAD_ATTRIBUTE_LIST list)
{
    DWORD i;
    AcquireSRWLockExclusive(&g_joblists_lock);
    for (i = 0; i < 16; i++) if (list && g_signed[i].list == list) g_signed[i].list = NULL;
    ReleaseSRWLockExclusive(&g_joblists_lock);
}
#else
#define signed_forget(list) ((void)0)
#endif

/* How many attributes a list may have: as many as this Windows knows. Asked for
 * more, it makes no list at all: ERROR_INVALID_PARAMETER (read from Vista SP2's
 * kernel32 and the kernelbase of 7 SP1, 8 and 8.1; Windows 10 22H2 takes 27).
 * Chromium's and Firefox's sandboxes ask for four, so on Vista none of their
 * children started. */
#if VX_OS < 601
#define VX_MOST_ATTRIBUTES 3
#elif VX_OS == 601
#define VX_MOST_ATTRIBUTES 8
#else
#define VX_MOST_ATTRIBUTES (VX_KUSER_NT_MINOR == 2 ? 11u : 12u)
#endif

#if VX_OS == 601
/* ---- handles of a command window in a handle list (Windows 7) ----------------------
 * There a console's handle is a number of its own (3, 7, 11...), none of the kernel's, and a list with one in it
 * makes CreateProcess fail (error 1450; tests/vm/conlist). Vista takes such a list, and from Windows 8 on they are the
 * kernel's. Programs for Windows 10 no longer look: whatever Go 1.21 and later start from a command window did not
 * start. The child gets the window with its standard handles, not through the list. So Windows is given the
 * list without them, in memory of ours: it keeps a pointer to it until CreateProcess. */
typedef struct conlist { struct conlist *next; LPPROC_THREAD_ATTRIBUTE_LIST list; SIZE_T n; HANDLE h[1]; } conlist;
static conlist *g_conlists;
static SRWLOCK g_conlists_lock = SRWLOCK_INIT;

static void conlist_forget(LPPROC_THREAD_ATTRIBUTE_LIST list)
{
    conlist **p, *c = NULL;
    if (!g_conlists) return;
    AcquireSRWLockExclusive(&g_conlists_lock);
    for (p = &g_conlists; *p; p = &(*p)->next) if ((*p)->list == list) { c = *p; *p = c->next; break; }
    ReleaseSRWLockExclusive(&g_conlists_lock);
    if (c) HeapFree(GetProcessHeap(), 0, c);
}

/* the list without a window's handles; NULL: it has none (or there is no memory) */
static conlist *conlist_keep(LPPROC_THREAD_ATTRIBUTE_LIST list, const HANDLE *h, SIZE_T n)
{
    conlist *c;
    SIZE_T i;
    for (i = 0; i < n && ((ULONG_PTR)h[i] & 0x10000003) != 3; i++) ;
    if (i == n || !(c = HeapAlloc(GetProcessHeap(), 0, sizeof(*c) + n * sizeof(HANDLE)))) return NULL;
    c->list = list;
    c->n = 0;
    for (i = 0; i < n; i++) if (((ULONG_PTR)h[i] & 0x10000003) != 3) c->h[c->n++] = h[i];
    conlist_forget(list);
    AcquireSRWLockExclusive(&g_conlists_lock);
    c->next = g_conlists;
    g_conlists = c;
    ReleaseSRWLockExclusive(&g_conlists_lock);
    return c;
}

/* nothing was left: the child may inherit nothing (with no list at all it would inherit everything) */
static BOOL conlist_empty(LPPROC_THREAD_ATTRIBUTE_LIST list)
{
    const conlist *c;
    BOOL yes = FALSE;
    if (!g_conlists) return FALSE;
    AcquireSRWLockShared(&g_conlists_lock);
    for (c = g_conlists; c; c = c->next) if (c->list == list) { yes = !c->n; break; }
    ReleaseSRWLockShared(&g_conlists_lock);
    return yes;
}
#else
#define conlist_forget(list) ((void)0)
#endif

/* A list made anew at the address of one never used: what was kept for the
 * old one does not belong to it. It has room for all that Windows will take:
 * an attribute it does not know is refused, or kept here, and needs none. */
VX_EXPORT BOOL WINAPI vx_InitializeProcThreadAttributeList(LPPROC_THREAD_ATTRIBUTE_LIST list, DWORD count, DWORD flags,
                                                           PSIZE_T size)
{
    HANDLE none[VX_MAX_JOBS];
    take_jobs(list, none, TRUE);
    signed_forget(list);
    conlist_forget(list);
    return InitializeProcThreadAttributeList(list, count > VX_MOST_ATTRIBUTES ? VX_MOST_ATTRIBUTES : count, flags, size);
}

VX_EXPORT void WINAPI vx_DeleteProcThreadAttributeList(LPPROC_THREAD_ATTRIBUTE_LIST list)
{
    HANDLE none[VX_MAX_JOBS];
    take_jobs(list, none, TRUE);
    signed_forget(list);
    conlist_forget(list);
    DeleteProcThreadAttributeList(list);
}

VX_EXPORT BOOL WINAPI vx_UpdateProcThreadAttribute(LPPROC_THREAD_ATTRIBUTE_LIST list, DWORD flags, DWORD_PTR attr,
                                                   PVOID value, SIZE_T size, PVOID prev, PSIZE_T retsize)
{
    /* the job list: kept, and the child put into the jobs after
     * CreateProcess (start_with_jobs) */
    if (attr == VX_ATTR_JOB_LIST && keep_jobs(list, value, size)) {
        trace_hex("UpdateProcThreadAttribute: job list kept, the child is put into its jobs after it is made; jobs:",
                  (DWORD)(size / sizeof(HANDLE)));
        SetLastError(ERROR_SUCCESS);
        return TRUE;
    }
    /* the child-process policy (PROCESS_CREATION_CHILD_PROCESS_*, one DWORD):
     * Chromium asks for it only with a job that allows one process */
    if (attr == VX_ATTR_CHILD_POLICY && value && size == sizeof(DWORD)) {
        trace_hex("UpdateProcThreadAttribute: child-process policy left out (Windows 10's), was", *(DWORD *)value);
        SetLastError(ERROR_SUCCESS);
        return TRUE;
    }
#if VX_OS == 601
    if (attr == 0x00020002 /* HANDLE_LIST */ && value && size && !(size % sizeof(HANDLE))) {
        conlist *c = conlist_keep(list, value, size / sizeof(HANDLE));
        if (c) {
            VX_TRACE("UpdateProcThreadAttribute: a command window's handles left out of the handle list");
            if (!c->n) { SetLastError(ERROR_SUCCESS); return TRUE; }
            value = c->h;
            size = c->n * sizeof(HANDLE);
        }
    }
#endif
#if VX_OS >= 602
    /* Windows 8 takes any 8-byte mitigation mask here and checks it only in
     * CreateProcess, which then fails with ERROR_INVALID_PARAMETER for a
     * policy it does not know - measured in the test VMs (tests/vm/mitigtest,
     * build 9200, 64- and 32-bit alike): DEP, ATL thunks and SEHOP (bits 0-2)
     * and the 2-bit fields at bits 8 to 32 (forced relocation, heap
     * termination, bottom-up and high-entropy ASLR, strict handle checks,
     * win32k calls, extension points) are accepted; every field from bit 36
     * on (8.1's dynamic code and CFG, Windows 10's) is refused. So the
     * policies Windows 8 knows are given to Windows - from a copy, since the
     * list keeps a pointer to the value until CreateProcess - and the others
     * are left out. (8.1 accepts all of Windows 8's too.) Windows 10's 16-byte
     * form keeps its first mask. */
    if (attr == VX_ATTR_MITIGATION && value && size >= sizeof(ULONGLONG) && !vx_shim_off(VX_SHIM_NO_MITIG)) {
        static ULONGLONG os_mask;
        static volatile LONG mask_init; /* 0 = uninit, 1 = initing, 2 = ready */
        ULONGLONG allowed, m, *keep;
        if (mask_init != 2) {
            if (InterlockedCompareExchange(&mask_init, 1, 0) == 0) {
                BOOL WINAPI GetProcessMitigationPolicy(HANDLE, int, PVOID, SIZE_T);
                ULONGLONG q = 0;
                /* Query the real Win8.0/8.1 mitigation options mask so Win8.1 keeps
                 * its native dynamic code & signature protections intact. */
                if (GetProcessMitigationPolicy(GetCurrentProcess(), 5 /* ProcessMitigationOptionsMask */, &q, sizeof(q)) && q)
                    os_mask = q;
                else
                    os_mask = 0x333333307ULL;
                InterlockedExchange(&mask_init, 2);
            } else {
                while (mask_init != 2) Sleep(0);
            }
        }
        allowed = os_mask;
        m = *(ULONGLONG *)value & allowed;
        if (m != *(ULONGLONG *)value || size != sizeof(ULONGLONG))
            trace_hex("UpdateProcThreadAttribute: mitigation mask reduced to OS mask, was", (DWORD)*(ULONGLONG *)value);
        if (!m) { SetLastError(ERROR_SUCCESS); return TRUE; }
        keep = m & VX_SIGNED_ONLY ? signed_slot(list, m) : NULL;     /* (no place left: as for VistaExt's own children) */
        if ((keep || (keep = mask_slot(m & ~VX_SIGNED_ONLY))) &&
            UpdateProcThreadAttribute(list, flags, attr, keep, sizeof(ULONGLONG), prev, retsize)) return TRUE;
    }
#endif
    if (UpdateProcThreadAttribute(list, flags, attr, value, size, prev, retsize)) return TRUE;
#if VX_OS == 601
    /* Windows 7 refuses any mask that is not 4 bytes here (error 24, also
     * measured with mitigtest) and knows DEP, ATL thunks and SEHOP only. */
    if (attr == VX_ATTR_MITIGATION && value && size >= sizeof(DWORD) && !vx_shim_off(VX_SHIM_NO_MITIG)) {
        /* The list keeps a pointer to the value, so it must live on. */
        ULONGLONG m = (size >= sizeof(ULONGLONG) ? *(ULONGLONG *)value : (ULONGLONG)*(DWORD *)value) & 0x7ULL;
        void *keep;
        trace_hex("UpdateProcThreadAttribute: mitigation mask reduced to Windows 7's, was", (DWORD)m);
        if (!m) { SetLastError(ERROR_SUCCESS); return TRUE; }
        /* the slot's first 4 bytes hold the 32-bit mask (x86 and x64 are little-endian) */
        if ((keep = mask_slot(m)) && UpdateProcThreadAttribute(list, flags, attr, keep, sizeof(DWORD), NULL, NULL))
            return TRUE;
    }
#endif
#if VX_OS < 601
    /* Vista has no mitigation attribute at all: nothing of it can be given */
    if (attr == VX_ATTR_MITIGATION && value && !vx_shim_off(VX_SHIM_NO_MITIG)) {
        trace_hex("UpdateProcThreadAttribute: mitigation mask left out (Vista has none), was", size ? (DWORD)*(BYTE *)value : 0u);
        SetLastError(ERROR_SUCCESS);
        return TRUE;
    }
#endif
    if (!lenient_attributes()) return FALSE;
    if (!attr_known_here(attr) || attr == VX_ATTR_MITIGATION) {
        trace_hex("UpdateProcThreadAttribute: left out attribute this Windows lacks:", (DWORD)attr);
        SetLastError(ERROR_SUCCESS);
        return TRUE;
    }
    return FALSE;
}

/* Is this process in a job that lets its children leave it? (Vista and 7 have
 * no nested jobs: a child that stays in this process's job cannot be put into
 * its sandbox's job. Chromium asked for CREATE_BREAKAWAY_FROM_JOB itself on
 * Windows 7.) */
static DWORD breakaway(void)
{
#if VX_OS < 602
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION x;
    BOOL in = FALSE;
    if (IsProcessInJob(GetCurrentProcess(), NULL, &in) && in &&
        QueryInformationJobObject(NULL, JobObjectExtendedLimitInformation, &x, sizeof(x), NULL) &&
        (x.BasicLimitInformation.LimitFlags & (JOB_OBJECT_LIMIT_BREAKAWAY_OK | JOB_OBJECT_LIMIT_SILENT_BREAKAWAY_OK)) ==
            JOB_OBJECT_LIMIT_BREAKAWAY_OK)
        return CREATE_BREAKAWAY_FROM_JOB;
#endif
    return 0;
}

/* Vista's Explorer keeps what starts with Windows in a job for the first minute after
 * sign-in (src/vxrun/vxrun.c, which starts such a program outside it). One that another
 * program or a script there starts is still in it, and so is each child: it cannot be put
 * into a job of its own until Explorer opens the job (measured: limits 0x20, class "below
 * normal"; after 60 seconds 0x1000). A browser whose helpers are refused ends, so its
 * helpers wait instead. TRUE: it waited. */
static BOOL wait_for_startup_job(void)
{
    BOOL waited = FALSE;
#if VX_OS < 601
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION x;
    DWORD t = GetTickCount();
    BOOL in;
    while (IsProcessInJob(GetCurrentProcess(), NULL, &in) && in &&
           QueryInformationJobObject(NULL, JobObjectExtendedLimitInformation, &x, sizeof(x), NULL) &&
           x.BasicLimitInformation.LimitFlags == JOB_OBJECT_LIMIT_PRIORITY_CLASS &&
           x.BasicLimitInformation.PriorityClass == BELOW_NORMAL_PRIORITY_CLASS && GetTickCount() - t < 75000) {
        VX_TRACE("CreateProcess: waiting until Windows opens the job of the programs that start with it");
        Sleep(250);
        waited = TRUE;
    }
#endif
    return waited;
}

typedef BOOL (WINAPI *create_fn)(void *ctx, DWORD flags, LPPROCESS_INFORMATION pi);

/* CreateProcess for a list with jobs kept: the child is made suspended, put
 * into each job, then let run if the caller did not ask for it suspended. A
 * job it cannot join: for a sandboxed program the child is ended and the start
 * fails (as Windows 10 fails it), for one without a sandbox it runs outside. */
static BOOL start_with_jobs(create_fn create, void *ctx, DWORD flags, const void *si, LPPROCESS_INFORMATION pi)
{
    HANDLE jobs[VX_MAX_JOBS];
    DWORD n = 0, i, extra, e;
    BOOL ok, again = FALSE;
    if ((flags & EXTENDED_STARTUPINFO_PRESENT) && si && ((const STARTUPINFOW *)si)->cb >= sizeof(STARTUPINFOEXW))
        n = take_jobs(((const STARTUPINFOEXW *)si)->lpAttributeList, jobs, FALSE);
    if (!n) return create(ctx, flags, pi);
retry:
    extra = CREATE_SUSPENDED | breakaway();
    ok = create(ctx, flags | extra, pi);
    if (!ok && (extra & CREATE_BREAKAWAY_FROM_JOB) && GetLastError() == ERROR_ACCESS_DENIED)
        ok = create(ctx, flags | CREATE_SUSPENDED, pi);
    if (!ok) return FALSE;
    for (i = 0; i < n; i++) {
#if VX_OS < 602
        if (vx_AssignProcessToJobObject(jobs[i], pi->hProcess)) continue;
#else
        if (AssignProcessToJobObject(jobs[i], pi->hProcess)) continue;
#endif
        e = GetLastError();
        trace_hex("CreateProcess: the child could not be put into a job of its list, error", e);
        if (!lenient_attributes()) {
            TerminateProcess(pi->hProcess, e);
            CloseHandle(pi->hThread);
            CloseHandle(pi->hProcess);
            vx_memset(pi, 0, sizeof(*pi));
            /* (only a child that is refused waits; it has not run yet) */
            if (!again && wait_for_startup_job()) { again = TRUE; goto retry; }
            SetLastError(e);
            return FALSE;
        }
    }
    if (!(flags & CREATE_SUSPENDED)) ResumeThread(pi->hThread);
    return TRUE;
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
    static volatile LONG r = -1;
    LONG v = r;
    if (v < 0) {
        WCHAR me[MAX_PATH], data[16] = L"";
        HKEY k;
        DWORD cb = sizeof(data) - sizeof(WCHAR), type;
        LONG val = 0;
        if (GetModuleFileNameW(NULL, me, MAX_PATH) && (vx_real_path(me, me), TRUE) &&
            !RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_ROOT L"\\Memory", 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) {
            if (!RegQueryValueExW(k, me, NULL, &type, (BYTE *)data, &cb) && type == REG_SZ)
                val = (!vx_wcsicmp(data, L"setup") || !vx_wcsicmp(data, L"watch")) ? 1 : 0;
            RegCloseKey(k);
        }
        InterlockedCompareExchange(&r, val, -1);
        v = r;
    }
    return v != 0;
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

/* the calls start_with_jobs makes, with their arguments */
typedef BOOL (WINAPI *create_as_user_fn)(HANDLE, LPCWSTR, LPWSTR, LPSECURITY_ATTRIBUTES, LPSECURITY_ATTRIBUTES, BOOL, DWORD,
                                         LPVOID, LPCWSTR, LPSTARTUPINFOW, LPPROCESS_INFORMATION);
static create_as_user_fn g_create_as_user;
struct cp_a { LPCSTR app; LPSTR cmd; LPSECURITY_ATTRIBUTES pa, ta; BOOL inherit; LPVOID env; LPCSTR dir; LPSTARTUPINFOA si; };
struct cp_w { HANDLE token; LPCWSTR app; LPWSTR cmd; LPSECURITY_ATTRIBUTES pa, ta; BOOL inherit; LPVOID env; LPCWSTR dir;
              LPSTARTUPINFOW si; };

/* may the child inherit? (Windows 7: not when its list had only a command window's handles) */
static BOOL inherits(BOOL inherit, DWORD flags, const void *si)
{
#if VX_OS == 601
    if (inherit && (flags & EXTENDED_STARTUPINFO_PRESENT) && si && ((const STARTUPINFOW *)si)->cb >= sizeof(STARTUPINFOEXW) &&
        conlist_empty(((const STARTUPINFOEXW *)si)->lpAttributeList)) return FALSE;
#endif
    return inherit;
}

static BOOL WINAPI create_a(void *ctx, DWORD flags, LPPROCESS_INFORMATION pi)
{
    struct cp_a *c = ctx;
    return CreateProcessA(c->app, c->cmd, c->pa, c->ta, inherits(c->inherit, flags, c->si), flags, c->env, c->dir, c->si, pi);
}

static BOOL WINAPI create_w(void *ctx, DWORD flags, LPPROCESS_INFORMATION pi)
{
    struct cp_w *c = ctx;
    if (c->token) return g_create_as_user(c->token, c->app, c->cmd, c->pa, c->ta, inherits(c->inherit, flags, c->si), flags, c->env, c->dir, c->si, pi);
    return CreateProcessW(c->app, c->cmd, c->pa, c->ta, inherits(c->inherit, flags, c->si), flags, c->env, c->dir, c->si, pi);
}

#if VX_OS >= 602
/* does Windows load vxload into programs of this name? (its registration, vxpatch/register.c) */
static BOOL loads_vxload(const WCHAR *path)
{
    WCHAR key[MAX_PATH + 100], dlls[512];
    const WCHAR *name = path, *p;
    DWORD cb = sizeof(dlls) - sizeof(WCHAR), type;
    HKEY k;
    LONG r;
    for (p = path; *p; p++) if (*p == '\\') name = p + 1;
    vx_wcscpyn(key, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Image File Execution Options\\", MAX_PATH + 100);
    vx_wcscatn(key, name, MAX_PATH + 100);
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, key, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) return FALSE;
    vx_memset(dlls, 0, sizeof(dlls));
    r = RegQueryValueExW(k, L"VerifierDlls", NULL, &type, (BYTE *)dlls, &cb);
    RegCloseKey(k);
    if (r || type != REG_SZ) return FALSE;
    for (p = dlls; *p; p++) if (!vx_wcsnicmp(p, L"vxload.dll", 10)) return TRUE;
    return FALSE;
}

/* before a start: may this child have only DLLs signed by Microsoft? */
static void signed_only(DWORD flags, const void *si, LPCWSTR file, LPCWSTR dir)
{
    LPPROC_THREAD_ATTRIBUTE_LIST list;
    WCHAR path[MAX_PATH];
    DWORD i;
    if (!(flags & EXTENDED_STARTUPINFO_PRESENT) || !si || ((const STARTUPINFOW *)si)->cb < sizeof(STARTUPINFOEXW)) return;
    list = ((const STARTUPINFOEXW *)si)->lpAttributeList;
    for (i = 0; i < 16; i++) {
        if (!list || g_signed[i].list != list) continue;
        g_signed[i].mask = g_signed[i].want;
        if (!resolve_child(file, dir, path) || !loads_vxload(path)) return;
        g_signed[i].mask &= ~VX_SIGNED_ONLY;
        VX_TRACE("CreateProcess: \"only DLLs signed by Microsoft\" left out for the start of a program VistaExt runs");
        return;
    }
}
#else
#define signed_only(flags, si, file, dir) ((void)0)
#endif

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
    {
        struct cp_a c = { app, cmd, pa, ta, inherit, env, dir, si };
#if VX_OS >= 602
        if (flags & EXTENDED_STARTUPINFO_PRESENT) {
            WCHAR *name = wide(app ? app : cmd), *d = wide(dir);
            signed_only(flags, si, name, d);
            if (name) HeapFree(GetProcessHeap(), 0, name);
            if (d) HeapFree(GetProcessHeap(), 0, d);
        }
#endif
        child_begin();
        ok = start_with_jobs(create_a, &c, flags, si, pi);
        child_end();
    }
    return ok;
}

/* "explorer.exe shell:AppsFolder\<package>!<program>", which starts a package's program on Windows 10: the program's file
 * instead, for the packages msifix installed. (Explorer still starts it: without the setup's administrator rights.) */
static BOOL by_package(const WCHAR *cmd, WCHAR *out)
{
    WCHAR exe[MAX_PATH];
    const WCHAR *at;
    SIZE_T n;
    if (!package_text(cmd, &at, exe)) return FALSE;
    n = (SIZE_T)(at - cmd);
    if (n && cmd[n - 1] == '"') n--;
    if (n > MAX_PATH) return FALSE;
    vx_memcpy(out, cmd, n * sizeof(WCHAR));
    wsprintfW(out + n, L"\"%s\"", exe);
    VX_TRACE("a package's program, by its file");
    return TRUE;
}

VX_EXPORT BOOL WINAPI vx_CreateProcessW(LPCWSTR app, LPWSTR cmd, LPSECURITY_ATTRIBUTES pa, LPSECURITY_ATTRIBUTES ta,
                                        BOOL inherit, DWORD flags, LPVOID env, LPCWSTR dir, LPSTARTUPINFOW si,
                                        LPPROCESS_INFORMATION pi)
{
    BOOL ok;
    WCHAR packaged[2 * MAX_PATH + 60];
    if (cmd && by_package(cmd, packaged)) cmd = packaged;
    if (without_vxload()) ask_about(app ? app : cmd, dir, TRUE);
    {
        struct cp_w c = { NULL, app, cmd, pa, ta, inherit, env, dir, si };
        signed_only(flags, si, app ? app : cmd, dir);
        child_begin();
        ok = start_with_jobs(create_w, &c, flags, si, pi);
        child_end();
    }
    if (!ok) {
        DWORD e = GetLastError();
        trace_hex("CreateProcessW failed, error", e);
        SetLastError(e);
    }
    return ok;
}

/* CreateProcessAsUserW is advapi32's on Vista and kernel32's since 7 (advapi32
 * forwards there); Chromium's sandbox starts every sandboxed child with it.
 * advapivx's CreateProcessAsUserW comes here, for the job list, and so does who
 * has it from kernel32 or an API set: a child is never outside its jobs when
 * the list was taken. */
VX_EXPORT BOOL WINAPI vx_CreateProcessAsUserW(HANDLE token, LPCWSTR app, LPWSTR cmd, LPSECURITY_ATTRIBUTES pa,
                                              LPSECURITY_ATTRIBUTES ta, BOOL inherit, DWORD flags, LPVOID env,
                                              LPCWSTR dir, LPSTARTUPINFOW si, LPPROCESS_INFORMATION pi)
{
    static create_as_user_fn real;
    struct cp_w c = { token, app, cmd, pa, ta, inherit, env, dir, si };
    BOOL ok;
    if (!real) {
        HMODULE a = LoadLibraryW(L"advapi32.dll");
        real = a ? (create_as_user_fn)(void *)GetProcAddress(a, "CreateProcessAsUserW") : NULL;
        if (!real) { SetLastError(ERROR_PROC_NOT_FOUND); return FALSE; }
    }
    g_create_as_user = real;
    signed_only(flags, si, app ? app : cmd, dir);
    child_begin();
    ok = start_with_jobs(create_w, &c, flags, si, pi);
    child_end();
    if (!ok) {
        DWORD e = GetLastError();
        trace_hex("CreateProcessAsUserW failed, error", e);
        SetLastError(e);
    }
    return ok;
}

/* Process mitigation policies (Windows 8). Vista and 7 can enforce only DEP
 * (SetProcessDEPPolicy, for 32-bit processes; 64-bit ones always have it),
 * Windows 8 its own list; Windows 10's are newer still.
 *
 * Chromium's sandbox (Firefox's and Electron's too) turns these on in each
 * sandboxed child once it has started, and a refusal ends the child on
 * purpose: "PCHECK(::SetProcessMitigationPolicy(...))" (process_mitigations.cc,
 * SetProcessMitigationPolicyInternal, 2026-12-05). Told Windows 10, it asks
 * for Windows 10's. So a protection this Windows cannot give is answered
 * "done" and left out (VX_TRACE=1 reports each): the child then runs in its
 * sandbox - its restricted token, low integrity, its own desktop and its job,
 * which these Windows have - without Windows 10's extra protections, as
 * Chrome 109 ran on Windows 7. The alternative, which VistaExt used until
 * then, was no sandbox at all (--no-sandbox, MOZ_DISABLE_*_SANDBOX).
 * Turning DEP off on 64-bit stays refused: it cannot be. */
VX_EXPORT BOOL WINAPI vx_SetProcessMitigationPolicy(int policy, PVOID buf, SIZE_T len)
{
    VX_TRACE("SetProcessMitigationPolicy");
    DWORD flags;
    if (!buf || len < sizeof(DWORD) || policy < 0 || policy > 40) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    flags = *(DWORD *)buf;
    (void)flags;
#if VX_OS >= 602
    {
        BOOL WINAPI SetProcessMitigationPolicy(int, PVOID, SIZE_T);
        BOOL WINAPI GetProcessMitigationPolicy(HANDLE, int, PVOID, SIZE_T);
        if (SetProcessMitigationPolicy(policy, buf, len)) return TRUE;
        if (policy == 0 || vx_shim_off(VX_SHIM_NO_MITIG)) return FALSE; /* DEP or user disabled shim */
        {   /* A policy this Windows has, and nothing newer asked of it (another length, a later
             * bit): the refusal is a real one, and the program must know (a sandbox). */
            static const DWORD bits[7] = { 0, 0xF, 1, 3, 1, 0, 1 };     /* ASLR, code, handles, win32k, -, extensions */
            DWORD err = GetLastError(), now[4];
            if (policy < 7 && !(flags & ~bits[policy]) && GetProcessMitigationPolicy(GetCurrentProcess(), policy, now, sizeof(DWORD))) {
                SetLastError(err);
                return FALSE;
            }
            SetLastError(err);
        }
        trace_hex("SetProcessMitigationPolicy: Windows 8 cannot give this protection; left out, policy", (DWORD)policy);
        SetLastError(ERROR_SUCCESS);
        return TRUE;
    }
#else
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
    if (flags) trace_hex("SetProcessMitigationPolicy: this Windows cannot give this protection; left out, policy", (DWORD)policy);
    return TRUE;
#endif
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
    if (!h || !buf || !len || policy < 0 || policy > 40) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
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

/* ---- IsProcessCritical (Windows 8.1): does Windows stop when the process
 * ends? ProcessBreakOnTermination (29), which Vista has. Windows 8.0 lacks
 * the function, 8.1 has it (the same build: Windows' own when it is there). */
LONG NTAPI NtQueryInformationProcess(HANDLE, int, PVOID, ULONG, PULONG);
ULONG NTAPI RtlNtStatusToDosError(LONG);
VX_EXPORT BOOL WINAPI vx_IsProcessCritical(HANDLE proc, PBOOL critical)
{
    ULONG v = 0;
    LONG st;
#if VX_OS >= 602
    VX_NATIVE_UPDATE(K32, IsProcessCritical, BOOL, (HANDLE, PBOOL), (proc, critical));
#endif
    VX_TRACE("IsProcessCritical");
    if (!critical) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    st = NtQueryInformationProcess(proc, 29 /* ProcessBreakOnTermination */, &v, sizeof(v), NULL);
    if (st == (LONG)0xC0000003L) v = 0;      /* STATUS_INVALID_INFO_CLASS (Wine): nothing can be marked critical there */
    else if (st < 0) { SetLastError(RtlNtStatusToDosError(st)); return FALSE; }
    *critical = v != 0;
    return TRUE;
}

/* WaitForDebugEventEx (Windows 10): WaitForDebugEvent that passes a
 * debuggee's OutputDebugStringW text as UTF-16. These Windows send every
 * OutputDebugString as ANSI, which is what the debugger then gets. */
VX_EXPORT BOOL WINAPI vx_WaitForDebugEventEx(LPDEBUG_EVENT ev, DWORD ms)
{
    VX_TRACE("WaitForDebugEventEx");
    return WaitForDebugEvent(ev, ms);
}

/* SetProcessDynamicEHContinuationTargets / SetProcessDynamicEnforcedCetCompatibleRanges
 * (Windows 10 2004): code generated at run time registers where an exception
 * may continue, and which ranges are compatible with CET shadow stacks. These
 * Windows enforce neither (no EH continuation metadata, no CET: their
 * GetProcessMitigationPolicy says so), so every entry is accepted: each is
 * marked processed, as Windows does on success. */
typedef struct { ULONG_PTR TargetAddress; ULONG_PTR Flags; } vx_eh_target;
typedef struct { ULONG_PTR BaseAddress; SIZE_T Size; DWORD Flags; } vx_cet_range;
#define VX_DYNAMIC_PROCESSED 0x2

VX_EXPORT BOOL WINAPI vx_SetProcessDynamicEHContinuationTargets(HANDLE proc, USHORT count, vx_eh_target *t)
{
    USHORT i;
    VX_TRACE("SetProcessDynamicEHContinuationTargets");
    (void)proc;
    if (count && !t) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    for (i = 0; i < count; i++) t[i].Flags |= VX_DYNAMIC_PROCESSED;
    return TRUE;
}

VX_EXPORT BOOL WINAPI vx_SetProcessDynamicEnforcedCetCompatibleRanges(HANDLE proc, USHORT count, vx_cet_range *r)
{
    USHORT i;
    VX_TRACE("SetProcessDynamicEnforcedCetCompatibleRanges");
    (void)proc;
    if (count && !r) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    for (i = 0; i < count; i++) r[i].Flags |= VX_DYNAMIC_PROCESSED;
    return TRUE;
}

#if VX_OS <= 601 && !defined(_WIN64)
/* A 32-bit program on 64-bit Windows 7 is told a wrong priority for a thread in
 * background mode: 4 where a 64-bit one is told -4 (6.1.7601, measured: both programs,
 * one machine; above-normal class 5 or -15 for -6). On 64-bit Vista too
 * (6.0.6003, 2026-12-23: a 32-bit Electron 37 ended at a 4 in five starts of five). Chromium ends itself at a priority
 * it does not know (base/threading/platform_thread_win.cc, NOTREACHED), so that no
 * process of a 32-bit Electron 37 stayed. Outside the realtime class a thread has -15,
 * -2 to 2 or 15, so 3 to 14 can only be this. */
/* What it is told is what it has: 64-bit Windows gives the thread of a 32-bit program a wrong priority there. Measured on
 * 6.0.6003 and 6.1.7601: 4 levels above the class (12 of 31, for the 4 of a 64-bit program), 15, or 1; one process always
 * the same, the next another. So the background work of a browser came before its window. The lowest priority
 * of the class instead: the disk and memory priorities stay the background's, and THREAD_MODE_BACKGROUND_END gives back
 * what the thread had (both measured). The idle class: its normal one, which is the 4. */
VX_EXPORT BOOL WINAPI vx_SetThreadPriority(HANDLE thread, int priority)
{
    BOOL ok = SetThreadPriority(thread, priority), wow = FALSE;
    DWORD c;
    if (!ok || priority != 0x00010000 /* THREAD_MODE_BACKGROUND_BEGIN */ || !IsWow64Process(GetCurrentProcess(), &wow) || !wow) return ok;
    c = GetPriorityClass(GetCurrentProcess());
    if (c != REALTIME_PRIORITY_CLASS) {
        VX_TRACE("SetThreadPriority: background mode of a 32-bit program");
        SetThreadPriority(thread, c == IDLE_PRIORITY_CLASS ? THREAD_PRIORITY_NORMAL : THREAD_PRIORITY_LOWEST);
    }
    return TRUE;
}

/* (a thread another program put into background mode, or one that was before VistaExt was in this one) */
VX_EXPORT int WINAPI vx_GetThreadPriority(HANDLE thread)
{
    int p = GetThreadPriority(thread);
    BOOL wow = FALSE;
    if (p < 3 || p > 14 || !IsWow64Process(GetCurrentProcess(), &wow) || !wow ||
        GetPriorityClass(GetCurrentProcess()) == REALTIME_PRIORITY_CLASS) return p;
    VX_TRACE("GetThreadPriority: a thread in background mode");
    return -p;
}
#endif
