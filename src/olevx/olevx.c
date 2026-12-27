/* olevx.dll - ole32 companion for Windows Vista and 7.
 * CoGetApartmentType (Windows 7) asks COM's object context, as Windows 7 does;
 * RoGetAgileReference (Windows 8.1, also in ole32) is combase's. */
#include "../common/vx.h"
#include <objbase.h>
#include <objidl.h>

#define OLE L"ole32.dll"

#if VX_OS < 601   /* Windows 7 and later have it: their .def forwards there */
VX_EXPORT HRESULT WINAPI vx_CoGetApartmentType(APTTYPE *type, APTTYPEQUALIFIER *qual)
{
    VX_TRACE("CoGetApartmentType");
    IComThreadingInfo *ti;
    HRESULT hr;
    if (!type || !qual) return E_INVALIDARG;
    *type = APTTYPE_CURRENT;
    *qual = APTTYPEQUALIFIER_NONE;
    hr = CoGetObjectContext(&IID_IComThreadingInfo, (void **)&ti);
    if (FAILED(hr)) return CO_E_NOTINITIALIZED;
    hr = ti->lpVtbl->GetCurrentApartmentType(ti, type);
    ti->lpVtbl->Release(ti);
    return hr;
}
#endif

/* A function of Windows' combase (8 and later), else of VistaExt's (combvx,
 * see companions.h): both from System32 only, never a same-named file from
 * the program's folder or the PATH */
static HMODULE g_combase_mod;
static INIT_ONCE g_combase_once = INIT_ONCE_STATIC_INIT;

static BOOL CALLBACK load_combase_once(PINIT_ONCE once, PVOID p, PVOID *ctx)
{
    WCHAR sys[MAX_PATH], path[MAX_PATH];
    UINT n = GetSystemDirectoryW(sys, MAX_PATH);
    if (!n || n >= MAX_PATH - 16) return TRUE;
    vx_wcscpyn(path, sys, MAX_PATH); vx_wcscatn(path, L"\\combase.dll", MAX_PATH);
    g_combase_mod = LoadLibraryW(path);
    if (!g_combase_mod) {
        vx_wcscpyn(path, sys, MAX_PATH); vx_wcscatn(path, L"\\combvx.dll", MAX_PATH);
        g_combase_mod = LoadLibraryW(path);
    }
    return TRUE;
}

static FARPROC in_combase(const char *name)
{
    InitOnceExecuteOnce(&g_combase_once, load_combase_once, NULL, NULL);
    return g_combase_mod ? GetProcAddress(g_combase_mod, name) : NULL;
}

VX_EXPORT HRESULT WINAPI vx_RoGetAgileReference(int options, REFIID riid, IUnknown *unk, void **ref)
{
    static HRESULT (WINAPI * volatile p)(int, REFIID, IUnknown *, void **);
    if (!p) p = (HRESULT (WINAPI *)(int, REFIID, IUnknown *, void **))(void *)in_combase("RoGetAgileReference");
    if (!p) { if (ref) *ref = NULL; return E_NOTIMPL; }
    return p(options, riid, unk, ref);
}

/* CoreMessaging.dll's CreateDispatcherQueueController (Windows 10 1709): an
 * import from that DLL comes here (companions.h, VX_NEWDLLS). Its
 * queue is the Windows Runtime class Windows.System.DispatcherQueueController,
 * which no Windows before 10 has: the answer is the one its activation factory
 * gives there. It fails, but the DLL that imports it loads and can say so
 * itself: OBS Studio calls functions of its libobs-winrt.dll without looking
 * whether it loaded once it is told Windows 10 (window-capture.c, wc_width: a
 * call to address 0 as soon as a browser's window is captured).
 * Microsoft Learn, dispatcherqueue.h. */
typedef struct { DWORD size; int thread, apartment; } VX_DISPATCHER_QUEUE_OPTIONS;
VX_EXPORT HRESULT WINAPI vx_CreateDispatcherQueueController(VX_DISPATCHER_QUEUE_OPTIONS options, void **controller)
{
    VX_TRACE("CreateDispatcherQueueController: this Windows has no Windows.System.DispatcherQueue");
    (void)options;
    if (!controller) return E_POINTER;
    *controller = NULL;
    return REGDB_E_CLASSNOTREG;
}

#if VX_OS == 602
/* RoOriginateLanguageException (Windows 8.1): as RoOriginateError, which 8.0
 * has, with an exception object for debuggers on top. Both only report; the
 * result says whether anything was. Spotify imports it and does not start
 * without it. Microsoft Learn, roerrorapi.h. */
VX_EXPORT BOOL WINAPI vx_RoOriginateLanguageException(HRESULT hr, void *msg, IUnknown *exception)
{
    static BOOL (WINAPI * volatile own)(HRESULT, void *, IUnknown *), (WINAPI * volatile plain)(HRESULT, void *);
    static volatile LONG looked;
    if (!looked) {
        own = (BOOL (WINAPI *)(HRESULT, void *, IUnknown *))(void *)in_combase("RoOriginateLanguageException");
        plain = (BOOL (WINAPI *)(HRESULT, void *))(void *)in_combase("RoOriginateError");
        looked = 1;
    }
    return own ? own(hr, msg, exception) : plain ? plain(hr, msg) : FALSE;
}

/* Windows' own, and the classes of Windows 10's that programs ask for while
 * they load (src/combase/apiinfo.c), or that Windows 8 has without what
 * Windows 10 added (UISettings without IUISettings3, src/combase/uisettings.c:
 * VistaExt's comes first) */
HRESULT apiinfo_factory(const WCHAR *cls, UINT32 n, REFIID iid, void **out);
HRESULT uisettings_factory(const WCHAR *cls, UINT32 n, REFIID iid, void **out, void *mkstr);
HRESULT uisettings_make(const WCHAR *cls, UINT32 n, void **out);
HRESULT analytics_factory(const WCHAR *cls, UINT32 n, REFIID iid, void **out, void *mkstr);   /* src/combase/analytics.c */
HRESULT packages_factory(const WCHAR *cls, UINT32 n, REFIID iid, void **out, void *mkstr, void *text, void *delstr);    /* src/combase/packages.c */
HRESULT packages_make(const WCHAR *cls, UINT32 n, void **out, void *mkstr, void *text, void *delstr);
VX_EXPORT HRESULT WINAPI vx_RoGetActivationFactory(void *cls, REFIID riid, void **f)
{
    static HRESULT (WINAPI * volatile own)(void *, REFIID, void **);
    static const WCHAR *(WINAPI * volatile text)(void *, UINT32 *);
    UINT32 n = 0;
    HRESULT hr;
    if (!text) text = (const WCHAR *(WINAPI *)(void *, UINT32 *))(void *)in_combase("WindowsGetStringRawBuffer");
    if (!own) own = (HRESULT (WINAPI *)(void *, REFIID, void **))(void *)in_combase("RoGetActivationFactory");
    if (!own || !text) return E_NOTIMPL;
    if (f && cls) {
        const WCHAR *s = text(cls, &n);
        *f = NULL;
        if (s && n == 36 && !vx_wcsicmp(s, L"Windows.UI.ViewManagement.UISettings") &&
            uisettings_factory(s, n, riid, f, (void *)in_combase("WindowsCreateString")) != REGDB_E_CLASSNOTREG)
            return *f ? S_OK : E_NOINTERFACE;
        hr = packages_factory(s, n, riid, f, (void *)in_combase("WindowsCreateString"), (void *)text, (void *)in_combase("WindowsDeleteString"));
        if (hr != REGDB_E_CLASSNOTREG) return hr;
    }
    hr = own(cls, riid, f);
    if (hr == REGDB_E_CLASSNOTREG && f && cls) {
        const WCHAR *s = text(cls, &n);
        hr = apiinfo_factory(s, n, riid, f);
        if (hr == REGDB_E_CLASSNOTREG) hr = uisettings_factory(s, n, riid, f, (void *)in_combase("WindowsCreateString"));
        if (hr == REGDB_E_CLASSNOTREG) hr = analytics_factory(s, n, riid, f, (void *)in_combase("WindowsCreateString"));
        return hr == REGDB_E_CLASSNOTREG || *f ? hr : E_NOINTERFACE;
    }
    return hr;
}

/* the same class by the other road (WRL's ActivateInstance): Windows' own
 * RoActivateInstance would make Windows 8's UISettings without going
 * through the function above */
VX_EXPORT HRESULT WINAPI vx_RoActivateInstance(void *cls, void **inst)
{
    static HRESULT (WINAPI * volatile own)(void *, void **);
    static const WCHAR *(WINAPI * volatile text)(void *, UINT32 *);
    UINT32 n = 0;
    HRESULT hr;
    if (!text) text = (const WCHAR *(WINAPI *)(void *, UINT32 *))(void *)in_combase("WindowsGetStringRawBuffer");
    if (!own) own = (HRESULT (WINAPI *)(void *, void **))(void *)in_combase("RoActivateInstance");
    if (!own || !text) return E_NOTIMPL;
    if (inst && cls) {
        const WCHAR *s = text(cls, &n);
        *inst = NULL;
        /* On Win8/8.1, only pre-intercept UISettings (which lacks IUISettings3 on Win8);
         * let Windows 8's native RoActivateInstance handle AccessibilitySettings etc. */
        if (s && n == 36 && !vx_wcsicmp(s, L"Windows.UI.ViewManagement.UISettings") &&
            uisettings_make(s, n, inst) != REGDB_E_CLASSNOTREG)
            return *inst ? S_OK : E_NOINTERFACE;
        hr = packages_make(s, n, inst, (void *)in_combase("WindowsCreateString"), (void *)text, (void *)in_combase("WindowsDeleteString"));
        if (hr != REGDB_E_CLASSNOTREG) return hr;
    }
    return own(cls, inst);
}

/* Windows 8.1+ WinRT error & metadata APIs (Win8.0 combase lacks them; on 8.1 native wins). */
VX_EXPORT BOOL WINAPI vx_IsErrorPropagationEnabled(void)
{
    VX_NATIVE_UPDATE(L"combase.dll", IsErrorPropagationEnabled, BOOL, (void), ());
    return TRUE;
}
VX_EXPORT HRESULT WINAPI vx_RoReportFailedDelegate(IUnknown *del, void *info)
{
    VX_NATIVE_UPDATE(L"combase.dll", RoReportFailedDelegate, HRESULT, (IUnknown *, void *), (del, info));
    (void)del; (void)info;
    return S_OK;
}
VX_EXPORT HRESULT WINAPI vx_RoGetMatchingRestrictedErrorInfo(HRESULT hr, void **info)
{
    VX_NATIVE_UPDATE(L"combase.dll", RoGetMatchingRestrictedErrorInfo, HRESULT, (HRESULT, void **), (hr, info));
    (void)hr;
    if (!info) return E_POINTER;
    *info = NULL;
    return E_NOTIMPL;
}
VX_EXPORT HRESULT WINAPI vx_RoInspectCapturedStackBackTrace(UINT_PTR target, USHORT machine, PVOID read_cb, PVOID ctx, UINT32 *frames, UINT_PTR *trace)
{
    VX_NATIVE_UPDATE(L"combase.dll", RoInspectCapturedStackBackTrace, HRESULT,
                     (UINT_PTR, USHORT, PVOID, PVOID, UINT32 *, UINT_PTR *), (target, machine, read_cb, ctx, frames, trace));
    if (frames) *frames = 0;
    if (trace) *trace = 0;
    return E_NOTIMPL;
}
VX_EXPORT HRESULT WINAPI vx_RoInspectThreadErrorInfo(UINT_PTR target, USHORT machine, PVOID read_cb, PVOID ctx, UINT_PTR *info)
{
    VX_NATIVE_UPDATE(L"combase.dll", RoInspectThreadErrorInfo, HRESULT,
                     (UINT_PTR, USHORT, PVOID, PVOID, UINT_PTR *), (target, machine, read_cb, ctx, info));
    if (info) *info = 0;
    return E_NOTIMPL;
}
VX_EXPORT HRESULT WINAPI vx_RoResolveNamespace(void *name, void *win_meta, DWORD npkg, void *const *pkg_dirs,
                                              DWORD *nmeta, void ***meta_paths, DWORD *nsub, void ***sub_ns)
{
    VX_NATIVE_UPDATE(L"combase.dll", RoResolveNamespace, HRESULT,
                     (void *, void *, DWORD, void *const *, DWORD *, void ***, DWORD *, void ***),
                     (name, win_meta, npkg, pkg_dirs, nmeta, meta_paths, nsub, sub_ns));
    if (nmeta) *nmeta = 0;
    if (meta_paths) *meta_paths = NULL;
    if (nsub) *nsub = 0;
    if (sub_ns) *sub_ns = NULL;
    return (HRESULT)0x8000000FL;
}
VX_EXPORT HRESULT WINAPI vx_RoGetMetaDataFile(void *name, PVOID dispenser, void **path, PVOID *import, DWORD *token)
{
    VX_NATIVE_UPDATE(L"combase.dll", RoGetMetaDataFile, HRESULT,
                     (void *, PVOID, void **, PVOID *, DWORD *), (name, dispenser, path, import, token));
    if (path) *path = NULL;
    if (import) *import = NULL;
    if (token) *token = 0;
    return (HRESULT)0x8000000FL;
}
VX_EXPORT HRESULT WINAPI vx_CoRegisterActivationFilter(IUnknown *filter)
{
    VX_NATIVE_UPDATE(L"combase.dll", CoRegisterActivationFilter, HRESULT, (IUnknown *), (filter));
    return filter ? S_OK : E_INVALIDARG;
}
#endif

/* Windows 8's ole32 has these two beside combase; Windows 7's and Vista's
 * programs get combvx's under both names, so that a cookie from one works
 * with the other. Microsoft Learn: CoIncrementMTAUsage, combaseapi.h. */
VX_EXPORT HRESULT WINAPI vx_CoIncrementMTAUsage(HANDLE *cookie)
{
    static HRESULT (WINAPI * volatile p)(HANDLE *);
    if (!p) p = (HRESULT (WINAPI *)(HANDLE *))(void *)in_combase("CoIncrementMTAUsage");
    if (!p) { if (cookie) *cookie = NULL; return E_NOTIMPL; }
    return p(cookie);
}
VX_EXPORT HRESULT WINAPI vx_CoDecrementMTAUsage(HANDLE cookie)
{
    static HRESULT (WINAPI * volatile p)(HANDLE);
    if (!p) p = (HRESULT (WINAPI *)(HANDLE))(void *)in_combase("CoDecrementMTAUsage");
    return p ? p(cookie) : E_NOTIMPL;
}

/* ---- small ones ------------------------------------------------------------------ */
/* the clipboard, and which enterprise's data it is (Windows Information Protection,
 * Windows 10): nobody's here */
VX_EXPORT HRESULT WINAPI vx_OleGetClipboardWithEnterpriseInfo(IDataObject **data, PWSTR *enterprise, PWSTR *source, PWSTR *target, PWSTR *kind)
{
    VX_TRACE("OleGetClipboardWithEnterpriseInfo");
    if (enterprise) *enterprise = NULL;
    if (source) *source = NULL;
    if (target) *target = NULL;
    if (kind) *kind = NULL;
    return OleGetClipboard(data);
}
#if VX_OS < 602
/* the "priority events" of an app's window queue: there are no such queues here */
VX_EXPORT void WINAPI vx_CoHandlePriorityEventsFromMessagePump(void) { VX_TRACE("CoHandlePriorityEventsFromMessagePump"); }
#else
/* Windows 8.1's, for 8.0: forgets the thread's error; and tells Windows' crash report of
 * an error nobody handled, for which 8.0 has nobody to tell */
VX_EXPORT HRESULT WINAPI vx_RoClearError(void)
{
    VX_NATIVE_UPDATE(L"combase.dll", RoClearError, HRESULT, (void), ());
    VX_TRACE("RoClearError");
    SetErrorInfo(0, NULL);
    return S_OK;
}
VX_EXPORT HRESULT WINAPI vx_RoReportUnhandledError(void *info)
{
    VX_NATIVE_UPDATE(L"combase.dll", RoReportUnhandledError, HRESULT, (void *), (info));
    VX_TRACE("RoReportUnhandledError");
    return S_OK;
}
#endif
