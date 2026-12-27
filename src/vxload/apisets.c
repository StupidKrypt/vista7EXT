/* vxload: which functions a DLL in System32 has, read from its export table;
 * above all vxapi.dll (src/vxapi/vxapi.c). It exports every function of every API set VistaExt knows,
 * and each set's own name ("api-ms-win-core-synch-l1-2-0").
 *
 * Every DLL of a program imports from the same sets again, so the file is
 * read once per process and kept; the names are sorted, so each question is
 * a binary search, as in Windows' own loader. First used before the program
 * has a second thread, then under the loader's lock. ntdll only.
 *
 * Read, not mapped: Chromium's sandbox hooks NtMapViewOfSection in its
 * sandboxed processes and takes any view made before kernel32.dll is there
 * for a DLL being loaded. It read this data view's export directory as if
 * it were a loaded image, got a wrong name pointer, and every sandboxed
 * process (Chrome's GPU process on Windows 7, 2026-12-05) crashed at start. */
#include "vxload_int.h"
#include "../common/ntinternals.h"

static xfile g_api_file;

static SIZE_T offset(const xfile *x, DWORD rva)          /* in the file; 0: nowhere */
{
    WORD i;
    for (i = 0; i < x->nsec; i++)
        if (rva >= x->sec[i].VirtualAddress && rva - x->sec[i].VirtualAddress < x->sec[i].SizeOfRawData)
            return rva - x->sec[i].VirtualAddress + x->sec[i].PointerToRawData;
    return 0;
}

static const char *name_at(const xfile *x, ULONG i)
{
    SIZE_T o = offset(x, x->names[i]);
    return o && o < x->size ? (const char *)x->d + o : "";
}

/* the file holds together (a half-written one must not end the program) */
static BOOL readable(xfile *x, const BYTE *d, SIZE_T size)
{
    const IMAGE_DOS_HEADER *dh = (const void *)d;
    const IMAGE_NT_HEADERS *nh;
    const IMAGE_EXPORT_DIRECTORY *ed;
    SIZE_T o;
    WORD i;
    if (size < 0x400 || dh->e_magic != IMAGE_DOS_SIGNATURE || dh->e_lfanew <= 0 || (SIZE_T)dh->e_lfanew + 0x200 > size) return FALSE;
    nh = (const void *)(d + dh->e_lfanew);
    if (nh->Signature != IMAGE_NT_SIGNATURE || nh->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR_MAGIC) return FALSE;
    x->sec = IMAGE_FIRST_SECTION(nh);
    x->nsec = nh->FileHeader.NumberOfSections;
    if ((const BYTE *)(x->sec + x->nsec) > d + size) return FALSE;
    for (i = 0; i < x->nsec; i++) if ((SIZE_T)x->sec[i].PointerToRawData + x->sec[i].SizeOfRawData > size) return FALSE;
    x->d = d; x->size = size;
    x->erva = nh->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].VirtualAddress;
    x->esize = nh->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].Size;
    o = offset(x, x->erva);
    if (!o || o + sizeof(*ed) > size) return FALSE;
    x->ed = ed = (const void *)(d + o);
    o = offset(x, ed->AddressOfNames);
    if (!o || o + 4 * (SIZE_T)ed->NumberOfNames > size) return FALSE;
    x->names = (const void *)(d + o);
    x->n = ed->NumberOfNames;
    return TRUE;
}

BOOL xfile_open(xfile *x, const char *dll)
{
    static WCHAR dir[300];                                       /* (one at a time, as all of this) */
    static const WCHAR sub[] = L"\\System32\\";                  /* (SysWOW64's in a 32-bit process: redirected) */
    const WCHAR *root = VX_KUSER_SYSTEM_ROOT;
    SIZE_T n = 0, i;
    if (x->tried) return x->d != NULL;
    for (i = 0; root[i] && n < 280; i++) dir[n++] = root[i];
    for (i = 0; sub[i]; i++) dir[n++] = sub[i];
    return xfile_open_at(x, dir, n, dll, 0x4000000);
}

BOOL xfile_open_at(xfile *x, const WCHAR *dir, SIZE_T count, const char *dll, SIZE_T limit)
{
    static WCHAR path[MAX_PATH + 40];
    static const WCHAR pre[] = L"\\??\\";
    UNICODE_STRING us;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK io;
    HANDLE f = NULL;
    FILE_STANDARD_INFORMATION fsi;
    void *view = NULL;
    SIZE_T size = 0, n = 0, i;
    if (x->tried) return x->d != NULL;
    x->tried = TRUE;
    if (slen(dll) > 24 || count > MAX_PATH) return FALSE;
    for (i = 0; pre[i]; i++) path[n++] = pre[i];
    for (i = 0; i < count; i++) path[n++] = dir[i];
    for (i = 0; dll[i]; i++) path[n++] = (unsigned char)dll[i];
    us.Buffer = path; us.Length = (USHORT)(n * sizeof(WCHAR)); us.MaximumLength = us.Length;
    InitializeObjectAttributes(&oa, &us, OBJ_CASE_INSENSITIVE, NULL, NULL);
    if (NtOpenFile(&f, FILE_READ_DATA | SYNCHRONIZE, &oa, &io, FILE_SHARE_READ | FILE_SHARE_DELETE,
                   FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE) < 0) return FALSE;
    if (NtQueryInformationFile(f, &io, &fsi, sizeof(fsi), FileStandardInformation) >= 0 &&
        fsi.EndOfFile.QuadPart >= 0x400 && (ULONGLONG)fsi.EndOfFile.QuadPart < limit) {
        SIZE_T want = (SIZE_T)fsi.EndOfFile.QuadPart, got = 0;
        size = want;
        if (NtAllocateVirtualMemory(NtCurrentProcess(), &view, 0, &size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) < 0) view = NULL;
        while (view && got < want) {
            LARGE_INTEGER at;
            at.QuadPart = (LONGLONG)got;
            if (NtReadFile(f, NULL, NULL, NULL, &io, (BYTE *)view + got, (ULONG)(want - got), &at, NULL) < 0 || !io.Information) break;
            got += io.Information;
        }
        if (view && got == want && readable(x, view, want)) {
            void *p = view;
            SIZE_T sz = size;
            ULONG old;
            NtProtectVirtualMemory(NtCurrentProcess(), &p, &sz, PAGE_READONLY, &old);
        } else if (view) {
            size = 0;
            x->d = NULL;
            NtFreeVirtualMemory(NtCurrentProcess(), &view, &size, MEM_RELEASE);
        }
    }
    NtClose(f);
    return x->d != NULL;
}

BOOL xfile_points_to(const xfile *x, char *out, SIZE_T cch)
{
    const IMAGE_EXPORT_DIRECTORY *ed = x->ed;
    SIZE_T fo, oo, o, k, len = 0;
    ULONG i;
    if (!x->d || !x->n || cch < 6) return FALSE;
    fo = offset(x, ed->AddressOfFunctions);
    oo = offset(x, ed->AddressOfNameOrdinals);
    if (!fo || !oo || oo + 2 * (SIZE_T)x->n > x->size || fo + 4 * (SIZE_T)ed->NumberOfFunctions > x->size) return FALSE;
    for (i = 0; i < x->n; i++) {
        WORD number = ((const WORD *)(x->d + oo))[i];
        DWORD f = number < ed->NumberOfFunctions ? ((const DWORD *)(x->d + fo))[number] : 0;
        if (f < x->erva || f - x->erva >= x->esize || !(o = offset(x, f))) return FALSE;     /* a function of its own */
        for (k = 0; o + k < x->size && x->d[o + k] && x->d[o + k] != '.'; k++)
            if (!i) { if (k + 5 >= cch) return FALSE; out[k] = (char)x->d[o + k]; }
            else if (k >= len || out[k] != (char)x->d[o + k]) return FALSE;
        if (o + k >= x->size || x->d[o + k] != '.' || (i && k != len)) return FALSE;
        len = k;
    }
    for (k = 0; k < 5; k++) out[len + k] = ".dll"[k];
    return len != 0;
}

void xfile_close(xfile *x)
{
    void *view = (void *)x->d;
    SIZE_T zero = 0;
    if (view) NtFreeVirtualMemory(NtCurrentProcess(), &view, &zero, MEM_RELEASE);
    x->d = NULL;
    x->tried = FALSE;
}

/* the first name that is not before <name> */
static ULONG from(const xfile *x, const char *name)
{
    ULONG lo = 0, hi = x->n;
    while (lo < hi) {
        ULONG mid = lo + (hi - lo) / 2;
        const char *a = name_at(x, mid), *b = name;
        while (*a && *a == *b) a++, b++;
        if ((unsigned char)*a < (unsigned char)*b) lo = mid + 1; else hi = mid;
    }
    return lo;
}

BOOL xfile_has(const xfile *x, const char *name)
{
    ULONG i;
    if (!x->d || (i = from(x, name)) >= x->n) return FALSE;
    return seq(name_at(x, i), name);
}

BOOL api_open(void)
{
    BOOL first = !g_api_file.tried, there = xfile_open(&g_api_file, "vxapi.dll");
    if (first && !there) trace("vxapi.dll is missing or damaged: API sets stay Windows' own", NULL, NULL);
    return there;
}

BOOL api_has(const char *name) { return xfile_has(&g_api_file, name); }

/* the API sets' names: those that begin with prefix ("api-", "ext-"), in
 * order; NULL after the last */
const char *api_set(const char *prefix, ULONG i)
{
    const char *n;
    ULONG k = from(&g_api_file, prefix) + i;
    if (k >= g_api_file.n) return NULL;
    n = name_at(&g_api_file, k);
    for (i = 0; prefix[i]; i++) if (n[i] != prefix[i]) return NULL;
    return n;
}
