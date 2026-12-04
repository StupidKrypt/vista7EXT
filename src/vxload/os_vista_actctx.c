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

void correct_load_from(void)
{
    PEB *peb = NtCurrentTeb()->Peb;
    actx_header *a = peb->ActivationContextData, *copy = NULL;
    actx_toc *t;
    actx_section *x;
    SIZE_T size;
    ULONG i, k, old;
    if (!a || a->magic != 0x78746341 || a->version != 1 || a->total < sizeof(*a) || a->total > 0x1000000 ||
        a->toc > a->total - sizeof(*t)) return;
    t = (actx_toc *)((BYTE *)a + a->toc);
    if (t->first > a->total || t->count > (a->total - t->first) / sizeof(*x)) return;
    x = (actx_section *)((BYTE *)a + t->first);
    for (i = 0; i < t->count && x[i].id != DLL_REDIRECTION; i++) ;
    if (i == t->count || x[i].format != 1 || x[i].offset > a->total || x[i].length > a->total - x[i].offset ||
        !correct((BYTE *)a + x[i].offset, x[i].length, TRUE)) return;
    size = a->total;                                       /* Windows' own is shared and read-only */
    if (NtAllocateVirtualMemory(NtCurrentProcess(), (void **)&copy, 0, &size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) < 0) return;
    for (k = 0; k < a->total; k++) ((BYTE *)copy)[k] = ((const BYTE *)a)[k];
    correct((BYTE *)copy + x[i].offset, x[i].length, FALSE);
    size = a->total;
    {
        void *p = copy;
        NtProtectVirtualMemory(NtCurrentProcess(), &p, &size, PAGE_READONLY, &old);
    }
    peb->ActivationContextData = copy;
    trace("the manifest's loadFrom no longer counts for other assemblies (comctl32)", NULL, NULL);
}
