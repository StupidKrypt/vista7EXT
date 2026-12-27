/* ntdll: thread alerts, wait completion packets */
#include "bp.h"
WINBASEAPI BOOL WINAPI GetProcessHandleCount(HANDLE, PDWORD);
#define nt L"ntdll.dll"
typedef NTSTATUS (NTAPI *wait_t)(const void *, const LARGE_INTEGER *);
typedef NTSTATUS (NTAPI *wake_t)(HANDLE);
static wait_t p_wait;
static wake_t p_wake;

static DWORD WINAPI sleeper(LPVOID n) { NTSTATUS st = p_wait(n, NULL); InterlockedDecrement((LONG *)n); return st; }
/* a status without its sign, to compare on x64 */
#define ST(call) ((DWORD)(call))

static void t_alerts(void)
{
    FN(nt, NtWaitForAlertByThreadId, NTSTATUS, (const void *, const LARGE_INTEGER *));
    FN(nt, NtAlertThreadByThreadId, NTSTATUS, (HANDLE));
    enum { N = 400 };                           /* (more than the 256 the first version had) */
    static HANDLE th[N];
    static DWORD id[N];
    LARGE_INTEGER t;
    LONG left = N;
    DWORD i, t0, code, bad = 0;
    HANDLE me = (HANDLE)(ULONG_PTR)GetCurrentThreadId();
    if (!pNtWaitForAlertByThreadId || !pNtAlertThreadByThreadId) return;
    p_wait = pNtWaitForAlertByThreadId; p_wake = pNtAlertThreadByThreadId;
    t.QuadPart = -500000;
    t0 = GetTickCount();
    EQ(p_wait(NULL, &t), 0x102);
    OK(GetTickCount() - t0 >= 30);
    EQ(p_wake(me), 0); EQ(p_wake(me), 0);       /* two alerts are one */
    EQ(p_wait(NULL, NULL), 0x101);
    t.QuadPart = 0;
    EQ(p_wait(NULL, &t), 0x102);
    SetLastError(1234); p_wake(me); p_wait(NULL, &t); EQ(GetLastError(), 1234);
    for (i = 0; i < N; i++) th[i] = CreateThread(NULL, 65536, sleeper, &left, STACK_SIZE_PARAM_IS_A_RESERVATION, &id[i]);
    Sleep(200);
    EQ(left, N);
    for (i = 0; i < N; i++) if (p_wake((HANDLE)(ULONG_PTR)id[i])) bad++;
    for (i = 0; i < N; i++) { if (WaitForSingleObject(th[i], 5000)) bad++; GetExitCodeThread(th[i], &code); if (code != 0x101) bad++; }
    EQ(bad, 0); EQ(left, 0);
    for (i = 0; i < N; i++) CloseHandle(th[i]);
    EQ(ST(p_wake((HANDLE)3)), 0xC000000B);
}

typedef struct { ULONG_PTR status, info; } iosb;
static void t_packets(void)
{
    FN(nt, NtCreateWaitCompletionPacket, NTSTATUS, (PHANDLE, ACCESS_MASK, PVOID));
    FN(nt, NtAssociateWaitCompletionPacket, NTSTATUS, (HANDLE, HANDLE, HANDLE, PVOID, PVOID, NTSTATUS, ULONG_PTR, PBOOLEAN));
    FN(nt, NtCancelWaitCompletionPacket, NTSTATUS, (HANDLE, BOOLEAN));
    enum { N = 600 };
    static HANDLE many[N];
    HANDLE p, port = CreateIoCompletionPort(INVALID_HANDLE_VALUE, NULL, 0, 1), ev = CreateEventW(NULL, FALSE, FALSE, NULL), p2, sem;
    HANDLE timer = CreateWaitableTimerW(NULL, FALSE, NULL);
    DWORD n, i, bad = 0;
    ULONG_PTR key;
    OVERLAPPED *ov;
    BOOLEAN sig;
    if (!pNtCreateWaitCompletionPacket || !pNtAssociateWaitCompletionPacket || !pNtCancelWaitCompletionPacket) return;
    EQ(pNtCreateWaitCompletionPacket(&p, GENERIC_ALL, NULL), 0);
    EQ(ST(pNtCancelWaitCompletionPacket(p, TRUE)), 0xC0000120);             /* never associated */
    sig = 9;
    EQ(pNtAssociateWaitCompletionPacket(p, port, ev, (PVOID)11, (PVOID)22, 0, 33, &sig), 0); EQ(sig, FALSE);
    OK(pNtAssociateWaitCompletionPacket(p, port, ev, (PVOID)11, (PVOID)22, 0, 33, &sig) < 0);     /* in use */
    OK(!GetQueuedCompletionStatus(port, &n, &key, &ov, 30));
    SetEvent(ev);
    OK(GetQueuedCompletionStatus(port, &n, &key, &ov, 3000)); EQ(n, 33); EQ(key, 11); EQ(ov, 22);
    EQ(WaitForSingleObject(ev, 0), WAIT_TIMEOUT);                       /* the wait took it */
    EQ(ST(pNtCancelWaitCompletionPacket(p, TRUE)), 0xC0000120);             /* completed */
    EQ(pNtAssociateWaitCompletionPacket(p, port, ev, (PVOID)12, NULL, 0, 0, NULL), 0);
    EQ(pNtCancelWaitCompletionPacket(p, FALSE), 0);
    /* (Wine's own UnregisterWaitEx returns before its thread has let go of the event, which now and then swallows the
     * next signal: 2 of 20000. Windows 7 and 8: 0 of 200000 and more, out/probe/cancelwait.c) */
    if (GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version")) Sleep(50);
    SetEvent(ev);
    OK(!GetQueuedCompletionStatus(port, &n, &key, &ov, 50));            /* cancelled: nothing comes */
    EQ(pNtAssociateWaitCompletionPacket(p, port, ev, (PVOID)13, NULL, 0, 0, &sig), 0); EQ(sig, TRUE);
    EQ(pNtCancelWaitCompletionPacket(p, FALSE), 0x103);                 /* lies in the port */
    OK(GetQueuedCompletionStatus(port, &n, &key, &ov, 1000)); EQ(key, 13);
    /* again and again at once, as an event loop does */
    for (i = 0; i < 2000; i++) {
        LARGE_INTEGER due;
        due.QuadPart = -1;
        if (pNtAssociateWaitCompletionPacket(p, port, timer, (PVOID)(ULONG_PTR)(100 + i), NULL, 0, 0, NULL)) bad++;
        SetWaitableTimer(timer, &due, 0, NULL, NULL, FALSE);
        if (!GetQueuedCompletionStatus(port, &n, &key, &ov, 3000) || key != 100 + i) bad++;
    }
    EQ(bad, 0);
    /* closed while it waits: never comes */
    EQ(pNtAssociateWaitCompletionPacket(p, port, ev, (PVOID)14, NULL, 0, 0, NULL), 0);
    CloseHandle(p);
    SetEvent(ev);
    OK(!GetQueuedCompletionStatus(port, &n, &key, &ov, 50));
    /* the program closes the event and the port's handle it gave, and their numbers come back for something else: the packet
     * holds the objects themselves */
    {
        HANDLE ev1 = CreateEventW(NULL, FALSE, FALSE, NULL), ev2, port1, other[64];
        DuplicateHandle(GetCurrentProcess(), ev1, GetCurrentProcess(), &ev2, 0, FALSE, DUPLICATE_SAME_ACCESS);
        DuplicateHandle(GetCurrentProcess(), port, GetCurrentProcess(), &port1, 0, FALSE, DUPLICATE_SAME_ACCESS);
        EQ(pNtCreateWaitCompletionPacket(&p, GENERIC_ALL, NULL), 0);
        EQ(pNtAssociateWaitCompletionPacket(p, port1, ev1, (PVOID)15, NULL, 0, 0, NULL), 0);
        CloseHandle(ev1); CloseHandle(port1);
        for (i = 0; i < 64; i++) other[i] = CreateEventW(NULL, FALSE, FALSE, NULL);
        SetEvent(ev2);
        key = 0;
        OK(GetQueuedCompletionStatus(port, &n, &key, &ov, 3000)); EQ(key, 15);
        for (i = 0; i < 64; i++) CloseHandle(other[i]);
        CloseHandle(p); CloseHandle(ev2);
    }
    {   /* and gives them back: no handle more after many of each kind */
        DWORD h0 = 0, h1 = 0;
        EQ(pNtCreateWaitCompletionPacket(&p, GENERIC_ALL, NULL), 0);
        for (i = 0; i < 300; i++) {
            if (i == 100) { Sleep(100); GetProcessHandleCount(GetCurrentProcess(), &h0); }
            if (pNtAssociateWaitCompletionPacket(p, port, ev, (PVOID)16, NULL, 0, 0, NULL)) bad++;
            if (i & 1) { pNtCancelWaitCompletionPacket(p, FALSE); if (GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version")) Sleep(5); }   /* (as above) */
            else { SetEvent(ev); GetQueuedCompletionStatus(port, &n, &key, &ov, 3000); }
        }
        Sleep(100); GetProcessHandleCount(GetCurrentProcess(), &h1);
        EQ(bad, 0); OK(h1 < h0 + 20);
        CloseHandle(p);
    }
    /* many, and what is no packet */
    for (i = 0; i < N; i++) if (pNtCreateWaitCompletionPacket(&many[i], GENERIC_ALL, NULL)) bad++;
    EQ(bad, 0);
    for (i = 0; i < N; i++) CloseHandle(many[i]);
    for (i = 0; i < N; i++) { if (pNtCreateWaitCompletionPacket(&p2, GENERIC_ALL, NULL)) bad++; CloseHandle(p2); }
    EQ(bad, 0);
    sem = CreateSemaphoreW(NULL, 0, 5, NULL);
    EQ(ST(pNtCancelWaitCompletionPacket(sem, FALSE)), 0xC0000024);
    EQ(ST(pNtCancelWaitCompletionPacket(ev, FALSE)), 0xC0000024);
    EQ(ST(pNtCancelWaitCompletionPacket(NULL, FALSE)), 0xC0000008);
    CloseHandle(sem); CloseHandle(ev); CloseHandle(timer); CloseHandle(port);
}

void t_nt(void)
{
    t_alerts();
    t_packets();
}
