/* vxload: the part for Windows 7 and 8 (build.sh builds it into those two
 * only; see vxload.c for the rest). */
#include "vxload_int.h"
#include "../common/ntinternals.h"

/* ---- Windows 7 and 8: VistaExt's API sets in this process's API-set map ----
 * Windows resolves "api-ms-win-*" names through the API-set map its loader
 * reads from the PEB (PEB->ApiSetMap, Windows 7 and later; Vista has none
 * and its DLLs use no API sets). In a program told a newer Windows, Windows'
 * own DLLs take the newer Windows' paths and load API sets Windows 7 lacks
 * (its shell, told Windows 10, loads api-ms-win-core-url-l1-1-0 and refuses
 * to start programs without it). Up to VistaExt 1.2 its api-ms-win-* files
 * in System32 answered that - for every program, also those VistaExt does
 * not run. Here, for this process only: a copy of Windows' map with an
 * entry for each API set Windows lacks and VistaExt has, pointing at its
 * vxs-ms-* copy in System32. Windows' own entries stay as they are (never
 * overridden), no file of Windows' is shadowed, and programs this one starts
 * get Windows' map: the map is per process, not inherited. (The same is done
 * by VxKex for Windows 7; written here from the format, see tools/apiset.py.)
 * Windows 7 and Windows 8 (RTM, build 9200) both use version 2 - checked in
 * their apisetschema.dll (7: 35 sets, 8: 356, both api- and ext- sets with
 * the prefix left out). Another version (8.1's) is left alone.
 * Version 2 layout: ULONG Version, Count; Count entries {NameOffset,
 * NameLength, DataOffset}, names without "api-" and ".dll", sorted ignoring
 * case (the loader searches them by halves); data {Count; {NameOffset,
 * NameLength, ValueOffset, ValueLength}...}; offsets from the map's start. */
#ifdef _WIN64
#define VX_PEB_APISETMAP 0x68
#else
#define VX_PEB_APISETMAP 0x38
#endif
typedef struct { ULONG NameOffset, NameLength, DataOffset; } apiset_entry2;
typedef struct { ULONG NameOffset, NameLength, ValueOffset, ValueLength; } apiset_value2;

static WCHAR upw(WCHAR c) { return c >= 'a' && c <= 'z' ? (WCHAR)(c - 32) : c; }

static int name_cmp(const WCHAR *a, ULONG al, const WCHAR *b, ULONG bl)    /* lengths in characters */
{
    ULONG i;
    for (i = 0; i < al && i < bl; i++) {
        WCHAR x = upw(a[i]), y = upw(b[i]);
        if (x != y) return x < y ? -1 : 1;
    }
    return al == bl ? 0 : al < bl ? -1 : 1;
}

#define MAX_NEW_SETS 400
void extend_apiset_map(void)
{
    static BYTE listing[65536];
    static struct { WCHAR name[80]; ULONG len; } add[MAX_NEW_SETS];
    static ULONG order[1024 + MAX_NEW_SETS];
    BYTE *peb = (BYTE *)NtCurrentTeb()->Peb, *old = *(BYTE **)(peb + VX_PEB_APISETMAP), *map, *p;
    const WCHAR *root = VX_KUSER_SYSTEM_ROOT;
    static WCHAR dir[300];
    UNICODE_STRING us, mask;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK io;
    HANDLE h;
    NTSTATUS st;
    ULONG oc, nadd = 0, i, j, total, oldsize = 0, k;
    SIZE_T n = 0, size;
    BOOL first = TRUE;
    apiset_entry2 *oe, *ne;
    if (!old || ((ULONG *)old)[0] != 2 || (oc = ((ULONG *)old)[1]) == 0 || oc > 1024) return;   /* not a version 2 map */
    oe = (apiset_entry2 *)(old + 8);
    /* the old map's size: up to its furthest string or value */
    for (i = 0; i < oc; i++) {
        apiset_value2 *v = (apiset_value2 *)(old + oe[i].DataOffset + 4);
        ULONG vc = *(ULONG *)(old + oe[i].DataOffset);
        if (vc >= 16) return;                        /* not what Windows 7 and 8 have: leave it alone */
        if (oe[i].NameOffset + oe[i].NameLength > oldsize) oldsize = oe[i].NameOffset + oe[i].NameLength;
        if (oe[i].DataOffset + 4 + vc * sizeof(apiset_value2) > oldsize) oldsize = oe[i].DataOffset + 4 + vc * sizeof(apiset_value2);
        for (j = 0; j < vc; j++) {
            if (v[j].NameOffset + v[j].NameLength > oldsize) oldsize = v[j].NameOffset + v[j].NameLength;
            if (v[j].ValueOffset + v[j].ValueLength > oldsize) oldsize = v[j].ValueOffset + v[j].ValueLength;
        }
    }
    /* VistaExt's copies: System32\vxs-ms-*.dll for api-ms-* and vxe-ms-*.dll
     * for ext-ms-* (SysWOW64 in a 32-bit process: the file system
     * redirection applies here too); the map holds both without the prefix.
     * From their index (one mapping, vxload.c) where there is one; else the
     * folder is listed. */
    if (idx_open()) {
        ULONG c = idx_count();
        for (i = 0; i < c && nadd < MAX_NEW_SETS; i++) {
            const char *nm = idx_name(i);
            ULONG len = 0;
            while (nm[len] && len < 80) { add[nadd].name[len] = (WCHAR)(unsigned char)nm[len]; len++; }
            if (len > 8 && len < 80) add[nadd++].len = len;
        }
    } else {
        for (; root[n] && n < 250; n++) dir[n] = root[n];
        for (i = 0; "\\System32"[i]; i++) dir[n++] = "\\System32"[i];
        {
            static WCHAR full[320];
            SIZE_T f = 0;
            for (i = 0; "\\??\\"[i]; i++) full[f++] = "\\??\\"[i];
            for (i = 0; i < n; i++) full[f++] = dir[i];
            us.Buffer = full; us.Length = (USHORT)(f * sizeof(WCHAR)); us.MaximumLength = us.Length;
        }
        InitializeObjectAttributes(&oa, &us, OBJ_CASE_INSENSITIVE, NULL, NULL);
        if (NtOpenFile(&h, FILE_LIST_DIRECTORY | SYNCHRONIZE, &oa, &io, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                       FILE_SYNCHRONOUS_IO_NONALERT | FILE_DIRECTORY_FILE) < 0) return;
        mask.Buffer = (PWSTR)L"vx?-ms-*.dll";
        mask.Length = 12 * sizeof(WCHAR);
        mask.MaximumLength = mask.Length;
        for (;;) {
            FILE_NAMES_INFORMATION *fi;
            st = NtQueryDirectoryFile(h, NULL, NULL, NULL, &io, listing, sizeof(listing), FileNamesInformation, FALSE,
                                      first ? &mask : NULL, first);
            first = FALSE;
            if (st < 0) break;
            for (fi = (FILE_NAMES_INFORMATION *)listing; ; fi = (FILE_NAMES_INFORMATION *)((BYTE *)fi + fi->NextEntryOffset)) {
                ULONG len = fi->FileNameLength / sizeof(WCHAR);
                if (len > 8 && len < 80 && nadd < MAX_NEW_SETS) {
                    for (i = 0; i < len; i++) add[nadd].name[i] = fi->FileName[i];
                    add[nadd++].len = len;            /* the whole file name; the set name is [4, len - 4) */
                }
                if (!fi->NextEntryOffset) break;
            }
        }
        NtClose(h);
    }
    /* sorted by the set's name (Shell sort: n log n, a few hundred names);
     * then each name once (an api- and an ext- copy of one name), and not
     * one Windows' map has (Windows' own entry stays): one walk along both
     * sorted lists, never a search per name */
    {
        ULONG gap, w = 0, o = 0;
        for (gap = nadd / 2; gap; gap /= 2)
            for (i = gap; i < nadd; i++) {
                ULONG jj = i;
                WCHAR tn[80];
                ULONG tl = add[i].len, c;
                for (c = 0; c < tl; c++) tn[c] = add[i].name[c];
                while (jj >= gap && name_cmp(add[jj - gap].name + 4, add[jj - gap].len - 8, tn + 4, tl - 8) > 0) {
                    for (c = 0; c < add[jj - gap].len; c++) add[jj].name[c] = add[jj - gap].name[c];
                    add[jj].len = add[jj - gap].len;
                    jj -= gap;
                }
                for (c = 0; c < tl; c++) add[jj].name[c] = tn[c];
                add[jj].len = tl;
            }
        for (i = 0; i < nadd; i++) {
            int cmp = 1;
            if (w && !name_cmp(add[i].name + 4, add[i].len - 8, add[w - 1].name + 4, add[w - 1].len - 8)) continue;
            while (o < oc && (cmp = name_cmp((const WCHAR *)(old + oe[o].NameOffset), oe[o].NameLength / sizeof(WCHAR),
                                             add[i].name + 4, add[i].len - 8)) < 0) o++;
            if (o < oc && !cmp) continue;
            if (w != i) {
                ULONG c;
                for (c = 0; c < add[i].len; c++) add[w].name[c] = add[i].name[c];
                add[w].len = add[i].len;
            }
            w++;
        }
        nadd = w;
    }
    if (!nadd) return;
    /* the new map: header and entries, then the old map's bytes (its strings
     * and values, their offsets moved along), then the new names, values
     * and host names */
    total = oc + nadd;
    {
        ULONG head = 8 + total * sizeof(apiset_entry2), base = (head + 7) & ~7u, tail = base + ((oldsize + 7) & ~7u);
        SIZE_T need = tail + nadd * (80 * 2 + 4 + sizeof(apiset_value2) + 80 * 2 + 16);
        BYTE *q;
        void *mem = NULL;
        size = need;
        if (NtAllocateVirtualMemory(NtCurrentProcess(), &mem, 0, &size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) < 0) return;
        map = mem;
        ((ULONG *)map)[0] = 2;
        ((ULONG *)map)[1] = total;
        for (i = 0; i < oldsize; i++) map[base + i] = old[i];
        /* entries, sorted: merge the old (sorted) and the new names; each
         * as {index < oc: old entry, else new} in order[] */
        {   /* both lists sorted: one merge */
            ULONG io = 0, ia = 0;
            for (i = 0; i < total; i++) {
                BOOL take_old = ia >= nadd ||
                    (io < oc && name_cmp((const WCHAR *)(old + oe[io].NameOffset), oe[io].NameLength / sizeof(WCHAR),
                                         add[ia].name + 4, add[ia].len - 8) < 0);
                order[i] = take_old ? io++ : oc + ia++;
            }
        }
        ne = (apiset_entry2 *)(map + 8);
        q = map + tail;
        /* the old values: their offsets move by "base" (each value array once:
         * sets may share one, and a moved one differs from the old map's) */
        for (i = 0; i < oc; i++) {
            ULONG vc = *(ULONG *)(map + base + oe[i].DataOffset);
            apiset_value2 *v = (apiset_value2 *)(map + base + oe[i].DataOffset + 4);
            if (!vc || v[0].ValueOffset != ((apiset_value2 *)(old + oe[i].DataOffset + 4))[0].ValueOffset) continue;
            for (j = 0; j < vc; j++) { v[j].NameOffset += base; v[j].ValueOffset += base; }
        }
        for (i = 0; i < total; i++) {
            ULONG x = order[i];
            if (x < oc) {
                ne[i].NameOffset = oe[x].NameOffset + base;
                ne[i].NameLength = oe[x].NameLength;
                ne[i].DataOffset = oe[x].DataOffset + base;
            } else {
                const WCHAR *fn = add[x - oc].name;
                ULONG fl = add[x - oc].len, nl = fl - 8, o;
                apiset_value2 *v;
                /* the set's name */
                ne[i].NameOffset = (ULONG)(q - map);
                ne[i].NameLength = nl * sizeof(WCHAR);
                for (o = 0; o < nl; o++) ((WCHAR *)q)[o] = fn[4 + o];
                q += (nl * sizeof(WCHAR) + 7) & ~7u;
                /* its value: the host is VistaExt's copy, by its file name */
                ne[i].DataOffset = (ULONG)(q - map);
                *(ULONG *)q = 1;
                v = (apiset_value2 *)(q + 4);
                q += (4 + sizeof(apiset_value2) + 7) & ~7u;
                v->NameOffset = 0;
                v->NameLength = 0;
                v->ValueOffset = (ULONG)(q - map);
                v->ValueLength = fl * sizeof(WCHAR);
                for (o = 0; o < fl; o++) ((WCHAR *)q)[o] = fn[o];
                q += (fl * sizeof(WCHAR) + 7) & ~7u;
            }
        }
        {   /* read-only, like Windows' own map */
            ULONG oldprot;
            void *pp = mem;
            SIZE_T ps = size;
            NtProtectVirtualMemory(NtCurrentProcess(), &pp, &ps, PAGE_READONLY, &oldprot);
        }
        *(BYTE **)(peb + VX_PEB_APISETMAP) = map;
        trace_hex("API sets added to this process's map:", nadd);
    }
}
