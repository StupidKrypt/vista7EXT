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
 * entry for each API set Windows lacks and VistaExt has, all pointing at
 * vxapi.dll. Windows' own entries stay as they are (never overridden), no file
 * of Windows' is shadowed, and programs this one starts get Windows' map: the
 * map is per process, not inherited. (The same is done by VxKex for Windows 7;
 * written here from the format, see tools/apiset.py.)
 * Windows 7 and Windows 8 (RTM, build 9200) both use version 2 - checked in
 * their apisetschema.dll (7: 35 sets, 8: 356, both api- and ext- sets with
 * the prefix left out). Windows 8.1, which runs the Windows 8 build, has
 * version 4: see extend_map4 below.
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

/* a name in Windows' map against one of VistaExt's, both without "api-" */
static int cmp_old(const BYTE *map, const apiset_entry2 *e, const char *b)
{
    const WCHAR *a = (const WCHAR *)(map + e->NameOffset);
    ULONG n = e->NameLength / sizeof(WCHAR), i;
    for (i = 0; i < n && b[i]; i++) {
        WCHAR x = upw(a[i]), y = upw((WCHAR)(unsigned char)b[i]);
        if (x != y) return x < y ? -1 : 1;
    }
    return i < n ? 1 : b[i] ? -1 : 0;
}

static int cmp_new(const char *a, const char *b)
{
    while (*a && lc(*a) == lc(*b)) a++, b++;
    return (int)(unsigned char)lc(*a) - (int)(unsigned char)lc(*b);
}

/* VistaExt's sets in the map's order: "api-" and "ext-" ones in one row, each
 * name once. *a and *e: how many of each were taken; NULL: no more. */
static const char *next_set(ULONG *a, ULONG *e)
{
    const char *x = api_set("api-", *a), *y = api_set("ext-", *e);
    int c = !x ? 1 : !y ? -1 : cmp_new(x + 4, y + 4);
    if (!x && !y) return NULL;
    if (c <= 0) ++*a;
    if (c >= 0) ++*e;
    return (c <= 0 ? x : y) + 4;
}

static void extend_map4(BYTE *peb, BYTE *old);

void extend_apiset_map(void)
{
    static const WCHAR host[] = L"vxapi.dll";
    BYTE *peb = (BYTE *)NtCurrentTeb()->Peb, *old = *(BYTE **)(peb + VX_PEB_APISETMAP), *map, *q;
    ULONG oc, nc = 0, chars = 0, oldsize = 0, base, value, i, j, o = 0, a = 0, e = 0;
    const apiset_entry2 *oe;
    apiset_entry2 *ne;
    const char *s;
    void *mem = NULL;
    SIZE_T size;
    ULONG prot;
    if (old && ((ULONG *)old)[0] == 4) { extend_map4(peb, old); return; }
    if (!old || ((ULONG *)old)[0] != 2 || (oc = ((ULONG *)old)[1]) == 0 || oc > 1024) return;   /* not a version 2 map */
    if (!api_open()) return;
    oe = (const apiset_entry2 *)(old + 8);
    /* the old map's size: up to its furthest string or value */
#define REACH(end) do { ULONG r_ = (end); if (r_ > oldsize) oldsize = r_; } while (0)
    for (i = 0; i < oc; i++) {
        const apiset_value2 *v = (const apiset_value2 *)(old + oe[i].DataOffset + 4);
        ULONG vc = *(const ULONG *)(old + oe[i].DataOffset);
        if (vc >= 16) return;                        /* not what Windows 7 and 8 have: leave it alone */
        REACH(oe[i].NameOffset + oe[i].NameLength);
        REACH(oe[i].DataOffset + 4 + vc * (ULONG)sizeof(*v));
        for (j = 0; j < vc; j++) {
            REACH(v[j].NameOffset + v[j].NameLength);
            REACH(v[j].ValueOffset + v[j].ValueLength);
        }
    }
#undef REACH
    while ((s = next_set(&a, &e))) {
        nc++;
        while (*s++) chars++;
    }
    if (!nc) return;
    /* the new map: the entries; the old map's bytes; one value for all the new
     * sets (the host, vxapi.dll); their names */
    base = (8 + (oc + nc) * (ULONG)sizeof(apiset_entry2) + 7) & ~7u;
    value = base + ((oldsize + 7) & ~7u);
    size = value + 4 + sizeof(apiset_value2) + sizeof(host) + chars * sizeof(WCHAR);
    if (NtAllocateVirtualMemory(NtCurrentProcess(), &mem, 0, &size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) < 0) return;
    map = mem;
    for (i = 0; i < oldsize; i++) map[base + i] = old[i];
    /* the old values: their offsets move by "base" (each value array once:
     * sets may share one, and a moved one differs from the old map's) */
    for (i = 0; i < oc; i++) {
        ULONG vc = *(ULONG *)(map + base + oe[i].DataOffset);
        apiset_value2 *v = (apiset_value2 *)(map + base + oe[i].DataOffset + 4);
        if (!vc || v[0].ValueOffset != ((const apiset_value2 *)(old + oe[i].DataOffset + 4))[0].ValueOffset) continue;
        for (j = 0; j < vc; j++) {
            if (v[j].NameLength) v[j].NameOffset += base;
            if (v[j].ValueLength) v[j].ValueOffset += base;
        }
    }
    {
        apiset_value2 *v = (apiset_value2 *)(map + value + 4);
        *(ULONG *)(map + value) = 1;
        v->NameOffset = v->NameLength = 0;
        v->ValueOffset = value + 4 + (ULONG)sizeof(*v);
        v->ValueLength = sizeof(host) - sizeof(WCHAR);
        q = map + v->ValueOffset;
        for (i = 0; host[i]; i++, q += sizeof(WCHAR)) *(WCHAR *)q = host[i];
    }
    /* the entries: both rows are sorted, so one walk along them */
    ne = (apiset_entry2 *)(map + 8);
    a = e = 0;
    for (s = next_set(&a, &e); s || o < oc; ) {
        int c = !s ? -1 : o >= oc ? 1 : cmp_old(old, &oe[o], s);
        if (c > 0) {
            ne->NameOffset = (ULONG)(q - map);
            ne->DataOffset = value;
            for (i = 0; s[i]; i++, q += sizeof(WCHAR)) *(WCHAR *)q = (WCHAR)(unsigned char)s[i];
            ne->NameLength = i * sizeof(WCHAR);
        } else {
            ULONG old_vc = *(const ULONG *)(old + oe[o].DataOffset);
            ne->NameOffset = oe[o].NameOffset + base;
            ne->NameLength = oe[o].NameLength;
            ne->DataOffset = (c == 0 && !old_vc) ? value : (oe[o].DataOffset + base);
            o++;
        }
        ne++;
        if (c >= 0) s = next_set(&a, &e);
    }
    ((ULONG *)map)[0] = 2;
    ((ULONG *)map)[1] = (ULONG)(ne - (apiset_entry2 *)(map + 8));
    NtProtectVirtualMemory(NtCurrentProcess(), &mem, &size, PAGE_READONLY, &prot);      /* like Windows' own map */
    *(BYTE **)(peb + VX_PEB_APISETMAP) = map;
    trace_hex("API sets added to this process's map:", ((ULONG *)map)[1] - oc);
}

/* ---- Windows 8.1: version 4 of the map -------------------------------------
 * Checked in 8.1's apisetschema.dll (build 9600, x86 and x64 alike: 501
 * sets): ULONG Version (4), Size (of the whole map), Flags (1), Count; Count
 * entries {Flags, NameOffset, NameLength, AliasOffset, AliasLength,
 * DataOffset}, sorted by name ignoring case. Names without "api-"/"ext-" and
 * ".dll"; entry flag 2 = an "ext-" set (1 is on for all). Alias = the name
 * without its last two numbers ("ms-win-core-localization-l1-2-1" ->
 * "...-l1"). Data {Flags, Count; {Flags, NameOffset, NameLength, ValueOffset,
 * ValueLength}...}. Offsets from the map's start. The same is done as for
 * version 2: Windows' entries stay, VistaExt's sets Windows lacks are added,
 * all pointing at vxapi.dll. */
typedef struct { ULONG Flags, NameOffset, NameLength, AliasOffset, AliasLength, DataOffset; } apiset_entry4;
typedef struct { ULONG Flags, NameOffset, NameLength, ValueOffset, ValueLength; } apiset_value4;

static int cmp_old4(const BYTE *map, const apiset_entry4 *e, const char *b)
{
    apiset_entry2 e2;
    e2.NameOffset = e->NameOffset; e2.NameLength = e->NameLength; e2.DataOffset = 0;
    return cmp_old(map, &e2, b);
}

/* as next_set, also saying whether it is an "ext-" set (only) */
static const char *next_set4(ULONG *a, ULONG *e, BOOL *ext)
{
    const char *x = api_set("api-", *a), *y = api_set("ext-", *e);
    int c = !x ? 1 : !y ? -1 : cmp_new(x + 4, y + 4);
    if (!x && !y) return NULL;
    if (c <= 0) ++*a;
    if (c >= 0) ++*e;
    *ext = c > 0;
    return (c <= 0 ? x : y) + 4;
}

/* characters of the alias: up to the last two "-<digits>" */
static ULONG alias_len(const char *s)
{
    ULONG n = 0, k, cut = 2;
    while (s[n]) n++;
    while (cut && n) {
        for (k = n; k && s[k - 1] >= '0' && s[k - 1] <= '9'; k--) ;
        if (k == n || !k || s[k - 1] != '-') break;
        n = k - 1; cut--;
    }
    return cut ? 0 : n;
}

static void extend_map4(BYTE *peb, BYTE *old)
{
    static const WCHAR host[] = L"vxapi.dll";
    ULONG oc = ((ULONG *)old)[3], oldsize = ((ULONG *)old)[1], nc = 0, chars = 0, base, value, i, j, o = 0, a = 0, e = 0;
    const apiset_entry4 *oe = (const apiset_entry4 *)(old + 16);
    apiset_entry4 *ne;
    const char *s;
    BOOL ext;
    BYTE *map, *q;
    void *mem = NULL;
    SIZE_T size;
    ULONG prot;
    if (!oc || oc > 4096 || oldsize < 16 + oc * (ULONG)sizeof(*oe) || oldsize > (1u << 22)) return;
    for (i = 0; i < oc; i++) {                       /* everything inside the size Windows gives */
        ULONG vc;
        if (oe[i].NameOffset + oe[i].NameLength > oldsize || oe[i].AliasOffset + oe[i].AliasLength > oldsize ||
            oe[i].DataOffset + 8 > oldsize) return;
        vc = *(const ULONG *)(old + oe[i].DataOffset + 4);
        if (vc >= 16 || oe[i].DataOffset + 8 + vc * (ULONG)sizeof(apiset_value4) > oldsize) return;
    }
    if (!api_open()) return;
    while ((s = next_set4(&a, &e, &ext))) {
        nc++;
        while (*s++) chars++;
    }
    if (!nc) return;
    /* the new map: header and entries; the old map's bytes; one value for all
     * the new sets (vxapi.dll); their names (the alias is the name's start) */
    base = (16 + (oc + nc) * (ULONG)sizeof(apiset_entry4) + 7) & ~7u;
    value = base + ((oldsize + 7) & ~7u);
    size = value + 8 + sizeof(apiset_value4) + sizeof(host) + chars * sizeof(WCHAR);
    if (NtAllocateVirtualMemory(NtCurrentProcess(), &mem, 0, &size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) < 0) return;
    map = mem;
    for (i = 0; i < oldsize; i++) map[base + i] = old[i];
    /* the old values move by "base" (each value array once: sets may share one) */
    for (i = 0; i < oc; i++) {
        ULONG vc = *(ULONG *)(map + base + oe[i].DataOffset + 4);
        apiset_value4 *v = (apiset_value4 *)(map + base + oe[i].DataOffset + 8);
        if (!vc || v[0].ValueOffset != ((const apiset_value4 *)(old + oe[i].DataOffset + 8))[0].ValueOffset) continue;
        for (j = 0; j < vc; j++) {
            if (v[j].NameLength) v[j].NameOffset += base;
            if (v[j].ValueLength) v[j].ValueOffset += base;
        }
    }
    {
        apiset_value4 *v = (apiset_value4 *)(map + value + 8);
        ((ULONG *)(map + value))[0] = 0;
        ((ULONG *)(map + value))[1] = 1;
        v->Flags = v->NameOffset = v->NameLength = 0;
        v->ValueOffset = value + 8 + (ULONG)sizeof(*v);
        v->ValueLength = sizeof(host) - sizeof(WCHAR);
        q = map + v->ValueOffset;
        for (i = 0; host[i]; i++, q += sizeof(WCHAR)) *(WCHAR *)q = host[i];
    }
    ne = (apiset_entry4 *)(map + 16);
    a = e = 0;
    for (s = next_set4(&a, &e, &ext); s || o < oc; ) {
        int c = !s ? -1 : o >= oc ? 1 : cmp_old4(old, &oe[o], s);
        if (c > 0) {
            ne->Flags = ext ? 3 : 1;
            ne->NameOffset = ne->AliasOffset = (ULONG)(q - map);
            ne->DataOffset = value;
            for (i = 0; s[i]; i++, q += sizeof(WCHAR)) *(WCHAR *)q = (WCHAR)(unsigned char)s[i];
            ne->NameLength = i * sizeof(WCHAR);
            ne->AliasLength = alias_len(s) * sizeof(WCHAR);
        } else {
            ULONG old_vc = *(const ULONG *)(old + oe[o].DataOffset + 4);
            *ne = oe[o];
            ne->NameOffset += base;
            if (ne->AliasLength) ne->AliasOffset += base;
            ne->DataOffset = (c == 0 && !old_vc) ? value : (oe[o].DataOffset + base);
            o++;
        }
        ne++;
        if (c >= 0) s = next_set4(&a, &e, &ext);
    }
    ((ULONG *)map)[0] = 4;
    ((ULONG *)map)[1] = (ULONG)(q - map);
    ((ULONG *)map)[2] = ((ULONG *)old)[2];
    ((ULONG *)map)[3] = (ULONG)(ne - (apiset_entry4 *)(map + 16));
    NtProtectVirtualMemory(NtCurrentProcess(), &mem, &size, PAGE_READONLY, &prot);
    *(BYTE **)(peb + VX_PEB_APISETMAP) = map;
    trace_hex("API sets added to this process's map (version 4):", ((ULONG *)map)[3] - oc);
}
