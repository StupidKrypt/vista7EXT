/* DLLs and functions of Windows 8.1 to 11: atlthunk, I/O rings, rtworkq, mdmregistration,
 * wldp, rometadata, and mfplat's of Windows 8. */
#include "bp.h"
#include <objbase.h>

/* ---- atlthunk: a window procedure whose first parameter is the program's ------ */
static LRESULT CALLBACK thunk_proc(HWND first, UINT msg, WPARAM w, LPARAM l) { return (LRESULT)((ULONG_PTR)first + msg + w * 100 + l * 10000); }
static PVOID (WINAPI *t_alloc)(void);
static void (WINAPI *t_init)(PVOID, void *, SIZE_T);
static WNDPROC (WINAPI *t_code)(PVOID);
static void (WINAPI *t_free)(PVOID);
static volatile LONG t_bad;
static DWORD CALLBACK thunk_thread(PVOID seed)
{
    PVOID d[40];
    int i, n;
    for (n = 0; n < 50; n++) {
        for (i = 0; i < 40; i++) if ((d[i] = t_alloc())) t_init(d[i], thunk_proc, (SIZE_T)seed + i);
        for (i = 0; i < 40; i++) if (!d[i] || t_code(d[i])(0, 1, 2, 3) != (LRESULT)((ULONG_PTR)seed + i + 30201)) InterlockedIncrement(&t_bad);
        for (i = 0; i < 40; i++) t_free(d[i]);
    }
    return 0;
}

void t_thunk(void)
{
#define atl L"atlthunk.dll"
    FN(atl, AtlThunk_AllocateData, PVOID, (void));
    FN(atl, AtlThunk_InitData, void, (PVOID, void *, SIZE_T));
    FN(atl, AtlThunk_DataToCode, WNDPROC, (PVOID));
    FN(atl, AtlThunk_FreeData, void, (PVOID));
    static PVOID many[1000];
    MEMORY_BASIC_INFORMATION mi;
    HANDLE th[4];
    int i, j, bad = 0;
    if (!pAtlThunk_AllocateData || !pAtlThunk_InitData || !pAtlThunk_DataToCode || !pAtlThunk_FreeData) return;
    t_alloc = pAtlThunk_AllocateData; t_init = pAtlThunk_InitData; t_code = pAtlThunk_DataToCode; t_free = pAtlThunk_FreeData;
    /* more than fit in one page, each with its own parameter */
    for (i = 0; i < 1000; i++) { many[i] = t_alloc(); if (many[i]) t_init(many[i], thunk_proc, 0x10000 + i); else bad++; }
    EQ(bad, 0);
    if (bad) return;
    for (i = 0; i < 1000; i++) if (t_code(many[i])(0, 5, 6, 7) != 0x10000 + i + 70605) bad++;
    EQ(bad, 0);
    for (i = 1; i < 1000; i++) for (j = 0; j < i; j += 97) if (t_code(many[i]) == t_code(many[j])) bad++;
    EQ(bad, 0);
    /* code that can run cannot be written (DEP, and nobody's way in) */
    OK(VirtualQuery((void *)t_code(many[0]), &mi, sizeof(mi)));
    OK(mi.Protect == PAGE_EXECUTE_READ || mi.Protect == PAGE_EXECUTE);
#ifdef _WIN64
    t_init(many[3], thunk_proc, 0x123456789ABC0000);                    /* the whole width of a pointer */
    EQ(t_code(many[3])(0, 1, 0, 0), 0x123456789ABC0001);
#endif
    for (i = 0; i < 1000; i++) t_free(many[i]);
    for (i = 0; i < 4; i++) th[i] = CreateThread(NULL, 0, thunk_thread, (PVOID)(ULONG_PTR)(0x100000 * (i + 1)), 0, NULL);
    EQ(WaitForMultipleObjects(4, th, TRUE, 30000), 0);
    for (i = 0; i < 4; i++) CloseHandle(th[i]);
    EQ(t_bad, 0);
}

/* ---- I/O rings ------------------------------------------------------------------ */
typedef struct { INT kind; union { HANDLE h; UINT32 index; } u; } f_ref;
typedef struct { INT kind; union { PVOID p; struct { UINT32 index, offset; } r; } u; } b_ref;
typedef struct { INT req, adv; } r_flags;
typedef struct { UINT_PTR user; HRESULT hr; ULONG_PTR info; } r_cqe;
typedef struct { INT ver; UINT32 sq, cq; INT features; } r_caps;
typedef struct { INT ver; r_flags f; UINT32 sq, cq; } r_info;
typedef struct { PVOID p; UINT32 n; } r_buf;
static f_ref raw_f(HANDLE h) { f_ref r; vx_memset(&r, 0, sizeof(r)); r.u.h = h; return r; }
static f_ref reg_f(UINT32 i) { f_ref r; vx_memset(&r, 0, sizeof(r)); r.kind = 1; r.u.index = i; return r; }
static b_ref raw_b(PVOID p) { b_ref r; vx_memset(&r, 0, sizeof(r)); r.u.p = p; return r; }
static b_ref reg_b(UINT32 i, UINT32 at) { b_ref r; vx_memset(&r, 0, sizeof(r)); r.kind = 1; r.u.r.index = i; r.u.r.offset = at; return r; }

void t_ring(void)
{
    FN(k32, QueryIoRingCapabilities, HRESULT, (r_caps *));
    FN(k32, IsIoRingOpSupported, HRESULT, (PVOID, INT));
    FN(k32, CreateIoRing, HRESULT, (INT, r_flags, UINT32, UINT32, PVOID *));
    FN(k32, GetIoRingInfo, HRESULT, (PVOID, r_info *));
    FN(k32, SubmitIoRing, HRESULT, (PVOID, UINT32, UINT32, UINT32 *));
    FN(k32, CloseIoRing, HRESULT, (PVOID));
    FN(k32, PopIoRingCompletion, HRESULT, (PVOID, r_cqe *));
    FN(k32, SetIoRingCompletionEvent, HRESULT, (PVOID, HANDLE));
    FN(k32, BuildIoRingCancelRequest, HRESULT, (PVOID, f_ref, UINT_PTR, UINT_PTR));
    FN(k32, BuildIoRingReadFile, HRESULT, (PVOID, f_ref, b_ref, UINT32, UINT64, UINT_PTR, INT));
    FN(k32, BuildIoRingRegisterFileHandles, HRESULT, (PVOID, UINT32, const HANDLE *, UINT_PTR));
    FN(k32, BuildIoRingRegisterBuffers, HRESULT, (PVOID, UINT32, const r_buf *, UINT_PTR));
    static BYTE want[70000], got[70000];
    static DWORD seen[64];
    WCHAR path[MAX_PATH], name[80];
    HANDLE f, fo, ev, files[2], pr, pw;
    PVOID ring = NULL, ring2;
    r_flags none = { 0, 0 }, needs = { 0x100, 0 };
    r_caps caps;
    r_info info;
    r_cqe c;
    r_buf bufs[2];
    UINT32 n;
    DWORD i, k, bad = 0;
    if (!pCreateIoRing || !pBuildIoRingReadFile || !pSubmitIoRing || !pPopIoRingCompletion || !pCloseIoRing) return;

    for (i = 0; i < sizeof(want); i++) want[i] = (BYTE)(i * 7 + (i >> 8));
    vx_wcscpyn(path, bp_tmp, MAX_PATH); vx_wcscatn(path, L"ring.bin", MAX_PATH);
    f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    WriteFile(f, want, sizeof(want), &k, NULL); CloseHandle(f);
    f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    fo = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL);
    OK(f != INVALID_HANDLE_VALUE && fo != INVALID_HANDLE_VALUE);

    vx_memset(&caps, 0, sizeof(caps));
    EQ(pQueryIoRingCapabilities(&caps), S_OK);
    OK(caps.ver >= 1 && caps.sq >= 64 && caps.cq >= caps.sq);
    if (bp_vx) { EQ(caps.features & 1, 1); }                            /* it says that it is an emulation */

    OK(FAILED(pCreateIoRing(1, none, caps.sq * 2, 0, &ring)));
    OK(FAILED(pCreateIoRing(9999, none, 8, 16, &ring)));
    OK(FAILED(pCreateIoRing(1, needs, 8, 16, &ring)));
    EQ(pCreateIoRing(1, none, 9, 0, &ring), S_OK);
    if (!ring) return;
    EQ(pGetIoRingInfo(ring, &info), S_OK);
    EQ(info.sq, 16); EQ(info.cq, 32); EQ(info.ver, 1);
    EQ(pIsIoRingOpSupported(ring, 1), S_OK);
    EQ(pIsIoRingOpSupported(ring, 77), S_FALSE);
    EQ(pPopIoRingCompletion(ring, &c), S_FALSE);

    ev = CreateEventW(NULL, FALSE, FALSE, NULL);
    EQ(pSetIoRingCompletionEvent(ring, ev), S_OK);

    /* reads at several places, from a file opened either way: nothing happens before SubmitIoRing */
    for (i = 0; i < 10; i++) EQ(pBuildIoRingReadFile(ring, raw_f(i & 1 ? f : fo), raw_b(got + i * 7000), 7000, i * 7000, 100 + i, 0), S_OK);
    Sleep(30);
    EQ(pPopIoRingCompletion(ring, &c), S_FALSE);
    n = 99;
    EQ(pSubmitIoRing(ring, 10, 10000, &n), S_OK); EQ(n, 10);
    EQ(WaitForSingleObject(ev, 0), 0);
    for (i = 0; i < 10; i++) {
        EQ(pPopIoRingCompletion(ring, &c), S_OK);
        if (c.hr || c.info != 7000 || c.user < 100 || c.user > 109 || seen[c.user - 100]++) bad++;
    }
    EQ(bad, 0);
    EQ(pPopIoRingCompletion(ring, &c), S_FALSE);
    for (i = 0; i < sizeof(want); i++) if (got[i] != want[i]) bad++;
    EQ(bad, 0);

    /* the last bytes, and past them */
    EQ(pBuildIoRingReadFile(ring, raw_f(f), raw_b(got), 1000, sizeof(want) - 10, 1, 0), S_OK);
    EQ(pSubmitIoRing(ring, 1, 10000, &n), S_OK);
    EQ(pPopIoRingCompletion(ring, &c), S_OK); EQ(c.hr, S_OK); EQ(c.info, 10);
    EQ(pBuildIoRingReadFile(ring, raw_f(fo), raw_b(got), 1000, sizeof(want) + 10, 2, 0), S_OK);
    EQ(pSubmitIoRing(ring, 1, 10000, &n), S_OK);
    EQ(pPopIoRingCompletion(ring, &c), S_OK); EQ(c.hr, HRESULT_FROM_WIN32(ERROR_HANDLE_EOF)); EQ(c.user, 2);

    /* registered files and buffers, used in the same submission */
    vx_memset(got, 0, sizeof(got));
    files[0] = f; files[1] = fo;
    bufs[0].p = got; bufs[0].n = 100; bufs[1].p = got + 1000; bufs[1].n = 100;
    EQ(pBuildIoRingRegisterFileHandles(ring, 2, files, 10), S_OK);
    EQ(pBuildIoRingRegisterBuffers(ring, 2, bufs, 11), S_OK);
    EQ(pBuildIoRingReadFile(ring, reg_f(1), reg_b(1, 20), 80, 5000, 12, 0), S_OK);
    EQ(pBuildIoRingReadFile(ring, reg_f(0), reg_b(0, 50), 51, 5000, 13, 0), S_OK);        /* one byte too many */
    EQ(pBuildIoRingReadFile(ring, reg_f(2), reg_b(0, 0), 10, 5000, 14, 0), S_OK);         /* no such file */
    EQ(pSubmitIoRing(ring, 5, 10000, &n), S_OK);
    for (i = 0; i < 5; i++) {
        EQ(pPopIoRingCompletion(ring, &c), S_OK);
        if (c.user == 13 || c.user == 14) OK(FAILED(c.hr)); else EQ(c.hr, S_OK);
        if (c.user == 12) EQ(c.info, 80);
    }
    OK(got[1019] == 0 && got[1020] == want[5000] && got[1099] == want[5079] && got[50] == 0 && got[0] == 0);

    /* a full queue; more waited for than there is */
    for (i = 0; i < 16; i++) EQ(pBuildIoRingReadFile(ring, raw_f(f), raw_b(got + i * 16), 16, i * 16, i, i == 7 ? 1 : 0), S_OK);
    EQ(pBuildIoRingReadFile(ring, raw_f(f), raw_b(got), 16, 0, 16, 0), (HRESULT)0x80460002);      /* IORING_E_SUBMISSION_QUEUE_FULL */
    EQ(pSubmitIoRing(ring, 16, 10000, &n), S_OK); EQ(n, 16);
    for (i = 0; i < 256; i++) if (got[i] != want[i]) bad++;
    EQ(bad, 0);
    for (i = 0; i < 16; i++) EQ(pPopIoRingCompletion(ring, &c), S_OK);

    /* cancelling a read of a pipe nobody writes to; one that is not there */
    wsprintfW(name, L"\\\\.\\pipe\\bpring%u", GetCurrentProcessId());
    pr = CreateNamedPipeW(name, PIPE_ACCESS_INBOUND | FILE_FLAG_OVERLAPPED, 0, 1, 4096, 4096, 0, NULL);
    pw = CreateFileW(name, GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    OK(pw != INVALID_HANDLE_VALUE);
    EQ(pBuildIoRingReadFile(ring, raw_f(pr), raw_b(got), 16, 0, 500, 0), S_OK);
    OK(FAILED(pSubmitIoRing(ring, 1, 100, &n))); EQ(n, 1);                                       /* no answer in time */
    EQ(pBuildIoRingCancelRequest(ring, raw_f(pr), 500, 501), S_OK);
    EQ(pSubmitIoRing(ring, 2, 10000, &n), S_OK);
    for (i = 0; i < 2; i++) {
        EQ(pPopIoRingCompletion(ring, &c), S_OK);
        if (c.user == 500) EQ(c.hr, HRESULT_FROM_WIN32(ERROR_OPERATION_ABORTED)); else { EQ(c.user, 501); EQ(c.hr, S_OK); }
    }
    EQ(pBuildIoRingCancelRequest(ring, raw_f(pr), 12345, 502), S_OK);
    EQ(pSubmitIoRing(ring, 1, 10000, &n), S_OK);
    EQ(pPopIoRingCompletion(ring, &c), S_OK); EQ(c.hr, HRESULT_FROM_WIN32(ERROR_NOT_FOUND));

    /* closing with a read under way: it ends in its own time */
    EQ(pBuildIoRingReadFile(ring, raw_f(pr), raw_b(got), 16, 0, 600, 0), S_OK);
    EQ(pSubmitIoRing(ring, 0, 0, &n), S_OK);
    EQ(pCloseIoRing(ring), S_OK);
    OK(FAILED(pCloseIoRing(NULL)));
    got[0] = 0;
    WriteFile(pw, "x", 1, &k, NULL);
    for (i = 0; i < 100 && !got[0]; i++) Sleep(20);
    EQ(got[0], 'x');
    CloseHandle(pw); CloseHandle(pr);

    /* many rings, made and closed */
    for (i = 0; i < 20; i++) {
        if (pCreateIoRing(1, none, 4, 8, &ring2) != S_OK) { bad++; continue; }
        pBuildIoRingReadFile(ring2, raw_f(f), raw_b(got), 16, 0, 1, 0);
        if (i & 1) pSubmitIoRing(ring2, 1, 5000, &n);
        if (pCloseIoRing(ring2) != S_OK) bad++;
    }
    EQ(bad, 0);
    CloseHandle(f); CloseHandle(fo); CloseHandle(ev);
    DeleteFileW(path);
}

/* ---- rtworkq ----------------------------------------------------------------------- */
typedef struct unk unk;
typedef struct {
    HRESULT (WINAPI *QueryInterface)(unk *, REFIID, void **); ULONG (WINAPI *AddRef)(unk *); ULONG (WINAPI *Release)(unk *);
    /* IRtwqAsyncResult */
    HRESULT (WINAPI *GetState)(unk *, unk **); HRESULT (WINAPI *GetStatus)(unk *); HRESULT (WINAPI *SetStatus)(unk *, HRESULT);
    HRESULT (WINAPI *GetObject_)(unk *, unk **); unk *(WINAPI *GetStateNoAddRef)(unk *);
} unk_vtbl;
struct unk { const unk_vtbl *v; };
typedef struct { unk base; OVERLAPPED ov; PVOID cb; HRESULT hr; DWORD n; HANDLE ev; } rtwq_result;       /* RTWQASYNCRESULT */

typedef struct { const void *v; LONG refs; volatile LONG calls; HANDLE ev; DWORD queue; DWORD thread; HRESULT hr; DWORD n; volatile LONG in, most; } callback;
static HRESULT WINAPI c_qi(callback *c, REFIID iid, void **out)
{
    static const GUID a = { 0xa27003cf, 0x2354, 0x4f2a, { 0x8d, 0x6a, 0xab, 0x7c, 0xff, 0x15, 0x43, 0x7e } }, u = { 0, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };
    if (!IsEqualGUID(iid, &a) && !IsEqualGUID(iid, &u)) { *out = NULL; return E_NOINTERFACE; }
    *out = c; c->refs++; return S_OK;
}
static ULONG WINAPI c_addref(callback *c) { return InterlockedIncrement(&c->refs); }
static ULONG WINAPI c_release(callback *c) { return InterlockedDecrement(&c->refs); }
static HRESULT WINAPI c_params(callback *c, DWORD *flags, DWORD *queue) { if (!c->queue) return E_NOTIMPL; *flags = 0; *queue = c->queue; return S_OK; }
static HRESULT WINAPI c_invoke(callback *c, unk *r)
{
    LONG now = InterlockedIncrement(&c->in);
    if (now > c->most) c->most = now;
    c->thread = GetCurrentThreadId();
    c->hr = r->v->GetStatus(r);
    c->n = ((rtwq_result *)r)->n;
    if (c->queue == 0xFFFF) Sleep(5);
    InterlockedDecrement(&c->in);
    InterlockedIncrement(&c->calls);
    SetEvent(c->ev);
    return S_OK;
}
static const void *c_vtbl[] = { c_qi, c_addref, c_release, c_params, c_invoke };

typedef struct { const void *v; LONG refs; int init, start, done; } events;
static HRESULT WINAPI e_qi(events *e, REFIID iid, void **out) { *out = e; e->refs++; return S_OK; }
static ULONG WINAPI e_addref(events *e) { return InterlockedIncrement(&e->refs); }
static ULONG WINAPI e_release(events *e) { return InterlockedDecrement(&e->refs); }
static HRESULT WINAPI e_init(events *e) { e->init++; return S_OK; }
static HRESULT WINAPI e_start(events *e) { e->start++; return S_OK; }
static HRESULT WINAPI e_done(events *e) { e->done++; return S_OK; }
static const void *e_vtbl[] = { e_qi, e_addref, e_release, e_init, e_start, e_done };

static volatile LONG g_ticks;
static void WINAPI tick(IUnknown *u) { InterlockedIncrement(&g_ticks); }

void t_rtwq(void)
{
#define rtw L"rtworkq.dll"
    FN(rtw, RtwqStartup, HRESULT, (void));
    FN(rtw, RtwqShutdown, HRESULT, (void));
    FN(rtw, RtwqLockPlatform, HRESULT, (void));
    FN(rtw, RtwqUnlockPlatform, HRESULT, (void));
    FN(rtw, RtwqCreateAsyncResult, HRESULT, (PVOID, callback *, PVOID, unk **));
    FN(rtw, RtwqInvokeCallback, HRESULT, (unk *));
    FN(rtw, RtwqAllocateWorkQueue, HRESULT, (INT, DWORD *));
    FN(rtw, RtwqAllocateSerialWorkQueue, HRESULT, (DWORD, DWORD *));
    FN(rtw, RtwqLockWorkQueue, HRESULT, (DWORD));
    FN(rtw, RtwqUnlockWorkQueue, HRESULT, (DWORD));
    FN(rtw, RtwqLockSharedWorkQueue, HRESULT, (PCWSTR, LONG, DWORD *, DWORD *));
    FN(rtw, RtwqPutWorkItem, HRESULT, (DWORD, LONG, unk *));
    FN(rtw, RtwqPutWaitingWorkItem, HRESULT, (HANDLE, LONG, unk *, UINT64 *));
    FN(rtw, RtwqScheduleWorkItem, HRESULT, (unk *, INT64, UINT64 *));
    FN(rtw, RtwqCancelWorkItem, HRESULT, (UINT64));
    FN(rtw, RtwqAddPeriodicCallback, HRESULT, (void (WINAPI *)(IUnknown *), IUnknown *, DWORD *));
    FN(rtw, RtwqRemovePeriodicCallback, HRESULT, (DWORD));
    FN(rtw, RtwqSetLongRunning, HRESULT, (DWORD, BOOL));
    FN(rtw, RtwqGetWorkQueueMMCSSClass, HRESULT, (DWORD, PWSTR, DWORD *));
    FN(rtw, RtwqGetWorkQueueMMCSSTaskId, HRESULT, (DWORD, DWORD *));
    FN(rtw, RtwqGetWorkQueueMMCSSPriority, HRESULT, (DWORD, LONG *));
    FN(rtw, RtwqRegisterPlatformWithMMCSS, HRESULT, (PCWSTR, DWORD *, LONG));
    FN(rtw, RtwqUnregisterPlatformFromMMCSS, HRESULT, (void));
    FN(rtw, RtwqRegisterPlatformEvents, HRESULT, (events *));
    FN(rtw, RtwqUnregisterPlatformEvents, HRESULT, (events *));
    FN(rtw, RtwqJoinWorkQueue, HRESULT, (DWORD, HANDLE, HANDLE *));
    FN(rtw, RtwqUnjoinWorkQueue, HRESULT, (DWORD, HANDLE));
    FN(rtw, RtwqBeginRegisterWorkQueueWithMMCSS, HRESULT, (DWORD, PCWSTR, DWORD, LONG, callback *, PVOID));
    FN(rtw, RtwqEndRegisterWorkQueueWithMMCSS, HRESULT, (unk *, DWORD *));
    FN(rtw, RtwqBeginUnregisterWorkQueueWithMMCSS, HRESULT, (DWORD, callback *, PVOID));
    FN(rtw, RtwqEndUnregisterWorkQueueWithMMCSS, HRESULT, (unk *));
    static callback c = { c_vtbl, 1 }, s = { c_vtbl, 1 };
    static events e = { e_vtbl, 1 };
    unk *r = NULL;
    UINT64 key = 0;
    DWORD q = 0, q2 = 0, q3 = 0, task = 0, k, t0;
    LONG prio = 99;
    HANDLE ev, f, cookie = NULL, never;
    WCHAR path[MAX_PATH], cls[64];
    int i;
    if (!pRtwqStartup || !pRtwqPutWorkItem || !pRtwqCreateAsyncResult || (!bp_vx && !bp_wine)) return;        /* (8.1's own wants another order of things) */
    s.ev = CreateEventW(NULL, FALSE, FALSE, NULL);
    c.ev = CreateEventW(NULL, FALSE, FALSE, NULL);
    EQ(pRtwqRegisterPlatformEvents(&e), S_OK);
    EQ(pRtwqStartup(), S_OK);
    EQ(e.init, 1);
    EQ(pRtwqLockPlatform(), S_OK);
    EQ(pRtwqUnlockPlatform(), S_OK);

    /* an item on the standard queue runs on another thread */
    EQ(pRtwqCreateAsyncResult(NULL, &c, NULL, &r), S_OK);
    if (!r) return;
    EQ(pRtwqPutWorkItem(1, 0, r), S_OK);
    EQ(WaitForSingleObject(c.ev, 5000), 0); EQ(c.calls, 1);
    OK(c.thread != GetCurrentThreadId());
    EQ(pRtwqInvokeCallback(r), S_OK);
    EQ(WaitForSingleObject(c.ev, 5000), 0); EQ(c.calls, 2);

    /* queues of its own; a serial one runs one item at a time */
    EQ(pRtwqAllocateWorkQueue(2, &q), S_OK); OK(q != 0);                                    /* RTWQ_MULTITHREADED_WORKQUEUE */
    EQ(pRtwqLockWorkQueue(q), S_OK); EQ(pRtwqUnlockWorkQueue(q), S_OK);
    EQ(pRtwqSetLongRunning(q, TRUE), S_OK);
    OK(FAILED(pRtwqSetLongRunning(0x7ABC0000, TRUE)));
    EQ(pRtwqAllocateSerialWorkQueue(q, &q2), S_OK); OK(q2 && q2 != q);
    s.queue = 0xFFFF;                                                                       /* slow */
    { unk *r2 = NULL; pRtwqCreateAsyncResult(NULL, &s, NULL, &r2);
      for (i = 0; i < 20; i++) EQ(pRtwqPutWorkItem(q2, 0, r2), S_OK);
      for (t0 = GetTickCount(); s.calls < 20 && GetTickCount() - t0 < 10000; ) Sleep(5);
      EQ(s.calls, 20); EQ(s.most, 1);
      r2->v->Release(r2); }
    EQ(pRtwqUnlockWorkQueue(q2), S_OK);

    /* after a time; when an event is set; cancelled */
    ResetEvent(c.ev); c.calls = 0; t0 = GetTickCount();
    EQ(pRtwqScheduleWorkItem(r, -100, &key), S_OK);
    EQ(WaitForSingleObject(c.ev, 5000), 0); OK(GetTickCount() - t0 >= 80);
    EQ(pRtwqScheduleWorkItem(r, -20000, &key), S_OK);
    EQ(pRtwqCancelWorkItem(key), S_OK);
    Sleep(50); ResetEvent(c.ev); c.calls = 0;
    ev = CreateEventW(NULL, FALSE, FALSE, NULL);
    r->v->SetStatus(r, S_OK);
    EQ(pRtwqPutWaitingWorkItem(ev, 0, r, &key), S_OK);
    EQ(WaitForSingleObject(c.ev, 100), WAIT_TIMEOUT);
    SetEvent(ev);
    EQ(WaitForSingleObject(c.ev, 5000), 0); EQ(c.calls, 1); EQ(c.hr, S_OK);
    EQ(pRtwqAddPeriodicCallback(tick, NULL, &k), S_OK);
    for (t0 = GetTickCount(); g_ticks < 3 && GetTickCount() - t0 < 5000; ) Sleep(5);
    OK(g_ticks >= 3);
    EQ(pRtwqRemovePeriodicCallback(k), S_OK);

    /* a file whose reads come to the queue */
    vx_wcscpyn(path, bp_tmp, MAX_PATH); vx_wcscatn(path, L"join.bin", MAX_PATH);
    f = CreateFileW(path, GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_FLAG_OVERLAPPED | FILE_FLAG_DELETE_ON_CLOSE, NULL);
    never = CreateEventW(NULL, TRUE, FALSE, NULL);
    EQ(pRtwqJoinWorkQueue(q, f, &cookie), S_OK);
    { rtwq_result *a = NULL;
      EQ(pRtwqCreateAsyncResult(NULL, &c, NULL, (unk **)&a), S_OK);
      vx_memset(&a->ov, 0, sizeof(a->ov));
      c.calls = 0; ResetEvent(c.ev);
      if (!WriteFile(f, "0123456789", 10, NULL, &a->ov)) EQ(GetLastError(), ERROR_IO_PENDING);
      EQ(WaitForSingleObject(c.ev, 5000), 0); EQ(c.calls, 1); EQ(c.hr, S_OK); EQ(c.n, 10);
      a->base.v->Release(&a->base); }
    EQ(pRtwqUnjoinWorkQueue(q, cookie), S_OK);
    OK(FAILED(pRtwqJoinWorkQueue(q, NULL, &cookie)));
    CloseHandle(f); CloseHandle(never);

    /* MMCSS: the class a queue is in */
    if (!bp_wine) {
        EQ(pRtwqLockSharedWorkQueue(L"Audio", 0, &task, &q3), S_OK);
        k = 64; cls[0] = 0;
        EQ(pRtwqGetWorkQueueMMCSSClass(q3, cls, &k), S_OK); OK(!vx_wcsicmp(cls, L"Audio"));
        k = 0;
        EQ(pRtwqGetWorkQueueMMCSSTaskId(q3, &k), S_OK); EQ(k, task); OK(task != 0);
        EQ(pRtwqGetWorkQueueMMCSSPriority(q3, &prio), S_OK); EQ(prio, 0);
        { DWORD q4 = 0, task2 = task; EQ(pRtwqLockSharedWorkQueue(L"Audio", 0, &task2, &q4), S_OK); EQ(q4, q3); pRtwqUnlockWorkQueue(q4); }
        EQ(pRtwqUnlockWorkQueue(q3), S_OK);
        OK(FAILED(pRtwqLockSharedWorkQueue(L"No such class", 0, &task, &q3)));
        task = 0;
        EQ(pRtwqRegisterPlatformWithMMCSS(L"Playback", &task, 0), S_OK); OK(task != 0);
        k = 64; cls[0] = 0;
        EQ(pRtwqGetWorkQueueMMCSSClass(1, cls, &k), S_OK); OK(!vx_wcsicmp(cls, L"Playback"));
        EQ(pRtwqUnregisterPlatformFromMMCSS(), S_OK);
        k = 64; cls[0] = 'x'; pRtwqGetWorkQueueMMCSSClass(1, cls, &k); INFO(L"  class after leaving: %s\r\n", cls);        /* (Vista and 7 keep the last one) */
    }
    EQ(pRtwqUnlockWorkQueue(q), S_OK);
    r->v->Release(r);
    EQ(pRtwqShutdown(), S_OK);
    EQ(e.start, 1); EQ(e.done, 1);
    EQ(pRtwqUnregisterPlatformEvents(&e), S_OK); EQ(e.refs, 1);
}

/* ---- management, lockdown policy, metadata -------------------------------------------- */
void t_policy(void)
{
    FN(L"mdmregistration.dll", IsDeviceRegisteredWithManagement, HRESULT, (BOOL *, DWORD, PWSTR));
    FN(L"mdmregistration.dll", IsManagementRegistrationAllowed, HRESULT, (BOOL *));
#define wld L"wldp.dll"
    FN(wld, WldpGetLockdownPolicy, HRESULT, (PVOID, DWORD *, DWORD));
    FN(wld, WldpIsClassInApprovedList, HRESULT, (REFCLSID, PVOID, BOOL *, DWORD));
    FN(wld, WldpQueryWindowsLockdownMode, HRESULT, (INT *));
    FN(wld, WldpIsDynamicCodePolicyEnabled, HRESULT, (BOOL *));
    FN(wld, WldpQueryDynamicCodeTrust, HRESULT, (HANDLE, PVOID, ULONG));
    FN(wld, WldpCanExecuteBuffer, HRESULT, (REFGUID, DWORD, const BYTE *, ULONG, PCWSTR, INT *));
    static const GUID any = { 1, 2, 3, { 4 } };
    WCHAR upn[64] = L"x";
    BOOL b = 7;
    DWORD state = 7;
    INT mode = 7;
    struct { DWORD rev; INT id; PCWSTR src; HANDLE h; } host = { 1, 4, L"bptest", NULL };    /* WLDP_HOST_ID_WSH */
    if (pIsDeviceRegisteredWithManagement) {
        EQ(pIsDeviceRegisteredWithManagement(&b, 64, upn), S_OK); EQ(b, FALSE); EQ(upn[0], 0);
        b = 7;
        EQ(pIsDeviceRegisteredWithManagement(&b, 0, NULL), S_OK); EQ(b, FALSE);
        OK(FAILED(pIsDeviceRegisteredWithManagement(NULL, 0, NULL)));
    }
    if (pIsManagementRegistrationAllowed && bp_vx) { b = 7; EQ(pIsManagementRegistrationAllowed(&b), S_OK); EQ(b, FALSE); }
    if (pWldpGetLockdownPolicy) {
        EQ(pWldpGetLockdownPolicy(NULL, &state, 0), 0x10000000); INFO(L"  lockdown policy 0x%x\r\n", state); EQ(state & 0x7FFFFFFF, 0);
        state = 7;
        EQ(pWldpGetLockdownPolicy(&host, &state, 0), S_OK); INFO(L"  lockdown policy of a script host 0x%x\r\n", state); EQ(state & 0x7FFFFFFF, 0);
    }
    if (pWldpIsClassInApprovedList) { b = 7; EQ(pWldpIsClassInApprovedList(&any, &host, &b, 0), S_OK); EQ(!!b, TRUE); }
    if (pWldpQueryWindowsLockdownMode) { EQ(pWldpQueryWindowsLockdownMode(&mode), S_OK); EQ(mode, 0); }
    if (pWldpIsDynamicCodePolicyEnabled) { b = 7; EQ(pWldpIsDynamicCodePolicyEnabled(&b), S_OK); EQ(b, FALSE); }
    if (pWldpQueryDynamicCodeTrust) { OK(FAILED(pWldpQueryDynamicCodeTrust(NULL, NULL, 0))); EQ(pWldpQueryDynamicCodeTrust(NULL, &b, 4), S_OK); }
    if (pWldpCanExecuteBuffer) { mode = 7; EQ(pWldpCanExecuteBuffer(&any, 0, (BYTE *)"abc", 3, L"t", &mode), S_OK); EQ(mode, 1); }
    if (!bp_wine) {
        /* IMetaDataDispenser(Ex): the reader of .NET */
        static const GUID clsid = { 0xe5cb7a31, 0x7512, 0x11d2, { 0x89, 0xce, 0, 0x80, 0xc7, 0x92, 0xe5, 0xd8 } },
                          iid = { 0x809c652e, 0x7396, 0x11d2, { 0x97, 0x71, 0, 0xa0, 0xc9, 0xb4, 0xd5, 0x0c } };
        FN(L"rometadata.dll", MetaDataGetDispenser, HRESULT, (REFGUID, REFGUID, PVOID *));
        unk *d = NULL;
        if (pMetaDataGetDispenser) {
            EQ(pMetaDataGetDispenser(&clsid, &iid, (PVOID *)&d), S_OK);
            if (d) d->v->Release(d);
            d = (unk *)1;
            OK(FAILED(pMetaDataGetDispenser(&any, &iid, (PVOID *)&d)));
        }
    }
}

/* ---- Windows 8's mfplat ---------------------------------------------------------------- */
#include <mfapi.h>
#include <mfidl.h>
#include <mferror.h>
static HRESULT WINAPI tr_invoke(callback *c, unk *r) { InterlockedIncrement(&c->calls); return S_OK; }
static const void *tr_vtbl[] = { c_qi, c_addref, c_release, c_params, tr_invoke };

void t_mf8(void)
{
#define mfp L"mfplat.dll"
    FN(mfp, MFCreate2DMediaBuffer, HRESULT, (DWORD, DWORD, DWORD, BOOL, IMFMediaBuffer **));
    FN(mfp, MFCreateMediaBufferFromMediaType, HRESULT, (IMFMediaType *, LONGLONG, DWORD, DWORD, IMFMediaBuffer **));
    FN(mfp, MFMapDX9FormatToDXGIFormat, DWORD, (DWORD));
    FN(mfp, MFMapDXGIFormatToDX9Format, DWORD, (DWORD));
    FN(mfp, MFCreateTrackedSample, HRESULT, (IMFTrackedSample **));
    FN(mfp, MFCreateStreamOnMFByteStream, HRESULT, (IMFByteStream *, IStream **));
    HRESULT (WINAPI *start)(ULONG, DWORD) = (void *)GetProcAddress(LoadLibraryW(mfp), "MFStartup");
    HRESULT (WINAPI *mkfile)(INT, INT, INT, LPCWSTR, IMFByteStream **) = (void *)GetProcAddress(LoadLibraryW(mfp), "MFCreateFile");
    HRESULT (WINAPI *mktype)(IMFMediaType **) = (void *)GetProcAddress(LoadLibraryW(mfp), "MFCreateMediaType");
    static const GUID i2d2 = { 0x33ae5ea6, 0x4316, 0x436f, { 0x8d, 0xdd, 0xd7, 0x3d, 0x22, 0xf8, 0x29, 0xec } },
                      isample = { 0xc40a00f2, 0xb93a, 0x4d80, { 0xae, 0x8c, 0x5a, 0x1c, 0x63, 0x4f, 0x58, 0xe4 } },
                      major = { 0x48eba18e, 0xf8c9, 0x4687, { 0xbf, 0x11, 0x0a, 0x74, 0xc9, 0xf9, 0x6a, 0x8f } },
                      sub = { 0xf7e34c9a, 0x42e8, 0x4714, { 0xb7, 0x4b, 0xcb, 0x29, 0xd7, 0x2c, 0x35, 0xe5 } },
                      size = { 0x1652c33d, 0xd6b2, 0x4012, { 0xb8, 0x34, 0x72, 0x03, 0x08, 0x49, 0xa3, 0x7d } },
                      block = { 0x322de230, 0x9eeb, 0x43bd, { 0xab, 0x7a, 0xff, 0x41, 0x22, 0x51, 0x54, 0x1d } },
                      per_s = { 0x1aab75c8, 0xcfef, 0x451c, { 0xab, 0x95, 0xac, 0x03, 0x4b, 0x8e, 0x17, 0x31 } },
                      audio = { 0x73647561, 0, 0x10, { 0x80, 0, 0, 0xaa, 0, 0x38, 0x9b, 0x71 } }, video = { 0x73646976, 0, 0x10, { 0x80, 0, 0, 0xaa, 0, 0x38, 0x9b, 0x71 } },
                      nv12 = { 0x3231564E, 0, 0x10, { 0x80, 0, 0, 0xaa, 0, 0x38, 0x9b, 0x71 } };
    IMFMediaBuffer *b = NULL;
    IMF2DBuffer2 *d = NULL;
    BYTE *p, *row, *begin;
    DWORD n, cur, i, bad = 0;
    LONG pitch;
    if (start) start(0x20070, 1);
    if (pMFMapDX9FormatToDXGIFormat && pMFMapDXGIFormatToDX9Format) {
        EQ(pMFMapDX9FormatToDXGIFormat(0x3231564E), 103);       /* NV12 */
        EQ(pMFMapDX9FormatToDXGIFormat(21), 87); EQ(pMFMapDX9FormatToDXGIFormat(12345), 0);
        EQ(pMFMapDXGIFormatToDX9Format(87), 21); if (bp_wine || bp_os() < 603) EQ(pMFMapDXGIFormatToDX9Format(28), 32);       /* (8.1: 0) */
        EQ(pMFMapDXGIFormatToDX9Format(107), 0x32595559); EQ(pMFMapDXGIFormatToDX9Format(1), 0);
    }
    if (pMFCreate2DMediaBuffer) {
        EQ(pMFCreate2DMediaBuffer(6, 4, 0x3231564E, FALSE, &b), S_OK);          /* NV12: 6 x 4, and half as much colour */
        if (!b) return;
        EQ(b->lpVtbl->GetMaxLength(b, &n), S_OK); EQ(n, 64 * 6);
        EQ(b->lpVtbl->Lock(b, &p, &n, &cur), S_OK); EQ(n, 36); EQ(cur, 36);
        for (i = 0; i < 36; i++) p[i] = (BYTE)(i + 1);
        EQ(b->lpVtbl->QueryInterface(b, &i2d2, (void **)&d), S_OK);
        OK(FAILED(d->lpVtbl->Lock2D(d, &row, &pitch)));                                 /* while it is locked the other way */
        EQ(b->lpVtbl->Unlock(b), S_OK);
        EQ(d->lpVtbl->Lock2DSize(d, MF2DBuffer_LockFlags_Read, &row, &pitch, &begin, &n), S_OK);
        EQ(pitch, 64); EQ(n, 64 * 6); EQ(row, begin); EQ((ULONG_PTR)row & 15, 0);
        for (i = 0; i < 36; i++) if (row[i / 6 * 64 + i % 6] != i + 1) bad++;
        EQ(bad, 0);
        EQ(d->lpVtbl->Unlock2D(d), S_OK); OK(FAILED(d->lpVtbl->Unlock2D(d)));
        EQ(d->lpVtbl->GetContiguousLength(d, &n), S_OK); EQ(n, 36);
        d->lpVtbl->Release(d); EQ(b->lpVtbl->Release(b), 0); b = NULL;
        EQ(pMFCreate2DMediaBuffer(3, 3, 22, TRUE, &b), S_OK);                       /* RGB32, the last row first */
        EQ(b->lpVtbl->QueryInterface(b, &i2d2, (void **)&d), S_OK);
        EQ(d->lpVtbl->Lock2DSize(d, MF2DBuffer_LockFlags_Write, &row, &pitch, &begin, &n), S_OK);
        EQ(pitch, -64); EQ(row, begin + 128);
        d->lpVtbl->Unlock2D(d); d->lpVtbl->Release(d); b->lpVtbl->Release(b); b = NULL;
        OK(FAILED(pMFCreate2DMediaBuffer(6, 4, 0x3231564E, TRUE, &b)));
        OK(FAILED(pMFCreate2DMediaBuffer(6, 4, 0x6F6E7876, FALSE, &b))); EQ(b, NULL);
    }
    if (pMFCreateMediaBufferFromMediaType && mktype) {
        IMFMediaType *t = NULL;
        mktype(&t);
        t->lpVtbl->SetGUID(t, &major, &audio);
        t->lpVtbl->SetUINT32(t, &block, 4);
        t->lpVtbl->SetUINT32(t, &per_s, 176400);
        if (bp_wine || bp_os() < 603) EQ(pMFCreateMediaBufferFromMediaType(t, 10000000, 0, 0, &b), S_OK);         /* one second (8.1 wants a whole type) */
        if (b) { b->lpVtbl->GetMaxLength(b, &n); OK(n >= 176400 && n < 176400 + 64); b->lpVtbl->Release(b); b = NULL; }
        t->lpVtbl->SetGUID(t, &major, &video);
        t->lpVtbl->SetGUID(t, &sub, &nv12);
        t->lpVtbl->SetUINT64(t, &size, (UINT64)640 << 32 | 480);
        EQ(pMFCreateMediaBufferFromMediaType(t, 0, 0, 0, &b), S_OK);
        if (b) { EQ(b->lpVtbl->QueryInterface(b, &i2d2, (void **)&d), S_OK); if (d) { d->lpVtbl->GetContiguousLength(d, &n); EQ(n, 640 * 480 * 3 / 2); d->lpVtbl->Release(d); } b->lpVtbl->Release(b); b = NULL; }
        t->lpVtbl->Release(t);
        OK(FAILED(pMFCreateMediaBufferFromMediaType(NULL, 0, 0, 0, &b)));
    }
    if (pMFCreateTrackedSample) {
        IMFTrackedSample *ts = NULL;
        IMFSample *smp = NULL;
        static callback cb = { tr_vtbl, 1 };
        EQ(pMFCreateTrackedSample(&ts), S_OK);
        if (ts) {
            EQ(ts->lpVtbl->QueryInterface(ts, &isample, (void **)&smp), S_OK);
            EQ(ts->lpVtbl->SetAllocator(ts, (IMFAsyncCallback *)&cb, NULL), S_OK);
            ts->lpVtbl->Release(ts);
            EQ(cb.calls, 0);
            if (smp) smp->lpVtbl->Release(smp);                                         /* the last one: back to its owner */
            for (i = 0; i < 100 && !cb.calls; i++) Sleep(10);
            EQ(cb.calls, 1);
        }
    }
    if (pMFCreateStreamOnMFByteStream && mkfile) {
        IMFByteStream *bs = NULL;
        IStream *s = NULL;
        LARGE_INTEGER to;
        ULARGE_INTEGER at;
        STATSTG st;
        char buf[16];
        WCHAR path[MAX_PATH];
        vx_wcscpyn(path, bp_tmp, MAX_PATH); vx_wcscatn(path, L"stream.bin", MAX_PATH);
        EQ(mkfile(MF_ACCESSMODE_READWRITE, MF_OPENMODE_DELETE_IF_EXIST, 0, path, &bs), S_OK);
        if (bs) {
            EQ(pMFCreateStreamOnMFByteStream(bs, &s), S_OK);
            EQ(s->lpVtbl->Write(s, "hello, stream", 13, &n), S_OK); EQ(n, 13);
            to.QuadPart = -6;
            EQ(s->lpVtbl->Seek(s, to, STREAM_SEEK_END, &at), S_OK); EQ(at.QuadPart, 7);
            n = 99;
            OK(SUCCEEDED(s->lpVtbl->Read(s, buf, 16, &n))); EQ(n, 6); OK(buf[0] == 's' && buf[5] == 'm');
            EQ(s->lpVtbl->Stat(s, &st, STATFLAG_NONAME), S_OK); EQ(st.cbSize.QuadPart, 13); EQ(st.type, STGTY_STREAM);
            to.QuadPart = 0;
            EQ(s->lpVtbl->Seek(s, to, STREAM_SEEK_SET, NULL), S_OK);
            EQ(s->lpVtbl->Read(s, buf, 5, &n), S_OK); EQ(n, 5); OK(buf[0] == 'h');
            s->lpVtbl->Release(s); bs->lpVtbl->Release(bs);
        }
        DeleteFileW(path);
    }
}
