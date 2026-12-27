/* kernelvx - files. */
#include "kernelvx_int.h"

/* ---- files ----------------------------------------------------------------- */
typedef struct {
    DWORD dwSize, dwFileAttributes, dwFileFlags, dwSecurityQosFlags;
    LPSECURITY_ATTRIBUTES lpSecurityAttributes;
    HANDLE hTemplateFile;
} VX_CREATEFILE2_EXTENDED_PARAMETERS;

#if VX_OS < 602
VX_EXPORT HANDLE WINAPI vx_CreateFile2(LPCWSTR name, DWORD access, DWORD share, DWORD disp,
        VX_CREATEFILE2_EXTENDED_PARAMETERS *p)
{
    DWORD flags;
    VX_TRACE("CreateFile2");
    if (!p) return CreateFileW(name, access, share, NULL, disp, FILE_ATTRIBUTE_NORMAL, NULL);
    if (p->dwSize < sizeof(*p)) { SetLastError(ERROR_INVALID_PARAMETER); return INVALID_HANDLE_VALUE; }
    /* Strip Win8/10-only FILE_FLAG_SESSION_AWARE (0x00800000). */
    flags = p->dwFileAttributes | (p->dwFileFlags & ~0x00800000u) | p->dwSecurityQosFlags;
    return CreateFileW(name, access, share, p->lpSecurityAttributes, disp, flags, p->hTemplateFile);
}
#endif

#if VX_OS >= 602
HANDLE WINAPI CreateFile2(LPCWSTR, DWORD, DWORD, DWORD, VX_CREATEFILE2_EXTENDED_PARAMETERS *);   /* (not in Wine's headers) */
#endif

/* CreateFile3 (Windows 11 24H2): the same parameters and structure as CreateFile2's.
 * A flag this Windows does not know is refused by CreateFile. */
VX_EXPORT HANDLE WINAPI vx_CreateFile3(LPCWSTR name, DWORD access, DWORD share, DWORD disp,
        VX_CREATEFILE2_EXTENDED_PARAMETERS *p)
{
    VX_TRACE("CreateFile3");
#if VX_OS >= 602
    return CreateFile2(name, access, share, disp, p);
#else
    return vx_CreateFile2(name, access, share, disp, p);
#endif
}

typedef struct {
    DWORD dwSize, dwCopyFlags;
    BOOL *pfCancel;
    PVOID pProgressRoutine, pvCallbackContext;
} VX_COPYFILE2_EXTENDED_PARAMETERS;

/* CopyFile2's progress routine through CopyFileEx's (Vista), which reports each
 * stream's beginning and each chunk done. CopyFile2 (compared on Windows 8)
 * also says when a chunk begins and when a stream is finished: said here at
 * the same places, with what is known then. Its error message
 * (COPYFILE2_CALLBACK_ERROR) is not sent: the failure is the result. The
 * answers have the same values (CONTINUE 0, CANCEL 1, STOP 2, QUIET 3);
 * PAUSE (4) stops, and the result says "paused". */
typedef struct { PCOPYFILE2_PROGRESS_ROUTINE fn; PVOID ctx; BOOL paused; } copy2_ctx;

static DWORD CALLBACK copy2_progress(LARGE_INTEGER total, LARGE_INTEGER done, LARGE_INTEGER ssize, LARGE_INTEGER sdone,
                                     DWORD stream, DWORD reason, HANDLE from, HANDLE to, LPVOID data)
{
    copy2_ctx *c = data;
    COPYFILE2_MESSAGE m;
    COPYFILE2_MESSAGE_ACTION a;
    vx_memset(&m, 0, sizeof(m));
    if (reason == CALLBACK_STREAM_SWITCH) {
        m.Type = COPYFILE2_CALLBACK_STREAM_STARTED;
        m.Info.StreamStarted.dwStreamNumber = stream;
        m.Info.StreamStarted.hSourceFile = from;
        m.Info.StreamStarted.hDestinationFile = to;
        m.Info.StreamStarted.uliStreamSize.QuadPart = (ULONGLONG)ssize.QuadPart;
        m.Info.StreamStarted.uliTotalFileSize.QuadPart = (ULONGLONG)total.QuadPart;
        a = c->fn(&m, c->ctx);
    } else {
        m.Type = COPYFILE2_CALLBACK_CHUNK_STARTED;
        m.Info.ChunkStarted.dwStreamNumber = stream;
        m.Info.ChunkStarted.hSourceFile = from;
        m.Info.ChunkStarted.hDestinationFile = to;
        m.Info.ChunkStarted.uliStreamSize.QuadPart = (ULONGLONG)ssize.QuadPart;
        m.Info.ChunkStarted.uliTotalFileSize.QuadPart = (ULONGLONG)total.QuadPart;
        a = c->fn(&m, c->ctx);
        if (a == COPYFILE2_PROGRESS_CONTINUE) {
            vx_memset(&m, 0, sizeof(m));
            m.Type = COPYFILE2_CALLBACK_CHUNK_FINISHED;
            m.Info.ChunkFinished.dwStreamNumber = stream;
            m.Info.ChunkFinished.hSourceFile = from;
            m.Info.ChunkFinished.hDestinationFile = to;
            m.Info.ChunkFinished.uliStreamSize.QuadPart = (ULONGLONG)ssize.QuadPart;
            m.Info.ChunkFinished.uliStreamBytesTransferred.QuadPart = (ULONGLONG)sdone.QuadPart;
            m.Info.ChunkFinished.uliTotalFileSize.QuadPart = (ULONGLONG)total.QuadPart;
            m.Info.ChunkFinished.uliTotalBytesTransferred.QuadPart = (ULONGLONG)done.QuadPart;
            a = c->fn(&m, c->ctx);
        }
    }
    if (a == COPYFILE2_PROGRESS_CONTINUE && sdone.QuadPart >= ssize.QuadPart) {
        vx_memset(&m, 0, sizeof(m));
        m.Type = COPYFILE2_CALLBACK_STREAM_FINISHED;
        m.Info.StreamFinished.dwStreamNumber = stream;
        m.Info.StreamFinished.hSourceFile = from;
        m.Info.StreamFinished.hDestinationFile = to;
        m.Info.StreamFinished.uliStreamSize.QuadPart = (ULONGLONG)ssize.QuadPart;
        m.Info.StreamFinished.uliStreamBytesTransferred.QuadPart = (ULONGLONG)sdone.QuadPart;
        m.Info.StreamFinished.uliTotalFileSize.QuadPart = (ULONGLONG)total.QuadPart;
        m.Info.StreamFinished.uliTotalBytesTransferred.QuadPart = (ULONGLONG)done.QuadPart;
        a = c->fn(&m, c->ctx);
    }
    if (a == COPYFILE2_PROGRESS_PAUSE) { c->paused = TRUE; return PROGRESS_STOP; }
    return (DWORD)a;
}

#if VX_OS < 602
VX_EXPORT HRESULT WINAPI vx_CopyFile2(PCWSTR src, PCWSTR dst, VX_COPYFILE2_EXTENDED_PARAMETERS *p)
{
    VX_TRACE("CopyFile2");
    if (p && p->dwSize < sizeof(*p)) return E_INVALIDARG;
    DWORD flags = p ? p->dwCopyFlags & (COPY_FILE_FAIL_IF_EXISTS | COPY_FILE_RESTARTABLE |
                  COPY_FILE_OPEN_SOURCE_FOR_WRITE | COPY_FILE_ALLOW_DECRYPTED_DESTINATION |
                  COPY_FILE_COPY_SYMLINK | COPY_FILE_NO_BUFFERING) : 0;
    copy2_ctx c;
    DWORD err;
    c.paused = FALSE;
    if (p && p->pProgressRoutine) {
        c.fn = (PCOPYFILE2_PROGRESS_ROUTINE)p->pProgressRoutine;
        c.ctx = p->pvCallbackContext;
    }
    if (CopyFileExW(src, dst, p && p->pProgressRoutine ? copy2_progress : NULL, p && p->pProgressRoutine ? &c : NULL,
                    p ? p->pfCancel : NULL, flags))
        return S_OK;
    /* CopyFile2 sets the caller's flag when its routine cancels (seen on Windows 8 and 8.1) */
    err = GetLastError();
    if (err == ERROR_REQUEST_ABORTED && c.paused) return HRESULT_FROM_WIN32(ERROR_REQUEST_PAUSED);
    if (err == ERROR_REQUEST_ABORTED && p && p->pfCancel) *p->pfCancel = TRUE;
    return HRESULT_FROM_WIN32(err);
}
#else
/* Windows 8/8.1 CopyFile2 rejects Win10/11 COPYFILE2_EXTENDED_PARAMETERS_V2
 * (dwSize > sizeof(V1)) and Win10-only copy flags with E_INVALIDARG. */
VX_EXPORT HRESULT WINAPI vx_CopyFile2(PCWSTR src, PCWSTR dst, VX_COPYFILE2_EXTENDED_PARAMETERS *p)
{
    HRESULT hr = CopyFile2(src, dst, (COPYFILE2_EXTENDED_PARAMETERS *)p);
    if (hr == E_INVALIDARG && p && p->dwSize >= sizeof(*p)) {
        VX_COPYFILE2_EXTENDED_PARAMETERS v1 = *p;
        v1.dwSize = sizeof(v1);
        v1.dwCopyFlags &= (COPY_FILE_FAIL_IF_EXISTS | COPY_FILE_RESTARTABLE |
                           COPY_FILE_OPEN_SOURCE_FOR_WRITE | COPY_FILE_ALLOW_DECRYPTED_DESTINATION |
                           COPY_FILE_COPY_SYMLINK | COPY_FILE_NO_BUFFERING |
                           0x00004000u /* COPY_FILE_REQUEST_SECURITY_PRIVILEGES */ |
                           0x00008000u /* COPY_FILE_RESUME_FROM_PAUSE */ |
                           0x00020000u /* COPY_FILE_NO_OFFLOAD */);
        hr = CopyFile2(src, dst, (COPYFILE2_EXTENDED_PARAMETERS *)&v1);
    }
    return hr;
}
#endif

/* CreateSymbolicLinkW/A: strip Win10 1703 SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE (0x2)
 * on ERROR_INVALID_PARAMETER (fixes Rust/Cargo, Python, Node/pnpm, Git, modern installers). */
VX_EXPORT BOOLEAN WINAPI vx_CreateSymbolicLinkW(LPCWSTR link, LPCWSTR target, DWORD flags)
{
    BOOLEAN r = CreateSymbolicLinkW(link, target, flags);
    if (!r && (flags & 0x2u) && GetLastError() == ERROR_INVALID_PARAMETER)
        r = CreateSymbolicLinkW(link, target, flags & ~0x2u);
    return r;
}

VX_EXPORT BOOLEAN WINAPI vx_CreateSymbolicLinkA(LPCSTR link, LPCSTR target, DWORD flags)
{
    BOOLEAN r = CreateSymbolicLinkA(link, target, flags);
    if (!r && (flags & 0x2u) && GetLastError() == ERROR_INVALID_PARAMETER)
        r = CreateSymbolicLinkA(link, target, flags & ~0x2u);
    return r;
}

/* FindFirstFileExW/A: strip Win10 1809 FIND_FIRST_EX_ON_DISK_ENTRIES_ONLY (0x4)
 * on all OSes, plus FindExInfoBasic & FIND_FIRST_EX_LARGE_FETCH (0x2) on Vista. */
VX_EXPORT HANDLE WINAPI vx_FindFirstFileExW(LPCWSTR name, FINDEX_INFO_LEVELS level, LPVOID data, FINDEX_SEARCH_OPS op,
                                            LPVOID filter, DWORD flags)
{
#if VX_OS < 601
    HANDLE h = FindFirstFileExW(name, level == FindExInfoBasic ? FindExInfoStandard : level, data, op, filter,
                                flags & ~(FIND_FIRST_EX_LARGE_FETCH | 0x4u));
    if (h != INVALID_HANDLE_VALUE && level == FindExInfoBasic) ((WIN32_FIND_DATAW *)data)->cAlternateFileName[0] = 0;
    return h;
#else
    HANDLE h = FindFirstFileExW(name, level, data, op, filter, flags);
    if (h == INVALID_HANDLE_VALUE && (flags & 0x4u) && GetLastError() == ERROR_INVALID_PARAMETER)
        h = FindFirstFileExW(name, level, data, op, filter, flags & ~0x4u);
    return h;
#endif
}

VX_EXPORT HANDLE WINAPI vx_FindFirstFileExA(LPCSTR name, FINDEX_INFO_LEVELS level, LPVOID data, FINDEX_SEARCH_OPS op,
                                            LPVOID filter, DWORD flags)
{
#if VX_OS < 601
    HANDLE h = FindFirstFileExA(name, level == FindExInfoBasic ? FindExInfoStandard : level, data, op, filter,
                                flags & ~(FIND_FIRST_EX_LARGE_FETCH | 0x4u));
    if (h != INVALID_HANDLE_VALUE && level == FindExInfoBasic) ((WIN32_FIND_DATAA *)data)->cAlternateFileName[0] = 0;
    return h;
#else
    HANDLE h = FindFirstFileExA(name, level, data, op, filter, flags);
    if (h == INVALID_HANDLE_VALUE && (flags & 0x4u) && GetLastError() == ERROR_INVALID_PARAMETER)
        h = FindFirstFileExA(name, level, data, op, filter, flags & ~0x4u);
    return h;
#endif
}

VX_EXPORT DWORD WINAPI vx_GetTempPath2W(DWORD n, LPWSTR buf) { VX_TRACE("GetTempPath2W"); return GetTempPathW(n, buf); }
VX_EXPORT DWORD WINAPI vx_GetTempPath2A(DWORD n, LPSTR buf) { VX_TRACE("GetTempPath2A"); return GetTempPathA(n, buf); }

/* ---- FileStorageInfo from what Vista can tell ---------------------------------
 * Logical sector size: the volume's (NtQueryVolumeInformationFile,
 * FileFsSizeInformation). Physical sector size and the sector offset: the
 * disk's access-alignment descriptor (IOCTL_STORAGE_QUERY_PROPERTY,
 * StorageAccessAlignmentProperty, Vista and later), asked through the
 * file's volume. A disk or driver that doesn't report it gets the logical
 * size as physical, as Windows 8 does then. The partition's offset is not
 * looked up: reported as unknown (STORAGE_INFO_OFFSET_UNKNOWN). */
typedef struct { LONG_PTR Status; ULONG_PTR Information; } IO_STATUS_BLOCK_;
LONG WINAPI NtQueryInformationFile(HANDLE, IO_STATUS_BLOCK_ *, PVOID, ULONG, int);
LONG WINAPI NtQueryVolumeInformationFile(HANDLE, IO_STATUS_BLOCK_ *, PVOID, ULONG, int);
LONG WINAPI NtQueryDirectoryFile(HANDLE, HANDLE, PVOID, PVOID, IO_STATUS_BLOCK_ *, PVOID, ULONG, int, BOOLEAN, PVOID, BOOLEAN);
LONG WINAPI NtQueryObject(HANDLE, int, PVOID, ULONG, PULONG);
ULONG WINAPI RtlNtStatusToDosError(LONG);

static BOOL storage_info(HANDLE h, ULONG *u)
{
    struct { LARGE_INTEGER total, avail; ULONG spc, bps; } fs;     /* FILE_FS_SIZE_INFORMATION */
    struct { DWORD ver, size, cacheline, cacheoff, logical, physical, secoff; } ad;   /* STORAGE_ACCESS_ALIGNMENT_DESCRIPTOR */
    struct { DWORD prop, type; BYTE extra[4]; } q = { 6 /* StorageAccessAlignmentProperty */, 0 /* standard query */ };
    IO_STATUS_BLOCK_ iosb;
    WCHAR stack_path[MAX_PATH + 8], *path = stack_path;
    DWORD cap = MAX_PATH;
    ULONG logical, physical, secoff = 0xFFFFFFFF;
    DWORD got, n, i;
    LONG st;
    HANDLE vol;
    if ((st = NtQueryVolumeInformationFile(h, &iosb, &fs, sizeof(fs), 3 /* FileFsSizeInformation */)) < 0) {
        SetLastError(RtlNtStatusToDosError(st));
        return FALSE;
    }
    logical = physical = fs.bps;
    n = GetFinalPathNameByHandleW(h, path, cap, 1 /* VOLUME_NAME_GUID */);
    if (n >= cap && n <= 32768) {
        WCHAR *hb = HeapAlloc(GetProcessHeap(), 0, (n + 8) * sizeof(WCHAR));
        if (hb) {
            path = hb;
            cap = n + 4;
            n = GetFinalPathNameByHandleW(h, path, cap, 1);
        }
    }
    if (n && n < cap && !vx_wcsnicmp(path, L"\\\\?\\Volume{", 11)) {
        for (i = 11; path[i] && path[i] != '}'; i++) ;
        if (path[i] == '}') {
            path[i + 1] = 0;
            vol = CreateFileW(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
            if (vol != INVALID_HANDLE_VALUE) {
                vx_memset(&ad, 0, sizeof(ad));
                if (DeviceIoControl(vol, 0x2D1400 /* IOCTL_STORAGE_QUERY_PROPERTY */, &q, sizeof(q), &ad, sizeof(ad), &got, NULL) &&
                    got >= sizeof(ad) && ad.logical == logical && ad.physical >= logical) {
                    physical = ad.physical;
                    secoff = ad.secoff;
                }
                CloseHandle(vol);
            }
        }
    }
    if (path != stack_path) HeapFree(GetProcessHeap(), 0, path);
    u[0] = logical;                       /* LogicalBytesPerSector */
    u[1] = physical;                      /* PhysicalBytesPerSectorForAtomicity */
    u[2] = physical;                      /* PhysicalBytesPerSectorForPerformance */
    u[3] = physical;                      /* FileSystemEffectivePhysicalBytesPerSectorForAtomicity */
    u[4] = secoff == 0 ? 1 : 0;           /* Flags: STORAGE_INFO_FLAGS_ALIGNED_DEVICE */
    u[5] = secoff;                        /* ByteOffsetForSectorAlignment */
    u[6] = 0xFFFFFFFF;                    /* ByteOffsetForPartitionAlignment: unknown */
    return TRUE;
}

static LONG query_dir(HANDLE h, PVOID buf, DWORD size, int cls, BOOL single, BOOL restart)
{
    IO_STATUS_BLOCK_ io;
    LONG st = NtQueryDirectoryFile(h, NULL, NULL, NULL, &io, buf, size, cls, (BOOLEAN)single, NULL, (BOOLEAN)restart);
    if (st == STATUS_PENDING) {             /* a folder opened for overlapped use */
        if (WaitForSingleObject(h, INFINITE) != WAIT_OBJECT_0) return (LONG)0xC0000008 /* STATUS_INVALID_HANDLE */;
        st = (LONG)io.Status;
    }
    return st;
}

/* The folder classes of Windows 8. FileFullDirectoryInfo (14, 15) is what the
 * kernel always had (FileFullDirectoryInformation); Go lists every folder with
 * it on a file system without file ids, and on Vista, where the volume does not
 * say it has them. FileIdExtdDirectoryInfo (19, 20) has 16-byte file ids: made
 * from FileIdFullDirectoryInformation, whose entries are 8 bytes shorter:
 *   both: 0 next, 4 index, 8 four times, 40 size, 48 allocated, 56 attributes, 60 name length, 64 EA size
 *   old:  72 id (8), 80 name;   new:  68 reparse tag, 72 id (16), 88 name
 * (the EA size of a reparse point is its tag in the old one). */
#define ID_FULL_NAME 80
#define ID_EXTD_NAME 88
static LONG query_id_extd(HANDLE h, BYTE *buf, DWORD size, BOOL restart)
{
    BOOL single = size < 4096;      /* any name fits in what is left of a larger one */
    DWORD cap, off = 0, out = 0, last = 0;
    BYTE *tmp;
    LONG st;
    if (size < ID_EXTD_NAME + 8) return (LONG)0xC0000004 /* STATUS_INFO_LENGTH_MISMATCH */;
    /* the shortest entries are 88 bytes and become 96: 11/12 always fits */
    cap = single ? size - 8 : size - size / 12 - 8;
    if (!(tmp = HeapAlloc(GetProcessHeap(), 0, cap))) return (LONG)0xC0000017 /* STATUS_NO_MEMORY */;
    st = query_dir(h, tmp, cap, 38 /* FileIdFullDirectoryInformation */, single, restart);
    if (st >= 0) {
        for (;;) {
            const BYTE *s = tmp + off;
            BYTE *d = buf + out;
            DWORD next = *(const DWORD *)s, namelen = *(const DWORD *)(s + 60);
            vx_memcpy(d, s, 68);
            *(DWORD *)(d + 68) = 0;
            if (*(const DWORD *)(s + 56) & FILE_ATTRIBUTE_REPARSE_POINT) {
                *(DWORD *)(d + 68) = *(const DWORD *)(s + 64);
                *(DWORD *)(d + 64) = 0;
            }
            vx_memcpy(d + 72, s + 72, 8);
            vx_memset(d + 80, 0, 8);
            vx_memcpy(d + ID_EXTD_NAME, s + ID_FULL_NAME, namelen);
            last = out;
            out += (ID_EXTD_NAME + namelen + 7) & ~7u;
            *(DWORD *)d = out - last;
            if (!next) break;
            off += next;
        }
        *(DWORD *)(buf + last) = 0;
    }
    HeapFree(GetProcessHeap(), 0, tmp);
    return st;
}

/* GetFileInformationByHandleEx: Vista knows classes up to 11. Windows 8 added
 * FileIdInfo (18), FileStorageInfo (16) and FileAlignmentInfo (17), which
 * Rust, Python and Chromium use. */
VX_EXPORT BOOL WINAPI vx_GetFileInformationByHandleEx(HANDLE h, FILE_INFO_BY_HANDLE_CLASS cls, LPVOID buf, DWORD size)
{
    BY_HANDLE_FILE_INFORMATION bhi;
    DWORD err;
    if (!buf && size) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (GetFileInformationByHandleEx(h, cls, buf, size)) return TRUE;
    err = GetLastError();
    if (err != ERROR_INVALID_PARAMETER && err != ERROR_NOT_SUPPORTED && err != ERROR_INVALID_FUNCTION &&
        err != ERROR_CALL_NOT_IMPLEMENTED) return FALSE;
    if (!buf) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    switch ((int)cls) {
    case 14: case 15:       /* FileFullDirectoryInfo, ...RestartInfo */
    case 19: case 20: {     /* FileIdExtdDirectoryInfo, ...RestartInfo */
        LONG st;
        VX_TRACE("GetFileInformationByHandleEx: a folder class of Windows 8");
        st = (int)cls <= 15 ? query_dir(h, buf, size, 2 /* FileFullDirectoryInformation */, FALSE, (int)cls == 15)
                            : query_id_extd(h, buf, size, (int)cls == 20);
        if (st < 0) { SetLastError(RtlNtStatusToDosError(st)); return FALSE; }
        return TRUE;
    }
    case 18: { /* FileIdInfo: ULONGLONG VolumeSerialNumber; BYTE FileId[16] */
        BYTE *b = buf;
        if (size < 24) { SetLastError(ERROR_BAD_LENGTH); return FALSE; }
        if (!GetFileInformationByHandle(h, &bhi)) return FALSE;
        vx_memset(b, 0, 24);
        *(ULONGLONG *)b = bhi.dwVolumeSerialNumber;
        *(DWORD *)(b + 8) = bhi.nFileIndexLow;
        *(DWORD *)(b + 12) = bhi.nFileIndexHigh;
        return TRUE;
    }
    case 16: /* FileStorageInfo: 7 ULONGs */
        if (size < 28) { SetLastError(ERROR_BAD_LENGTH); return FALSE; }
        return storage_info(h, buf);
    case 17: { /* FileAlignmentInfo = ntdll's FileAlignmentInformation (17) */
        IO_STATUS_BLOCK_ iosb;
        ULONG a;
        LONG st;
        if (size < 4) { SetLastError(ERROR_BAD_LENGTH); return FALSE; }
        if ((st = NtQueryInformationFile(h, &iosb, &a, sizeof(a), 17)) < 0) { SetLastError(RtlNtStatusToDosError(st)); return FALSE; }
        *(ULONG *)buf = a;
        return TRUE;
    }
    case 23: { /* FileCaseSensitiveInfo (Win10 1803): 1 ULONG Flags */
        BY_HANDLE_FILE_INFORMATION bhi;
        if (size < 4) { SetLastError(ERROR_BAD_LENGTH); return FALSE; }
        if (!GetFileInformationByHandle(h, &bhi)) return FALSE;
        *(ULONG *)buf = 0;
        return TRUE;
    }
    case 24: { /* FileNormalizedNameInfo: DWORD FileNameLength; WCHAR FileName[1] (volume-relative path) */
        WCHAR tmp[MAX_PATH + 8], *dyn = NULL, *use = tmp;
        DWORD cap = MAX_PATH + 8;
        DWORD n = GetFinalPathNameByHandleW(h, use, cap, VOLUME_NAME_NONE);
        if (!n) return FALSE;
        while (n >= cap) {                               /* (again if it was renamed to a longer one meanwhile) */
            if (dyn) HeapFree(GetProcessHeap(), 0, dyn);
            cap = n + 1;
            if (!(dyn = HeapAlloc(GetProcessHeap(), 0, (SIZE_T)cap * sizeof(WCHAR)))) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return FALSE; }
            use = dyn;
            n = GetFinalPathNameByHandleW(h, use, cap, VOLUME_NAME_NONE);
            if (!n) { DWORD e2 = GetLastError(); HeapFree(GetProcessHeap(), 0, dyn); SetLastError(e2); return FALSE; }
        }
        if (size < 4 + n * sizeof(WCHAR)) {
            if (dyn) HeapFree(GetProcessHeap(), 0, dyn);
            SetLastError(ERROR_MORE_DATA);
            return FALSE;
        }
        *(DWORD *)buf = n * sizeof(WCHAR);
        vx_memcpy((BYTE *)buf + 4, use, n * sizeof(WCHAR));
        if (dyn) HeapFree(GetProcessHeap(), 0, dyn);
        return TRUE;
    }
    }
    SetLastError(err);
    return FALSE;
}

/* SetFileInformationByHandle: translate Win10 FileDispositionInfoEx (21) and
 * FileRenameInfoEx (22) down to Vista FileDispositionInfo (4) / FileRenameInfo (3). */
VX_EXPORT BOOL WINAPI vx_SetFileInformationByHandle(HANDLE h, FILE_INFO_BY_HANDLE_CLASS cls, LPVOID buf, DWORD size)
{
    DWORD err;
    if (SetFileInformationByHandle(h, cls, buf, size)) return TRUE;
    err = GetLastError();
    if (err != ERROR_INVALID_PARAMETER && err != ERROR_INVALID_FUNCTION && err != ERROR_NOT_SUPPORTED) {
        SetLastError(err);
        return FALSE;
    }
    if ((int)cls == 21 /* FileDispositionInfoEx */) {
        DWORD fl;
        FILE_DISPOSITION_INFO fdi;
        BY_HANDLE_FILE_INFORMATION bhi;
        BOOL cleared_ro = FALSE, ok;
        if (!buf || size < sizeof(DWORD)) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
        fl = *(const DWORD *)buf;
        /* FILE_DISPOSITION_FLAG_POSIX_SEMANTICS (2): the name should go when this
         * handle is closed, even while others have the file open. Here it goes
         * with the last of them. The file is deleted either way, and a program
         * that is refused does exactly this instead (Rust, the C++ library). */
        if ((fl & 0x10 /* FILE_DISPOSITION_FLAG_IGNORE_READONLY_ATTRIBUTE */) && (fl & 0x1)) {
            if (GetFileInformationByHandle(h, &bhi) && (bhi.dwFileAttributes & FILE_ATTRIBUTE_READONLY)) {
                FILE_BASIC_INFO bi;
                vx_memset(&bi, 0, sizeof(bi));
                bi.FileAttributes = (bhi.dwFileAttributes & ~FILE_ATTRIBUTE_READONLY) ? (bhi.dwFileAttributes & ~FILE_ATTRIBUTE_READONLY) : FILE_ATTRIBUTE_NORMAL;
                cleared_ro = SetFileInformationByHandle(h, FileBasicInfo, &bi, sizeof(bi));
            }
        }
        fdi.DeleteFile = (fl & 0x1 /* FILE_DISPOSITION_FLAG_DELETE */) ? TRUE : FALSE;
        ok = SetFileInformationByHandle(h, FileDispositionInfo, &fdi, sizeof(fdi));
        if (!ok && cleared_ro) {
            DWORD e2 = GetLastError();
            FILE_BASIC_INFO bi;
            vx_memset(&bi, 0, sizeof(bi));
            bi.FileAttributes = bhi.dwFileAttributes;
            SetFileInformationByHandle(h, FileBasicInfo, &bi, sizeof(bi));
            SetLastError(e2);
        }
        return ok;
    }
    if ((int)cls == 22 /* FileRenameInfoEx */) {
        typedef struct { DWORD Flags; HANDLE RootDirectory; DWORD FileNameLength; WCHAR FileName[1]; } VX_RENAME_EX;
        const VX_RENAME_EX *rx = buf;
        FILE_RENAME_INFO *ri;
        BOOL ok;
        DWORD e2;
        if (!buf || size < sizeof(FILE_RENAME_INFO)) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
        ri = HeapAlloc(GetProcessHeap(), 0, size);
        if (!ri) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return FALSE; }
        vx_memcpy(ri, buf, size);
        vx_memset(&ri->ReplaceIfExists, 0, sizeof(DWORD));
        ri->ReplaceIfExists = (rx->Flags & 1 /* FILE_RENAME_FLAG_REPLACE_IF_EXISTS */) ? TRUE : FALSE;
        ok = SetFileInformationByHandle(h, FileRenameInfo, ri, size);
        e2 = GetLastError();
        HeapFree(GetProcessHeap(), 0, ri);
        SetLastError(e2);
        return ok;
    }
    SetLastError(err);
    return FALSE;
}



/* ---- SetFileCompletionNotificationModes ----------------------------------------
 * Vista refuses it (ERROR_ACCESS_DENIED) for a handle without write access;
 * later Windows does not (measured on \Device\Afd, tests/vm/afdtest.c). The
 * network part of Rust programs (mio, tokio) opens that driver with SYNCHRONIZE
 * only, so no connection was ever made: Discord's updater, "tcp connect error,
 * Access is denied".
 * FILE_SKIP_SET_EVENT_ON_HANDLE only saves work: without it "the event for the
 * file object" is set too (Microsoft Learn), so refused alone it counts as done.
 * FILE_SKIP_COMPLETION_PORT_ON_SUCCESS changes what the program receives, so
 * that refusal stays one. */
#if VX_OS < 601   /* Windows 7 and later: their .def forwards there */
#ifndef FILE_SKIP_SET_EVENT_ON_HANDLE
#define FILE_SKIP_SET_EVENT_ON_HANDLE 0x2
#endif
VX_EXPORT BOOL WINAPI vx_SetFileCompletionNotificationModes(HANDLE h, UCHAR flags)
{
    if (SetFileCompletionNotificationModes(h, flags)) return TRUE;
    if (flags != FILE_SKIP_SET_EVENT_ON_HANDLE || GetLastError() != ERROR_ACCESS_DENIED) return FALSE;
    VX_TRACE("SetFileCompletionNotificationModes: refused, not needed");
    return TRUE;
}
#endif

/* ---- GetFileInformationByName (Windows 11 22H2 / api-ms-win-core-file-l2-1-4) ---- */
typedef struct {
    LARGE_INTEGER FileId;
    LARGE_INTEGER CreationTime;
    LARGE_INTEGER LastAccessTime;
    LARGE_INTEGER LastWriteTime;
    LARGE_INTEGER ChangeTime;
    LARGE_INTEGER AllocationSize;
    LARGE_INTEGER EndOfFile;
    ULONG FileAttributes;
    ULONG ReparseTag;
    ULONG NumberOfLinks;
    ACCESS_MASK EffectiveAccess;
} VX_FILE_STAT_INFO;

typedef struct {
    VX_FILE_STAT_INFO Base;
    ULONG LxFlags, LxUid, LxGid, LxMode, LxDeviceIdMajor, LxDeviceIdMinor;
} VX_FILE_STAT_LX_INFO;

typedef struct {
    LARGE_INTEGER FileId;
    LARGE_INTEGER CreationTime;
    LARGE_INTEGER LastAccessTime;
    LARGE_INTEGER LastWriteTime;
    LARGE_INTEGER ChangeTime;
    LARGE_INTEGER AllocationSize;
    LARGE_INTEGER EndOfFile;
    ULONG FileAttributes;
    ULONG ReparseTag;
    ULONG NumberOfLinks;
    ULONG DeviceType;
    ULONG DeviceCharacteristics;
    ULONG Reserved;
    LARGE_INTEGER VolumeSerialNumber;
    BYTE FileId128[16];
} VX_FILE_STAT_BASIC_INFO;

/* What the caller may do with a file: Windows tells with the handle that
 * MAXIMUM_ALLOWED opens. A file that another program has open without sharing
 * gives none: then what the access list grants for the attributes (h). */
static ACCESS_MASK effective_access(const WCHAR *name, HANDLE h)
{
    struct { ULONG attrs; ACCESS_MASK access; ULONG more[12]; } oi;      /* PUBLIC_OBJECT_BASIC_INFORMATION */
    HANDLE m = CreateFileW(name, MAXIMUM_ALLOWED, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                           OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    LONG st = NtQueryObject(m != INVALID_HANDLE_VALUE ? m : h, 0 /* ObjectBasicInformation */, &oi, sizeof(oi), NULL);
    if (m != INVALID_HANDLE_VALUE) CloseHandle(m);
    return st >= 0 ? oi.access : FILE_READ_ATTRIBUTES;
}

VX_EXPORT BOOL WINAPI vx_GetFileInformationByName(PCWSTR name, int cls, PVOID buf, DWORD size)
{
    HANDLE h;
    FILE_BASIC_INFO bi;
    FILE_STANDARD_INFO si;
    BY_HANDLE_FILE_INFORMATION bhi;
    DWORD err;
    VX_TRACE("GetFileInformationByName");
    if (!name || !name[0] || !buf) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (cls == 2 /* FileCaseSensitiveByNameInfo */) {
        if (size < sizeof(ULONG)) { SetLastError(ERROR_BAD_LENGTH); return FALSE; }
        if (GetFileAttributesW(name) == INVALID_FILE_ATTRIBUTES) return FALSE;
        *(ULONG *)buf = 0;
        return TRUE;
    }
    if (cls != 0 && cls != 1 && cls != 3) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if ((cls == 0 && size < sizeof(VX_FILE_STAT_INFO)) ||
        (cls == 1 && size < sizeof(VX_FILE_STAT_LX_INFO)) ||
        (cls == 3 && size < sizeof(VX_FILE_STAT_BASIC_INFO))) {
        SetLastError(ERROR_BAD_LENGTH);         /* the kernel's STATUS_INFO_LENGTH_MISMATCH */
        return FALSE;
    }
    h = CreateFileW(name, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                    NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        h = CreateFileW(name, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                        NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
        if (h == INVALID_HANDLE_VALUE) return FALSE;
    }
    vx_memset(&bi, 0, sizeof(bi));
    vx_memset(&si, 0, sizeof(si));
    vx_memset(&bhi, 0, sizeof(bhi));
    if (!GetFileInformationByHandle(h, &bhi)) {
        err = GetLastError();
        CloseHandle(h);
        SetLastError(err);
        return FALSE;
    }
    GetFileInformationByHandleEx(h, FileBasicInfo, &bi, sizeof(bi));
    GetFileInformationByHandleEx(h, FileStandardInfo, &si, sizeof(si));
    {
        ULONG reparse_tag = 0;
        FILE_ATTRIBUTE_TAG_INFO ti;
        if ((bhi.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
            GetFileInformationByHandleEx(h, FileAttributeTagInfo, &ti, sizeof(ti))) reparse_tag = ti.ReparseTag;
        if (cls == 0 || cls == 1) {
            VX_FILE_STAT_INFO *out = (VX_FILE_STAT_INFO *)buf;
            vx_memset(buf, 0, cls == 1 ? sizeof(VX_FILE_STAT_LX_INFO) : sizeof(VX_FILE_STAT_INFO));
            out->FileId.LowPart = bhi.nFileIndexLow;
            out->FileId.HighPart = (LONG)bhi.nFileIndexHigh;
            out->CreationTime = bi.CreationTime.QuadPart ? bi.CreationTime : (LARGE_INTEGER){ .u = { bhi.ftCreationTime.dwLowDateTime, (LONG)bhi.ftCreationTime.dwHighDateTime } };
            out->LastAccessTime = bi.LastAccessTime.QuadPart ? bi.LastAccessTime : (LARGE_INTEGER){ .u = { bhi.ftLastAccessTime.dwLowDateTime, (LONG)bhi.ftLastAccessTime.dwHighDateTime } };
            out->LastWriteTime = bi.LastWriteTime.QuadPart ? bi.LastWriteTime : (LARGE_INTEGER){ .u = { bhi.ftLastWriteTime.dwLowDateTime, (LONG)bhi.ftLastWriteTime.dwHighDateTime } };
            out->ChangeTime = bi.ChangeTime.QuadPart ? bi.ChangeTime : out->LastWriteTime;
            out->AllocationSize = si.AllocationSize;
            out->EndOfFile.LowPart = bhi.nFileSizeLow;
            out->EndOfFile.HighPart = (LONG)bhi.nFileSizeHigh;
            out->FileAttributes = bhi.dwFileAttributes;
            out->ReparseTag = reparse_tag;
            out->NumberOfLinks = bhi.nNumberOfLinks ? bhi.nNumberOfLinks : 1;
            out->EffectiveAccess = effective_access(name, h);
        } else {
            VX_FILE_STAT_BASIC_INFO *out = (VX_FILE_STAT_BASIC_INFO *)buf;
            vx_memset(out, 0, sizeof(*out));
            out->FileId.LowPart = bhi.nFileIndexLow;
            out->FileId.HighPart = (LONG)bhi.nFileIndexHigh;
            out->CreationTime = bi.CreationTime.QuadPart ? bi.CreationTime : (LARGE_INTEGER){ .u = { bhi.ftCreationTime.dwLowDateTime, (LONG)bhi.ftCreationTime.dwHighDateTime } };
            out->LastAccessTime = bi.LastAccessTime.QuadPart ? bi.LastAccessTime : (LARGE_INTEGER){ .u = { bhi.ftLastAccessTime.dwLowDateTime, (LONG)bhi.ftLastAccessTime.dwHighDateTime } };
            out->LastWriteTime = bi.LastWriteTime.QuadPart ? bi.LastWriteTime : (LARGE_INTEGER){ .u = { bhi.ftLastWriteTime.dwLowDateTime, (LONG)bhi.ftLastWriteTime.dwHighDateTime } };
            out->ChangeTime = bi.ChangeTime.QuadPart ? bi.ChangeTime : out->LastWriteTime;
            out->AllocationSize = si.AllocationSize;
            out->EndOfFile.LowPart = bhi.nFileSizeLow;
            out->EndOfFile.HighPart = (LONG)bhi.nFileSizeHigh;
            out->FileAttributes = bhi.dwFileAttributes;
            out->ReparseTag = reparse_tag;
            out->NumberOfLinks = bhi.nNumberOfLinks ? bhi.nNumberOfLinks : 1;
            {   /* what kind of device: Python looks closer at anything but a disk */
                struct { ULONG type, characteristics; } dev;
                IO_STATUS_BLOCK_ io;
                if (NtQueryVolumeInformationFile(h, &io, &dev, sizeof(dev), 4 /* FileFsDeviceInformation */) >= 0) {
                    out->DeviceType = dev.type;
                    out->DeviceCharacteristics = dev.characteristics;
                }
            }
            out->VolumeSerialNumber.QuadPart = (LONGLONG)bhi.dwVolumeSerialNumber;
            vx_memcpy(out->FileId128, &out->FileId, sizeof(out->FileId));
        }
    }
    CloseHandle(h);
    return TRUE;
}

/* ---- GetDiskSpaceInformation (Windows 10 1803) ------------------------------
 * The space on a volume counted in allocation units, for all of it and for
 * the caller (quotas). Vista's GetDiskFreeSpace(Ex) has the same numbers in
 * clusters and bytes; storage pools and reserves do not exist here (0). */
/* n / d without the C runtime's 64-bit division (32-bit builds link none) */
static ULONGLONG div_units(ULONGLONG n, ULONGLONG d)
{
#ifdef _WIN64
    return n / d;
#else
    ULONGLONG q = 0, r = 0;
    int i;
    for (i = 63; i >= 0; i--) {
        r = (r << 1) | ((n >> i) & 1);
        if (r >= d) { r -= d; q |= 1ULL << i; }
    }
    return q;
#endif
}

VX_EXPORT HRESULT WINAPI vx_GetDiskSpaceInformationW(LPCWSTR root, DISK_SPACE_INFORMATION *info)
{
    DWORD spc, bps, freec, totalc;
    ULARGE_INTEGER callerfree, callertotal, totalfree;
    ULONGLONG unit;
    VX_TRACE("GetDiskSpaceInformationW");
    if (!info) return E_INVALIDARG;
    if (!GetDiskFreeSpaceW(root, &spc, &bps, &freec, &totalc) ||
        !GetDiskFreeSpaceExW(root, &callerfree, &callertotal, &totalfree))
        return HRESULT_FROM_WIN32(GetLastError());
    unit = (ULONGLONG)spc * bps;
    if (!unit) return E_FAIL;
    vx_memset(info, 0, sizeof(*info));
    info->CallerTotalAllocationUnits = div_units(callertotal.QuadPart, unit);
    info->CallerAvailableAllocationUnits = div_units(callerfree.QuadPart, unit);
    info->ActualTotalAllocationUnits = info->CallerTotalAllocationUnits;
    info->ActualAvailableAllocationUnits = div_units(totalfree.QuadPart, unit);
    if (info->ActualAvailableAllocationUnits > info->ActualTotalAllocationUnits)
        info->ActualAvailableAllocationUnits = info->ActualTotalAllocationUnits;
    info->UsedAllocationUnits = info->ActualTotalAllocationUnits - info->ActualAvailableAllocationUnits;
    info->SectorsPerAllocationUnit = spc;
    info->BytesPerSector = bps;
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_GetDiskSpaceInformationA(LPCSTR root, DISK_SPACE_INFORMATION *info)
{
    WCHAR *w = NULL;
    HRESULT hr;
    VX_TRACE("GetDiskSpaceInformationA");
    if (root) {
        UINT cp = AreFileApisANSI() ? CP_ACP : CP_OEMCP;
        int n = MultiByteToWideChar(cp, 0, root, -1, NULL, 0);
        if (n <= 0) return HRESULT_FROM_WIN32(GetLastError());
        if (!(w = HeapAlloc(GetProcessHeap(), 0, (SIZE_T)n * sizeof(WCHAR)))) return E_OUTOFMEMORY;
        MultiByteToWideChar(cp, 0, root, -1, w, n);
    }
    hr = vx_GetDiskSpaceInformationW(w, info);
    if (w) HeapFree(GetProcessHeap(), 0, w);
    return hr;
}

/* ---- ReadDirectoryChangesExW (Windows 10 1709) ------------------------------
 * The plain records (ReadDirectoryNotifyInformation) are ReadDirectoryChangesW's.
 * The extended ones carry each file's attributes, times, size and id, which
 * the file system here does not report with the change: refused, so the
 * program asks for the plain records (what it does on Windows before 1709). */
VX_EXPORT BOOL WINAPI vx_ReadDirectoryChangesExW(HANDLE dir, LPVOID buf, DWORD len, BOOL subtree, DWORD filter,
                                                LPDWORD returned, LPOVERLAPPED ov,
                                                LPOVERLAPPED_COMPLETION_ROUTINE done, int cls)
{
    VX_TRACE("ReadDirectoryChangesExW");
    if (cls == 1 /* ReadDirectoryNotifyInformation */)
        return ReadDirectoryChangesW(dir, buf, len, subtree, filter, returned, ov, done);
    SetLastError(cls == 2 /* ReadDirectoryNotifyExtendedInformation */ ? ERROR_NOT_SUPPORTED : ERROR_INVALID_PARAMETER);
    return FALSE;
}
