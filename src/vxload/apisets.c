/* vxload: what System32's vxapi.dll has (src/vxapi/vxapi.c), read from its
 * export table. It exports every function of every API set VistaExt knows,
 * and each set's own name ("api-ms-win-core-synch-l1-2-0").
 *
 * Every DLL of a program imports from the same sets again, so the file is
 * mapped once per process, as data, and kept; the names are sorted, so each
 * question is a binary search, as in Windows' own loader. First used before
 * the program has a second thread, then under the loader's lock. ntdll only. */
#include "vxload_int.h"
#include "../common/ntinternals.h"

static const BYTE *g_d;                  /* the file; NULL: not there */
static SIZE_T g_size;
static const IMAGE_SECTION_HEADER *g_sec;
static WORD g_nsec;
static const DWORD *g_names;             /* the names' addresses, sorted by name */
static ULONG g_n;

static SIZE_T offset(DWORD rva)          /* in the file; 0: nowhere */
{
    WORD i;
    for (i = 0; i < g_nsec; i++)
        if (rva >= g_sec[i].VirtualAddress && rva - g_sec[i].VirtualAddress < g_sec[i].SizeOfRawData)
            return rva - g_sec[i].VirtualAddress + g_sec[i].PointerToRawData;
    return 0;
}

static const char *name_at(ULONG i)
{
    SIZE_T o = offset(g_names[i]);
    return o && o < g_size ? (const char *)g_d + o : "";
}

/* the file holds together (a half-written one must not end the program) */
static BOOL readable(const BYTE *d, SIZE_T size)
{
    const IMAGE_DOS_HEADER *dh = (const void *)d;
    const IMAGE_NT_HEADERS *nh;
    const IMAGE_EXPORT_DIRECTORY *ed;
    SIZE_T o;
    WORD i;
    if (size < 0x400 || dh->e_magic != IMAGE_DOS_SIGNATURE || dh->e_lfanew <= 0 || (SIZE_T)dh->e_lfanew + 0x200 > size) return FALSE;
    nh = (const void *)(d + dh->e_lfanew);
    if (nh->Signature != IMAGE_NT_SIGNATURE || nh->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR_MAGIC) return FALSE;
    g_sec = IMAGE_FIRST_SECTION(nh);
    g_nsec = nh->FileHeader.NumberOfSections;
    if ((const BYTE *)(g_sec + g_nsec) > d + size) return FALSE;
    for (i = 0; i < g_nsec; i++) if ((SIZE_T)g_sec[i].PointerToRawData + g_sec[i].SizeOfRawData > size) return FALSE;
    g_d = d; g_size = size;
    o = offset(nh->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].VirtualAddress);
    if (!o || o + sizeof(*ed) > size) return FALSE;
    ed = (const void *)(d + o);
    o = offset(ed->AddressOfNames);
    if (!o || o + 4 * (SIZE_T)ed->NumberOfNames > size) return FALSE;
    g_names = (const void *)(d + o);
    g_n = ed->NumberOfNames;
    return TRUE;
}

BOOL api_open(void)
{
    static WCHAR path[320];
    static BOOL tried;
    static const WCHAR pre[] = L"\\??\\", tail[] = L"\\System32\\vxapi.dll";       /* (SysWOW64's in a 32-bit process: redirected) */
    const WCHAR *root = VX_KUSER_SYSTEM_ROOT;
    UNICODE_STRING us;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK io;
    HANDLE f = NULL, sec = NULL;
    void *view = NULL;
    SIZE_T size = 0, n = 0, i;
    if (tried) return g_d != NULL;
    tried = TRUE;
    for (i = 0; pre[i]; i++) path[n++] = pre[i];
    for (i = 0; root[i] && n < 280; i++) path[n++] = root[i];
    for (i = 0; tail[i]; i++) path[n++] = tail[i];
    us.Buffer = path; us.Length = (USHORT)(n * sizeof(WCHAR)); us.MaximumLength = us.Length + sizeof(WCHAR);
    InitializeObjectAttributes(&oa, &us, OBJ_CASE_INSENSITIVE, NULL, NULL);
    if (NtOpenFile(&f, FILE_READ_DATA | SYNCHRONIZE, &oa, &io, FILE_SHARE_READ | FILE_SHARE_DELETE,
                   FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE) >= 0) {
        if (NtCreateSection(&sec, SECTION_MAP_READ, NULL, NULL, PAGE_READONLY, SEC_COMMIT, f) >= 0)
            NtMapViewOfSection(sec, NtCurrentProcess(), &view, 0, 0, NULL, &size, ViewUnmap, 0, PAGE_READONLY);
        if (sec) NtClose(sec);
        NtClose(f);
    }
    if (view && !readable(view, size)) {
        g_d = NULL;
        NtUnmapViewOfSection(NtCurrentProcess(), view);
    }
    if (!g_d) trace("vxapi.dll is missing or damaged: API sets stay Windows' own", NULL, NULL);
    return g_d != NULL;
}

/* the first name that is not before <name> */
static ULONG from(const char *name)
{
    ULONG lo = 0, hi = g_n;
    while (lo < hi) {
        ULONG mid = lo + (hi - lo) / 2;
        const char *a = name_at(mid), *b = name;
        while (*a && *a == *b) a++, b++;
        if ((unsigned char)*a < (unsigned char)*b) lo = mid + 1; else hi = mid;
    }
    return lo;
}

BOOL api_has(const char *name)
{
    const char *a, *b = name;
    ULONG i = from(name);
    if (i >= g_n) return FALSE;
    for (a = name_at(i); *a && *a == *b; a++) b++;
    return *a == *b;
}

/* the API sets' names: those that begin with prefix ("api-", "ext-"), in
 * order; NULL after the last */
const char *api_set(const char *prefix, ULONG i)
{
    const char *n;
    ULONG k = from(prefix) + i;
    if (k >= g_n) return NULL;
    n = name_at(k);
    for (i = 0; prefix[i]; i++) if (n[i] != prefix[i]) return NULL;
    return n;
}
