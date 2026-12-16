/* ntvx.dll - ntdll companion for Windows Vista and 7. Everything ntdll has is
 * forwarded (generated .def); added here: functions from Windows 7 that Vista
 * lacks, and the Windows 8 "growable function tables" that JIT compilers
 * (Firefox's SpiderMonkey, V8, .NET) use to register unwind data for code
 * they generate. */
#include "../common/vx.h"
#include <winternl.h>

#define NTDLL L"ntdll.dll"

/* Windows 7: NtOpenKey with open options (backup/restore and the like); the
 * options only widen access checks, so the plain open is the safe fallback */
#if VX_OS < 601   /* Windows 7 and later have it: their .def forwards there */
VX_EXPORT NTSTATUS NTAPI vx_NtOpenKeyEx(PHANDLE key, ACCESS_MASK access, POBJECT_ATTRIBUTES attr, ULONG options)
{
    VX_TRACE("NtOpenKeyEx");
    /* The options change nothing here: REG_OPTION_OPEN_LINK is ignored by
     * Windows 8's own, too (measured; the attribute OBJ_OPENLINK opens a link),
     * and REG_OPTION_BACKUP_RESTORE only widens the access of those who hold
     * the privilege. */
    return NtOpenKey(key, access, attr);
}
VX_EXPORT NTSTATUS NTAPI vx_ZwOpenKeyEx(PHANDLE key, ACCESS_MASK access, POBJECT_ATTRIBUTES attr, ULONG options)
{
    return vx_NtOpenKeyEx(key, access, attr, options);
}

VX_EXPORT BOOLEAN NTAPI vx_RtlQueryPerformanceCounter(LARGE_INTEGER *c)
{
    VX_TRACE("RtlQueryPerformanceCounter");
    return (BOOLEAN)QueryPerformanceCounter(c);
}
VX_EXPORT BOOLEAN NTAPI vx_RtlQueryPerformanceFrequency(LARGE_INTEGER *f)
{
    VX_TRACE("RtlQueryPerformanceFrequency");
    return (BOOLEAN)QueryPerformanceFrequency(f);
}

/* RtlUTF8ToUnicodeN and RtlUnicodeToUTF8N (Windows 7). Microsoft Learn,
 * ntifs.h: without a destination they give the size needed; a wrong sequence
 * becomes U+FFFD and STATUS_SOME_NOT_MAPPED; a destination that is too small
 * is filled as far as whole characters go (STATUS_BUFFER_TOO_SMALL). Newer
 * dbghelp.dll files, which programs bring along (the Epic Games Launcher),
 * import the first and do not load without it. */
#define ST_SOME_NOT_MAPPED   ((NTSTATUS)0x00000107L)
#define ST_INVALID_PARAMETER ((NTSTATUS)0xC000000DL)
#define ST_INVALID_PARAM_4   ((NTSTATUS)0xC00000F2L)
#define ST_INVALID_PARAM_5   ((NTSTATUS)0xC00000F3L)
#define ST_BUFFER_TOO_SMALL  ((NTSTATUS)0xC0000023L)

/* one character at s (n > 0 bytes left); a wrong sequence: 0xFFFD, *bad set,
 * and as many bytes used as began like a right one */
static ULONG utf8_next(const BYTE *s, ULONG n, ULONG *used, BOOL *bad)
{
    ULONG c = s[0], need, i;
    BYTE lo = 0x80, hi = 0xBF;                  /* what the second byte may be */
    *used = 1;
    if (c < 0x80) return c;
    if (c >= 0xC2 && c <= 0xDF) { need = 1; c &= 0x1F; }
    else if (c >= 0xE0 && c <= 0xEF) {
        need = 2;
        if (c == 0xE0) lo = 0xA0;               /* not longer than needed */
        if (c == 0xED) hi = 0x9F;               /* no surrogates */
        c &= 0x0F;
    } else if (c >= 0xF0 && c <= 0xF4) {
        need = 3;
        if (c == 0xF0) lo = 0x90;
        if (c == 0xF4) hi = 0x8F;               /* up to U+10FFFF */
        c &= 0x07;
    } else { *bad = TRUE; return 0xFFFD; }
    for (i = 1; i <= need; i++) {
        if (i >= n || s[i] < lo || s[i] > hi) { *bad = TRUE; return 0xFFFD; }
        c = c << 6 | (s[i] & 0x3F);
        *used = i + 1;
        lo = 0x80; hi = 0xBF;
    }
    return c;
}

VX_EXPORT NTSTATUS NTAPI vx_RtlUTF8ToUnicodeN(PWSTR dst, ULONG dstbytes, PULONG actual, PCCH src, ULONG srcbytes)
{
    ULONG i = 0, used, out = 0, room = dstbytes / sizeof(WCHAR);
    BOOL bad = FALSE;
    VX_TRACE("RtlUTF8ToUnicodeN");
    if (!dst && !actual) return ST_INVALID_PARAMETER;
    if (!src) return ST_INVALID_PARAM_4;
    for (; i < srcbytes; i += used) {
        ULONG c = utf8_next((const BYTE *)src + i, srcbytes - i, &used, &bad), n = c > 0xFFFF ? 2 : 1;
        if (dst) {
            if (out + n > room) { if (actual) *actual = out * sizeof(WCHAR); return ST_BUFFER_TOO_SMALL; }
            if (n == 2) { dst[out] = (WCHAR)(0xD7C0 + (c >> 10)); dst[out + 1] = (WCHAR)(0xDC00 | (c & 0x3FF)); }
            else dst[out] = (WCHAR)c;
        }
        out += n;
    }
    if (actual) *actual = out * sizeof(WCHAR);
    return bad ? ST_SOME_NOT_MAPPED : 0;
}

VX_EXPORT NTSTATUS NTAPI vx_RtlUnicodeToUTF8N(PCHAR dst, ULONG dstbytes, PULONG actual, PCWCH src, ULONG srcbytes)
{
    ULONG i, n, out = 0, count = srcbytes / sizeof(WCHAR);
    BOOL bad = FALSE;
    VX_TRACE("RtlUnicodeToUTF8N");
    if (!dst && !actual) return ST_INVALID_PARAMETER;
    if (!src) return ST_INVALID_PARAM_4;
    if (srcbytes % sizeof(WCHAR)) return ST_INVALID_PARAM_5;
    for (i = 0; i < count; i++) {
        ULONG c = src[i];
        if (c >= 0xD800 && c <= 0xDFFF) {
            if (c < 0xDC00 && i + 1 < count && src[i + 1] >= 0xDC00 && src[i + 1] <= 0xDFFF)
                c = 0x10000 + ((c - 0xD800) << 10) + (src[++i] - 0xDC00);
            else { c = 0xFFFD; bad = TRUE; }
        }
        n = c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
        if (dst) {
            BYTE *d = (BYTE *)dst + out;
            if (n > dstbytes - out) { if (actual) *actual = out; return ST_BUFFER_TOO_SMALL; }
            if (n == 1) d[0] = (BYTE)c;
            else {
                ULONG k;
                for (k = n - 1; k; k--, c >>= 6) d[k] = (BYTE)(0x80 | (c & 0x3F));
                d[0] = (BYTE)((n == 2 ? 0xC0 : n == 3 ? 0xE0 : 0xF0) | c);
            }
        }
        out += n;
    }
    if (actual) *actual = out;
    return bad ? ST_SOME_NOT_MAPPED : 0;
}
#endif

/* Windows 10: what kind of device this is. Always a desktop PC here, and the
 * "UAP" version is the Windows version the program is told (the PEB, which
 * VistaExt's version setting fills in; otherwise the real one). Chromium-based
 * programs (Edge) stop at start-up when this is missing. */
VX_EXPORT void NTAPI vx_RtlGetDeviceFamilyInfoEnum(ULONGLONG *uap, DWORD *family, DWORD *form)
{
    VX_TRACE("RtlGetDeviceFamilyInfoEnum");
    if (uap) {
        ULONG maj, min, bld;
        vx_peb_version(&maj, &min, &bld);
        *uap = ((ULONGLONG)maj & 0xFFFF) << 48 | ((ULONGLONG)min & 0xFFFF) << 32 | (ULONGLONG)bld << 16;
    }
    if (family) *family = 3;    /* DEVICEFAMILYINFOENUM_DESKTOP */
    if (form) *form = 0;        /* DEVICEFAMILYDEVICEFORM_UNKNOWN */
}

/* RtlGetNtVersionNumbers: Windows' own one returns numbers built into ntdll,
 * not the PEB, so a program told another version would see two different
 * versions. When VistaExt changed the PEB (a version setting), this answers
 * from the PEB like GetVersionEx and RtlGetVersion. */
VX_EXPORT void NTAPI vx_RtlGetNtVersionNumbers(DWORD *major, DWORD *minor, DWORD *build)
{
    typedef void (NTAPI *fn)(DWORD *, DWORD *, DWORD *);
    static fn real;
    ULONG pmaj, pmin, pbld;
    DWORD rmaj = 0, rmin = 0, rbld = 0;
    vx_peb_version(&pmaj, &pmin, &pbld);
    if (!real) real = (fn)(void *)GetProcAddress(GetModuleHandleW(NTDLL), "RtlGetNtVersionNumbers");
    if (real) real(&rmaj, &rmin, &rbld);
    if (real && pmaj == rmaj && pmin == rmin && pbld == (rbld & 0xFFFF)) {
        if (major) *major = rmaj;
        if (minor) *minor = rmin;
        if (build) *build = rbld;
        return;
    }
    if (major) *major = pmaj;
    if (minor) *minor = pmin;
    if (build) *build = pbld | 0xF0000000;      /* the "free build" flag, as Windows sets it */
}

#ifdef _WIN64
/* ---- growable function tables (Windows 8, x64) ---------------------------
 * The table is registered with a lookup callback (Vista+), which searches the
 * caller's array; growing it only changes the number of entries in use. */
typedef struct {
    PRUNTIME_FUNCTION table;
    volatile DWORD count;
    DWORD max;
    DWORD64 base;
} vx_gft;

static PRUNTIME_FUNCTION CALLBACK gft_lookup(DWORD64 pc, PVOID ctx)
{
    vx_gft *g = ctx;
    DWORD rva = (DWORD)(pc - g->base), lo = 0, hi = g->count;
    while (lo < hi) {
        DWORD mid = (lo + hi) / 2;
        PRUNTIME_FUNCTION f = &g->table[mid];
        if (rva < f->BeginAddress) hi = mid;
        else if (rva >= f->EndAddress) lo = mid + 1;
        else return f;
    }
    return NULL;
}

VX_EXPORT DWORD NTAPI vx_RtlAddGrowableFunctionTable(PVOID *dyn, PRUNTIME_FUNCTION table, DWORD count, DWORD max,
                                                     ULONG_PTR base, ULONG_PTR end)
{
    VX_TRACE("RtlAddGrowableFunctionTable");
    vx_gft *g;
    if (!dyn || !table || count > max || end <= base) return 0xC000000D;   /* STATUS_INVALID_PARAMETER */
    if (!(g = HeapAlloc(GetProcessHeap(), 0, sizeof(*g)))) return 0xC0000017;   /* STATUS_NO_MEMORY */
    g->table = table; g->count = count; g->max = max; g->base = base;
    if (!RtlInstallFunctionTableCallback((DWORD64)g | 3, base, (DWORD)(end - base), gft_lookup, g, NULL)) {
        HeapFree(GetProcessHeap(), 0, g);
        return 0xC0000001;                                              /* STATUS_UNSUCCESSFUL */
    }
    *dyn = g;
    return 0;
}

VX_EXPORT void NTAPI vx_RtlGrowFunctionTable(PVOID dyn, DWORD count)
{
    VX_TRACE("RtlGrowFunctionTable");
    vx_gft *g = dyn;
    if (g && count <= g->max) g->count = count;
}

VX_EXPORT void NTAPI vx_RtlDeleteGrowableFunctionTable(PVOID dyn)
{
    VX_TRACE("RtlDeleteGrowableFunctionTable");
    if (!dyn) return;
    RtlDeleteFunctionTable((PRUNTIME_FUNCTION)((DWORD64)dyn | 3));
    HeapFree(GetProcessHeap(), 0, dyn);
}
#endif

/* ---- RtlWaitOnAddress, RtlWakeAddressAll, RtlWakeAddressSingle (Windows 8) -
 * ntdll's own forms of WaitOnAddress and WakeByAddress*, which some programs
 * import from ntdll directly (Claude Code's claude.exe; found on a real
 * Windows 7 PC: "entry point RtlWaitOnAddress not found"). They go to
 * kernelvx's, so that a thread waiting through one and a thread waking
 * through the other meet in the same list. The timeout is ntdll's: NULL =
 * none, negative = relative, positive = absolute, in 100 ns (as in Wine's
 * ntdll); the answer STATUS_SUCCESS or STATUS_TIMEOUT. */
#if VX_OS < 602   /* Windows 8 and later have them: their .def forwards there */
typedef BOOL (WINAPI *woa_fn)(volatile VOID *, PVOID, SIZE_T, DWORD);
typedef void (WINAPI *wba_fn)(PVOID);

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

VX_EXPORT NTSTATUS NTAPI vx_RtlWaitOnAddress(const volatile void *addr, PVOID cmp, SIZE_T size, const LARGE_INTEGER *timeout)
{
    VX_TRACE("RtlWaitOnAddress");
    static woa_fn woa;
    DWORD ms = INFINITE, err = GetLastError();
    BOOL ok;
    if (!woa && !(woa = (woa_fn)kvx("WaitOnAddress"))) return 0xC0000002;          /* STATUS_NOT_IMPLEMENTED */
    if (!addr || !cmp || (size != 1 && size != 2 && size != 4 && size != 8)) return 0xC000000D;   /* STATUS_INVALID_PARAMETER */
    if (timeout) {
        LONGLONG t = timeout->QuadPart;
        if (t > 0) {
            FILETIME now;
            GetSystemTimeAsFileTime(&now);
            t -= ((LONGLONG)now.dwHighDateTime << 32) | now.dwLowDateTime;
            if (t < 0) t = 0;
        } else t = -t;
        t = (t + 9999) / 10000;
        ms = t >= INFINITE ? INFINITE - 1 : (DWORD)t;
    }
    ok = woa((volatile VOID *)addr, cmp, size, ms);
    SetLastError(err);                                       /* (ntdll's own leaves it alone) */
    return ok ? 0 : 0x00000102;                             /* STATUS_TIMEOUT */
}

VX_EXPORT void NTAPI vx_RtlWakeAddressAll(PVOID addr)
{
    VX_TRACE("RtlWakeAddressAll");
    static wba_fn f;
    if (f || (f = (wba_fn)kvx("WakeByAddressAll"))) f(addr);
}

VX_EXPORT void NTAPI vx_RtlWakeAddressSingle(PVOID addr)
{
    VX_TRACE("RtlWakeAddressSingle");
    static wba_fn f;
    if (f || (f = (wba_fn)kvx("WakeByAddressSingle"))) f(addr);
}
#endif

/* ---- ApiSetQueryApiSetPresence (Windows 8.1) -------------------------------
 * Undocumented; ntdll of 8.1 and later. Programs look it up to learn whether
 * an API set is there (Edge, Firefox, PowerShell asked for it in the traced
 * runs). The answer is the one IsApiSetImplemented gives (src/common/apiquery.c);
 * as in Wine's ntdll, the call itself succeeds and *present says it. Windows
 * 8.1, which runs the Windows 8 build, answers with its own. */
#if VX_OS < 603
VX_EXPORT NTSTATUS NTAPI vx_ApiSetQueryApiSetPresence(const UNICODE_STRING *name, BOOLEAN *present)
{
    VX_NATIVE_UPDATE(L"ntdll.dll", ApiSetQueryApiSetPresence, NTSTATUS, (const UNICODE_STRING *, BOOLEAN *), (name, present));
    if (!name || !present) return 0xC000000D;               /* STATUS_INVALID_PARAMETER */
    *present = name->Buffer && vx_apiset_present(name->Buffer, name->Length / sizeof(WCHAR)) ? TRUE : FALSE;
    return 0;
}
#endif

/* ---- NtWaitForAlertByThreadId / NtAlertThreadByThreadId (Windows 8 / 10) ---- */
#if VX_OS < 602
#define ALERT_SLOTS 128
static SRWLOCK g_alert_lock = SRWLOCK_INIT;
static struct { DWORD tid; CONDITION_VARIABLE cv; LONG signaled; } g_alerts[ALERT_SLOTS];

static int alert_slot(DWORD tid, BOOL create)
{
    int i, free_i = -1;
    for (i = 0; i < ALERT_SLOTS; i++) {
        if (g_alerts[i].tid == tid) return i;
        if (!g_alerts[i].tid && free_i < 0) free_i = i;
    }
    if (create && free_i >= 0) {
        g_alerts[free_i].tid = tid;
        g_alerts[free_i].signaled = 0;
        InitializeConditionVariable(&g_alerts[free_i].cv);
        return free_i;
    }
    return -1;
}

static DWORD hns_to_ms(LONGLONG t)
{
    ULONGLONG r, q = 0;
    int bit;
    if (t > 0) {
        FILETIME now;
        GetSystemTimeAsFileTime(&now);
        t -= ((LONGLONG)now.dwHighDateTime << 32) | now.dwLowDateTime;
        if (t <= 0) return 0;
    } else {
        if (t == 0) return 0;
        t = -t;
    }
    if (t >= 42949672940000LL) return INFINITE - 1;
    r = (ULONGLONG)t + 9999ULL;
    for (bit = 32; bit >= 0; bit--) {
        ULONGLONG d = 10000ULL << bit;
        if (r >= d) { r -= d; q |= (1ULL << bit); }
    }
    return q >= INFINITE ? INFINITE - 1 : (DWORD)q;
}

VX_EXPORT NTSTATUS NTAPI vx_NtWaitForAlertByThreadId(const void *addr, const LARGE_INTEGER *timeout)
{
    DWORD tid = GetCurrentThreadId(), ms = timeout ? hns_to_ms(timeout->QuadPart) : INFINITE;
    int s;
    NTSTATUS ret = 0;
    VX_TRACE("NtWaitForAlertByThreadId");
    (void)addr;
    AcquireSRWLockExclusive(&g_alert_lock);
    s = alert_slot(tid, TRUE);
    if (s < 0) { ReleaseSRWLockExclusive(&g_alert_lock); return 0xC000009A; /* STATUS_INSUFFICIENT_RESOURCES */ }
    if (!g_alerts[s].signaled && !SleepConditionVariableSRW(&g_alerts[s].cv, &g_alert_lock, ms, 0) && !g_alerts[s].signaled)
        ret = 0x00000102; /* STATUS_TIMEOUT */
    else
        g_alerts[s].signaled = 0;
    ReleaseSRWLockExclusive(&g_alert_lock);
    return ret;
}

VX_EXPORT NTSTATUS NTAPI vx_NtAlertThreadByThreadId(HANDLE tid_h)
{
    DWORD tid = (DWORD)(ULONG_PTR)tid_h;
    int s;
    VX_TRACE("NtAlertThreadByThreadId");
    AcquireSRWLockExclusive(&g_alert_lock);
    s = alert_slot(tid, TRUE);
    if (s >= 0) {
        g_alerts[s].signaled = 1;
        WakeConditionVariable(&g_alerts[s].cv);
    }
    ReleaseSRWLockExclusive(&g_alert_lock);
    return 0;
}
#endif

VX_EXPORT NTSTATUS NTAPI vx_NtAlertThreadByThreadIdEx(HANDLE tid_h, PRTL_SRWLOCK lock)
{
    VX_TRACE("NtAlertThreadByThreadIdEx");
    if (lock) RtlReleaseSRWLockExclusive(lock);
#if VX_OS >= 602
    {
        typedef NTSTATUS (NTAPI *fn_t)(HANDLE);
        static fn_t p_fn;
        if (!p_fn) p_fn = (fn_t)(void *)GetProcAddress(GetModuleHandleW(NTDLL), "NtAlertThreadByThreadId");
        if (p_fn) return p_fn(tid_h);
    }
    return 0;
#else
    return vx_NtAlertThreadByThreadId(tid_h);
#endif
}

VX_EXPORT NTSTATUS NTAPI vx_RtlWow64GetProcessMachines(HANDLE proc, USHORT *cur, USHORT *native)
{
    BOOL wow = FALSE;
    SYSTEM_INFO si;
    VX_TRACE("RtlWow64GetProcessMachines");
    if (!cur || !native) return 0xC000000D;
    GetNativeSystemInfo(&si);
    *native = si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64 ? 0x8664 : 0x014C;
    if (!IsWow64Process(proc ? proc : GetCurrentProcess(), &wow)) return 0xC0000001;
    *cur = wow ? 0x014C : *native;
    return 0;
}

VX_EXPORT LARGE_INTEGER NTAPI vx_RtlGetSystemTimePrecise(void)
{
    FILETIME ft;
    LARGE_INTEGER li;
    GetSystemTimeAsFileTime(&ft);
    li.LowPart = ft.dwLowDateTime;
    li.HighPart = (LONG)ft.dwHighDateTime;
    return li;
}

VX_EXPORT BOOLEAN NTAPI vx_RtlIsStateSeparationEnabled(void) { VX_TRACE("RtlIsStateSeparationEnabled"); return FALSE; }

VX_EXPORT NTSTATUS NTAPI vx_NtCompareObjects(HANDLE a, HANDLE b)
{
    VX_TRACE("NtCompareObjects");
    return a == b ? 0 : (NTSTATUS)0xC0000024L; /* STATUS_NOT_SAME_DEVICE/object mismatch */
}
