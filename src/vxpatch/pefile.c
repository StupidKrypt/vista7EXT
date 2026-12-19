/* pefile.c - reading (and, for msifix, writing) program files, and small helpers. */
#include "patch_int.h"
#include "../common/windir.h"

void vxlog(logger *l, const WCHAR *fmt, ...)
{
    WCHAR buf[1100];
    va_list ap;
    if (!l->fn) return;
    va_start(ap, fmt);
    wvsprintfW(buf, fmt, ap);
    va_end(ap);
    l->fn(l->ctx, buf);
}

int scmp(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}

void *xalloc(SIZE_T n) { return HeapAlloc(GetProcessHeap(), 0, n); }
void xfree(void *p) { if (p) HeapFree(GetProcessHeap(), 0, p); }

static BOOL fixed_disk(const WCHAR *path)
{
    WCHAR root[4];
    if (!path[0] || path[1] != ':' || path[2] != '\\') return FALSE;
    root[0] = path[0]; root[1] = ':'; root[2] = '\\'; root[3] = 0;
    return GetDriveTypeW(root) == DRIVE_FIXED;
}

/* A file's contents to look at. On a fixed local disk the file is mapped,
 * not read: only the pages that are looked at come from the disk - for the
 * imports of a 200 MB program, a few KB instead of 200 MB of memory and disk
 * time. The view is copy-on-write, so the patch code may change the bytes in
 * memory (the file is not changed). Elsewhere (USB stick, network share) the
 * file is read whole: a mapped file that disappears would crash the reader.
 * Release with release_file(). */
BYTE *read_file(const WCHAR *path, DWORD *size)
{
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL), m;
    DWORD hi, got;
    BYTE *buf;
    if (h == INVALID_HANDLE_VALUE) return NULL;
    *size = GetFileSize(h, &hi);
    if (hi || *size < 0x200 || *size > 0x40000000) { CloseHandle(h); return NULL; }
    if (fixed_disk(path) && (m = CreateFileMappingW(h, NULL, PAGE_WRITECOPY, 0, 0, NULL))) {
        buf = MapViewOfFile(m, FILE_MAP_COPY, 0, 0, 0);
        CloseHandle(m);
        if (buf) { CloseHandle(h); return buf; }
    }
    if (!(buf = xalloc(*size))) { CloseHandle(h); return NULL; }
    if (!ReadFile(h, buf, *size, &got, NULL) || got != *size) { xfree(buf); CloseHandle(h); return NULL; }
    CloseHandle(h);
    return buf;
}

void release_file(BYTE *d)
{
    MEMORY_BASIC_INFORMATION mbi;
    if (!d) return;
    if (VirtualQuery(d, &mbi, sizeof(mbi)) && mbi.Type == MEM_MAPPED) UnmapViewOfFile(d);
    else xfree(d);
}

/* the patched bytes, to be written over the file: they must not stay a view
 * of the file itself while it is written (it could not be opened for writing) */
BYTE *own_copy(BYTE *d, DWORD size)
{
    BYTE *c = xalloc(size);
    if (c) vx_memcpy(c, d, size);
    release_file(d);                    /* also without a copy: the caller then has nothing to free */
    return c;
}

BOOL file_exists(const WCHAR *p)
{
    DWORD a = GetFileAttributesW(p);
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

BOOL pe_open(pe *p, BYTE *d, DWORD size)
{
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)d;
    IMAGE_FILE_HEADER *fh;
    WORD magic;
    DWORD opt;
    vx_memset(p, 0, sizeof(*p));
    if (size < sizeof(*dos) || dos->e_magic != IMAGE_DOS_SIGNATURE) return FALSE;
    if (dos->e_lfanew < 0 || (DWORD)dos->e_lfanew + 0x108 > size || *(DWORD *)(d + dos->e_lfanew) != IMAGE_NT_SIGNATURE) return FALSE;
    p->d = d; p->size = size; p->nt = dos->e_lfanew;
    fh = (IMAGE_FILE_HEADER *)(d + p->nt + 4);
    opt = p->nt + 4 + sizeof(*fh);
    p->opt = opt;
    magic = *(WORD *)(d + opt);
    if (magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC) {
        IMAGE_OPTIONAL_HEADER64 *o = (void *)(d + opt);
        p->is64 = TRUE; p->base = o->ImageBase; p->dir = o->DataDirectory; p->ndir = o->NumberOfRvaAndSizes;
        p->checksum_off = opt + 64;
    } else if (magic == IMAGE_NT_OPTIONAL_HDR32_MAGIC) {
        IMAGE_OPTIONAL_HEADER32 *o = (void *)(d + opt);
        p->base = o->ImageBase; p->dir = o->DataDirectory; p->ndir = o->NumberOfRvaAndSizes;
        p->checksum_off = opt + 64;
    } else return FALSE;
    if (p->ndir > 16) p->ndir = 16;
    p->nsec = fh->NumberOfSections;
    p->sec = (IMAGE_SECTION_HEADER *)(d + opt + fh->SizeOfOptionalHeader);
    if ((BYTE *)(p->sec + p->nsec) > d + size) return FALSE;
    return TRUE;
}

/* file offset for an RVA, or 0 if outside the file */
DWORD rva2off(pe *p, DWORD rva)
{
    WORD i;
    for (i = 0; i < p->nsec; i++) {
        IMAGE_SECTION_HEADER *s = &p->sec[i];
        DWORD vs = s->Misc.VirtualSize ? s->Misc.VirtualSize : s->SizeOfRawData;
        if (rva >= s->VirtualAddress && rva < s->VirtualAddress + vs) {
            DWORD off = rva - s->VirtualAddress;
            if (off >= s->SizeOfRawData) return 0;
            off += s->PointerToRawData;
            return off < p->size ? off : 0;
        }
    }
    return rva < p->size && rva < 0x1000 ? rva : 0;
}

const char *pe_str(pe *p, DWORD rva)
{
    DWORD o = rva2off(p, rva), i;
    if (!o) return NULL;
    for (i = o; i < p->size; i++) if (!p->d[i]) return (const char *)p->d + o;
    return NULL;
}

void join(WCHAR *out, const WCHAR *dir, const char *name)
{
    SIZE_T n;
    vx_wcscpyn(out, dir, MAX_PATH);
    vx_wcscatn(out, L"\\", MAX_PATH);
    n = vx_wcslen(out);
    while (*name && n + 1 < MAX_PATH) out[n++] = (unsigned char)*name++;
    out[n] = 0;
}

static char pf_low(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c; }

BOOL starts_i(const char *s, const char *pre)
{
    while (*pre) {
        if (!*s || pf_low(*s) != pf_low(*pre)) return FALSE;
        s++; pre++;
    }
    return TRUE;
}

/* the 16-bit ones'-complement sum folded from a plain sum (the end-around
 * carries added back: the same as folding after every word) */
static DWORD fold16(ULONGLONG sum)
{
    while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16);
    return (DWORD)sum;
}

/* PE checksum (as computed by imagehlp!CheckSumMappedFile): every 16-bit
 * word but the checksum's own two, summed with end-around carry, plus the
 * size. Summed 32 bits at a time (two words per step) and folded once. */
DWORD pe_checksum(BYTE *d, DWORD size, DWORD csoff)
{
    ULONGLONG sum = 0;
    DWORD i;
    for (i = 0; i + 3 < size; i += 4) {
        DWORD x = *(DWORD *)(d + i);
        sum += (x & 0xFFFF) + (x >> 16);
    }
    if (i + 1 < size) { sum += *(WORD *)(d + i); i += 2; }
    if (i < size) sum += d[i];
    if (csoff + 3 < size) sum -= *(WORD *)(d + csoff) + (ULONGLONG)*(WORD *)(d + csoff + 2);
    return fold16(sum) + size;
}

/* Read-only files (programs copied from a CD, some installers) are made
 * writable for the moment and get the attribute back afterwards. */
DWORD unprotect(const WCHAR *path)
{
    DWORD a = GetFileAttributesW(path);
    if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_READONLY)) {
        SetFileAttributesW(path, a & ~FILE_ATTRIBUTE_READONLY);
        return a;
    }
    return 0;
}

/* The new bytes replace the file all at once, never in place: they are written
 * to a new file next to it, flushed to the disk, and swapped in with
 * ReplaceFile, which keeps the original's attributes and security - the way
 * Microsoft recommends for updating a file without a half-written state
 * ("Alternatives to using Transactional NTFS"). */
#ifndef ERROR_UNABLE_TO_MOVE_REPLACEMENT_2
#define ERROR_UNABLE_TO_MOVE_REPLACEMENT_2 1177L
#endif
BOOL write_file(const WCHAR *path, BYTE *d, DWORD size)
{
    WCHAR tmp[MAX_PATH + 16], old[MAX_PATH + 16];
    DWORD attr, put, err;
    HANDLE h;
    BOOL ok = FALSE;
    SIZE_T n = vx_wcslen(path);
    if (n + 7 >= MAX_PATH) { SetLastError(ERROR_FILENAME_EXCED_RANGE); return FALSE; }
    vx_wcscpyn(tmp, path, MAX_PATH + 16);
    vx_wcscatn(tmp, L".vxnew", MAX_PATH + 16);
    vx_wcscpyn(old, path, MAX_PATH + 16);
    vx_wcscatn(old, L".vxold", MAX_PATH + 16);
    attr = unprotect(path);
    h = CreateFileW(path, GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);       /* in use? */
    if (h == INVALID_HANDLE_VALUE) goto out;
    CloseHandle(h);
    DeleteFileW(tmp);                          /* left over from an interrupted earlier try */
    DeleteFileW(old);
    h = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) goto out;
    ok = WriteFile(h, d, size, &put, NULL) && put == size && FlushFileBuffers(h);
    err = GetLastError();
    CloseHandle(h);
    if (!ok) { DeleteFileW(tmp); SetLastError(err); goto out; }
    if (ReplaceFileW(path, tmp, old, REPLACEFILE_IGNORE_MERGE_ERRORS, NULL, NULL)) {
        DeleteFileW(old);
    } else {
        err = GetLastError();
        ok = FALSE;
        /* 1177: the original is under the backup name now: put it back. 1175,
         * 1176: the original is where it was. Either way the new file goes. */
        if (err == ERROR_UNABLE_TO_MOVE_REPLACEMENT_2 && GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES)
            MoveFileExW(old, path, 0);
        DeleteFileW(tmp);
        SetLastError(err);
    }
out:
    err = GetLastError();
    if (attr) SetFileAttributesW(path, attr);
    SetLastError(err);
    return ok;
}

/* vxauto works on files in a user's own folders AS that user (so that the
 * user cannot trick the SYSTEM service into writing elsewhere); the list of
 * patched files is still written as the service itself. */
HANDLE vxp_unimpersonate(void)
{
    HANDLE t = NULL;
    if (!OpenThreadToken(GetCurrentThread(), TOKEN_IMPERSONATE, TRUE, &t)) return NULL;
    RevertToSelf();
    return t;
}

void vxp_reimpersonate(HANDLE t)
{
    if (!t) return;
    SetThreadToken(NULL, t);
    CloseHandle(t);
}

const WCHAR *file_part(const WCHAR *p)
{
    const WCHAR *b = p;
    for (; *p; p++) if (*p == '\\' || *p == '/') b = p + 1;
    return b;
}

BOOL ends_with(const WCHAR *s, const WCHAR *suf)
{
    SIZE_T a = vx_wcslen(s), b = vx_wcslen(suf);
    return a >= b && !vx_wcsicmp(s + a - b, suf);
}

BOOL vxp_full_path(const WCHAR *path, WCHAR *out)
{
    WCHAR full[MAX_PATH];
    DWORD n = GetFullPathNameW(path, MAX_PATH, full, NULL);
    if (!n || n >= MAX_PATH) return FALSE;
    vx_real_path(full, out);
    return TRUE;
}

/* Windows' own folder and whole drives: never changed, whatever is asked for */
BOOL vxp_off_limits(const WCHAR *path)
{
    WCHAR full[MAX_PATH + 1];
    SIZE_T n;
    if (!vxp_full_path(path, full)) return TRUE;
    n = vx_wcslen(full);
    while (n && full[n - 1] == '\\') n--;
    if (n <= 2) return TRUE;                                /* "C:" */
    full[n] = '\\';                                         /* (the Windows folder itself, too) */
    return vx_in_windows(full, n + 1);
}
