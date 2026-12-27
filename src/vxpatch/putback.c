/* putback.c - undo: a program is no longer registered, and files that earlier versions
 * of VistaExt changed are put back.
 *
 * Up to 1.4 VistaExt lowered the Windows version in a program's header, and in
 * "file mode" also rewrote its imports, with the original beside it as
 * <file>.vxorig and a list of them under HKLM\SOFTWARE\VistaExt\Patched. Now no
 * program's file is changed; what is left puts those back. */
#include "patch_int.h"

/* the PE file header (time stamp, number of sections...): VistaExt never
 * changes it, a new build of a program practically always does */
static BOOL same_file_header(const BYTE *a, const BYTE *b, DWORD size)
{
    pe pa, pb;
    return pe_open(&pa, (BYTE *)a, size) && pe_open(&pb, (BYTE *)b, size) && pa.nt == pb.nt &&
           !memcmp(a + pa.nt, b + pb.nt, 4 + sizeof(IMAGE_FILE_HEADER));
}

/* Is the file (d, size) the backup b itself, or b with VistaExt's changes?
 * Patching changes a few bytes only (DLL names, bound imports, checksum). A
 * program update changes the size, the file header or far more bytes: then b
 * is outdated. -1: b cannot be read now, so nothing is known. */
static int same_but_patched(const BYTE *d, DWORD size, const WCHAR *b)
{
    DWORD bsize, i, diff = 0;
    BYTE *o = read_file(b, &bsize);
    BOOL ok;
    if (!o) return -1;
    ok = bsize == size && same_file_header(d, o, size);
    /* 8 bytes at a time; only a differing block is counted byte by byte */
    for (i = 0; ok && i + 8 <= size; i += 8)
        if (*(const ULONGLONG *)(d + i) != *(const ULONGLONG *)(o + i)) {
            DWORD k;
            for (k = i; k < i + 8; k++) if (d[k] != o[k] && ++diff > 4096) ok = FALSE;
        }
    for (; ok && i < size; i++) if (d[i] != o[i] && ++diff > 4096) ok = FALSE;
    release_file(o);
    return ok;
}

void vxp_unlist_patched(const WCHAR *path)
{
    HKEY k;
    HANDLE imp = vxp_unimpersonate();
    if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_PATCHED, 0, KEY_SET_VALUE | VX_REG_VIEW, &k)) {
        RegDeleteValueW(k, path);
        RegCloseKey(k);
    }
    vxp_reimpersonate(imp);
}

/* A running program's file cannot be written. (Read-only files would also
 * refuse; they are made writable when restored, so they are not "in use".) */
static BOOL in_use(const WCHAR *path)
{
    DWORD a = GetFileAttributesW(path), err;
    HANDLE h;
    if (a == INVALID_FILE_ATTRIBUTES || (a & FILE_ATTRIBUTE_READONLY)) return FALSE;
    h = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (h != INVALID_HANDLE_VALUE) { CloseHandle(h); return FALSE; }
    err = GetLastError();
    return err == ERROR_SHARING_VIOLATION || err == ERROR_ACCESS_DENIED || err == ERROR_LOCK_VIOLATION;
}

/* the listed files that were changed on the disk. All or nothing: if any of
 * them is running, none is put back, so that VistaExt stays complete and
 * every patched program keeps working until the user has closed them all.
 * Returns how many are back; *failed: how many are not. */
static int restore_listed(vxp_log_fn fn, void *ctx, int *failed)
{
    logger lg = { fn, ctx };
    HKEY k;
    WCHAR name[MAX_PATH + 8], b[MAX_PATH + 8];
    DWORD n, idx;
    int r, count = 0, busy = 0;
    LONG err;
    *failed = 0;
    err = RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_PATCHED, 0, KEY_READ | KEY_SET_VALUE | VX_REG_VIEW, &k);
    if (err == ERROR_FILE_NOT_FOUND) return 0;              /* nothing was ever changed on the disk */
    if (err) {
        vxlog(&lg, L"The list of changed programs could not be opened (error %d). Run as administrator.", (int)err);
        *failed = 1;
        return 0;
    }
    for (idx = 0; ; idx++) {
        n = MAX_PATH + 8;
        if (RegEnumValueW(k, idx, name, &n, NULL, NULL, NULL, NULL)) break;
        backup_name(name, b);
        if (file_exists(b) && in_use(name)) {
            vxlog(&lg, L"%s: in use, close it first", name);
            busy++;
        }
    }
    if (busy) {
        RegCloseKey(k);
        *failed = busy;
        return 0;
    }
    for (idx = 0;;) {
        n = MAX_PATH + 8;
        if (RegEnumValueW(k, idx, name, &n, NULL, NULL, NULL, NULL)) break;
        if ((r = vxp_restore_file(name, fn, ctx)) < 0) {
            /* still patched (in use?): keep it listed for the next try */
            (*failed)++;
            idx++;
            continue;
        }
        if (r > 0) count++;
        /* restored, or nothing left to restore (restoring may have taken it
         * off the list already) */
        err = RegDeleteValueW(k, name);
        if (err && err != ERROR_FILE_NOT_FOUND) { (*failed)++; idx++; }
    }
    RegCloseKey(k);
    return count;
}

int vxp_restore_all(vxp_log_fn fn, void *ctx, int *failed)
{
    int bad, left = 0, count;
    vxp_arrivals_end();                                /* (their entries name vxrun, which goes too) */
    count = restore_listed(fn, ctx, &bad);
    /* programs redirected in memory: their Image File Execution Options name
     * vxload.dll, which the uninstaller deletes next */
    if (!bad) count += mem_unregister_under(NULL, FALSE, fn, ctx, &left);
    if (!bad && !left) vxp_sweep();
    if (failed) *failed = bad + left;
    return count;
}

void backup_name(const WCHAR *path, WCHAR *out)
{
    vx_wcscpyn(out, path, MAX_PATH + 8);
    vx_wcscatn(out, L".vxorig", MAX_PATH + 8);
}

/* Deletes the backup of <path>. The service does this with its own rights in
 * folders the user can change, so: only a file VistaExt itself made (the list
 * of changed programs, which only administrators can write), and only the file
 * at this very path. Whoever owns the folder could otherwise put a link in its
 * way that leads to any file of the PC. Everything goes through one handle, so
 * nothing can be exchanged between the look and the deletion. */
BOOL delete_backup(const WCHAR *path)
{
    static const WCHAR prefix[] = L"\\\\?\\";
    WCHAR b[MAX_PATH + 8], real[MAX_PATH + 16];
    BY_HANDLE_FILE_INFORMATION bi;
    FILE_DISPOSITION_INFO del = { TRUE };
    HKEY k;
    HANDLE h, imp = vxp_unimpersonate();
    DWORD n;
    BOOL listed = FALSE, ok;
    if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_PATCHED, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) {
        listed = !RegQueryValueExW(k, path, NULL, NULL, NULL, NULL);
        RegCloseKey(k);
    }
    vxp_reimpersonate(imp);
    if (!listed) return FALSE;
    backup_name(path, b);
    h = CreateFileW(b, DELETE | FILE_READ_ATTRIBUTES | FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                    OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (h == INVALID_HANDLE_VALUE) return FALSE;
    n = GetFinalPathNameByHandleW(h, real, MAX_PATH + 16, 0);
    ok = n && n < MAX_PATH + 16 && !vx_wcsnicmp(real, prefix, 4) && !vx_wcsicmp(real + 4, b) && GetFileInformationByHandle(h, &bi) &&
         !(bi.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT));
    if (ok && (bi.dwFileAttributes & FILE_ATTRIBUTE_READONLY)) {
        /* (a second name of the same file could be anyone's: its attributes stay) */
        FILE_BASIC_INFO fi = { 0 };
        fi.FileAttributes = FILE_ATTRIBUTE_NORMAL;
        ok = bi.nNumberOfLinks == 1 && SetFileInformationByHandle(h, FileBasicInfo, &fi, sizeof(fi));
    }
    ok = ok && SetFileInformationByHandle(h, FileDispositionInfo, &del, sizeof(del));
    CloseHandle(h);
    return ok;
}

/* can the file be written now: no program runs from it or has it open? */
static BOOL writable_now(const WCHAR *path)
{
    HANDLE h = CreateFileW(path, GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return FALSE;
    CloseHandle(h);
    return TRUE;
}

/* The backup takes the file's place. ReplaceFile keeps the file's permissions
 * (the backup has only what its folder gives); where it cannot be used, the
 * backup is moved over the file. A running program's file is left alone. */
static BOOL put_back(const WCHAR *path, const WCHAR *b)
{
    DWORD attr;
    if (!writable_now(path)) return FALSE;
    attr = unprotect(b);
    if (ReplaceFileW(path, b, NULL, REPLACEFILE_IGNORE_MERGE_ERRORS, NULL, NULL) ||
        MoveFileExW(b, path, MOVEFILE_REPLACE_EXISTING)) {
        if (attr) SetFileAttributesW(path, attr);       /* (read-only, as the original was) */
        return TRUE;
    }
    if (attr) {
        DWORD err = GetLastError();
        SetFileAttributesW(b, attr);
        SetLastError(err);
    }
    return FALSE;
}

int vxp_original_back(const WCHAR *path, vxp_log_fn fn, void *ctx)
{
    logger lg = { fn, ctx };
    WCHAR b[MAX_PATH + 8];
    DWORD size, attr, err;
    BYTE *d;
    backup_name(path, b);
    if (!file_exists(b)) { vxp_unlist_patched(path); return 0; }
    if (!file_exists(path)) {
        /* the program was removed: do not bring a file of it back */
        delete_backup(path);
        vxp_unlist_patched(path);
        return 0;
    }
    /* a running program is asked about every few seconds (vxauto): known
     * before both files are read, which can be hundreds of megabytes */
    attr = unprotect(path);
    if (!writable_now(path)) goto failed;
    if (!(d = read_file(path, &size))) goto failed;          /* (not known to be the one that was changed) */
    {
        int ours = same_but_patched(d, size, b);
        release_file(d);
        if (ours < 0) goto failed;                           /* (the only original: kept, and tried again) */
        if (!ours) {
            /* updated or reinstalled since it was patched: the backup is an
             * older version, so putting it back would downgrade the program */
            vxlog(&lg, L"%s: changed since VistaExt patched it (updated?), left as it is; old backup removed", path);
            if (attr) SetFileAttributesW(path, attr);
            delete_backup(path);
            vxp_unlist_patched(path);
            return 0;
        }
    }
    if (!put_back(path, b)) goto failed;
    vxlog(&lg, L"%s: original restored", path);
    vxp_unlist_patched(path);
    return 1;
failed:
    err = GetLastError();
    if (attr) SetFileAttributesW(path, attr);
    vxlog(&lg, L"%s: could not restore (error %d). Is the program running?", path, (int)err);
    SetLastError(err);
    return -1;
}

int vxp_restore_file(const WCHAR *path, vxp_log_fn fn, void *ctx)
{
    int left, undone = mem_unregister_under(path, FALSE, fn, ctx, &left), r;
    if (left) return -1;
    r = vxp_original_back(path, fn, ctx);
    return r ? r : undone > 0;
}

typedef struct { vxp_log_fn fn; void *ctx; int failed; } restjob;

static int restore_one(const WCHAR *path, void *arg)
{
    restjob *r = arg;
    WCHAR orig[MAX_PATH];
    SIZE_T n;
    if (!ends_with(path, L".vxorig")) return 0;
    vx_wcscpyn(orig, path, MAX_PATH);
    n = vx_wcslen(orig);
    if (n < 8) return 0;
    orig[n - 7] = 0;
    switch (vxp_restore_file(orig, r->fn, r->ctx)) {
    case 1: return 1;
    case -1: r->failed++; break;
    }
    return 0;
}

int vxp_restore_dir(const WCHAR *dir, vxp_log_fn fn, void *ctx, int *failed)
{
    restjob r = { fn, ctx, 0 };
    int left, n = walk(dir, restore_one, &r, 0);
    n += mem_unregister_under(dir, TRUE, fn, ctx, &left);
    if (failed) *failed = r.failed + left;
    return n;
}

