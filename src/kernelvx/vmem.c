/* kernelvx - virtual memory: Windows 8, 8.1 and 10's functions. (Shared memory is in memory.c.) */
#include "kernelvx_int.h"

typedef LONG NTSTATUS;
NTSTATUS WINAPI NtMapViewOfSection(HANDLE, HANDLE, PVOID *, ULONG_PTR, SIZE_T, LARGE_INTEGER *, SIZE_T *, ULONG, ULONG, ULONG);
NTSTATUS WINAPI NtUnmapViewOfSection(HANDLE, PVOID);
NTSTATUS WINAPI NtQuerySection(HANDLE, int, PVOID, SIZE_T, SIZE_T *);
ULONG WINAPI RtlNtStatusToDosError(NTSTATUS);

#define PAGE 0x1000u
#define GRANULARITY 0x10000u            /* of reservations, on every x86 and x64 Windows */

/* ---- hints ------------------------------------------------------------------ */
#if VX_OS < 602
/* PrefetchVirtualMemory (Windows 8): "strictly a performance optimization", and
 * "no guarantee" (Microsoft Learn), but one that programs reading large mapped
 * files (games, language models) count on. Vista and 7 have nothing that reads
 * ahead for a list of ranges, so a thread of the pool touches the pages of
 * mapped files, which makes Windows read them in clusters. Private memory is
 * left alone: Windows 8 does not make new pages of it either. Pages are
 * read with ReadProcessMemory, which survives the program unmapping them
 * meanwhile; a guard page is never touched, that would take its guard away. */
typedef struct { PVOID VirtualAddress; SIZE_T NumberOfBytes; } range_entry;
typedef struct { ULONG_PTR n; range_entry r[1]; } prefetch_job;
#define PREFETCH_MAX ((SIZE_T)256 << 20)    /* what one call may bring in */

static void CALLBACK prefetch_work(PTP_CALLBACK_INSTANCE inst, PVOID ctx)
{
    prefetch_job *job = ctx;
    BYTE *chunk = VirtualAlloc(NULL, GRANULARITY, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    SIZE_T budget = PREFETCH_MAX;
    ULONG_PTR i;
    (void)inst;
    for (i = 0; chunk && i < job->n && budget; i++) {
        ULONG_PTR cur = (ULONG_PTR)job->r[i].VirtualAddress & ~(ULONG_PTR)(PAGE - 1);
        ULONG_PTR end = (ULONG_PTR)job->r[i].VirtualAddress + job->r[i].NumberOfBytes;
        while (cur < end && budget) {
            MEMORY_BASIC_INFORMATION m;
            ULONG_PTR stop;
            if (!VirtualQuery((void *)cur, &m, sizeof(m))) break;
            stop = (ULONG_PTR)m.BaseAddress + m.RegionSize;
            if (stop <= cur) break;
            if (stop > end) stop = end;
            if (m.State == MEM_COMMIT && m.Type != MEM_PRIVATE && !(m.Protect & (PAGE_GUARD | PAGE_NOACCESS))) {
                while (cur < stop && budget) {
                    SIZE_T n = stop - cur, got;
                    if (n > GRANULARITY) n = GRANULARITY;
                    if (n > budget) n = budget;
                    if (!ReadProcessMemory(GetCurrentProcess(), (void *)cur, chunk, n, &got)) break;
                    cur += n;
                    budget -= n;
                }
            }
            cur = stop;
        }
    }
    if (chunk) VirtualFree(chunk, 0, MEM_RELEASE);
    HeapFree(GetProcessHeap(), 0, job);
}

VX_EXPORT BOOL WINAPI vx_PrefetchVirtualMemory(HANDLE proc, ULONG_PTR n, range_entry *e, ULONG flags)
{
    prefetch_job *job;
    ULONG_PTR i;
    VX_TRACE("PrefetchVirtualMemory");
    if (!n || !e || flags) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    for (i = 0; i < n; i++)
        if (!e[i].NumberOfBytes || (ULONG_PTR)e[i].VirtualAddress + e[i].NumberOfBytes < (ULONG_PTR)e[i].VirtualAddress) {
            SetLastError(ERROR_INVALID_PARAMETER);
            return FALSE;
        }
    if (GetProcessId(proc) != GetCurrentProcessId()) {
        /* another process: only the check of the handle; nothing is promised */
        return GetProcessId(proc) != 0;
    }
    if (n > 0x10000) return TRUE;           /* (nothing is promised) */
    job = HeapAlloc(GetProcessHeap(), 0, sizeof(*job) + (SIZE_T)n * sizeof(range_entry));
    if (!job) return TRUE;
    job->n = n;
    vx_memcpy(job->r, e, (SIZE_T)n * sizeof(range_entry));
    if (!TrySubmitThreadpoolCallback(prefetch_work, job, NULL)) HeapFree(GetProcessHeap(), 0, job);
    return TRUE;
}
#endif

/* Offer, reclaim and discard (Windows 8.1): whole pages of committed private memory. */
static DWORD check_pages(const void *a, SIZE_T s)
{
    MEMORY_BASIC_INFORMATION m;
    ULONG_PTR cur = (ULONG_PTR)a, end = cur + s;
    if (!a || !s || (cur & (PAGE - 1)) || (s & (PAGE - 1)) || end < cur) return ERROR_INVALID_PARAMETER;
    while (cur < end) {
        if (!VirtualQuery((void *)cur, &m, sizeof(m)) || m.State != MEM_COMMIT || m.Type != MEM_PRIVATE)
            return ERROR_INVALID_ADDRESS;
        cur = (ULONG_PTR)m.BaseAddress + m.RegionSize;
    }
    return ERROR_SUCCESS;
}

/* Offered memory may be discarded; keeping it is always a valid outcome (and
 * the only one here: MEM_RESET frees memory without saying so afterwards,
 * which ReclaimVirtualMemory has to). */
VX_EXPORT DWORD WINAPI vx_OfferVirtualMemory(PVOID a, SIZE_T s, int prio)
{
#if VX_OS >= 602
    VX_NATIVE_UPDATE(K32, OfferVirtualMemory, DWORD, (PVOID, SIZE_T, int), (a, s, prio));
#endif
    VX_TRACE("OfferVirtualMemory");
    if (prio < 1 || prio > 4) return ERROR_INVALID_PARAMETER;
    return check_pages(a, s);
}

VX_EXPORT DWORD WINAPI vx_ReclaimVirtualMemory(const void *a, SIZE_T s)
{
#if VX_OS >= 602
    VX_NATIVE_UPDATE(K32, ReclaimVirtualMemory, DWORD, (const void *, SIZE_T), (a, s));
#endif
    VX_TRACE("ReclaimVirtualMemory");
    return check_pages(a, s);
}

VX_EXPORT DWORD WINAPI vx_DiscardVirtualMemory(PVOID a, SIZE_T s)
{
    DWORD err;
#if VX_OS >= 602
    VX_NATIVE_UPDATE(K32, DiscardVirtualMemory, DWORD, (PVOID, SIZE_T), (a, s));
#endif
    VX_TRACE("DiscardVirtualMemory");
    if ((err = check_pages(a, s)) != ERROR_SUCCESS) return err;
    return VirtualAlloc(a, s, MEM_RESET, PAGE_READWRITE) ? ERROR_SUCCESS : GetLastError();
}

/* ---- PAGE_TARGETS_INVALID, PAGE_TARGETS_NO_UPDATE (Windows 10; 8.1 with its update 3) ----
 * One bit beside the protection of code pages: "no function of these pages may be called through a
 * pointer until SetProcessValidCallTargets says so" (Control Flow Guard). V8 asks for it whenever it
 * believes to be on Windows 10, and ends itself when the pages are refused (Node.js 22, on Vista and
 * 7). A Windows without the guard checks no such calls: without the bit the pages are the same. */
#define TARGETS_BIT 0x40000000u
#define RETRY(prot) (((prot) & TARGETS_BIT) && GetLastError() == ERROR_INVALID_PARAMETER)

VX_EXPORT PVOID WINAPI vx_VirtualAllocEx(HANDLE proc, PVOID base, SIZE_T size, DWORD type, DWORD prot)
{
    PVOID r = VirtualAllocEx(proc, base, size, type, prot);
    if (!r && RETRY(prot) && (r = VirtualAllocEx(proc, base, size, type, prot & ~TARGETS_BIT))) SetLastError(ERROR_SUCCESS);
    return r;
}

VX_EXPORT PVOID WINAPI vx_VirtualAlloc(PVOID base, SIZE_T size, DWORD type, DWORD prot)
{
    PVOID r = VirtualAlloc(base, size, type, prot);
    if (!r && RETRY(prot) && (r = VirtualAlloc(base, size, type, prot & ~TARGETS_BIT))) SetLastError(ERROR_SUCCESS);
    return r;
}

VX_EXPORT PVOID WINAPI vx_VirtualAllocExNuma(HANDLE proc, PVOID base, SIZE_T size, DWORD type, DWORD prot, DWORD node)
{
    PVOID r = VirtualAllocExNuma(proc, base, size, type, prot, node);
    if (!r && RETRY(prot) && (r = VirtualAllocExNuma(proc, base, size, type, prot & ~TARGETS_BIT, node))) SetLastError(ERROR_SUCCESS);
    return r;
}

VX_EXPORT BOOL WINAPI vx_VirtualProtectEx(HANDLE proc, PVOID base, SIZE_T size, DWORD prot, PDWORD old)
{
    if (VirtualProtectEx(proc, base, size, prot, old)) return TRUE;
    if (!RETRY(prot) || !VirtualProtectEx(proc, base, size, prot & ~TARGETS_BIT, old)) return FALSE;
    SetLastError(ERROR_SUCCESS);
    return TRUE;
}

VX_EXPORT BOOL WINAPI vx_VirtualProtect(PVOID base, SIZE_T size, DWORD prot, PDWORD old)
{
    if (VirtualProtect(base, size, prot, old)) return TRUE;
    if (!RETRY(prot) || !VirtualProtect(base, size, prot & ~TARGETS_BIT, old)) return FALSE;
    SetLastError(ERROR_SUCCESS);
    return TRUE;
}

/* ---- VirtualAlloc2, MapViewOfFile3 (Windows 10) ------------------------------
 * The extended parameters, as Windows 10 checks them (Microsoft Learn,
 * MEM_EXTENDED_PARAMETER; Wine's dlls/ntdll/unix/virtual.c agrees):
 *   address requirements   done: a free place is looked for and asked for by address
 *   NUMA node              done (VirtualAllocExNuma, Vista)
 *   attribute flags        those that only allow something (not to clear pages, for
 *                          graphics, soft faults) are dropped; memory that must not
 *                          be paged out, or in huge pages, does not exist here
 *   partition, physical pages by handle, image machine: do not exist here
 * Placeholders do not either. A reservation cannot be split or taken over
 * in one step before Windows 10 1803, and what could be done in several
 * another thread's allocation can come between: refused, so that a program
 * takes its other way instead of losing memory it believes it holds. */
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

#define ATTR_NONPAGED        0x02
#define ATTR_NONPAGED_LARGE  0x08
#define ATTR_NONPAGED_HUGE   0x10
#define ATTR_KNOWN           0xFF

typedef struct { ULONG_PTR lo, hi /* the last usable byte */, align; BOOL placed; DWORD node; } vm_wish;
#define NO_NODE 0xFFFFFFFFu          /* NUMA_NO_PREFERRED_NODE */

static DWORD read_params(const VX_MEM_EXTENDED_PARAMETER *p, ULONG n, vm_wish *w)
{
    SYSTEM_INFO si;
    ULONG i, seen = 0;
    GetSystemInfo(&si);
    w->lo = (ULONG_PTR)si.lpMinimumApplicationAddress;
    w->hi = (ULONG_PTR)si.lpMaximumApplicationAddress;
    w->align = GRANULARITY;
    w->placed = FALSE;
    w->node = NO_NODE;
    if (n && !p) return ERROR_INVALID_PARAMETER;
    for (i = 0; i < n; i++) {
        ULONG type = (ULONG)p[i].Type;
        if (type >= 32 || (seen & (1u << type))) return ERROR_INVALID_PARAMETER;
        seen |= 1u << type;
        switch (type) {
        case 1: {   /* MemExtendedParameterAddressRequirements */
            const VX_MEM_ADDRESS_REQUIREMENTS *r = p[i].Pointer;
            ULONG_PTR lo, hi;
            if (!r) return ERROR_INVALID_PARAMETER;
            lo = (ULONG_PTR)r->LowestStartingAddress;
            hi = (ULONG_PTR)r->HighestEndingAddress;
            if (r->Alignment && ((r->Alignment & (r->Alignment - 1)) || r->Alignment < GRANULARITY)) return ERROR_INVALID_PARAMETER;
            if (lo && ((lo & (GRANULARITY - 1)) || lo >= w->hi)) return ERROR_INVALID_PARAMETER;
            if (hi && (((hi + 1) & (PAGE - 1)) || hi <= lo || hi > (w->hi | (GRANULARITY - 1)))) return ERROR_INVALID_PARAMETER;
            if (r->Alignment) w->align = r->Alignment;
            if (lo) w->lo = lo;
            if (hi && hi < w->hi) w->hi = hi;
            w->placed = r->Alignment || lo || hi;
            break;
        }
        case 2:     /* MemExtendedParameterNumaNode */
            if (p[i].ULong64 != NO_NODE && p[i].ULong64 >= 63) return ERROR_INVALID_PARAMETER;
            w->node = (DWORD)p[i].ULong64;
            break;
        case 5:     /* MemExtendedParameterAttributeFlags */
            if (p[i].ULong64 & ~(DWORD64)ATTR_KNOWN) return ERROR_INVALID_PARAMETER;
            if (p[i].ULong64 & (ATTR_NONPAGED | ATTR_NONPAGED_LARGE | ATTR_NONPAGED_HUGE)) return ERROR_NOT_SUPPORTED;
            break;
        case 3: case 4: case 6:
            return ERROR_NOT_SUPPORTED;
        default:
            return ERROR_INVALID_PARAMETER;
        }
    }
    return ERROR_SUCCESS;
}

/* a free place of that size as wished, from <from> upwards, or the highest one */
static ULONG_PTR find_place(HANDLE proc, SIZE_T size, const vm_wish *w, ULONG_PTR from, BOOL top)
{
    MEMORY_BASIC_INFORMATION m;
    ULONG_PTR cur = from > w->lo ? from : w->lo, found = 0;
    while (cur < w->hi && VirtualQueryEx(proc, (void *)cur, &m, sizeof(m)) == sizeof(m)) {
        ULONG_PTR a = (ULONG_PTR)m.BaseAddress, last = a + m.RegionSize - 1;
        if (last < cur) break;
        if (m.State == MEM_FREE) {
            ULONG_PTR c = a > cur ? a : cur;
            if (last > w->hi) last = w->hi;
            c = (c + w->align - 1) & ~(w->align - 1);
            if (c >= cur && c <= last && last - c >= size - 1) {
                if (!top) return c;
                found = (last - (size - 1)) & ~(w->align - 1);
            }
            last = a + m.RegionSize - 1;
        }
        if (last + 1 <= cur) break;
        cur = last + 1;
    }
    return found;
}

static PVOID alloc_ex(HANDLE proc, PVOID base, SIZE_T size, ULONG type, ULONG prot, DWORD node)
{
    if (node != NO_NODE) return vx_VirtualAllocExNuma(proc, base, size, type, prot, node);
    return vx_VirtualAllocEx(proc, base, size, type, prot);
}

static PVOID alloc2(HANDLE proc, PVOID base, SIZE_T size, ULONG type, ULONG prot, const VX_MEM_EXTENDED_PARAMETER *ext, ULONG n)
{
    vm_wish w;
    ULONG_PTR at;
    SIZE_T whole;
    DWORD err = read_params(ext, n, &w);
    int tries;
    if (err) { SetLastError(err); return NULL; }
    if (type & (MEM_RESERVE_PLACEHOLDER | MEM_REPLACE_PLACEHOLDER)) {
        VX_TRACE("VirtualAlloc2: placeholders, refused");
        SetLastError(ERROR_NOT_SUPPORTED);
        return NULL;
    }
    if (!size || (base && w.placed)) { SetLastError(ERROR_INVALID_PARAMETER); return NULL; }
    if (!proc) proc = GetCurrentProcess();
    if (!w.placed) return alloc_ex(proc, base, size, type, prot, w.node);
    whole = (size + PAGE - 1) & ~(SIZE_T)(PAGE - 1);
    if (whole < size) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return NULL; }
    /* another thread can take the place between looking and asking: look on */
    for (at = 0, tries = 0; tries < 64; tries++) {
        PVOID r;
        at = find_place(proc, whole, &w, at, (type & MEM_TOP_DOWN) != 0);
        if (!at) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return NULL; }
        if ((r = alloc_ex(proc, (PVOID)at, size, (type & MEM_COMMIT) ? type | MEM_RESERVE : type, prot, w.node))) return r;
        if (GetLastError() != ERROR_INVALID_ADDRESS) return NULL;
        if (type & MEM_TOP_DOWN) at = 0; else at += w.align;
    }
    return NULL;
}

VX_EXPORT PVOID WINAPI vx_VirtualAlloc2(HANDLE proc, PVOID base, SIZE_T size, ULONG type, ULONG prot,
                                        VX_MEM_EXTENDED_PARAMETER *ext, ULONG n)
{
    VX_TRACE("VirtualAlloc2");
    return alloc2(proc, base, size, type, prot, ext, n);
}

VX_EXPORT PVOID WINAPI vx_VirtualAlloc2FromApp(HANDLE proc, PVOID base, SIZE_T size, ULONG type, ULONG prot,
                                               VX_MEM_EXTENDED_PARAMETER *ext, ULONG n)
{
    VX_TRACE("VirtualAlloc2FromApp");
    return alloc2(proc, base, size, type, prot, ext, n);
}

VX_EXPORT PVOID WINAPI vx_VirtualAllocFromApp(PVOID base, SIZE_T size, ULONG type, ULONG prot)
{
    VX_TRACE("VirtualAllocFromApp");
    if (type & (MEM_RESERVE_PLACEHOLDER | MEM_REPLACE_PLACEHOLDER)) { SetLastError(ERROR_NOT_SUPPORTED); return NULL; }
    return vx_VirtualAlloc(base, size, type, prot);
}

VX_EXPORT BOOL WINAPI vx_VirtualProtectFromApp(PVOID base, SIZE_T size, ULONG prot, PULONG old)
{
    VX_TRACE("VirtualProtectFromApp");
    return vx_VirtualProtect(base, size, prot, old);
}

VX_EXPORT PVOID WINAPI vx_MapViewOfFileFromApp(HANDLE h, ULONG access, ULONG64 off, SIZE_T bytes)
{
    VX_TRACE("MapViewOfFileFromApp");
    return MapViewOfFile(h, access, (DWORD)(off >> 32), (DWORD)off, bytes);
}

/* the size of what is mapped when the caller does not say: all behind the offset */
static SIZE_T rest_of_section(HANDLE h, ULONG64 off)
{
    struct { PVOID base; ULONG attrs; LARGE_INTEGER size; } b;      /* SECTION_BASIC_INFORMATION */
    ULONG64 left;
    if (NtQuerySection(h, 0 /* SectionBasicInformation */, &b, sizeof(b), NULL) < 0) return 0;
    if ((ULONG64)b.size.QuadPart <= off) return 0;
    left = (ULONG64)b.size.QuadPart - off;
    return left > (ULONG64)(SIZE_T)-1 ? 0 : (SIZE_T)left;
}

/* MapViewOfFile3 is the system call MapViewOfFile is made of, which takes any
 * process, the exact protection and the allocation type. The NUMA node is
 * passed as the kernel takes it there (its number plus one in the
 * allocation type is Vista's MapViewOfFileExNuma): only a preference, dropped
 * for another process. */
static PVOID map3(HANDLE h, HANDLE proc, PVOID base, ULONG64 off, SIZE_T size, ULONG type, ULONG prot,
                  const VX_MEM_EXTENDED_PARAMETER *ext, ULONG n)
{
    vm_wish w;
    LARGE_INTEGER o;
    SIZE_T view, whole;
    NTSTATUS st;
    PVOID at = base;
    DWORD err = read_params(ext, n, &w);
    int tries;
    if (err) { SetLastError(err); return NULL; }
    if (type & (MEM_RESERVE_PLACEHOLDER | MEM_REPLACE_PLACEHOLDER)) {
        VX_TRACE("MapViewOfFile3: placeholders, refused");
        SetLastError(ERROR_NOT_SUPPORTED);
        return NULL;
    }
    if (base && w.placed) { SetLastError(ERROR_INVALID_PARAMETER); return NULL; }
    if (!proc) proc = GetCurrentProcess();
    if (w.node != NO_NODE) type |= w.node + 1;
    whole = 0;
    if (w.placed) {
        whole = size ? size : rest_of_section(h, off);
        whole = (whole + PAGE - 1) & ~(SIZE_T)(PAGE - 1);
        if (!whole) w.placed = FALSE;           /* the system call says what is wrong */
        at = NULL;
    }
    for (tries = 0; tries < 64; tries++) {
        if (w.placed) {
            at = (PVOID)find_place(proc, whole, &w, (ULONG_PTR)at, (type & MEM_TOP_DOWN) != 0);
            if (!at) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return NULL; }
        }
        o.QuadPart = (LONGLONG)off;
        view = size;
        st = NtMapViewOfSection(h, proc, &at, 0, 0, &o, &view, 1 /* ViewShare, as MapViewOfFile */, type, prot);
        if (st >= 0) return at;
        if (!w.placed || st != (NTSTATUS)0xC0000018 /* STATUS_CONFLICTING_ADDRESSES */) break;
        at = (type & MEM_TOP_DOWN) ? NULL : (BYTE *)at + w.align;
    }
    SetLastError(RtlNtStatusToDosError(st));
    return NULL;
}

VX_EXPORT PVOID WINAPI vx_MapViewOfFile3(HANDLE h, HANDLE proc, PVOID base, ULONG64 off, SIZE_T view_sz,
                                         ULONG alloc_type, ULONG prot, VX_MEM_EXTENDED_PARAMETER *ext, ULONG n)
{
    VX_TRACE("MapViewOfFile3");
    return map3(h, proc, base, off, view_sz, alloc_type, prot, ext, n);
}

VX_EXPORT PVOID WINAPI vx_MapViewOfFile3FromApp(HANDLE h, HANDLE proc, PVOID base, ULONG64 off, SIZE_T view_sz,
                                                ULONG alloc_type, ULONG prot, VX_MEM_EXTENDED_PARAMETER *ext, ULONG n)
{
    VX_TRACE("MapViewOfFile3FromApp");
    return map3(h, proc, base, off, view_sz, alloc_type, prot, ext, n);
}

/* MapViewOfFileNuma2 (Windows 10 1703; an inline MapViewOfFile2 in the headers calls it) */
VX_EXPORT PVOID WINAPI vx_MapViewOfFileNuma2(HANDLE h, HANDLE proc, ULONG64 off, PVOID base, SIZE_T view_sz,
                                             ULONG alloc_type, ULONG prot, ULONG node)
{
    VX_MEM_EXTENDED_PARAMETER p;
    VX_TRACE("MapViewOfFileNuma2");
    p.Type = 2;
    p.Reserved = 0;
    p.ULong64 = node;
    return map3(h, proc, base, off, view_sz, alloc_type, prot, &p, 1);
}

/* UnmapViewOfFileEx (Windows 8), UnmapViewOfFile2 (Windows 10): MEM_UNMAP_WITH_TRANSIENT_BOOST
 * (1) is a hint about the pages' priority; nothing mapped here is a placeholder. */
VX_EXPORT BOOL WINAPI vx_UnmapViewOfFile2(HANDLE proc, PVOID base, ULONG flags)
{
    NTSTATUS st;
    VX_TRACE("UnmapViewOfFile2");
    if (flags & ~3u) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (flags & 2 /* MEM_PRESERVE_PLACEHOLDER */) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
    st = NtUnmapViewOfSection(proc, base);
    if (st >= 0) return TRUE;
    SetLastError(RtlNtStatusToDosError(st));
    return FALSE;
}

VX_EXPORT BOOL WINAPI vx_UnmapViewOfFileEx(PVOID base, ULONG flags)
{
    VX_TRACE("UnmapViewOfFileEx");
    return vx_UnmapViewOfFile2(GetCurrentProcess(), base, flags);
}

/* VirtualUnlockEx (Windows 10 1709): also for another process; pages of one's
 * own that are not locked leave the working set */
NTSTATUS WINAPI NtUnlockVirtualMemory(HANDLE, PVOID *, SIZE_T *, ULONG);
VX_EXPORT BOOL WINAPI vx_VirtualUnlockEx(HANDLE proc, PVOID addr, SIZE_T size)
{
    NTSTATUS st;
    VX_TRACE("VirtualUnlockEx");
    if (!proc) proc = GetCurrentProcess();
    st = NtUnlockVirtualMemory(proc, &addr, &size, 1 /* MAP_PROCESS */);
    if (st >= 0) return TRUE;
    SetLastError(RtlNtStatusToDosError(st));
    return FALSE;
}

/* ---- machine checks (Windows 8) ---------------------------------------------- */
VX_EXPORT BOOL WINAPI vx_GetMemoryErrorHandlingCapabilities(PULONG caps)
{
    VX_TRACE("GetMemoryErrorHandlingCapabilities");
    if (!caps) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    *caps = 0;                      /* no MEHC_PATROL_SCRUBBER_PRESENT: nothing will ever be told */
    return TRUE;
}

/* Registering succeeds and nothing ever comes: what Windows 8 and 8.1 do too on
 * a PC whose capabilities (above) are 0. */
static LONG g_badmem;

VX_EXPORT PVOID WINAPI vx_RegisterBadMemoryNotification(PVOID cb)
{
    VX_TRACE("RegisterBadMemoryNotification");
    if (!cb) { SetLastError(ERROR_INVALID_PARAMETER); return NULL; }
    return &g_badmem;
}

VX_EXPORT BOOL WINAPI vx_UnregisterBadMemoryNotification(PVOID h)
{
    VX_TRACE("UnregisterBadMemoryNotification");
    if (h == &g_badmem) return TRUE;
    SetLastError(ERROR_INVALID_PARAMETER);
    return FALSE;
}
