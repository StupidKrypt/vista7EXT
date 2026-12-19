/* kernelvx - threads, timers and waiting. */
#include "kernelvx_int.h"

VX_EXPORT void WINAPI vx_GetCurrentThreadStackLimits(PULONG_PTR low, PULONG_PTR high)
{
    VX_TRACE("GetCurrentThreadStackLimits");
    BYTE *teb = (BYTE *)NtCurrentTeb();
    *low = *(ULONG_PTR *)(teb + VX_TEB_DEALLOCSTACK);
    *high = (ULONG_PTR)((NT_TIB *)teb)->StackBase;
}

static SRWLOCK g_tdesc_lock = SRWLOCK_INIT;
static struct { DWORD tid; WCHAR *desc; } g_tdesc[128];

VX_EXPORT HRESULT WINAPI vx_SetThreadDescription(HANDLE h, PCWSTR d)
{
    DWORD tid = GetThreadId(h);
    unsigned i, slot = 128;
    WCHAR *copy = NULL, *old_desc = NULL;
    VX_TRACE("SetThreadDescription");
    /* SetThreadDescription only needs THREAD_SET_LIMITED_INFORMATION on Win10;
     * if GetThreadId fails due to a set-only handle, succeed silently rather
     * than regressing with E_ACCESSDENIED. */
    if (!tid) {
        DWORD err = GetLastError();
        if (err == ERROR_ACCESS_DENIED && h && h != INVALID_HANDLE_VALUE) return S_OK;
        return HRESULT_FROM_WIN32(err ? err : ERROR_INVALID_HANDLE);
    }
    if (d) {
        SIZE_T n = vx_wcslen(d) + 1;
        if (!(copy = HeapAlloc(GetProcessHeap(), 0, n * sizeof(WCHAR)))) return E_OUTOFMEMORY;
        vx_memcpy(copy, d, n * sizeof(WCHAR));
    }
    AcquireSRWLockExclusive(&g_tdesc_lock);
    for (i = 0; i < 128; i++) {
        if (g_tdesc[i].tid == tid) { slot = i; break; }
        if (!g_tdesc[i].tid && slot == 128) slot = i;
    }
    if (slot == 128) slot = tid & 127; /* evict hash slot if > 128 distinct threads named */
    old_desc = g_tdesc[slot].desc;
    g_tdesc[slot].tid = copy ? tid : 0;
    g_tdesc[slot].desc = copy;
    ReleaseSRWLockExclusive(&g_tdesc_lock);
    if (old_desc) HeapFree(GetProcessHeap(), 0, old_desc);
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_GetThreadDescription(HANDLE h, PWSTR *d)
{
    DWORD tid;
    unsigned i;
    WCHAR tmp[256];
    SIZE_T n = 0;
    WCHAR *heap_copy = NULL;
    VX_TRACE("GetThreadDescription");
    if (!d) return E_INVALIDARG;
    *d = NULL;
    tid = GetThreadId(h);
    if (!tid) return HRESULT_FROM_WIN32(GetLastError() ? GetLastError() : ERROR_INVALID_HANDLE);
    AcquireSRWLockShared(&g_tdesc_lock);
    for (i = 0; i < 128; i++) {
        if (g_tdesc[i].tid == tid && g_tdesc[i].desc) {
            n = vx_wcslen(g_tdesc[i].desc) + 1;
            if (n <= 256) vx_memcpy(tmp, g_tdesc[i].desc, n * sizeof(WCHAR));
            break;
        }
    }
    if (n > 256) {
        heap_copy = LocalAlloc(LMEM_FIXED, n * sizeof(WCHAR));
        if (heap_copy) vx_memcpy(heap_copy, g_tdesc[i].desc, n * sizeof(WCHAR));
    }
    ReleaseSRWLockShared(&g_tdesc_lock);
    if (n > 256) { *d = heap_copy; return *d ? S_OK : E_OUTOFMEMORY; }
    if (n > 0) {
        *d = LocalAlloc(LMEM_FIXED, n * sizeof(WCHAR));
        if (*d) vx_memcpy(*d, tmp, n * sizeof(WCHAR));
        return *d ? S_OK : E_OUTOFMEMORY;
    }
    *d = LocalAlloc(LPTR, sizeof(WCHAR));
    return *d ? S_OK : E_OUTOFMEMORY;
}

/* CreateWaitableTimerExW is NOT wrapped: stripping CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
 * (0x2) makes Chromium/Electron/Discord skip timeBeginPeriod(1) and suffer 15.6ms jitter. */

/* Thread/process information classes added in Windows 8 and 10.
 *
 * Memory priority is the page priority Vista already has (the same 0-7
 * scale; Windows 8's MEMORY_PRIORITY_* values 1-5 are its lower part), set
 * and read through ntdll's ThreadPagePriority (24) and ProcessPagePriority
 * (39) classes, so Windows really applies it.
 *
 * Power throttling (Windows 10) and the leap-second opt-out are hints about
 * features this Windows does not have: the program gets what it would get
 * with the hint ignored, which Microsoft documents as allowed. The thread
 * dynamic-code opt-out is already true here (no Arbitrary Code Guard).
 * Anything else this Windows cannot do fails with ERROR_NOT_SUPPORTED. */
LONG WINAPI NtSetInformationThread(HANDLE, int, PVOID, ULONG);
LONG WINAPI NtQueryInformationThread(HANDLE, int, PVOID, ULONG, PULONG);
LONG WINAPI NtSetInformationProcess(HANDLE, int, PVOID, ULONG);
LONG WINAPI NtQueryInformationProcess(HANDLE, int, PVOID, ULONG, PULONG);
ULONG WINAPI RtlNtStatusToDosError(LONG);

#define VX_THREAD_PAGE_PRIORITY  24
#define VX_PROCESS_PAGE_PRIORITY 39
#define VX_MEMORY_PRIORITY_NORMAL 5

static BOOL nt_result(LONG st)
{
    if (st >= 0) return TRUE;
    SetLastError(RtlNtStatusToDosError(st));
    return FALSE;
}

static BOOL page_priority(HANDLE h, BOOL thread, BOOL set, LPVOID info, DWORD size)
{
    ULONG v;
    if (!info || size != sizeof(ULONG)) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (set) {
        v = *(ULONG *)info;
        if (v < 1 || v > VX_MEMORY_PRIORITY_NORMAL) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
        return nt_result(thread ? NtSetInformationThread(h, VX_THREAD_PAGE_PRIORITY, &v, sizeof(v))
                                : NtSetInformationProcess(h, VX_PROCESS_PAGE_PRIORITY, &v, sizeof(v)));
    }
    if (!nt_result(thread ? NtQueryInformationThread(h, VX_THREAD_PAGE_PRIORITY, &v, sizeof(v), NULL)
                          : NtQueryInformationProcess(h, VX_PROCESS_PAGE_PRIORITY, &v, sizeof(v), NULL)))
        return FALSE;
    *(ULONG *)info = v;
    return TRUE;
}

VX_EXPORT BOOL WINAPI vx_SetThreadInformation(HANDLE h, int cls, LPVOID info, DWORD size)
{
    VX_TRACE("SetThreadInformation");
#if VX_OS >= 602
    {   /* Windows 8 has the function, with ThreadMemoryPriority only */
        if (SetThreadInformation(h, (THREAD_INFORMATION_CLASS)cls, info, size)) return TRUE;
    }
#endif
    switch (cls) {
    case 0: /* ThreadMemoryPriority */
        return page_priority(h, TRUE, TRUE, info, size);
    case 2: /* ThreadDynamicCodePolicy: DWORD, THREAD_DYNAMIC_CODE_ALLOW (1) */
        if (!info || size != sizeof(DWORD)) break;
        return TRUE;
    case 3: /* ThreadPowerThrottling: THREAD_POWER_THROTTLING_STATE (3 ULONGs, version 1) */
        if (!info || size != 3 * sizeof(ULONG) || *(ULONG *)info != 1) break;
        return TRUE;
    case 1: /* ThreadAbsoluteCpuPriority */
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    SetLastError(ERROR_INVALID_PARAMETER);
    return FALSE;
}

VX_EXPORT BOOL WINAPI vx_GetThreadInformation(HANDLE h, int cls, LPVOID info, DWORD size)
{
    VX_TRACE("GetThreadInformation");
#if VX_OS >= 602
    {
        static BOOL (WINAPI *volatile p_fn)(HANDLE, int, LPVOID, DWORD);
        static volatile LONG done;
        if (!done) { p_fn = (BOOL (WINAPI *)(HANDLE, int, LPVOID, DWORD))(void *)vx_native(K32, "GetThreadInformation"); InterlockedExchange(&done, 1); }
        if (p_fn) {
            DWORD err;
            if (p_fn(h, cls, info, size)) return TRUE;
            err = GetLastError();
            if (err != ERROR_INVALID_PARAMETER && err != ERROR_NOT_SUPPORTED && err != ERROR_INVALID_FUNCTION) {
                SetLastError(err);
                return FALSE;
            }
        }
    }
#endif
    if (cls == 0 /* ThreadMemoryPriority */) return page_priority(h, TRUE, FALSE, info, size);
    SetLastError(cls >= 1 && cls <= 3 ? ERROR_NOT_SUPPORTED : ERROR_INVALID_PARAMETER);
    return FALSE;
}

VX_EXPORT BOOL WINAPI vx_SetProcessInformation(HANDLE h, int cls, LPVOID info, DWORD size)
{
    VX_TRACE("SetProcessInformation");
#if VX_OS >= 602
    {
        static BOOL (WINAPI *volatile p_fn)(HANDLE, int, LPVOID, DWORD);
        static volatile LONG done;
        if (!done) { p_fn = (BOOL (WINAPI *)(HANDLE, int, LPVOID, DWORD))(void *)vx_native(K32, "SetProcessInformation"); InterlockedExchange(&done, 1); }
        if (p_fn) {
            DWORD err;
            if (p_fn(h, cls, info, size)) return TRUE;
            err = GetLastError();
            if (err != ERROR_INVALID_PARAMETER && err != ERROR_NOT_SUPPORTED && err != ERROR_INVALID_FUNCTION) {
                SetLastError(err);
                return FALSE;
            }
        }
    }
#endif
    switch (cls) {
    case 0: /* ProcessMemoryPriority */
        return page_priority(h, FALSE, TRUE, info, size);
    case 4: /* ProcessPowerThrottling: PROCESS_POWER_THROTTLING_STATE (3 ULONGs, version 1) */
        if (!info || size != 3 * sizeof(ULONG) || *(ULONG *)info != 1) break;
        return TRUE;
    case 8: /* ProcessLeapSecondInfo: PROCESS_LEAP_SECOND_INFO (2 ULONGs); no leap seconds here */
        if (!info || size != 2 * sizeof(ULONG)) break;
        return TRUE;
    case 1:  /* ProcessMemoryExhaustionInfo (fail fast on commit failure) */
    case 3:  /* ProcessInPrivateInfo */
    case 5: case 6: case 10: case 11:
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    SetLastError(ERROR_INVALID_PARAMETER);
    return FALSE;
}

VX_EXPORT BOOL WINAPI vx_GetProcessInformation(HANDLE h, int cls, LPVOID info, DWORD size)
{
    VX_TRACE("GetProcessInformation");
#if VX_OS >= 602
    {
        static BOOL (WINAPI *volatile p_fn)(HANDLE, int, LPVOID, DWORD);
        static volatile LONG done;
        if (!done) { p_fn = (BOOL (WINAPI *)(HANDLE, int, LPVOID, DWORD))(void *)vx_native(K32, "GetProcessInformation"); InterlockedExchange(&done, 1); }
        if (p_fn) {
            DWORD err;
            if (p_fn(h, cls, info, size)) return TRUE;
            err = GetLastError();
            if (err != ERROR_INVALID_PARAMETER && err != ERROR_NOT_SUPPORTED && err != ERROR_INVALID_FUNCTION) {
                SetLastError(err);
                return FALSE;
            }
        }
    }
#endif
    if (cls == 0 /* ProcessMemoryPriority */) return page_priority(h, FALSE, FALSE, info, size);
    if (cls == 9 /* ProcessMachineTypeInfo */) {
        typedef struct { USHORT ProcessMachine; USHORT Res0; DWORD MachineAttributes; } VX_PROC_MACHINE_INFO;
        VX_PROC_MACHINE_INFO *m = (VX_PROC_MACHINE_INFO *)info;
        USHORT pm = 0, nm = 0;
        if (!info || size != sizeof(*m)) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
        extern BOOL WINAPI vx_IsWow64Process2(HANDLE, USHORT *, USHORT *);
        if (!vx_IsWow64Process2(h, &pm, &nm)) return FALSE;
        m->ProcessMachine = pm ? pm : nm;
        m->Res0 = 0;
        m->MachineAttributes = pm ? (1u | 4u) : (1u | 2u); /* UserEnabled | (Wow64Container or KernelEnabled) */
        return TRUE;
    }
    SetLastError(cls >= 1 && cls <= 11 ? ERROR_NOT_SUPPORTED : ERROR_INVALID_PARAMETER);
    return FALSE;
}

#if VX_OS < 601   /* Windows 7 and later have it: their .def forwards there */
VX_EXPORT HANDLE WINAPI vx_CreateRemoteThreadEx(HANDLE proc, LPSECURITY_ATTRIBUTES sa, SIZE_T stack,
        LPTHREAD_START_ROUTINE start, LPVOID param, DWORD flags, LPVOID attrs, LPDWORD tid)
{
    VX_TRACE("CreateRemoteThreadEx");
    /* Attribute lists here only carry group affinity / ideal processor. */
    return CreateRemoteThread(proc, sa, stack, start, param, flags, tid);
}
#endif

/* Per-thread error mode (Windows 7), stored per thread: in fiber-local storage,
 * which tells when a thread ends with a mode still set.
 * Vista has only the process-wide error mode. Programs set the thread mode to
 * SEM_FAILCRITICALERRORS around LoadLibrary calls that may fail, so that no error
 * box appears; while any thread has it set, it is set for the process too, and the
 * process's own setting comes back afterwards. */
#if VX_OS >= 601
void init_errmode(void) {}
#else   /* Windows 7 and later have them: their .def forwards there */
static DWORD g_fls = FLS_OUT_OF_INDEXES;
static SRWLOCK g_fce_lock = SRWLOCK_INIT;   /* the count and the process's mode change together */
static LONG g_fce_threads;
static BOOL g_fce_added;

static void count_mode(BOOL on)
{
    AcquireSRWLockExclusive(&g_fce_lock);
    if (on && ++g_fce_threads == 1) {
        UINT pm = GetErrorMode();
        g_fce_added = !(pm & SEM_FAILCRITICALERRORS);
        if (g_fce_added) SetErrorMode(pm | SEM_FAILCRITICALERRORS);
    } else if (!on && --g_fce_threads == 0 && g_fce_added) {
        g_fce_added = FALSE;
        SetErrorMode(GetErrorMode() & ~SEM_FAILCRITICALERRORS);
    }
    ReleaseSRWLockExclusive(&g_fce_lock);
}

BOOLEAN NTAPI RtlDllShutdownInProgress(void);
static void WINAPI errmode_thread_end(PVOID mode)
{
    /* the process ends: a thread Windows stopped may hold the lock, and the
     * mode no longer matters */
    if (RtlDllShutdownInProgress()) return;
    if ((ULONG_PTR)mode & SEM_FAILCRITICALERRORS) count_mode(FALSE);
}

void init_errmode(void) { g_fls = FlsAlloc(errmode_thread_end); }

VX_EXPORT DWORD WINAPI vx_GetThreadErrorMode(void)
{
    VX_TRACE("GetThreadErrorMode");
    return g_fls == FLS_OUT_OF_INDEXES ? 0 : (DWORD)(ULONG_PTR)FlsGetValue(g_fls);
}

VX_EXPORT BOOL WINAPI vx_SetThreadErrorMode(DWORD mode, LPDWORD old)
{
    VX_TRACE("SetThreadErrorMode");
    DWORD prev;
    if (mode & ~(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    prev = vx_GetThreadErrorMode();
    if (old) *old = prev;
    /* (not remembered for this thread: then nothing could take it back) */
    if (g_fls == FLS_OUT_OF_INDEXES || !FlsSetValue(g_fls, (LPVOID)(ULONG_PTR)mode)) return TRUE;
    if ((mode ^ prev) & SEM_FAILCRITICALERRORS) count_mode((mode & SEM_FAILCRITICALERRORS) != 0);
    return TRUE;
}

VX_EXPORT void WINAPI vx_RaiseFailFastException(PEXCEPTION_RECORD rec, PCONTEXT ctx, DWORD flags)
{
    VX_TRACE("RaiseFailFastException");
    TerminateProcess(GetCurrentProcess(), rec ? rec->ExceptionCode : 0xC0000602 /* STATUS_FAIL_FAST_EXCEPTION */);
}

VX_EXPORT BOOL WINAPI vx_SetWaitableTimerEx(HANDLE h, const LARGE_INTEGER *due, LONG period,
        PTIMERAPCROUTINE fn, LPVOID arg, PVOID reason, ULONG delay)
{
    VX_TRACE("SetWaitableTimerEx");
    return SetWaitableTimer(h, due, period, fn, arg, FALSE);
}
#endif

VX_EXPORT BOOL WINAPI vx_GetOverlappedResultEx(HANDLE h, LPOVERLAPPED ov, LPDWORD bytes, DWORD ms, BOOL alertable)
{
    VX_TRACE("GetOverlappedResultEx");
    if (!ov) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (ms && ov->Internal == STATUS_PENDING) {
        HANDLE ev = ov->hEvent ? (HANDLE)((ULONG_PTR)ov->hEvent & ~(ULONG_PTR)1) : h;
        DWORD start = GetTickCount(), rem = ms;
        while (ov->Internal == STATUS_PENDING) {
            DWORD r = WaitForSingleObjectEx(ev, rem, alertable);
            if (r == WAIT_TIMEOUT) { SetLastError(WAIT_TIMEOUT); return FALSE; }
            if (r == WAIT_IO_COMPLETION) { SetLastError(WAIT_IO_COMPLETION); return FALSE; }
            if (r == WAIT_FAILED) return FALSE;
            if (ov->Internal == STATUS_PENDING) {
                if (ms != INFINITE) {
                    DWORD el = GetTickCount() - start;
                    if (el >= ms) { SetLastError(WAIT_TIMEOUT); return FALSE; }
                    rem = ms - el;
                }
                SleepEx(1, alertable);
            }
        }
    }
    return GetOverlappedResult(h, ov, bytes, FALSE);
}

/* Windows 11 24H2: FlsGetValue/TlsGetValue without touching LastError */
VX_EXPORT PVOID WINAPI vx_FlsGetValue2(DWORD index)
{
    DWORD e = GetLastError();
    PVOID v = FlsGetValue(index);
    VX_TRACE("FlsGetValue2");
    SetLastError(e);
    return v;
}

VX_EXPORT PVOID WINAPI vx_TlsGetValue2(DWORD index)
{
    DWORD e = GetLastError();
    PVOID v = TlsGetValue(index);
    VX_TRACE("TlsGetValue2");
    SetLastError(e);
    return v;
}

VX_EXPORT BOOL WINAPI vx_GetProcessDefaultCpuSets(HANDLE p, PULONG ids, ULONG cap, PULONG req)
{
    VX_TRACE("GetProcessDefaultCpuSets");
    (void)p; (void)ids; (void)cap;
    if (!req) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    *req = 0;
    return TRUE;
}
VX_EXPORT BOOL WINAPI vx_SetProcessDefaultCpuSets(HANDLE p, const ULONG *ids, ULONG n) { VX_TRACE("SetProcessDefaultCpuSets"); (void)p; (void)ids; (void)n; return TRUE; }
VX_EXPORT BOOL WINAPI vx_GetThreadSelectedCpuSets(HANDLE t, PULONG ids, ULONG cap, PULONG req)
{
    VX_TRACE("GetThreadSelectedCpuSets");
    (void)t; (void)ids; (void)cap;
    if (!req) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    *req = 0;
    return TRUE;
}
VX_EXPORT BOOL WINAPI vx_SetThreadSelectedCpuSets(HANDLE t, const ULONG *ids, ULONG n) { VX_TRACE("SetThreadSelectedCpuSets"); (void)t; (void)ids; (void)n; return TRUE; }
