/* rtwqvx.dll - rtworkq.dll for Windows Vista, 7 and 8 (8.1 has one).
 *
 * Windows 8.1 moved the work queues of Media Foundation into a DLL of their own, the
 * Real-Time Work Queue API, and left mfplat.dll's functions as another name for them
 * ("Real-Time Work Queue API", Microsoft Learn). Here it is the other way round: the
 * queues are mfplat.dll's own, so a queue made through one works with the other. The
 * interfaces are the same ones under two names, with the same numbers (IRtwqAsyncResult
 * is IMFAsyncResult: rtworkq.h, mfobjects.h), and so are the queues' identifiers.
 * What Vista's and 7's mfplat.dll lacks of it is in mfpvx.dll.
 *
 * Left out: RtwqSetDeadline, RtwqSetDeadline2, RtwqCancelDeadline (Windows 10's scheduler
 * for real-time threads). */
#include "../common/vx.h"
#include <objbase.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mferror.h>

/* rtworkq.h's names (Wine's header is for C++ only). The interfaces are Media Foundation's
 * under other names; this one is not in mfidl.h */
typedef IMFAsyncResult IRtwqAsyncResult;
typedef IMFAsyncCallback IRtwqAsyncCallback;
typedef MFASYNC_WORKQUEUE_TYPE RTWQ_WORKQUEUE_TYPE;
typedef UINT64 RTWQWORKITEM_KEY;
typedef void (WINAPI *RTWQPERIODICCALLBACK)(IUnknown *);
typedef struct IRtwqPlatformEvents IRtwqPlatformEvents;
typedef struct {
    HRESULT (WINAPI *QueryInterface)(IRtwqPlatformEvents *, REFIID, void **);
    ULONG (WINAPI *AddRef)(IRtwqPlatformEvents *);
    ULONG (WINAPI *Release)(IRtwqPlatformEvents *);
    HRESULT (WINAPI *InitializationComplete)(IRtwqPlatformEvents *);
    HRESULT (WINAPI *ShutdownStart)(IRtwqPlatformEvents *);
    HRESULT (WINAPI *ShutdownComplete)(IRtwqPlatformEvents *);
} IRtwqPlatformEventsVtbl;
struct IRtwqPlatformEvents { IRtwqPlatformEventsVtbl *lpVtbl; };

static FARPROC mfp(const char *name)
{
    extern IMAGE_DOS_HEADER __ImageBase;
    static HMODULE volatile mod;
    HMODULE m = mod;
    if (!m) {                                       /* mfpvx.dll beside this file, never another of that name */
        WCHAR p[MAX_PATH + 16];
        DWORD n = GetModuleFileNameW((HMODULE)&__ImageBase, p, MAX_PATH);
        if (!n || n >= MAX_PATH) return NULL;
        while (n && p[n - 1] != '\\') n--;
        vx_wcscpyn(p + n, L"mfpvx.dll", 16);
        mod = m = LoadLibraryExW(p, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
    }
    return m ? GetProcAddress(m, name) : NULL;
}
/* calls mfplat's function; an edition of Windows without Media Foundation ("N") has none */
#define PASS(name, params, args) do { \
    static HRESULT (WINAPI * volatile f_) params; \
    VX_TRACE("Rtwq -> " #name); \
    if (!f_ && !(f_ = (HRESULT (WINAPI *) params)(void *)mfp(#name))) return E_NOTIMPL; \
    return f_ args; } while (0)

#define RES(r) ((IMFAsyncResult *)(r))
#define CB(c) ((IMFAsyncCallback *)(c))

VX_EXPORT HRESULT WINAPI vx_RtwqCreateAsyncResult(IUnknown *object, IRtwqAsyncCallback *callback, IUnknown *state, IRtwqAsyncResult **result)
{ PASS(MFCreateAsyncResult, (IUnknown *, IMFAsyncCallback *, IUnknown *, IMFAsyncResult **), (object, CB(callback), state, (IMFAsyncResult **)result)); }
VX_EXPORT HRESULT WINAPI vx_RtwqInvokeCallback(IRtwqAsyncResult *result) { PASS(MFInvokeCallback, (IMFAsyncResult *), (RES(result))); }
VX_EXPORT HRESULT WINAPI vx_RtwqLockPlatform(void) { PASS(MFLockPlatform, (void), ()); }
VX_EXPORT HRESULT WINAPI vx_RtwqUnlockPlatform(void) { PASS(MFUnlockPlatform, (void), ()); }
VX_EXPORT HRESULT WINAPI vx_RtwqAllocateWorkQueue(RTWQ_WORKQUEUE_TYPE type, DWORD *queue)
{ PASS(MFAllocateWorkQueueEx, (MFASYNC_WORKQUEUE_TYPE, DWORD *), ((MFASYNC_WORKQUEUE_TYPE)type, queue)); }
VX_EXPORT HRESULT WINAPI vx_RtwqAllocateSerialWorkQueue(DWORD target, DWORD *queue) { PASS(MFAllocateSerialWorkQueue, (DWORD, DWORD *), (target, queue)); }
VX_EXPORT HRESULT WINAPI vx_RtwqLockWorkQueue(DWORD queue) { PASS(MFLockWorkQueue, (DWORD), (queue)); }
VX_EXPORT HRESULT WINAPI vx_RtwqUnlockWorkQueue(DWORD queue) { PASS(MFUnlockWorkQueue, (DWORD), (queue)); }
VX_EXPORT HRESULT WINAPI vx_RtwqLockSharedWorkQueue(const WCHAR *cls, LONG priority, DWORD *task, DWORD *queue)
{ PASS(MFLockSharedWorkQueue, (PCWSTR, LONG, DWORD *, DWORD *), (cls, priority, task, queue)); }
VX_EXPORT HRESULT WINAPI vx_RtwqPutWorkItem(DWORD queue, LONG priority, IRtwqAsyncResult *result)
{ PASS(MFPutWorkItemEx2, (DWORD, LONG, IMFAsyncResult *), (queue, priority, RES(result))); }
VX_EXPORT HRESULT WINAPI vx_RtwqPutWaitingWorkItem(HANDLE event, LONG priority, IRtwqAsyncResult *result, RTWQWORKITEM_KEY *key)
{ PASS(MFPutWaitingWorkItem, (HANDLE, LONG, IMFAsyncResult *, MFWORKITEM_KEY *), (event, priority, RES(result), key)); }
VX_EXPORT HRESULT WINAPI vx_RtwqScheduleWorkItem(IRtwqAsyncResult *result, INT64 timeout, RTWQWORKITEM_KEY *key)
{ PASS(MFScheduleWorkItemEx, (IMFAsyncResult *, INT64, MFWORKITEM_KEY *), (RES(result), timeout, key)); }
VX_EXPORT HRESULT WINAPI vx_RtwqCancelWorkItem(RTWQWORKITEM_KEY key) { PASS(MFCancelWorkItem, (MFWORKITEM_KEY), (key)); }
VX_EXPORT HRESULT WINAPI vx_RtwqAddPeriodicCallback(RTWQPERIODICCALLBACK cb, IUnknown *context, DWORD *key)
{ PASS(MFAddPeriodicCallback, (MFPERIODICCALLBACK, IUnknown *, DWORD *), ((MFPERIODICCALLBACK)cb, context, key)); }
VX_EXPORT HRESULT WINAPI vx_RtwqRemovePeriodicCallback(DWORD key) { PASS(MFRemovePeriodicCallback, (DWORD), (key)); }
VX_EXPORT HRESULT WINAPI vx_RtwqBeginRegisterWorkQueueWithMMCSS(DWORD queue, const WCHAR *cls, DWORD task, LONG priority, IRtwqAsyncCallback *done, IUnknown *state)
{ PASS(MFBeginRegisterWorkQueueWithMMCSSEx, (DWORD, PCWSTR, DWORD, LONG, IMFAsyncCallback *, IUnknown *), (queue, cls, task, priority, CB(done), state)); }
VX_EXPORT HRESULT WINAPI vx_RtwqEndRegisterWorkQueueWithMMCSS(IRtwqAsyncResult *result, DWORD *task)
{ PASS(MFEndRegisterWorkQueueWithMMCSS, (IMFAsyncResult *, DWORD *), (RES(result), task)); }
VX_EXPORT HRESULT WINAPI vx_RtwqBeginUnregisterWorkQueueWithMMCSS(DWORD queue, IRtwqAsyncCallback *done, IUnknown *state)
{ PASS(MFBeginUnregisterWorkQueueWithMMCSS, (DWORD, IMFAsyncCallback *, IUnknown *), (queue, CB(done), state)); }
VX_EXPORT HRESULT WINAPI vx_RtwqEndUnregisterWorkQueueWithMMCSS(IRtwqAsyncResult *result) { PASS(MFEndUnregisterWorkQueueWithMMCSS, (IMFAsyncResult *), (RES(result))); }
VX_EXPORT HRESULT WINAPI vx_RtwqGetWorkQueueMMCSSClass(DWORD queue, WCHAR *cls, DWORD *len) { PASS(MFGetWorkQueueMMCSSClass, (DWORD, LPWSTR, DWORD *), (queue, cls, len)); }
VX_EXPORT HRESULT WINAPI vx_RtwqGetWorkQueueMMCSSTaskId(DWORD queue, DWORD *task) { PASS(MFGetWorkQueueMMCSSTaskId, (DWORD, DWORD *), (queue, task)); }
VX_EXPORT HRESULT WINAPI vx_RtwqGetWorkQueueMMCSSPriority(DWORD queue, LONG *priority) { PASS(MFGetWorkQueueMMCSSPriority, (DWORD, LONG *), (queue, priority)); }
VX_EXPORT HRESULT WINAPI vx_RtwqRegisterPlatformWithMMCSS(const WCHAR *cls, DWORD *task, LONG priority) { PASS(MFRegisterPlatformWithMMCSS, (PCWSTR, DWORD *, LONG), (cls, task, priority)); }
VX_EXPORT HRESULT WINAPI vx_RtwqUnregisterPlatformFromMMCSS(void) { PASS(MFUnregisterPlatformFromMMCSS, (void), ()); }

/* Tells the queue that its items may take long, so that it does not start further threads
 * for them. mfplat's queues decide that themselves: nothing to do but to know the queue. */
VX_EXPORT HRESULT WINAPI vx_RtwqSetLongRunning(DWORD queue, BOOL on)
{
    HRESULT hr;
    if (!(queue & 0xFFFF0000)) return queue ? S_OK : E_INVALIDARG;
    if (SUCCEEDED(hr = vx_RtwqLockWorkQueue(queue))) vx_RtwqUnlockWorkQueue(queue);
    return hr;
}

/* ---- start and end, and who wants to know ---------------------------------- */
#define NEVENTS 16
static SRWLOCK g_lock = SRWLOCK_INIT;
static IRtwqPlatformEvents *g_events[NEVENTS];
static LONG g_started;

/* tells everybody registered, outside the lock: they may register or go meanwhile */
static void tell(int what)
{
    IRtwqPlatformEvents *e[NEVENTS];
    int i, n = 0;
    AcquireSRWLockShared(&g_lock);
    for (i = 0; i < NEVENTS; i++) if (g_events[i]) { e[n] = g_events[i]; e[n]->lpVtbl->AddRef(e[n]); n++; }
    ReleaseSRWLockShared(&g_lock);
    for (i = 0; i < n; i++) {
        if (what == 0) e[i]->lpVtbl->InitializationComplete(e[i]);
        else if (what == 1) e[i]->lpVtbl->ShutdownStart(e[i]);
        else e[i]->lpVtbl->ShutdownComplete(e[i]);
        e[i]->lpVtbl->Release(e[i]);
    }
}

static HRESULT mf_start(void) { PASS(MFStartup, (ULONG, DWORD), (0x20070, MFSTARTUP_LITE)); }
static HRESULT mf_end(void) { PASS(MFShutdown, (void), ()); }

VX_EXPORT HRESULT WINAPI vx_RtwqStartup(void)
{
    HRESULT hr = mf_start();
    if (FAILED(hr)) return hr;
    if (InterlockedIncrement(&g_started) == 1) tell(0);
    return hr;
}

VX_EXPORT HRESULT WINAPI vx_RtwqShutdown(void)
{
    LONG n;
    HRESULT hr;
    do {                                            /* never below 0: the others' MFStartup is not ours to end */
        if (!(n = g_started)) return S_OK;
    } while (InterlockedCompareExchange(&g_started, n - 1, n) != n);
    if (n == 1) tell(1);
    hr = mf_end();
    if (n == 1) tell(2);
    return hr;
}

VX_EXPORT HRESULT WINAPI vx_RtwqRegisterPlatformEvents(IRtwqPlatformEvents *events)
{
    int i;
    HRESULT hr = E_OUTOFMEMORY;
    VX_TRACE("RtwqRegisterPlatformEvents");
    if (!events) return E_POINTER;
    AcquireSRWLockExclusive(&g_lock);
    for (i = 0; i < NEVENTS && g_events[i]; i++) ;
    if (i < NEVENTS) { g_events[i] = events; events->lpVtbl->AddRef(events); hr = S_OK; }
    ReleaseSRWLockExclusive(&g_lock);
    return hr;
}

VX_EXPORT HRESULT WINAPI vx_RtwqUnregisterPlatformEvents(IRtwqPlatformEvents *events)
{
    int i;
    if (!events) return E_POINTER;
    AcquireSRWLockExclusive(&g_lock);
    for (i = 0; i < NEVENTS && g_events[i] != events; i++) ;
    if (i < NEVENTS) g_events[i] = NULL;
    ReleaseSRWLockExclusive(&g_lock);
    if (i == NEVENTS) return MF_E_NOT_FOUND;
    events->lpVtbl->Release(events);
    return S_OK;
}

/* ---- files whose finished I/O comes to a queue ------------------------------
 * RtwqJoinWorkQueue: the program starts overlapped I/O on the file with the OVERLAPPED
 * that lies in an async result (RTWQASYNCRESULT, rtworkq.h); when it is done the result
 * gets its status and size and goes on the queue. One thread takes the finished ones
 * from a completion port. A file cannot leave a port before Windows 8.1: after
 * RtwqUnjoinWorkQueue its I/O still comes here, and ends here. */
typedef struct { DWORD queue; volatile LONG on; } joined;
static HANDLE g_port;

static DWORD CALLBACK port_thread(PVOID unused)
{
    DWORD n;
    ULONG_PTR key;
    OVERLAPPED *ov;
    for (;;) {
        BOOL ok = GetQueuedCompletionStatus(g_port, &n, &key, &ov, INFINITE);
        joined *j = (joined *)key;
        MFASYNCRESULT *r;
        if (!ov) { if (!ok) break; continue; }
        if (!j || !j->on) continue;
        r = CONTAINING_RECORD(ov, MFASYNCRESULT, overlapped);
        r->hrStatusResult = ok ? S_OK : HRESULT_FROM_WIN32(GetLastError());
        r->dwBytesTransferred = n;
        vx_RtwqPutWorkItem(j->queue, 0, (IRtwqAsyncResult *)r);
    }
    return 0;
}

VX_EXPORT HRESULT WINAPI vx_RtwqJoinWorkQueue(DWORD queue, HANDLE file, HANDLE *out)
{
    joined *j;
    HANDLE t;
    HRESULT hr = S_OK;
    VX_TRACE("RtwqJoinWorkQueue");
    if (!out) return E_POINTER;
    *out = NULL;
    if (!file || file == INVALID_HANDLE_VALUE) return E_INVALIDARG;
    if (FAILED(hr = vx_RtwqSetLongRunning(queue, FALSE))) return hr;           /* is there such a queue? */
    AcquireSRWLockExclusive(&g_lock);
    if (!g_port && (g_port = CreateIoCompletionPort(INVALID_HANDLE_VALUE, NULL, 0, 1))) {
        if ((t = CreateThread(NULL, 0x10000, port_thread, NULL, STACK_SIZE_PARAM_IS_A_RESERVATION, NULL))) CloseHandle(t);
        else { hr = HRESULT_FROM_WIN32(GetLastError()); CloseHandle(g_port); g_port = NULL; }
    } else if (!g_port) hr = HRESULT_FROM_WIN32(GetLastError());
    ReleaseSRWLockExclusive(&g_lock);
    if (FAILED(hr)) return hr;
    if (!(j = HeapAlloc(GetProcessHeap(), 0, sizeof(*j)))) return E_OUTOFMEMORY;       /* stays: I/O may come at any time */
    j->queue = queue;
    j->on = 1;
    if (!CreateIoCompletionPort(file, g_port, (ULONG_PTR)j, 0)) {
        hr = HRESULT_FROM_WIN32(GetLastError());
        HeapFree(GetProcessHeap(), 0, j);
        return hr;
    }
    *out = j;
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_RtwqUnjoinWorkQueue(DWORD queue, HANDLE cookie)
{
    joined *j = cookie;
    if (!j || j->queue != queue || !InterlockedExchange(&j->on, 0)) return E_INVALIDARG;
    return S_OK;
}
