/* kernelvx - what Windows 10 keeps with a thread: its name, the processors it
 * should run on (CPU sets). */
#include "kernelvx_int.h"

LONG WINAPI NtQueryInformationThread(HANDLE, int, PVOID, ULONG, PULONG);

/* ---- a record per thread of this process --------------------------------------
 * Found by thread id and start time: Windows gives an id to a new thread soon
 * after the old one ended, which must not inherit a name. Records of ended
 * threads are dropped whenever their number has doubled. */
typedef struct rec {
    struct rec *next;
    DWORD tid;
    ULONGLONG born;
    WCHAR *name;                /* SetThreadDescription */
    ULONG_PTR sets;             /* SetThreadSelectedCpuSets: bit n is processor n; 0 none */
    ULONG_PTR before, applied;  /* the affinity that was there, and the one set for the sets */
} rec;

static SRWLOCK g_lock = SRWLOCK_INIT;
static rec *g_recs;
static DWORD g_count, g_clean_at = 64;

#define THREAD_ACCESS_QUERY THREAD_QUERY_LIMITED_INFORMATION

static BOOL birth(HANDLE h, ULONGLONG *t)
{
    FILETIME c, e, k, u;
    if (!GetThreadTimes(h, &c, &e, &k, &u)) return FALSE;
    *t = ((ULONGLONG)c.dwHighDateTime << 32) | c.dwLowDateTime;
    return TRUE;
}

static void drop_ended(void)
{
    rec **p = &g_recs, *r;
    while ((r = *p)) {
        HANDLE h = OpenThread(THREAD_ACCESS_QUERY | SYNCHRONIZE, FALSE, r->tid);
        ULONGLONG t;
        BOOL alive = h ? birth(h, &t) && t == r->born && WaitForSingleObject(h, 0) == WAIT_TIMEOUT
                       : GetLastError() == ERROR_ACCESS_DENIED;
        if (h) CloseHandle(h);
        if (alive) { p = &r->next; continue; }
        *p = r->next;
        if (r->name) HeapFree(GetProcessHeap(), 0, r->name);
        HeapFree(GetProcessHeap(), 0, r);
        g_count--;
    }
    g_clean_at = g_count * 2 < 64 ? 64 : g_count * 2;
}

/* A handle to the same thread with more rights: Windows 10's functions need only
 * the "limited" ones, and a program may have opened the thread with no more than
 * those. NULL (last error set) when the thread does not grant them. */
static HANDLE with_access(HANDLE h, DWORD access)
{
    HANDLE d = NULL;
    return DuplicateHandle(GetCurrentProcess(), h, GetCurrentProcess(), &d, access, FALSE, 0) ? d : NULL;
}

/* the record (g_lock held; exclusively to make one) */
static rec *find_rec(DWORD tid, ULONGLONG born, BOOL make)
{
    rec *r;
    for (r = g_recs; r; r = r->next) if (r->tid == tid && r->born == born) return r;
    if (!make) return NULL;
    if (g_count >= g_clean_at) drop_ended();
    if (!(r = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*r)))) return NULL;
    r->tid = tid;
    r->born = born;
    r->next = g_recs;
    g_recs = r;
    g_count++;
    return r;
}

/* whose handle is it? 0, or a Win32 error */
static DWORD identify(HANDLE h, DWORD *tid, ULONGLONG *born, BOOL *ours)
{
    HANDLE q = with_access(h, THREAD_ACCESS_QUERY);
    DWORD err = 0;
    if (!q) return GetLastError();
    *tid = GetThreadId(q);
    if (!*tid || !birth(q, born)) err = GetLastError() ? GetLastError() : ERROR_INVALID_HANDLE;
    *ours = !err && GetProcessIdOfThread(q) == GetCurrentProcessId();
    CloseHandle(q);
    return err;
}

/* ---- names (Windows 10 1607) ---------------------------------------------------
 * Kept here, so only this process sees them: debuggers read them from the
 * kernel, which has no place for them before Windows 10. A thread of another
 * process cannot be named. */
#define NT_HRESULT(st) ((HRESULT)((ULONG)(st) | 0x10000000u))        /* HRESULT_FROM_NT: what Windows 10 returns */

static HRESULT thread_error(DWORD e)
{
    return e == ERROR_INVALID_HANDLE ? NT_HRESULT(0xC0000008) : e == ERROR_ACCESS_DENIED ? NT_HRESULT(0xC0000022) : HRESULT_FROM_WIN32(e);
}

VX_EXPORT HRESULT WINAPI vx_SetThreadDescription(HANDLE h, PCWSTR d)
{
    WCHAR *copy = NULL, *old = NULL;
    ULONGLONG born;
    DWORD tid, e;
    BOOL ours;
    rec *r;
    VX_TRACE("SetThreadDescription");
    if ((e = identify(h, &tid, &born, &ours))) return thread_error(e);
    if (!ours) { VX_TRACE("SetThreadDescription: another process, refused"); return E_NOTIMPL; }
    if (d && *d) {
        SIZE_T n = vx_wcslen(d) + 1;
        if (n > 0x7FFE) return NT_HRESULT(0xC0000106);         /* STATUS_NAME_TOO_LONG: a UNICODE_STRING */
        if (!(copy = HeapAlloc(GetProcessHeap(), 0, n * sizeof(WCHAR)))) return E_OUTOFMEMORY;
        vx_memcpy(copy, d, n * sizeof(WCHAR));
    }
    AcquireSRWLockExclusive(&g_lock);
    r = find_rec(tid, born, copy != NULL);
    if (r) { old = r->name; r->name = copy; }
    ReleaseSRWLockExclusive(&g_lock);
    if (!r && copy) { HeapFree(GetProcessHeap(), 0, copy); return E_OUTOFMEMORY; }
    if (old) HeapFree(GetProcessHeap(), 0, old);
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_GetThreadDescription(HANDLE h, PWSTR *d)
{
    ULONGLONG born;
    DWORD tid, e;
    BOOL ours;
    rec *r;
    WCHAR *out;
    SIZE_T n;
    VX_TRACE("GetThreadDescription");
    if (!d) return E_INVALIDARG;
    *d = NULL;
    if ((e = identify(h, &tid, &born, &ours))) return thread_error(e);
    AcquireSRWLockShared(&g_lock);
    r = ours ? find_rec(tid, born, FALSE) : NULL;
    n = r && r->name ? vx_wcslen(r->name) + 1 : 1;
    if ((out = LocalAlloc(LPTR, n * sizeof(WCHAR))) && n > 1) vx_memcpy(out, r->name, n * sizeof(WCHAR));
    ReleaseSRWLockShared(&g_lock);
    *d = out;
    return out ? S_OK : E_OUTOFMEMORY;
}

/* ---- CPU sets (Windows 10) -------------------------------------------------------
 * Each processor is one set, its id 0x100 + its number, as Windows 10 numbers
 * them. Only processor group 0 is told of: more than 64 processors, which need
 * a second group, are not found in PCs that run these Windows. */
#define FIRST_ID 0x100u
typedef struct {
    DWORD Size, Type;
    DWORD Id;
    WORD Group;
    BYTE LogicalProcessorIndex, CoreIndex, LastLevelCacheIndex, NumaNodeIndex, EfficiencyClass;
    BYTE AllFlags;
    DWORD Reserved;
    DWORD64 AllocationTag;
} VX_CPU_SET_INFO;
typedef char vx_cpu_set_size_check[sizeof(VX_CPU_SET_INFO) == 32 ? 1 : -1];

static ULONG_PTR all_processors(void)
{
    DWORD_PTR mine, all;
    return GetProcessAffinityMask(GetCurrentProcess(), &mine, &all) && all ? all : 1;
}

static BYTE lowest(ULONG_PTR m) { BYTE i = 0; while (i < sizeof(m) * 8 - 1 && !((m >> i) & 1)) i++; return i; }

/* Which processors share a core and the largest cache comes from
 * GetLogicalProcessorInformation (Vista). The indexes are, as documented, the
 * same for the processors that share it: the lowest of their numbers. */
VX_EXPORT BOOL WINAPI vx_GetSystemCpuSetInformation(PVOID info, ULONG len, PULONG ret, HANDLE proc, ULONG flags)
{
    ULONG_PTR all = all_processors();
    SYSTEM_LOGICAL_PROCESSOR_INFORMATION *lp = NULL;
    DWORD need = 0, bytes = 0, i, k, n = 0, level = 0;
    VX_CPU_SET_INFO *c = info;
    VX_TRACE("GetSystemCpuSetInformation");
    if (!ret) { SetLastError(ERROR_NOACCESS); return FALSE; }
    *ret = 0;
    if (flags) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (proc && !GetProcessId(proc)) return FALSE;
    if (!info && len) { SetLastError(ERROR_NOACCESS); return FALSE; }
    for (i = 0; i < sizeof(all) * 8; i++) if ((all >> i) & 1) need += sizeof(*c);
    *ret = need;
    if (len < need) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return FALSE; }
    GetLogicalProcessorInformation(NULL, &bytes);
    if (bytes && (lp = HeapAlloc(GetProcessHeap(), 0, bytes)) && GetLogicalProcessorInformation(lp, &bytes)) n = bytes / sizeof(*lp);
    for (k = 0; k < n; k++)
        if (lp[k].Relationship == RelationCache && lp[k].Cache.Type != CacheInstruction && lp[k].Cache.Level > level) level = lp[k].Cache.Level;
    vx_memset(info, 0, need);
    for (i = 0; i < sizeof(all) * 8; i++) {
        ULONG_PTR bit = (ULONG_PTR)1 << i;
        if (!(all & bit)) continue;
        c->Size = sizeof(*c);
        c->Type = 0;                    /* CpuSetInformation */
        c->Id = FIRST_ID + i;
        c->LogicalProcessorIndex = c->CoreIndex = c->LastLevelCacheIndex = (BYTE)i;
        for (k = 0; k < n; k++) {
            if (!(lp[k].ProcessorMask & bit)) continue;
            if (lp[k].Relationship == RelationProcessorCore) c->CoreIndex = lowest(lp[k].ProcessorMask);
            else if (lp[k].Relationship == RelationNumaNode) c->NumaNodeIndex = lowest(lp[k].ProcessorMask);
            else if (lp[k].Relationship == RelationCache && lp[k].Cache.Level == level && lp[k].Cache.Type != CacheInstruction)
                c->LastLevelCacheIndex = lowest(lp[k].ProcessorMask);
        }
        c++;
    }
    if (lp) HeapFree(GetProcessHeap(), 0, lp);
    return TRUE;
}

static BOOL ids_to_mask(const ULONG *ids, ULONG n, ULONG_PTR *mask)
{
    ULONG_PTR all = all_processors();
    ULONG i;
    *mask = 0;
    if (n && !ids) { SetLastError(ERROR_NOACCESS); return FALSE; }
    for (i = 0; i < n; i++) {
        ULONG k = ids[i] - FIRST_ID;
        if (ids[i] < FIRST_ID || k >= sizeof(all) * 8 || !((all >> k) & 1)) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
        *mask |= (ULONG_PTR)1 << k;
    }
    return TRUE;
}

static BOOL mask_to_ids(ULONG_PTR mask, PULONG ids, ULONG cap, PULONG req)
{
    ULONG i, n = 0;
    if (!req) { SetLastError(ERROR_NOACCESS); return FALSE; }
    for (i = 0; i < sizeof(mask) * 8; i++) if ((mask >> i) & 1) n++;
    *req = n;
    if (n > cap || (n && !ids)) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return FALSE; }
    for (i = 0; i < sizeof(mask) * 8; i++) if ((mask >> i) & 1) *ids++ = FIRST_ID + i;
    return TRUE;
}

/* GROUP_AFFINITYs to one mask; the other groups have no processors */
static BOOL groups_to_mask(const GROUP_AFFINITY *g, USHORT n, ULONG_PTR *mask)
{
    ULONG_PTR all = all_processors();
    USHORT i;
    *mask = 0;
    if (n && !g) { SetLastError(ERROR_NOACCESS); return FALSE; }
    for (i = 0; i < n; i++) {
        if (g[i].Group || (g[i].Mask & ~all)) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
        *mask |= g[i].Mask;
    }
    return TRUE;
}

static BOOL mask_to_groups(ULONG_PTR mask, PGROUP_AFFINITY g, USHORT cap, PUSHORT req)
{
    if (!req) { SetLastError(ERROR_NOACCESS); return FALSE; }
    *req = mask ? 1 : 0;
    if (!mask) return TRUE;
    if (!cap || !g) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return FALSE; }
    vx_memset(g, 0, sizeof(*g));
    g->Mask = mask;
    return TRUE;
}

/* The sets chosen for a thread are kept, and applied as its affinity as far as
 * the process's own mask allows (Windows 10 lets a hard affinity win too).
 * Given up again, the thread gets the affinity it had, unless the program has
 * set another meanwhile. */
static BOOL select_thread(HANDLE t, ULONG_PTR mask)
{
    ULONGLONG born;
    DWORD tid, e;
    DWORD_PTR mine, all, old;
    BOOL ours;
    HANDLE q;
    rec *r;
    if ((e = identify(t, &tid, &born, &ours))) { SetLastError(e); return FALSE; }
    if (!ours) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
    if (!(q = with_access(t, THREAD_SET_INFORMATION | THREAD_QUERY_INFORMATION))) return FALSE;
    AcquireSRWLockExclusive(&g_lock);
    r = find_rec(tid, born, mask != 0);
    if (!r && mask) { ReleaseSRWLockExclusive(&g_lock); CloseHandle(q); SetLastError(ERROR_NOT_ENOUGH_MEMORY); return FALSE; }
    if (r) {
        if (r->applied) {               /* back to what it was, if it still is what was set here */
            old = SetThreadAffinityMask(q, r->before);
            if (old && old != r->applied) SetThreadAffinityMask(q, old);
            r->applied = 0;
        }
        r->sets = mask;
        if (mask && GetProcessAffinityMask(GetCurrentProcess(), &mine, &all) && (mask & mine)) {
            old = SetThreadAffinityMask(q, mask & mine);
            if (old && (old & mask & mine)) {
                r->before = old;
                r->applied = mask & mine & old;
                if (r->applied != (mask & mine)) SetThreadAffinityMask(q, r->applied);
            } else if (old) SetThreadAffinityMask(q, old);      /* its own affinity leaves none of them: that wins */
        }
    }
    ReleaseSRWLockExclusive(&g_lock);
    CloseHandle(q);
    return TRUE;
}

static BOOL selected(HANDLE t, ULONG_PTR *mask)
{
    ULONGLONG born;
    DWORD tid, e;
    BOOL ours;
    rec *r;
    *mask = 0;
    if ((e = identify(t, &tid, &born, &ours))) { SetLastError(e); return FALSE; }
    if (!ours) return TRUE;             /* no other process has any here */
    AcquireSRWLockShared(&g_lock);
    if ((r = find_rec(tid, born, FALSE))) *mask = r->sets;
    ReleaseSRWLockShared(&g_lock);
    return TRUE;
}

/* The process's default is kept and told, not applied: it is a preference for the
 * threads that chose none, the later ones too, which these Windows only know as
 * a hard limit (SetProcessAffinityMask) that threads' own choices could not leave. */
static ULONG_PTR g_default;

static BOOL own_process(HANDLE p, BOOL *ours)
{
    DWORD id = GetProcessId(p);
    if (!id) return FALSE;
    *ours = id == GetCurrentProcessId();
    return TRUE;
}

static BOOL set_default(HANDLE p, ULONG_PTR mask)
{
    BOOL ours;
    if (!own_process(p, &ours)) return FALSE;
    if (!ours) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
    if (mask) VX_TRACE("CPU sets for the process: kept, not applied");
    g_default = mask;
    return TRUE;
}

VX_EXPORT BOOL WINAPI vx_SetThreadSelectedCpuSets(HANDLE t, const ULONG *ids, ULONG n)
{
    ULONG_PTR m;
    VX_TRACE("SetThreadSelectedCpuSets");
    return ids_to_mask(ids, n, &m) && select_thread(t, m);
}

VX_EXPORT BOOL WINAPI vx_GetThreadSelectedCpuSets(HANDLE t, PULONG ids, ULONG cap, PULONG req)
{
    ULONG_PTR m;
    VX_TRACE("GetThreadSelectedCpuSets");
    return selected(t, &m) && mask_to_ids(m, ids, cap, req);
}

VX_EXPORT BOOL WINAPI vx_SetProcessDefaultCpuSets(HANDLE p, const ULONG *ids, ULONG n)
{
    ULONG_PTR m;
    VX_TRACE("SetProcessDefaultCpuSets");
    return ids_to_mask(ids, n, &m) && set_default(p, m);
}

VX_EXPORT BOOL WINAPI vx_GetProcessDefaultCpuSets(HANDLE p, PULONG ids, ULONG cap, PULONG req)
{
    BOOL ours;
    VX_TRACE("GetProcessDefaultCpuSets");
    return own_process(p, &ours) && mask_to_ids(ours ? g_default : 0, ids, cap, req);
}

/* the same with masks (Windows 11) */
VX_EXPORT BOOL WINAPI vx_SetThreadSelectedCpuSetMasks(HANDLE t, PGROUP_AFFINITY g, USHORT n)
{
    ULONG_PTR m;
    VX_TRACE("SetThreadSelectedCpuSetMasks");
    return groups_to_mask(g, n, &m) && select_thread(t, m);
}

VX_EXPORT BOOL WINAPI vx_GetThreadSelectedCpuSetMasks(HANDLE t, PGROUP_AFFINITY g, USHORT cap, PUSHORT req)
{
    ULONG_PTR m;
    VX_TRACE("GetThreadSelectedCpuSetMasks");
    return selected(t, &m) && mask_to_groups(m, g, cap, req);
}

VX_EXPORT BOOL WINAPI vx_SetProcessDefaultCpuSetMasks(HANDLE p, PGROUP_AFFINITY g, USHORT n)
{
    ULONG_PTR m;
    VX_TRACE("SetProcessDefaultCpuSetMasks");
    return groups_to_mask(g, n, &m) && set_default(p, m);
}

VX_EXPORT BOOL WINAPI vx_GetProcessDefaultCpuSetMasks(HANDLE p, PGROUP_AFFINITY g, USHORT cap, PUSHORT req)
{
    BOOL ours;
    VX_TRACE("GetProcessDefaultCpuSetMasks");
    return own_process(p, &ours) && mask_to_groups(ours ? g_default : 0, g, cap, req);
}
