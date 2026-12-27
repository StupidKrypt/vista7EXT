/* ntvx.dll - ntdll companion for Windows Vista and 7. Everything ntdll has is
 * forwarded (generated .def); added here: functions from Windows 7 that Vista
 * lacks, and the Windows 8 "growable function tables" that JIT compilers
 * (Firefox's SpiderMonkey, V8, .NET) use to register unwind data for code
 * they generate. */
#include "ntvx_int.h"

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

/* RtlReportSilentProcessExit (Windows 7): tells Windows Error Reporting that a program ended, if somebody
 * has asked for that (Microsoft Learn, "Monitoring Silent Process Exit"). Vista has no such monitoring:
 * nobody can have asked. Programs made with Zig import it (OpenTUI, opencode's screen). */
VX_EXPORT NTSTATUS NTAPI vx_RtlReportSilentProcessExit(HANDLE proc, NTSTATUS code)
{
    VX_TRACE("RtlReportSilentProcessExit");
    return 0;
}

VX_EXPORT BOOLEAN NTAPI vx_RtlQueryPerformanceCounter(LARGE_INTEGER *c)
{
    VX_TRACE("RtlQueryPerformanceCounter");
    {   /* kernelvx's, where it is loaded: one program, one clock */
        static BOOL (WINAPI *volatile ask)(LARGE_INTEGER *);
        if (!ask) {
            HMODULE k = GetModuleHandleW(L"kernelvx.dll");
            BOOL (WINAPI *p)(LARGE_INTEGER *) = k ? (void *)GetProcAddress(k, "QueryPerformanceCounter") : NULL;
            if (!p) return (BOOLEAN)QueryPerformanceCounter(c);      /* (it may come later) */
            ask = p;
        }
        return (BOOLEAN)ask(c);
    }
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

/* Windows 10: the same as names, "Windows.Desktop" and "Unknown"; the sizes
 * are in bytes, with the 0. Too small: both sizes needed, nothing written.
 * Edge Update looks it up in ntdll. */
VX_EXPORT NTSTATUS NTAPI vx_RtlConvertDeviceFamilyInfoToString(DWORD *family_size, DWORD *form_size, WCHAR *family, WCHAR *form)
{
    static const WCHAR desktop[] = L"Windows.Desktop", unknown[] = L"Unknown";
    VX_TRACE("RtlConvertDeviceFamilyInfoToString");
    if (!family_size || !form_size) return (NTSTATUS)0xC000000DL;                 /* STATUS_INVALID_PARAMETER */
    if (*family_size < sizeof(desktop) || *form_size < sizeof(unknown) || !family || !form) {
        *family_size = sizeof(desktop);
        *form_size = sizeof(unknown);
        return (NTSTATUS)0xC0000023L;                 /* STATUS_BUFFER_TOO_SMALL */
    }
    vx_memcpy(family, desktop, sizeof(desktop));
    vx_memcpy(form, unknown, sizeof(unknown));
    *family_size = sizeof(desktop);
    *form_size = sizeof(unknown);
    return 0;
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

#define kvx ntvx_kernel
static HMODULE own_dll(const WCHAR *dll)
{
    HMODULE k = GetModuleHandleW(dll);
    if (!k) {                                   /* System32's (VistaExt's), never another file of that name */
        WCHAR p[MAX_PATH];
        UINT n = GetSystemDirectoryW(p, MAX_PATH);
        if (n && n < MAX_PATH - 20) { vx_wcscatn(p, L"\\", MAX_PATH); vx_wcscatn(p, dll, MAX_PATH); k = LoadLibraryW(p); }
    }
    return k;
}
FARPROC ntvx_kernel(const char *name)
{
    HMODULE k = own_dll(L"kernelvx.dll");
    return k ? GetProcAddress(k, name) : NULL;
}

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
        } else t = t == MINLONGLONG ? t : -t;     /* the smallest number: for ever */
        if (t >= 0) { t = t / 10000 + (t % 10000 != 0); ms = t >= INFINITE ? INFINITE - 1 : (DWORD)t; }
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

/* NtWaitForAlertByThreadId, NtAlertThreadByThreadId, wait completion packets: ntwait.c */
#if VX_OS < 602
NTSTATUS NTAPI vx_NtAlertThreadByThreadId(HANDLE);
#endif

VX_EXPORT NTSTATUS NTAPI vx_NtAlertThreadByThreadIdEx(HANDLE tid_h, PRTL_SRWLOCK lock)
{
    VX_TRACE("NtAlertThreadByThreadIdEx");
    (void)lock; /* AutoBoost hint only: caller owns/releases its lock separately */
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
    GetNativeSystemInfo(&si);
    if (!IsWow64Process(proc ? proc : GetCurrentProcess(), &wow)) return 0xC0000001;
    if (cur) *cur = wow ? 0x014C : 0; /* IMAGE_FILE_MACHINE_UNKNOWN for native processes */
    if (native) *native = si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64 ? 0x8664 : 0x014C;
    return 0;
}

VX_EXPORT LARGE_INTEGER NTAPI vx_RtlGetSystemTimePrecise(void)
{
    FILETIME ft;
    LARGE_INTEGER li;
    DWORD saved = GetLastError();
#if VX_OS < 602
    static void (WINAPI *volatile p_precise)(LPFILETIME);
    static volatile LONG done;
    if (!done) {
        HMODULE k = GetModuleHandleW(L"kernelvx.dll");
        if (k) p_precise = (void (WINAPI *)(LPFILETIME))(void *)GetProcAddress(k, "GetSystemTimePreciseAsFileTime");
        InterlockedExchange(&done, 1);
    }
    if (p_precise) p_precise(&ft);
    else GetSystemTimeAsFileTime(&ft);
#else
    static void (WINAPI *volatile p_precise)(LPFILETIME);
    static volatile LONG done;
    if (!done) {
        p_precise = (void (WINAPI *)(LPFILETIME))(void *)vx_native(L"kernel32.dll", "GetSystemTimePreciseAsFileTime");
        InterlockedExchange(&done, 1);
    }
    if (p_precise) p_precise(&ft);
    else GetSystemTimeAsFileTime(&ft);
#endif
    SetLastError(saved);
    li.LowPart = ft.dwLowDateTime;
    li.HighPart = (LONG)ft.dwHighDateTime;
    return li;
}

VX_EXPORT BOOLEAN NTAPI vx_RtlIsStateSeparationEnabled(void) { VX_TRACE("RtlIsStateSeparationEnabled"); return FALSE; }

#if VX_OS < 601
/* Vista lacks RtlTryAcquireSRWLockExclusive/Shared in ntdll; mirror kernelvx's
 * uncontended CAS on the SRW lock word (bit 0 = owned, bits 4+ = shared count). */
VX_EXPORT BOOLEAN NTAPI vx_RtlTryAcquireSRWLockExclusive(PRTL_SRWLOCK lock)
{
    return InterlockedCompareExchangePointer((PVOID *)lock, (PVOID)1, NULL) == NULL;
}

VX_EXPORT BOOLEAN NTAPI vx_RtlTryAcquireSRWLockShared(PRTL_SRWLOCK lock)
{
    ULONG_PTR cur = (ULONG_PTR)*(PVOID volatile *)&lock->Ptr, was;
    /* (again when only another reader came in between) */
    while (cur == 0 || ((cur & 0xF) == 1 && (cur >> 4) > 0)) {
        was = (ULONG_PTR)InterlockedCompareExchangePointer((PVOID *)lock, (PVOID)(cur ? cur + 0x10 : 0x11), (PVOID)cur);
        if (was == cur) return TRUE;
        cur = was;
    }
    return FALSE;
}

VX_EXPORT NTSTATUS NTAPI vx_NtQuerySystemInformationEx(ULONG cls, PVOID in_buf, ULONG in_len,
                                                      PVOID out_buf, ULONG out_len, PULONG ret_len)
{
    (void)in_buf; (void)in_len;
    VX_TRACE("NtQuerySystemInformationEx");
    return NtQuerySystemInformation(cls, out_buf, out_len, ret_len);
}
#endif

VX_EXPORT NTSTATUS NTAPI vx_RtlQueryPackageIdentity(HANDLE tok, PWSTR full, PSIZE_T full_sz,
                                                    PWSTR rel, PSIZE_T rel_sz, PBOOLEAN packaged)
{
    VX_TRACE("RtlQueryPackageIdentity");
    (void)tok; (void)full; (void)full_sz; (void)rel; (void)rel_sz;
    if (packaged) *packaged = FALSE;
    return (NTSTATUS)0xC0000225L; /* STATUS_NOT_FOUND */
}

VX_EXPORT NTSTATUS NTAPI vx_RtlQueryPackageIdentityEx(HANDLE tok, PWSTR full, PSIZE_T full_sz,
                                                      PWSTR rel, PSIZE_T rel_sz, LPGUID dyn_id, PULONG64 flags)
{
#if VX_OS >= 602
    /* Windows 8.1 added RtlQueryPackageIdentityEx natively; delegate when present. */
    VX_NATIVE_UPDATE(L"ntdll.dll", RtlQueryPackageIdentityEx, NTSTATUS,
                     (HANDLE, PWSTR, PSIZE_T, PWSTR, PSIZE_T, LPGUID, PULONG64),
                     (tok, full, full_sz, rel, rel_sz, dyn_id, flags));
#endif
    VX_TRACE("RtlQueryPackageIdentityEx");
    (void)tok; (void)full; (void)full_sz; (void)rel; (void)rel_sz;
    if (dyn_id) vx_memset(dyn_id, 0, sizeof(*dyn_id));
    if (flags) *flags = 0;
    return (NTSTATUS)0xC0000225L; /* STATUS_NOT_FOUND */
}

VX_EXPORT NTSTATUS NTAPI vx_NtCompareObjects(HANDLE a, HANDLE b)
{
    DWORD saved = GetLastError();
    static BOOL (WINAPI *volatile p_cmp)(HANDLE, HANDLE);
    static volatile LONG done;
    NTSTATUS st;
    VX_TRACE("NtCompareObjects");
    if (!a || !b) return (NTSTATUS)0xC0000008L; /* STATUS_INVALID_HANDLE */
    if (!done) {
        HMODULE k = GetModuleHandleW(L"kernelvx.dll");
        if (k) p_cmp = (BOOL (WINAPI *)(HANDLE, HANDLE))(void *)GetProcAddress(k, "CompareObjectHandles");
        InterlockedExchange(&done, 1);
    }
    if (p_cmp) {
        if (p_cmp(a, b)) st = 0;
        else {
            DWORD e = GetLastError();
            st = (e == 1656L /* ERROR_NOT_SAME_OBJECT */) ? (NTSTATUS)0xC00001ACL
               : (e == ERROR_ACCESS_DENIED) ? (NTSTATUS)0xC0000022L
               : (NTSTATUS)0xC0000008L;
        }
    } else {
        DWORD fl;
        if (!GetHandleInformation(a, &fl) || !GetHandleInformation(b, &fl))
            st = (NTSTATUS)0xC0000008L;
        else
            st = (a == b) ? 0 : (NTSTATUS)0xC00001ACL;
    }
    SetLastError(saved);
    return st;
}

#if VX_OS < 601
VX_EXPORT NTSTATUS NTAPI vx_NtAllocateReserveObject(PHANDLE out, POBJECT_ATTRIBUTES oa, ULONG type)
{
    HANDLE ev;
    DWORD saved = GetLastError();
    VX_TRACE("NtAllocateReserveObject");
    (void)oa;
    if (!out || type > 1) return (NTSTATUS)0xC000000DL;
    ev = CreateEventW(NULL, TRUE, FALSE, NULL);
    SetLastError(saved);
    if (!ev) return (NTSTATUS)0xC0000017L;
    *out = ev;
    return 0;
}

VX_EXPORT NTSTATUS NTAPI vx_NtSetIoCompletionEx(HANDLE iocp, HANDLE reserve, PVOID key_ctx, PVOID apc_ctx,
                                                NTSTATUS io_st, ULONG_PTR io_info)
{
    NTSTATUS (NTAPI *p_set)(HANDLE, PVOID, PVOID, NTSTATUS, ULONG_PTR) =
        (NTSTATUS (NTAPI *)(HANDLE, PVOID, PVOID, NTSTATUS, ULONG_PTR))(void *)GetProcAddress(GetModuleHandleW(NTDLL), "NtSetIoCompletion");
    VX_TRACE("NtSetIoCompletionEx");
    (void)reserve;
    return p_set ? p_set(iocp, key_ctx, apc_ctx, io_st, io_info) : (NTSTATUS)0xC0000002L;
}

/* Vista ntdll lacks Annex K *_s string/memory functions added in Win7 (Firefox imports strcpy_s). */
VX_EXPORT int __cdecl vxc_strcpy_s(char *dst, SIZE_T sz, const char *src)
{
    SIZE_T i = 0;
    if (!dst || !sz) return 22; /* EINVAL */
    if (!src) { dst[0] = 0; return 22; }
    while (i < sz) {
        dst[i] = src[i];
        if (!src[i]) return 0;
        i++;
    }
    dst[0] = 0;
    return 34; /* ERANGE */
}

VX_EXPORT int __cdecl vxc_strcat_s(char *dst, SIZE_T sz, const char *src)
{
    SIZE_T d = 0, i = 0;
    if (!dst || !sz) return 22;
    if (!src) { dst[0] = 0; return 22; }
    while (d < sz && dst[d]) d++;
    if (d == sz) { dst[0] = 0; return 22; }
    while (d + i < sz) {
        dst[d + i] = src[i];
        if (!src[i]) return 0;
        i++;
    }
    dst[0] = 0;
    return 34;
}

VX_EXPORT int __cdecl vxc_wcscpy_s(WCHAR *dst, SIZE_T sz, const WCHAR *src)
{
    SIZE_T i = 0;
    if (!dst || !sz) return 22;
    if (!src) { dst[0] = 0; return 22; }
    while (i < sz) {
        dst[i] = src[i];
        if (!src[i]) return 0;
        i++;
    }
    dst[0] = 0;
    return 34;
}

VX_EXPORT int __cdecl vxc_wcscat_s(WCHAR *dst, SIZE_T sz, const WCHAR *src)
{
    SIZE_T d = 0, i = 0;
    if (!dst || !sz) return 22;
    if (!src) { dst[0] = 0; return 22; }
    while (d < sz && dst[d]) d++;
    if (d == sz) { dst[0] = 0; return 22; }
    while (d + i < sz) {
        dst[d + i] = src[i];
        if (!src[i]) return 0;
        i++;
    }
    dst[0] = 0;
    return 34;
}

VX_EXPORT int __cdecl vxc_memcpy_s(void *dst, SIZE_T dsz, const void *src, SIZE_T count)
{
    if (!count) return 0;
    if (!dst) return 22;
    if (!src || count > dsz) { vx_memset(dst, 0, dsz); return src ? 34 : 22; }
    vx_memcpy(dst, src, count);
    return 0;
}

VX_EXPORT int __cdecl vxc_memmove_s(void *dst, SIZE_T dsz, const void *src, SIZE_T count)
{
    if (!count) return 0;
    if (!dst || !src) return 22;
    if (count > dsz) return 34;
    memmove(dst, src, count);
    return 0;
}
#endif

/* ---- WNF (Windows Notification Facility, Win8+, Firefox/Slack/Edge/Chromium) ---- */
#if VX_OS < 602
VX_EXPORT NTSTATUS NTAPI vx_NtQueryWnfStateData(const ULONGLONG *state_name, const void *type_id,
                                                 const void *scope, ULONG *change_stamp, void *buf, ULONG *buf_sz)
{
    VX_TRACE("NtQueryWnfStateData");
    (void)state_name; (void)type_id; (void)scope; (void)buf;
    if (!change_stamp || !buf_sz) return (NTSTATUS)0xC000000DL;
    *change_stamp = 0;
    *buf_sz = 0;
    return 0;
}

VX_EXPORT NTSTATUS NTAPI vx_RtlQueryWnfStateData(ULONG *change_stamp, ULONGLONG state_name,
                                                 PVOID cb, PVOID ctx, const void *type_id)
{
    VX_TRACE("RtlQueryWnfStateData");
    (void)state_name; (void)cb; (void)ctx; (void)type_id;
    if (change_stamp) *change_stamp = 0;
    return 0;
}

/* The states are published by services of Windows 8 and later; here nobody publishes
 * one. So: never published (stamp 0, no data), and a subscription never fires. */
static volatile LONG g_wnf_sub_id;

VX_EXPORT NTSTATUS NTAPI vx_RtlSubscribeWnfStateChangeNotification(PVOID *sub, ULONGLONG state_name,
                                                                   ULONG change_stamp, PVOID cb, PVOID ctx,
                                                                   const void *type_id, ULONG flags, ULONG unused)
{
    VX_TRACE("RtlSubscribeWnfStateChangeNotification");
    (void)state_name; (void)change_stamp; (void)cb; (void)ctx; (void)type_id; (void)flags; (void)unused;
    if (!sub) return (NTSTATUS)0xC000000DL;
    *sub = (PVOID)(ULONG_PTR)InterlockedIncrement(&g_wnf_sub_id);
    return 0;
}

VX_EXPORT NTSTATUS NTAPI vx_RtlUnsubscribeWnfStateChangeNotification(PVOID sub)
{
    VX_TRACE("RtlUnsubscribeWnfStateChangeNotification");
    (void)sub;
    return 0;
}

VX_EXPORT NTSTATUS NTAPI vx_RtlUnsubscribeWnfNotificationWaitForCompletion(PVOID sub)
{
    VX_TRACE("RtlUnsubscribeWnfNotificationWaitForCompletion");
    (void)sub;
    return 0;
}
#endif

/* ---- ApiSetQueryApiSetPresenceEx / PlaceholderMode / MultiSession / DirEx / CapSid ---- */
VX_EXPORT NTSTATUS NTAPI vx_ApiSetQueryApiSetPresenceEx(const UNICODE_STRING *name, PBOOLEAN in_schema, PBOOLEAN present)
{
    BOOLEAN ok;
    VX_TRACE("ApiSetQueryApiSetPresenceEx");
    if (!name || !in_schema || !present) return (NTSTATUS)0xC000000DL;
    ok = name->Buffer && name->Length ? (BOOLEAN)vx_apiset_present(name->Buffer, name->Length / sizeof(WCHAR)) : FALSE;
    *in_schema = ok;
    *present = ok;
    return 0;
}

static volatile LONG g_phcm_mode; /* PHCM_APPLICATION_DEFAULT = 0 */

VX_EXPORT CHAR NTAPI vx_RtlQueryProcessPlaceholderCompatibilityMode(void)
{
    VX_TRACE("RtlQueryProcessPlaceholderCompatibilityMode");
    return (CHAR)InterlockedCompareExchange(&g_phcm_mode, 0, 0);
}

VX_EXPORT CHAR NTAPI vx_RtlSetProcessPlaceholderCompatibilityMode(CHAR mode)
{
    VX_TRACE("RtlSetProcessPlaceholderCompatibilityMode");
    if (mode < 0 || mode > 2) return -1; /* PHCM_ERROR_INVALID_PARAMETER */
    return (CHAR)InterlockedExchange(&g_phcm_mode, (LONG)mode);
}

VX_EXPORT BOOLEAN NTAPI vx_RtlIsMultiSessionSku(void)
{
    VX_TRACE("RtlIsMultiSessionSku");
    return FALSE;
}

VX_EXPORT NTSTATUS NTAPI vx_NtQueryDirectoryFileEx(HANDLE h, HANDLE ev, PVOID apc, PVOID apc_ctx,
                                                   PIO_STATUS_BLOCK iosb, PVOID info, ULONG len,
                                                   FILE_INFORMATION_CLASS cls, ULONG query_flags,
                                                   PUNICODE_STRING name)
{
    typedef NTSTATUS (NTAPI *qdf_fn)(HANDLE, HANDLE, PVOID, PVOID, PIO_STATUS_BLOCK, PVOID, ULONG,
                                     FILE_INFORMATION_CLASS, BOOLEAN, PUNICODE_STRING, BOOLEAN);
    static qdf_fn volatile p_qdf;
    static volatile LONG init;
    BOOLEAN single = (query_flags & 0x2u /* SL_RETURN_SINGLE_ENTRY */) != 0;
    BOOLEAN restart = (query_flags & 0x1u /* SL_RESTART_SCAN */) != 0;
    VX_TRACE("NtQueryDirectoryFileEx");
    if (!init) {
        p_qdf = (qdf_fn)(void *)vx_native(NTDLL, "NtQueryDirectoryFile");
        InterlockedExchange(&init, 1);
    }
    return p_qdf ? p_qdf(h, ev, apc, apc_ctx, iosb, info, len, cls, single, name, restart)
                 : (NTSTATUS)0xC0000002L;
}

VX_EXPORT USHORT NTAPI vx_RtlWow64GetCurrentMachine(void)
{
#ifdef _WIN64
    return 0x8664u; /* IMAGE_FILE_MACHINE_AMD64 */
#else
    return 0x014Cu; /* IMAGE_FILE_MACHINE_I386 */
#endif
}

VX_EXPORT NTSTATUS NTAPI vx_RtlDeriveCapabilitySidsFromName(const UNICODE_STRING *name, PSID cap_grp, PSID cap_sid)
{
    typedef BOOL (WINAPI *derive_fn)(LPCWSTR, PSID **, DWORD *, PSID **, DWORD *);
    HMODULE adv;
    derive_fn fn;
    WCHAR *w;
    PSID *gs = NULL, *cs = NULL;
    DWORD ng = 0, nc = 0, gl, cl;
    NTSTATUS st = (NTSTATUS)0xC0000001L;
    DWORD saved = GetLastError();
    VX_TRACE("RtlDeriveCapabilitySidsFromName");
    if (!name || !name->Buffer || !name->Length || !cap_grp || !cap_sid) return (NTSTATUS)0xC000000DL;
    adv = own_dll(L"advapivx.dll");
    fn = adv ? (derive_fn)(void *)GetProcAddress(adv, "DeriveCapabilitySidsFromName") : NULL;
    if (!fn) { SetLastError(saved); return (NTSTATUS)0xC0000002L; }
    w = (WCHAR *)HeapAlloc(GetProcessHeap(), 0, name->Length + sizeof(WCHAR));
    if (!w) { SetLastError(saved); return (NTSTATUS)0xC0000017L; }
    vx_memcpy(w, name->Buffer, name->Length);
    w[name->Length / sizeof(WCHAR)] = 0;
    if (fn(w, &gs, &ng, &cs, &nc) && ng > 0 && nc > 0 && gs && cs) {
        /* Copy standard SID bytes (max 68 bytes = SECURITY_MAX_SID_SIZE). */
        gl = 8u + 4u * ((const BYTE *)gs[0])[1];
        cl = 8u + 4u * ((const BYTE *)cs[0])[1];
        if (gl <= 68 && cl <= 68) {
            vx_memcpy(cap_grp, gs[0], gl);
            vx_memcpy(cap_sid, cs[0], cl);
            st = 0;
        }
        {
            DWORD i;
            for (i = 0; i < ng; i++) LocalFree(gs[i]);
            for (i = 0; i < nc; i++) LocalFree(cs[i]);
            LocalFree(gs);
            LocalFree(cs);
        }
    }
    HeapFree(GetProcessHeap(), 0, w);
    SetLastError(saved);
    return st;
}

/* ---- NtAllocateVirtualMemoryEx (Windows 10) ------------------------------------
 * mimalloc looks it up (the allocator of many programs and games). Without
 * extended parameters it is NtAllocateVirtualMemory; with them, what kernelvx's
 * VirtualAlloc2 does (vmem.c says which there are). Placeholders do not exist
 * before Windows 10. As in Windows, the last error is not touched. */
NTSTATUS ntvx_status(DWORD err)
{
    NTSTATUS last = RtlGetLastNtStatus();
    if (last < 0 && err != ERROR_INVALID_PARAMETER && RtlNtStatusToDosError(last) == err) return last;
    switch (err) {
    case ERROR_NOT_SUPPORTED:      return (NTSTATUS)0xC00000BB;
    case ERROR_FILE_NOT_FOUND:     return (NTSTATUS)0xC0000034;     /* STATUS_OBJECT_NAME_NOT_FOUND */
    case ERROR_PATH_NOT_FOUND:     return (NTSTATUS)0xC000003A;
    case ERROR_SHARING_VIOLATION:  return (NTSTATUS)0xC0000043;
    case ERROR_NOT_ENOUGH_MEMORY:  return (NTSTATUS)0xC0000017;     /* STATUS_NO_MEMORY */
    case ERROR_COMMITMENT_LIMIT:   return (NTSTATUS)0xC000012D;
    case ERROR_INVALID_ADDRESS:    return (NTSTATUS)0xC0000018;     /* STATUS_CONFLICTING_ADDRESSES */
    case ERROR_INVALID_HANDLE:     return (NTSTATUS)0xC0000008;
    case ERROR_ACCESS_DENIED:      return (NTSTATUS)0xC0000022;
    case ERROR_PRIVILEGE_NOT_HELD: return (NTSTATUS)0xC0000061;
    case ERROR_NO_SYSTEM_RESOURCES: return (NTSTATUS)0xC000009A;
    default:                       return (NTSTATUS)0xC000000D;
    }
}

VX_EXPORT NTSTATUS NTAPI vx_NtAllocateVirtualMemoryEx(HANDLE proc, PVOID *base, PSIZE_T size, ULONG type, ULONG prot,
                                                      void *ext, ULONG n)
{
    typedef NTSTATUS (NTAPI *nt_fn)(HANDLE, PVOID *, ULONG_PTR, PSIZE_T, ULONG, ULONG);
    typedef PVOID (WINAPI *va2_fn)(HANDLE, PVOID, SIZE_T, ULONG, ULONG, void *, ULONG);
    static nt_fn nt;
    static va2_fn va2;
    ULONG_PTR from, end;
    DWORD saved = GetLastError(), err;
    PVOID got;
    VX_TRACE("NtAllocateVirtualMemoryEx");
    if (!base || !size) return (NTSTATUS)0xC0000005;
    if (type & 0x44000) return (NTSTATUS)0xC00000BB;                /* MEM_RESERVE_PLACEHOLDER, MEM_REPLACE_PLACEHOLDER */
    if (!n) {
        if (!nt) nt = (nt_fn)(void *)GetProcAddress(GetModuleHandleW(NTDLL), "NtAllocateVirtualMemory");
        return nt ? nt(proc, base, 0, size, type, prot) : (NTSTATUS)0xC0000002;
    }
    if (!proc) return (NTSTATUS)0xC0000008;                         /* (VirtualAlloc2 takes it for this process) */
    if (!va2) va2 = (va2_fn)(void *)kvx("VirtualAlloc2");
    if (!va2) { SetLastError(saved); return (NTSTATUS)0xC0000002; }
    from = (ULONG_PTR)*base;
    if (from + *size + 0xFFF < from) return (NTSTATUS)0xC000000D;
    got = va2(proc, *base, *size, type, prot, ext, n);
    err = GetLastError();
    SetLastError(saved);
    if (!got) return ntvx_status(err);
    if (!from) from = (ULONG_PTR)got;
    end = (from + *size + 0xFFF) & ~(ULONG_PTR)0xFFF;
    *base = got;
    *size = end - (ULONG_PTR)got;
    return 0;
}

/* ---- small Rtl functions of Windows 7, 8 and 10 ---------------------------- */

VX_EXPORT BOOLEAN NTAPI vx_RtlIsZeroMemory(const void *p, SIZE_T n)
{
    const BYTE *b = p;
    VX_TRACE("RtlIsZeroMemory");
    while (n && ((ULONG_PTR)b & (sizeof(ULONG_PTR) - 1))) { if (*b++) return FALSE; n--; }
    for (; n >= sizeof(ULONG_PTR); n -= sizeof(ULONG_PTR), b += sizeof(ULONG_PTR))
        if (*(const ULONG_PTR *)b) return FALSE;
    while (n--) if (*b++) return FALSE;
    return TRUE;
}

/* the processor this thread runs on, with its group (one group here) */
VX_EXPORT void NTAPI vx_RtlGetCurrentProcessorNumberEx(PROCESSOR_NUMBER *pn)
{
    VX_TRACE("RtlGetCurrentProcessorNumberEx");
    pn->Group = 0;
    pn->Number = (BYTE)GetCurrentProcessorNumber();
    pn->Reserved = 0;
}
VX_EXPORT ULONG NTAPI vx_NtGetCurrentProcessorNumberEx(PROCESSOR_NUMBER *pn)
{
    ULONG n = GetCurrentProcessorNumber();
    VX_TRACE("NtGetCurrentProcessorNumberEx");
    if (pn) { pn->Group = 0; pn->Number = (BYTE)n; pn->Reserved = 0; }
    return n;
}

/* Windows 10: is this handle the current process / thread? */
VX_EXPORT BOOLEAN NTAPI vx_RtlIsCurrentProcess(HANDLE h)
{
    VX_TRACE("RtlIsCurrentProcess");
    return h == GetCurrentProcess() || vx_NtCompareObjects(h, GetCurrentProcess()) == 0;
}
VX_EXPORT BOOLEAN NTAPI vx_RtlIsCurrentThread(HANDLE h)
{
    VX_TRACE("RtlIsCurrentThread");
    return h == GetCurrentThread() || vx_NtCompareObjects(h, GetCurrentThread()) == 0;
}

/* Windows 10: the Windows folder and the edition flags, from the shared page */
VX_EXPORT PWSTR NTAPI vx_RtlGetNtSystemRoot(void)
{
    VX_TRACE("RtlGetNtSystemRoot");
    return (PWSTR)VX_KUSER_SYSTEM_ROOT;
}
VX_EXPORT ULONG NTAPI vx_RtlGetSuiteMask(void)
{
    VX_TRACE("RtlGetSuiteMask");
    return *(volatile ULONG *)(ULONG_PTR)(VX_KUSER + 0x2D0);       /* SuiteMask */
}
VX_EXPORT BOOLEAN NTAPI vx_RtlIsProcessorFeaturePresent(ULONG f)
{
    VX_TRACE("RtlIsProcessorFeaturePresent");
    {   /* kernelvx's, where it is loaded: it knows the newer ones too */
        HMODULE k = GetModuleHandleW(L"kernelvx.dll");
        BOOL (WINAPI *p)(DWORD) = k ? (void *)GetProcAddress(k, "IsProcessorFeaturePresent") : NULL;
        if (p) return (BOOLEAN)p(f);
    }
    return f < 64 && *(volatile BYTE *)(ULONG_PTR)(VX_KUSER + 0x274 + f);   /* ProcessorFeatures[64] */
}

/* Windows 10 1607: paths longer than MAX_PATH without \\?\ are not allowed here */
VX_EXPORT BOOLEAN NTAPI vx_RtlAreLongPathsEnabled(void)
{
    VX_TRACE("RtlAreLongPathsEnabled");
    return FALSE;
}

/* Windows 8: the flags choose how little to flush (data only, no wait for the
 * disk); flushing everything, as Vista's call does, is always correct */
VX_EXPORT NTSTATUS NTAPI vx_NtFlushBuffersFileEx(HANDLE h, ULONG flags, PVOID params, ULONG plen, PIO_STATUS_BLOCK iosb)
{
    VX_TRACE("NtFlushBuffersFileEx");
    (void)flags; (void)params; (void)plen;
    return NtFlushBuffersFile(h, iosb);
}
VX_EXPORT NTSTATUS NTAPI vx_ZwFlushBuffersFileEx(HANDLE h, ULONG flags, PVOID params, ULONG plen, PIO_STATUS_BLOCK iosb)
{
    return vx_NtFlushBuffersFileEx(h, flags, params, plen, iosb);
}

/* ---- UTF-8 strings (Windows 10): STRING with UTF-8 text, converted with
 * RtlUTF8ToUnicodeN / RtlUnicodeToUTF8N (Windows 7; VistaExt's on Vista).
 * Strings these allocate are on the process heap, as Windows' are
 * (RtlFreeUTF8String / RtlFreeUnicodeString free them). ----------------- */
#if VX_OS < 601
#define utf8_from_utf16 vx_RtlUnicodeToUTF8N
#define utf16_from_utf8 vx_RtlUTF8ToUnicodeN
#else
#define utf8_from_utf16 RtlUnicodeToUTF8N
#define utf16_from_utf8 RtlUTF8ToUnicodeN
#endif
#ifndef ST_INVALID_PARAMETER
#define ST_INVALID_PARAMETER ((NTSTATUS)0xC000000DL)
#endif
#define ST_NO_MEMORY        ((NTSTATUS)0xC0000017L)
#define ST_NAME_TOO_LONG    ((NTSTATUS)0xC0000106L)
#define ST_INVALID_PARAM_2  ((NTSTATUS)0xC00000F0L)
#define ST_BUFFER_OVERFLOW  ((NTSTATUS)0x80000005L)

VX_EXPORT void NTAPI vx_RtlInitUTF8String(STRING *s, const char *src)
{
    SIZE_T n = src ? vx_strlen(src) : 0;
    VX_TRACE("RtlInitUTF8String");
    if (n > 0xFFFE) n = 0xFFFE;
    s->Length = (USHORT)n;
    s->MaximumLength = (USHORT)(src ? n + 1 : 0);
    s->Buffer = (char *)src;
}

VX_EXPORT NTSTATUS NTAPI vx_RtlInitUTF8StringEx(STRING *s, const char *src)
{
    SIZE_T n = src ? vx_strlen(src) : 0;
    VX_TRACE("RtlInitUTF8StringEx");
    s->Length = s->MaximumLength = 0;
    s->Buffer = (char *)src;
    if (n > 0xFFFE) return ST_NAME_TOO_LONG;
    s->Length = (USHORT)n;
    s->MaximumLength = (USHORT)(src ? n + 1 : 0);
    return 0;
}

VX_EXPORT void NTAPI vx_RtlFreeUTF8String(STRING *s)
{
    VX_TRACE("RtlFreeUTF8String");
    if (s && s->Buffer) {
        HeapFree(GetProcessHeap(), 0, s->Buffer);
        s->Buffer = NULL;
        s->Length = s->MaximumLength = 0;
    }
}

VX_EXPORT NTSTATUS NTAPI vx_RtlUnicodeStringToUTF8String(STRING *dst, const UNICODE_STRING *src, BOOLEAN alloc)
{
    static const WCHAR empty[1];
    const WCHAR *sb;
    ULONG need = 0, got = 0;
    NTSTATUS st;
    VX_TRACE("RtlUnicodeStringToUTF8String");
    if (!dst || !src) return ST_INVALID_PARAMETER;
    sb = src->Buffer ? src->Buffer : empty;
    st = utf8_from_utf16(NULL, 0, &need, sb, src->Length);
    if (st < 0) return st;
    if (need > 0xFFFE) return ST_INVALID_PARAM_2;
    if (alloc) {
        if (!(dst->Buffer = HeapAlloc(GetProcessHeap(), 0, need + 1))) return ST_NO_MEMORY;
        dst->MaximumLength = (USHORT)(need + 1);
    } else if (dst->MaximumLength < need) {
        return ST_BUFFER_OVERFLOW;
    }
    st = utf8_from_utf16(dst->Buffer, need, &got, sb, src->Length);
    dst->Length = (USHORT)got;
    if (dst->MaximumLength > got) dst->Buffer[got] = 0;
    return st;
}

VX_EXPORT NTSTATUS NTAPI vx_RtlUTF8StringToUnicodeString(UNICODE_STRING *dst, const STRING *src, BOOLEAN alloc)
{
    ULONG need = 0, got = 0;
    const char *sb;
    NTSTATUS st;
    VX_TRACE("RtlUTF8StringToUnicodeString");
    if (!dst || !src) return ST_INVALID_PARAMETER;
    sb = src->Buffer ? src->Buffer : "";
    st = utf16_from_utf8(NULL, 0, &need, sb, src->Length);
    if (st < 0) return st;
    if (need > 0xFFFC) return ST_INVALID_PARAM_2;
    if (alloc) {
        if (!(dst->Buffer = HeapAlloc(GetProcessHeap(), 0, need + sizeof(WCHAR)))) return ST_NO_MEMORY;
        dst->MaximumLength = (USHORT)(need + sizeof(WCHAR));
    } else if (dst->MaximumLength < need) {
        return ST_BUFFER_OVERFLOW;
    }
    st = utf16_from_utf8(dst->Buffer, need, &got, sb, src->Length);
    dst->Length = (USHORT)got;
    if (dst->MaximumLength >= got + sizeof(WCHAR)) dst->Buffer[got / sizeof(WCHAR)] = 0;
    return st;
}
