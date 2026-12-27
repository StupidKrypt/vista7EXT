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
    s = g_pss_snaps[idx];
    if (s && s->magic != PSS_MAGIC) s = NULL;
    if (s && remove) g_pss_snaps[idx] = NULL;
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
    {
        NTSTATUS st = NtQueryInformationProcess(proc, ProcessBasicInformation, &pbi, sizeof(pbi), NULL);
        if (st < 0) {
            HeapFree(GetProcessHeap(), 0, s);
            return RtlNtStatusToDosError(st);
        }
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
    DWORD rc = ERROR_NOT_SUPPORTED;
#if VX_OS >= 602
    VX_NATIVE_UPDATE(L"kernel32.dll", PssQuerySnapshot, DWORD, (HANDLE s, DWORD c, void *b, DWORD l), (snap, cls, buf, len));
#endif
    VX_TRACE("PssQuerySnapshot");
    if (!buf) return ERROR_INVALID_PARAMETER;
    AcquireSRWLockShared(&g_pss_lock);
    if (!(s = pss_lookup(snap, FALSE))) { ReleaseSRWLockShared(&g_pss_lock); return ERROR_INVALID_HANDLE; }
    switch (cls) {
    case VX_PSS_QUERY_PROCESS_INFORMATION:
        if (len < sizeof(s->proc)) rc = ERROR_BAD_LENGTH;
        else { vx_memcpy(buf, &s->proc, sizeof(s->proc)); rc = ERROR_SUCCESS; }
        break;
    case VX_PSS_QUERY_HANDLE_INFORMATION:
        if (len < sizeof(DWORD)) rc = ERROR_BAD_LENGTH;
        else { *(DWORD *)buf = s->handles; rc = ERROR_SUCCESS; }
        break;
    case VX_PSS_QUERY_THREAD_INFORMATION:
        if (len < sizeof(DWORD)) rc = ERROR_BAD_LENGTH;
        else if (!(s->flags & VX_PSS_CAPTURE_THREADS)) rc = ERROR_NOT_FOUND;
        else { *(DWORD *)buf = 0; rc = ERROR_SUCCESS; }
        break;
    default:
        rc = ERROR_NOT_SUPPORTED;
        break;
    }
    ReleaseSRWLockShared(&g_pss_lock);
    return rc;
}

VX_EXPORT DWORD WINAPI vx_PssFreeSnapshot(HANDLE proc, HANDLE snap)
{
    vx_pss_snap *s;
#if VX_OS >= 602
    VX_NATIVE_UPDATE(L"kernel32.dll", PssFreeSnapshot, DWORD, (HANDLE p, HANDLE s), (proc, snap));
#endif
    (void)proc;
    VX_TRACE("PssFreeSnapshot");
    AcquireSRWLockExclusive(&g_pss_lock);
    s = pss_lookup(snap, TRUE);
    if (s) s->magic = 0;
    ReleaseSRWLockExclusive(&g_pss_lock);
    if (!s) return ERROR_INVALID_HANDLE;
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
    dup = HeapAlloc(GetProcessHeap(), 0, sizeof(*dup));
    if (!dup) return ERROR_NOT_ENOUGH_MEMORY;
    AcquireSRWLockExclusive(&g_pss_lock);
    s = pss_lookup(snap, (flags & 0x1u) != 0 /* PSS_DUPLICATE_CLOSE_SOURCE */);
    if (s) {
        vx_memcpy(dup, s, sizeof(*dup));
        if (flags & 0x1u) s->magic = 0;
    }
    ReleaseSRWLockExclusive(&g_pss_lock);
    if (!s) { HeapFree(GetProcessHeap(), 0, dup); return ERROR_INVALID_HANDLE; }
    if (flags & 0x1u) HeapFree(GetProcessHeap(), 0, s);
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
    BOOL ok;
#if VX_OS >= 602
    VX_NATIVE_UPDATE(L"kernel32.dll", PssWalkSnapshot, DWORD, (HANDLE s, DWORD c, HANDLE w, void *b, DWORD l), (snap, cls, walk, buf, len));
#endif
    VX_TRACE("PssWalkSnapshot");
    (void)cls; (void)buf; (void)len;
    AcquireSRWLockShared(&g_pss_lock);
    ok = pss_lookup(snap, FALSE) != NULL;
    ReleaseSRWLockShared(&g_pss_lock);
    if (!ok || walk != (HANDLE)(ULONG_PTR)0x56570001u) return ERROR_INVALID_HANDLE;
    return ERROR_NO_MORE_ITEMS;
}

/* The walk marker's position (Windows 8.1). A snapshot here has no handle,
 * thread or region lists to walk (PssWalkSnapshot: no more items), so the
 * marker is always at the start; moving it is allowed. The older names
 * (Tell, Seek, Rewind) are the same functions. */
#define VX_WALK ((HANDLE)(ULONG_PTR)0x56570001u)
VX_EXPORT DWORD WINAPI vx_PssWalkMarkerGetPosition(HANDLE walk, ULONG_PTR *pos)
{
#if VX_OS >= 602
    VX_NATIVE_UPDATE(L"kernel32.dll", PssWalkMarkerGetPosition, DWORD, (HANDLE w, ULONG_PTR *p), (walk, pos));
#endif
    VX_TRACE("PssWalkMarkerGetPosition");
    if (walk != VX_WALK) return ERROR_INVALID_HANDLE;
    if (!pos) return ERROR_INVALID_PARAMETER;
    *pos = 0;
    return ERROR_SUCCESS;
}
VX_EXPORT DWORD WINAPI vx_PssWalkMarkerSetPosition(HANDLE walk, ULONG_PTR pos)
{
#if VX_OS >= 602
    VX_NATIVE_UPDATE(L"kernel32.dll", PssWalkMarkerSetPosition, DWORD, (HANDLE w, ULONG_PTR p), (walk, pos));
#endif
    VX_TRACE("PssWalkMarkerSetPosition");
    (void)pos;
    return walk == VX_WALK ? ERROR_SUCCESS : ERROR_INVALID_HANDLE;
}
VX_EXPORT DWORD WINAPI vx_PssWalkMarkerSeekToBeginning(HANDLE walk)
{
#if VX_OS >= 602
    VX_NATIVE_UPDATE(L"kernel32.dll", PssWalkMarkerSeekToBeginning, DWORD, (HANDLE w), (walk));
#endif
    VX_TRACE("PssWalkMarkerSeekToBeginning");
    return walk == VX_WALK ? ERROR_SUCCESS : ERROR_INVALID_HANDLE;
}
VX_EXPORT DWORD WINAPI vx_PssWalkMarkerTell(HANDLE walk, ULONG_PTR *pos) { return vx_PssWalkMarkerGetPosition(walk, pos); }
VX_EXPORT DWORD WINAPI vx_PssWalkMarkerSeek(HANDLE walk, ULONG_PTR pos) { return vx_PssWalkMarkerSetPosition(walk, pos); }
VX_EXPORT DWORD WINAPI vx_PssWalkMarkerRewind(HANDLE walk) { return vx_PssWalkMarkerSeekToBeginning(walk); }
