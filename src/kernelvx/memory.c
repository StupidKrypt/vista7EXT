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
        HMODULE adv = GetModuleHandleW(L"advapi32.dll");
        gen_random_fn gen = adv ? (gen_random_fn)(void *)GetProcAddress(adv, "SystemFunction036") : NULL;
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
#if VX_OS >= 602
    if (VX_KUSER_NT_MINOR >= 3 || name || !has_dacl(sa)) {
#else
    if (name || !has_dacl(sa)) {
#endif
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
#if VX_OS >= 602
    VX_NATIVE_UPDATE(K32, OpenFileMappingFromApp, HANDLE, (ULONG, BOOL, LPCWSTR), (access, inherit, name));
#endif
    VX_TRACE("OpenFileMappingFromApp");
    return OpenFileMappingW(access, inherit, name);
}

/* CreateFileMapping2 (Windows 10 1809) */
VX_EXPORT HANDLE WINAPI vx_CreateFileMapping2(HANDLE file, LPSECURITY_ATTRIBUTES sa, ULONG access, ULONG prot, ULONG attrs,
                                              ULONG64 max, PCWSTR name, PVOID ext, ULONG next)
{
    HANDLE h;
    /* Downgrade SEC_IMAGE_NO_EXECUTE (0x11000000) to SEC_IMAGE (0x01000000)
     * without stripping valid SEC_NOCACHE (0x10000000); strip SEC_PARTITION_OWNER_HANDLE (0x40000). */
    DWORD clean_attrs = attrs & ~(ULONG)0x00040000u;
    DWORD desired;
    if ((clean_attrs & 0x11000000u) == 0x11000000u) clean_attrs &= ~0x10000000u;
    desired = prot | clean_attrs;
    VX_TRACE("CreateFileMapping2");
    (void)ext; (void)next;
    h = create_mapping(file, sa, desired, (DWORD)(max >> 32), (DWORD)max, name, 0, FALSE);
    if (h && access && (access & SECTION_ALL_ACCESS) != SECTION_ALL_ACCESS) {
        DWORD e = GetLastError();
        HANDLE dup = NULL;
        if (DuplicateHandle(GetCurrentProcess(), h, GetCurrentProcess(), &dup, access, sa ? sa->bInheritHandle : FALSE, 0)) {
            CloseHandle(h);
            h = dup;
            SetLastError(e);
        }
    }
    return h;
}

/* ---- memory (Windows 8 / 8.1 / 10) ----------------------------------------- */
#if VX_OS < 602
VX_EXPORT BOOL WINAPI vx_PrefetchVirtualMemory(HANDLE h, ULONG_PTR n, PVOID entries, ULONG flags) { VX_TRACE("PrefetchVirtualMemory"); return TRUE; }
#endif

/* Offered memory may be discarded; keeping it is always a valid outcome. */
VX_EXPORT DWORD WINAPI vx_OfferVirtualMemory(PVOID a, SIZE_T s, int prio)
{
#if VX_OS >= 602
    VX_NATIVE_UPDATE(K32, OfferVirtualMemory, DWORD, (PVOID, SIZE_T, int), (a, s, prio));
#endif
    VX_TRACE("OfferVirtualMemory");
    if (!a || prio < 1 || prio > 4) return ERROR_INVALID_PARAMETER;
    return ERROR_SUCCESS;
}

VX_EXPORT DWORD WINAPI vx_ReclaimVirtualMemory(const void *a, SIZE_T s)
{
#if VX_OS >= 602
    VX_NATIVE_UPDATE(K32, ReclaimVirtualMemory, DWORD, (const void *, SIZE_T), (a, s));
#endif
    VX_TRACE("ReclaimVirtualMemory");
    if (!a) return ERROR_INVALID_PARAMETER;
    return ERROR_SUCCESS;
}

VX_EXPORT DWORD WINAPI vx_DiscardVirtualMemory(PVOID a, SIZE_T s)
{
    ULONG_PTR lo, hi;
#if VX_OS >= 602
    VX_NATIVE_UPDATE(K32, DiscardVirtualMemory, DWORD, (PVOID, SIZE_T), (a, s));
#endif
    VX_TRACE("DiscardVirtualMemory");
    if (!a) return ERROR_INVALID_PARAMETER;
    if (!s) return ERROR_SUCCESS;
    if ((ULONG_PTR)a + s < (ULONG_PTR)a) return ERROR_INVALID_PARAMETER;
    lo = ((ULONG_PTR)a + 0xFFFu) & ~(ULONG_PTR)0xFFFu;
    hi = ((ULONG_PTR)a + s) & ~(ULONG_PTR)0xFFFu;
    if (hi <= lo) return ERROR_SUCCESS; /* interior to partial page(s): never wipe neighbors */
    return VirtualAlloc((PVOID)lo, hi - lo, MEM_RESET, PAGE_READWRITE) ? ERROR_SUCCESS : GetLastError();
}

#ifndef MEM_REPLACE_PLACEHOLDER
#define MEM_REPLACE_PLACEHOLDER   0x00004000
#define MEM_RESERVE_PLACEHOLDER   0x00040000
#endif

typedef struct {
    PVOID LowestStartingAddress;
    PVOID HighestEndingAddress;
    SIZE_T Alignment;
} VX_MEM_ADDRESS_REQUIREMENTS;

typedef struct {
    DWORD64 Type : 8;
    DWORD64 Reserved : 56;
    union { DWORD64 ULong64; PVOID Pointer; SIZE_T Size; HANDLE Handle; };
} VX_MEM_EXTENDED_PARAMETER;

static BOOL find_aligned_region(HANDLE proc, SIZE_T size, SIZE_T align, ULONG_PTR lo, ULONG_PTR hi, PVOID *out_base)
{
    MEMORY_BASIC_INFORMATION mbi;
    ULONG_PTR cur = lo;
    if (align < 0x10000) align = 0x10000;
    if (align & (align - 1)) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    while (cur < hi && VirtualQueryEx(proc, (LPCVOID)cur, &mbi, sizeof(mbi))) {
        ULONG_PTR r_start = (ULONG_PTR)mbi.BaseAddress;
        ULONG_PTR r_end = r_start + mbi.RegionSize;
        if (mbi.State == MEM_FREE) {
            ULONG_PTR cand = (r_start + align - 1) & ~(align - 1);
            if (cand < lo) cand = (lo + align - 1) & ~(align - 1);
            if (cand >= r_start && cand + size <= r_end && cand + size <= hi && cand + size > cand) {
                *out_base = (PVOID)cand;
                return TRUE;
            }
        }
        if (r_end <= cur) break;
        cur = r_end;
    }
    SetLastError(ERROR_NOT_ENOUGH_MEMORY);
    return FALSE;
}

static PVOID alloc_with_reqs(HANDLE proc, PVOID base, SIZE_T size, ULONG type, ULONG prot,
                             VX_MEM_EXTENDED_PARAMETER *ext, ULONG next)
{
    VX_MEM_ADDRESS_REQUIREMENTS *req = NULL;
    ULONG i;
    PVOID res;
    if (!proc) proc = GetCurrentProcess();
    /* Vista/Win7/Win8.1 kernels cannot split/coalesce virtual memory placeholders;
     * never pretend MEM_RESERVE_PLACEHOLDER or MEM_REPLACE_PLACEHOLDER succeeded. */
    if (type & (MEM_RESERVE_PLACEHOLDER | MEM_REPLACE_PLACEHOLDER)) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return NULL;
    }
    for (i = 0; i < next && ext; i++) {
        if (ext[i].Type == 1 /* MemExtendedParameterAddressRequirements */ && ext[i].Pointer)
            req = (VX_MEM_ADDRESS_REQUIREMENTS *)ext[i].Pointer;
    }
    if (!base && req && (req->Alignment > 0x10000 || req->LowestStartingAddress || req->HighestEndingAddress)) {
        SYSTEM_INFO si;
        ULONG_PTR lo, hi;
        PVOID pick = NULL;
        GetSystemInfo(&si);
        lo = req->LowestStartingAddress ? (ULONG_PTR)req->LowestStartingAddress : (ULONG_PTR)si.lpMinimumApplicationAddress;
        hi = (req->HighestEndingAddress && (ULONG_PTR)req->HighestEndingAddress < (ULONG_PTR)si.lpMaximumApplicationAddress)
             ? (ULONG_PTR)req->HighestEndingAddress + 1 : (ULONG_PTR)si.lpMaximumApplicationAddress;
        for (i = 0; i < 8; i++) {
            if (!find_aligned_region(proc, size, req->Alignment, lo, hi, &pick)) break;
            res = VirtualAllocEx(proc, pick, size, type, prot);
            if (res) return res;
        }
        return NULL;
    }
    return VirtualAllocEx(proc, base, size, type, prot);
}

VX_EXPORT PVOID WINAPI vx_VirtualAlloc2(HANDLE proc, PVOID base, SIZE_T size, ULONG type, ULONG prot,
                                        VX_MEM_EXTENDED_PARAMETER *ext, ULONG next)
{
    VX_TRACE("VirtualAlloc2");
    return alloc_with_reqs(proc, base, size, type, prot, ext, next);
}

VX_EXPORT PVOID WINAPI vx_VirtualAlloc2FromApp(HANDLE proc, PVOID base, SIZE_T size, ULONG type, ULONG prot,
                                               VX_MEM_EXTENDED_PARAMETER *ext, ULONG next)
{
    VX_TRACE("VirtualAlloc2FromApp");
    return alloc_with_reqs(proc, base, size, type, prot, ext, next);
}

VX_EXPORT PVOID WINAPI vx_VirtualAllocFromApp(PVOID base, SIZE_T size, ULONG type, ULONG prot)
{
    VX_TRACE("VirtualAllocFromApp");
    if (type & (MEM_RESERVE_PLACEHOLDER | MEM_REPLACE_PLACEHOLDER)) { SetLastError(ERROR_NOT_SUPPORTED); return NULL; }
    return VirtualAlloc(base, size, type, prot);
}

VX_EXPORT BOOL WINAPI vx_VirtualProtectFromApp(PVOID base, SIZE_T size, ULONG prot, PULONG old)
{
    VX_TRACE("VirtualProtectFromApp");
    return VirtualProtect(base, size, prot, old);
}

VX_EXPORT PVOID WINAPI vx_MapViewOfFileFromApp(HANDLE h, ULONG access, ULONG64 off, SIZE_T bytes)
{
    VX_TRACE("MapViewOfFileFromApp");
    return MapViewOfFile(h, access, (DWORD)(off >> 32), (DWORD)off, bytes);
}

VX_EXPORT PVOID WINAPI vx_MapViewOfFile3(HANDLE h, HANDLE proc, PVOID base, ULONG64 off, SIZE_T view_sz,
                                         ULONG alloc_type, ULONG prot, VX_MEM_EXTENDED_PARAMETER *ext, ULONG next)
{
    DWORD acc, bp = prot & 0xFF;
    VX_TRACE("MapViewOfFile3");
    (void)ext; (void)next;
    if (alloc_type & (MEM_REPLACE_PLACEHOLDER | MEM_RESERVE_PLACEHOLDER)) { SetLastError(ERROR_NOT_SUPPORTED); return NULL; }
    if (proc && proc != GetCurrentProcess()) { SetLastError(ERROR_NOT_SUPPORTED); return NULL; }
    if (bp == PAGE_READWRITE || bp == PAGE_EXECUTE_READWRITE) acc = FILE_MAP_WRITE;
    else if (bp == PAGE_WRITECOPY || bp == PAGE_EXECUTE_WRITECOPY) acc = FILE_MAP_COPY;
    else acc = FILE_MAP_READ;
    if (bp == PAGE_EXECUTE || bp == PAGE_EXECUTE_READ || bp == PAGE_EXECUTE_READWRITE || bp == PAGE_EXECUTE_WRITECOPY)
        acc |= FILE_MAP_EXECUTE;
    return MapViewOfFileEx(h, acc, (DWORD)(off >> 32), (DWORD)off, view_sz, base);
}

VX_EXPORT PVOID WINAPI vx_MapViewOfFile3FromApp(HANDLE h, HANDLE proc, PVOID base, ULONG64 off, SIZE_T view_sz,
                                                ULONG alloc_type, ULONG prot, VX_MEM_EXTENDED_PARAMETER *ext, ULONG next)
{
    VX_TRACE("MapViewOfFile3FromApp");
    return vx_MapViewOfFile3(h, proc, base, off, view_sz, alloc_type, prot, ext, next);
}

VX_EXPORT BOOL WINAPI vx_UnmapViewOfFileEx(PVOID base, ULONG flags)
{
    VX_TRACE("UnmapViewOfFileEx");
    if (flags & 0x2 /* MEM_PRESERVE_PLACEHOLDER */) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
    return UnmapViewOfFile(base);
}

VX_EXPORT BOOL WINAPI vx_UnmapViewOfFile2(HANDLE proc, PVOID base, ULONG flags)
{
    typedef LONG (NTAPI *unmap_fn)(HANDLE, PVOID);
    typedef ULONG (NTAPI *nt2dos_fn)(LONG);
    static unmap_fn p_unmap;
    static nt2dos_fn p_nt2dos;
    LONG st;
    VX_TRACE("UnmapViewOfFile2");
    if (flags & 0x2 /* MEM_PRESERVE_PLACEHOLDER */) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
    if (!proc || proc == GetCurrentProcess()) return UnmapViewOfFile(base);
    if (!p_unmap) p_unmap = (unmap_fn)(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtUnmapViewOfSection");
    if (!p_unmap) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
    st = p_unmap(proc, base);
    if (st < 0) {
        if (!p_nt2dos) p_nt2dos = (nt2dos_fn)(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlNtStatusToDosError");
        SetLastError(p_nt2dos ? p_nt2dos(st) : ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    return TRUE;
}

VX_EXPORT BOOL WINAPI vx_GetMemoryErrorHandlingCapabilities(PULONG caps)
{
    VX_TRACE("GetMemoryErrorHandlingCapabilities");
    if (!caps) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    *caps = 0;
    return TRUE;
}

VX_EXPORT PVOID WINAPI vx_RegisterBadMemoryNotification(PVOID cb) { VX_TRACE("RegisterBadMemoryNotification"); (void)cb; return (PVOID)1; }
VX_EXPORT BOOL WINAPI vx_UnregisterBadMemoryNotification(PVOID h) { VX_TRACE("UnregisterBadMemoryNotification"); return h != NULL; }
