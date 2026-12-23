/* files */
#include "bp.h"

typedef struct { DWORD dwSize, dwFileAttributes, dwFileFlags, dwSecurityQosFlags; LPSECURITY_ATTRIBUTES sa; HANDLE tmpl; } cf2;
typedef struct { DWORD dwSize, dwCopyFlags; BOOL *pfCancel; PCOPYFILE2_PROGRESS_ROUTINE fn; PVOID ctx; } copy2;

static WCHAR *in_tmp(const WCHAR *name)
{
    static WCHAR b[4][MAX_PATH];
    static int n;
    WCHAR *p = b[n++ & 3];
    vx_wcscpyn(p, bp_tmp, MAX_PATH);
    vx_wcscatn(p, name, MAX_PATH);
    return p;
}

static BOOL put(const WCHAR *path, DWORD size)
{
    HANDLE h = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    static BYTE z[4096];
    DWORD n, k;
    if (h == INVALID_HANDLE_VALUE) return FALSE;
    for (; size; size -= k) { k = size < sizeof(z) ? size : sizeof(z); WriteFile(h, z, k, &n, NULL); }
    CloseHandle(h);
    return TRUE;
}

/* walks one folder with GetFileInformationByHandleEx and counts: files named
 * f<n>, all of them once, whatever the size of the buffer */
static BOOL (WINAPI *g_ex)(HANDLE, int, LPVOID, DWORD);
static void walk(const WCHAR *dir, int cls, int restart, DWORD size, DWORD nameoff, int count)
{
    static BYTE raw[0x8010];
    BYTE *buf = (BYTE *)(((ULONG_PTR)raw + 7) & ~(ULONG_PTR)7), *p;
    HANDLE h = CreateFileW(dir, FILE_LIST_DIRECTORY, 7, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    int pass, seen = 0, dots = 0, wrong = 0, calls = 0;
    static BYTE hit[256];
    EQ(h != INVALID_HANDLE_VALUE, TRUE);
    for (pass = 0; pass < 2; pass++) {          /* the second pass: the restart class begins anew */
        BOOL first = TRUE;
        seen = dots = wrong = 0;
        vx_memset(hit, 0, sizeof(hit));
        while (g_ex(h, first && pass ? restart : cls, buf, size)) {
            first = FALSE;
            if (++calls > 2000) break;
            for (p = buf;; p += *(DWORD *)p) {
                DWORD nl = *(DWORD *)(p + 60) / 2;
                WCHAR *n = (WCHAR *)(p + nameoff);
                if (*n == '.') dots++;
                else if (*n == 'f' && nl == 4) {
                    int k = (n[1] - '0') * 100 + (n[2] - '0') * 10 + n[3] - '0';
                    if (k < 0 || k >= count || hit[k]) wrong++;
                    else hit[k] = 1;
                    seen++;
                    if (*(LONGLONG *)(p + 40) != k || !(*(LONGLONG *)(p + 24))) wrong++;    /* size, write time */
                    if (cls == 19) {                        /* the id is the one the file itself has */
                        BY_HANDLE_FILE_INFORMATION bi;
                        WCHAR path[MAX_PATH];
                        HANDLE f;
                        vx_wcscpyn(path, dir, MAX_PATH);
                        wsprintfW(path + vx_wcslen(path), L"\\f%03d", k);
                        f = CreateFileW(path, 0, 7, NULL, OPEN_EXISTING, 0, NULL);
                        if (!GetFileInformationByHandle(f, &bi) || bi.nFileIndexLow != *(DWORD *)(p + 72) ||
                            bi.nFileIndexHigh != *(DWORD *)(p + 76) || *(DWORD *)(p + 68)) wrong++;
                        CloseHandle(f);
                    }
                } else wrong++;
                if (!*(DWORD *)p) break;
            }
        }
        EQ(GetLastError(), ERROR_NO_MORE_FILES);
        EQ(seen, count); OK(dots >= 1 && dots <= 2);     /* (Windows 7 to 8.1 leave one out when only one entry fits) */ EQ(wrong, 0);
    }
    CloseHandle(h);
}

static void t_dirs(void)
{
    FN(k32, GetFileInformationByHandleEx, BOOL, (HANDLE, int, LPVOID, DWORD));
    WCHAR dir[MAX_PATH], f[MAX_PATH];
    BYTE b[1024];
    HANDLE h;
    int i;
    if (!pGetFileInformationByHandleEx) return;
    g_ex = pGetFileInformationByHandleEx;
    vx_wcscpyn(dir, in_tmp(L"dir"), MAX_PATH);
    CreateDirectoryW(dir, NULL);
    for (i = 0; i < 100; i++) { wsprintfW(f, L"%s\\f%03d", dir, i); OK(put(f, i)); }
    if (bp_vx ? !bp_wine || bp_os() < 602 : bp_os() >= 602 && !bp_wine) {
        walk(dir, 14, 15, 0x8000, 68, 100);
        walk(dir, 14, 15, 1000, 68, 100);
        walk(dir, 14, 15, 80, 68, 100);              /* one entry fits */
        walk(dir, 19, 20, 0x8000, 88, 100);
        walk(dir, 19, 20, 5000, 88, 100);
        walk(dir, 19, 20, 200, 88, 100);
        h = CreateFileW(dir, FILE_LIST_DIRECTORY, 7, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
        FAILS(pGetFileInformationByHandleEx(h, 14, b, 8), ERROR_BAD_LENGTH);
        FAILS(pGetFileInformationByHandleEx(h, 19, b, 8), ERROR_BAD_LENGTH);
        CloseHandle(h);
        FAILS(pGetFileInformationByHandleEx(INVALID_HANDLE_VALUE, 14, b, sizeof(b)), ERROR_INVALID_HANDLE);
        wsprintfW(f, L"%s\\f001", dir);
        h = CreateFileW(f, GENERIC_READ, 7, NULL, OPEN_EXISTING, 0, NULL);
        FAILS(pGetFileInformationByHandleEx(h, 14, b, sizeof(b)), ERROR_INVALID_PARAMETER);   /* a file, not a folder */
        CloseHandle(h);
    }
    for (i = 0; i < 100; i++) { wsprintfW(f, L"%s\\f%03d", dir, i); DeleteFileW(f); }
    RemoveDirectoryW(dir);
}

static void t_create(void)
{
    FN(k32, CreateFile2, HANDLE, (LPCWSTR, DWORD, DWORD, DWORD, cf2 *));
    FN(k32, CreateFile3, HANDLE, (LPCWSTR, DWORD, DWORD, DWORD, cf2 *));
    WCHAR *f = in_tmp(L"cf2");
    cf2 p;
    HANDLE h;
    int i;
    for (i = 0; i < 2; i++) {
        CreateFile2_t_ fn = i ? (CreateFile2_t_)pCreateFile3 : pCreateFile2;
        if (!fn) continue;
        FAILS(fn(f, GENERIC_READ, 0, OPEN_EXISTING, NULL) != INVALID_HANDLE_VALUE, ERROR_FILE_NOT_FOUND);
        h = fn(f, GENERIC_WRITE, 0, CREATE_NEW, NULL);
        EQ(h != INVALID_HANDLE_VALUE, TRUE);
        CloseHandle(h);
        FAILS(fn(f, GENERIC_WRITE, 0, CREATE_NEW, NULL) != INVALID_HANDLE_VALUE, ERROR_FILE_EXISTS);
        vx_memset(&p, 0, sizeof(p));
        p.dwSize = sizeof(p);
        p.dwFileAttributes = FILE_ATTRIBUTE_HIDDEN;
        p.dwFileFlags = FILE_FLAG_DELETE_ON_CLOSE;
        h = fn(f, GENERIC_WRITE | DELETE, 0, CREATE_ALWAYS, &p);
        EQ(h != INVALID_HANDLE_VALUE, TRUE);
        EQ(GetFileAttributesW(f) != INVALID_FILE_ATTRIBUTES, TRUE);
        CloseHandle(h);
        EQ(GetFileAttributesW(f), INVALID_FILE_ATTRIBUTES);
        p.dwSize = 4;
        if (!bp_wine) FAILS(fn(f, GENERIC_WRITE, 0, CREATE_ALWAYS, &p) != INVALID_HANDLE_VALUE, ERROR_INVALID_PARAMETER);
        DeleteFileW(f);
    }
}

static int msgs[8], order_bad;
static ULONGLONG last_done;
static COPYFILE2_MESSAGE_ACTION answer;
static COPYFILE2_MESSAGE_ACTION CALLBACK progress(const COPYFILE2_MESSAGE *m, PVOID ctx)
{
    static int last;
    if (ctx != (PVOID)&msgs) order_bad++;
    if (m->Type > 0 && m->Type < 8) msgs[m->Type]++;
    if (m->Type == COPYFILE2_CALLBACK_CHUNK_FINISHED) {
        if (m->Info.ChunkFinished.uliTotalBytesTransferred.QuadPart < last_done) order_bad++;
        last_done = m->Info.ChunkFinished.uliTotalBytesTransferred.QuadPart;
        if (m->Info.ChunkFinished.uliTotalFileSize.QuadPart != 3000000) order_bad++;
        if (answer) return answer;
    }
    if (m->Type == COPYFILE2_CALLBACK_STREAM_FINISHED && m->Info.StreamFinished.uliTotalBytesTransferred.QuadPart != last_done) order_bad++;
    return COPYFILE2_PROGRESS_CONTINUE;
}

static void t_copy(void)
{
    FN(k32, CopyFile2, HRESULT, (PCWSTR, PCWSTR, copy2 *));
    WCHAR *a = in_tmp(L"copy-a"), *b = in_tmp(L"copy-b");
    WIN32_FILE_ATTRIBUTE_DATA d;
    BOOL cancel = FALSE;
    copy2 p;
    if (!pCopyFile2) return;
    vx_memset(&p, 0, sizeof(p));
    p.dwSize = sizeof(p); p.fn = progress; p.ctx = &msgs; p.pfCancel = &cancel;
    OK(put(a, 3000000));
    EQ(pCopyFile2(in_tmp(L"none"), b, NULL), HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND));
    EQ(pCopyFile2(a, b, NULL), S_OK);
    p.dwCopyFlags = COPY_FILE_FAIL_IF_EXISTS;
    EQ(pCopyFile2(a, b, &p), HRESULT_FROM_WIN32(ERROR_FILE_EXISTS));
    p.dwCopyFlags = 0;
    if (bp_wine) goto done;                 /* its copying calls no progress routine */
    vx_memset(msgs, 0, sizeof(msgs));
    EQ(pCopyFile2(a, b, &p), S_OK);
    EQ(msgs[COPYFILE2_CALLBACK_STREAM_STARTED], 1);
    EQ(msgs[COPYFILE2_CALLBACK_STREAM_FINISHED], 1);
    EQ(msgs[COPYFILE2_CALLBACK_CHUNK_FINISHED] > 0, TRUE);
    EQ(msgs[COPYFILE2_CALLBACK_CHUNK_STARTED], msgs[COPYFILE2_CALLBACK_CHUNK_FINISHED]);
    EQ(last_done, 3000000);
    EQ(order_bad, 0);
    OK(GetFileAttributesExW(b, GetFileExInfoStandard, &d));
    EQ(d.nFileSizeLow, 3000000);
    last_done = 0;
    answer = COPYFILE2_PROGRESS_CANCEL;
    EQ(pCopyFile2(a, b, &p), HRESULT_FROM_WIN32(ERROR_REQUEST_ABORTED));
    EQ(GetFileAttributesW(b), INVALID_FILE_ATTRIBUTES);              /* cancelled: taken away again */
    last_done = 0;
    EQ(cancel, TRUE);                                                /* CopyFile2 sets it itself */
    cancel = FALSE;
    answer = COPYFILE2_PROGRESS_QUIET;
    vx_memset(msgs, 0, sizeof(msgs));
    EQ(pCopyFile2(a, b, &p), S_OK);
    EQ(msgs[COPYFILE2_CALLBACK_CHUNK_FINISHED], 1);
    last_done = 0;
    answer = COPYFILE2_PROGRESS_PAUSE;
    p.dwCopyFlags = COPY_FILE_RESTARTABLE;
    EQ(pCopyFile2(a, b, &p), HRESULT_FROM_WIN32(ERROR_REQUEST_PAUSED));
    INFO(L"  info    after a pause: cancel %d\r\n", cancel);
    cancel = FALSE;
    answer = 0;
    p.dwSize = 4;
    EQ(pCopyFile2(a, b, &p), E_INVALIDARG);
done:
    DeleteFileW(a); DeleteFileW(b);
}

typedef struct { LARGE_INTEGER id, t[4], alloc, eof; ULONG attr, tag, links, access; } stat_info;
typedef struct { LARGE_INTEGER id, t[4], alloc, eof; ULONG attr, tag, links, devtype, devchar, res; LARGE_INTEGER vol; BYTE id128[16]; } stat_basic;

static void t_byname(void)
{
    FN(k32, GetFileInformationByName, BOOL, (PCWSTR, int, PVOID, ULONG));
    WCHAR *f = in_tmp(L"byname");
    BY_HANDLE_FILE_INFORMATION bi;
    stat_info s;
    stat_basic b;
    HANDLE h;
    if (!pGetFileInformationByName) return;
    OK(put(f, 12345));
    h = CreateFileW(f, 0, 7, NULL, OPEN_EXISTING, 0, NULL);
    OK(GetFileInformationByHandle(h, &bi));
    CloseHandle(h);
    OK(pGetFileInformationByName(f, 0, &s, sizeof(s)));
    EQ(s.eof.QuadPart, 12345); EQ(s.id.LowPart, bi.nFileIndexLow); EQ(s.links, 1); EQ(s.tag, 0);
    EQ(s.attr, bi.dwFileAttributes);
    EQ(s.access & FILE_WRITE_DATA, FILE_WRITE_DATA);
    EQ(s.access & (DELETE | READ_CONTROL), DELETE | READ_CONTROL);
    OK(pGetFileInformationByName(f, 3, &b, sizeof(b)));
    EQ(b.eof.QuadPart, 12345); OK(b.devtype == 7 /* FILE_DEVICE_DISK */ || bp_wine);
    EQ(b.vol.LowPart, bi.dwVolumeSerialNumber); EQ(*(DWORD *)b.id128, bi.nFileIndexLow);
    /* a read-only file: writing is not among what the caller may do. (The
     * attribute, not the access list: MAXIMUM_ALLOWED looks at the list only,
     * as Windows' own does) */
    FAILS(pGetFileInformationByName(in_tmp(L"none"), 0, &s, sizeof(s)), ERROR_FILE_NOT_FOUND);
    FAILS(pGetFileInformationByName(f, 0, &s, 8), ERROR_BAD_LENGTH);
    FAILS(pGetFileInformationByName(f, 77, &s, sizeof(s)), ERROR_INVALID_PARAMETER);
    /* another handle that shares nothing does not matter: only attributes are read */
    h = CreateFileW(f, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    OK(pGetFileInformationByName(f, 0, &s, sizeof(s)));
    EQ(s.eof.QuadPart, 12345);
    CloseHandle(h);
    DeleteFileW(f);
}

static void t_delete_ex(void)
{
    FN(k32, SetFileInformationByHandle, BOOL, (HANDLE, int, LPVOID, DWORD));
    WCHAR *f = in_tmp(L"dispo");
    DWORD fl;
    HANDLE h;
    if (!pSetFileInformationByHandle || !bp_vx) return;       /* Windows 10 1607 */
    OK(put(f, 1));
    SetFileAttributesW(f, FILE_ATTRIBUTE_READONLY);
    h = CreateFileW(f, DELETE | FILE_WRITE_ATTRIBUTES | FILE_READ_ATTRIBUTES, 7, NULL, OPEN_EXISTING, 0, NULL);
    fl = 1;
    FAILS(pSetFileInformationByHandle(h, 21, &fl, 4), ERROR_ACCESS_DENIED);
    EQ(GetFileAttributesW(f) & FILE_ATTRIBUTE_READONLY, FILE_ATTRIBUTE_READONLY);
    fl = 1 | 0x10;
    OK(pSetFileInformationByHandle(h, 21, &fl, 4));
    CloseHandle(h);
    EQ(GetFileAttributesW(f), INVALID_FILE_ATTRIBUTES);
    FAILS(pSetFileInformationByHandle(INVALID_HANDLE_VALUE, 21, &fl, 4), ERROR_INVALID_HANDLE);
}

void t_file(void)
{
    t_dirs();
    t_create();
    t_copy();
    t_byname();
    t_delete_ex();
}
