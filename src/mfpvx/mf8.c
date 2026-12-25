/* mfpvx - what Windows 8's mfplat.dll has and Vista's and 7's lack: the class of work
 * queues that threads share, registering the platform's queues with the Multimedia Class
 * Scheduler Service (MMCSS), an IStream over a byte stream, tracked samples.
 * ("Work Queue and Threading Improvements", Microsoft Learn.) */
#include "../common/vx.h"
#if VX_OS < 602
#include <objbase.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mferror.h>

#define MFP(name, ret, params) ret (WINAPI *p##name) params = (void *)vx_native(L"mfplat.dll", #name)

static const GUID iid_unknown = { 0x00000000, 0, 0, { 0xc0, 0, 0, 0, 0, 0, 0, 0x46 } };
static const GUID iid_callback = { 0xa27003cf, 0x2354, 0x4f2a, { 0x8d, 0x6a, 0xab, 0x7c, 0xff, 0x15, 0x43, 0x7e } };     /* IMFAsyncCallback */

/* ---- MMCSS: these Windows have no priority within a class ------------------- */
VX_EXPORT HRESULT WINAPI vx_MFBeginRegisterWorkQueueWithMMCSSEx(DWORD queue, PCWSTR cls, DWORD task, LONG priority, IMFAsyncCallback *done, IUnknown *state)
{
    MFP(MFBeginRegisterWorkQueueWithMMCSS, HRESULT, (DWORD, PCWSTR, DWORD, IMFAsyncCallback *, IUnknown *));
    VX_TRACE("MFBeginRegisterWorkQueueWithMMCSSEx");
    return pMFBeginRegisterWorkQueueWithMMCSS ? pMFBeginRegisterWorkQueueWithMMCSS(queue, cls, task, done, state) : E_NOTIMPL;
}

VX_EXPORT HRESULT WINAPI vx_MFGetWorkQueueMMCSSPriority(DWORD queue, LONG *priority)
{
    MFP(MFGetWorkQueueMMCSSTaskId, HRESULT, (DWORD, DWORD *));
    DWORD task;
    HRESULT hr;
    VX_TRACE("MFGetWorkQueueMMCSSPriority");
    if (!priority) return E_POINTER;
    if (!pMFGetWorkQueueMMCSSTaskId) return E_NOTIMPL;
    if (SUCCEEDED(hr = pMFGetWorkQueueMMCSSTaskId(queue, &task))) *priority = 0;        /* what every thread of the class has */
    return hr;
}

/* Registers or releases some queues and waits until it is done. The threads of a queue
 * register themselves, and tell a callback. The caller may be one of them, which could
 * then never answer: no longer than two seconds, and the rest is done in its own time. */
typedef struct { IMFAsyncCallbackVtbl *lpVtbl; LONG refs, left; HRESULT hr; HANDLE event; BOOL on; } batch;
static HRESULT WINAPI b_qi(IMFAsyncCallback *me, REFIID iid, void **out)
{
    if (!IsEqualGUID(iid, &iid_unknown) && !IsEqualGUID(iid, &iid_callback)) { *out = NULL; return E_NOINTERFACE; }
    *out = me;
    InterlockedIncrement(&((batch *)me)->refs);
    return S_OK;
}
static ULONG WINAPI b_addref(IMFAsyncCallback *me) { return InterlockedIncrement(&((batch *)me)->refs); }
static ULONG WINAPI b_release(IMFAsyncCallback *me)
{
    batch *b = (batch *)me;
    LONG n = InterlockedDecrement(&b->refs);
    if (!n) { CloseHandle(b->event); HeapFree(GetProcessHeap(), 0, b); }
    return n;
}
static HRESULT WINAPI b_params(IMFAsyncCallback *me, DWORD *flags, DWORD *queue) { return E_NOTIMPL; }     /* the usual ones */
static HRESULT WINAPI b_invoke(IMFAsyncCallback *me, IMFAsyncResult *r)
{
    batch *b = (batch *)me;
    DWORD task;
    HRESULT hr = E_NOTIMPL;
    if (b->on) {
        MFP(MFEndRegisterWorkQueueWithMMCSS, HRESULT, (IMFAsyncResult *, DWORD *));
        if (pMFEndRegisterWorkQueueWithMMCSS) hr = pMFEndRegisterWorkQueueWithMMCSS(r, &task);
    } else {
        MFP(MFEndUnregisterWorkQueueWithMMCSS, HRESULT, (IMFAsyncResult *));
        if (pMFEndUnregisterWorkQueueWithMMCSS) hr = pMFEndUnregisterWorkQueueWithMMCSS(r);
    }
    if (FAILED(hr)) b->hr = hr;
    if (!InterlockedDecrement(&b->left)) SetEvent(b->event);
    return S_OK;
}
static IMFAsyncCallbackVtbl b_vtbl = { b_qi, b_addref, b_release, b_params, b_invoke };

/* cls NULL: release them. Of several (the platform's own) not every one can be in a class: Windows 7 answers E_NOINTERFACE for such. */
static HRESULT mmcss(const DWORD *queues, int n, PCWSTR cls, DWORD task)
{
    int none = 0;
    MFP(MFBeginRegisterWorkQueueWithMMCSS, HRESULT, (DWORD, PCWSTR, DWORD, IMFAsyncCallback *, IUnknown *));
    MFP(MFBeginUnregisterWorkQueueWithMMCSS, HRESULT, (DWORD, IMFAsyncCallback *, IUnknown *));
    batch *b;
    HRESULT hr = S_OK, one;
    int i;
    if (!pMFBeginRegisterWorkQueueWithMMCSS || !pMFBeginUnregisterWorkQueueWithMMCSS) return E_NOTIMPL;
    if (!(b = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*b)))) return E_OUTOFMEMORY;
    b->lpVtbl = &b_vtbl;
    b->refs = 1;
    b->on = cls != NULL;
    b->left = n + 1;
    if (!(b->event = CreateEventW(NULL, TRUE, FALSE, NULL))) { HeapFree(GetProcessHeap(), 0, b); return E_OUTOFMEMORY; }
    for (i = 0; i < n; i++) {
        one = cls ? pMFBeginRegisterWorkQueueWithMMCSS(queues[i], cls, task, (IMFAsyncCallback *)b, NULL)
                  : pMFBeginUnregisterWorkQueueWithMMCSS(queues[i], (IMFAsyncCallback *)b, NULL);
        if (FAILED(one)) {
            if (one == E_NOINTERFACE && n > 1 && ++none < n) VX_TRACE("MMCSS: a queue of the platform cannot be in a class");
            else hr = one;
            InterlockedDecrement(&b->left);
        }
    }
    if (InterlockedDecrement(&b->left) && WaitForSingleObject(b->event, 2000)) VX_TRACE("MMCSS: the queues are busy");
    else if (SUCCEEDED(hr)) hr = b->hr;
    b_release((IMFAsyncCallback *)b);
    return hr;
}

/* The task group: the calling thread joins the class and so gets its number; the queues'
 * threads join it by that number, and then the calling thread leaves. */
static HRESULT mmcss_task(const DWORD *queues, int n, PCWSTR cls, DWORD *task)
{
    HANDLE (WINAPI *join)(LPCWSTR, DWORD *) = (void *)vx_native(L"avrt.dll", "AvSetMmThreadCharacteristicsW");
    BOOL (WINAPI *leave)(HANDLE) = (void *)vx_native(L"avrt.dll", "AvRevertMmThreadCharacteristics");
    DWORD id = task ? *task : 0;
    HANDLE me;
    HRESULT hr;
    if (!join || !leave) return E_NOTIMPL;
    if (!(me = join(cls, &id))) {
        /* a thread can be in one class only: the queues' threads still can join, and MMCSS checks the name */
        if (GetLastError() != ERROR_THREAD_ALREADY_IN_TASK) return HRESULT_FROM_WIN32(GetLastError());
    }
    hr = mmcss(queues, n, cls, id);
    if (me) leave(me);
    if (SUCCEEDED(hr) && task) *task = id;
    return hr;
}

/* (not MFASYNC_CALLBACK_QUEUE_TIMER: Windows 7's takes the request and never answers) */
static const DWORD platform[] = { MFASYNC_CALLBACK_QUEUE_STANDARD, MFASYNC_CALLBACK_QUEUE_RT, MFASYNC_CALLBACK_QUEUE_IO,
                                  MFASYNC_CALLBACK_QUEUE_LONG_FUNCTION };

VX_EXPORT HRESULT WINAPI vx_MFRegisterPlatformWithMMCSS(PCWSTR cls, DWORD *task, LONG priority)
{
    VX_TRACE("MFRegisterPlatformWithMMCSS");
    if (!cls || !*cls) return E_INVALIDARG;
    if (!task) return E_POINTER;
    return mmcss_task(platform, sizeof(platform) / sizeof(*platform), cls, task);
}

VX_EXPORT HRESULT WINAPI vx_MFUnregisterPlatformFromMMCSS(void)
{
    VX_TRACE("MFUnregisterPlatformFromMMCSS");
    return mmcss(platform, sizeof(platform) / sizeof(*platform), NULL, 0);
}

/* "Obtains and locks a shared work queue": whoever names the same class gets the same
 * queue. It is kept until the process ends, as the platform's own are. */
#define SHARED 16
static struct { WCHAR cls[64]; DWORD queue; } g_shared[SHARED];
static SRWLOCK g_shared_lock = SRWLOCK_INIT;

VX_EXPORT HRESULT WINAPI vx_MFLockSharedWorkQueue(PCWSTR cls, LONG priority, DWORD *task, DWORD *queue)
{
    MFP(MFAllocateWorkQueueEx, HRESULT, (MFASYNC_WORKQUEUE_TYPE, DWORD *));
    MFP(MFAllocateWorkQueue, HRESULT, (DWORD *));
    MFP(MFLockWorkQueue, HRESULT, (DWORD));
    MFP(MFUnlockWorkQueue, HRESULT, (DWORD));
    MFP(MFGetWorkQueueMMCSSTaskId, HRESULT, (DWORD, DWORD *));
    HRESULT hr = E_NOTIMPL;
    DWORD q = 0;
    int i, at = -1;
    VX_TRACE("MFLockSharedWorkQueue");
    if (!queue) return E_POINTER;
    *queue = 0;
    if (!cls) cls = L"";
    if (vx_wcslen(cls) >= 64) return E_INVALIDARG;
    if (!pMFLockWorkQueue || !pMFUnlockWorkQueue) return E_NOTIMPL;
    AcquireSRWLockExclusive(&g_shared_lock);
    for (i = 0; i < SHARED; i++) {
        if (!g_shared[i].queue) { if (at < 0) at = i; continue; }
        if (vx_wcsicmp(g_shared[i].cls, cls)) continue;
        if (SUCCEEDED(pMFLockWorkQueue(g_shared[i].queue))) q = g_shared[i].queue;
        else { at = i; g_shared[i].queue = 0; }     /* the platform was shut down meanwhile */
        break;
    }
    if (!q) {
        if (pMFAllocateWorkQueueEx) hr = pMFAllocateWorkQueueEx(MF_MULTITHREADED_WORKQUEUE, &q);
        if (FAILED(hr) && pMFAllocateWorkQueue) hr = pMFAllocateWorkQueue(&q);
        if (SUCCEEDED(hr) && *cls && FAILED(hr = mmcss_task(&q, 1, cls, task))) { pMFUnlockWorkQueue(q); q = 0; }
        if (q && at >= 0 && SUCCEEDED(pMFLockWorkQueue(q))) {       /* the list's own hold */
            vx_wcscpyn(g_shared[at].cls, cls, 64);
            g_shared[at].queue = q;
        }
    } else {
        hr = S_OK;
        if (task && *cls && pMFGetWorkQueueMMCSSTaskId) pMFGetWorkQueueMMCSSTaskId(q, task);
    }
    ReleaseSRWLockExclusive(&g_shared_lock);
    if (SUCCEEDED(hr)) *queue = q;
    return hr;
}

/* ---- a tracked sample -------------------------------------------------------
 * evr.dll of these Windows has it: "Video samples created by MFCreateVideoSampleFromSurface
 * expose this interface", also without a surface (IMFTrackedSample, "Video Samples"). */
VX_EXPORT HRESULT WINAPI vx_MFCreateTrackedSample(IMFTrackedSample **out)
{
    static const GUID iid = { 0x245bf8e9, 0x0755, 0x40f7, { 0x88, 0xa5, 0xae, 0x0f, 0x18, 0xd5, 0x5e, 0x17 } };
    HRESULT (WINAPI *make)(IUnknown *, IMFSample **) = (void *)vx_native(L"evr.dll", "MFCreateVideoSampleFromSurface");
    IMFSample *s;
    HRESULT hr;
    VX_TRACE("MFCreateTrackedSample");
    if (!out) return E_POINTER;
    *out = NULL;
    if (!make) return E_NOTIMPL;
    if (FAILED(hr = make(NULL, &s))) return hr;
    hr = s->lpVtbl->QueryInterface(s, &iid, (void **)out);
    s->lpVtbl->Release(s);
    return hr;
}

/* ---- an IStream over a byte stream ------------------------------------------ */
typedef struct { IStreamVtbl *lpVtbl; IMFGetServiceVtbl *lpService; LONG refs; IMFByteStream *b; } over;
#define OVER(p) ((over *)(p))
#define OVER_S(p) CONTAINING_RECORD(p, over, lpService)

static HRESULT WINAPI o_qi(IStream *me, REFIID iid, void **out)
{
    static const GUID seq = { 0x0c733a30, 0x2a1c, 0x11ce, { 0xad, 0xe5, 0, 0xaa, 0, 0x44, 0x77, 0x3d } },
                      stm = { 0x0000000c, 0, 0, { 0xc0, 0, 0, 0, 0, 0, 0, 0x46 } },
                      srv = { 0xfa993888, 0x4383, 0x415a, { 0xa9, 0x30, 0xdd, 0x47, 0x2a, 0x8c, 0xf6, 0xf7 } };    /* IMFGetService */
    if (!out) return E_POINTER;
    if (IsEqualGUID(iid, &iid_unknown) || IsEqualGUID(iid, &seq) || IsEqualGUID(iid, &stm)) *out = me;
    else if (IsEqualGUID(iid, &srv)) *out = &OVER(me)->lpService;
    else { *out = NULL; return E_NOINTERFACE; }
    InterlockedIncrement(&OVER(me)->refs);
    return S_OK;
}
static ULONG WINAPI o_addref(IStream *me) { return InterlockedIncrement(&OVER(me)->refs); }
static ULONG WINAPI o_release(IStream *me)
{
    LONG n = InterlockedDecrement(&OVER(me)->refs);
    if (!n) { OVER(me)->b->lpVtbl->Release(OVER(me)->b); HeapFree(GetProcessHeap(), 0, me); }
    return n;
}
static HRESULT WINAPI o_read(IStream *me, void *buf, ULONG n, ULONG *got)
{
    IMFByteStream *b = OVER(me)->b;
    ULONG one = 0, all = 0;
    HRESULT hr = S_OK;
    if (!buf) return STG_E_INVALIDPOINTER;
    while (all < n && SUCCEEDED(hr = b->lpVtbl->Read(b, (BYTE *)buf + all, n - all, &one)) && one) all += one;     /* a byte stream may give less than asked for */
    if (got) *got = all;
    return FAILED(hr) && !all ? hr : all < n ? S_FALSE : S_OK;
}
static HRESULT WINAPI o_write(IStream *me, const void *buf, ULONG n, ULONG *done)
{
    IMFByteStream *b = OVER(me)->b;
    ULONG put = 0;
    HRESULT hr;
    if (!buf) return STG_E_INVALIDPOINTER;
    hr = b->lpVtbl->Write(b, buf, n, &put);
    if (done) *done = put;
    return hr;
}
static HRESULT WINAPI o_seek(IStream *me, LARGE_INTEGER move, DWORD from, ULARGE_INTEGER *now)
{
    IMFByteStream *b = OVER(me)->b;
    QWORD at = 0;
    HRESULT hr = S_OK;
    if (from == STREAM_SEEK_CUR) hr = b->lpVtbl->GetCurrentPosition(b, &at);
    else if (from == STREAM_SEEK_END) hr = b->lpVtbl->GetLength(b, &at);
    else if (from != STREAM_SEEK_SET) return STG_E_INVALIDFUNCTION;
    if (FAILED(hr)) return hr;
    if (from != STREAM_SEEK_SET && move.QuadPart < 0 && (QWORD)-move.QuadPart > at) return STG_E_INVALIDFUNCTION;
    at += move.QuadPart;
    if (move.QuadPart || from != STREAM_SEEK_CUR) hr = b->lpVtbl->SetCurrentPosition(b, at);       /* (just asking works on any stream) */
    if (SUCCEEDED(hr) && now) now->QuadPart = at;
    return hr;
}
static HRESULT WINAPI o_setsize(IStream *me, ULARGE_INTEGER n) { return OVER(me)->b->lpVtbl->SetLength(OVER(me)->b, n.QuadPart); }
static HRESULT WINAPI o_copyto(IStream *me, IStream *to, ULARGE_INTEGER n, ULARGE_INTEGER *read, ULARGE_INTEGER *written)
{
    BYTE *buf;
    ULONGLONG in = 0, out = 0;
    ULONG got, put;
    HRESULT hr = S_OK;
    if (!to) return STG_E_INVALIDPOINTER;
    if (!(buf = HeapAlloc(GetProcessHeap(), 0, 0x10000))) return E_OUTOFMEMORY;
    while (in < n.QuadPart) {
        ULONG want = n.QuadPart - in > 0x10000 ? 0x10000 : (ULONG)(n.QuadPart - in);
        if (FAILED(hr = o_read(me, buf, want, &got)) || !got) break;
        in += got;
        put = 0;
        hr = to->lpVtbl->Write(to, buf, got, &put);
        out += put;
        if (FAILED(hr) || put < got) break;
    }
    HeapFree(GetProcessHeap(), 0, buf);
    if (read) read->QuadPart = in;
    if (written) written->QuadPart = out;
    return FAILED(hr) ? hr : S_OK;
}
static HRESULT WINAPI o_commit(IStream *me, DWORD flags) { return OVER(me)->b->lpVtbl->Flush(OVER(me)->b); }
static HRESULT WINAPI o_revert(IStream *me) { return S_OK; }        /* (of a stream without transactions: nothing) */
static HRESULT WINAPI o_lock(IStream *me, ULARGE_INTEGER at, ULARGE_INTEGER n, DWORD type) { return STG_E_INVALIDFUNCTION; }
static HRESULT WINAPI o_stat(IStream *me, STATSTG *s, DWORD flags)
{
    IMFByteStream *b = OVER(me)->b;
    DWORD caps = 0;
    QWORD len = 0;
    if (!s) return STG_E_INVALIDPOINTER;
    vx_memset(s, 0, sizeof(*s));
    s->type = STGTY_STREAM;
    b->lpVtbl->GetCapabilities(b, &caps);
    if (SUCCEEDED(b->lpVtbl->GetLength(b, &len)) && len != ~(QWORD)0) s->cbSize.QuadPart = len;
    s->grfMode = (caps & (MFBYTESTREAM_IS_READABLE | MFBYTESTREAM_IS_WRITABLE)) == (MFBYTESTREAM_IS_READABLE | MFBYTESTREAM_IS_WRITABLE)
        ? STGM_READWRITE : caps & MFBYTESTREAM_IS_WRITABLE ? STGM_WRITE : STGM_READ;
    return S_OK;
}
static HRESULT WINAPI o_clone(IStream *me, IStream **out) { if (out) *out = NULL; return E_NOTIMPL; }
static IStreamVtbl o_vtbl = { o_qi, o_addref, o_release, o_read, o_write, o_seek, o_setsize, o_copyto, o_commit, o_revert, o_lock, o_lock, o_stat, o_clone };

static HRESULT WINAPI os_qi(IMFGetService *me, REFIID iid, void **out) { return o_qi((IStream *)OVER_S(me), iid, out); }
static ULONG WINAPI os_addref(IMFGetService *me) { return o_addref((IStream *)OVER_S(me)); }
static ULONG WINAPI os_release(IMFGetService *me) { return o_release((IStream *)OVER_S(me)); }
static HRESULT WINAPI os_get(IMFGetService *me, REFGUID service, REFIID iid, void **out)
{
    static const GUID wrapped = { 0x2b182c4c, 0xd6ac, 0x49f4, { 0x89, 0x15, 0xf7, 0x18, 0x87, 0xdb, 0x70, 0xcd } };    /* MF_WRAPPED_OBJECT */
    IMFByteStream *b = OVER_S(me)->b;
    if (!out) return E_POINTER;
    *out = NULL;
    return IsEqualGUID(service, &wrapped) ? b->lpVtbl->QueryInterface(b, iid, out) : MF_E_UNSUPPORTED_SERVICE;
}
static IMFGetServiceVtbl os_vtbl = { os_qi, os_addref, os_release, os_get };

VX_EXPORT HRESULT WINAPI vx_MFCreateStreamOnMFByteStream(IMFByteStream *b, IStream **out)
{
    over *o;
    VX_TRACE("MFCreateStreamOnMFByteStream");
    if (!out) return E_POINTER;
    *out = NULL;
    if (!b) return E_POINTER;
    if (!(o = HeapAlloc(GetProcessHeap(), 0, sizeof(*o)))) return E_OUTOFMEMORY;
    o->lpVtbl = &o_vtbl;
    o->lpService = &os_vtbl;
    o->refs = 1;
    o->b = b;
    b->lpVtbl->AddRef(b);
    *out = (IStream *)o;
    return S_OK;
}
#endif
