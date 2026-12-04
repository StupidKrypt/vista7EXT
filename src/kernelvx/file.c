/* kernelvx - files. */
#include "kernelvx_int.h"

/* ---- files ----------------------------------------------------------------- */
typedef struct {
    DWORD dwSize, dwFileAttributes, dwFileFlags, dwSecurityQosFlags;
    LPSECURITY_ATTRIBUTES lpSecurityAttributes;
    HANDLE hTemplateFile;
} VX_CREATEFILE2_EXTENDED_PARAMETERS;

VX_EXPORT HANDLE WINAPI vx_CreateFile2(LPCWSTR name, DWORD access, DWORD share, DWORD disp,
        VX_CREATEFILE2_EXTENDED_PARAMETERS *p)
{
    VX_TRACE("CreateFile2");
    if (!p) return CreateFileW(name, access, share, NULL, disp, FILE_ATTRIBUTE_NORMAL, NULL);
    return CreateFileW(name, access, share, p->lpSecurityAttributes, disp,
                       p->dwFileAttributes | p->dwFileFlags | p->dwSecurityQosFlags, p->hTemplateFile);
}

typedef struct {
    DWORD dwSize, dwCopyFlags;
    BOOL *pfCancel;
    PVOID pProgressRoutine, pvCallbackContext;
} VX_COPYFILE2_EXTENDED_PARAMETERS;

/* CopyFile2's progress routine through CopyFileEx's (Vista): "stream
 * started" and "chunk finished" are passed on (the routine can cancel or
 * stop the copy, as with CopyFile2); the other messages (stream and copy
 * finished, errors) Vista's callback does not report. The answers have the
 * same values (CONTINUE 0, CANCEL 1, STOP 2, QUIET 3); PAUSE (4) stops. */
typedef struct { PCOPYFILE2_PROGRESS_ROUTINE fn; PVOID ctx; } copy2_ctx;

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
    } else {
        m.Type = COPYFILE2_CALLBACK_CHUNK_FINISHED;
        m.Info.ChunkFinished.dwStreamNumber = stream;
        m.Info.ChunkFinished.hSourceFile = from;
        m.Info.ChunkFinished.hDestinationFile = to;
        m.Info.ChunkFinished.uliStreamSize.QuadPart = (ULONGLONG)ssize.QuadPart;
        m.Info.ChunkFinished.uliStreamBytesTransferred.QuadPart = (ULONGLONG)sdone.QuadPart;
        m.Info.ChunkFinished.uliTotalFileSize.QuadPart = (ULONGLONG)total.QuadPart;
        m.Info.ChunkFinished.uliTotalBytesTransferred.QuadPart = (ULONGLONG)done.QuadPart;
    }
    a = c->fn(&m, c->ctx);
    return a == COPYFILE2_PROGRESS_PAUSE ? PROGRESS_STOP : (DWORD)a;
}

VX_EXPORT HRESULT WINAPI vx_CopyFile2(PCWSTR src, PCWSTR dst, VX_COPYFILE2_EXTENDED_PARAMETERS *p)
{
    VX_TRACE("CopyFile2");
    DWORD flags = p ? p->dwCopyFlags & (COPY_FILE_FAIL_IF_EXISTS | COPY_FILE_RESTARTABLE |
                  COPY_FILE_OPEN_SOURCE_FOR_WRITE | COPY_FILE_ALLOW_DECRYPTED_DESTINATION |
                  COPY_FILE_COPY_SYMLINK | COPY_FILE_NO_BUFFERING) : 0;
    copy2_ctx c;
    if (p && p->pProgressRoutine) {
        c.fn = (PCOPYFILE2_PROGRESS_ROUTINE)p->pProgressRoutine;
        c.ctx = p->pvCallbackContext;
    }
    if (CopyFileExW(src, dst, p && p->pProgressRoutine ? copy2_progress : NULL, p && p->pProgressRoutine ? &c : NULL,
                    p ? p->pfCancel : NULL, flags))
        return S_OK;
    return HRESULT_FROM_WIN32(GetLastError());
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
ULONG WINAPI RtlNtStatusToDosError(LONG);

static BOOL storage_info(HANDLE h, ULONG *u)
{
    struct { LARGE_INTEGER total, avail; ULONG spc, bps; } fs;     /* FILE_FS_SIZE_INFORMATION */
    struct { DWORD ver, size, cacheline, cacheoff, logical, physical, secoff; } ad;   /* STORAGE_ACCESS_ALIGNMENT_DESCRIPTOR */
    struct { DWORD prop, type; BYTE extra[4]; } q = { 6 /* StorageAccessAlignmentProperty */, 0 /* standard query */ };
    IO_STATUS_BLOCK_ iosb;
    WCHAR path[MAX_PATH + 8];
    ULONG logical, physical, secoff = 0xFFFFFFFF;
    DWORD got, n, i;
    LONG st;
    HANDLE vol;
    if ((st = NtQueryVolumeInformationFile(h, &iosb, &fs, sizeof(fs), 3 /* FileFsSizeInformation */)) < 0) {
        SetLastError(RtlNtStatusToDosError(st));
        return FALSE;
    }
    logical = physical = fs.bps;
    /* "\\?\Volume{...}\dir\file" -> "\\?\Volume{...}": the volume, opened
     * with no access rights (enough for this query) */
    n = GetFinalPathNameByHandleW(h, path, MAX_PATH, 1 /* VOLUME_NAME_GUID */);
    if (n && n < MAX_PATH && !vx_wcsnicmp(path, L"\\\\?\\Volume{", 11)) {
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
    u[0] = logical;                       /* LogicalBytesPerSector */
    u[1] = physical;                      /* PhysicalBytesPerSectorForAtomicity */
    u[2] = physical;                      /* PhysicalBytesPerSectorForPerformance */
    u[3] = physical;                      /* FileSystemEffectivePhysicalBytesPerSectorForAtomicity */
    u[4] = secoff == 0 ? 1 : 0;           /* Flags: STORAGE_INFO_FLAGS_ALIGNED_DEVICE */
    u[5] = secoff;                        /* ByteOffsetForSectorAlignment */
    u[6] = 0xFFFFFFFF;                    /* ByteOffsetForPartitionAlignment: unknown */
    return TRUE;
}

/* GetFileInformationByHandleEx: Vista knows classes up to 11. Windows 8 added
 * FileIdInfo (18), FileStorageInfo (16) and FileAlignmentInfo (17), which
 * Rust, Python and Chromium use. */
VX_EXPORT BOOL WINAPI vx_GetFileInformationByHandleEx(HANDLE h, FILE_INFO_BY_HANDLE_CLASS cls, LPVOID buf, DWORD size)
{
    BY_HANDLE_FILE_INFORMATION bhi;
    DWORD err;
    if (GetFileInformationByHandleEx(h, cls, buf, size)) return TRUE;
    err = GetLastError();
    if (err != ERROR_INVALID_PARAMETER && err != ERROR_NOT_SUPPORTED && err != ERROR_INVALID_FUNCTION &&
        err != ERROR_CALL_NOT_IMPLEMENTED) return FALSE;
    switch ((int)cls) {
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
    case 17: { /* FileAlignmentInfo = ntdll's FileAlignmentInformation (17), which every NT has */
        IO_STATUS_BLOCK_ iosb;
        ULONG a;
        LONG st;
        if (size < 4) { SetLastError(ERROR_BAD_LENGTH); return FALSE; }
        if ((st = NtQueryInformationFile(h, &iosb, &a, sizeof(a), 17)) < 0) { SetLastError(RtlNtStatusToDosError(st)); return FALSE; }
        *(ULONG *)buf = a;
        return TRUE;
    }
    }
    SetLastError(err);
    return FALSE;
}

#if VX_OS < 601
/* FindFirstFileEx: FindExInfoBasic (no short names) and
 * FIND_FIRST_EX_LARGE_FETCH came with Windows 7 (documented at
 * FINDEX_INFO_LEVELS and FindFirstFileExW); Vista refuses the call with
 * ERROR_INVALID_PARAMETER, measured. Every program written in Rust lists
 * folders with FindExInfoBasic and has no fallback: Discord's media module
 * stopped the whole program. Both only save time, so the plain form answers;
 * the short name is cleared, as Windows 7 leaves it. */
VX_EXPORT HANDLE WINAPI vx_FindFirstFileExW(LPCWSTR name, FINDEX_INFO_LEVELS level, LPVOID data, FINDEX_SEARCH_OPS op,
                                            LPVOID filter, DWORD flags)
{
    HANDLE h = FindFirstFileExW(name, level == FindExInfoBasic ? FindExInfoStandard : level, data, op, filter,
                                flags & ~FIND_FIRST_EX_LARGE_FETCH);
    if (h != INVALID_HANDLE_VALUE && level == FindExInfoBasic) ((WIN32_FIND_DATAW *)data)->cAlternateFileName[0] = 0;
    return h;
}

VX_EXPORT HANDLE WINAPI vx_FindFirstFileExA(LPCSTR name, FINDEX_INFO_LEVELS level, LPVOID data, FINDEX_SEARCH_OPS op,
                                            LPVOID filter, DWORD flags)
{
    HANDLE h = FindFirstFileExA(name, level == FindExInfoBasic ? FindExInfoStandard : level, data, op, filter,
                                flags & ~FIND_FIRST_EX_LARGE_FETCH);
    if (h != INVALID_HANDLE_VALUE && level == FindExInfoBasic) ((WIN32_FIND_DATAA *)data)->cAlternateFileName[0] = 0;
    return h;
}
#endif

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
