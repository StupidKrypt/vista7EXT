/* ntvx - thread alerts and wait completion packets (Windows 8), for Vista and 7.
 *
 * Runtimes find these in ntdll by name and build their sleeping on them: Go's
 * timers, Zig's and Rust's parking. Their number is not limited on Windows, and a
 * runtime that is refused one ends the program (Go: "NtCreateWaitCompletionPacket
 * failed", one packet per thread), so everything here grows as needed. */
#include "../common/vx.h"
#include <winternl.h>

#if VX_OS < 602
#define ST_ALERTED            ((NTSTATUS)0x00000101L)
#define ST_TIMEOUT            ((NTSTATUS)0x00000102L)
#define ST_PENDING            ((NTSTATUS)0x00000103L)
#define ST_ACCESS_VIOLATION   ((NTSTATUS)0xC0000005L)
#define ST_INVALID_HANDLE     ((NTSTATUS)0xC0000008L)
#define ST_INVALID_CID        ((NTSTATUS)0xC000000BL)
#define ST_INVALID_PARAMETER  ((NTSTATUS)0xC000000DL)
#define ST_NO_MEMORY          ((NTSTATUS)0xC0000017L)
#define ST_ACCESS_DENIED      ((NTSTATUS)0xC0000022L)
#define ST_TYPE_MISMATCH      ((NTSTATUS)0xC0000024L)
#define ST_CANCELLED          ((NTSTATUS)0xC0000120L)

/* ---- NtWaitForAlertByThreadId / NtAlertThreadByThreadId --------------------------
 * One record per thread that waits or was alerted: a flag and a condition
 * variable. An alert that comes first is kept, as Windows keeps it. */
typedef struct alert {
    struct alert *next;
    DWORD tid;
    CONDITION_VARIABLE cv;
    BOOL signaled;
    LONG waiting;
} alert;

#define ALERT_BUCKETS 64
static struct { SRWLOCK lock; alert *head; } g_alerts[ALERT_BUCKETS];      /* zero = initialized */
#define BUCKET(tid) (&g_alerts[((tid) >> 2) % ALERT_BUCKETS])              /* (thread ids are multiples of 4) */

/* a thread of this process that still runs? */
static BOOL thread_lives(DWORD tid)
{
    HANDLE t = OpenThread(SYNCHRONIZE | THREAD_QUERY_INFORMATION, FALSE, tid);
    BOOL yes = t && GetProcessIdOfThread(t) == GetCurrentProcessId() && WaitForSingleObject(t, 0) == WAIT_TIMEOUT;
    if (t) CloseHandle(t);
    return yes;
}

/* the caller holds the bucket's lock */
static alert *find_alert(alert **head, DWORD tid)
{
    alert *a;
    for (a = *head; a && a->tid != tid; a = a->next) ;
    return a;
}

/* a new record; alerts that threads never fetched before they ended go first */
static alert *new_alert(alert **head, DWORD tid)
{
    alert **p, *a;
    for (p = head; (a = *p);) {
        if (!a->waiting && !thread_lives(a->tid)) { *p = a->next; HeapFree(GetProcessHeap(), 0, a); }
        else p = &a->next;
    }
    if (!(a = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*a)))) return NULL;
    a->tid = tid;
    InitializeConditionVariable(&a->cv);
    a->next = *head;
    *head = a;
    return a;
}

/* an ntdll timeout (100 ns; negative: from now, positive: a time) in milliseconds, rounded up */
static DWORD timeout_ms(LONGLONG t)
{
    ULONGLONG r, q = 0;
    int bit;
    if (t > 0) {
        FILETIME now;
        GetSystemTimeAsFileTime(&now);
        t -= ((LONGLONG)now.dwHighDateTime << 32) | now.dwLowDateTime;
        if (t <= 0) return 0;
    } else if (!t) return 0;
    else t = -t;
    if (t < 0 || t >= 42949672940000LL) return INFINITE - 1;
    r = (ULONGLONG)t + 9999;
    for (bit = 32; bit >= 0; bit--) {           /* r / 10000 (no 64-bit division on x86 here) */
        ULONGLONG d = 10000ULL << bit;
        if (r >= d) { r -= d; q |= 1ULL << bit; }
    }
    return (DWORD)q;
}

VX_EXPORT NTSTATUS NTAPI vx_NtWaitForAlertByThreadId(const void *addr, const LARGE_INTEGER *timeout)
{
    DWORD tid = GetCurrentThreadId(), err = GetLastError(), start = GetTickCount(), ms, left, gone;
    NTSTATUS st = ST_ALERTED;
    alert *a, **p;
    VX_TRACE("NtWaitForAlertByThreadId");
    left = ms = timeout ? timeout_ms(timeout->QuadPart) : INFINITE;
    AcquireSRWLockExclusive(&BUCKET(tid)->lock);
    a = find_alert(&BUCKET(tid)->head, tid);
    if (!a && !(a = new_alert(&BUCKET(tid)->head, tid))) {
        ReleaseSRWLockExclusive(&BUCKET(tid)->lock);
        SetLastError(err);
        return ST_NO_MEMORY;
    }
    a->waiting = 1;
    while (!a->signaled) {
        SleepConditionVariableSRW(&a->cv, &BUCKET(tid)->lock, left, 0);
        if (a->signaled) break;
        if (ms == INFINITE) continue;
        gone = GetTickCount() - start;
        if (gone >= ms) { st = ST_TIMEOUT; break; }
        left = ms - gone;
    }
    for (p = &BUCKET(tid)->head; *p != a; p = &(*p)->next) ;
    *p = a->next;
    ReleaseSRWLockExclusive(&BUCKET(tid)->lock);
    HeapFree(GetProcessHeap(), 0, a);
    SetLastError(err);
    return st;
}

VX_EXPORT NTSTATUS NTAPI vx_NtAlertThreadByThreadId(HANDLE id)
{
    DWORD tid = (DWORD)(ULONG_PTR)id, err = GetLastError();
    NTSTATUS st = 0;
    alert *a;
    VX_TRACE("NtAlertThreadByThreadId");
    AcquireSRWLockExclusive(&BUCKET(tid)->lock);
    a = find_alert(&BUCKET(tid)->head, tid);
    if (!a) {
        if (!thread_lives(tid)) st = ST_INVALID_CID;
        else if (!(a = new_alert(&BUCKET(tid)->head, tid))) st = ST_NO_MEMORY;
    }
    if (a) {
        a->signaled = TRUE;
        WakeConditionVariable(&a->cv);
    }
    ReleaseSRWLockExclusive(&BUCKET(tid)->lock);
    SetLastError(err);
    return st;
}

/* ---- wait completion packets -------------------------------------------------
 * "When this object is signaled, put this packet into that completion port": a
 * registered wait of the thread pool whose callback calls NtSetIoCompletion.
 *
 * The packet's handle must be a real one (programs close it with CloseHandle): it is
 * a semaphore whose highest count is the packet's number, which finds the record and
 * tells a later object with the same handle value apart. Records whose handle was
 * closed are thrown away when new packets are made, and never fire.
 *
 * What cannot be done is to take a packet back out of the port. While it may still
 * lie there, NtCancelWaitCompletionPacket says STATUS_PENDING ("the packet cannot be
 * immediately reused"), also when asked to remove it. */
typedef struct packet {
    struct packet *next;
    LONG id;
    HANDLE handle, wait, port;
    HANDLE own_port, own_target;    /* the packet's own handles while it is armed: the program may close the ones it gave */
    PVOID key, apc;
    NTSTATUS status;
    ULONG_PTR info;
    enum { IDLE, ARMED, QUEUED } state;
} packet;

static packet *g_packets;
static SRWLOCK g_plock = SRWLOCK_INIT;
static LONG g_pcount, g_pclean = 64, g_pid;

typedef NTSTATUS (NTAPI *set_io_t)(HANDLE, PVOID, PVOID, NTSTATUS, ULONG_PTR);
typedef NTSTATUS (NTAPI *query_t)(HANDLE, ULONG, PVOID, ULONG, PULONG);

static NTSTATUS post(HANDLE port, PVOID key, PVOID apc, NTSTATUS st, ULONG_PTR info)
{
    static set_io_t f;
    if (!f) f = (set_io_t)(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtSetIoCompletion");
    return f(port, key, apc, st, info);
}

/* the packet number behind a handle; 0: no packet */
static NTSTATUS packet_id(HANDLE h, LONG *id)
{
    static query_t f;
    LONG v[2];                                  /* SEMAPHORE_BASIC_INFORMATION: count, highest */
    NTSTATUS st;
    if (!f) f = (query_t)(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQuerySemaphore");
    st = f(h, 0, v, sizeof(v), NULL);
    *id = st < 0 ? 0 : v[1];
    return st;
}

static NTSTATUS find_packet(HANDLE h, packet **out)
{
    LONG id;
    packet *p;
    NTSTATUS st = packet_id(h, &id);
    if (st < 0) return st;
    for (p = g_packets; p && p->id != id; p = p->next) ;
    *out = p;
    return p ? 0 : ST_TYPE_MISMATCH;
}

static HANDLE own_handle(HANDLE h)      /* NULL: not allowed; the program's is used then */
{
    HANDLE c;
    return DuplicateHandle(GetCurrentProcess(), h, GetCurrentProcess(), &c, 0, FALSE, DUPLICATE_SAME_ACCESS) ? c : NULL;
}
static void drop_handle(HANDLE *h) { if (*h) CloseHandle(*h); *h = NULL; }

static BOOL is_empty(HANDLE port)
{
    static query_t f;
    LONG depth = 1;
    if (!f) f = (query_t)(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryIoCompletion");
    return f(port, 0, &depth, sizeof(depth), NULL) >= 0 && !depth;
}

/* Posts with the lock held: who fetches the packet may use it again at once, and
 * must then find it QUEUED. */
static void CALLBACK packet_fires(PVOID param, BOOLEAN timed_out)
{
    packet *p = param;
    LONG id;
    AcquireSRWLockExclusive(&g_plock);
    if (p->state == ARMED) {
        packet_id(p->handle, &id);
        if (id == p->id) post(p->own_port ? p->own_port : p->port, p->key, p->apc, p->status, p->info);
        drop_handle(&p->own_port);              /* (a port ends with its last handle) */
        p->state = QUEUED;
    }
    ReleaseSRWLockExclusive(&g_plock);
}

/* takes the records of closed handles off the list; the caller frees them without the lock */
static packet *closed_packets(void)
{
    packet **pp = &g_packets, *p, *gone = NULL;
    LONG id;
    while ((p = *pp)) {
        packet_id(p->handle, &id);
        if (id == p->id) { pp = &p->next; continue; }
        *pp = p->next;
        if (p->state == ARMED) p->state = IDLE;
        p->next = gone;
        gone = p;
        g_pcount--;
    }
    return gone;
}

VX_EXPORT NTSTATUS NTAPI vx_NtCreateWaitCompletionPacket(PHANDLE out, ACCESS_MASK access, POBJECT_ATTRIBUTES oa)
{
    packet *p, *gone = NULL;
    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, oa && (oa->Attributes & 2 /* OBJ_INHERIT */) };
    DWORD err = GetLastError();
    VX_TRACE("NtCreateWaitCompletionPacket");
    if (!out) return ST_ACCESS_VIOLATION;
    if (!(p = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*p)))) return ST_NO_MEMORY;
    do p->id = InterlockedIncrement(&g_pid) & 0x7FFFFFFF; while (p->id < 0x1000);
    /* (starts at 0x1000, above the highest counts programs give their own semaphores) */
    if (!(p->handle = CreateSemaphoreW(&sa, 0, p->id, NULL))) {
        HeapFree(GetProcessHeap(), 0, p);
        SetLastError(err);
        return ST_NO_MEMORY;
    }
    AcquireSRWLockExclusive(&g_plock);
    if (g_pcount >= g_pclean) { gone = closed_packets(); g_pclean = g_pcount * 2 < 64 ? 64 : g_pcount * 2; }
    p->next = g_packets;
    g_packets = p;
    g_pcount++;
    ReleaseSRWLockExclusive(&g_plock);
    *out = p->handle;
    while ((p = gone)) {
        gone = p->next;
        if (p->wait) UnregisterWaitEx(p->wait, INVALID_HANDLE_VALUE);
        drop_handle(&p->own_target);
        drop_handle(&p->own_port);
        HeapFree(GetProcessHeap(), 0, p);
    }
    SetLastError(err);
    return 0;
}

VX_EXPORT NTSTATUS NTAPI vx_NtAssociateWaitCompletionPacket(HANDLE h, HANDLE port, HANDLE target, PVOID key, PVOID apc,
                                                            NTSTATUS status, ULONG_PTR info, PBOOLEAN already)
{
    packet *p;
    DWORD err = GetLastError(), r = WAIT_FAILED;
    NTSTATUS st;
    VX_TRACE("NtAssociateWaitCompletionPacket");
    AcquireSRWLockExclusive(&g_plock);
    if ((st = find_packet(h, &p)) >= 0 && p->state == ARMED) st = ST_INVALID_PARAMETER;
    if (st >= 0) {
        if (p->wait) UnregisterWaitEx(p->wait, NULL);       /* (it has fired: nothing to wait for) */
        p->wait = NULL;
        drop_handle(&p->own_target);
        p->state = IDLE;
        r = WaitForSingleObject(target, 0);
        if (r == WAIT_FAILED) st = GetLastError() == ERROR_ACCESS_DENIED ? ST_ACCESS_DENIED : ST_INVALID_HANDLE;
        else if (r != WAIT_TIMEOUT) st = post(port, key, apc, status, info);
        else if (p->own_target = own_handle(target), p->own_port = own_handle(port),
                 !RegisterWaitForSingleObject(&p->wait, p->own_target ? p->own_target : target, packet_fires, p, INFINITE,
                                              WT_EXECUTEINWAITTHREAD | WT_EXECUTEONLYONCE)) {
            p->wait = NULL;
            drop_handle(&p->own_target);
            drop_handle(&p->own_port);
            st = ST_NO_MEMORY;
        }
    }
    if (st >= 0) {
        p->port = port;
        p->key = key;
        p->apc = apc;
        p->status = status;
        p->info = info;
        p->state = r == WAIT_TIMEOUT ? ARMED : QUEUED;
        if (already) *already = r != WAIT_TIMEOUT;
    }
    ReleaseSRWLockExclusive(&g_plock);
    SetLastError(err);
    return st;
}

VX_EXPORT NTSTATUS NTAPI vx_NtCancelWaitCompletionPacket(HANDLE h, BOOLEAN remove)
{
    packet *p;
    HANDLE wait = NULL, target = NULL;
    DWORD err = GetLastError();
    NTSTATUS st;
    VX_TRACE("NtCancelWaitCompletionPacket");
    AcquireSRWLockExclusive(&g_plock);
    if ((st = find_packet(h, &p)) >= 0) {
        if (p->state == QUEUED && is_empty(p->port)) p->state = IDLE;      /* fetched meanwhile */
        switch (p->state) {
        case ARMED:                             /* packet_fires, if it runs already, finds it idle */
            p->state = IDLE;
            wait = p->wait;
            p->wait = NULL;
            target = p->own_target;
            p->own_target = NULL;
            drop_handle(&p->own_port);
            break;
        case IDLE: st = ST_CANCELLED; break;    /* completed, or never associated */
        default: st = ST_PENDING;
        }
    }
    ReleaseSRWLockExclusive(&g_plock);
    /* A callback that has begun still reads the record; waiting for it keeps the next
     * association from being taken for this one. */
    if (wait) UnregisterWaitEx(wait, INVALID_HANDLE_VALUE);
    drop_handle(&target);
    SetLastError(err);
    return st;
}
#endif
