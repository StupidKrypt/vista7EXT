/* kernelvx - Process Snapshotting (Windows 8.1+): PssCaptureSnapshot,
 * PssQuerySnapshot, PssFreeSnapshot, PssDuplicateSnapshot.
 * Used by Python 3.14 (os.getppid) and VS Code Copilot runtime.node. */
#include "kernelvx_int.h"
#include <winternl.h>

BOOL WINAPI GetProcessHandleCount(HANDLE, PDWORD);

#define PSS_MAGIC 0x53535056u /* "VPSS" */

typedef enum {
    VX_PSS_CAPTURE_VA_CLONE = 0x00000001,
    VX_PSS_CAPTURE_HANDLES  = 0x00000004,
    VX_PSS_CAPTURE_THREADS  = 0x00000080,
} vx_pss_flags;

typedef enum {
    VX_PSS_QUERY_PROCESS_INFORMATION         = 0,
    VX_PSS_QUERY_VA_CLONE_INFORMATION        = 1,
    VX_PSS_QUERY_AUXILIARY_PAGES_INFORMATION = 2,
    VX_PSS_QUERY_VA_SPACE_INFORMATION        = 3,
    VX_PSS_QUERY_HANDLE_INFORMATION          = 4,
    VX_PSS_QUERY_THREAD_INFORMATION          = 5,
    VX_PSS_QUERY_HANDLE_TRACE_INFORMATION    = 6,
    VX_PSS_QUERY_PERFORMANCE_COUNTERS        = 7
} vx_pss_class;

typedef struct {
    DWORD ExitStatus;
    void *PebBaseAddress;
    ULONG_PTR AffinityMask;
    LONG BasePriority;
    DWORD ProcessId;
    DWORD ParentProcessId;
    DWORD Flags;
    FILETIME CreateTime;
    FILETIME ExitTime;
    FILETIME KernelTime;
    FILETIME UserTime;
    DWORD PriorityClass;
    ULONG_PTR PeakVirtualSize;
    ULONG_PTR VirtualSize;
    DWORD PageFaultCount;
    ULONG_PTR PeakWorkingSetSize;
    ULONG_PTR WorkingSetSize;
    ULONG_PTR QuotaPeakPagedPoolUsage;
    ULONG_PTR QuotaPagedPoolUsage;
    ULONG_PTR QuotaPeakNonPagedPoolUsage;
    ULONG_PTR QuotaNonPagedPoolUsage;
    ULONG_PTR PagefileUsage;
    ULONG_PTR PeakPagefileUsage;
    ULONG_PTR PrivateUsage;
    DWORD ExecuteFlags;
    WCHAR ImageFileName[MAX_PATH];
} vx_pss_proc_info;

typedef struct {
    DWORD magic;
    DWORD flags;
    vx_pss_proc_info proc;
    DWORD handles;
} vx_pss_snap;

typedef struct {
    NTSTATUS ExitStatus;
    PVOID PebBaseAddress;
    ULONG_PTR AffinityMask;
    LONG BasePriority;
    ULONG_PTR UniqueProcessId;
    ULONG_PTR InheritedFromUniqueProcessId;
} vx_pbi;

static SRWLOCK g_pss_lock = SRWLOCK_INIT;
static vx_pss_snap *g_pss_snaps[64];

static HANDLE pss_register(vx_pss_snap *s)
{
    HANDLE h = NULL;
    int i;
    AcquireSRWLockExclusive(&g_pss_lock);
    for (i = 0; i < 64; i++) {
        if (!g_pss_snaps[i]) { g_pss_snaps[i] = s; h = (HANDLE)(ULONG_PTR)(0x56500001u + (unsigned)i); break; }
    }
    ReleaseSRWLockExclusive(&g_pss_lock);
    return h;
}

static vx_pss_snap *pss_lookup(HANDLE h, BOOL remove)
{
    ULONG_PTR idx = (ULONG_PTR)h;
    vx_pss_snap *s = NULL;
    if (idx < 0x56500001u || idx >= 0x56500001u + 64) return NULL;
    idx -= 0x56500001u;
    AcquireSRWLockExclusive(&g_pss_lock);
    s = g_pss_snaps[idx];
    if (s && s->magic != PSS_MAGIC) s = NULL;
    if (s && remove) g_pss_snaps[idx] = NULL;
    ReleaseSRWLockExclusive(&g_pss_lock);
    return s;
}

VX_EXPORT DWORD WINAPI vx_PssCaptureSnapshot(HANDLE proc, DWORD flags, DWORD ctx_flags, HANDLE *out)
{
    vx_pss_snap *s;
    vx_pbi pbi;
    struct {
        ULONG_PTR PeakVirtualSize, VirtualSize;
        ULONG PageFaultCount;
        ULONG_PTR PeakWorkingSetSize, WorkingSetSize;
        ULONG_PTR QuotaPeakPagedPoolUsage, QuotaPagedPoolUsage;
        ULONG_PTR QuotaPeakNonPagedPoolUsage, QuotaNonPagedPoolUsage;
        ULONG_PTR PagefileUsage, PeakPagefileUsage, PrivateUsage;
    } vmc;
    DWORD n = MAX_PATH;
    BOOL wow = FALSE;
    HANDLE h;
    (void)ctx_flags;
#if VX_OS >= 602
    VX_NATIVE_UPDATE(L"kernel32.dll", PssCaptureSnapshot, DWORD, (HANDLE p, DWORD f, DWORD c, HANDLE *o), (proc, flags, ctx_flags, out));
#endif
    VX_TRACE("PssCaptureSnapshot");
    if (!out) return ERROR_INVALID_PARAMETER;
    *out = NULL;
    if (!proc) return ERROR_INVALID_HANDLE;
    if (flags & VX_PSS_CAPTURE_VA_CLONE) return ERROR_NOT_SUPPORTED;
    s = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*s));
    if (!s) return ERROR_NOT_ENOUGH_MEMORY;
    s->magic = PSS_MAGIC;
    s->flags = flags;
    vx_memset(&pbi, 0, sizeof(pbi));
    if (NtQueryInformationProcess(proc, ProcessBasicInformation, &pbi, sizeof(pbi), NULL) < 0) {
        DWORD e = GetLastError();
        HeapFree(GetProcessHeap(), 0, s);
        return e ? e : ERROR_ACCESS_DENIED;
    }
    s->proc.ExitStatus = (DWORD)pbi.ExitStatus;
    s->proc.PebBaseAddress = pbi.PebBaseAddress;
    s->proc.AffinityMask = pbi.AffinityMask;
    s->proc.BasePriority = pbi.BasePriority;
    s->proc.ProcessId = (DWORD)pbi.UniqueProcessId;
    s->proc.ParentProcessId = (DWORD)pbi.InheritedFromUniqueProcessId;
    vx_memset(&vmc, 0, sizeof(vmc));
    if (NtQueryInformationProcess(proc, 3 /* ProcessVmCounters */, &vmc, sizeof(vmc), NULL) >= 0) {
        s->proc.PeakVirtualSize = vmc.PeakVirtualSize;
        s->proc.VirtualSize = vmc.VirtualSize;
        s->proc.PageFaultCount = vmc.PageFaultCount;
        s->proc.PeakWorkingSetSize = vmc.PeakWorkingSetSize;
        s->proc.WorkingSetSize = vmc.WorkingSetSize;
        s->proc.QuotaPeakPagedPoolUsage = vmc.QuotaPeakPagedPoolUsage;
        s->proc.QuotaPagedPoolUsage = vmc.QuotaPagedPoolUsage;
        s->proc.QuotaPeakNonPagedPoolUsage = vmc.QuotaPeakNonPagedPoolUsage;
        s->proc.QuotaNonPagedPoolUsage = vmc.QuotaNonPagedPoolUsage;
        s->proc.PagefileUsage = vmc.PagefileUsage;
        s->proc.PeakPagefileUsage = vmc.PeakPagefileUsage;
        s->proc.PrivateUsage = vmc.PrivateUsage;
    }
    if (IsWow64Process(proc, &wow) && wow) s->proc.Flags |= 0x02; /* PSS_PROCESS_FLAGS_WOW64 */
    GetProcessTimes(proc, &s->proc.CreateTime, &s->proc.ExitTime, &s->proc.KernelTime, &s->proc.UserTime);
    s->proc.PriorityClass = GetPriorityClass(proc);
    QueryFullProcessImageNameW(proc, 0, s->proc.ImageFileName, &n);
    if (flags & VX_PSS_CAPTURE_HANDLES) GetProcessHandleCount(proc, &s->handles);
    if (!(h = pss_register(s))) {
        HeapFree(GetProcessHeap(), 0, s);
        return ERROR_NO_SYSTEM_RESOURCES;
    }
    *out = h;
    return ERROR_SUCCESS;
}

VX_EXPORT DWORD WINAPI vx_PssQuerySnapshot(HANDLE snap, DWORD cls, void *buf, DWORD len)
{
    vx_pss_snap *s;
#if VX_OS >= 602
    VX_NATIVE_UPDATE(L"kernel32.dll", PssQuerySnapshot, DWORD, (HANDLE s, DWORD c, void *b, DWORD l), (snap, cls, buf, len));
#endif
    VX_TRACE("PssQuerySnapshot");
    if (!(s = pss_lookup(snap, FALSE))) return ERROR_INVALID_HANDLE;
    if (!buf) return ERROR_INVALID_PARAMETER;
    switch (cls) {
    case VX_PSS_QUERY_PROCESS_INFORMATION:
        if (len < sizeof(s->proc)) return ERROR_BAD_LENGTH;
        vx_memcpy(buf, &s->proc, sizeof(s->proc));
        return ERROR_SUCCESS;
    case VX_PSS_QUERY_HANDLE_INFORMATION:
        if (len < sizeof(DWORD)) return ERROR_BAD_LENGTH;
        *(DWORD *)buf = s->handles;
        return ERROR_SUCCESS;
    case VX_PSS_QUERY_THREAD_INFORMATION:
        if (len < sizeof(DWORD)) return ERROR_BAD_LENGTH;
        *(DWORD *)buf = 0;
        return ERROR_SUCCESS;
    default:
        return ERROR_NOT_SUPPORTED;
    }
}

VX_EXPORT DWORD WINAPI vx_PssFreeSnapshot(HANDLE proc, HANDLE snap)
{
    vx_pss_snap *s;
#if VX_OS >= 602
    VX_NATIVE_UPDATE(L"kernel32.dll", PssFreeSnapshot, DWORD, (HANDLE p, HANDLE s), (proc, snap));
#endif
    (void)proc;
    VX_TRACE("PssFreeSnapshot");
    if (!(s = pss_lookup(snap, TRUE))) return ERROR_INVALID_HANDLE;
    s->magic = 0;
    HeapFree(GetProcessHeap(), 0, s);
    return ERROR_SUCCESS;
}

VX_EXPORT DWORD WINAPI vx_PssDuplicateSnapshot(HANDLE src_proc, HANDLE snap, HANDLE dst_proc, HANDLE *out, DWORD flags)
{
    vx_pss_snap *s, *dup;
    HANDLE h;
#if VX_OS >= 602
    VX_NATIVE_UPDATE(L"kernel32.dll", PssDuplicateSnapshot, DWORD, (HANDLE sp, HANDLE s, HANDLE dp, HANDLE *o, DWORD f), (src_proc, snap, dst_proc, out, flags));
#endif
    (void)src_proc; (void)dst_proc; (void)flags;
    VX_TRACE("PssDuplicateSnapshot");
    if (!out) return ERROR_INVALID_PARAMETER;
    *out = NULL;
    if (!(s = pss_lookup(snap, FALSE))) return ERROR_INVALID_HANDLE;
    dup = HeapAlloc(GetProcessHeap(), 0, sizeof(*dup));
    if (!dup) return ERROR_NOT_ENOUGH_MEMORY;
    vx_memcpy(dup, s, sizeof(*dup));
    if (!(h = pss_register(dup))) { HeapFree(GetProcessHeap(), 0, dup); return ERROR_NO_SYSTEM_RESOURCES; }
    *out = h;
    return ERROR_SUCCESS;
}

VX_EXPORT DWORD WINAPI vx_PssWalkMarkerCreate(const void *alloc, HANDLE *walk)
{
#if VX_OS >= 602
    VX_NATIVE_UPDATE(L"kernel32.dll", PssWalkMarkerCreate, DWORD, (const void *a, HANDLE *w), (alloc, walk));
#endif
    VX_TRACE("PssWalkMarkerCreate");
    (void)alloc;
    if (!walk) return ERROR_INVALID_PARAMETER;
    *walk = (HANDLE)(ULONG_PTR)0x56570001u;
    return ERROR_SUCCESS;
}
VX_EXPORT DWORD WINAPI vx_PssWalkMarkerFree(HANDLE walk)
{
#if VX_OS >= 602
    VX_NATIVE_UPDATE(L"kernel32.dll", PssWalkMarkerFree, DWORD, (HANDLE w), (walk));
#endif
    VX_TRACE("PssWalkMarkerFree");
    return walk == (HANDLE)(ULONG_PTR)0x56570001u ? ERROR_SUCCESS : ERROR_INVALID_HANDLE;
}
VX_EXPORT DWORD WINAPI vx_PssWalkSnapshot(HANDLE snap, DWORD cls, HANDLE walk, void *buf, DWORD len)
{
#if VX_OS >= 602
    VX_NATIVE_UPDATE(L"kernel32.dll", PssWalkSnapshot, DWORD, (HANDLE s, DWORD c, HANDLE w, void *b, DWORD l), (snap, cls, walk, buf, len));
#endif
    VX_TRACE("PssWalkSnapshot");
    (void)cls; (void)buf; (void)len;
    if (!pss_lookup(snap, FALSE) || walk != (HANDLE)(ULONG_PTR)0x56570001u) return ERROR_INVALID_HANDLE;
    return ERROR_NO_MORE_ITEMS;
}
