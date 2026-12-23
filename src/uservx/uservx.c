/* uservx.dll - user32 companion for Windows Vista: DPI awareness (8.1/10),
 * touch, pointer and gesture input (7/8), display configuration (7). */
#include "../common/vx.h"
#include "../common/dpi.h"

/* ---- DPI ------------------------------------------------------------------- */
/* Pseudo handles defined by the SDK: -1 unaware, -2 system aware,
 * -3 per monitor, -4 per monitor v2, -5 unaware (GDI scaled). */
#define CTX(x) ((HANDLE)(LONG_PTR)(x))

static volatile LONG g_proc_ctx = 0;       /* 0 unset; -1..-5 once committed */
static volatile DWORD g_thread_tls = TLS_OUT_OF_INDEXES;

static DWORD thread_tls(void)
{
    DWORD idx = g_thread_tls;
    if (idx == TLS_OUT_OF_INDEXES) {
        DWORD alloc = TlsAlloc();
        if (alloc != TLS_OUT_OF_INDEXES) {
            if (InterlockedCompareExchange((volatile LONG *)&g_thread_tls, (LONG)alloc, (LONG)TLS_OUT_OF_INDEXES) != (LONG)TLS_OUT_OF_INDEXES)
                TlsFree(alloc);
        }
        idx = g_thread_tls;
    }
    return idx;
}

static int awareness_of(HANDLE ctx)
{
    switch ((LONG_PTR)ctx) {
    case -1: case -5: return 0;   /* DPI_AWARENESS_UNAWARE */
    case -2: return 1;            /* SYSTEM_AWARE */
    case -3: case -4: return 2;   /* PER_MONITOR_AWARE */
    }
    return -1;                    /* INVALID */
}

static HANDLE proc_ctx(void)
{
    LONG v = g_proc_ctx;
    if (v < 0) return CTX(v);
    return IsProcessDPIAware() ? CTX(-2) : CTX(-1);
}

static HANDLE current_ctx(void)
{
    DWORD tls = thread_tls();
    if (tls != TLS_OUT_OF_INDEXES) {
        LPVOID tv = TlsGetValue(tls);
        if (tv) return (HANDLE)tv;
    }
    return proc_ctx();
}

static UINT monitor_dpi(HWND h)
{
#if VX_OS >= 602
    if (VX_KUSER_NT_MINOR >= 3) {
        typedef HRESULT (WINAPI *gdm_t)(HMONITOR, int, UINT *, UINT *);
        static gdm_t volatile p_gdm;
        static LONG volatile done;
        if (!done) {
            HMODULE m = GetModuleHandleW(L"shcore.dll");
            if (!m) m = LoadLibraryW(L"shcore.dll");
            if (m) p_gdm = (gdm_t)GetProcAddress(m, "GetDpiForMonitor");
            InterlockedExchange(&done, 1);
        }
        if (p_gdm) {
            HMONITOR mon = MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST);
            UINT x = 0, y = 0;
            if (mon && SUCCEEDED(p_gdm(mon, 0, &x, &y)) && x) return x;
        }
    }
#else
    (void)h;
#endif
    return system_dpi();
}

VX_EXPORT UINT WINAPI vx_GetDpiForSystem(void) { VX_TRACE("GetDpiForSystem"); return awareness_of(current_ctx()) == 0 ? 96 : system_dpi(); }
VX_EXPORT UINT WINAPI vx_GetDpiForWindow(HWND h)
{
    VX_TRACE("GetDpiForWindow");
    if (!IsWindow(h)) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return 0; }
    if (awareness_of(current_ctx()) == 0) return 96;
    return monitor_dpi(h);
}
VX_EXPORT UINT WINAPI vx_GetSystemDpiForProcess(HANDLE p) { VX_TRACE("GetSystemDpiForProcess"); return awareness_of(proc_ctx()) == 0 ? 96 : system_dpi(); }
VX_EXPORT BOOL WINAPI vx_SetProcessDpiAwarenessContext(HANDLE ctx)
{
    LONG want = (LONG)(LONG_PTR)ctx, prev;
    VX_TRACE("SetProcessDpiAwarenessContext");
    int a = awareness_of(ctx);
    if (a < 0) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (vx_shim_off(VX_SHIM_NO_DPI)) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
    if (g_proc_ctx < 0 || (IsProcessDPIAware() && a == 0)) {
        SetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    prev = InterlockedCompareExchange(&g_proc_ctx, want, 0);
    if (prev != 0) { SetLastError(ERROR_ACCESS_DENIED); return FALSE; }
#if VX_OS >= 602
    /* On Windows 8.1+, preserve true per-monitor DPI awareness via native shcore!SetProcessDpiAwareness. */
    if (VX_KUSER_NT_MINOR >= 3 && a > 0) {
        typedef HRESULT (WINAPI *spda_fn)(int);
        spda_fn fn = (spda_fn)(void *)vx_native(L"shcore.dll", "SetProcessDpiAwareness");
        if (fn && SUCCEEDED(fn(a))) return TRUE;
    }
#endif
    if (a > 0) SetProcessDPIAware();
    return TRUE;
}
VX_EXPORT HANDLE WINAPI vx_GetThreadDpiAwarenessContext(void) { VX_TRACE("GetThreadDpiAwarenessContext"); return current_ctx(); }
VX_EXPORT HANDLE WINAPI vx_SetThreadDpiAwarenessContext(HANDLE ctx)
{
    DWORD tls;
    HANDLE old;
    VX_TRACE("SetThreadDpiAwarenessContext");
    if (awareness_of(ctx) < 0) { SetLastError(ERROR_INVALID_PARAMETER); return NULL; }
    old = current_ctx();
    tls = thread_tls();
    if (tls != TLS_OUT_OF_INDEXES) TlsSetValue(tls, ctx);
    return old;
}
VX_EXPORT HANDLE WINAPI vx_GetWindowDpiAwarenessContext(HWND h)
{
    VX_TRACE("GetWindowDpiAwarenessContext");
    if (!IsWindow(h)) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return NULL; }
    return current_ctx();
}
VX_EXPORT HANDLE WINAPI vx_GetDpiAwarenessContextForProcess(HANDLE p) { VX_TRACE("GetDpiAwarenessContextForProcess"); return proc_ctx(); }
VX_EXPORT int WINAPI vx_GetAwarenessFromDpiAwarenessContext(HANDLE ctx) { VX_TRACE("GetAwarenessFromDpiAwarenessContext"); return awareness_of(ctx); }
VX_EXPORT BOOL WINAPI vx_AreDpiAwarenessContextsEqual(HANDLE a, HANDLE b) { VX_TRACE("AreDpiAwarenessContextsEqual"); return a == b && awareness_of(a) >= 0; }
VX_EXPORT BOOL WINAPI vx_IsValidDpiAwarenessContext(HANDLE ctx) { VX_TRACE("IsValidDpiAwarenessContext"); return awareness_of(ctx) >= 0; }
VX_EXPORT UINT WINAPI vx_GetDpiFromDpiAwarenessContext(HANDLE ctx) { VX_TRACE("GetDpiFromDpiAwarenessContext"); int a = awareness_of(ctx); return a == 2 ? 0 : a == 1 ? system_dpi() : a == 0 ? 96 : 0; }
VX_EXPORT BOOL WINAPI vx_EnableNonClientDpiScaling(HWND h) { VX_TRACE("EnableNonClientDpiScaling"); return IsWindow(h); }
/* Win10 1803 mixed-DPI hosting / dialog DPI behavior APIs (used by Chromium/Electron/WebView2). */
VX_EXPORT int WINAPI vx_SetThreadDpiHostingBehavior(int v)
{
    VX_TRACE("SetThreadDpiHostingBehavior");
    if (v < 0 || v > 1) { SetLastError(ERROR_INVALID_PARAMETER); return -1; }
    return 0; /* DPI_HOSTING_BEHAVIOR_DEFAULT */
}
VX_EXPORT int WINAPI vx_GetThreadDpiHostingBehavior(void) { return 0; }
VX_EXPORT int WINAPI vx_GetWindowDpiHostingBehavior(HWND h) { return IsWindow(h) ? 0 : -1; }
VX_EXPORT BOOL WINAPI vx_SetDialogControlDpiChangeBehavior(HWND h, int mask, int vals) { (void)mask; (void)vals; return IsWindow(h); }
VX_EXPORT BOOL WINAPI vx_SetDialogDpiChangeBehavior(HWND h, int mask, int vals) { (void)mask; (void)vals; return IsWindow(h); }
/* (Windows 10 1703) the dialog's own behaviour on a DPI change: these Windows
 * never change a window's DPI, so it is the default (0) and the Set forms
 * above have nothing to keep */
VX_EXPORT int WINAPI vx_GetDialogControlDpiChangeBehavior(HWND h)
{
    if (!IsWindow(h)) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return 0; }
    return 0;   /* DCDC_DEFAULT */
}
VX_EXPORT int WINAPI vx_GetDialogDpiChangeBehavior(HWND h)
{
    if (!IsWindow(h)) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return 0; }
    return 0;   /* DDC_DEFAULT */
}
/* (Windows 10) the position of the last message before pointer prediction
 * moved it; nothing predicts here */
VX_EXPORT DWORD WINAPI vx_GetUnpredictedMessagePos(void)
{
    VX_TRACE("GetUnpredictedMessagePos");
    return GetMessagePos();
}
VX_EXPORT BOOL WINAPI vx_SetProcessDpiAwarenessInternal(int v)
{
#if VX_OS >= 602
    VX_NATIVE_UPDATE(L"user32.dll", SetProcessDpiAwarenessInternal, BOOL, (int v), (v));
#endif
    VX_TRACE("SetProcessDpiAwarenessInternal");
    if (v < 0 || v > 2) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (vx_shim_off(VX_SHIM_NO_DPI)) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
    if (g_proc_ctx < 0 || (IsProcessDPIAware() && v == 0)) { SetLastError(ERROR_ACCESS_DENIED); return FALSE; }
    if (InterlockedCompareExchange(&g_proc_ctx, v == 0 ? -1 : v == 1 ? -2 : -3, 0) != 0) { SetLastError(ERROR_ACCESS_DENIED); return FALSE; }
    if (v) SetProcessDPIAware();
    return TRUE;
}
VX_EXPORT BOOL WINAPI vx_GetProcessDpiAwarenessInternal(HANDLE p, int *v)
{
#if VX_OS >= 602
    VX_NATIVE_UPDATE(L"user32.dll", GetProcessDpiAwarenessInternal, BOOL, (HANDLE p, int *v), (p, v));
#endif
    VX_TRACE("GetProcessDpiAwarenessInternal");
    if (!v) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    *v = awareness_of(proc_ctx());
    return TRUE;
}

static BOOL is_size_metric(int i)
{
    static const BYTE m[] = { 2,3,4,5,6,7,8,9,10,11,12,13,14,15,20,21,28,29,30,31,32,33,34,35,36,37,38,39,
                              45,46,49,50,51,52,53,54,55,57,58,59,60,61,62,71,72,83,84,92 };
    unsigned k;
    for (k = 0; k < sizeof(m); k++) if (m[k] == i) return TRUE;
    return FALSE;
}

VX_EXPORT int WINAPI vx_GetSystemMetricsForDpi(int i, UINT dpi)
{
    VX_TRACE("GetSystemMetricsForDpi");
    if (!dpi) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    int v = GetSystemMetrics(i);
    UINT s = system_dpi();
    if (dpi == s || !is_size_metric(i)) return v;
    return MulDiv(v, dpi, s);
}

/* Windows 10's ...ForDpi: the system DPI's answer, its sizes scaled to the
 * DPI asked for (Vista and 7 have one DPI for everything) */
static int at_dpi(int v, UINT dpi) { UINT s = system_dpi(); return dpi && dpi != s ? MulDiv(v, (int)dpi, (int)s) : v; }

VX_EXPORT BOOL WINAPI vx_AdjustWindowRectExForDpi(LPRECT rc, DWORD style, BOOL menu, DWORD ex, UINT dpi)
{
    VX_TRACE("AdjustWindowRectExForDpi");
    RECT r;
    if (!rc || !dpi) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    r = *rc;
    if (!AdjustWindowRectEx(&r, style, menu, ex)) return FALSE;
    /* the frame (what was added on each side), at that DPI */
    rc->left -= at_dpi(rc->left - r.left, dpi);
    rc->top -= at_dpi(rc->top - r.top, dpi);
    rc->right += at_dpi(r.right - rc->right, dpi);
    rc->bottom += at_dpi(r.bottom - rc->bottom, dpi);
    return TRUE;
}

static void font_at(LOGFONTW *f, UINT dpi) { f->lfHeight = at_dpi(f->lfHeight, dpi); }

/* Microsoft Learn: only SPI_GETICONTITLELOGFONT, SPI_GETICONMETRICS and
 * SPI_GETNONCLIENTMETRICS are valid here; anything else fails */
VX_EXPORT BOOL WINAPI vx_SystemParametersInfoForDpi(UINT a, UINT p, PVOID pv, UINT ini, UINT dpi)
{
    VX_TRACE("SystemParametersInfoForDpi");
    if (!dpi || (a != SPI_GETICONTITLELOGFONT && a != SPI_GETICONMETRICS && a != SPI_GETNONCLIENTMETRICS)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (!SystemParametersInfoW(a, p, pv, ini)) return FALSE;
    if (a == SPI_GETICONTITLELOGFONT) font_at(pv, dpi);
    else if (a == SPI_GETICONMETRICS) {
        ICONMETRICSW *m = pv;
        m->iHorzSpacing = at_dpi(m->iHorzSpacing, dpi);
        m->iVertSpacing = at_dpi(m->iVertSpacing, dpi);
        font_at(&m->lfFont, dpi);
    } else {
        NONCLIENTMETRICSW *m = pv;
        m->iBorderWidth = at_dpi(m->iBorderWidth, dpi);
        m->iScrollWidth = at_dpi(m->iScrollWidth, dpi);
        m->iScrollHeight = at_dpi(m->iScrollHeight, dpi);
        m->iCaptionWidth = at_dpi(m->iCaptionWidth, dpi);
        m->iCaptionHeight = at_dpi(m->iCaptionHeight, dpi);
        m->iSmCaptionWidth = at_dpi(m->iSmCaptionWidth, dpi);
        m->iSmCaptionHeight = at_dpi(m->iSmCaptionHeight, dpi);
        m->iMenuWidth = at_dpi(m->iMenuWidth, dpi);
        m->iMenuHeight = at_dpi(m->iMenuHeight, dpi);
        font_at(&m->lfCaptionFont, dpi);
        font_at(&m->lfSmCaptionFont, dpi);
        font_at(&m->lfMenuFont, dpi);
        font_at(&m->lfStatusFont, dpi);
        font_at(&m->lfMessageFont, dpi);
        if (m->cbSize >= sizeof(NONCLIENTMETRICSW)) m->iPaddedBorderWidth = at_dpi(m->iPaddedBorderWidth, dpi);
    }
    return TRUE;
}

VX_EXPORT BOOL WINAPI vx_LogicalToPhysicalPointForPerMonitorDPI(HWND h, LPPOINT pt)
{
#if VX_OS >= 602
    VX_NATIVE_UPDATE(L"user32.dll", LogicalToPhysicalPointForPerMonitorDPI, BOOL, (HWND h, LPPOINT pt), (h, pt));
#endif
    VX_TRACE("LogicalToPhysicalPointForPerMonitorDPI");
    if (!IsWindow(h)) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return FALSE; }
    if (!pt) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    return LogicalToPhysicalPoint(h, pt);
}

VX_EXPORT BOOL WINAPI vx_PhysicalToLogicalPointForPerMonitorDPI(HWND h, LPPOINT pt)
{
#if VX_OS >= 602
    VX_NATIVE_UPDATE(L"user32.dll", PhysicalToLogicalPointForPerMonitorDPI, BOOL, (HWND h, LPPOINT pt), (h, pt));
#endif
    VX_TRACE("PhysicalToLogicalPointForPerMonitorDPI");
    if (!IsWindow(h)) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return FALSE; }
    if (!pt) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    return PhysicalToLogicalPoint(h, pt);
}

/* ---- message filter (Windows 7) ------------------------------------------ */
typedef struct { DWORD cbSize, ExtStatus; } VX_CHANGEFILTERSTRUCT;
#if VX_OS < 601   /* Windows 7 and later have it: their .def forwards there */
VX_EXPORT BOOL WINAPI vx_ChangeWindowMessageFilterEx(HWND h, UINT msg, DWORD action, VX_CHANGEFILTERSTRUCT *s)
{
    VX_TRACE("ChangeWindowMessageFilterEx");
    if (s) s->ExtStatus = 0;
    if (action == 0) return TRUE;                       /* MSGFLT_RESET */
    return ChangeWindowMessageFilter(msg, action == 1 ? MSGFLT_ADD : MSGFLT_REMOVE);
}
#endif

/* ---- touch / gesture / pointer input: Vista has none, so report "no
 * touch hardware" in the ways programs already handle. ---------------------- */
#if VX_OS < 601   /* Windows 7 and later have it: their .def forwards there */
/* Vista knows no touch windows and never sends WM_TOUCH or WM_GESTURE (and says
 * so: GetSystemMetrics(SM_DIGITIZER) is 0): registering for what never comes
 * changes nothing, and many programs take a refusal for an error. */
VX_EXPORT BOOL WINAPI vx_RegisterTouchWindow(HWND h, ULONG f) { VX_TRACE("RegisterTouchWindow"); return TRUE; }
VX_EXPORT BOOL WINAPI vx_UnregisterTouchWindow(HWND h) { VX_TRACE("UnregisterTouchWindow"); return TRUE; }
VX_EXPORT BOOL WINAPI vx_IsTouchWindow(HWND h, PULONG f) { VX_TRACE("IsTouchWindow"); if (f) *f = 0; return FALSE; }
VX_EXPORT BOOL WINAPI vx_GetTouchInputInfo(HANDLE h, UINT n, PVOID in, int sz) { VX_TRACE("GetTouchInputInfo"); SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
VX_EXPORT BOOL WINAPI vx_CloseTouchInputHandle(HANDLE h) { VX_TRACE("CloseTouchInputHandle"); return TRUE; }
VX_EXPORT BOOL WINAPI vx_GetGestureInfo(HANDLE h, PVOID g) { VX_TRACE("GetGestureInfo"); SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
VX_EXPORT BOOL WINAPI vx_GetGestureExtraArgs(HANDLE h, UINT n, PBYTE b) { VX_TRACE("GetGestureExtraArgs"); SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
VX_EXPORT BOOL WINAPI vx_CloseGestureInfoHandle(HANDLE h) { VX_TRACE("CloseGestureInfoHandle"); return TRUE; }
VX_EXPORT BOOL WINAPI vx_SetGestureConfig(HWND h, DWORD r, UINT n, PVOID c, UINT sz) { VX_TRACE("SetGestureConfig"); return TRUE; }
VX_EXPORT BOOL WINAPI vx_GetGestureConfig(HWND h, DWORD r, DWORD f, PUINT n, PVOID c, UINT sz) { VX_TRACE("GetGestureConfig"); if (n) *n = 0; return TRUE; }
#endif
VX_EXPORT BOOL WINAPI vx_EnableMouseInPointer(BOOL on) { VX_TRACE("EnableMouseInPointer"); if (on) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; } return TRUE; }
VX_EXPORT BOOL WINAPI vx_IsMouseInPointerEnabled(void) { VX_TRACE("IsMouseInPointerEnabled"); return FALSE; }
VX_EXPORT BOOL WINAPI vx_GetPointerType(UINT32 id, int *t) { VX_TRACE("GetPointerType"); SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
VX_EXPORT BOOL WINAPI vx_GetPointerInfo(UINT32 id, PVOID i) { VX_TRACE("GetPointerInfo"); SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
VX_EXPORT BOOL WINAPI vx_GetPointerInfoHistory(UINT32 id, UINT32 *n, PVOID i) { VX_TRACE("GetPointerInfoHistory"); SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
VX_EXPORT BOOL WINAPI vx_GetPointerFrameInfo(UINT32 id, UINT32 *n, PVOID i) { VX_TRACE("GetPointerFrameInfo"); SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
VX_EXPORT BOOL WINAPI vx_GetPointerFrameInfoHistory(UINT32 id, UINT32 *e, UINT32 *n, PVOID i) { VX_TRACE("GetPointerFrameInfoHistory"); SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
VX_EXPORT BOOL WINAPI vx_GetPointerFrameTouchInfoHistory(UINT32 id, UINT32 *e, UINT32 *n, PVOID i) { VX_TRACE("GetPointerFrameTouchInfoHistory"); SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
VX_EXPORT BOOL WINAPI vx_GetPointerPenInfoHistory(UINT32 id, UINT32 *e, PVOID i) { VX_TRACE("GetPointerPenInfoHistory"); SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
VX_EXPORT BOOL WINAPI vx_GetPointerTouchInfo(UINT32 id, PVOID i) { VX_TRACE("GetPointerTouchInfo"); SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
VX_EXPORT BOOL WINAPI vx_GetPointerTouchInfoHistory(UINT32 id, UINT32 *n, PVOID i) { VX_TRACE("GetPointerTouchInfoHistory"); SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
VX_EXPORT BOOL WINAPI vx_GetPointerFrameTouchInfo(UINT32 id, UINT32 *n, PVOID i) { VX_TRACE("GetPointerFrameTouchInfo"); SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
VX_EXPORT BOOL WINAPI vx_GetPointerPenInfo(UINT32 id, PVOID i) { VX_TRACE("GetPointerPenInfo"); SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
VX_EXPORT BOOL WINAPI vx_GetPointerFramePenInfo(UINT32 id, UINT32 *n, PVOID i) { VX_TRACE("GetPointerFramePenInfo"); SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
VX_EXPORT BOOL WINAPI vx_GetPointerDevices(UINT32 *n, PVOID d) { VX_TRACE("GetPointerDevices"); if (n) *n = 0; return TRUE; }
VX_EXPORT BOOL WINAPI vx_GetPointerDevice(HANDLE h, PVOID d) { VX_TRACE("GetPointerDevice"); SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
VX_EXPORT BOOL WINAPI vx_GetPointerDeviceRects(HANDLE h, RECT *a, RECT *b) { VX_TRACE("GetPointerDeviceRects"); SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
VX_EXPORT BOOL WINAPI vx_RegisterPointerDeviceNotifications(HWND h, BOOL r) { VX_TRACE("RegisterPointerDeviceNotifications"); return TRUE; }
VX_EXPORT BOOL WINAPI vx_RegisterPointerInputTarget(HWND h, int t) { VX_TRACE("RegisterPointerInputTarget"); SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
VX_EXPORT BOOL WINAPI vx_UnregisterPointerInputTarget(HWND h, int t) { VX_TRACE("UnregisterPointerInputTarget"); return TRUE; }
VX_EXPORT BOOL WINAPI vx_SkipPointerFrameMessages(UINT32 id) { VX_TRACE("SkipPointerFrameMessages"); return TRUE; }
VX_EXPORT BOOL WINAPI vx_InitializeTouchInjection(UINT32 n, DWORD m) { VX_TRACE("InitializeTouchInjection"); SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
VX_EXPORT BOOL WINAPI vx_InjectTouchInput(UINT32 n, PVOID c) { VX_TRACE("InjectTouchInput"); SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
/* the rings and ripples Windows 8 draws for touch and pen: none are drawn here,
 * so switching them off (what programs do) is already so */
VX_EXPORT BOOL WINAPI vx_SetWindowFeedbackSetting(HWND h, int f, DWORD fl, UINT32 sz, const void *c) { VX_TRACE("SetWindowFeedbackSetting"); return TRUE; }
VX_EXPORT BOOL WINAPI vx_GetWindowFeedbackSetting(HWND h, int f, DWORD fl, UINT32 *sz, void *c) { VX_TRACE("GetWindowFeedbackSetting"); SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }

typedef struct { int deviceType; int originId; } VX_INPUT_MESSAGE_SOURCE;
VX_EXPORT BOOL WINAPI vx_GetCurrentInputMessageSource(VX_INPUT_MESSAGE_SOURCE *s) { VX_TRACE("GetCurrentInputMessageSource"); if (!s) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; } s->deviceType = 0; s->originId = 0; return TRUE; }
VX_EXPORT BOOL WINAPI vx_GetCIMSSM(VX_INPUT_MESSAGE_SOURCE *s) { VX_TRACE("GetCIMSSM"); if (!s) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; } s->deviceType = 0; s->originId = 0; return TRUE; }

/* ---- making a window ---------------------------------------------------------
 * Two extended styles of Windows 8 make Vista's CreateWindowEx fail with error 87
 * (measured), and Chromium asks for both when it is told Windows 11:
 *   WS_EX_NOREDIRECTIONBITMAP (0x00200000, "no redirection surface"): its main
 *     window;
 *   WS_EX_LAYERED on a child window ("Windows 8: ... supported for top-level
 *     windows and child windows. Previous Windows versions support WS_EX_LAYERED
 *     only for top-level windows": Microsoft Learn, "Extended Window Styles"):
 *     the window its GPU process puts into the main one.
 * Chromium stops at its own check when a window is not made: VS Code ended after
 * 0.2 s, told Windows 10 it ran. Without them the window is one as every window
 * on this Windows is. */
#if VX_OS < 602
#define NO_REDIRECTION 0x00200000

static DWORD old_ex_style(DWORD ex, DWORD style)
{
    if (ex & NO_REDIRECTION) { VX_TRACE("CreateWindowEx: without WS_EX_NOREDIRECTIONBITMAP"); ex &= ~NO_REDIRECTION; }
    if ((ex & WS_EX_LAYERED) && (style & WS_CHILD)) { VX_TRACE("CreateWindowEx: a child window, not layered"); ex &= ~WS_EX_LAYERED; }
    return ex;
}

VX_EXPORT HWND WINAPI vx_CreateWindowExW(DWORD ex, LPCWSTR cls, LPCWSTR name, DWORD style, int x, int y, int w, int h,
                                         HWND parent, HMENU menu, HINSTANCE inst, LPVOID param)
{
    return CreateWindowExW(old_ex_style(ex, style), cls, name, style, x, y, w, h, parent, menu, inst, param);
}

VX_EXPORT HWND WINAPI vx_CreateWindowExA(DWORD ex, LPCSTR cls, LPCSTR name, DWORD style, int x, int y, int w, int h,
                                         HWND parent, HMENU menu, HINSTANCE inst, LPVOID param)
{
    return CreateWindowExA(old_ex_style(ex, style), cls, name, style, x, y, w, h, parent, menu, inst, param);
}

/* ---- text streamed into a rich edit control ------------------------------------
 * Vista's and 7's Msftedit.dll (5.41) stops EM_STREAMIN at the control's text
 * limit: dwError 0x80030070 ("medium full"), the rest of the text missing. That
 * limit is 32,767 characters at first and 65,536 after EM_LIMITTEXT 0. Windows 8's
 * and 8.1's (6.2, 6.3) take all of it and raise the limit to its length (measured
 * on all four, tests/vm/richtest.c). The Rockstar Games Launcher's installer shows its
 * 77,000 characters of terms this way and gives up on the error. */
#define EM_GETLIMITTEXT_   0x00D5                   /* (winuser.h; this control does not know the older WM_USER + 37) */
#define EM_EXLIMITTEXT_    (WM_USER + 53)
#define EM_STREAMIN_       (WM_USER + 73)
#define EM_GETTEXTLENGTHEX_ (WM_USER + 95)

static BOOL own_richedit50(HWND h)
{
    WCHAR cls[16];
    DWORD pid = 0;
    /* (the numbers above mean something else to every other window; and the
     * callback's address is only good in this process) */
    return GetWindowThreadProcessId(h, &pid) && pid == GetCurrentProcessId() && GetClassNameW(h, cls, 16) && !vx_wcsicmp(cls, L"RICHEDIT50W");
}

typedef LRESULT (WINAPI *send_fn)(HWND, UINT, WPARAM, LPARAM);

static LRESULT stream_in(send_fn send, HWND h, WPARAM format, LPARAM stream)
{
    struct { DWORD flags; UINT codepage; } gl = { 0x0A /* GTL_PRECISE | GTL_NUMCHARS */, 1200 };
    LRESULT limit = send(h, EM_GETLIMITTEXT_, 0, 0), r, len;
    if (limit >= 0x10000000) return send(h, EM_STREAMIN_, format, stream);
    send(h, EM_EXLIMITTEXT_, 0, 0x10000000);
    r = send(h, EM_STREAMIN_, format, stream);
    len = send(h, EM_GETTEXTLENGTHEX_, (WPARAM)&gl, 0);
    if (len > limit) VX_TRACE("EM_STREAMIN: more text than the control's limit, taken as Windows 8 does");
    send(h, EM_EXLIMITTEXT_, 0, len > limit ? len : limit);
    return r;
}

VX_EXPORT LRESULT WINAPI vx_SendMessageW(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == EM_STREAMIN_ && own_richedit50(h)) return stream_in(SendMessageW, h, w, l);
    return SendMessageW(h, m, w, l);
}

VX_EXPORT LRESULT WINAPI vx_SendMessageA(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == EM_STREAMIN_ && own_richedit50(h)) return stream_in(SendMessageA, h, w, l);
    return SendMessageA(h, m, w, l);
}

VX_EXPORT LRESULT WINAPI vx_SendDlgItemMessageW(HWND dlg, int id, UINT m, WPARAM w, LPARAM l)
{
    HWND h;
    if (m == EM_STREAMIN_ && (h = GetDlgItem(dlg, id)) && own_richedit50(h)) return stream_in(SendMessageW, h, w, l);
    return SendDlgItemMessageW(dlg, id, m, w, l);
}

VX_EXPORT LRESULT WINAPI vx_SendDlgItemMessageA(HWND dlg, int id, UINT m, WPARAM w, LPARAM l)
{
    HWND h;
    if (m == EM_STREAMIN_ && (h = GetDlgItem(dlg, id)) && own_richedit50(h)) return stream_in(SendMessageA, h, w, l);
    return SendDlgItemMessageA(dlg, id, m, w, l);
}

VX_EXPORT LONG WINAPI vx_SetWindowLongW(HWND h, int idx, LONG val)
{
    if (idx == GWL_EXSTYLE && IsWindow(h))
        val = (LONG)old_ex_style((DWORD)val, (DWORD)GetWindowLongW(h, GWL_STYLE));
    return SetWindowLongW(h, idx, val);
}

VX_EXPORT LONG WINAPI vx_SetWindowLongA(HWND h, int idx, LONG val)
{
    if (idx == GWL_EXSTYLE && IsWindow(h))
        val = (LONG)old_ex_style((DWORD)val, (DWORD)GetWindowLongA(h, GWL_STYLE));
    return SetWindowLongA(h, idx, val);
}

#ifdef _WIN64
VX_EXPORT LONG_PTR WINAPI vx_SetWindowLongPtrW(HWND h, int idx, LONG_PTR val)
{
    if (idx == GWL_EXSTYLE && IsWindow(h))
        val = (LONG_PTR)old_ex_style((DWORD)val, (DWORD)GetWindowLongW(h, GWL_STYLE));
    return SetWindowLongPtrW(h, idx, val);
}

VX_EXPORT LONG_PTR WINAPI vx_SetWindowLongPtrA(HWND h, int idx, LONG_PTR val)
{
    if (idx == GWL_EXSTYLE && IsWindow(h))
        val = (LONG_PTR)old_ex_style((DWORD)val, (DWORD)GetWindowLongA(h, GWL_STYLE));
    return SetWindowLongPtrA(h, idx, val);
}
#endif
#endif

typedef struct { DWORD Attrib; PVOID pvData; SIZE_T cbData; } VX_WINCOMPATTRDATA;

/* Undocumented (Windows 7 on): Windows' own answer where it has the function. An
 * attribute it does not know (the accent policy of Windows 10: acrylic, blur;
 * dark mode) is refused, as Windows refuses it: a program that is told its
 * window is see-through paints it so, and gets a black one. */
VX_EXPORT BOOL WINAPI vx_SetWindowCompositionAttribute(HWND h, VX_WINCOMPATTRDATA *d)
{
#if VX_OS >= 601
    VX_NATIVE_UPDATE(L"user32.dll", SetWindowCompositionAttribute, BOOL, (HWND, VX_WINCOMPATTRDATA *), (h, d));
#endif
    VX_TRACE("SetWindowCompositionAttribute: refused");
    SetLastError(IsWindow(h) ? ERROR_INVALID_PARAMETER : ERROR_INVALID_WINDOW_HANDLE);
    return FALSE;
}

VX_EXPORT BOOL WINAPI vx_GetWindowCompositionAttribute(HWND h, VX_WINCOMPATTRDATA *d)
{
#if VX_OS >= 601
    VX_NATIVE_UPDATE(L"user32.dll", GetWindowCompositionAttribute, BOOL, (HWND, VX_WINCOMPATTRDATA *), (h, d));
#endif
    VX_TRACE("GetWindowCompositionAttribute: refused");
    SetLastError(IsWindow(h) ? ERROR_INVALID_PARAMETER : ERROR_INVALID_WINDOW_HANDLE);
    return FALSE;
}

/* ---- display / window ------------------------------------------------------ */
VX_EXPORT BOOL WINAPI vx_SetDisplayAutoRotationPreferences(int o) { VX_TRACE("SetDisplayAutoRotationPreferences"); return TRUE; }
VX_EXPORT BOOL WINAPI vx_GetDisplayAutoRotationPreferences(int *o) { VX_TRACE("GetDisplayAutoRotationPreferences"); if (!o) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; } *o = 0; return TRUE; }
VX_EXPORT BOOL WINAPI vx_GetAutoRotationState(int *s) { VX_TRACE("GetAutoRotationState"); if (!s) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; } *s = 0x10; /* AR_NOSENSOR */ return TRUE; }
/* Suspend/resume notifications (Windows 8). Vista and 7 broadcast them
 * (WM_POWERBROADCAST) to every top-level window, so a top-level window needs
 * nothing more. The callback form, and a window that gets no broadcasts
 * (message-only or a child), go to kernelvx's notification window, which
 * calls the callback or passes the message on. */
typedef ULONG (CALLBACK *sr_cb)(PVOID, ULONG, PVOID);
typedef struct { sr_cb cb; PVOID ctx; } VX_SR_PARAMS;
static BYTE g_toplevel_reg;         /* the handle for a top-level window's registration */

static ULONG CALLBACK forward_to_window(PVOID ctx, ULONG type, PVOID setting)
{
    SendNotifyMessageW((HWND)ctx, WM_POWERBROADCAST, type, 0);
    return 0;
}

static FARPROC kvx(const char *name)
{
    HMODULE k = GetModuleHandleW(L"kernelvx.dll");
    if (!k) {                                   /* System32's (VistaExt's), never another file of that name */
        WCHAR p[MAX_PATH];
        UINT n = GetSystemDirectoryW(p, MAX_PATH);
        if (n && n < MAX_PATH - 16) { vx_wcscatn(p, L"\\kernelvx.dll", MAX_PATH); k = LoadLibraryW(p); }
    }
    return k ? GetProcAddress(k, name) : NULL;
}

VX_EXPORT HANDLE WINAPI vx_RegisterSuspendResumeNotification(HANDLE r, DWORD f)
{
    VX_TRACE("RegisterSuspendResumeNotification");
    DWORD (WINAPI *reg)(PVOID, PVOID *) = (DWORD (WINAPI *)(PVOID, PVOID *))(void *)kvx("VxSuspendResumeRegister");
    VX_SR_PARAMS fw, *p = r;
    PVOID h = NULL;
    DWORD e;
    if (f == 0 /* DEVICE_NOTIFY_WINDOW_HANDLE */) {
        if (!IsWindow((HWND)r)) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return NULL; }
        if (GetAncestor((HWND)r, GA_PARENT) == GetDesktopWindow()) return (HANDLE)&g_toplevel_reg;
        fw.cb = forward_to_window;
        fw.ctx = r;
        p = &fw;
    } else if (f != 2 /* DEVICE_NOTIFY_CALLBACK */ || !p || !p->cb) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    if (!reg) { SetLastError(ERROR_NOT_SUPPORTED); return NULL; }
    if ((e = reg(p, &h))) { SetLastError(e); return NULL; }
    return h;
}

VX_EXPORT BOOL WINAPI vx_UnregisterSuspendResumeNotification(HANDLE h)
{
    VX_TRACE("UnregisterSuspendResumeNotification");
    DWORD (WINAPI *unreg)(PVOID) = (DWORD (WINAPI *)(PVOID))(void *)kvx("VxSuspendResumeUnregister");
    DWORD e;
    if (h == (HANDLE)&g_toplevel_reg) return TRUE;
    if (!h || !unreg) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
    if ((e = unreg(h))) { SetLastError(e); return FALSE; }
    return TRUE;
}
#if VX_OS < 601   /* Windows 7 and later have it: their .def forwards there */
/* Keeping a window out of screen captures (Windows 7, with desktop
 * composition): Vista cannot, so asking for it fails, as on Windows 7 with
 * composition off. A program (a password manager, a messenger's "screen
 * security") must not believe its window is hidden from captures when it is
 * not. WDA_NONE, the state every window has here, succeeds. */
VX_EXPORT BOOL WINAPI vx_SetWindowDisplayAffinity(HWND h, DWORD a)
{
    VX_TRACE("SetWindowDisplayAffinity");
    if (!IsWindow(h)) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return FALSE; }
    if (a == 0 /* WDA_NONE */) return TRUE;
    SetLastError(a == 1 /* WDA_MONITOR */ || a == 0x11 /* WDA_EXCLUDEFROMCAPTURE */ ? ERROR_NOT_SUPPORTED : ERROR_INVALID_PARAMETER);
    return FALSE;
}
VX_EXPORT BOOL WINAPI vx_GetWindowDisplayAffinity(HWND h, DWORD *a)
{
    VX_TRACE("GetWindowDisplayAffinity");
    if (!a) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (!IsWindow(h)) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return FALSE; }
    *a = 0;
    return TRUE;
}
#endif
VX_EXPORT BOOL WINAPI vx_IsImmersiveProcess(HANDLE p) { VX_TRACE("IsImmersiveProcess"); return FALSE; }
VX_EXPORT BOOL WINAPI vx_IsWindowArranged(HWND h) { VX_TRACE("IsWindowArranged"); return FALSE; }
VX_EXPORT UINT_PTR WINAPI vx_SetCoalescableTimer(HWND h, UINT_PTR id, UINT ms, TIMERPROC fn, ULONG tol) { VX_TRACE("SetCoalescableTimer"); return SetTimer(h, id, ms, fn); }

/* CalculatePopupWindowPosition (Windows 7): place the popup at the anchor,
 * flipped and clamped to stay on the anchor's monitor. */
#if VX_OS < 601   /* Windows 7 and later have it: their .def forwards there */
VX_EXPORT BOOL WINAPI vx_CalculatePopupWindowPosition(const POINT *anchor, const SIZE *size, UINT flags, RECT *exclude, RECT *out)
{
    VX_TRACE("CalculatePopupWindowPosition");
    MONITORINFO mi;
    HMONITOR mon;
    LONG x, y;
    if (!anchor || !size || !out) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    mon = MonitorFromPoint(*anchor, MONITOR_DEFAULTTONEAREST);
    x = anchor->x; y = anchor->y;
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(mon, &mi)) return FALSE;
    if (flags & TPM_RIGHTALIGN) x -= size->cx; else if (flags & TPM_CENTERALIGN) x -= size->cx / 2;
    if (flags & TPM_BOTTOMALIGN) y -= size->cy; else if (flags & TPM_VCENTERALIGN) y -= size->cy / 2;
    if (x + size->cx > mi.rcWork.right) x = mi.rcWork.right - size->cx;
    if (y + size->cy > mi.rcWork.bottom) {
        y = anchor->y - size->cy;
        if (y < mi.rcWork.top) y = mi.rcWork.top;
    }
    if (x < mi.rcWork.left) x = mi.rcWork.left;
    if (y < mi.rcWork.top) y = mi.rcWork.top;
    out->left = x; out->top = y; out->right = x + size->cx; out->bottom = y + size->cy;
    if (exclude) {
        /* not over the excluded rectangle (the button that opened it): below
         * it, else above, else beside it, wherever it fits the work area */
        RECT t;
        if (IntersectRect(&t, out, exclude)) {
            if (exclude->bottom + size->cy <= mi.rcWork.bottom) y = exclude->bottom;
            else if (exclude->top - size->cy >= mi.rcWork.top) y = exclude->top - size->cy;
            else if (exclude->right + size->cx <= mi.rcWork.right) x = exclude->right;
            else if (exclude->left - size->cx >= mi.rcWork.left) x = exclude->left - size->cx;
            out->left = x; out->top = y; out->right = x + size->cx; out->bottom = y + size->cy;
        }
    }
    return TRUE;
}
#endif

/* ---- Touch hit-testing & WM_POINTER extensions (Win8 / Win8.1 / Win10) ---- */
#if VX_OS < 602
typedef struct {
    UINT32 pointerId;
    POINT point;
    RECT boundingBox;
    RECT nonOccludedBoundingBox;
    UINT32 orientation;
} VX_TOUCH_HIT_TESTING_INPUT;

typedef struct {
    UINT16 score;
    POINT adjustedPoint;
} VX_TOUCH_HIT_TESTING_PROXIMITY_EVALUATION;

VX_EXPORT BOOL WINAPI vx_RegisterTouchHitTestingWindow(HWND h, ULONG value)
{
    VX_TRACE("RegisterTouchHitTestingWindow");
    (void)value;
    if (!IsWindow(h)) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return FALSE; }
    return TRUE;
}

VX_EXPORT BOOL WINAPI vx_EvaluateProximityToRect(const RECT *box, const VX_TOUCH_HIT_TESTING_INPUT *in,
                                                 VX_TOUCH_HIT_TESTING_PROXIMITY_EVALUATION *eval)
{
    LONG cx, cy;
    VX_TRACE("EvaluateProximityToRect");
    if (!box || !in || !eval) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    cx = in->point.x < box->left ? box->left : (in->point.x > box->right ? box->right : in->point.x);
    cy = in->point.y < box->top ? box->top : (in->point.y > box->bottom ? box->bottom : in->point.y);
    eval->adjustedPoint.x = cx;
    eval->adjustedPoint.y = cy;
    eval->score = (cx == in->point.x && cy == in->point.y) ? 0 : 4095;
    return TRUE;
}

VX_EXPORT BOOL WINAPI vx_EvaluateProximityToPolygon(UINT32 n, const POINT *pts,
                                                    const VX_TOUCH_HIT_TESTING_INPUT *in,
                                                    VX_TOUCH_HIT_TESTING_PROXIMITY_EVALUATION *eval)
{
    RECT box;
    UINT32 i;
    VX_TRACE("EvaluateProximityToPolygon");
    if (!n || !pts || !in || !eval) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    box.left = box.right = pts[0].x;
    box.top = box.bottom = pts[0].y;
    for (i = 1; i < n; i++) {
        if (pts[i].x < box.left) box.left = pts[i].x;
        if (pts[i].x > box.right) box.right = pts[i].x;
        if (pts[i].y < box.top) box.top = pts[i].y;
        if (pts[i].y > box.bottom) box.bottom = pts[i].y;
    }
    return vx_EvaluateProximityToRect(&box, in, eval);
}

VX_EXPORT LRESULT WINAPI vx_PackTouchHitTestingProximityEvaluation(const VX_TOUCH_HIT_TESTING_INPUT *in,
                                                                   const VX_TOUCH_HIT_TESTING_PROXIMITY_EVALUATION *eval)
{
    LONG dx, dy;
    VX_TRACE("PackTouchHitTestingProximityEvaluation");
    if (!in || !eval) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    dx = eval->adjustedPoint.x - in->point.x;
    dy = eval->adjustedPoint.y - in->point.y;
    if (dx < -2048) dx = -2048; else if (dx > 2047) dx = 2047;
    if (dy < -2048) dy = -2048; else if (dy > 2047) dy = 2047;
    return (LRESULT)((((ULONG)(eval->score & 0xFFFu)) << 20) |
                     (((ULONG)(dx & 0xFFFu)) << 8) |
                     ((ULONG)(dy & 0xFFu)));
}

VX_EXPORT BOOL WINAPI vx_GetRawPointerDeviceData(UINT32 pid, UINT32 hist, UINT32 props, const void *prop_arr, LONG *vals)
{
    VX_TRACE("GetRawPointerDeviceData");
    (void)pid; (void)hist; (void)props; (void)prop_arr; (void)vals;
    SetLastError(ERROR_NO_DATA);
    return FALSE;
}

VX_EXPORT BOOL WINAPI vx_GetPointerDeviceProperties(HANDLE dev, UINT32 *cnt, PVOID props)
{
    VX_TRACE("GetPointerDeviceProperties");
    (void)dev; (void)props;
    if (!cnt) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    *cnt = 0;
    SetLastError(ERROR_NOT_FOUND);
    return FALSE;
}

VX_EXPORT BOOL WINAPI vx_GetPointerFramePenInfoHistory(UINT32 pid, UINT32 *entries, UINT32 *ptrs, PVOID pen_info)
{
    VX_TRACE("GetPointerFramePenInfoHistory");
    (void)pid; (void)pen_info;
    if (!entries || !ptrs) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    *entries = 0; *ptrs = 0;
    SetLastError(ERROR_NO_DATA);
    return FALSE;
}

VX_EXPORT BOOL WINAPI vx_GetPointerDeviceCursors(HANDLE dev, UINT32 *cnt, PVOID cursors)
{
    VX_TRACE("GetPointerDeviceCursors");
    (void)dev; (void)cursors;
    if (!cnt) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    *cnt = 0;
    SetLastError(ERROR_NOT_FOUND);
    return FALSE;
}

VX_EXPORT BOOL WINAPI vx_GetPointerCursorId(UINT32 pid, UINT32 *cid)
{
    VX_TRACE("GetPointerCursorId");
    (void)pid;
    if (!cid) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    *cid = 0;
    SetLastError(ERROR_NO_DATA);
    return FALSE;
}

VX_EXPORT BOOL WINAPI vx_GetWindowBand(HWND h, PDWORD band)
{
    VX_TRACE("GetWindowBand");
    if (!band) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (!IsWindow(h)) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return FALSE; }
    *band = 1; /* ZBID_DESKTOP */
    return TRUE;
}
#endif

VX_EXPORT BOOL WINAPI vx_GetPointerInputTransform(UINT32 pid, UINT32 hist, PVOID transform)
{
#if VX_OS >= 602
    VX_NATIVE_UPDATE(L"user32.dll", GetPointerInputTransform, BOOL, (UINT32, UINT32, PVOID), (pid, hist, transform));
#endif
    VX_TRACE("GetPointerInputTransform");
    (void)pid; (void)hist; (void)transform;
    SetLastError(ERROR_NO_DATA);
    return FALSE;
}

VX_EXPORT HANDLE WINAPI vx_CreateSyntheticPointerDevice(DWORD type, ULONG max_cnt, DWORD mode)
{
    VX_TRACE("CreateSyntheticPointerDevice");
    (void)type; (void)max_cnt; (void)mode;
    SetLastError(ERROR_NOT_SUPPORTED);
    return NULL;
}

VX_EXPORT BOOL WINAPI vx_InjectSyntheticPointerInput(HANDLE dev, const void *info, UINT32 cnt)
{
    VX_TRACE("InjectSyntheticPointerInput");
    (void)dev; (void)info; (void)cnt;
    SetLastError(ERROR_INVALID_HANDLE);
    return FALSE;
}

VX_EXPORT void WINAPI vx_DestroySyntheticPointerDevice(HANDLE dev)
{
    VX_TRACE("DestroySyntheticPointerDevice");
    (void)dev;
}

/* These Windows tell no child window of a new DPI (only 8.1's top-level windows get
 * WM_DPICHANGED), so there is nothing to switch, nor a monitor to inherit. */
VX_EXPORT BOOL WINAPI vx_EnableChildWindowDpiMessage(HWND h, BOOL enable)
{
    VX_TRACE("EnableChildWindowDpiMessage");
    (void)enable;
    if (!IsWindow(h)) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return FALSE; }
    return TRUE;
}

VX_EXPORT BOOL WINAPI vx_IsChildWindowDpiMessageEnabled(HWND h)
{
    VX_TRACE("IsChildWindowDpiMessageEnabled");
    if (!IsWindow(h)) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return FALSE; }
    return FALSE;
}

VX_EXPORT BOOL WINAPI vx_InheritWindowMonitor(HWND h, HWND inherit)
{
    VX_TRACE("InheritWindowMonitor");
    (void)inherit;
    if (!IsWindow(h)) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return FALSE; }
    return TRUE;
}

#if VX_OS < 601
/* IsTopLevelWindow (Windows 7, not documented) */
VX_EXPORT BOOL WINAPI vx_IsTopLevelWindow(HWND h)
{
    VX_TRACE("IsTopLevelWindow");
    return IsWindow(h) && GetAncestor(h, GA_PARENT) == GetDesktopWindow();
}
#endif

/* ---- Windows 11's touchpad messages, Windows 10's injection for apps --------------
 * No touchpad reports its fingers here, so there is no pointer to ask about.
 * SendInput does what InjectMouseInput and InjectKeyboardInput (behind
 * Windows.UI.Input.Preview.Injection) do. */
VX_EXPORT BOOL WINAPI vx_GetPointerTouchpadInfo(UINT32 id, PVOID i) { VX_TRACE("GetPointerTouchpadInfo"); SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
VX_EXPORT BOOL WINAPI vx_GetPointerTouchpadInfoHistory(UINT32 id, UINT32 *n, PVOID i) { VX_TRACE("GetPointerTouchpadInfoHistory"); SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
VX_EXPORT BOOL WINAPI vx_GetPointerFrameTouchpadInfo(UINT32 id, UINT32 *n, PVOID i) { VX_TRACE("GetPointerFrameTouchpadInfo"); SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
VX_EXPORT BOOL WINAPI vx_GetPointerFrameTouchpadInfoHistory(UINT32 id, UINT32 *e, UINT32 *n, PVOID i) { VX_TRACE("GetPointerFrameTouchpadInfoHistory"); SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
VX_EXPORT BOOL WINAPI vx_InjectMouseInput(const void *in, int n) { VX_TRACE("InjectMouseInput: refused"); SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
VX_EXPORT BOOL WINAPI vx_InjectKeyboardInput(const void *in, int n) { VX_TRACE("InjectKeyboardInput: refused"); SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
