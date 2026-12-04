/* kernelvx - shared memory, and telling Windows about memory in use. */
#include "kernelvx_int.h"

/* ---- shared memory ----------------------------------------------------------
 * Windows before 8.1 ignores the access list (DACL) of an UNNAMED section.
 * Programs that protect shared memory with an empty DACL, so that a read-only
 * handle can never be made writable again (Chromium, Electron: Brave,
 * Discord, ...), check this and stop ("CHECK" crash) when it can. Chromium
 * itself used to name such sections on Windows 7 for exactly this reason,
 * but skips that when it believes it runs on Windows 10. So: an unnamed
 * section created with a DACL gets an unguessable random name, which makes
 * Vista/7 apply the DACL. Everything else is passed through unchanged.
 * The cost: about 15 µs per such call instead of under 1 µs (creating a
 * named object; measured on Windows 7, one slow processor). There is no
 * cheaper way to get the DACL applied on Vista/7, and programs make these a
 * few hundred times a second at most. */
typedef LONG (WINAPI *rtl_dacl_fn)(PSECURITY_DESCRIPTOR, PBOOLEAN, PACL *, PBOOLEAN);
typedef BOOLEAN (WINAPI *gen_random_fn)(PVOID, ULONG);

static BOOL has_dacl(LPSECURITY_ATTRIBUTES sa)
{
    static rtl_dacl_fn get;
    BOOLEAN present = FALSE, def = FALSE;
    PACL dacl = NULL;
    if (!sa || !sa->lpSecurityDescriptor) return FALSE;
    if (!get) get = (rtl_dacl_fn)(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetDaclSecurityDescriptor");
    if (!get || get(sa->lpSecurityDescriptor, &present, &dacl, &def) < 0) return FALSE;
    return present && dacl;
}

/* "VxSharedMem_" + 32 hex digits: a per-process secret from the system's
 * random generator (asked once: it is a device call, and Chromium makes such
 * sections all the time) mixed with a counter and the clock. The name only
 * has to be unique and unguessable in advance; the DACL does the protecting. */
static void random_name(WCHAR *out)
{
    static DWORD secret[4];
    static volatile LONG state;              /* 0 none, 1 being made, 2 ready */
    static volatile LONG counter;
    DWORD r[4];
    LARGE_INTEGER t;
    int i, j;
    if (state != 2 && InterlockedCompareExchange(&state, 1, 0) == 0) {
        gen_random_fn gen = (gen_random_fn)(void *)vx_native(L"advapi32.dll", "SystemFunction036");   /* RtlGenRandom */
        QueryPerformanceCounter(&t);
        secret[0] = t.LowPart ^ GetCurrentProcessId();
        secret[1] = t.HighPart ^ GetTickCount();
        secret[2] = (DWORD)(ULONG_PTR)&t;
        secret[3] = GetCurrentThreadId() * 0x9E3779B1u;
        if (gen) {
            DWORD x[4];
            if (gen(x, sizeof(x))) for (i = 0; i < 4; i++) secret[i] ^= x[i];
        }
        InterlockedExchange(&state, 2);
    }
    while (state != 2) SwitchToThread();
    /* per name: the counter (unique in this process) and the interrupt clock,
     * a plain read of the shared system page. Not the performance counter:
     * where it is a hardware timer (HPET/ACPI, virtual machines) each read
     * costs microseconds, which made every such section ~15 us instead of
     * ~1 us (measured in the test VMs). */
    r[0] = secret[0] ^ (DWORD)InterlockedIncrement(&counter);
    r[1] = secret[1] ^ (DWORD)VX_KUSER_INTERRUPT_TIME[0];
    r[2] = secret[2] ^ GetCurrentProcessId();
    r[3] = secret[3];
    /* mix, so that consecutive names share no visible pattern */
    for (i = 0; i < 4; i++) {
        r[0] += r[1]; r[1] = (r[1] << 7 | r[1] >> 25) ^ r[0];
        r[2] += r[3]; r[3] = (r[3] << 13 | r[3] >> 19) ^ r[2];
        r[0] ^= r[3] * 0x85EBCA6Bu; r[2] ^= r[1] * 0xC2B2AE35u;
    }
    vx_wcscpyn(out, L"VxSharedMem_", 16);
    for (i = 0; i < 4; i++)
        for (j = 7; j >= 0; j--) out[12 + i * 8 + (7 - j)] = L"0123456789abcdef"[(r[i] >> (j * 4)) & 15];
    out[44] = 0;
}

static HANDLE create_mapping(HANDLE file, LPSECURITY_ATTRIBUTES sa, DWORD prot, DWORD hi, DWORD lo, LPCWSTR name,
                             DWORD numa, BOOL use_numa)
{
    typedef HANDLE (WINAPI *numa_fn)(HANDLE, LPSECURITY_ATTRIBUTES, DWORD, DWORD, DWORD, LPCWSTR, DWORD);
    static numa_fn numa_create;
    WCHAR rn[48];
    HANDLE h;
    int tries;
    if (use_numa && !numa_create) numa_create = (numa_fn)(void *)GetProcAddress(GetModuleHandleW(K32), "CreateFileMappingNumaW");
    if (name || !has_dacl(sa)) {
        if (use_numa && numa_create) return numa_create(file, sa, prot, hi, lo, name, numa);
        return CreateFileMappingW(file, sa, prot, hi, lo, name);
    }
    for (tries = 0; tries < 8; tries++) {
        random_name(rn);
        h = use_numa && numa_create ? numa_create(file, sa, prot, hi, lo, rn, numa) : CreateFileMappingW(file, sa, prot, hi, lo, rn);
        if (!h) {
            /* a name not allowed here (e.g. a sandboxed process): unnamed, as asked */
            if (GetLastError() == ERROR_ACCESS_DENIED || GetLastError() == ERROR_PATH_NOT_FOUND ||
                GetLastError() == ERROR_BAD_PATHNAME || GetLastError() == ERROR_INVALID_HANDLE) break;
            return NULL;
        }
        if (GetLastError() != ERROR_ALREADY_EXISTS) { SetLastError(ERROR_SUCCESS); return h; }
        CloseHandle(h);                         /* someone else's object: never hand that out */
    }
    return use_numa && numa_create ? numa_create(file, sa, prot, hi, lo, NULL, numa) : CreateFileMappingW(file, sa, prot, hi, lo, NULL);
}

VX_EXPORT HANDLE WINAPI vx_CreateFileMappingW(HANDLE file, LPSECURITY_ATTRIBUTES sa, DWORD prot, DWORD hi, DWORD lo, LPCWSTR name)
{
    return create_mapping(file, sa, prot, hi, lo, name, 0, FALSE);
}

VX_EXPORT HANDLE WINAPI vx_CreateFileMappingNumaW(HANDLE file, LPSECURITY_ATTRIBUTES sa, DWORD prot, DWORD hi, DWORD lo,
                                                  LPCWSTR name, DWORD numa)
{
    return create_mapping(file, sa, prot, hi, lo, name, numa, TRUE);
}

VX_EXPORT HANDLE WINAPI vx_CreateFileMappingA(HANDLE file, LPSECURITY_ATTRIBUTES sa, DWORD prot, DWORD hi, DWORD lo, LPCSTR name)
{
    if (name || !has_dacl(sa)) return CreateFileMappingA(file, sa, prot, hi, lo, name);
    return create_mapping(file, sa, prot, hi, lo, NULL, 0, FALSE);
}

/* Windows 8 / 10 forms of the same */
VX_EXPORT HANDLE WINAPI vx_CreateFileMappingFromApp(HANDLE file, LPSECURITY_ATTRIBUTES sa, ULONG prot, ULONG64 max, LPCWSTR name)
{
    VX_TRACE("CreateFileMappingFromApp");
    return create_mapping(file, sa, prot, (DWORD)(max >> 32), (DWORD)max, name, 0, FALSE);
}

VX_EXPORT HANDLE WINAPI vx_OpenFileMappingFromApp(ULONG access, BOOL inherit, LPCWSTR name)
{
    VX_TRACE("OpenFileMappingFromApp");
    return OpenFileMappingW(access, inherit, name);
}

/* extended parameters (NUMA node) are ignored; access is what Vista grants */
VX_EXPORT HANDLE WINAPI vx_CreateFileMapping2(HANDLE file, LPSECURITY_ATTRIBUTES sa, ULONG access, ULONG prot, ULONG attrs,
                                              ULONG64 max, PCWSTR name, PVOID ext, ULONG next)
{
    VX_TRACE("CreateFileMapping2");
    return create_mapping(file, sa, prot | attrs, (DWORD)(max >> 32), (DWORD)max, name, 0, FALSE);
}

/* ---- memory (Windows 8 / 8.1) -------------------------------------------- */
VX_EXPORT BOOL WINAPI vx_PrefetchVirtualMemory(HANDLE h, ULONG_PTR n, PVOID entries, ULONG flags) { VX_TRACE("PrefetchVirtualMemory"); return TRUE; }

/* Offered memory may be discarded; keeping it is always a valid outcome. */
VX_EXPORT DWORD WINAPI vx_OfferVirtualMemory(PVOID a, SIZE_T s, int prio) { VX_TRACE("OfferVirtualMemory"); return ERROR_SUCCESS; }
VX_EXPORT DWORD WINAPI vx_ReclaimVirtualMemory(const void *a, SIZE_T s) { VX_TRACE("ReclaimVirtualMemory"); return ERROR_SUCCESS; }

VX_EXPORT DWORD WINAPI vx_DiscardVirtualMemory(PVOID a, SIZE_T s)
{
    VX_TRACE("DiscardVirtualMemory");
    return VirtualAlloc(a, s, MEM_RESET, PAGE_READWRITE) ? ERROR_SUCCESS : GetLastError();
}
