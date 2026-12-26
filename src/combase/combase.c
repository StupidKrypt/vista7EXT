/* combase.dll for Windows Vista. COM functions are forwarded to ole32 (see
 * the generated .def). Implemented here: Windows Runtime strings (HSTRING),
 * Ro* entry points that report "Windows Runtime class not available", and
 * CoIncrement/DecrementMTAUsage (Windows 8). */
#include "../common/vx.h"
#include <objbase.h>

/* An HSTRING as Windows lays it out. Programs written with C++/WinRT do not
 * call the functions below for most of their strings: they build, share and
 * free them themselves, and free strings Windows made (Microsoft's source:
 * github.com/microsoft/cppwinrt, strings/base_string.h: hstring_header,
 * shared_hstring_header, release_hstring). So the fields, the count behind
 * them and the heap (the process's) are part of the interface. The first part
 * is exactly an HSTRING_HEADER, the caller's memory for
 * WindowsCreateStringReference. */
typedef struct {
    UINT32 flags;          /* 1 = reference string (not owned) */
    UINT32 len;
    UINT32 pad[2];
    const WCHAR *buf;
} vx_hstr;
typedef struct { vx_hstr h; LONG refs; WCHAR data[1]; } owned_hstr;
#define HS_REF 1

typedef vx_hstr *HSTR;
static const WCHAR g_empty[1] = { 0 };

/* the longest string whose size in bytes fits (a 32-bit SIZE_T is the limit) */
#define HS_MAX 0x7FFFFFE0u

static HSTR alloc_str(UINT32 len, WCHAR **data)
{
    owned_hstr *s = len > HS_MAX ? NULL : HeapAlloc(GetProcessHeap(), 0, sizeof(owned_hstr) + (SIZE_T)len * sizeof(WCHAR));
    if (!s) return NULL;
    *data = s->data;
    s->data[len] = 0;
    s->h.flags = 0;
    s->h.len = len;
    s->h.buf = s->data;
    s->refs = 1;
    return &s->h;
}

VX_EXPORT HRESULT WINAPI vx_WindowsCreateString(const WCHAR *src, UINT32 len, HSTR *out)
{
    WCHAR *d;
    if (!out) return E_INVALIDARG;
    *out = NULL;
    if (!len) return S_OK;
    if (!src) return E_POINTER;
    if (!(*out = alloc_str(len, &d))) return E_OUTOFMEMORY;
    vx_memcpy(d, src, (SIZE_T)len * sizeof(WCHAR));
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_WindowsCreateStringReference(const WCHAR *src, UINT32 len, void *header, HSTR *out)
{
    vx_hstr *s = header;
    if (!out || !header) return E_INVALIDARG;
    *out = NULL;
    if (!len) return S_OK;
    if (!src) return E_POINTER;
    if (src[len]) return E_INVALIDARG;   /* must be NUL-terminated */
    s->flags = HS_REF;
    s->len = len;
    s->buf = src;
    *out = s;
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_WindowsDeleteString(HSTR s)
{
    if (s && !(s->flags & HS_REF) && !InterlockedDecrement(&((owned_hstr *)s)->refs)) HeapFree(GetProcessHeap(), 0, s);
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_WindowsDuplicateString(HSTR s, HSTR *out)
{
    if (!out) return E_INVALIDARG;
    if (!s) { *out = NULL; return S_OK; }
    if (!(s->flags & HS_REF)) {                        /* shared, as Windows does */
        InterlockedIncrement(&((owned_hstr *)s)->refs);
        *out = s;
        return S_OK;
    }
    return vx_WindowsCreateString(s->buf, s->len, out);
}

VX_EXPORT UINT32 WINAPI vx_WindowsGetStringLen(HSTR s) { return s ? s->len : 0; }

VX_EXPORT const WCHAR *WINAPI vx_WindowsGetStringRawBuffer(HSTR s, UINT32 *len)
{
    if (len) *len = s ? s->len : 0;
    return s ? s->buf : g_empty;
}

VX_EXPORT BOOL WINAPI vx_WindowsIsStringEmpty(HSTR s) { return !s || !s->len; }

VX_EXPORT HRESULT WINAPI vx_WindowsStringHasEmbeddedNull(HSTR s, BOOL *res)
{
    UINT32 i;
    if (!res) return E_INVALIDARG;
    *res = FALSE;
    for (i = 0; s && i < s->len; i++) if (!s->buf[i]) { *res = TRUE; break; }
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_WindowsCompareStringOrdinal(HSTR a, HSTR b, INT32 *res)
{
    UINT32 la = a ? a->len : 0, lb = b ? b->len : 0, i;
    const WCHAR *pa = a ? a->buf : g_empty, *pb = b ? b->buf : g_empty;
    if (!res) return E_INVALIDARG;
    for (i = 0; i < la && i < lb; i++)
        if (pa[i] != pb[i]) { *res = pa[i] < pb[i] ? -1 : 1; return S_OK; }
    *res = la == lb ? 0 : (la < lb ? -1 : 1);
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_WindowsConcatString(HSTR a, HSTR b, HSTR *out)
{
    UINT32 la = a ? a->len : 0, lb = b ? b->len : 0;
    WCHAR *d;
    if (!out) return E_INVALIDARG;
    *out = NULL;
    if (!la && !lb) return S_OK;
    if (lb > 0xFFFFFFFFu - la) return E_INVALIDARG;
    if (!(*out = alloc_str(la + lb, &d))) return E_OUTOFMEMORY;
    if (la) vx_memcpy(d, a->buf, (SIZE_T)la * sizeof(WCHAR));
    if (lb) vx_memcpy(d + la, b->buf, (SIZE_T)lb * sizeof(WCHAR));
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_WindowsSubstringWithSpecifiedLength(HSTR s, UINT32 start, UINT32 len, HSTR *out)
{
    UINT32 sl = s ? s->len : 0;
    if (!out) return E_INVALIDARG;
    if (start > sl || len > sl - start) return E_BOUNDS;
    return vx_WindowsCreateString(s ? s->buf + start : NULL, len, out);
}

VX_EXPORT HRESULT WINAPI vx_WindowsSubstring(HSTR s, UINT32 start, HSTR *out)
{
    UINT32 sl = s ? s->len : 0;
    if (start > sl) return E_BOUNDS;
    return vx_WindowsSubstringWithSpecifiedLength(s, start, sl - start, out);
}

/* every "what" in it becomes "with" */
static BOOL here(HSTR s, UINT32 at, HSTR what)
{
    UINT32 i;
    if (what->len > s->len - at) return FALSE;
    for (i = 0; i < what->len; i++) if (s->buf[at + i] != what->buf[i]) return FALSE;
    return TRUE;
}
VX_EXPORT HRESULT WINAPI vx_WindowsReplaceString(HSTR s, HSTR what, HSTR with, HSTR *out)
{
    UINT32 i, j, n = 0, len = s ? s->len : 0, lr = with ? with->len : 0;
    ULONGLONG total;
    WCHAR *d;
    if (!out) return E_INVALIDARG;
    *out = NULL;
    if (!what || !what->len) return E_INVALIDARG;
    for (i = 0; i < len; ) if (here(s, i, what)) { n++; i += what->len; } else i++;
    if (!n) return vx_WindowsDuplicateString(s, out);
    total = len - (ULONGLONG)n * what->len + (ULONGLONG)n * lr;
    if (total > HS_MAX) return E_OUTOFMEMORY;
    if (!total) return S_OK;
    if (!(*out = alloc_str((UINT32)total, &d))) return E_OUTOFMEMORY;
    for (i = 0; i < len; )
        if (here(s, i, what)) { for (j = 0; j < lr; j++) *d++ = with->buf[j]; i += what->len; }
        else *d++ = s->buf[i++];
    return S_OK;
}

/* For debuggers: where another process's string lies. "read" gets that process's memory. */
typedef HRESULT (WINAPI *inspect_cb)(void *ctx, UINT_PTR at, UINT32 n, BYTE *to);
typedef HRESULT (WINAPI *inspect_cb2)(void *ctx, ULONG64 at, UINT32 n, BYTE *to);
static HRESULT inspect(ULONG64 at, USHORT machine, inspect_cb read, inspect_cb2 read2, void *ctx, UINT32 *len, ULONG64 *text)
{
    UINT32 h[6];                                    /* the start of vx_hstr: flags, length, two unused, the address */
    UINT32 n = machine == IMAGE_FILE_MACHINE_AMD64 ? 24 : 20;
    HRESULT hr;
    *len = 0;
    *text = 0;
    if (!at) return S_OK;                           /* the empty string */
    h[5] = 0;
    if (FAILED(hr = read2 ? read2(ctx, at, n, (BYTE *)h) : read(ctx, (UINT_PTR)at, n, (BYTE *)h))) return hr;
    if (h[0] & ~(UINT32)HS_REF) return E_INVALIDARG;
    *len = h[1];
    *text = h[4] | (ULONG64)h[5] << 32;
    return S_OK;
}
VX_EXPORT HRESULT WINAPI vx_WindowsInspectString(UINT_PTR s, USHORT machine, inspect_cb read, void *ctx, UINT32 *len, UINT_PTR *text)
{
    ULONG64 t;
    HRESULT hr;
    if (!len || !text || !read || (machine != IMAGE_FILE_MACHINE_I386 && (machine != IMAGE_FILE_MACHINE_AMD64 || sizeof(void *) == 4))) return E_INVALIDARG;
    hr = inspect(s, machine, read, NULL, ctx, len, &t);
    *text = (UINT_PTR)t;
    return hr;
}
VX_EXPORT HRESULT WINAPI vx_WindowsInspectString2(ULONG64 s, USHORT machine, inspect_cb2 read, void *ctx, UINT32 *len, ULONG64 *text)
{
    if (!len || !text || !read || (machine != IMAGE_FILE_MACHINE_I386 && machine != IMAGE_FILE_MACHINE_AMD64)) return E_INVALIDARG;
    return inspect(s, machine, NULL, read, ctx, len, text);
}

VX_EXPORT HRESULT WINAPI vx_WindowsPreallocateStringBuffer(UINT32 len, WCHAR **buf, HSTR *handle)
{
    WCHAR *d;
    HSTR s;
    if (!buf || !handle) return E_POINTER;
    if (len > HS_MAX) return (HRESULT)0x80080011;      /* MEM_E_INVALID_SIZE */
    /* Allocate writable storage even for len == 0 so callers never write to .rdata */
    if (!(s = alloc_str(len, &d))) return E_OUTOFMEMORY;
    *buf = d;
    *handle = s;
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_WindowsPromoteStringBuffer(HSTR handle, HSTR *out)
{
    if (!out) return E_POINTER;
    /* WinRT invariant: an empty HSTRING MUST be NULL. */
    if (handle && handle->len == 0) {
        vx_WindowsDeleteString(handle);
        *out = NULL;
        return S_OK;
    }
    *out = handle;
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_WindowsDeleteStringBuffer(HSTR handle) { return vx_WindowsDeleteString(handle); }

VX_EXPORT HRESULT WINAPI vx_WindowsTrimStringStart(HSTR s, HSTR trim, HSTR *out)
{
    UINT32 n = s ? s->len : 0, tn = trim ? trim->len : 0, i = 0;
    if (!out) return E_POINTER;
    *out = NULL;
    if (!s || !n) return S_OK;
    if (!trim || !tn) return vx_WindowsDuplicateString(s, out);
    while (i < n) {
        UINT32 j;
        BOOL match = FALSE;
        for (j = 0; j < tn; j++) if (s->buf[i] == trim->buf[j]) { match = TRUE; break; }
        if (!match) break;
        i++;
    }
    return vx_WindowsCreateString(s->buf + i, n - i, out);
}

VX_EXPORT HRESULT WINAPI vx_WindowsTrimStringEnd(HSTR s, HSTR trim, HSTR *out)
{
    UINT32 n = s ? s->len : 0, tn = trim ? trim->len : 0;
    if (!out) return E_POINTER;
    *out = NULL;
    if (!s || !n) return S_OK;
    if (!trim || !tn) return vx_WindowsDuplicateString(s, out);
    while (n > 0) {
        UINT32 j;
        BOOL match = FALSE;
        for (j = 0; j < tn; j++) if (s->buf[n - 1] == trim->buf[j]) { match = TRUE; break; }
        if (!match) break;
        n--;
    }
    return vx_WindowsCreateString(s->buf, n, out);
}

/* ---- Windows Runtime activation ------------------------------------------
 * No Windows Runtime classes exist on Vista. Programs written for Windows
 * 7/8.1 compatibility already treat "class not registered" as "feature not
 * available" and carry on. */
VX_EXPORT HRESULT WINAPI vx_RoInitialize(int type)
{
    if (type != 0 && type != 1) return E_INVALIDARG;
    return CoInitializeEx(NULL, type == 1 ? COINIT_MULTITHREADED : COINIT_APARTMENTTHREADED);
}
VX_EXPORT void WINAPI vx_RoUninitialize(void) { CoUninitialize(); }

/* VistaExt's classes (json.c, apiinfo.c, uisettings.c); any other: not registered */
HRESULT json_factory(HSTR cls, REFIID iid, void **out);
HRESULT json_make(HSTR cls, void **out);

/* with VX_TRACE=1: which class a program asks for */
static void trace_class(const char *what, HSTR cls)
{
    char b[120];
    SIZE_T n = 0;
    UINT32 i;
    if (!vx_tracing) return;
    while (*what) b[n++] = *what++;
    for (i = 0; cls && i < cls->len && n < sizeof(b) - 1; i++) b[n++] = cls->buf[i] < 127 ? (char)cls->buf[i] : '?';
    b[n] = 0;
    vx_trace(b);
}

HRESULT apiinfo_factory(const WCHAR *cls, UINT32 n, REFIID iid, void **out);        /* apiinfo.c */
HRESULT uisettings_factory(const WCHAR *cls, UINT32 n, REFIID iid, void **out, void *mkstr);     /* uisettings.c */
HRESULT uisettings_make(const WCHAR *cls, UINT32 n, void **out);
HRESULT analytics_factory(const WCHAR *cls, UINT32 n, REFIID iid, void **out, void *mkstr);  /* analytics.c */
HRESULT nopackage_factory(const WCHAR *cls, UINT32 n, REFIID iid, void **out);                 /* nopackage.c */
HRESULT packages_factory(const WCHAR *cls, UINT32 n, REFIID iid, void **out, void *mkstr, void *text, void *delstr);    /* packages.c */
HRESULT packages_make(const WCHAR *cls, UINT32 n, void **out, void *mkstr, void *text, void *delstr);
HRESULT uri_factory(const WCHAR *cls, UINT32 n, REFIID iid, void **out, void *mkstr, void *text);                       /* uri.c */

VX_EXPORT HRESULT WINAPI vx_RoGetActivationFactory(HSTR cls, REFIID riid, void **f)
{
    trace_class("RoGetActivationFactory ", cls);
    if (!f) return E_POINTER;
    *f = NULL;
    if (cls && apiinfo_factory(cls->buf, cls->len, riid, f) != REGDB_E_CLASSNOTREG) return *f ? S_OK : E_NOINTERFACE;
    if (cls && uisettings_factory(cls->buf, cls->len, riid, f, (void *)vx_WindowsCreateString) != REGDB_E_CLASSNOTREG) return *f ? S_OK : E_NOINTERFACE;
    if (cls && analytics_factory(cls->buf, cls->len, riid, f, (void *)vx_WindowsCreateString) != REGDB_E_CLASSNOTREG)
        return *f ? S_OK : E_NOINTERFACE;
    if (cls && nopackage_factory(cls->buf, cls->len, riid, f) != REGDB_E_CLASSNOTREG) return *f ? S_OK : E_NOINTERFACE;
    if (cls) {
        HRESULT hr = packages_factory(cls->buf, cls->len, riid, f, (void *)vx_WindowsCreateString, (void *)vx_WindowsGetStringRawBuffer, (void *)vx_WindowsDeleteString);
        if (hr == REGDB_E_CLASSNOTREG) hr = uri_factory(cls->buf, cls->len, riid, f, (void *)vx_WindowsCreateString, (void *)vx_WindowsGetStringRawBuffer);
        if (hr != REGDB_E_CLASSNOTREG) return hr;
    }
    return json_factory(cls, riid, f);
}

VX_EXPORT HRESULT WINAPI vx_RoActivateInstance(HSTR cls, void **inst)
{
    trace_class("RoActivateInstance ", cls);
    if (!inst) return E_POINTER;
    *inst = NULL;
    if (cls && uisettings_make(cls->buf, cls->len, inst) != REGDB_E_CLASSNOTREG) return *inst ? S_OK : E_NOINTERFACE;
    if (cls) {
        HRESULT hr = packages_make(cls->buf, cls->len, inst, (void *)vx_WindowsCreateString, (void *)vx_WindowsGetStringRawBuffer, (void *)vx_WindowsDeleteString);
        if (hr != REGDB_E_CLASSNOTREG) return hr;
    }
    return json_make(cls, inst);
}

VX_EXPORT HRESULT WINAPI vx_RoRegisterActivationFactories(HSTR *c, void *f, UINT32 n, void *cookie) { return E_NOTIMPL; }
VX_EXPORT void WINAPI vx_RoRevokeActivationFactories(void *cookie) { }
/* The calling thread's apartment, as COM itself sees it (IComThreadingInfo,
 * Vista): every thread in the multithreaded apartment shares one identifier,
 * as do callers in the neutral one; a single-threaded apartment is its
 * thread. Without COM there is no apartment: CO_E_NOTINITIALIZED. The
 * values are opaque, as Microsoft documents them. */
static HRESULT apartment_id(UINT64 *id)
{
    IComThreadingInfo *ti;
    APTTYPE t;
    HRESULT hr;
    if (!id) return E_POINTER;
    *id = 0;
    if (FAILED(CoGetObjectContext(&IID_IComThreadingInfo, (void **)&ti))) return CO_E_NOTINITIALIZED;
    hr = ti->lpVtbl->GetCurrentApartmentType(ti, &t);
    ti->lpVtbl->Release(ti);
    if (FAILED(hr)) return hr;
    if (t == APTTYPE_MTA) *id = 0x4D54410000000000ULL | GetCurrentProcessId();        /* "MTA" */
    else if (t == APTTYPE_NA) *id = 0x4E41000000000000ULL | GetCurrentProcessId();    /* "NA" */
    else *id = GetCurrentThreadId();                                               /* STA, main STA */
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_RoGetApartmentIdentifier(UINT64 *id) { return apartment_id(id); }
VX_EXPORT BOOL WINAPI vx_RoOriginateError(HRESULT hr, HSTR msg) { return FALSE; }
VX_EXPORT BOOL WINAPI vx_RoOriginateErrorW(HRESULT hr, UINT n, PCWSTR msg) { return FALSE; }
VX_EXPORT BOOL WINAPI vx_RoOriginateLanguageException(HRESULT hr, HSTR msg, void *e) { return FALSE; }
VX_EXPORT BOOL WINAPI vx_RoTransformError(HRESULT a, HRESULT b, HSTR msg) { return FALSE; }
VX_EXPORT BOOL WINAPI vx_RoTransformErrorW(HRESULT a, HRESULT b, UINT n, PCWSTR msg) { return FALSE; }
VX_EXPORT HRESULT WINAPI vx_GetRestrictedErrorInfo(void **info) { if (!info) return E_POINTER; *info = NULL; return S_FALSE; }
VX_EXPORT HRESULT WINAPI vx_SetRestrictedErrorInfo(void *info) { return S_OK; }
VX_EXPORT HRESULT WINAPI vx_RoGetMatchingRestrictedErrorInfo(HRESULT hr, void **info) { (void)hr; if (!info) return E_POINTER; *info = NULL; return E_NOTIMPL; }
VX_EXPORT HRESULT WINAPI vx_RoReportUnhandledError(void *info) { return S_OK; }
VX_EXPORT HRESULT WINAPI vx_RoReportFailedDelegate(IUnknown *del, void *info) { (void)del; (void)info; return S_OK; }
VX_EXPORT BOOL WINAPI vx_IsErrorPropagationEnabled(void) { return TRUE; }
VX_EXPORT HRESULT WINAPI vx_RoInspectCapturedStackBackTrace(UINT_PTR target, USHORT machine, PVOID read_cb, PVOID ctx, UINT32 *frames, UINT_PTR *trace)
{
    (void)target; (void)machine; (void)read_cb; (void)ctx;
    if (frames) *frames = 0;
    if (trace) *trace = 0;
    return E_NOTIMPL;
}
VX_EXPORT HRESULT WINAPI vx_RoInspectThreadErrorInfo(UINT_PTR target, USHORT machine, PVOID read_cb, PVOID ctx, UINT_PTR *info)
{
    (void)target; (void)machine; (void)read_cb; (void)ctx;
    if (info) *info = 0;
    return E_NOTIMPL;
}
VX_EXPORT HRESULT WINAPI vx_RoResolveNamespace(HSTR name, HSTR win_meta, DWORD npkg, const HSTR *pkg_dirs,
                                              DWORD *nmeta, HSTR **meta_paths, DWORD *nsub, HSTR **sub_ns)
{
    (void)name; (void)win_meta; (void)npkg; (void)pkg_dirs;
    if (nmeta) *nmeta = 0;
    if (meta_paths) *meta_paths = NULL;
    if (nsub) *nsub = 0;
    if (sub_ns) *sub_ns = NULL;
    return (HRESULT)0x8000000FL; /* RO_E_METADATA_NAME_NOT_FOUND */
}
VX_EXPORT HRESULT WINAPI vx_RoGetMetaDataFile(HSTR name, PVOID dispenser, HSTR *path, PVOID *import, DWORD *token)
{
    (void)name; (void)dispenser;
    if (path) *path = NULL;
    if (import) *import = NULL;
    if (token) *token = 0;
    return (HRESULT)0x8000000FL; /* RO_E_METADATA_NAME_NOT_FOUND */
}
VX_EXPORT HRESULT WINAPI vx_CoRegisterActivationFilter(IUnknown *filter)
{
    return filter ? S_OK : E_INVALIDARG;
}
VX_EXPORT HRESULT WINAPI vx_RoGetErrorReportingFlags(UINT32 *f) { if (!f) return E_POINTER; *f = 1; return S_OK; }
VX_EXPORT HRESULT WINAPI vx_RoSetErrorReportingFlags(UINT32 f) { return S_OK; }
/* (keeps the place of an error for a crash report of Windows' own) */
VX_EXPORT HRESULT WINAPI vx_RoCaptureErrorContext(HRESULT hr) { return S_OK; }
VX_EXPORT void WINAPI vx_RoFailFastWithErrorContext(HRESULT hr) { TerminateProcess(GetCurrentProcess(), (UINT)hr); }
VX_EXPORT HRESULT WINAPI vx_RoClearError(void) { return S_OK; }
VX_EXPORT HRESULT WINAPI vx_RoGetParameterizedTypeInstanceIID(UINT32 n, PCWSTR *names, const void *meta, GUID *iid, void **ext) { return E_NOTIMPL; }

/* ---- RoGetAgileReference (Windows 8.1) -------------------------------------
 * An agile reference lets another apartment get its own usable proxy for an
 * object. The Global Interface Table (in COM since Windows 2000) does exactly
 * that: the object is registered once, and Resolve gets it back marshalled
 * for the calling apartment. */
typedef struct agile agile;
typedef struct {
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(agile *, REFIID, void **);
    ULONG (STDMETHODCALLTYPE *AddRef)(agile *);
    ULONG (STDMETHODCALLTYPE *Release)(agile *);
    HRESULT (STDMETHODCALLTYPE *Resolve)(agile *, REFIID, void **);
} agile_vtbl;
struct agile { const agile_vtbl *vtbl; volatile LONG ref; DWORD cookie; IID iid; };

static const IID IID_vx_IAgileReference = { 0xc03f6a43, 0x65a4, 0x9818, { 0x98, 0x7e, 0xe0, 0xb8, 0x10, 0xd2, 0xa6, 0xf2 } };
static IGlobalInterfaceTable *volatile g_git;

static IGlobalInterfaceTable *git(void)
{
    IGlobalInterfaceTable *g = g_git;
    if (!g && SUCCEEDED(CoCreateInstance(&CLSID_StdGlobalInterfaceTable, NULL, CLSCTX_INPROC_SERVER,
                                         &IID_IGlobalInterfaceTable, (void **)&g))) {
        if (InterlockedCompareExchangePointer((PVOID volatile *)&g_git, g, NULL)) {
            g->lpVtbl->Release(g);          /* another thread was first */
            g = g_git;
        }
    }
    return g;
}

static const IID IID_vx_IAgileObject = { 0x94EA2B94, 0xE9CC, 0x49E0, { 0xC0, 0xFF, 0xEE, 0x64, 0xCA, 0x8F, 0x5B, 0x90 } };

static HRESULT STDMETHODCALLTYPE ag_qi(agile *a, REFIID riid, void **out)
{
    if (!out) return E_POINTER;
    if (IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &IID_vx_IAgileReference) || IsEqualIID(riid, &IID_vx_IAgileObject)) {
        *out = a;
        InterlockedIncrement(&a->ref);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE ag_addref(agile *a) { return (ULONG)InterlockedIncrement(&a->ref); }
static ULONG STDMETHODCALLTYPE ag_release(agile *a)
{
    LONG r = InterlockedDecrement(&a->ref);
    if (!r) {
        IGlobalInterfaceTable *g = git();
        if (g) g->lpVtbl->RevokeInterfaceFromGlobal(g, a->cookie);
        HeapFree(GetProcessHeap(), 0, a);
    }
    return (ULONG)r;
}
static HRESULT STDMETHODCALLTYPE ag_resolve(agile *a, REFIID riid, void **out)
{
    IGlobalInterfaceTable *g = git();
    IUnknown *u = NULL;
    HRESULT hr;
    if (!out) return E_POINTER;
    *out = NULL;
    if (!g) return E_UNEXPECTED;
    hr = g->lpVtbl->GetInterfaceFromGlobal(g, a->cookie, &a->iid, (void **)&u);
    if (FAILED(hr)) return hr;
    hr = u->lpVtbl->QueryInterface(u, riid, out);
    u->lpVtbl->Release(u);
    return hr;
}
static const agile_vtbl g_agile_vtbl = { ag_qi, ag_addref, ag_release, ag_resolve };

VX_EXPORT HRESULT WINAPI vx_RoGetAgileReference(int options, REFIID riid, IUnknown *unk, void **ref)
{
    IGlobalInterfaceTable *g;
    agile *a;
    HRESULT hr;
    if (!ref) return E_POINTER;
    *ref = NULL;
    if (!unk || !riid || options < 0 || options > 1) return E_INVALIDARG;
    if (!(g = git())) return CO_E_NOTINITIALIZED;
    if (!(a = HeapAlloc(GetProcessHeap(), 0, sizeof(*a)))) return E_OUTOFMEMORY;
    a->vtbl = &g_agile_vtbl;
    a->ref = 1;
    a->iid = *riid;
    hr = g->lpVtbl->RegisterInterfaceInGlobal(g, unk, riid, &a->cookie);
    if (FAILED(hr)) { HeapFree(GetProcessHeap(), 0, a); return hr; }
    *ref = a;
    return S_OK;
}

/* RoRegisterForApartmentShutdown (Windows 8): accepted, but the callback is
 * never made; it only lets caches be emptied early when an apartment ends. */
static LONG g_shutdown_cookie;
VX_EXPORT HRESULT WINAPI vx_RoRegisterForApartmentShutdown(IUnknown *cb, UINT64 *id, HANDLE *cookie)
{
    HRESULT hr;
    if (!cb || !id || !cookie) return E_INVALIDARG;
    if (FAILED(hr = apartment_id(id))) return hr;
    *cookie = (HANDLE)(ULONG_PTR)InterlockedIncrement(&g_shutdown_cookie);
    return S_OK;
}
VX_EXPORT HRESULT WINAPI vx_RoUnregisterForApartmentShutdown(HANDLE cookie) { return cookie ? S_OK : E_INVALIDARG; }

/* ---- CoIncrementMTAUsage (Windows 8): one shared refcounted MTA keeper thread
 * instead of spawning one thread per increment call. ----------------------- */
typedef struct mta_ref { struct mta_ref *next; DWORD tag; } mta_ref;
static mta_ref *g_mta;
static LONG g_mta_count;
static HANDLE g_mta_thread, g_mta_quit, g_mta_ready;
static CRITICAL_SECTION g_mta_cs;
static INIT_ONCE g_mta_once = INIT_ONCE_STATIC_INIT;

static BOOL CALLBACK init_mta_cs(PINIT_ONCE once, PVOID p, PVOID *ctx)
{
    InitializeCriticalSection(&g_mta_cs);
    return TRUE;
}

static DWORD WINAPI mta_thread(LPVOID param)
{
    HANDLE quit = (HANDLE)param;
    BOOL co = SUCCEEDED(CoInitializeEx(NULL, COINIT_MULTITHREADED));
    SetEvent(g_mta_ready);
    WaitForSingleObject(quit, INFINITE);
    if (co) CoUninitialize();
    return 0;
}

VX_EXPORT HRESULT WINAPI vx_CoIncrementMTAUsage(HANDLE *cookie)
{
    mta_ref *r;
    if (!cookie) return E_INVALIDARG;
    *cookie = NULL;
    if (!(r = HeapAlloc(GetProcessHeap(), 0, sizeof(*r)))) return E_OUTOFMEMORY;
    r->tag = 0x41544D56u; /* "VMTA" */
    InitOnceExecuteOnce(&g_mta_once, init_mta_cs, NULL, NULL);
    EnterCriticalSection(&g_mta_cs);
    if (g_mta_count == 0) {
        g_mta_ready = CreateEventW(NULL, TRUE, FALSE, NULL);
        g_mta_quit = CreateEventW(NULL, TRUE, FALSE, NULL);
        if (!g_mta_ready || !g_mta_quit ||
            !(g_mta_thread = CreateThread(NULL, 256 * 1024, mta_thread, g_mta_quit, STACK_SIZE_PARAM_IS_A_RESERVATION, NULL))) {
            if (g_mta_ready) { CloseHandle(g_mta_ready); g_mta_ready = NULL; }
            if (g_mta_quit) { CloseHandle(g_mta_quit); g_mta_quit = NULL; }
            LeaveCriticalSection(&g_mta_cs);
            HeapFree(GetProcessHeap(), 0, r);
            return E_OUTOFMEMORY;
        }
        WaitForSingleObject(g_mta_ready, INFINITE);
        CloseHandle(g_mta_ready);
        g_mta_ready = NULL;
    }
    g_mta_count++;
    r->next = g_mta;
    g_mta = r;
    LeaveCriticalSection(&g_mta_cs);
    *cookie = (HANDLE)r;
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_CoDecrementMTAUsage(HANDLE cookie)
{
    mta_ref **pp, *r = NULL;
    HANDLE th = NULL, qt = NULL;
    if (!cookie) return E_INVALIDARG;
    InitOnceExecuteOnce(&g_mta_once, init_mta_cs, NULL, NULL);
    EnterCriticalSection(&g_mta_cs);
    for (pp = &g_mta; *pp; pp = &(*pp)->next)
        if (*pp == (mta_ref *)cookie) { r = *pp; *pp = r->next; break; }
    if (r && --g_mta_count == 0) {
        qt = g_mta_quit; g_mta_quit = NULL;
        th = g_mta_thread; g_mta_thread = NULL;
    }
    LeaveCriticalSection(&g_mta_cs);
    if (qt) SetEvent(qt);
    if (th) {
        BOOL joined = WaitForSingleObject(th, 2000) == WAIT_OBJECT_0;
        CloseHandle(th);
        if (joined && qt) CloseHandle(qt);
    } else if (qt) {
        CloseHandle(qt);
    }
    if (!r) return E_INVALIDARG;
    HeapFree(GetProcessHeap(), 0, r);
    return S_OK;
}
