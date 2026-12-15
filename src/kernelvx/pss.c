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

VX_EXPORT DWORD WINAPI vx_PssCaptureSnapshot(HANDLE proc, DWORD flags, DWORD ctx_flags, HANDLE *out)
{
    vx_pss_snap *s;
    vx_pbi pbi;
    DWORD n = MAX_PATH;
    BOOL wow = FALSE;
    (void)ctx_flags;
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
    if (IsWow64Process(proc, &wow) && wow) s->proc.Flags |= 0x02; /* PSS_PROCESS_FLAGS_WOW64 */
    GetProcessTimes(proc, &s->proc.CreateTime, &s->proc.ExitTime, &s->proc.KernelTime, &s->proc.UserTime);
    s->proc.PriorityClass = GetPriorityClass(proc);
    QueryFullProcessImageNameW(proc, 0, s->proc.ImageFileName, &n);
    if (flags & VX_PSS_CAPTURE_HANDLES) GetProcessHandleCount(proc, &s->handles);
    *out = (HANDLE)s;
    return ERROR_SUCCESS;
}

VX_EXPORT DWORD WINAPI vx_PssQuerySnapshot(HANDLE snap, DWORD cls, void *buf, DWORD len)
{
    vx_pss_snap *s = (vx_pss_snap *)snap;
    VX_TRACE("PssQuerySnapshot");
    if (!s || s->magic != PSS_MAGIC) return ERROR_INVALID_HANDLE;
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
    vx_pss_snap *s = (vx_pss_snap *)snap;
    (void)proc;
    VX_TRACE("PssFreeSnapshot");
    if (!s || s->magic != PSS_MAGIC) return ERROR_INVALID_HANDLE;
    s->magic = 0;
    HeapFree(GetProcessHeap(), 0, s);
    return ERROR_SUCCESS;
}

VX_EXPORT DWORD WINAPI vx_PssDuplicateSnapshot(HANDLE src_proc, HANDLE snap, HANDLE dst_proc, HANDLE *out, DWORD flags)
{
    vx_pss_snap *s = (vx_pss_snap *)snap, *dup;
    (void)src_proc; (void)dst_proc; (void)flags;
    VX_TRACE("PssDuplicateSnapshot");
    if (!out) return ERROR_INVALID_PARAMETER;
    *out = NULL;
    if (!s || s->magic != PSS_MAGIC) return ERROR_INVALID_HANDLE;
    dup = HeapAlloc(GetProcessHeap(), 0, sizeof(*dup));
    if (!dup) return ERROR_NOT_ENOUGH_MEMORY;
    vx_memcpy(dup, s, sizeof(*dup));
    *out = (HANDLE)dup;
    return ERROR_SUCCESS;
}
