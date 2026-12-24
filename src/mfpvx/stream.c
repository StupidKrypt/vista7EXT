/* mfpvx - Vista: a Media Foundation byte stream over a COM stream.
 *
 * MFCreateMFByteStreamOnStream came with Windows 7 (Microsoft Learn; the Epic Games launcher imports it).
 * The object has attributes too, as Windows 8's has and Windows 7's lacks: programs put the content
 * type there. Reads and writes "in the background" are done on Media Foundation's standard work
 * queue; each names its place when it is asked for, as the position moves on at once. */
#include "../common/vx.h"
#if VX_OS < 601
#include <objbase.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mferror.h>

static const GUID iid_unknown = { 0x00000000, 0, 0, { 0xc0, 0, 0, 0, 0, 0, 0, 0x46 } };
static const GUID iid_stream = { 0xad4c1b00, 0x4bf7, 0x422f, { 0x91, 0x75, 0x75, 0x66, 0x93, 0xd9, 0x13, 0x0d } };      /* IMFByteStream */
static const GUID iid_attributes = { 0x2cd2d921, 0xc447, 0x44a7, { 0xa1, 0x3c, 0x4a, 0xda, 0xbf, 0xc2, 0x47, 0xe3 } };
static const GUID iid_callback = { 0xa27003cf, 0x2354, 0x4f2a, { 0x8d, 0x6a, 0xab, 0x7c, 0xff, 0x15, 0x43, 0x7e } };     /* IMFAsyncCallback */

typedef struct {
    IMFByteStreamVtbl *lpVtbl;
    IMFAttributesVtbl *lpAttrs;              /* the same object's IMFAttributes: handed on to a */
    LONG refs;
    IStream *s;
    IMFAttributes *a;
    CRITICAL_SECTION cs;
    ULONGLONG at;
    BOOL closed;
} stream;

/* one read or write in the background */
typedef struct {
    IMFAsyncCallbackVtbl *lpVtbl;
    LONG refs;
    stream *s;
    BYTE *buf;
    ULONG cb, done;
    ULONGLONG at;
    BOOL write;
    IMFAsyncResult *result;                  /* the program's */
} job;

static BOOL is(REFIID a, const GUID *b) { return IsEqualGUID(a, b); }

/* ---- Media Foundation's own functions (this DLL stands in for mfplat) ---- */
static FARPROC mf(const char *name)
{
    static HMODULE m;
    if (!m) {
        WCHAR p[MAX_PATH];
        UINT n = GetSystemDirectoryW(p, MAX_PATH);
        if (!n || n > MAX_PATH - 14) return NULL;
        vx_wcscatn(p, L"\\mfplat.dll", MAX_PATH);
        m = LoadLibraryW(p);
    }
    return m ? GetProcAddress(m, name) : NULL;
}

/* the lock is held */
static HRESULT transfer(stream *s, ULONGLONG at, BYTE *buf, ULONG cb, BOOL write, ULONG *done)
{
    LARGE_INTEGER to;
    HRESULT hr;
    *done = 0;
    if (s->closed) return MF_E_INVALIDREQUEST;
    to.QuadPart = (LONGLONG)at;
    if (FAILED(hr = s->s->lpVtbl->Seek(s->s, to, STREAM_SEEK_SET, NULL))) return hr;
    hr = write ? s->s->lpVtbl->Write(s->s, buf, cb, done) : s->s->lpVtbl->Read(s->s, buf, cb, done);
    return FAILED(hr) ? hr : S_OK;           /* (S_FALSE: less than asked for, at the end) */
}

/* ---- a job ---- */
static HRESULT STDMETHODCALLTYPE j_qi(IMFAsyncCallback *t, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!is(iid, &iid_unknown) && !is(iid, &iid_callback)) return E_NOINTERFACE;
    t->lpVtbl->AddRef(t);
    *out = t;
    return S_OK;
}
static ULONG STDMETHODCALLTYPE j_addref(IMFAsyncCallback *t) { return (ULONG)InterlockedIncrement(&((job *)t)->refs); }
static ULONG STDMETHODCALLTYPE j_release(IMFAsyncCallback *t)
{
    job *j = (job *)t;
    LONG n = InterlockedDecrement(&j->refs);
    if (!n) {
        if (j->result) j->result->lpVtbl->Release(j->result);
        ((IMFByteStream *)j->s)->lpVtbl->Release((IMFByteStream *)j->s);
        HeapFree(GetProcessHeap(), 0, j);
    }
    return (ULONG)n;
}
static HRESULT STDMETHODCALLTYPE j_parameters(IMFAsyncCallback *t, DWORD *flags, DWORD *queue) { (void)t; (void)flags; (void)queue; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE j_invoke(IMFAsyncCallback *t, IMFAsyncResult *r)
{
    HRESULT (WINAPI *invoke)(IMFAsyncResult *) = (HRESULT (WINAPI *)(IMFAsyncResult *))(void *)mf("MFInvokeCallback");
    job *j = (job *)t;
    IMFAsyncResult *res = j->result;
    HRESULT hr;
    (void)r;
    EnterCriticalSection(&j->s->cs);
    hr = transfer(j->s, j->at, j->buf, j->cb, j->write, &j->done);
    LeaveCriticalSection(&j->s->cs);
    res->lpVtbl->SetStatus(res, hr);
    j->result = NULL;                        /* (it holds this job: no circle) */
    if (invoke) invoke(res);
    res->lpVtbl->Release(res);
    return S_OK;
}
static IMFAsyncCallbackVtbl g_job = { j_qi, j_addref, j_release, j_parameters, j_invoke };

static HRESULT begin(stream *s, BYTE *buf, ULONG cb, BOOL write, IMFAsyncCallback *cb_, IUnknown *state)
{
    HRESULT (WINAPI *make)(IUnknown *, IMFAsyncCallback *, IUnknown *, IMFAsyncResult **) =
        (HRESULT (WINAPI *)(IUnknown *, IMFAsyncCallback *, IUnknown *, IMFAsyncResult **))(void *)mf("MFCreateAsyncResult");
    HRESULT (WINAPI *put)(DWORD, IMFAsyncCallback *, IUnknown *) = (HRESULT (WINAPI *)(DWORD, IMFAsyncCallback *, IUnknown *))(void *)mf("MFPutWorkItem");
    job *j;
    HRESULT hr;
    if (!buf || !cb_) return E_POINTER;
    if (!make || !put) return E_NOTIMPL;
    if (!(j = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*j)))) return E_OUTOFMEMORY;
    j->lpVtbl = &g_job;
    j->refs = 1;
    j->s = s;
    InterlockedIncrement(&s->refs);
    j->buf = buf;
    j->cb = cb;
    j->write = write;
    if (SUCCEEDED(hr = make((IUnknown *)j, cb_, state, &j->result))) {
        IMFAsyncResult *res = j->result;
        STATSTG st;
        ULONGLONG left = cb;
        EnterCriticalSection(&s->cs);
        if (s->closed) hr = MF_E_INVALIDREQUEST;
        j->at = s->at;
        /* the position after it: a read ends at the stream's end */
        if (!write && SUCCEEDED(s->s->lpVtbl->Stat(s->s, &st, STATFLAG_NONAME))) {
            left = st.cbSize.QuadPart > s->at ? st.cbSize.QuadPart - s->at : 0;
            if (left > cb) left = cb;
        }
        if (SUCCEEDED(hr)) s->at += left;
        LeaveCriticalSection(&s->cs);
        if (SUCCEEDED(hr)) hr = put(MFASYNC_CALLBACK_QUEUE_STANDARD, (IMFAsyncCallback *)j, NULL);
        if (FAILED(hr)) { j->result = NULL; res->lpVtbl->Release(res); }
    }
    j_release((IMFAsyncCallback *)j);
    return hr;
}

static HRESULT end(stream *s, IMFAsyncResult *r, BOOL write, ULONG *done)
{
    IUnknown *o = NULL;
    job *j;
    HRESULT hr;
    if (done) *done = 0;
    if (!r || !done) return E_POINTER;
    if (FAILED(hr = r->lpVtbl->GetObject(r, &o)) || !o) return E_INVALIDARG;
    j = (job *)o;
    if ((void *)o->lpVtbl != (void *)&g_job || j->s != s || j->write != write) hr = E_INVALIDARG;
    else { *done = j->done; hr = r->lpVtbl->GetStatus(r); }
    o->lpVtbl->Release(o);
    return hr;
}

/* ---- IMFByteStream ---- */
static HRESULT STDMETHODCALLTYPE s_qi(IMFByteStream *t, REFIID iid, void **out)
{
    stream *s = (stream *)t;
    if (!out) return E_POINTER;
    *out = NULL;
    if (is(iid, &iid_attributes)) *out = &s->lpAttrs;
    else if (is(iid, &iid_unknown) || is(iid, &iid_stream)) *out = t;
    else return E_NOINTERFACE;
    InterlockedIncrement(&s->refs);
    return S_OK;
}
static ULONG STDMETHODCALLTYPE s_addref(IMFByteStream *t) { return (ULONG)InterlockedIncrement(&((stream *)t)->refs); }
static ULONG STDMETHODCALLTYPE s_release(IMFByteStream *t)
{
    stream *s = (stream *)t;
    LONG n = InterlockedDecrement(&s->refs);
    if (!n) {
        s->a->lpVtbl->Release(s->a);
        s->s->lpVtbl->Release(s->s);
        DeleteCriticalSection(&s->cs);
        HeapFree(GetProcessHeap(), 0, s);
    }
    return (ULONG)n;
}
static HRESULT STDMETHODCALLTYPE s_caps(IMFByteStream *t, DWORD *caps)
{
    STATSTG st;
    if (!caps) return E_POINTER;
    *caps = MFBYTESTREAM_IS_READABLE | MFBYTESTREAM_IS_SEEKABLE;
    if (SUCCEEDED(((stream *)t)->s->lpVtbl->Stat(((stream *)t)->s, &st, STATFLAG_NONAME))) {
        if ((st.grfMode & 3) == STGM_WRITE) *caps = MFBYTESTREAM_IS_WRITABLE | MFBYTESTREAM_IS_SEEKABLE;
        else if ((st.grfMode & 3) == STGM_READWRITE) *caps |= MFBYTESTREAM_IS_WRITABLE;
    }
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE s_length(IMFByteStream *t, QWORD *n)
{
    STATSTG st;
    HRESULT hr;
    if (!n) return E_POINTER;
    if (SUCCEEDED(hr = ((stream *)t)->s->lpVtbl->Stat(((stream *)t)->s, &st, STATFLAG_NONAME))) *n = st.cbSize.QuadPart;
    return hr;
}
static HRESULT STDMETHODCALLTYPE s_set_length(IMFByteStream *t, QWORD n)
{
    ULARGE_INTEGER u;
    u.QuadPart = n;
    return ((stream *)t)->s->lpVtbl->SetSize(((stream *)t)->s, u);
}
static HRESULT STDMETHODCALLTYPE s_position(IMFByteStream *t, QWORD *n)
{
    stream *s = (stream *)t;
    if (!n) return E_POINTER;
    EnterCriticalSection(&s->cs);
    *n = s->at;
    LeaveCriticalSection(&s->cs);
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE s_set_position(IMFByteStream *t, QWORD n)
{
    stream *s = (stream *)t;
    EnterCriticalSection(&s->cs);
    s->at = n;
    LeaveCriticalSection(&s->cs);
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE s_eof(IMFByteStream *t, BOOL *end_)
{
    QWORD n = 0, at = 0;
    HRESULT hr;
    if (!end_) return E_POINTER;
    if (FAILED(hr = s_length(t, &n))) return hr;
    s_position(t, &at);
    *end_ = at >= n;
    return S_OK;
}
static HRESULT now(stream *s, BYTE *buf, ULONG cb, ULONG *done, BOOL write)
{
    ULONG n;
    HRESULT hr;
    if (!buf && cb) return E_POINTER;
    EnterCriticalSection(&s->cs);
    hr = transfer(s, s->at, buf, cb, write, &n);
    s->at += n;
    LeaveCriticalSection(&s->cs);
    if (done) *done = n;
    return hr;
}
static HRESULT STDMETHODCALLTYPE s_read(IMFByteStream *t, BYTE *b, ULONG cb, ULONG *n) { return now((stream *)t, b, cb, n, FALSE); }
static HRESULT STDMETHODCALLTYPE s_begin_read(IMFByteStream *t, BYTE *b, ULONG cb, IMFAsyncCallback *c, IUnknown *st) { return begin((stream *)t, b, cb, FALSE, c, st); }
static HRESULT STDMETHODCALLTYPE s_end_read(IMFByteStream *t, IMFAsyncResult *r, ULONG *n) { return end((stream *)t, r, FALSE, n); }
static HRESULT STDMETHODCALLTYPE s_write(IMFByteStream *t, const BYTE *b, ULONG cb, ULONG *n) { return now((stream *)t, (BYTE *)b, cb, n, TRUE); }
static HRESULT STDMETHODCALLTYPE s_begin_write(IMFByteStream *t, const BYTE *b, ULONG cb, IMFAsyncCallback *c, IUnknown *st) { return begin((stream *)t, (BYTE *)b, cb, TRUE, c, st); }
static HRESULT STDMETHODCALLTYPE s_end_write(IMFByteStream *t, IMFAsyncResult *r, ULONG *n) { return end((stream *)t, r, TRUE, n); }
static HRESULT STDMETHODCALLTYPE s_seek(IMFByteStream *t, MFBYTESTREAM_SEEK_ORIGIN from, LONGLONG by, DWORD flags, QWORD *at)
{
    stream *s = (stream *)t;
    HRESULT hr = S_OK;
    LONGLONG to;
    (void)flags;
    if (from != msoBegin && from != msoCurrent) return E_INVALIDARG;
    EnterCriticalSection(&s->cs);
    to = (from == msoCurrent ? (LONGLONG)s->at : 0) + by;
    if (to < 0) hr = E_INVALIDARG;
    else s->at = (ULONGLONG)to;
    if (at) *at = s->at;
    LeaveCriticalSection(&s->cs);
    return hr;
}
static HRESULT STDMETHODCALLTYPE s_flush(IMFByteStream *t) { return ((stream *)t)->s->lpVtbl->Commit(((stream *)t)->s, STGC_DEFAULT); }
static HRESULT STDMETHODCALLTYPE s_close(IMFByteStream *t)
{
    stream *s = (stream *)t;
    EnterCriticalSection(&s->cs);
    s->closed = TRUE;
    LeaveCriticalSection(&s->cs);
    return S_OK;
}
static IMFByteStreamVtbl g_stream = { s_qi, s_addref, s_release, s_caps, s_length, s_set_length, s_position, s_set_position, s_eof, s_read,
                                      s_begin_read, s_end_read, s_write, s_begin_write, s_end_write, s_seek, s_flush, s_close };

/* ---- its IMFAttributes ---- */
#define OWNER(t) CONTAINING_RECORD((IMFAttributesVtbl **)(t), stream, lpAttrs)
#define INNER(t) (OWNER(t)->a)
static HRESULT STDMETHODCALLTYPE a_qi(IMFAttributes *t, REFIID iid, void **out) { return s_qi((IMFByteStream *)OWNER(t), iid, out); }
static ULONG STDMETHODCALLTYPE a_addref(IMFAttributes *t) { return s_addref((IMFByteStream *)OWNER(t)); }
static ULONG STDMETHODCALLTYPE a_release(IMFAttributes *t) { return s_release((IMFByteStream *)OWNER(t)); }
static HRESULT STDMETHODCALLTYPE a_GetItem(IMFAttributes *t, REFGUID guidKey, PROPVARIANT *pValue) { return INNER(t)->lpVtbl->GetItem(INNER(t), guidKey, pValue); }
static HRESULT STDMETHODCALLTYPE a_GetItemType(IMFAttributes *t, REFGUID guidKey, MF_ATTRIBUTE_TYPE *pType) { return INNER(t)->lpVtbl->GetItemType(INNER(t), guidKey, pType); }
static HRESULT STDMETHODCALLTYPE a_CompareItem(IMFAttributes *t, REFGUID guidKey, REFPROPVARIANT Value, BOOL *pbResult) { return INNER(t)->lpVtbl->CompareItem(INNER(t), guidKey, Value, pbResult); }
static HRESULT STDMETHODCALLTYPE a_Compare(IMFAttributes *t, IMFAttributes *pTheirs, MF_ATTRIBUTES_MATCH_TYPE MatchType, BOOL *pbResult) { return INNER(t)->lpVtbl->Compare(INNER(t), pTheirs, MatchType, pbResult); }
static HRESULT STDMETHODCALLTYPE a_GetUINT32(IMFAttributes *t, REFGUID guidKey, UINT32 *punValue) { return INNER(t)->lpVtbl->GetUINT32(INNER(t), guidKey, punValue); }
static HRESULT STDMETHODCALLTYPE a_GetUINT64(IMFAttributes *t, REFGUID guidKey, UINT64 *punValue) { return INNER(t)->lpVtbl->GetUINT64(INNER(t), guidKey, punValue); }
static HRESULT STDMETHODCALLTYPE a_GetDouble(IMFAttributes *t, REFGUID guidKey, double *pfValue) { return INNER(t)->lpVtbl->GetDouble(INNER(t), guidKey, pfValue); }
static HRESULT STDMETHODCALLTYPE a_GetGUID(IMFAttributes *t, REFGUID guidKey, GUID *pguidValue) { return INNER(t)->lpVtbl->GetGUID(INNER(t), guidKey, pguidValue); }
static HRESULT STDMETHODCALLTYPE a_GetStringLength(IMFAttributes *t, REFGUID guidKey, UINT32 *pcchLength) { return INNER(t)->lpVtbl->GetStringLength(INNER(t), guidKey, pcchLength); }
static HRESULT STDMETHODCALLTYPE a_GetString(IMFAttributes *t, REFGUID guidKey, LPWSTR pwszValue, UINT32 cchBufSize, UINT32 *pcchLength) { return INNER(t)->lpVtbl->GetString(INNER(t), guidKey, pwszValue, cchBufSize, pcchLength); }
static HRESULT STDMETHODCALLTYPE a_GetAllocatedString(IMFAttributes *t, REFGUID guidKey, LPWSTR *ppwszValue, UINT32 *pcchLength) { return INNER(t)->lpVtbl->GetAllocatedString(INNER(t), guidKey, ppwszValue, pcchLength); }
static HRESULT STDMETHODCALLTYPE a_GetBlobSize(IMFAttributes *t, REFGUID guidKey, UINT32 *pcbBlobSize) { return INNER(t)->lpVtbl->GetBlobSize(INNER(t), guidKey, pcbBlobSize); }
static HRESULT STDMETHODCALLTYPE a_GetBlob(IMFAttributes *t, REFGUID guidKey, UINT8 *pBuf, UINT32 cbBufSize, UINT32 *pcbBlobSize) { return INNER(t)->lpVtbl->GetBlob(INNER(t), guidKey, pBuf, cbBufSize, pcbBlobSize); }
static HRESULT STDMETHODCALLTYPE a_GetAllocatedBlob(IMFAttributes *t, REFGUID guidKey, UINT8 **ppBuf, UINT32 *pcbSize) { return INNER(t)->lpVtbl->GetAllocatedBlob(INNER(t), guidKey, ppBuf, pcbSize); }
static HRESULT STDMETHODCALLTYPE a_GetUnknown(IMFAttributes *t, REFGUID guidKey, REFIID riid, LPVOID *ppv) { return INNER(t)->lpVtbl->GetUnknown(INNER(t), guidKey, riid, ppv); }
static HRESULT STDMETHODCALLTYPE a_SetItem(IMFAttributes *t, REFGUID guidKey, REFPROPVARIANT Value) { return INNER(t)->lpVtbl->SetItem(INNER(t), guidKey, Value); }
static HRESULT STDMETHODCALLTYPE a_DeleteItem(IMFAttributes *t, REFGUID guidKey) { return INNER(t)->lpVtbl->DeleteItem(INNER(t), guidKey); }
static HRESULT STDMETHODCALLTYPE a_DeleteAllItems(IMFAttributes *t) { return INNER(t)->lpVtbl->DeleteAllItems(INNER(t)); }
static HRESULT STDMETHODCALLTYPE a_SetUINT32(IMFAttributes *t, REFGUID guidKey, UINT32 unValue) { return INNER(t)->lpVtbl->SetUINT32(INNER(t), guidKey, unValue); }
static HRESULT STDMETHODCALLTYPE a_SetUINT64(IMFAttributes *t, REFGUID guidKey, UINT64 unValue) { return INNER(t)->lpVtbl->SetUINT64(INNER(t), guidKey, unValue); }
static HRESULT STDMETHODCALLTYPE a_SetDouble(IMFAttributes *t, REFGUID guidKey, double fValue) { return INNER(t)->lpVtbl->SetDouble(INNER(t), guidKey, fValue); }
static HRESULT STDMETHODCALLTYPE a_SetGUID(IMFAttributes *t, REFGUID guidKey, REFGUID guidValue) { return INNER(t)->lpVtbl->SetGUID(INNER(t), guidKey, guidValue); }
static HRESULT STDMETHODCALLTYPE a_SetString(IMFAttributes *t, REFGUID guidKey, LPCWSTR wszValue) { return INNER(t)->lpVtbl->SetString(INNER(t), guidKey, wszValue); }
static HRESULT STDMETHODCALLTYPE a_SetBlob(IMFAttributes *t, REFGUID guidKey, const UINT8* pBuf, UINT32 cbBufSize) { return INNER(t)->lpVtbl->SetBlob(INNER(t), guidKey, pBuf, cbBufSize); }
static HRESULT STDMETHODCALLTYPE a_SetUnknown(IMFAttributes *t, REFGUID guidKey, IUnknown *pUnknown) { return INNER(t)->lpVtbl->SetUnknown(INNER(t), guidKey, pUnknown); }
static HRESULT STDMETHODCALLTYPE a_LockStore(IMFAttributes *t) { return INNER(t)->lpVtbl->LockStore(INNER(t)); }
static HRESULT STDMETHODCALLTYPE a_UnlockStore(IMFAttributes *t) { return INNER(t)->lpVtbl->UnlockStore(INNER(t)); }
static HRESULT STDMETHODCALLTYPE a_GetCount(IMFAttributes *t, UINT32 *pcItems) { return INNER(t)->lpVtbl->GetCount(INNER(t), pcItems); }
static HRESULT STDMETHODCALLTYPE a_GetItemByIndex(IMFAttributes *t, UINT32 unIndex, GUID *pguidKey, PROPVARIANT *pValue) { return INNER(t)->lpVtbl->GetItemByIndex(INNER(t), unIndex, pguidKey, pValue); }
static HRESULT STDMETHODCALLTYPE a_CopyAllItems(IMFAttributes *t, IMFAttributes *pDest) { return INNER(t)->lpVtbl->CopyAllItems(INNER(t), pDest); }
static IMFAttributesVtbl g_attrs = { a_qi, a_addref, a_release,
    a_GetItem, a_GetItemType, a_CompareItem, a_Compare, a_GetUINT32,
    a_GetUINT64, a_GetDouble, a_GetGUID, a_GetStringLength, a_GetString,
    a_GetAllocatedString, a_GetBlobSize, a_GetBlob, a_GetAllocatedBlob, a_GetUnknown,
    a_SetItem, a_DeleteItem, a_DeleteAllItems, a_SetUINT32, a_SetUINT64,
    a_SetDouble, a_SetGUID, a_SetString, a_SetBlob, a_SetUnknown,
    a_LockStore, a_UnlockStore, a_GetCount, a_GetItemByIndex, a_CopyAllItems };

VX_EXPORT HRESULT WINAPI vx_MFCreateMFByteStreamOnStream(IStream *from, IMFByteStream **out)
{
    HRESULT (WINAPI *make)(IMFAttributes **, UINT32) = (HRESULT (WINAPI *)(IMFAttributes **, UINT32))(void *)mf("MFCreateAttributes");
    stream *s;
    HRESULT hr;
    LARGE_INTEGER zero;
    ULARGE_INTEGER at;
    VX_TRACE("MFCreateMFByteStreamOnStream");
    if (!out) return E_POINTER;
    *out = NULL;
    if (!from) return E_INVALIDARG;
    if (!(s = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*s)))) return E_OUTOFMEMORY;
    s->lpVtbl = &g_stream;
    s->lpAttrs = &g_attrs;
    s->refs = 1;
    if (FAILED(hr = make ? make(&s->a, 1) : E_NOTIMPL)) { HeapFree(GetProcessHeap(), 0, s); return hr; }
    InitializeCriticalSection(&s->cs);
    zero.QuadPart = 0;
    if (SUCCEEDED(from->lpVtbl->Seek(from, zero, STREAM_SEEK_CUR, &at))) s->at = at.QuadPart;
    from->lpVtbl->AddRef(from);
    s->s = from;
    *out = (IMFByteStream *)s;
    return S_OK;
}
#endif
