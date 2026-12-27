/* Power and app-state notifications from Windows 8 and 10 (powrprof, the
 * power-setting and psm-appnotify API sets). Chromium-based programs (Edge)
 * load them on demand and stop when they are missing.
 *
 * Windows' own function is used wherever this Windows has one (powrprof's on
 * Windows 8, kernel.appcore's on 8.1), looked up at run time: these live in
 * other DLLs than kernel32, so the build cannot forward them.
 *
 * Vista and 7 have no callback form of power-setting and suspend/resume
 * notifications, but they have the window form (RegisterPowerSettingNotification,
 * and WM_POWERBROADCAST to every top-level window). So a callback
 * registration gets one hidden top-level window, on a thread of its own,
 * started at the first one: the window receives what Windows sends and calls
 * the registered callbacks, on that thread, as Windows calls them on one of
 * its own. Windows sends a power setting's current value right after it is
 * registered, so the first callback comes at once, as on Windows 8.
 * Unregistering runs on the window's thread too, so no callback of a
 * registration is running or still to come once that returns.
 *
 * Effective power mode (Windows 10) has no counterpart here: the callback is
 * told "balanced" once, right after registering (Microsoft Learn: "immediately
 * after registration, the callback will be invoked with the current value"),
 * and it never changes after that. */
#include "../common/vx.h"

#define DEVICE_NOTIFY_WINDOW_HANDLE_ 0
#define DEVICE_NOTIFY_CALLBACK_      2
#define POWRPROF L"powrprof.dll"
#define APPCORE  L"kernel.appcore.dll"

#define VX_PBT_APMSUSPEND          0x0004
#define VX_PBT_APMRESUMESUSPEND    0x0007
#define VX_PBT_APMRESUMEAUTOMATIC  0x0012
#define VX_PBT_POWERSETTINGCHANGE  0x8013

/* a registration that never fires: its handle is the address of this */
static BYTE g_quiet;
#define QUIET ((HANDLE)&g_quiet)

/* user32's functions (Vista+), loaded only by a program that asks */
typedef HANDLE (WINAPI *reg_fn)(HANDLE, LPCGUID, DWORD);
typedef BOOL (WINAPI *unreg_fn)(HANDLE);

/* ---- the notification window --------------------------------------------- */
typedef ULONG (CALLBACK *notify_cb)(PVOID ctx, ULONG type, PVOID setting);
typedef struct { notify_cb cb; PVOID ctx; } VX_DEVICE_NOTIFY_SUBSCRIBE_PARAMETERS;

typedef struct vx_preg {
    struct vx_preg *next;
    struct vx_preg *dead;           /* removed while callbacks were being made: freed after */
    DWORD magic;                    /* VX_PREG_MAGIC while registered */
    BOOL suspend;                   /* suspend/resume (else a power setting) */
    GUID setting;
    notify_cb cb;
    PVOID ctx;
    HANDLE hpn;                     /* Windows' registration for the window */
} vx_preg;
#define VX_PREG_MAGIC 0x47455250u   /* "PREG" */

static LRESULT CALLBACK pwnd_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp);
static vx_notifywnd g_pw = { L"VistaExtPowerNotify", pwnd_proc, NULL, TRUE };
static vx_preg *g_pregs;            /* touched only on the window's thread */
static vx_preg *g_dead;             /* removed during a delivery, freed when it ends */
static int g_delivering;
#define WM_VX_ADD    (WM_APP + 1)
#define WM_VX_REMOVE (WM_APP + 2)

static BOOL same_guid(const GUID *a, const GUID *b)
{
    const BYTE *x = (const BYTE *)a, *y = (const BYTE *)b;
    int i;
    for (i = 0; i < (int)sizeof(GUID); i++) if (x[i] != y[i]) return FALSE;
    return TRUE;
}

static LRESULT CALLBACK pwnd_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    vx_preg *r, **pp;
    switch (msg) {
    case WM_VX_ADD: {               /* lp: the registration; returns a Win32 error */
        r = (vx_preg *)lp;
        if (!r->suspend) {
            reg_fn reg = (reg_fn)(void *)vx_user32("RegisterPowerSettingNotification");
            if (!reg || !(r->hpn = reg(h, &r->setting, DEVICE_NOTIFY_WINDOW_HANDLE_))) return reg ? GetLastError() : ERROR_NOT_SUPPORTED;
        }
        r->magic = VX_PREG_MAGIC;
        r->next = g_pregs;
        g_pregs = r;
        return ERROR_SUCCESS;
    }
    case WM_VX_REMOVE:              /* lp: the registration; returns a Win32 error */
        for (pp = &g_pregs; *pp; pp = &(*pp)->next) {
            if (*pp != (vx_preg *)lp) continue;
            r = *pp;
            *pp = r->next;
            if (r->hpn) {
                unreg_fn unreg = (unreg_fn)(void *)vx_user32("UnregisterPowerSettingNotification");
                if (unreg) unreg(r->hpn);
            }
            r->magic = 0;
            /* a callback unregistering (itself or another) during a
             * delivery: the loop may still step through r, whose "next"
             * stays valid; it is freed when the delivery ends */
            if (g_delivering) { r->dead = g_dead; g_dead = r; }
            else HeapFree(GetProcessHeap(), 0, r);
            return ERROR_SUCCESS;
        }
        return ERROR_INVALID_HANDLE;
    case WM_POWERBROADCAST:
        g_delivering++;
        if (wp == VX_PBT_POWERSETTINGCHANGE && lp) {
            const GUID *g = (const GUID *)lp;            /* POWERBROADCAST_SETTING starts with the GUID */
            for (r = g_pregs; r; r = r->next)
                if (r->magic == VX_PREG_MAGIC && !r->suspend && same_guid(&r->setting, g))
                    r->cb(r->ctx, VX_PBT_POWERSETTINGCHANGE, (PVOID)lp);
        } else if (wp == VX_PBT_APMSUSPEND || wp == VX_PBT_APMRESUMESUSPEND || wp == VX_PBT_APMRESUMEAUTOMATIC) {
            for (r = g_pregs; r; r = r->next)
                if (r->magic == VX_PREG_MAGIC && r->suspend) r->cb(r->ctx, (ULONG)wp, NULL);
        }
        if (!--g_delivering)
            while (g_dead) { r = g_dead; g_dead = r->dead; HeapFree(GetProcessHeap(), 0, r); }
        return TRUE;
    }
    return vx_defproc(h, msg, wp, lp);
}

static HWND power_window(void)
{
    if (!g_pw.module) g_pw.module = GetModuleHandleW(L"kernelvx.dll");
    return vx_notify_window(&g_pw);
}

static DWORD callback_register(BOOL suspend, LPCGUID setting, VX_DEVICE_NOTIFY_SUBSCRIBE_PARAMETERS *p, PVOID *handle)
{
    HWND w;
    vx_preg *r;
    DWORD e;
    if (!p || !p->cb) return ERROR_INVALID_PARAMETER;
    if (!(w = power_window())) return ERROR_NOT_SUPPORTED;
    if (!(r = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*r)))) return ERROR_NOT_ENOUGH_MEMORY;
    r->suspend = suspend;
    if (setting) r->setting = *setting;
    r->cb = p->cb;
    r->ctx = p->ctx;
    if ((e = (DWORD)vx_send(w, WM_VX_ADD, 0, (LPARAM)r))) { HeapFree(GetProcessHeap(), 0, r); return e; }
    *handle = r;
    return ERROR_SUCCESS;
}

static DWORD callback_unregister(PVOID handle)
{
    if (!g_pw.hwnd) return ERROR_INVALID_HANDLE;
    return (DWORD)vx_send(g_pw.hwnd, WM_VX_REMOVE, 0, (LPARAM)handle);
}

/* uservx's RegisterSuspendResumeNotification (callback form) comes here */
VX_EXPORT DWORD WINAPI vx_VxSuspendResumeRegister(PVOID params, PVOID *handle)
{
    if (!handle) return ERROR_INVALID_PARAMETER;
    return callback_register(TRUE, NULL, params, handle);
}

VX_EXPORT DWORD WINAPI vx_VxSuspendResumeUnregister(PVOID handle)
{
    return callback_unregister(handle);
}

/* ---- Windows 8 (powrprof) ---------------------------------------------------
 * Windows 7's powrprof has these too (undocumented there) but refuses the
 * callback form: Windows' own is asked first, and VistaExt's window only
 * takes a callback registration Windows refused. */
typedef DWORD (WINAPI *psrn_fn)(LPCGUID, DWORD, HANDLE, PVOID *);
typedef DWORD (WINAPI *psun_fn)(PVOID);

static FARPROC powrprof_fn(const char *name) { return vx_native(POWRPROF, name); }   /* (VX_NO_NATIVE: none) */

VX_EXPORT DWORD WINAPI vx_PowerSettingRegisterNotification(LPCGUID setting, DWORD flags, HANDLE recipient, PVOID *handle)
{
    psrn_fn own = (psrn_fn)(void *)powrprof_fn("PowerSettingRegisterNotification");
    DWORD e = ERROR_NOT_SUPPORTED;
    VX_TRACE("PowerSettingRegisterNotification");
    if (own && (e = own(setting, flags, recipient, handle)) == ERROR_SUCCESS) return e;
    if (!setting || !recipient || !handle) return ERROR_INVALID_PARAMETER;
    if (flags == DEVICE_NOTIFY_CALLBACK_)
        return callback_register(FALSE, setting, (VX_DEVICE_NOTIFY_SUBSCRIBE_PARAMETERS *)recipient, handle);
    if (own) return e;                        /* Windows' answer for the window form */
    if (flags == DEVICE_NOTIFY_WINDOW_HANDLE_) {
        reg_fn reg = (reg_fn)(void *)vx_user32("RegisterPowerSettingNotification");
        HANDLE h = reg ? reg(recipient, setting, DEVICE_NOTIFY_WINDOW_HANDLE_) : NULL;
        if (!h) return reg ? GetLastError() : ERROR_INVALID_PARAMETER;
        *handle = h;
        return ERROR_SUCCESS;
    }
    return ERROR_INVALID_PARAMETER;
}

VX_EXPORT DWORD WINAPI vx_PowerSettingUnregisterNotification(PVOID handle)
{
    psun_fn own = (psun_fn)(void *)powrprof_fn("PowerSettingUnregisterNotification");
    VX_TRACE("PowerSettingUnregisterNotification");
    if (!handle) return ERROR_INVALID_PARAMETER;
    /* one of VistaExt's (its window's list knows it), else Windows' own or a window registration */
    if (g_pw.hwnd && callback_unregister(handle) == ERROR_SUCCESS) return ERROR_SUCCESS;
    if (own) return own(handle);
    {
        unreg_fn unreg = (unreg_fn)(void *)vx_user32("UnregisterPowerSettingNotification");
        if (!unreg || !unreg(handle)) return unreg ? GetLastError() : ERROR_INVALID_HANDLE;
    }
    return ERROR_SUCCESS;
}

/* Windows 10 1809: "effective power mode" (battery saver, best performance...) */
typedef void (WINAPI *mode_cb)(int mode, void *ctx);
typedef struct {
    volatile LONG magic, refs;
    volatile DWORD thread;              /* the one making the callback */
    mode_cb cb;
    void *ctx;
    PTP_WORK work;
} mode_reg;
#define MODE_MAGIC 0x444F4D50           /* "PMOD" */

static void mode_release(mode_reg *r) { if (!InterlockedDecrement(&r->refs)) HeapFree(GetProcessHeap(), 0, r); }

static void CALLBACK mode_proc(PTP_CALLBACK_INSTANCE inst, PVOID p, PTP_WORK w)
{
    mode_reg *r = p;
    r->thread = GetCurrentThreadId();
    if (r->magic == MODE_MAGIC) r->cb(2 /* EffectivePowerModeBalanced */, r->ctx);
    r->thread = 0;
    mode_release(r);
}

VX_EXPORT HRESULT WINAPI vx_PowerRegisterForEffectivePowerModeNotifications(ULONG version, PVOID callback, PVOID context, PVOID *handle)
{
    VX_NATIVE_UPDATE(POWRPROF, PowerRegisterForEffectivePowerModeNotifications, HRESULT,
                     (ULONG version, PVOID callback, PVOID context, PVOID *handle), (version, callback, context, handle));
    mode_reg *r;
    if (!callback || !handle) return E_INVALIDARG;
    *handle = NULL;
    if (!(r = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*r)))) return E_OUTOFMEMORY;
    r->magic = MODE_MAGIC;
    r->refs = 2;                                         /* the handle, and the one callback */
    r->cb = (mode_cb)callback;
    r->ctx = context;
    if (!(r->work = CreateThreadpoolWork(mode_proc, r, NULL))) { HeapFree(GetProcessHeap(), 0, r); return E_OUTOFMEMORY; }
    *handle = r;
    SubmitThreadpoolWork(r->work);
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_PowerUnregisterFromEffectivePowerModeNotifications(PVOID handle)
{
    VX_NATIVE_UPDATE(POWRPROF, PowerUnregisterFromEffectivePowerModeNotifications, HRESULT, (PVOID handle), (handle));
    mode_reg *r = handle;
    PTP_WORK w;
    if (!r || InterlockedCompareExchange(&r->magic, 0, MODE_MAGIC) != MODE_MAGIC) return E_INVALIDARG;
    w = r->work;
    /* no callback after this returns (unless it is the callback that asks) */
    if (r->thread != GetCurrentThreadId()) WaitForThreadpoolWorkCallbacks(w, FALSE);
    CloseThreadpoolWork(w);
    mode_release(r);
    return S_OK;
}

/* Windows 8: PowerDeterminePlatformRole with a version argument; Vista has
 * the plain one (version 1's answers; version 2 only adds "slate") */
VX_EXPORT DWORD WINAPI vx_PowerDeterminePlatformRoleEx(ULONG version)
{
    static DWORD (WINAPI * volatile role)(void);
    static volatile LONG looked;
    VX_NATIVE_UPDATE(POWRPROF, PowerDeterminePlatformRoleEx, DWORD, (ULONG version), (version));
    if (!looked) {
        HMODULE m = LoadLibraryW(POWRPROF);
        role = m ? (DWORD (WINAPI *)(void))(void *)GetProcAddress(m, "PowerDeterminePlatformRole") : NULL;
        looked = 1;
    }
    return role ? role() : 0;   /* PlatformRoleUnspecified */
}

/* Windows 8.1 (psm-appnotify): a desktop program is never suspended */
VX_EXPORT DWORD WINAPI vx_RegisterAppStateChangeNotification(PVOID callback, PVOID context, PVOID *registration)
{
    VX_NATIVE_UPDATE(APPCORE, RegisterAppStateChangeNotification, DWORD, (PVOID callback, PVOID context, PVOID *registration),
                     (callback, context, registration));
    if (!callback || !registration) return ERROR_INVALID_PARAMETER;
    *registration = QUIET;
    return ERROR_SUCCESS;
}

VX_EXPORT void WINAPI vx_UnregisterAppStateChangeNotification(PVOID registration)
{
    VX_NATIVE_UPDATE_VOID(APPCORE, UnregisterAppStateChangeNotification, (PVOID registration), (registration));
}

/* ---- power requests (Windows 7) -------------------------------------------
 * Vista has only SetThreadExecutionState, whose "continuous" state belongs to
 * the calling thread and ends with it, and is one state, not a count. So the
 * requests are counted here, per request and type, and one helper thread
 * (started at the first request) holds the combined state for the process:
 * a request set on a thread that then ends still holds, and clearing one
 * request leaves the others in force, as on Windows 7.
 * Types: 0 display, 1 system, 2 away mode, 3 execution (Windows 8; on Vista
 * the same as "system": the process keeps running because the PC stays on).
 * Closing a request's handle without clearing it keeps it in force until
 * that handle value comes back for a new request, or the process ends
 * (Windows 7 ends it at once; VistaExt cannot see the CloseHandle). */
#if VX_OS < 601   /* Windows 7 and later have it: their .def forwards there */
#define VX_PREQ_MAX 64
static struct { HANDLE h; LONG n[4]; } g_preq[VX_PREQ_MAX];
static LONG g_ptotal[4];
static SRWLOCK g_plock = SRWLOCK_INIT;
static HANDLE g_pwake;              /* tells the helper thread to apply the counts */

static DWORD WINAPI power_thread(LPVOID unused)
{
    for (;;) {
        EXECUTION_STATE es = ES_CONTINUOUS;
        WaitForSingleObject(g_pwake, INFINITE);
        AcquireSRWLockShared(&g_plock);
        if (g_ptotal[0]) es |= ES_DISPLAY_REQUIRED;
        if (g_ptotal[1] || g_ptotal[2] || g_ptotal[3]) es |= ES_SYSTEM_REQUIRED;
        if (g_ptotal[2]) es |= 0x00000040;     /* ES_AWAYMODE_REQUIRED (needs SYSTEM_REQUIRED too) */
        ReleaseSRWLockShared(&g_plock);
        SetThreadExecutionState(es);
    }
}

/* the helper thread, started once; FALSE if it cannot be */
static BOOL power_helper(void)
{
    static volatile LONG state;     /* 0 not yet, 1 starting, 2 running, 3 failed */
    if (InterlockedCompareExchange(&state, 1, 0) == 0) {
        HANDLE t = NULL;
        g_pwake = CreateEventW(NULL, FALSE, FALSE, NULL);
        if (g_pwake) t = CreateThread(NULL, 0, power_thread, NULL, 0, NULL);
        if (t) CloseHandle(t);
        InterlockedExchange(&state, t ? 2 : 3);
    }
    while (state == 1) SwitchToThread();
    return state == 2;
}

/* an entry for h: a free one, or one of a request that holds nothing (closed ones look like that; one that is still open
 * gets an entry again when it is set) */
static int preq_place(HANDLE h)
{
    int i;
    for (i = 0; i < VX_PREQ_MAX && g_preq[i].h; i++) ;
    if (i == VX_PREQ_MAX)
        for (i = 0; i < VX_PREQ_MAX && (g_preq[i].n[0] | g_preq[i].n[1] | g_preq[i].n[2] | g_preq[i].n[3]); i++) ;
    if (i == VX_PREQ_MAX) return -1;
    vx_memset(&g_preq[i], 0, sizeof(g_preq[i]));
    g_preq[i].h = h;
    return i;
}

static int preq_find(HANDLE h)
{
    int i;
    for (i = 0; i < VX_PREQ_MAX; i++) if (g_preq[i].h == h && h) return i;
    return -1;
}

VX_EXPORT HANDLE WINAPI vx_PowerCreateRequest(PVOID ctx)
{
    VX_TRACE("PowerCreateRequest");
    HANDLE h;
    int i;
    if (!ctx) { SetLastError(ERROR_INVALID_PARAMETER); return INVALID_HANDLE_VALUE; }
    if (!(h = CreateEventW(NULL, TRUE, FALSE, NULL))) return INVALID_HANDLE_VALUE;   /* the request's own handle */
    AcquireSRWLockExclusive(&g_plock);
    /* an entry with this handle value belongs to a request whose handle was
     * closed (open handles are unique): that request has ended */
    if ((i = preq_find(h)) >= 0) {
        int t;
        for (t = 0; t < 4; t++) g_ptotal[t] -= g_preq[i].n[t];
        g_preq[i].h = NULL;
        if (g_pwake) SetEvent(g_pwake);
    }
    preq_place(h);                      /* (no room: 64 requests hold something now; it gets its entry when it is set) */
    ReleaseSRWLockExclusive(&g_plock);
    return h;
}

LONG NTAPI NtQueryEvent(HANDLE, int, PVOID, ULONG, PULONG);
static BOOL is_event(HANDLE h)
{
    LONG b[2];                      /* EVENT_BASIC_INFORMATION: type, state */
    return NtQueryEvent(h, 0, b, sizeof(b), NULL) >= 0 && !b[0];     /* (a request is a manual-reset event) */
}

static BOOL power_change(HANDLE h, int type, BOOL set)
{
    int i;
    BOOL ok = TRUE;
    if (type < 0 || type > 3) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (set && !power_helper()) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return FALSE; }
    AcquireSRWLockExclusive(&g_plock);
    if ((i = preq_find(h)) < 0 && is_event(h)) {
        if (!set) { SetLastError(ERROR_INVALID_PARAMETER); ok = FALSE; }                 /* nothing set to clear */
        else if ((i = preq_place(h)) < 0) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); ok = FALSE; }
    } else if (i < 0) { SetLastError(ERROR_INVALID_HANDLE); ok = FALSE; }
    if (!ok) ;
    else if (set) { g_preq[i].n[type]++; g_ptotal[type]++; }
    else if (!g_preq[i].n[type]) { SetLastError(ERROR_INVALID_PARAMETER); ok = FALSE; }   /* nothing set to clear */
    else { g_preq[i].n[type]--; g_ptotal[type]--; }
    ReleaseSRWLockExclusive(&g_plock);
    if (ok) SetEvent(g_pwake);
    return ok;
}

VX_EXPORT BOOL WINAPI vx_PowerSetRequest(HANDLE h, int type)
{
    VX_TRACE("PowerSetRequest");
    return power_change(h, type, TRUE);
}

VX_EXPORT BOOL WINAPI vx_PowerClearRequest(HANDLE h, int type)
{
    VX_TRACE("PowerClearRequest");
    return power_change(h, type, FALSE);
}
#endif
