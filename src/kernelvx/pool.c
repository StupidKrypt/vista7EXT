/* kernelvx - thread pool functions added in Windows 8.
 *
 * SetThreadpoolTimerEx / SetThreadpoolWaitEx are SetThreadpoolTimer /
 * SetThreadpoolWait (Vista) that also say whether the earlier setting was
 * cancelled before its callback was queued: TRUE then, FALSE otherwise -
 * also when a callback is running or about to start (Microsoft Learn,
 * threadpoolapiset.h). Callers free the callback's data on TRUE, so a wrong
 * TRUE is a use-after-free, a wrong FALSE at worst a leak.
 *
 * Vista's pool does not tell. So VistaExt remembers each timer's and wait's
 * last setting (wrapping Create/Set/Close for the program's own calls) and
 * answers TRUE only when it can prove it:
 *  - a timer: Windows' own Set has returned (so the old setting is gone) and
 *    its due time still lies ahead by more than a margin for clock
 *    granularity. Relative times are measured on the interrupt clock, which
 *    also runs during sleep, so the estimate is never later than the real
 *    expiry. A periodic timer counts only before its first expiry.
 *  - a wait: the same for its time-out, and the object is a process or a
 *    thread that is still not signalled after Windows' Set returned (their
 *    signal is permanent; an event or semaphore can be consumed or reset by
 *    the pool's wait, so for those the answer is FALSE).
 * Anything unknown (an object created elsewhere, a setting never seen) is
 * FALSE. Windows 8 and later have both: their .def forwards there. */
#include "../common/vx.h"

#if VX_OS < 602

#define MARGIN_100NS (50 * 10000)       /* 50 ms: three timer ticks */
#define NBUCK 64

typedef struct prec {
    struct prec *next;
    void *obj;                          /* PTP_TIMER / PTP_WAIT */
    PTP_CLEANUP_GROUP group;
    BOOL armed;
    BOOL abs;                           /* expiry on the system clock (else interrupt clock) */
    BOOL never;                         /* no due time / time-out: never expires by itself */
    ULONGLONG expiry;
    ULONGLONG left_by;                  /* abs: the same on the interrupt clock, which nobody can set back */
    DWORD period;
    HANDLE h;                           /* a wait's object */
    DWORD id;                           /* ... if a process or thread, its id (0: other, or not known) */
    BOOL thread;
} prec;

static struct { SRWLOCK lock; prec *head; } g_pb[NBUCK];

static unsigned pbucket(void *o) { ULONG_PTR x = (ULONG_PTR)o >> 4; return (unsigned)((x ^ (x >> 7)) % NBUCK); }

static ULONGLONG sys_now(void)
{
    FILETIME f;
    GetSystemTimeAsFileTime(&f);
    return ((ULONGLONG)f.dwHighDateTime << 32) | f.dwLowDateTime;
}

/* the record for o (created if asked), with its bucket locked */
static prec *find_locked(void *o, BOOL create, unsigned *b)
{
    prec *r;
    *b = pbucket(o);
    AcquireSRWLockExclusive(&g_pb[*b].lock);
    for (r = g_pb[*b].head; r; r = r->next) if (r->obj == o) return r;
    if (!create || !(r = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*r)))) return NULL;
    r->obj = o;
    r->next = g_pb[*b].head;
    g_pb[*b].head = r;
    return r;
}

static void forget(void *o)
{
    prec **pp, *r;
    unsigned b = pbucket(o);
    AcquireSRWLockExclusive(&g_pb[b].lock);
    for (pp = &g_pb[b].head; *pp; pp = &(*pp)->next)
        if ((*pp)->obj == o) { r = *pp; *pp = r->next; HeapFree(GetProcessHeap(), 0, r); break; }
    ReleaseSRWLockExclusive(&g_pb[b].lock);
}

/* a new setting: when it would expire */
static void arm(prec *r, const FILETIME *due, DWORD period)
{
    LONGLONG d;
    r->period = period;
    if (!due) { r->armed = FALSE; return; }
    r->armed = TRUE;
    r->never = FALSE;
    d = ((LONGLONG)due->dwHighDateTime << 32) | due->dwLowDateTime;
    if (d > 0) {
        ULONGLONG now = sys_now();
        r->abs = TRUE;
        r->expiry = (ULONGLONG)d;
        r->left_by = vx_interrupt_time() + (r->expiry > now ? r->expiry - now : 0);
    }
    else { r->abs = FALSE; r->expiry = vx_interrupt_time() + (ULONGLONG)(-d); }     /* 0: now */
}

/* was r's setting certainly still waiting for its time? (checked after
 * Windows' Set returned, so that setting is cancelled already) */
static BOOL not_due_yet(const prec *r)
{
    ULONGLONG now;
    if (r->never) return TRUE;
    now = vx_interrupt_time();
    if (!r->abs) return now + MARGIN_100NS < r->expiry;
    /* both clocks must agree: the system clock may have been set meanwhile */
    return now + MARGIN_100NS < r->left_by && sys_now() + MARGIN_100NS < r->expiry;
}

/* ---- timers ------------------------------------------------------------------ */
VX_EXPORT PTP_TIMER WINAPI vx_CreateThreadpoolTimer(PTP_TIMER_CALLBACK cb, PVOID ctx, PTP_CALLBACK_ENVIRON env)
{
    PTP_TIMER t = CreateThreadpoolTimer(cb, ctx, env);
    unsigned b;
    prec *r;
    if (t && (r = find_locked(t, TRUE, &b))) { r->armed = FALSE; r->group = env ? env->CleanupGroup : NULL; }   /* a reused address starts afresh */
    if (t) ReleaseSRWLockExclusive(&g_pb[pbucket(t)].lock);
    return t;
}

VX_EXPORT void WINAPI vx_SetThreadpoolTimer(PTP_TIMER t, PFILETIME due, DWORD period, DWORD window)
{
    unsigned b;
    prec *r = find_locked(t, TRUE, &b);
    if (r) arm(r, due, period);                    /* (first: this thread may lose its processor in between, and a time noted too late says "cancelled" of one that ran) */
    SetThreadpoolTimer(t, due, period, window);
    ReleaseSRWLockExclusive(&g_pb[b].lock);
}

VX_EXPORT BOOL WINAPI vx_SetThreadpoolTimerEx(PTP_TIMER t, PFILETIME due, DWORD period, DWORD window)
{
    VX_TRACE("SetThreadpoolTimerEx");
    unsigned b;
    prec *r = find_locked(t, TRUE, &b);
    BOOL was = r && r->armed, cancelled;
    prec old;
    if (r) { old = *r; arm(r, due, period); }
    SetThreadpoolTimer(t, due, period, window);
    /* a periodic timer may have expired once already: only before its first expiry */
    cancelled = was && not_due_yet(&old);
    ReleaseSRWLockExclusive(&g_pb[b].lock);
    return cancelled;
}

VX_EXPORT void WINAPI vx_CloseThreadpoolTimer(PTP_TIMER t)
{
    forget(t);
    CloseThreadpoolTimer(t);
}

/* ---- waits ---------------------------------------------------------------------- */
typedef LONG (WINAPI *nqo_fn)(HANDLE, int, PVOID, ULONG, PULONG);
LONG WINAPI NtQueryObject(HANDLE, int, PVOID, ULONG, PULONG);

/* a process or thread: a signal nothing can take back. Its id is kept with
 * the setting: by the time the next Set asks, the program may have closed the
 * handle and got the same number for another process that is still running,
 * and that one's state says nothing about the old wait. (0: something else,
 * or a handle without the right to ask for the id: not judged) */
static DWORD permanent_signal(HANDLE h, BOOL *thread)
{
    union { struct { USHORT len, max; WCHAR *buf; } name; BYTE raw[512]; } ti;
    static const WCHAR *k[] = { L"Process", L"Thread" };
    unsigned i;
    SIZE_T n;
    if (NtQueryObject(h, 2 /* ObjectTypeInformation */, &ti, sizeof(ti) - sizeof(WCHAR), NULL) < 0 || !ti.name.buf) return 0;
    n = ti.name.len / sizeof(WCHAR);
    for (i = 0; i < 2; i++)
        if (vx_wcslen(k[i]) == n && !vx_wcsnicmp(ti.name.buf, k[i], n)) {
            *thread = i == 1;
            return i ? GetThreadId(h) : GetProcessId(h);
        }
    return 0;
}

/* the same process or thread as when the wait was set, still not signalled */
static BOOL still_waiting(const prec *r)
{
    if (!r->id) return FALSE;
    if ((r->thread ? GetThreadId(r->h) : GetProcessId(r->h)) != r->id) return FALSE;
    return WaitForSingleObject(r->h, 0) == WAIT_TIMEOUT;
}

VX_EXPORT PTP_WAIT WINAPI vx_CreateThreadpoolWait(PTP_WAIT_CALLBACK cb, PVOID ctx, PTP_CALLBACK_ENVIRON env)
{
    PTP_WAIT w = CreateThreadpoolWait(cb, ctx, env);
    unsigned b;
    prec *r;
    if (w && (r = find_locked(w, TRUE, &b))) { r->armed = FALSE; r->group = env ? env->CleanupGroup : NULL; }
    if (w) ReleaseSRWLockExclusive(&g_pb[pbucket(w)].lock);
    return w;
}

static void arm_wait(prec *r, HANDLE h, DWORD id, BOOL thr, const FILETIME *timeout)
{
    r->h = h;
    r->id = id;
    r->thread = thr;
    if (!h) { r->armed = FALSE; return; }
    if (timeout) { arm(r, timeout, 0); return; }
    r->armed = TRUE;                    /* no time-out: only the object ends it */
    r->never = TRUE;
    r->abs = FALSE;
    r->expiry = 0;
    r->period = 0;
}

VX_EXPORT void WINAPI vx_SetThreadpoolWait(PTP_WAIT w, HANDLE h, PFILETIME timeout)
{
    BOOL thr = FALSE;
    DWORD id = h ? permanent_signal(h, &thr) : 0;
    unsigned b;
    prec *r = find_locked(w, TRUE, &b);
    if (r) arm_wait(r, h, id, thr, timeout);
    SetThreadpoolWait(w, h, timeout);
    ReleaseSRWLockExclusive(&g_pb[b].lock);
}

VX_EXPORT BOOL WINAPI vx_SetThreadpoolWaitEx(PTP_WAIT w, HANDLE h, PFILETIME timeout, PVOID reserved)
{
    VX_TRACE("SetThreadpoolWaitEx");
    BOOL thr = FALSE;
    DWORD id = h ? permanent_signal(h, &thr) : 0;
    unsigned b;
    prec *r, old;
    BOOL was, cancelled = FALSE;
    r = find_locked(w, TRUE, &b);
    was = r && r->armed;
    if (r) { old = *r; arm_wait(r, h, id, thr, timeout); }
    SetThreadpoolWait(w, h, timeout);
    if (was && not_due_yet(&old) && still_waiting(&old)) cancelled = TRUE;
    ReleaseSRWLockExclusive(&g_pb[b].lock);
    return cancelled;
}

VX_EXPORT void WINAPI vx_CloseThreadpoolWait(PTP_WAIT w)
{
    forget(w);
    CloseThreadpoolWait(w);
}

VX_EXPORT void WINAPI vx_CloseThreadpoolCleanupGroupMembers(PTP_CLEANUP_GROUP group, BOOL cancel, PVOID ctx)
{
    unsigned b;
    CloseThreadpoolCleanupGroupMembers(group, cancel, ctx);
    if (!group) return;
    for (b = 0; b < NBUCK; b++) {
        prec **pp, *r;
        AcquireSRWLockExclusive(&g_pb[b].lock);
        for (pp = &g_pb[b].head; *pp; ) {
            if ((*pp)->group == group) { r = *pp; *pp = r->next; HeapFree(GetProcessHeap(), 0, r); }
            else pp = &(*pp)->next;
        }
        ReleaseSRWLockExclusive(&g_pb[b].lock);
    }
}

#endif

/* ---- QueryThreadpoolStackInformation / SetThreadpoolStackInformation
 * (Windows 7): the stack size of a pool's threads. Vista's pool makes its
 * threads with the program's own stack size (from its header) and cannot be
 * told another. So Query gives what was set, else the header's sizes, and
 * Set is kept for Query. A pool asked for larger stacks than the program's
 * own still runs its callbacks on the program's own: what Vista would have
 * given them in any case. */
typedef struct { SIZE_T StackReserve, StackCommit; } vx_tp_stack;
static SRWLOCK g_stack_lock = SRWLOCK_INIT;
static struct { PTP_POOL pool; vx_tp_stack st; } g_stacks[32];

static void image_stack(vx_tp_stack *st)
{
    BYTE *b = (BYTE *)GetModuleHandleW(NULL);
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(b + ((IMAGE_DOS_HEADER *)b)->e_lfanew);
    st->StackReserve = (SIZE_T)nt->OptionalHeader.SizeOfStackReserve;
    st->StackCommit = (SIZE_T)nt->OptionalHeader.SizeOfStackCommit;
}

VX_EXPORT BOOL WINAPI vx_QueryThreadpoolStackInformation(PTP_POOL pool, vx_tp_stack *info)
{
    int i;
    VX_TRACE("QueryThreadpoolStackInformation");
    if (!pool || !info) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    image_stack(info);
    AcquireSRWLockShared(&g_stack_lock);
    for (i = 0; i < (int)ARRAYSIZE(g_stacks); i++)
        if (g_stacks[i].pool == pool) { *info = g_stacks[i].st; break; }
    ReleaseSRWLockShared(&g_stack_lock);
    return TRUE;
}

VX_EXPORT BOOL WINAPI vx_SetThreadpoolStackInformation(PTP_POOL pool, vx_tp_stack *info)
{
    int i, slot = -1;
    VX_TRACE("SetThreadpoolStackInformation");
    if (!pool || !info || info->StackCommit > info->StackReserve) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    AcquireSRWLockExclusive(&g_stack_lock);
    for (i = 0; i < (int)ARRAYSIZE(g_stacks); i++) {
        if (g_stacks[i].pool == pool) { slot = i; break; }
        if (!g_stacks[i].pool && slot < 0) slot = i;
    }
    if (slot >= 0) { g_stacks[slot].pool = pool; g_stacks[slot].st = *info; }
    ReleaseSRWLockExclusive(&g_stack_lock);
    return TRUE;    /* (no slot left: Query gives the header's sizes, which is what the pool uses) */
}

/* A closed pool's address can be reused by the next one: forget its sizes.
 * (Windows 7 and later have their own Query/Set: nothing to forget there.) */
#if VX_OS < 601
VX_EXPORT void WINAPI vx_CloseThreadpool(PTP_POOL pool)
{
    int i;
    AcquireSRWLockExclusive(&g_stack_lock);
    for (i = 0; i < (int)ARRAYSIZE(g_stacks); i++)
        if (g_stacks[i].pool == pool) g_stacks[i].pool = NULL;
    ReleaseSRWLockExclusive(&g_stack_lock);
    CloseThreadpool(pool);
}
#endif
