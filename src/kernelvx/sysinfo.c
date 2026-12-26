/* kernelvx - system information: processor groups, timers, firmware. */
#include "../common/vx.h"

/* ---- time ------------------------------------------------------------------
 * GetSystemTimePreciseAsFileTime (Windows 8). The normal clock only moves
 * once per timer tick (every 15.6 ms, or 1 ms while a program asked for a
 * finer timer), which makes time measured with it jump. Between ticks the
 * performance counter interpolates: each new tick value is paired with the
 * counter reading at the moment it was first seen, and the result is never
 * allowed to run past the next tick, so it stays within a tick of the
 * normal clock and follows it when the clock is set.
 *
 * Programs call this often and expect it to be cheap (on Windows 8 it is a
 * few nanoseconds). Where the performance counter is a slow hardware timer
 * (HPET or ACPI on many Vista-era PCs, and in virtual machines: measured
 * 6 us per call), the processor's own counter takes its place on Vista and 7 (qpc.c).
 * Without one interpolating would make every call that slow, so there it
 * returns the normal clock, which is what these programs get on Windows 7. */
#if VX_OS < 602
BOOL WINAPI vx_QueryPerformanceCounter(LARGE_INTEGER *);        /* qpc.c */
BOOL counter_is_fast(void);
#else
#define vx_QueryPerformanceCounter QueryPerformanceCounter
#define counter_is_fast() FALSE
#endif
typedef struct {
    volatile LONG seq;              /* odd while being updated */
    ULONGLONG tick;                 /* the clock at the current tick */
    LONGLONG qpc;                   /* counter when that tick was first seen */
    volatile ULONGLONG last;        /* the latest time told */
} vx_clock;
static LONGLONG g_qpf;
static volatile LONG g_clk_mode;    /* 0 not decided, 1 interpolate, 2 normal clock only */

static LONG decide_clock(void)
{
    LARGE_INTEGER f, a, b;
    int i;
    LONG mode = 2;
    if (QueryPerformanceFrequency(&f) && f.QuadPart > 0) {
        g_qpf = f.QuadPart;
        QueryPerformanceCounter(&a);
        for (i = 0; i < 16; i++) QueryPerformanceCounter(&b);
        /* 16 calls in under 16 * 300 ns (and monotonic): cheap enough */
        if (b.QuadPart >= a.QuadPart && (b.QuadPart - a.QuadPart) * 10000000 < f.QuadPart * 48) mode = 1;
    }
    InterlockedExchange(&g_clk_mode, mode);
    return mode;
}

static ULONGLONG ft64(const FILETIME *f) { return ((ULONGLONG)f->dwHighDateTime << 32) | f->dwLowDateTime; }

/* counter ticks -> 100 ns units, for spans below a few seconds */
static ULONGLONG to_100ns(ULONGLONG d)
{
    ULONGLONG f = (ULONGLONG)g_qpf;
    if (d >= f) return 10000000;    /* a second or more: clamped by the caller anyway */
#ifdef _WIN64
    return d * 10000000 / f;        /* d < f: no overflow below 1.8 THz */
#else
    while (f > 0x7FFFFFFF) { f >>= 1; d >>= 1; }     /* MulDiv takes ints (no 64-bit division here) */
    return (ULONGLONG)(DWORD)MulDiv((int)d, 10000000, (int)f);
#endif
}

static ULONGLONG clamp_monotonic(volatile ULONGLONG *last, ULONGLONG est)
{
    ULONGLONG prev = __atomic_load_n(last, __ATOMIC_RELAXED);
    for (;;) {
        ULONGLONG next = (est < prev && prev - est < 10000000ULL) ? prev : est;
        if (next == prev) return prev;
        if (__atomic_compare_exchange_n(last, &prev, next, 1, __ATOMIC_RELAXED, __ATOMIC_RELAXED))
            return next;
    }
}

/* always: also with a slow counter. For the interrupt times, which programs ask
 * for when they want the finest clock there is (frame pacing), not on every log line. */
static ULONGLONG precise_time(vx_clock *k, ULONGLONG (*read)(void), BOOL always)
{
    LARGE_INTEGER q;
    ULONGLONG now, coarse, tick, est;
    LONGLONG qpc;
    LONG s, mode = g_clk_mode;
    int tries = 0;
    if (!mode) mode = decide_clock();
    if (mode != 1 && !counter_is_fast() && (!always || !g_qpf)) {
        now = read();
        if (g_qpf && now != k->last) {                  /* once a tick: so that it finds out its rate */
            k->last = now;
            vx_QueryPerformanceCounter(&q);
        }
        return now;
    }
    now = read();
    do {
        coarse = now;
        vx_QueryPerformanceCounter(&q);
        now = read();
    } while (now != coarse && ++tries < 4);
    s = k->seq;
    MemoryBarrier();
    tick = k->tick;
    qpc = k->qpc;
    MemoryBarrier();
    if (tries >= 4 || (s & 1) || k->seq != s || tick != coarse || q.QuadPart < qpc) {
        if (tries < 4 && !(s & 1) && tick != coarse && InterlockedCompareExchange(&k->seq, s + 1, s) == s) {
            k->tick = coarse;
            k->qpc = q.QuadPart;
            InterlockedExchange(&k->seq, s + 2);
        }
        return clamp_monotonic(&k->last, now);
    }
    est = coarse + to_100ns((ULONGLONG)(q.QuadPart - qpc));
    /* never past the next tick (the largest tick Windows uses is 15.6 ms) */
    if (est > coarse + 156249) est = coarse + 156249;
    return clamp_monotonic(&k->last, est);
}

#if VX_OS < 602
static ULONGLONG system_time(void)
{
    FILETIME c;
    GetSystemTimeAsFileTime(&c);
    return ft64(&c);
}

VX_EXPORT void WINAPI vx_GetSystemTimePreciseAsFileTime(LPFILETIME ft)
{
    static vx_clock clock;
    ULONGLONG t;
    VX_TRACE("GetSystemTimePreciseAsFileTime");
    if (!ft) return;
    t = precise_time(&clock, system_time, FALSE);
    ft->dwLowDateTime = (DWORD)t;
    ft->dwHighDateTime = (DWORD)(t >> 32);
}
#endif

/* KUSER_SHARED_DATA.InterruptTime, readable from user mode on every NT.
 * Vista keeps no "unbiased" time (without the time the PC slept), so
 * QueryUnbiasedInterruptTime there includes sleep. The "Precise" forms
 * (Windows 10) interpolate between ticks as above. */
#if VX_OS < 601   /* Windows 7 and later have it: their .def forwards there */
VX_EXPORT BOOL WINAPI vx_QueryUnbiasedInterruptTime(PULONGLONG t)
{
    VX_TRACE("QueryUnbiasedInterruptTime");
    if (!t) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    *t = vx_interrupt_time();
    return TRUE;
}
#endif
VX_EXPORT void WINAPI vx_QueryInterruptTime(PULONGLONG t) { VX_TRACE("QueryInterruptTime"); *t = vx_interrupt_time(); }
VX_EXPORT void WINAPI vx_QueryInterruptTimePrecise(PULONGLONG t)
{
    static vx_clock clock;
    VX_TRACE("QueryInterruptTimePrecise");
    *t = precise_time(&clock, vx_interrupt_time, TRUE);
}

static ULONGLONG unbiased_time(void)
{
#if VX_OS >= 601
    ULONGLONG t;
    if (QueryUnbiasedInterruptTime(&t)) return t;
#endif
    return vx_interrupt_time();
}

VX_EXPORT void WINAPI vx_QueryUnbiasedInterruptTimePrecise(PULONGLONG t)
{
    static vx_clock clock;
    VX_TRACE("QueryUnbiasedInterruptTimePrecise");
    *t = precise_time(&clock, unbiased_time, TRUE);
}

/* ---- processor groups (Windows 7). Vista always has exactly one group. -- */
#if VX_OS < 601   /* Windows 7 and later have it: their .def forwards there */
static DWORD ncpu(void) { SYSTEM_INFO si; GetSystemInfo(&si); return si.dwNumberOfProcessors; }

VX_EXPORT DWORD WINAPI vx_GetActiveProcessorCount(WORD group)
{
    VX_TRACE("GetActiveProcessorCount");
    if (group && group != ALL_PROCESSOR_GROUPS) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    return ncpu();
}
VX_EXPORT DWORD WINAPI vx_GetMaximumProcessorCount(WORD group) { VX_TRACE("GetMaximumProcessorCount"); return vx_GetActiveProcessorCount(group); }
VX_EXPORT WORD WINAPI vx_GetActiveProcessorGroupCount(void) { VX_TRACE("GetActiveProcessorGroupCount"); return 1; }
VX_EXPORT WORD WINAPI vx_GetMaximumProcessorGroupCount(void) { VX_TRACE("GetMaximumProcessorGroupCount"); return 1; }

VX_EXPORT void WINAPI vx_GetCurrentProcessorNumberEx(PPROCESSOR_NUMBER p)
{
    VX_TRACE("GetCurrentProcessorNumberEx");
    p->Group = 0;
    p->Number = (BYTE)GetCurrentProcessorNumber();
    p->Reserved = 0;
}
#endif

typedef struct {
    LONG ExitStatus; PVOID TebBaseAddress; PVOID UniqueProcess, UniqueThread;
    ULONG_PTR AffinityMask; LONG Priority, BasePriority;
} VX_THREAD_BASIC_INFORMATION;
LONG WINAPI NtQueryInformationThread(HANDLE, int, PVOID, ULONG, PULONG);

#if VX_OS < 601   /* Windows 7 and later have it: their .def forwards there */
VX_EXPORT BOOL WINAPI vx_GetThreadGroupAffinity(HANDLE h, PGROUP_AFFINITY ga)
{
    VX_TRACE("GetThreadGroupAffinity");
    VX_THREAD_BASIC_INFORMATION tbi;
    if (NtQueryInformationThread(h, 0 /* ThreadBasicInformation */, &tbi, sizeof(tbi), NULL) < 0) {
        SetLastError(ERROR_INVALID_HANDLE);
        return FALSE;
    }
    vx_memset(ga, 0, sizeof(*ga));
    ga->Mask = tbi.AffinityMask;
    return TRUE;
}

VX_EXPORT BOOL WINAPI vx_SetThreadGroupAffinity(HANDLE h, const GROUP_AFFINITY *ga, PGROUP_AFFINITY prev)
{
    VX_TRACE("SetThreadGroupAffinity");
    DWORD_PTR old;
    if (!ga || ga->Group) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    old = SetThreadAffinityMask(h, ga->Mask);
    if (!old) return FALSE;
    if (prev) { vx_memset(prev, 0, sizeof(*prev)); prev->Mask = old; }
    return TRUE;
}

VX_EXPORT BOOL WINAPI vx_GetProcessGroupAffinity(HANDLE h, PUSHORT count, PUSHORT groups)
{
    VX_TRACE("GetProcessGroupAffinity");
    if (!count) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (*count < 1 || !groups) { *count = 1; SetLastError(ERROR_INSUFFICIENT_BUFFER); return FALSE; }
    *count = 1;
    groups[0] = 0;
    return TRUE;
}

VX_EXPORT BOOL WINAPI vx_GetNumaNodeProcessorMaskEx(USHORT node, PGROUP_AFFINITY ga)
{
    VX_TRACE("GetNumaNodeProcessorMaskEx");
    ULONGLONG m;
    if (!GetNumaNodeProcessorMask((UCHAR)node, &m)) return FALSE;
    vx_memset(ga, 0, sizeof(*ga));
    ga->Mask = (KAFFINITY)m;
    return TRUE;
}

VX_EXPORT BOOL WINAPI vx_GetNumaProximityNodeEx(ULONG prox, PUSHORT node)
{
    VX_TRACE("GetNumaProximityNodeEx");
    if (prox) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    *node = 0;
    return TRUE;
}

VX_EXPORT BOOL WINAPI vx_GetNumaProcessorNodeEx(PPROCESSOR_NUMBER p, PUSHORT node)
{
    VX_TRACE("GetNumaProcessorNodeEx");
    UCHAR n = 0;
    if (!p || !node || p->Group) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (!GetNumaProcessorNode(p->Number, &n)) { *node = 0xFFFF; return FALSE; }
    *node = n;
    return TRUE;
}
#endif

/* SetThreadIdealProcessor(h, MAXIMUM_PROCESSORS) reads the current one */
#if VX_OS < 601   /* Windows 7 and later have it: their .def forwards there */
VX_EXPORT BOOL WINAPI vx_GetThreadIdealProcessorEx(HANDLE h, PPROCESSOR_NUMBER p)
{
    VX_TRACE("GetThreadIdealProcessorEx");
    DWORD cur = SetThreadIdealProcessor(h, MAXIMUM_PROCESSORS);
    if (cur == (DWORD)-1 || !p) return FALSE;
    p->Group = 0; p->Number = (BYTE)cur; p->Reserved = 0;
    return TRUE;
}

VX_EXPORT BOOL WINAPI vx_SetThreadIdealProcessorEx(HANDLE h, PPROCESSOR_NUMBER ideal, PPROCESSOR_NUMBER prev)
{
    VX_TRACE("SetThreadIdealProcessorEx");
    DWORD old;
    if (!ideal || ideal->Group) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if ((old = SetThreadIdealProcessor(h, ideal->Number)) == (DWORD)-1) return FALSE;
    if (prev) { prev->Group = 0; prev->Number = (BYTE)old; prev->Reserved = 0; }
    return TRUE;
}

VX_EXPORT BOOL WINAPI vx_GetNumaNodeNumberFromHandle(HANDLE h, PUSHORT node) { VX_TRACE("GetNumaNodeNumberFromHandle"); *node = 0; return TRUE; }

static BYTE popcount(ULONG_PTR m) { BYTE n = 0; while (m) { n += (BYTE)(m & 1); m >>= 1; } return n; }

/* GetLogicalProcessorInformationEx (Windows 7), built from the Vista-era
 * GetLogicalProcessorInformation. Callers walk the result by each entry's
 * Size, so a fixed entry size is fine. */
VX_EXPORT BOOL WINAPI vx_GetLogicalProcessorInformationEx(LOGICAL_PROCESSOR_RELATIONSHIP rel,
        PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX out, PDWORD len)
{
    VX_TRACE("GetLogicalProcessorInformationEx");
    SYSTEM_LOGICAL_PROCESSOR_INFORMATION *src = NULL;
    DWORD srclen = 0, need = 0, n, i;
    const DWORD esz = sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX);
    BOOL all = (rel == RelationAll);
    BYTE *w = (BYTE *)out;
    DWORD_PTR pmask, smask;

    if (!len) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    /* dies, modules (Windows 10): what Windows 8 and 8.1 answer to a relation they do not know */
    if ((DWORD)rel > RelationGroup && !all) { SetLastError(ERROR_GEN_FAILURE); return FALSE; }
    GetLogicalProcessorInformation(NULL, &srclen);
    if (!srclen || !(src = HeapAlloc(GetProcessHeap(), 0, srclen))) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return FALSE; }
    if (!GetLogicalProcessorInformation(src, &srclen)) { HeapFree(GetProcessHeap(), 0, src); return FALSE; }
    n = srclen / sizeof(*src);

    for (i = 0; i < n; i++)
        if (src[i].Relationship <= RelationProcessorPackage && (all || src[i].Relationship == rel)) need += esz;
    if (all || rel == RelationGroup) need += esz;

    if (*len < need || !out) {
        *len = need;
        HeapFree(GetProcessHeap(), 0, src);
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return FALSE;
    }
    vx_memset(out, 0, need);
    for (i = 0; i < n; i++) {
        SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX *e = (void *)w;
        LOGICAL_PROCESSOR_RELATIONSHIP r = src[i].Relationship;
        if (r > RelationProcessorPackage || !(all || r == rel)) continue;
        e->Relationship = r;
        e->Size = esz;
        switch (r) {
        case RelationProcessorCore:
        case RelationProcessorPackage:
            e->Processor.Flags = r == RelationProcessorCore ? src[i].ProcessorCore.Flags : 0;
            e->Processor.GroupCount = 1;
            e->Processor.GroupMask[0].Mask = src[i].ProcessorMask;
            break;
        case RelationNumaNode:
            e->NumaNode.NodeNumber = src[i].NumaNode.NodeNumber;
            e->NumaNode.GroupMask.Mask = src[i].ProcessorMask;
            break;
        case RelationCache:
            e->Cache.Level = src[i].Cache.Level;
            e->Cache.Associativity = src[i].Cache.Associativity;
            e->Cache.LineSize = src[i].Cache.LineSize;
            e->Cache.CacheSize = src[i].Cache.Size;
            e->Cache.Type = src[i].Cache.Type;
            e->Cache.GroupMask.Mask = src[i].ProcessorMask;
            break;
        default: break;
        }
        w += esz;
    }
    if (all || rel == RelationGroup) {
        SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX *e = (void *)w;
        GetProcessAffinityMask(GetCurrentProcess(), &pmask, &smask);
        e->Relationship = RelationGroup;
        e->Size = esz;
        e->Group.MaximumGroupCount = e->Group.ActiveGroupCount = 1;
        e->Group.GroupInfo[0].MaximumProcessorCount = e->Group.GroupInfo[0].ActiveProcessorCount = popcount(smask);
        e->Group.GroupInfo[0].ActiveProcessorMask = smask;
    }
    *len = need;
    HeapFree(GetProcessHeap(), 0, src);
    return TRUE;
}
#endif

VX_EXPORT HRESULT WINAPI vx_GetMachineTypeAttributes(USHORT machine, int *attr)
{
    SYSTEM_INFO si;
    VX_TRACE("GetMachineTypeAttributes");
    if (!attr) return E_INVALIDARG;
    GetNativeSystemInfo(&si);
    *attr = 0;
    if (machine == IMAGE_FILE_MACHINE_I386)
        *attr = (si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64) ? (1 | 4) : (1 | 2); /* UserEnabled | (Wow64Container or KernelEnabled) */
    else if (machine == IMAGE_FILE_MACHINE_AMD64 && si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64) *attr = 1 | 2;
    return S_OK;
}

#if VX_OS < 601   /* Windows 7 and later have it: their .def forwards there */
VX_EXPORT DWORD64 WINAPI vx_GetEnabledXStateFeatures(void) { VX_TRACE("GetEnabledXStateFeatures"); return 3; /* x87 + SSE */ }
#endif

/* ---- firmware / architecture -------------------------------------------- */
DWORD WINAPI GetFirmwareEnvironmentVariableW(LPCWSTR, LPCWSTR, PVOID, DWORD);
VX_EXPORT BOOL WINAPI vx_GetFirmwareType(PFIRMWARE_TYPE t)
{
    VX_TRACE("GetFirmwareType");
    if (!t) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    /* Documented test: on BIOS systems this fails with ERROR_INVALID_FUNCTION. */
    GetFirmwareEnvironmentVariableW(L"", L"{00000000-0000-0000-0000-000000000000}", NULL, 0);
    *t = GetLastError() == ERROR_INVALID_FUNCTION ? FirmwareTypeBios : FirmwareTypeUefi;
    return TRUE;
}

/* IsProcessorFeaturePresent: Windows 10 2004 and later answer for SSSE3 to
 * AVX-512 and more; older Windows says no to those whatever the processor
 * has, and the program then refuses it ("A processor (CPU) with SSE4.2
 * support is required": paint.net's setup). Windows' own yes stays a yes.
 * AVX and what builds on it only where Windows saves its registers. */
static void cpu_ask(DWORD leaf, DWORD *r)
{
    __asm__ volatile("cpuid" : "=a"(r[0]), "=b"(r[1]), "=c"(r[2]), "=d"(r[3]) : "a"(leaf), "c"(0));
}
VX_EXPORT BOOL WINAPI vx_IsProcessorFeaturePresent(DWORD f)
{
    DWORD top[4], one[4], seven[4] = { 0, 0, 0, 0 }, ext[4], lo = 0, hi = 0;
    BOOL avx;
    VX_TRACE("IsProcessorFeaturePresent");
    if (IsProcessorFeaturePresent(f)) return TRUE;
    if (f != 28 && f != 32 && !(f >= 36 && f <= 42) && f != 60) return FALSE;
    cpu_ask(0, top);
    cpu_ask(1, one);
    if (top[0] >= 7) cpu_ask(7, seven);
    if (one[2] >> 27 & 1) __asm__ volatile(".byte 0x0f, 0x01, 0xd0" : "=a"(lo), "=d"(hi) : "c"(0));     /* xgetbv */
    avx = (one[2] >> 28 & 1) && (lo & 6) == 6;
    switch (f) {
    case 28: return one[2] >> 30 & 1;                       /* RDRAND */
    case 32:                                                /* RDTSCP */
        cpu_ask(0x80000000, ext);
        if (ext[0] < 0x80000001) return FALSE;
        cpu_ask(0x80000001, ext);
        return ext[3] >> 27 & 1;
    case 36: return one[2] >> 9 & 1;                        /* SSSE3 */
    case 37: return one[2] >> 19 & 1;                       /* SSE4.1 */
    case 38: return one[2] >> 20 & 1;                       /* SSE4.2 */
    case 39: return avx;
    case 40: return avx && (seven[1] >> 5 & 1);             /* AVX2 */
    case 41: return avx && (lo & 0xE0) == 0xE0 && (seven[1] >> 16 & 1);     /* AVX-512F */
    case 42: return seven[1] >> 9 & 1;                      /* ERMS */
    }
    return avx && (seven[1] >> 8 & 1);                      /* 60: BMI2 (VEX-coded, as AVX) */
}

VX_EXPORT BOOL WINAPI vx_IsWow64Process2(HANDLE h, USHORT *pm, USHORT *nm)
{
    VX_TRACE("IsWow64Process2");
    BOOL wow = FALSE;
    SYSTEM_INFO si;
    if (!IsWow64Process(h, &wow)) return FALSE;
    GetNativeSystemInfo(&si);
    *pm = wow ? IMAGE_FILE_MACHINE_I386 : IMAGE_FILE_MACHINE_UNKNOWN;
    if (nm) *nm = si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64 ? IMAGE_FILE_MACHINE_AMD64 : IMAGE_FILE_MACHINE_I386;
    return TRUE;
}

/* Windows 10 2004+: CET hardware shadow stack support (not available on Vista/7/8). */
VX_EXPORT BOOL WINAPI vx_IsUserCetAvailableInEnvironment(DWORD env)
{
    VX_TRACE("IsUserCetAvailableInEnvironment");
    (void)env;
    return FALSE;
}

/* Windows 10+: 64-bit time adjustment values (same 100ns units as GetSystemTimeAdjustment). */
VX_EXPORT BOOL WINAPI vx_GetSystemTimeAdjustmentPrecise(PDWORD64 adj, PDWORD64 inc, PBOOL disabled)
{
    DWORD a = 0, i = 0;
    VX_TRACE("GetSystemTimeAdjustmentPrecise");
    if (!adj || !inc || !disabled) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (!GetSystemTimeAdjustment(&a, &i, disabled)) return FALSE;
    *adj = (DWORD64)a;
    *inc = (DWORD64)i;
    return TRUE;
}

#if VX_OS < 601
VX_EXPORT BOOL WINAPI vx_QueryIdleProcessorCycleTimeEx(USHORT group, PULONG len, PULONG64 times)
{
    VX_TRACE("QueryIdleProcessorCycleTimeEx");
    if (group != 0) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    return QueryIdleProcessorCycleTime(len, times);
}
#endif

/* ---- more system information ---------------------------------------------- */
typedef LONG NTSTATUS;
typedef struct { USHORT Length, MaximumLength; PWSTR Buffer; } vx_ustr;
NTSTATUS NTAPI NtQuerySystemInformation(ULONG, PVOID, ULONG, PULONG);
NTSTATUS NTAPI NtQuerySystemEnvironmentValueEx(vx_ustr *, GUID *, PVOID, PULONG, PULONG);
typedef NTSTATUS (NTAPI *setenv_fn)(vx_ustr *, GUID *, PVOID, ULONG, ULONG);  /* not in Wine's import library */
NTSTATUS NTAPI RtlGUIDFromString(vx_ustr *, GUID *);
ULONG NTAPI RtlNtStatusToDosError(NTSTATUS);

static void ustr(vx_ustr *u, const WCHAR *s)
{
    SIZE_T n = s ? vx_wcslen(s) * sizeof(WCHAR) : 0;
    if (n > 0xFFFC) n = 0xFFFC;
    u->Length = (USHORT)n;
    u->MaximumLength = (USHORT)(n + (s ? sizeof(WCHAR) : 0));
    u->Buffer = (PWSTR)s;
}

static BOOL nt_fail(NTSTATUS st)
{
    SetLastError(RtlNtStatusToDosError(st));
    return FALSE;
}

/* an ANSI argument as UTF-16 on the process heap (free with HeapFree); NULL stays NULL */
static WCHAR *to_wide(const char *s, BOOL *ok)
{
    WCHAR *w;
    int n;
    *ok = TRUE;
    if (!s) return NULL;
    n = MultiByteToWideChar(CP_ACP, 0, s, -1, NULL, 0);
    if (n <= 0 || !(w = HeapAlloc(GetProcessHeap(), 0, (SIZE_T)n * sizeof(WCHAR)))) {
        *ok = FALSE;
        SetLastError(n <= 0 ? ERROR_INVALID_PARAMETER : ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    MultiByteToWideChar(CP_ACP, 0, s, -1, w, n);
    return w;
}

/* IsWow64GuestMachineSupported (Windows 10 1709): can this Windows run
 * programs for another architecture under WOW64? Here only 32-bit x86 on x64. */
VX_EXPORT HRESULT WINAPI vx_IsWow64GuestMachineSupported(USHORT machine, BOOL *supported)
{
    SYSTEM_INFO si;
    VX_TRACE("IsWow64GuestMachineSupported");
    if (!supported) return E_INVALIDARG;
    GetNativeSystemInfo(&si);
    *supported = machine == IMAGE_FILE_MACHINE_I386 && si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64;
    return S_OK;
}

/* GetNumaAvailableMemoryNodeEx (Windows 7): the node number as a USHORT */
VX_EXPORT BOOL WINAPI vx_GetNumaAvailableMemoryNodeEx(USHORT node, PULONGLONG bytes)
{
    VX_TRACE("GetNumaAvailableMemoryNodeEx");
    if (node > 0xFF) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    return GetNumaAvailableMemoryNode((UCHAR)node, bytes);
}

/* GetProcessorSystemCycleTime (Windows 7): the cycles each processor of a
 * group has run, from SystemProcessorCycleTimeInformation (108, Vista).
 * These Windows have one group. */
VX_EXPORT BOOL WINAPI vx_GetProcessorSystemCycleTime(USHORT group, PVOID buf, PDWORD len)
{
    SYSTEM_INFO si;
    DWORD need;
    ULONG got = 0;
    NTSTATUS st;
    VX_TRACE("GetProcessorSystemCycleTime");
    if (!len || group != 0) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    GetSystemInfo(&si);
    need = si.dwNumberOfProcessors * (DWORD)sizeof(DWORD64);
    if (!buf || *len < need) {
        *len = need;
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return FALSE;
    }
    st = NtQuerySystemInformation(108 /* SystemProcessorCycleTimeInformation */, buf, need, &got);
    if (st < 0) return nt_fail(st);
    *len = got ? got : need;
    return TRUE;
}

/* IsNativeVhdBoot (Windows 8): Windows started from a virtual disk? Vista
 * and 7 Enterprise/Ultimate can, from 7 on; asked, they never say so. */
VX_EXPORT BOOL WINAPI vx_IsNativeVhdBoot(PBOOL vhd)
{
    VX_TRACE("IsNativeVhdBoot");
    if (!vhd) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    *vhd = FALSE;
    return TRUE;
}

/* ---- firmware variables with their attributes (Windows 8) ------------------
 * The Ex forms also give the variable's attributes (non-volatile, boot or run
 * time access). Vista's ntdll has the system calls they are made of; on a PC
 * with a BIOS those fail with ERROR_INVALID_FUNCTION, as on Windows 8. The
 * caller needs SeSystemEnvironmentPrivilege, as there. */
VX_EXPORT DWORD WINAPI vx_GetFirmwareEnvironmentVariableExW(LPCWSTR name, LPCWSTR guid, PVOID buf, DWORD size, PDWORD attrs)
{
    vx_ustr n, g;
    GUID vendor;
    ULONG len = size, attr = 0;
    NTSTATUS st;
    VX_TRACE("GetFirmwareEnvironmentVariableExW");
    if (!name || !guid) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    ustr(&n, name);
    ustr(&g, guid);
    if ((st = RtlGUIDFromString(&g, &vendor)) < 0) return nt_fail(st);
    if ((st = NtQuerySystemEnvironmentValueEx(&n, &vendor, buf, &len, &attr)) < 0) return nt_fail(st);
    if (attrs) *attrs = attr;
    return len;
}

VX_EXPORT DWORD WINAPI vx_GetFirmwareEnvironmentVariableExA(LPCSTR name, LPCSTR guid, PVOID buf, DWORD size, PDWORD attrs)
{
    BOOL ok1, ok2;
    WCHAR *wn = to_wide(name, &ok1), *wg = to_wide(guid, &ok2);
    DWORD r = 0;
    VX_TRACE("GetFirmwareEnvironmentVariableExA");
    if (ok1 && ok2) r = vx_GetFirmwareEnvironmentVariableExW(wn, wg, buf, size, attrs);
    if (wn) HeapFree(GetProcessHeap(), 0, wn);
    if (wg) HeapFree(GetProcessHeap(), 0, wg);
    return r;
}

VX_EXPORT BOOL WINAPI vx_SetFirmwareEnvironmentVariableExW(LPCWSTR name, LPCWSTR guid, PVOID value, DWORD size, DWORD attrs)
{
    vx_ustr n, g;
    GUID vendor;
    NTSTATUS st;
    setenv_fn set = (setenv_fn)(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtSetSystemEnvironmentValueEx");
    VX_TRACE("SetFirmwareEnvironmentVariableExW");
    if (!name || !guid) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (!set) { SetLastError(ERROR_INVALID_FUNCTION); return FALSE; }
    ustr(&n, name);
    ustr(&g, guid);
    if ((st = RtlGUIDFromString(&g, &vendor)) < 0) return nt_fail(st);
    if ((st = set(&n, &vendor, value, size, attrs)) < 0) return nt_fail(st);
    return TRUE;
}

VX_EXPORT BOOL WINAPI vx_SetFirmwareEnvironmentVariableExA(LPCSTR name, LPCSTR guid, PVOID value, DWORD size, DWORD attrs)
{
    BOOL ok1, ok2, r = FALSE;
    WCHAR *wn = to_wide(name, &ok1), *wg = to_wide(guid, &ok2);
    VX_TRACE("SetFirmwareEnvironmentVariableExA");
    if (ok1 && ok2) r = vx_SetFirmwareEnvironmentVariableExW(wn, wg, value, size, attrs);
    if (wn) HeapFree(GetProcessHeap(), 0, wn);
    if (wg) HeapFree(GetProcessHeap(), 0, wg);
    return r;
}

/* ---- enclaves (Windows 10): none of these Windows has them -----------------
 * Programs ask IsEnclaveTypeSupported first (Chromium, .NET, SQL clients)
 * and go without; a program importing the others loads, and is told no. */
VX_EXPORT BOOL WINAPI vx_IsEnclaveTypeSupported(DWORD type)
{
    VX_TRACE("IsEnclaveTypeSupported");
    (void)type;
    SetLastError(ERROR_NOT_SUPPORTED);
    return FALSE;
}

VX_EXPORT LPVOID WINAPI vx_CreateEnclave(HANDLE proc, LPVOID addr, SIZE_T size, SIZE_T initial, DWORD type,
                                        LPCVOID info, DWORD infolen, LPDWORD error)
{
    VX_TRACE("CreateEnclave");
    (void)proc; (void)addr; (void)size; (void)initial; (void)type; (void)info; (void)infolen;
    if (error) *error = ERROR_NOT_SUPPORTED;
    SetLastError(ERROR_NOT_SUPPORTED);
    return NULL;
}

VX_EXPORT BOOL WINAPI vx_LoadEnclaveData(HANDLE proc, LPVOID addr, LPCVOID buf, SIZE_T size, DWORD prot,
                                        LPCVOID info, DWORD infolen, PSIZE_T written, LPDWORD error)
{
    VX_TRACE("LoadEnclaveData");
    (void)proc; (void)addr; (void)buf; (void)size; (void)prot; (void)info; (void)infolen;
    if (written) *written = 0;
    if (error) *error = ERROR_NOT_SUPPORTED;
    SetLastError(ERROR_NOT_SUPPORTED);
    return FALSE;
}

VX_EXPORT BOOL WINAPI vx_InitializeEnclave(HANDLE proc, LPVOID addr, LPCVOID info, DWORD infolen, LPDWORD error)
{
    VX_TRACE("InitializeEnclave");
    (void)proc; (void)addr; (void)info; (void)infolen;
    if (error) *error = ERROR_NOT_SUPPORTED;
    SetLastError(ERROR_NOT_SUPPORTED);
    return FALSE;
}

/* ---- computer names (Windows 8/10 kernelbase forms) ------------------------ */
VX_EXPORT BOOL WINAPI vx_DnsHostnameToComputerNameExW(LPCWSTR host, LPWSTR name, LPDWORD size)
{
    VX_TRACE("DnsHostnameToComputerNameExW");
    return DnsHostnameToComputerNameW(host, name, size);
}

VX_EXPORT BOOL WINAPI vx_SetComputerNameEx2W(COMPUTER_NAME_FORMAT type, DWORD flags, LPCWSTR name)
{
    VX_TRACE("SetComputerNameEx2W");
    if (flags) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    return SetComputerNameExW(type, name);
}

/* Windows 10: has Windows' first-run setup (OOBE) finished? Its updater
 * (Edge Update, built on Google's Omaha) looks it up in kernel32 and, when it
 * is missing, stops with the lookup's error, 0x8007007F: Edge's offline .msi
 * failed on Windows 7 that way. Windows keeps the setup's state in
 * HKLM\SYSTEM\Setup: SystemSetupInProgress (Windows being installed) and
 * OOBEInProgress (its first-run screens) are 1 until it is done. */
static DWORD setup_value(HKEY k, const WCHAR *name)
{
    DWORD v = 0, type, cb = sizeof(v);
    return !RegQueryValueExW(k, name, NULL, &type, (BYTE *)&v, &cb) && type == REG_DWORD && cb == sizeof(v) ? v : 0;
}

VX_EXPORT BOOL WINAPI vx_OOBEComplete(BOOL *complete)
{
    HKEY k;
    BOOL done = TRUE;
    VX_TRACE("OOBEComplete");
    if (!complete) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\Setup", 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &k)) {
        done = !setup_value(k, L"SystemSetupInProgress") && !setup_value(k, L"OOBEInProgress");
        RegCloseKey(k);
    }
    *complete = done;
    return TRUE;
}
