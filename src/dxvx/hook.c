/* hook.c - Windows' own DXGI objects, with more methods: entries of their vtables pointed at
 * dxvx, and tear-off interfaces. dxvx.c says why. */
#include "dxvx_int.h"

const GUID dx_iid_unk = { 0x00000000, 0x0000, 0x0000, { 0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };

BOOL dx_one_of(REFIID iid, const GUID *list, int n)
{
    int i;
    for (i = 0; iid && i < n; i++) if (IsEqualGUID(iid, &list[i])) return TRUE;
    return FALSE;
}

HMODULE dx_system(const WCHAR *dll)
{
    WCHAR p[MAX_PATH];
    UINT n = GetSystemDirectoryW(p, MAX_PATH - 32);
    if (!n || n >= MAX_PATH - 32) return NULL;
    p[n] = '\\';
    vx_wcscpyn(p + n + 1, dll, MAX_PATH - n - 1);
    return LoadLibraryExW(p, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
}

/* ---- Vtable entries. A class of dxgi.dll has one table, in the DLL's image, for all its objects
 * (Microsoft's symbols, all five versions). Entries are only added; the count is written last, so
 * readers need no lock. */
static struct { void *const *vt; void *to, *was; } g_hooks[64];
static volatile LONG g_nhooks;
static SRWLOCK g_hook_lock = SRWLOCK_INIT;

BOOL dx_hook(void *obj, UINT slot, void *to)
{
    void *const *vt = *(void *const **)obj;
    void **at = (void **)&vt[slot];
    MEMORY_BASIC_INFORMATION mi;
    DWORD old;
    LONG i;
    BOOL ok;
    for (i = 0; i < g_nhooks; i++) if (g_hooks[i].vt == vt && g_hooks[i].to == to) return TRUE;
    /* (a table outside a DLL is another program's copy of it, for one object, and goes with it) */
    if (!VirtualQuery(vt, &mi, sizeof(mi)) || mi.Type != MEM_IMAGE) return FALSE;
    AcquireSRWLockExclusive(&g_hook_lock);
    for (i = 0; i < g_nhooks; i++) if (g_hooks[i].vt == vt && g_hooks[i].to == to) break;
    /* (on Vista and 8 the tables share pages with code, which must stay executable meanwhile) */
    if (i == g_nhooks && i < (LONG)(sizeof(g_hooks) / sizeof(g_hooks[0])) &&
        VirtualProtect(at, sizeof(*at), mi.Protect & 0xF0 ? PAGE_EXECUTE_READWRITE : PAGE_READWRITE, &old)) {
        g_hooks[i].vt = vt;
        g_hooks[i].to = to;
        g_hooks[i].was = *at;
        InterlockedExchange(&g_nhooks, i + 1);
        InterlockedExchangePointer((void *volatile *)at, to);
        VirtualProtect(at, sizeof(*at), old, &old);
    }
    ok = i < g_nhooks;
    ReleaseSRWLockExclusive(&g_hook_lock);
    return ok;
}

BOOL dx_hook_qi(void *obj, void *to)
{
    IUnknown *u = NULL;
    if (!dx_hook(obj, 0, to)) return FALSE;
    /* (the object's IUnknown may be another of its tables) */
    if (SUCCEEDED(((IUnknown *)obj)->lpVtbl->QueryInterface((IUnknown *)obj, &dx_iid_unk, (void **)&u)) && u) {
        dx_hook(u, 0, to);
        u->lpVtbl->Release(u);
    }
    return TRUE;
}

void *dx_was(void *obj, void *to)
{
    void *const *vt = *(void *const **)obj;
    void *any = NULL;
    LONG i;
    for (i = 0; i < g_nhooks; i++) {
        if (g_hooks[i].to != to) continue;
        if (g_hooks[i].vt == vt) return g_hooks[i].was;
        if (!any) any = g_hooks[i].was;
    }
    return any;    /* another program's copy of a table (overlays make them): the same class */
}

/* ---- Tear-offs. All of them are in a list; the object's private data holds each, and lets go of it
 * when the object ends. The list's lock is never held during a call into dxgi.dll, which has locks
 * of its own and may be inside them when it ends an object. */
static dx_tear *g_tears;
static SRWLOCK g_tear_lock = SRWLOCK_INIT;
static const GUID g_hold_key = { 0x7d2b6c1e, 0x9a40, 0x4f0b, { 0xb6, 0x3c, 0x58, 0x1f, 0x0e, 0x7a, 0x92, 0xd4 } };

static dx_tear *of_hold(void *hold) { return (dx_tear *)((BYTE *)hold - offsetof(dx_tear, hold_vt)); }
static HRESULT STDMETHODCALLTYPE hold_qi(void *me, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!iid || !IsEqualGUID(iid, &dx_iid_unk)) return E_NOINTERFACE;
    InterlockedIncrement(&of_hold(me)->refs);
    *out = me;
    return S_OK;
}
static ULONG STDMETHODCALLTYPE hold_addref(void *me) { return (ULONG)InterlockedIncrement(&of_hold(me)->refs); }
static ULONG STDMETHODCALLTYPE hold_release(void *me)
{
    dx_tear *t = of_hold(me), **p;
    LONG n = InterlockedDecrement(&t->refs);
    if (n) return (ULONG)n;
    AcquireSRWLockExclusive(&g_tear_lock);
    for (p = &g_tears; *p; p = &(*p)->next) if (*p == t) { *p = t->next; break; }
    ReleaseSRWLockExclusive(&g_tear_lock);
    if (t->done) t->done(t);
    dx_free(t);
    return 0;
}
static const void *const g_hold_vt[3] = { (void *)hold_qi, (void *)hold_addref, (void *)hold_release };

HRESULT STDMETHODCALLTYPE dx_tear_qi(dx_tear *t, REFIID iid, void **out) { return t->real->lpVtbl->QueryInterface(t->real, iid, out); }
ULONG STDMETHODCALLTYPE dx_tear_addref(dx_tear *t) { return t->real->lpVtbl->AddRef(t->real); }
ULONG STDMETHODCALLTYPE dx_tear_release(dx_tear *t) { return t->real->lpVtbl->Release(t->real); }

static dx_tear *look(void *real)
{
    dx_tear *t = g_tears;
    while (t && t->real != real) t = t->next;
    return t;
}
dx_tear *dx_find(void *real)
{
    dx_tear *t;
    AcquireSRWLockShared(&g_tear_lock);
    t = look(real);
    ReleaseSRWLockShared(&g_tear_lock);
    return t;
}

dx_tear *dx_tear_of(void *real, SIZE_T size, void (*init)(dx_tear *))
{
    IDXGIObject *o = (IDXGIObject *)real;
    dx_tear *t = dx_find(real), *had, **p;
    HRESULT hr;
    if (t) return t;
    if (!(t = dx_zalloc(size))) return NULL;
    t->hold_vt = g_hold_vt;
    t->refs = 1;
    t->real = (IUnknown *)real;
    init(t);
    AcquireSRWLockExclusive(&g_tear_lock);
    if (!(had = look(real))) { t->next = g_tears; g_tears = t; }
    ReleaseSRWLockExclusive(&g_tear_lock);
    if (had) { dx_free(t); return had; }
    hr = o->lpVtbl->SetPrivateDataInterface(o, &g_hold_key, (IUnknown *)&t->hold_vt);
    if (FAILED(hr)) {
        /* nothing would tell when the object ends: out of the list; the memory stays, another thread may have found it */
        AcquireSRWLockExclusive(&g_tear_lock);
        for (p = &g_tears; *p; p = &(*p)->next) if (*p == t) { *p = t->next; break; }
        ReleaseSRWLockExclusive(&g_tear_lock);
        return NULL;
    }
    hold_release(&t->hold_vt);
    return t;
}
