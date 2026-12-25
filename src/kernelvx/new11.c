/* kernelvx - kernel32's functions of Windows 10 and 11: files for apps, directories and
 * files that no link leads astray, memory regions, serial ports, and questions about parts
 * these Windows do not have, with the answer that is true here. Microsoft Learn's page of
 * each function is the source. */
#include "kernelvx_int.h"
#include <winternl.h>
#include <winioctl.h>
#define STATUS_SUCCESS ((NTSTATUS)0)
#define STATUS_BUFFER_OVERFLOW ((NTSTATUS)0x80000005)
#define STATUS_INFO_LENGTH_MISMATCH ((NTSTATUS)0xC0000004)
#define STATUS_BUFFER_TOO_SMALL ((NTSTATUS)0xC0000023)
#define STATUS_OBJECT_NAME_INVALID ((NTSTATUS)0xC0000033)
#define STATUS_OBJECT_NAME_NOT_FOUND ((NTSTATUS)0xC0000034)
#define STATUS_OBJECT_PATH_NOT_FOUND ((NTSTATUS)0xC000003A)
WINBASEAPI BOOL WINAPI AllocateUserPhysicalPages(HANDLE, PULONG_PTR, PULONG_PTR);

/* (in modules.c, version.c) */
FARPROC WINAPI vx_GetProcAddress(HMODULE, LPCSTR);
HMODULE WINAPI vx_LoadLibraryA(LPCSTR);

/* ---- ...FromApp: "the behavior of this function is identical to CreateFile, except that
 * this function adheres to the Universal Windows Platform app security model". For a
 * desktop program there is no difference. ------------------------------------------------ */
typedef struct { DWORD size, attributes, flags, qos; LPSECURITY_ATTRIBUTES sa; HANDLE template; } file2_params;
VX_EXPORT HANDLE WINAPI vx_CreateFileFromAppW(LPCWSTR name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disp, DWORD flags, HANDLE template)
{ VX_TRACE("CreateFileFromAppW"); return CreateFileW(name, access, share, sa, disp, flags, template); }
VX_EXPORT HANDLE WINAPI vx_CreateFile2FromAppW(LPCWSTR name, DWORD access, DWORD share, DWORD disp, file2_params *p)
{
    VX_TRACE("CreateFile2FromAppW");
    if (p && p->size < sizeof(*p)) { SetLastError(ERROR_INVALID_PARAMETER); return INVALID_HANDLE_VALUE; }
    return CreateFileW(name, access, share, p ? p->sa : NULL, disp, p ? p->attributes | (p->flags & ~0x00800000u) | p->qos : FILE_ATTRIBUTE_NORMAL, p ? p->template : NULL);
}
VX_EXPORT BOOL WINAPI vx_CopyFileFromAppW(LPCWSTR from, LPCWSTR to, BOOL fail) { VX_TRACE("CopyFileFromAppW"); return CopyFileW(from, to, fail); }
VX_EXPORT BOOL WINAPI vx_MoveFileFromAppW(LPCWSTR from, LPCWSTR to) { VX_TRACE("MoveFileFromAppW"); return MoveFileW(from, to); }
VX_EXPORT BOOL WINAPI vx_DeleteFileFromAppW(LPCWSTR name) { VX_TRACE("DeleteFileFromAppW"); return DeleteFileW(name); }
VX_EXPORT BOOL WINAPI vx_CreateDirectoryFromAppW(LPCWSTR name, LPSECURITY_ATTRIBUTES sa) { VX_TRACE("CreateDirectoryFromAppW"); return CreateDirectoryW(name, sa); }
VX_EXPORT BOOL WINAPI vx_RemoveDirectoryFromAppW(LPCWSTR name) { VX_TRACE("RemoveDirectoryFromAppW"); return RemoveDirectoryW(name); }
VX_EXPORT BOOL WINAPI vx_SetFileAttributesFromAppW(LPCWSTR name, DWORD a) { VX_TRACE("SetFileAttributesFromAppW"); return SetFileAttributesW(name, a); }
VX_EXPORT BOOL WINAPI vx_GetFileAttributesExFromAppW(LPCWSTR name, GET_FILEEX_INFO_LEVELS level, LPVOID out)
{ VX_TRACE("GetFileAttributesExFromAppW"); return GetFileAttributesExW(name, level, out); }
VX_EXPORT BOOL WINAPI vx_ReplaceFileFromAppW(LPCWSTR name, LPCWSTR by, LPCWSTR backup, DWORD flags, LPVOID a, LPVOID b)
{ VX_TRACE("ReplaceFileFromAppW"); return ReplaceFileW(name, by, backup, flags, a, b); }
VX_EXPORT HANDLE WINAPI vx_FindFirstFileExFromAppW(LPCWSTR name, FINDEX_INFO_LEVELS level, LPVOID out, FINDEX_SEARCH_OPS op, LPVOID filter, DWORD flags)
{
    VX_TRACE("FindFirstFileExFromAppW");
#if VX_OS < 601
    if (level == 1) level = FindExInfoStandard;     /* FindExInfoBasic only leaves the short name out */
    flags &= ~2u;                                   /* FIND_FIRST_EX_LARGE_FETCH: for speed */
#endif
    return FindFirstFileExW(name, level, out, op, filter, flags);
}

/* ---- CreateDirectory2, RemoveDirectory2, DeleteFile2 (Windows 11 24H2) --------------- */
#define NO_REDIRECTS 0x00000001                     /* DIRECTORY_FLAGS_DISALLOW_PATH_REDIRECTS */
#define FILE_NO_REDIRECTS 0x00010000                /* FILE_FLAG_DISALLOW_PATH_REDIRECTS */
#define STATUS_REDIRECTED ((NTSTATUS)0xC000050B)    /* STATUS_REPARSE_POINT_ENCOUNTERED */
#ifndef ERROR_REPARSE_POINT_ENCOUNTERED
#define ERROR_REPARSE_POINT_ENCOUNTERED 4395
#endif

static NTSTATUS nt_open(HANDLE *h, HANDLE dir, UNICODE_STRING *name, ACCESS_MASK access, ULONG share, ULONG disp, ULONG options, LPSECURITY_ATTRIBUTES sa)
{
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK io;
    *h = NULL;
    InitializeObjectAttributes(&oa, name, OBJ_CASE_INSENSITIVE | (sa && sa->bInheritHandle ? OBJ_INHERIT : 0), dir, sa ? sa->lpSecurityDescriptor : NULL);
    return NtCreateFile(h, access, &oa, &io, NULL, FILE_ATTRIBUTE_NORMAL, share, disp, options, NULL, 0);
}

/* The last part of the path, and the directory it is in, opened one part after the other,
 * each from the handle of the one before: nobody can put a link into the way meanwhile. A
 * part that is a link (or a junction, a mount point) ends it. */
static NTSTATUS walk(UNICODE_STRING *path, HANDLE *dir, UNICODE_STRING *last)
{
    WCHAR *p = path->Buffer, *end = p + path->Length / sizeof(WCHAR), *q;
    int parts = 1;                                  /* of the volume's own name: "\??\C:\", "\??\UNC\server\share\" */
    UNICODE_STRING s;
    HANDLE h = NULL, next;
    NTSTATUS st;
    *dir = NULL;
    while (end > p && end[-1] == '\\') end--;
    if (end - p < 5 || p[0] != '\\' || p[1] != '?' || p[2] != '?' || p[3] != '\\') return STATUS_OBJECT_NAME_INVALID;
    q = p + 4;
    if (end - q > 4 && !vx_wcsnicmp(q, L"UNC\\", 4)) parts = 3;
    for (; q < end; q++) if (*q == '\\' && !--parts) break;
    if (q >= end) return STATUS_OBJECT_NAME_INVALID;          /* a volume's root itself */
    s.Buffer = p;
    s.Length = s.MaximumLength = (USHORT)((q + 1 - p) * sizeof(WCHAR));
    st = nt_open(&h, NULL, &s, FILE_READ_ATTRIBUTES | SYNCHRONIZE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, FILE_OPEN,
                 FILE_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT | FILE_OPEN_FOR_BACKUP_INTENT, NULL);
    while (!st) {
        FILE_BASIC_INFORMATION info;
        IO_STATUS_BLOCK io;
        while (q < end && *q == '\\') q++;
        s.Buffer = q;
        while (q < end && *q != '\\') q++;
        s.Length = s.MaximumLength = (USHORT)((q - s.Buffer) * sizeof(WCHAR));
        if (q == end) { *dir = h; *last = s; return STATUS_SUCCESS; }
        st = nt_open(&next, h, &s, FILE_READ_ATTRIBUTES | SYNCHRONIZE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, FILE_OPEN,
                     FILE_OPEN_REPARSE_POINT | FILE_SYNCHRONOUS_IO_NONALERT | FILE_OPEN_FOR_BACKUP_INTENT, NULL);
        NtClose(h);
        if (st) return st == STATUS_OBJECT_NAME_NOT_FOUND ? STATUS_OBJECT_PATH_NOT_FOUND : st;
        h = next;
        st = NtQueryInformationFile(h, &io, &info, sizeof(info), FileBasicInformation);
        if (!st && (info.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) st = STATUS_REDIRECTED;
        else if (!st && !(info.FileAttributes & FILE_ATTRIBUTE_DIRECTORY)) st = STATUS_OBJECT_PATH_NOT_FOUND;
    }
    if (h) NtClose(h);
    return st;
}

static BOOL result(NTSTATUS st)
{
    if (st >= 0) return TRUE;
    SetLastError(st == STATUS_REDIRECTED ? ERROR_REPARSE_POINT_ENCOUNTERED : RtlNtStatusToDosError(st));
    return FALSE;
}

VX_EXPORT HANDLE WINAPI vx_CreateDirectory2W(LPCWSTR name, DWORD access, DWORD share, INT flags, LPSECURITY_ATTRIBUTES sa)
{
    UNICODE_STRING nt, s;
    HANDLE dir = NULL, h = NULL;
    NTSTATUS st;
    VX_TRACE("CreateDirectory2W");
    if (flags & ~NO_REDIRECTS) { SetLastError(ERROR_INVALID_PARAMETER); return INVALID_HANDLE_VALUE; }
    if (!name || !RtlDosPathNameToNtPathName_U(name, &nt, NULL, NULL)) { SetLastError(ERROR_PATH_NOT_FOUND); return INVALID_HANDLE_VALUE; }
    s = nt;
    while (s.Length > sizeof(WCHAR) && s.Buffer[s.Length / sizeof(WCHAR) - 1] == '\\') s.Length -= sizeof(WCHAR);
    st = flags & NO_REDIRECTS ? walk(&nt, &dir, &s) : STATUS_SUCCESS;
    if (!st) st = nt_open(&h, dir, &s, access | SYNCHRONIZE | FILE_READ_ATTRIBUTES, share, FILE_CREATE,
                          FILE_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT | FILE_OPEN_FOR_BACKUP_INTENT, sa);
    if (dir) NtClose(dir);
    RtlFreeUnicodeString(&nt);
    return result(st) ? h : INVALID_HANDLE_VALUE;
}

static BOOL remove_named(LPCWSTR name, BOOL directory)
{
    UNICODE_STRING nt, s;
    HANDLE dir = NULL, h = NULL;
    IO_STATUS_BLOCK io;
    BOOLEAN gone = TRUE;                            /* FILE_DISPOSITION_INFORMATION */
    NTSTATUS st;
    if (!name || !RtlDosPathNameToNtPathName_U(name, &nt, NULL, NULL)) { SetLastError(ERROR_PATH_NOT_FOUND); return FALSE; }
    st = walk(&nt, &dir, &s);
    /* (the last part may be a link: it is the link that goes) */
    if (!st) st = nt_open(&h, dir, &s, DELETE | SYNCHRONIZE | FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, FILE_OPEN,
                          (directory ? FILE_DIRECTORY_FILE : FILE_NON_DIRECTORY_FILE) | FILE_OPEN_REPARSE_POINT | FILE_SYNCHRONOUS_IO_NONALERT | FILE_OPEN_FOR_BACKUP_INTENT, NULL);
    if (!st) { st = NtSetInformationFile(h, &io, &gone, sizeof(gone), FileDispositionInformation); NtClose(h); }
    if (dir) NtClose(dir);
    RtlFreeUnicodeString(&nt);
    return result(st);
}

VX_EXPORT BOOL WINAPI vx_RemoveDirectory2W(LPCWSTR name, INT flags)
{
    VX_TRACE("RemoveDirectory2W");
    if (flags & ~NO_REDIRECTS) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    return flags ? remove_named(name, TRUE) : RemoveDirectoryW(name);
}

VX_EXPORT BOOL WINAPI vx_DeleteFile2W(LPCWSTR name, DWORD flags)
{
    VX_TRACE("DeleteFile2W");
    if (flags & ~FILE_NO_REDIRECTS) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    return flags ? remove_named(name, FALSE) : DeleteFileW(name);
}

static WCHAR *wide(LPCSTR s)
{
    UINT cp = AreFileApisANSI() ? CP_ACP : CP_OEMCP;
    int n;
    WCHAR *w;
    if (!s || !(n = MultiByteToWideChar(cp, 0, s, -1, NULL, 0))) { SetLastError(ERROR_PATH_NOT_FOUND); return NULL; }
    if (!(w = HeapAlloc(GetProcessHeap(), 0, n * sizeof(WCHAR)))) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return NULL; }
    MultiByteToWideChar(cp, 0, s, -1, w, n);
    return w;
}
static void wide_free(WCHAR *w) { DWORD e = GetLastError(); HeapFree(GetProcessHeap(), 0, w); SetLastError(e); }

VX_EXPORT HANDLE WINAPI vx_CreateDirectory2A(LPCSTR name, DWORD access, DWORD share, INT flags, LPSECURITY_ATTRIBUTES sa)
{
    WCHAR *w = wide(name);
    HANDLE h;
    if (!w) return INVALID_HANDLE_VALUE;
    h = vx_CreateDirectory2W(w, access, share, flags, sa);
    wide_free(w);
    return h;
}
VX_EXPORT BOOL WINAPI vx_RemoveDirectory2A(LPCSTR name, INT flags)
{
    WCHAR *w = wide(name);
    BOOL ok;
    if (!w) return FALSE;
    ok = vx_RemoveDirectory2W(w, flags);
    wide_free(w);
    return ok;
}
VX_EXPORT BOOL WINAPI vx_DeleteFile2A(LPCSTR name, DWORD flags)
{
    WCHAR *w = wide(name);
    BOOL ok;
    if (!w) return FALSE;
    ok = vx_DeleteFile2W(w, flags);
    wide_free(w);
    return ok;
}

/* Does the volume give files short names (8.3)? NtfsDisable8dot3NameCreation: 0 yes, 1 no,
 * and since Windows 7 2 each volume by itself, 3 only the system volume ("fsutil 8dot3name"). */
VX_EXPORT BOOL WINAPI vx_AreShortNamesEnabled(HANDLE h, BOOL *on)
{
    WCHAR *path;
    DWORD v = 0, n = sizeof(v), info[4] = { 1, 0, 1, 0 };     /* FILE_FS_PERSISTENT_VOLUME_INFORMATION: flags, mask, version, reserved */
    HKEY k;
    HANDLE vol;
    BOOL ok = FALSE;
    VX_TRACE("AreShortNamesEnabled");
    if (!on) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (GetFileType(h) != FILE_TYPE_DISK) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
    if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\FileSystem", 0, KEY_QUERY_VALUE, &k)) {
        RegQueryValueExW(k, L"NtfsDisable8dot3NameCreation", NULL, NULL, (BYTE *)&v, &n);
        RegCloseKey(k);
    }
    if (v < 2) { *on = !v; return TRUE; }
    if (!(path = HeapAlloc(GetProcessHeap(), 0, 0x8000 * sizeof(WCHAR)))) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return FALSE; }
    n = GetFinalPathNameByHandleW(h, path, 0x8000, VOLUME_NAME_GUID);
    if (n > 48 && n < 0x8000) {
        path[48] = 0;                               /* "\\?\Volume{...}" is 48 characters */
        vol = CreateFileW(path, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
        if (vol != INVALID_HANDLE_VALUE) {
            info[1] = 1;                            /* PERSISTENT_VOLUME_STATE_SHORT_NAME_CREATION_DISABLED */
            if (DeviceIoControl(vol, 0x9023C /* FSCTL_QUERY_PERSISTENT_VOLUME_STATE */, info, sizeof(info), info, sizeof(info), &n, NULL)) { *on = !(info[0] & 1); ok = TRUE; }
            else if (GetLastError() == ERROR_INVALID_FUNCTION) ok = *on = TRUE;         /* FAT always has them */
            n = GetLastError();
            CloseHandle(vol);
            SetLastError(n);
        }
    }
    n = GetLastError();
    HeapFree(GetProcessHeap(), 0, path);
    SetLastError(n);
    return ok;
}

/* ---- memory ---------------------------------------------------------------------------- */
typedef struct { PVOID AllocationBase; ULONG AllocationProtect; ULONG Flags; SIZE_T RegionSize, CommitSize; } region_info;
#define R_PRIVATE 1
#define R_DATA_FILE 2
#define R_IMAGE 4
#define R_PAGE_FILE 8
#define COPY_PROT(p) ((p) & (PAGE_WRITECOPY | PAGE_EXECUTE_WRITECOPY))
#define WRITE_PROT(p) ((p) & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE))

VX_EXPORT BOOL WINAPI vx_QueryVirtualMemoryInformation(HANDLE proc, const void *addr, INT cls, PVOID out, SIZE_T size, SIZE_T *used)
{
    MEMORY_BASIC_INFORMATION m;
    region_info r;
    BYTE *at;
    ULONGLONG name[8];                              /* (at a multiple of eight, or 64-bit Windows says only that) */
    SIZE_T n;
    VX_TRACE("QueryVirtualMemoryInformation");
    if (cls || !out) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }        /* 0: MemoryRegionInfo, "the only supported value" */
    if (size < sizeof(r)) { SetLastError(ERROR_BAD_LENGTH); return FALSE; }
    if (!VirtualQueryEx(proc, addr, &m, sizeof(m))) return FALSE;
    if (m.State == MEM_FREE) { SetLastError(ERROR_INVALID_ADDRESS); return FALSE; }
    vx_memset(&r, 0, sizeof(r));
    r.AllocationBase = m.AllocationBase;
    r.AllocationProtect = m.AllocationProtect;
    if (m.Type == MEM_PRIVATE) r.Flags = R_PRIVATE;
    else if (m.Type == MEM_IMAGE) r.Flags = R_IMAGE;
    else {
        /* MemorySectionName: too little room is the answer for a file, "not a file" for the page file */
        NTSTATUS st = NtQueryVirtualMemory(proc, m.AllocationBase, 2, name, sizeof(name), &n);
        r.Flags = st >= 0 || st == STATUS_BUFFER_OVERFLOW || st == STATUS_INFO_LENGTH_MISMATCH || st == STATUS_BUFFER_TOO_SMALL ||
                  st == (NTSTATUS)0xC0000039 /* STATUS_OBJECT_PATH_INVALID: 64-bit Windows, too little room */ ? R_DATA_FILE : R_PAGE_FILE;
    }
    for (at = r.AllocationBase; VirtualQueryEx(proc, at, &m, sizeof(m)) && m.State != MEM_FREE && m.AllocationBase == r.AllocationBase; at += m.RegionSize) {
        r.RegionSize += m.RegionSize;
        /* of a mapped view what is copied when written counts, and what was copied */
        if (m.State == MEM_COMMIT && (m.Type == MEM_PRIVATE || COPY_PROT(m.Protect) || (WRITE_PROT(m.Protect) && COPY_PROT(r.AllocationProtect)))) r.CommitSize += m.RegionSize;
    }
    vx_memcpy(out, &r, sizeof(r));
    if (used) *used = sizeof(r);
    return TRUE;
}

/* "This function does not succeed if Control Flow Guard is not enabled for the target
 * process": before Windows 8.1 Update 3 no process has it. (Not told to who looks it up: modules.c.) */
VX_EXPORT BOOL WINAPI vx_SetProcessValidCallTargets(HANDLE proc, PVOID addr, SIZE_T size, ULONG n, PVOID targets)
{
#if VX_OS >= 602
    VX_NATIVE_UPDATE(L"kernelbase.dll", SetProcessValidCallTargets, BOOL, (HANDLE, PVOID, SIZE_T, ULONG, PVOID), (proc, addr, size, n, targets));
#endif
    VX_TRACE("SetProcessValidCallTargets");
    SetLastError(ERROR_INVALID_PARAMETER);
    return FALSE;
}

VX_EXPORT BOOL WINAPI vx_AllocateUserPhysicalPages2(HANDLE proc, PULONG_PTR n, PULONG_PTR pages, PVOID params, ULONG count)
{
    VX_TRACE("AllocateUserPhysicalPages2");
    if (count && !params) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (count) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }              /* pages of a kind these Windows do not have */
    return AllocateUserPhysicalPages(proc, n, pages);
}

/* ---- threads ----------------------------------------------------------------------------- */
#if VX_OS < 601
DWORD64 WINAPI vx_GetEnabledXStateFeatures(void);
BOOL WINAPI vx_GetNumaNodeProcessorMaskEx(USHORT, PGROUP_AFFINITY);
#define XFEATURES vx_GetEnabledXStateFeatures()
#define NODE_MASK vx_GetNumaNodeProcessorMaskEx
#else
#define XFEATURES GetEnabledXStateFeatures()
#define NODE_MASK GetNumaNodeProcessorMaskEx
#endif
/* "Prior to the introduction of optional XState features ... identical" */
VX_EXPORT DWORD64 WINAPI vx_GetThreadEnabledXStateFeatures(void) { VX_TRACE("GetThreadEnabledXStateFeatures"); return XFEATURES; }
VX_EXPORT BOOL WINAPI vx_EnableProcessOptionalXStateFeatures(DWORD64 f)
{
    VX_TRACE("EnableProcessOptionalXStateFeatures");
    if (f & ~XFEATURES) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }     /* what the system has is always on: "those are ignored" */
    return TRUE;
}

/* a node is in one processor group before Windows 11 */
VX_EXPORT BOOL WINAPI vx_GetNumaNodeProcessorMask2(USHORT node, PGROUP_AFFINITY masks, USHORT count, PUSHORT need)
{
    GROUP_AFFINITY g;
    ULONG highest = 0;
    VX_TRACE("GetNumaNodeProcessorMask2");
    if (!need || (count && !masks) || !GetNumaHighestNodeNumber(&highest) || node > highest) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (!NODE_MASK(node, &g)) return FALSE;
    *need = g.Mask ? 1 : 0;
    if (count < *need) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return FALSE; }
    if (*need) masks[0] = g;
    return TRUE;
}

/* ---- time ---------------------------------------------------------------------------------- */
VX_EXPORT BOOL WINAPI vx_SetSystemTimeAdjustmentPrecise(DWORD64 adjustment, BOOL off)
{
    VX_TRACE("SetSystemTimeAdjustmentPrecise");
    if (!off && adjustment > 0xFFFFFFFF) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    return SetSystemTimeAdjustment(off ? 0 : (DWORD)adjustment, off);           /* the units of vx_GetSystemTimeAdjustmentPrecise */
}
/* "E_NOTIMPL: The auxiliary counter is not supported." */
VX_EXPORT HRESULT WINAPI vx_QueryAuxiliaryCounterFrequency(PULONGLONG f) { VX_TRACE("QueryAuxiliaryCounterFrequency"); return E_NOTIMPL; }
VX_EXPORT HRESULT WINAPI vx_ConvertAuxiliaryCounterToPerformanceCounter(ULONGLONG v, PULONGLONG out, PULONGLONG error) { VX_TRACE("ConvertAuxiliaryCounterToPerformanceCounter"); return E_NOTIMPL; }
VX_EXPORT HRESULT WINAPI vx_ConvertPerformanceCounterToAuxiliaryCounter(ULONGLONG v, PULONGLONG out, PULONGLONG error) { VX_TRACE("ConvertPerformanceCounterToAuxiliaryCounter"); return E_NOTIMPL; }

/* ---- serial ports: "obtains the COM port numbers from the HKLM\Hardware\DeviceMap\SERIALCOMM registry key" */
VX_EXPORT ULONG WINAPI vx_GetCommPorts(PULONG ports, ULONG room, PULONG found)
{
    HKEY k;
    DWORD i, n = 0, type, name_len, len, e;
    WCHAR name[128], v[32];
    VX_TRACE("GetCommPorts");
    if (!found || (room && !ports)) return ERROR_INVALID_PARAMETER;
    *found = 0;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DEVICEMAP\\SERIALCOMM", 0, KEY_QUERY_VALUE, &k)) return ERROR_FILE_NOT_FOUND;    /* "no comm ports available" */
    for (i = 0; ; i++) {
        ULONG port = 0;
        const WCHAR *c;
        name_len = 128;
        len = sizeof(v) - sizeof(WCHAR);
        e = RegEnumValueW(k, i, name, &name_len, NULL, &type, (BYTE *)v, &len);
        if (e == ERROR_MORE_DATA) continue;         /* not "COM<number>" */
        if (e) break;
        v[len / sizeof(WCHAR)] = 0;
        if (type != REG_SZ || vx_wcsnicmp(v, L"COM", 3)) continue;
        for (c = v + 3; *c >= '0' && *c <= '9' && port < 100000; c++) port = port * 10 + (*c - '0');
        if (*c || !port) continue;
        if (n < room) ports[n] = port;
        n++;
    }
    RegCloseKey(k);
    *found = n;
    return !n ? ERROR_FILE_NOT_FOUND : n > room ? ERROR_MORE_DATA : ERROR_SUCCESS;
}

VX_EXPORT HANDLE WINAPI vx_OpenCommPort(ULONG port, DWORD access, DWORD flags)
{
    WCHAR name[24] = L"\\\\.\\COM";
    VX_TRACE("OpenCommPort");
    if (flags & ~FILE_FLAG_OVERLAPPED) { SetLastError(ERROR_INVALID_PARAMETER); return INVALID_HANDLE_VALUE; }
    vx_cat_num(name, 24, port);
    return CreateFileW(name, access, 0, NULL, OPEN_EXISTING, flags, NULL);
}

/* ---- questions with one answer here ---------------------------------------------------------- */
VX_EXPORT INT WINAPI vx_GetDeveloperDriveEnablementState(void) { VX_TRACE("GetDeveloperDriveEnablementState"); return 2; }      /* DeveloperDriveDisabledBySystemPolicy: there are none */
VX_EXPORT HRESULT WINAPI vx_IsProcessInIsolatedContainer(BOOL *is) { VX_TRACE("IsProcessInIsolatedContainer"); if (!is) return E_INVALIDARG; *is = FALSE; return S_OK; }
VX_EXPORT HRESULT WINAPI vx_IsProcessInWDAGContainer(PVOID reserved, BOOL *is) { VX_TRACE("IsProcessInWDAGContainer"); if (reserved || !is) return E_INVALIDARG; *is = FALSE; return S_OK; }
/* "On non-Xbox devices, it returns GAMING_DEVICE_DEVICE_ID_NONE and GAMING_DEVICE_VENDOR_ID_NONE" */
VX_EXPORT HRESULT WINAPI vx_GetGamingDeviceModelInformation(INT info[2]) { VX_TRACE("GetGamingDeviceModelInformation"); if (!info) return E_POINTER; info[0] = info[1] = 0; return S_OK; }

VX_EXPORT UINT WINAPI vx_GetSystemWow64Directory2W(LPWSTR buf, UINT n, WORD machine)
{
    VX_TRACE("GetSystemWow64Directory2W");
    if (machine != IMAGE_FILE_MACHINE_I386) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }        /* the only one x64 Windows runs so */
    return GetSystemWow64DirectoryW(buf, n);
}
VX_EXPORT UINT WINAPI vx_GetSystemWow64Directory2A(LPSTR buf, UINT n, WORD machine)
{
    VX_TRACE("GetSystemWow64Directory2A");
    if (machine != IMAGE_FILE_MACHINE_I386) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    return GetSystemWow64DirectoryA(buf, n);
}

#if VX_OS < 602
/* the flag says that the atom is an app's: there are none here */
VX_EXPORT ATOM WINAPI vx_GlobalAddAtomExW(LPCWSTR s, DWORD flags) { VX_TRACE("GlobalAddAtomExW"); return GlobalAddAtomW(s); }
VX_EXPORT ATOM WINAPI vx_GlobalAddAtomExA(LPCSTR s, DWORD flags) { VX_TRACE("GlobalAddAtomExA"); return GlobalAddAtomA(s); }

/* Customer Experience Improvement Program: the policy first, then what was chosen */
VX_EXPORT BOOL WINAPI vx_CeipIsOptedIn(void)
{
    static const WCHAR *const keys[] = { L"SOFTWARE\\Policies\\Microsoft\\SQMClient\\Windows", L"SOFTWARE\\Microsoft\\SQMClient\\Windows" };
    DWORD v, n, type;
    HKEY k;
    int i;
    LONG e;
    VX_TRACE("CeipIsOptedIn");
    for (i = 0; i < 2; i++) {
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, keys[i], 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &k)) continue;
        n = sizeof(v);
        e = RegQueryValueExW(k, L"CEIPEnable", NULL, &type, (BYTE *)&v, &n);
        RegCloseKey(k);
        if (!e && type == REG_DWORD) return v == 1;
    }
    return FALSE;
}

/* can this DLL's function be called? With VistaExt's functions counted, as the call will find them */
VX_EXPORT BOOL WINAPI vx_QueryOptionalDelayLoadedAPI(HMODULE parent, LPCSTR dll, LPCSTR name, DWORD reserved)
{
    HMODULE m;
    BOOL there;
    VX_TRACE("QueryOptionalDelayLoadedAPI");
    if (!parent || !dll || !name || reserved) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (!(m = vx_LoadLibraryA(dll))) return FALSE;
    there = vx_GetProcAddress(m, name) != NULL;
    if (!there) { FreeLibrary(m); SetLastError(ERROR_PROC_NOT_FOUND); }          /* (one that is there stays loaded: it is about to be called) */
    return there;
}
#endif
