/* vxload: the part for Windows Vista (build.sh builds it into that one only;
 * see vxload.c for the rest). */
#include "vxload_int.h"
#include "../common/ntinternals.h"

/* ---- Vista: "loadFrom" in a program's manifest -------------------------------
 * A manifest can say that a DLL comes from a certain folder:
 *   <file name="version.dll" loadFrom="%SystemRoot%\system32\" />
 * Inno Setup's newer setups (6.7's, for one) have such lines, so that no planted
 * DLL next to the setup is loaded. Vista SP2's side-by-side code then keeps that
 * folder for the DLLs of the assemblies that follow too (tried with the
 * manifest's parts one by one): comctl32.dll version 6 is loaded from System32,
 * which has version 5, and these setups show a window without texts and
 * buttons (Telegram's) or end without a word (GIMP's).
 * Windows makes the list of redirected DLLs before the process runs
 * (PEB->ActivationContextData). Here, before any DLL is loaded, the process
 * gets a corrected copy: an entry of another assembly than the program's own
 * that has the folder of one of the program's entries gets what Vista gives it
 * without such lines: no folder, "in the assembly's own place".
 *
 * The layout (as Wine's dlls/ntdll/actctx.c has it): offsets in the header from
 * its start, in a section from the section's start. */
typedef struct { ULONG magic, size, version, total, toc, ext_toc, roster, flags; } actx_header;       /* "Actx" */
typedef struct { ULONG size, count, first, flags; } actx_toc;
typedef struct { ULONG id, offset, length, format; } actx_section;
typedef struct { ULONG magic, size, version, data_version, flags, count, elements, hash, search, user, user_size; } actx_strings; /* "SsHd" */
typedef struct { ULONG hash, key, key_length, offset, length, assembly; } actx_element;
typedef struct { ULONG size, flags, total, segments, segment; } actx_dll;
typedef struct { ULONG length, offset; } actx_path;

#define DLL_REDIRECTION 2
#define PATH_OMITS_ASSEMBLY_ROOT 2
#define PATH_EXPAND 4

/* an element's redirection, if it lies in the section and names one folder */
static actx_dll *folder_of(BYTE *s, ULONG len, const actx_element *e, const actx_path **p)
{
    actx_dll *d;
    if (e->length < sizeof(*d) || e->offset > len || e->length > len - e->offset) return NULL;
    d = (actx_dll *)(s + e->offset);
    if (d->flags != PATH_EXPAND || d->segments != 1 || d->segment > len - sizeof(**p)) return NULL;
    *p = (const actx_path *)(s + d->segment);
    return (*p)->offset <= len && (*p)->length <= len - (*p)->offset ? d : NULL;
}

static BOOL same_bytes(const BYTE *a, const BYTE *b, ULONG n)
{
    while (n && *a == *b) { a++; b++; n--; }
    return !n;
}

/* corrects the section of redirected DLLs; how many entries (test only: counts) */
static ULONG correct(BYTE *s, ULONG len, BOOL test)
{
    actx_strings *h = (actx_strings *)s;
    actx_element *e;
    ULONG i, k, n = 0;
    if (len < sizeof(*h) || h->magic != 0x64487353 || h->elements > len || h->count > (len - h->elements) / sizeof(*e)) return 0;
    e = (actx_element *)(s + h->elements);
    for (i = 0; i < h->count; i++) {
        const actx_path *p, *q;
        actx_dll *d;
        if (e[i].assembly <= 1 || !(d = folder_of(s, len, &e[i], &p))) continue;       /* (1: the program itself) */
        for (k = 0; k < h->count; k++)
            if (e[k].assembly == 1 && folder_of(s, len, &e[k], &q) && q->length == p->length &&
                same_bytes(s + p->offset, s + q->offset, p->length)) break;
        if (k == h->count) continue;
        n++;
        if (test) continue;
        d->flags = PATH_OMITS_ASSEMBLY_ROOT;
        d->total = d->segments = d->segment = 0;
    }
    return n;
}

/* the section of redirected DLLs in Windows' list <a>; NULL: there is none, or it is not laid out as expected */
static actx_section *redirections(actx_header *a)
{
    actx_toc *t;
    actx_section *x;
    ULONG i;
    if (!a || a->magic != 0x78746341 || a->version != 1 || a->total < sizeof(*a) || a->total > 0x1000000 ||
        a->toc > a->total - sizeof(*t)) return NULL;
    t = (actx_toc *)((BYTE *)a + a->toc);
    if (t->first > a->total || t->count > (a->total - t->first) / sizeof(*x)) return NULL;
    x = (actx_section *)((BYTE *)a + t->first);
    for (i = 0; i < t->count && x[i].id != DLL_REDIRECTION; i++) ;
    return i == t->count || x[i].format != 1 || x[i].offset > a->total || x[i].length > a->total - x[i].offset ? NULL : &x[i];
}

/* a copy that may be changed, with <more> bytes after it: Windows' own is shared and read-only */
static actx_header *copy_of(const actx_header *a, ULONG more)
{
    void *copy = NULL;
    SIZE_T size = a->total + more;
    ULONG k;
    if (NtAllocateVirtualMemory(NtCurrentProcess(), &copy, 0, &size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) < 0) return NULL;
    for (k = 0; k < a->total; k++) ((BYTE *)copy)[k] = ((const BYTE *)a)[k];
    return copy;
}

static void read_only(actx_header *a)
{
    void *p = a;
    SIZE_T size = a->total;
    ULONG old;
    NtProtectVirtualMemory(NtCurrentProcess(), &p, &size, PAGE_READONLY, &old);
}

void correct_load_from(void)
{
    PEB *peb = NtCurrentTeb()->Peb;
    actx_header *a = peb->ActivationContextData, *copy;
    actx_section *x = redirections(a);
    if (!x || !correct((BYTE *)a + x->offset, x->length, TRUE) || !(copy = copy_of(a, 0))) return;
    correct((BYTE *)copy + x->offset, x->length, FALSE);
    read_only(copy);
    peb->ActivationContextData = copy;
    trace("the manifest's loadFrom no longer counts for other assemblies (comctl32)", NULL, NULL);
}

/* ---- Vista: GDI+ 1.1 for a program that does not ask for a version ----------------
 * Vista has GDI+ 1.0 and 1.1 side by side; without a word about it in its manifest a program gets 1.0 (from Windows 7
 * on: 1.1). One with a function of 1.1 in its import table does not start then (Zoom: GdipBitmapApplyEffect). The
 * version a program without a manifest gets is in the system's own list, PEB->SystemDefaultActivationData, which is
 * asked last: a program's manifest still decides. Here its entry for gdiplus.dll gets 1.1's folder, as "loadFrom"
 * would give it. Done when the first DLL (or the program) that imports GDI+ is about to be linked.
 * (LoadLibrary: gdiplus_11 in kernelvx/modules.c.) */

/* the number at s[*i], after which comes a '.' or a '_' */
static ULONG number_at(const WCHAR *s, SIZE_T n, SIZE_T *i)
{
    ULONG v = 0;
    while (*i < n && s[*i] >= '0' && s[*i] <= '9') v = v * 10 + (s[(*i)++] - '0');
    ++*i;
    return v;
}

/* "<Windows>\\WinSxS\\<the newest GDI+ 1.1>\\" into out (cch); its length, 0: there is none */
static SIZE_T gdiplus_folder(WCHAR *out, SIZE_T cch)
{
#ifdef _WIN64
    static const WCHAR mask[] = L"amd64_microsoft.windows.gdiplus_6595b64144ccf1df_1.1.*";
#else
    static const WCHAR mask[] = L"x86_microsoft.windows.gdiplus_6595b64144ccf1df_1.1.*";
#endif
    static const WCHAR store[] = L"\\WinSxS\\", dll[] = L"gdiplus.dll", pre[] = L"\\??\\";
    static BYTE info[sizeof(FILE_BOTH_DIRECTORY_INFORMATION) + 300 * sizeof(WCHAR)];
    static WCHAR path[MAX_PATH + 40];
    const FILE_BOTH_DIRECTORY_INFORMATION *fi = (const FILE_BOTH_DIRECTORY_INFORMATION *)info;
    const WCHAR *root = VX_KUSER_SYSTEM_ROOT;
    UNICODE_STRING us, m;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK io;
    FILE_BASIC_INFORMATION fbi;
    HANDLE h;
    SIZE_T n = 0, i, best = 0, k;
    ULONGLONG newest = 0;
    BOOLEAN first = TRUE;
    for (i = 0; pre[i]; i++) path[n++] = pre[i];
    for (i = 0; root[i] && i < 100; i++) path[n++] = root[i];
    if (path[n - 1] == '\\') n--;
    for (i = 0; store[i]; i++) path[n++] = store[i];
    ustr(&us, path, n);
    InitializeObjectAttributes(&oa, &us, OBJ_CASE_INSENSITIVE, NULL, NULL);
    if (NtOpenFile(&h, FILE_LIST_DIRECTORY | SYNCHRONIZE, &oa, &io, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                   FILE_SYNCHRONOUS_IO_NONALERT | FILE_DIRECTORY_FILE) < 0) return 0;
    ustr(&m, mask, wlen(mask));
    for (; NtQueryDirectoryFile(h, NULL, NULL, NULL, &io, info, sizeof(info), FileBothDirectoryInformation, TRUE, &m, first) >= 0; first = FALSE) {
        SIZE_T len = fi->FileNameLength / sizeof(WCHAR), e = n;
        ULONGLONG v;
        if (n + len + sizeof(dll) / sizeof(WCHAR) >= sizeof(path) / sizeof(WCHAR) || n + len - 4 + 1 >= cch) continue;
        i = sizeof(mask) / sizeof(WCHAR) - 2;                   /* (at the "*": <build>.<revision>_) */
        v = (ULONGLONG)number_at(fi->FileName, len, &i) << 32;
        v |= number_at(fi->FileName, len, &i);
        if (v < newest) continue;
        for (i = 0; i < len; i++) path[e++] = fi->FileName[i];
        path[e++] = '\\';
        for (k = 0; dll[k]; k++) path[e + k] = dll[k];
        ustr(&us, path, e + k);
        InitializeObjectAttributes(&oa, &us, OBJ_CASE_INSENSITIVE, NULL, NULL);
        if (NtQueryAttributesFile(&oa, &fbi) < 0) continue;     /* (a folder that updates left behind) */
        newest = v;
        best = e - 4;
        for (i = 0; i < best; i++) out[i] = path[4 + i];
    }
    NtClose(h);
    return best;
}

void newer_gdiplus(void)
{
    static const WCHAR dll[] = L"gdiplus.dll";
    static BOOL done;                                           /* (rewrite(): one at a time) */
    static WCHAR dir[MAX_PATH];
    PEB *peb = NtCurrentTeb()->Peb;
    actx_header *a = peb->SystemDefaultActivationData, *copy;
    actx_section *x;
    actx_strings *s;
    actx_element *e;
    actx_dll *d;
    actx_path *p;
    ULONG i, k, at;
    SIZE_T n;
    if (done) return;
    done = TRUE;
    if (in_program_dir("gdiplus.dll")) return;                  /* (its own copy: as Windows does it) */
    if (!(x = redirections(a)) || x->length < sizeof(*s)) { trace("GDI+: the system's list of side-by-side DLLs is not as expected", NULL, NULL); return; }
    s = (actx_strings *)((BYTE *)a + x->offset);
    if (s->magic != 0x64487353 || s->elements > x->length || s->count > (x->length - s->elements) / sizeof(*e)) return;
    e = (actx_element *)((BYTE *)s + s->elements);
    for (i = 0; i < s->count; i++) {
        UNICODE_STRING us;
        if (e[i].key > x->length || e[i].key_length > x->length - e[i].key || e[i].key_length > 100 ||
            e[i].offset > x->length || e[i].length > x->length - e[i].offset || e[i].length < sizeof(*d)) continue;
        us.Buffer = (WCHAR *)((BYTE *)s + e[i].key);
        us.Length = us.MaximumLength = (USHORT)e[i].key_length;
        if (ueq(&us, dll)) break;
    }
    if (i == s->count) { trace("GDI+: not in the system's list of side-by-side DLLs", NULL, NULL); return; }
    if (!(n = gdiplus_folder(dir, MAX_PATH))) { trace("GDI+ 1.1 is not there", NULL, NULL); return; }
    at = (a->total + 7) & ~7u;
    if (!(copy = copy_of(a, 8 + sizeof(*p) + (ULONG)n * sizeof(WCHAR)))) return;
    /* the same places in the copy; the folder goes to its end, and the section now reaches that far */
    x = (actx_section *)((BYTE *)copy + ((BYTE *)x - (BYTE *)a));
    s = (actx_strings *)((BYTE *)copy + x->offset);
    e = (actx_element *)((BYTE *)s + s->elements) + i;
    d = (actx_dll *)((BYTE *)s + e->offset);
    p = (actx_path *)((BYTE *)copy + at);
    p->length = (ULONG)n * sizeof(WCHAR);
    p->offset = at + sizeof(*p) - x->offset;
    for (k = 0; k < n; k++) ((WCHAR *)(p + 1))[k] = dir[k];
    d->flags = PATH_EXPAND;
    d->total = p->length;
    d->segments = 1;
    d->segment = at - x->offset;
    copy->total = at + sizeof(*p) + p->length;
    x->length = copy->total - x->offset;
    read_only(copy);
    peb->SystemDefaultActivationData = copy;
    trace_w("GDI+ 1.1:", dir, n);
}
