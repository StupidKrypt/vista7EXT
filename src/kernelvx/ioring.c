/* kernelvx - I/O rings (Windows 11): reads that are written into a queue and started with
 * one call.
 *
 * Here they run on a few threads of their own, with ordinary ReadFile. That is what
 * IORING_FEATURE_UM_EMULATION stands for: "a user mode emulation layer is available to
 * provide application compatibility, without the benefit of kernel support" (Microsoft
 * Learn, IORING_FEATURE_FLAGS), and QueryIoRingCapabilities says so.
 *
 * Only for DLLs that import these functions and would not load otherwise. A program that
 * looks them up by name has a way without them, which is as fast or faster: it is told
 * that they are not there (modules.c, hidden_probe), and the API set has no name (gen.py).
 *
 * Version 1 of the interface: read, register files, register buffers, cancel. */
#include "kernelvx_int.h"
#include <ioringapi.h>

typedef enum { OP_NOP, OP_READ, OP_FILES, OP_BUFFERS, OP_CANCEL } op_code;
typedef struct { INT Kind; union { HANDLE Handle; UINT32 Index; } u; } handle_ref;      /* Kind: 0 raw, 1 registered */
typedef struct { INT Kind; union { PVOID Address; struct { UINT32 BufferIndex, Offset; } r; } u; } buffer_ref;
typedef struct { PVOID Address; UINT32 Length; } buffer_info;
typedef struct { UINT_PTR UserData; HRESULT ResultCode; ULONG_PTR Information; } cqe;
typedef struct { INT Required, Advisory; } create_flags;
typedef struct { INT Version; create_flags Flags; UINT32 Submission, Completion; } ring_info;

#define MAX_SUBMIT 0x1000
#define MAX_COMPLETE 0x2000
#define THREADS 8
#define MAGIC 0x676E4952u                           /* "RIng" */
#define E_WAIT_TIMEOUT ((HRESULT)0x80070102L)       /* IORING_E_WAIT_TIMEOUT (its value is not documented): WAIT_TIMEOUT */
#define DRAIN 1                                     /* IOSQE_FLAGS_DRAIN_PRECEDING_OPS */

typedef struct ring ring;
typedef struct op {
    struct op *next;
    ring *r;
    op_code code;
    INT flags;
    handle_ref file;
    buffer_ref buffer;
    const void *array;                              /* what is registered */
    UINT32 n;                                       /* bytes, or how many */
    UINT64 at;
    UINT_PTR user, cancel;
    HANDLE h;                                       /* while it runs */
    PVOID to;
    OVERLAPPED ov;
    BOOL started, cancelled;
} op;

struct ring {
    DWORD magic;
    CRITICAL_SECTION cs;
    CONDITION_VARIABLE more, idle, work;            /* a completion came; nothing runs any more; something to do */
    ring_info info;
    op *built, **built_end;                         /* not submitted yet */
    op *queue, **queue_end;                         /* submitted, not started */
    op *running;
    UINT32 nbuilt, nactive, nrunning, nthreads, nwaiting;       /* nactive: queued and running */
    cqe *done;                                      /* a ring of info.Completion */
    UINT32 head, ndone;
    HANDLE event;
    HANDLE *files; UINT32 nfiles;
    buffer_info *buffers; UINT32 nbuffers;
    BOOL closed;
};

static ring *ring_of(PVOID h)
{
    ring *r = h;
    return r && !((ULONG_PTR)r & 7) && r->magic == MAGIC ? r : NULL;
}

static void ring_free(ring *r)                      /* the last thread, or CloseIoRing when there is none */
{
    op *o, *next;
    HANDLE heap = GetProcessHeap();
    r->magic = 0;
    for (o = r->built; o; o = next) { next = o->next; HeapFree(heap, 0, o); }
    if (r->event) CloseHandle(r->event);
    if (r->files) HeapFree(heap, 0, r->files);
    if (r->buffers) HeapFree(heap, 0, r->buffers);
    HeapFree(heap, 0, r->done);
    DeleteCriticalSection(&r->cs);
    HeapFree(heap, 0, r);
}

/* in the lock. There is always room: SubmitIoRing takes no more than fits */
static void complete(ring *r, op *o, HRESULT hr, ULONG_PTR n)
{
    cqe *c = &r->done[(r->head + r->ndone) & (r->info.Completion - 1)];
    c->UserData = o->user;
    c->ResultCode = hr;
    c->Information = n;
    if (!r->ndone++ && r->event) SetEvent(r->event);
    r->nactive--;
    HeapFree(GetProcessHeap(), 0, o);
    WakeAllConditionVariable(&r->more);
}

/* in the lock: the handle and the memory an entry means now (registrations before it are done) */
static HRESULT resolve(ring *r, op *o)
{
    if (o->file.Kind) {
        if (o->file.u.Index >= r->nfiles || r->files[o->file.u.Index] == INVALID_HANDLE_VALUE) return E_INVALIDARG;
        o->h = r->files[o->file.u.Index];
    } else o->h = o->file.u.Handle;
    if (o->code == OP_CANCEL) return S_OK;
    if (o->buffer.Kind) {
        buffer_info *b;
        if (o->buffer.u.r.BufferIndex >= r->nbuffers) return E_INVALIDARG;
        b = &r->buffers[o->buffer.u.r.BufferIndex];
        if (!b->Address || o->buffer.u.r.Offset > b->Length || o->n > b->Length - o->buffer.u.r.Offset) return E_INVALIDARG;
        o->to = (BYTE *)b->Address + o->buffer.u.r.Offset;
    } else o->to = o->buffer.u.Address;
    return S_OK;
}

/* one read, outside the lock. The file may have been opened with or without FILE_FLAG_OVERLAPPED */
static HRESULT read_one(op *o, DWORD *got)
{
    HANDLE ev = CreateEventW(NULL, TRUE, FALSE, NULL);
    DWORD e = 0;
    *got = 0;
    if (!ev) return HRESULT_FROM_WIN32(GetLastError());
    o->ov.Offset = (DWORD)o->at;
    o->ov.OffsetHigh = (DWORD)(o->at >> 32);
    o->ov.hEvent = (HANDLE)((ULONG_PTR)ev | 1);     /* no packet for a completion port the program has on the file */
    if (!ReadFile(o->h, o->to, o->n, got, &o->ov) && (e = GetLastError()) == ERROR_IO_PENDING) {
        /* from here on a cancel finds something to cancel; one that came before is done now */
        EnterCriticalSection(&o->r->cs);
        o->started = TRUE;
        if (o->cancelled) CancelIoEx(o->h, &o->ov);
        LeaveCriticalSection(&o->r->cs);
        o->ov.hEvent = ev;
        e = GetOverlappedResult(o->h, &o->ov, got, TRUE) ? 0 : GetLastError();
    }
    EnterCriticalSection(&o->r->cs);
    o->started = FALSE;
    LeaveCriticalSection(&o->r->cs);
    CloseHandle(ev);
    return e ? HRESULT_FROM_WIN32(e) : S_OK;
}

static HRESULT copy_array(PVOID *to, UINT32 *count, const op *o, SIZE_T each)
{
    PVOID p = NULL;
    if (o->n) {
        if (!(p = HeapAlloc(GetProcessHeap(), 0, o->n * each))) return E_OUTOFMEMORY;
        vx_memcpy(p, o->array, o->n * each);
    }
    if (*to) HeapFree(GetProcessHeap(), 0, *to);
    *to = p;
    *count = o->n;
    return S_OK;
}

/* in the lock: the operation with this number, not started or running */
static HRESULT cancel(ring *r, op *c)
{
    op *o, **pp;
    for (pp = &r->queue; (o = *pp); pp = &o->next) {
        if (o == c || o->user != c->cancel || o->code != OP_READ) continue;
        if (!(*pp = o->next)) r->queue_end = pp;
        complete(r, o, HRESULT_FROM_WIN32(ERROR_OPERATION_ABORTED), 0);
        return S_OK;
    }
    for (o = r->running; o; o = o->next) {
        if (o == c || o->user != c->cancel || o->code != OP_READ) continue;
        o->cancelled = TRUE;
        if (o->started) CancelIoEx(o->h, &o->ov);
        return S_OK;
    }
    return HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
}

static DWORD CALLBACK ring_thread(PVOID p)
{
    ring *r = p;
    op *o, **pp;
    HRESULT hr = S_OK;
    DWORD n;
    BOOL last;
    EnterCriticalSection(&r->cs);
    for (;;) {
        /* registering waits until everything before it is done, and nothing after it starts
         * earlier: it is the first in the queue, and it runs in the lock */
        while ((o = r->queue) && r->nrunning && (o->code == OP_FILES || o->code == OP_BUFFERS || (o->flags & DRAIN)))
            SleepConditionVariableCS(&r->idle, &r->cs, INFINITE);
        if (!o) {
            if (r->closed) break;
            r->nwaiting++;
            n = SleepConditionVariableCS(&r->work, &r->cs, 10000);
            r->nwaiting--;
            if (!n && !r->queue) break;             /* ten seconds without work */
            continue;
        }
        if (!(r->queue = o->next)) r->queue_end = &r->queue;
        n = 0;
        if (o->code == OP_READ && SUCCEEDED(hr = resolve(r, o))) {
            o->next = r->running;
            r->running = o;
            r->nrunning++;
            LeaveCriticalSection(&r->cs);
            hr = read_one(o, &n);
            EnterCriticalSection(&r->cs);
            for (pp = &r->running; *pp != o; pp = &(*pp)->next) ;
            *pp = o->next;
            if (!--r->nrunning) WakeAllConditionVariable(&r->idle);
        } else if (o->code == OP_FILES) hr = copy_array((PVOID *)&r->files, &r->nfiles, o, sizeof(HANDLE));
        else if (o->code == OP_BUFFERS) hr = copy_array((PVOID *)&r->buffers, &r->nbuffers, o, sizeof(buffer_info));
        else if (o->code == OP_CANCEL) hr = cancel(r, o);
        complete(r, o, hr, n);
    }
    last = !--r->nthreads && r->closed;
    LeaveCriticalSection(&r->cs);
    if (last) ring_free(r);
    return 0;
}

/* ---- the functions ----------------------------------------------------------- */
VX_EXPORT HRESULT WINAPI vx_QueryIoRingCapabilities(IORING_CAPABILITIES *caps)
{
    VX_TRACE("QueryIoRingCapabilities");
    if (!caps) return E_POINTER;
    caps->MaxVersion = IORING_VERSION_1;
    caps->MaxSubmissionQueueSize = MAX_SUBMIT;
    caps->MaxCompletionQueueSize = MAX_COMPLETE;
    caps->FeatureFlags = IORING_FEATURE_UM_EMULATION | IORING_FEATURE_SET_COMPLETION_EVENT;
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_IsIoRingOpSupported(PVOID ring, INT op)
{
    return ring_of(ring) && op >= OP_NOP && op <= OP_CANCEL ? S_OK : S_FALSE;
}

static UINT32 power_of_2(UINT32 n) { UINT32 p = 1; while (p < n) p <<= 1; return p; }

VX_EXPORT HRESULT WINAPI vx_CreateIoRing(INT version, create_flags flags, UINT32 submit, UINT32 completions, PVOID *out)
{
    ring *r;
    VX_TRACE("CreateIoRing");
    if (!out) return E_POINTER;
    *out = NULL;
    if (version != IORING_VERSION_1) return IORING_E_VERSION_NOT_SUPPORTED;
    if (flags.Required) return IORING_E_REQUIRED_FLAG_NOT_SUPPORTED;            /* (none is defined; advice may be ignored) */
    if (submit > MAX_SUBMIT) return IORING_E_SUBMISSION_QUEUE_TOO_BIG;
    if (completions > MAX_COMPLETE) return IORING_E_COMPLETION_QUEUE_TOO_BIG;
    if (!(r = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*r)))) return E_OUTOFMEMORY;
    r->info.Version = version;
    r->info.Flags = flags;
    r->info.Submission = power_of_2(submit ? submit : 1);
    r->info.Completion = power_of_2(completions > 2 * r->info.Submission ? completions : 2 * r->info.Submission);
    if (!(r->done = HeapAlloc(GetProcessHeap(), 0, r->info.Completion * sizeof(cqe)))) { HeapFree(GetProcessHeap(), 0, r); return E_OUTOFMEMORY; }
    InitializeCriticalSection(&r->cs);
    InitializeConditionVariable(&r->more);
    InitializeConditionVariable(&r->idle);
    InitializeConditionVariable(&r->work);
    r->built_end = &r->built;
    r->queue_end = &r->queue;
    r->magic = MAGIC;
    *out = r;
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_GetIoRingInfo(PVOID h, ring_info *info)
{
    ring *r = ring_of(h);
    if (!r) return E_HANDLE;
    if (!info) return E_POINTER;
    *info = r->info;
    return S_OK;
}

static HRESULT build(PVOID h, op_code code, op **out)
{
    ring *r = ring_of(h);
    op *o;
    *out = NULL;
    if (!r) return E_HANDLE;
    if (!(o = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*o)))) return E_OUTOFMEMORY;
    o->r = r;
    o->code = code;
    EnterCriticalSection(&r->cs);
    if (r->nbuilt >= r->info.Submission) {
        LeaveCriticalSection(&r->cs);
        HeapFree(GetProcessHeap(), 0, o);
        return IORING_E_SUBMISSION_QUEUE_FULL;
    }
    *out = o;                                       /* (the lock is kept: add() ends it) */
    return S_OK;
}

static HRESULT add(op *o)
{
    ring *r = o->r;
    *r->built_end = o;
    r->built_end = &o->next;
    r->nbuilt++;
    LeaveCriticalSection(&r->cs);
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_BuildIoRingReadFile(PVOID h, handle_ref file, buffer_ref to, UINT32 n, UINT64 at, UINT_PTR user, INT flags)
{
    op *o;
    HRESULT hr;
    VX_TRACE("BuildIoRingReadFile");
    if (flags & ~DRAIN) return IORING_E_REQUIRED_FLAG_NOT_SUPPORTED;
    if (FAILED(hr = build(h, OP_READ, &o))) return hr;
    o->file = file;
    o->buffer = to;
    o->n = n;
    o->at = at;
    o->user = user;
    o->flags = flags;
    return add(o);
}

static HRESULT build_register(PVOID h, op_code code, UINT32 count, const void *array, UINT_PTR user)
{
    op *o;
    HRESULT hr;
    if (count && !array) return E_INVALIDARG;
    if (count > 0x100000) return E_INVALIDARG;
    if (FAILED(hr = build(h, code, &o))) return hr;
    o->n = count;
    o->array = array;                               /* "must remain valid until the operation completes" */
    o->user = user;
    return add(o);
}

VX_EXPORT HRESULT WINAPI vx_BuildIoRingRegisterFileHandles(PVOID h, UINT32 count, const HANDLE *handles, UINT_PTR user)
{ return build_register(h, OP_FILES, count, handles, user); }
VX_EXPORT HRESULT WINAPI vx_BuildIoRingRegisterBuffers(PVOID h, UINT32 count, const buffer_info *buffers, UINT_PTR user)
{ return build_register(h, OP_BUFFERS, count, buffers, user); }

VX_EXPORT HRESULT WINAPI vx_BuildIoRingCancelRequest(PVOID h, handle_ref file, UINT_PTR which, UINT_PTR user)
{
    op *o;
    HRESULT hr = build(h, OP_CANCEL, &o);
    if (FAILED(hr)) return hr;
    o->file = file;
    o->cancel = which;
    o->user = user;
    return add(o);
}

VX_EXPORT HRESULT WINAPI vx_SubmitIoRing(PVOID h, UINT32 want, UINT32 ms, UINT32 *submitted)
{
    ring *r = ring_of(h);
    UINT32 n, t;
    DWORD start = GetTickCount(), gone;
    HRESULT hr = S_OK;
    VX_TRACE("SubmitIoRing");
    if (submitted) *submitted = 0;
    if (!r) return E_HANDLE;
    EnterCriticalSection(&r->cs);
    n = r->nbuilt;
    if (want > n + r->nactive + r->ndone) hr = E_INVALIDARG;                    /* it would never come */
    else if (n + r->nactive + r->ndone > r->info.Completion) hr = IORING_E_COMPLETION_QUEUE_TOO_FULL;
    if (FAILED(hr)) { LeaveCriticalSection(&r->cs); return hr; }
    if (n) {
        /* threads first: without one nothing may move, and the entries stay where they are */
        for (t = r->nwaiting; t < n && r->nthreads < THREADS; t++) {
            HANDLE th = CreateThread(NULL, 0x10000, ring_thread, r, STACK_SIZE_PARAM_IS_A_RESERVATION, NULL);
            if (!th) break;
            CloseHandle(th);
            r->nthreads++;
        }
        if (!r->nthreads) { LeaveCriticalSection(&r->cs); return E_OUTOFMEMORY; }
        *r->queue_end = r->built;
        r->queue_end = r->built_end;
        r->built = NULL;
        r->built_end = &r->built;
        r->nbuilt = 0;
        r->nactive += n;
        WakeAllConditionVariable(&r->work);
    }
    if (submitted) *submitted = n;
    while (r->ndone < want) {
        gone = GetTickCount() - start;
        if (ms != INFINITE && gone >= ms) { hr = E_WAIT_TIMEOUT; break; }
        SleepConditionVariableCS(&r->more, &r->cs, ms == INFINITE ? INFINITE : ms - gone);
    }
    LeaveCriticalSection(&r->cs);
    return hr;
}

VX_EXPORT HRESULT WINAPI vx_PopIoRingCompletion(PVOID h, cqe *out)
{
    ring *r = ring_of(h);
    HRESULT hr = S_FALSE;
    if (!r) return E_HANDLE;
    if (!out) return E_POINTER;
    EnterCriticalSection(&r->cs);
    if (r->ndone) {
        *out = r->done[r->head];
        r->head = (r->head + 1) & (r->info.Completion - 1);
        r->ndone--;
        hr = S_OK;
    }
    LeaveCriticalSection(&r->cs);
    return hr;
}

VX_EXPORT HRESULT WINAPI vx_SetIoRingCompletionEvent(PVOID h, HANDLE event)
{
    ring *r = ring_of(h);
    HANDLE mine = NULL, old;
    if (!r) return E_HANDLE;
    if (event && (event == INVALID_HANDLE_VALUE ||
                  !DuplicateHandle(GetCurrentProcess(), event, GetCurrentProcess(), &mine, EVENT_MODIFY_STATE, FALSE, 0))) return E_INVALIDARG;
    EnterCriticalSection(&r->cs);
    old = r->event;
    r->event = mine;
    LeaveCriticalSection(&r->cs);
    if (old) CloseHandle(old);
    return S_OK;
}

/* "abandons the operations that are queued but not submitted. However, the operations
 * that are in flight are not cancelled": the threads end them, the last frees the ring */
VX_EXPORT HRESULT WINAPI vx_CloseIoRing(PVOID h)
{
    ring *r = ring_of(h);
    BOOL last;
    if (!r) return E_HANDLE;
    EnterCriticalSection(&r->cs);
    r->magic = 0;
    r->closed = TRUE;
    last = !r->nthreads;
    WakeAllConditionVariable(&r->work);
    LeaveCriticalSection(&r->cs);
    if (last) ring_free(r);
    return S_OK;
}
