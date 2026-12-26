/* shelllink.c - shortcuts with an application ID, on Vista.
 *
 * Windows 7's taskbar groups windows by an "AppUserModelID", and programs put
 * theirs into their shortcuts: IShellLink -> IPropertyStore -> SetValue
 * (System.AppUserModel.ID) -> Commit (Microsoft Learn, "Application User Model
 * IDs (AppUserModelIDs)", "Where to assign an AppUserModelID"). Vista has no
 * such property, and the Commit of a new shortcut's store fails there with
 * E_INVALIDARG whatever was set (seen on Vista SP2). A program that takes that
 * seriously makes no shortcut at all, or stops (Discord's updater does).
 * Vista's taskbar has no use for the ID, so it is accepted here and never
 * reaches the shortcut, and the Commit that goes with it succeeds. The
 * shortcut itself (target, icon...) is written by IPersistFile::Save, which
 * works as ever.
 *
 * All shortcut objects of a process share shell32's one function table for
 * IPropertyStore; its SetValue and Commit entries are pointed here when the program makes
 * its first shortcut object. */
#include "../common/vx.h"

#if VX_OS < 601
#include <objbase.h>
#include <shlobj.h>
#include <propsys.h>
#include "olevx_int.h"

/* System.AppUserModel.*: ID (5), RelaunchCommand (2), ... (propkey.h) */
static const GUID g_appusermodel = { 0x9F4C2855, 0x9F79, 0x4B39, { 0xA8, 0xD0, 0xE1, 0xD4, 0x2D, 0xE1, 0xD5, 0xF3 } };

typedef HRESULT (STDMETHODCALLTYPE *set_fn)(IPropertyStore *, REFPROPERTYKEY, REFPROPVARIANT);
typedef HRESULT (STDMETHODCALLTYPE *commit_fn)(IPropertyStore *);
static set_fn volatile g_set;
static commit_fn volatile g_commit;
#define MAX_PS 64
static IPropertyStore *g_with_id[MAX_PS];
static SRWLOCK g_ps_lock = SRWLOCK_INIT;
static INIT_ONCE g_link_once = INIT_ONCE_STATIC_INIT;

static void track_ps(IPropertyStore *ps)
{
    int i, free_i = -1;
    AcquireSRWLockExclusive(&g_ps_lock);
    for (i = 0; i < MAX_PS; i++) {
        if (g_with_id[i] == ps) { ReleaseSRWLockExclusive(&g_ps_lock); return; }
        if (!g_with_id[i] && free_i < 0) free_i = i;
    }
    if (free_i < 0) free_i = 0;
    g_with_id[free_i] = ps;
    ReleaseSRWLockExclusive(&g_ps_lock);
}

static BOOL take_ps(IPropertyStore *ps)
{
    int i;
    BOOL found = FALSE;
    AcquireSRWLockExclusive(&g_ps_lock);
    for (i = 0; i < MAX_PS; i++) {
        if (g_with_id[i] == ps) { g_with_id[i] = NULL; found = TRUE; break; }
    }
    ReleaseSRWLockExclusive(&g_ps_lock);
    return found;
}

static HRESULT STDMETHODCALLTYPE set_value(IPropertyStore *ps, REFPROPERTYKEY key, REFPROPVARIANT v)
{
    if (key && IsEqualGUID(&key->fmtid, &g_appusermodel)) {
        vx_trace("shortcut: application ID accepted, not kept");
        track_ps(ps);
        return S_OK;
    }
    return g_set(ps, key, v);
}

static HRESULT STDMETHODCALLTYPE commit(IPropertyStore *ps)
{
    HRESULT hr = g_commit(ps);
    if (take_ps(ps) && hr == E_INVALIDARG) hr = S_OK;
    return hr;
}

BOOL point_at(void *const *slot, void *to, void *volatile *was)
{
    DWORD old;
    /* (32-bit Windows DLLs have such tables in the same pages as code) */
    if (!VirtualProtect((void *)slot, sizeof(*slot), PAGE_EXECUTE_READWRITE, &old)) return FALSE;
    *was = *slot;
    InterlockedExchangePointer((void *volatile *)slot, to);
    VirtualProtect((void *)slot, sizeof(*slot), old, &old);
    return TRUE;
}

static BOOL CALLBACK link_once_fn(PINIT_ONCE once, PVOID param, PVOID *ctx)
{
    IUnknown *link = (IUnknown *)param;
    IPropertyStore *ps;
    if (SUCCEEDED(link->lpVtbl->QueryInterface(link, &IID_IPropertyStore, (void **)&ps))) {
        if (point_at((void *const *)&ps->lpVtbl->Commit, (void *)commit, (void *volatile *)&g_commit))
            point_at((void *const *)&ps->lpVtbl->SetValue, (void *)set_value, (void *volatile *)&g_set);
        ps->lpVtbl->Release(ps);
    }
    return TRUE;
}

BOOL link_class(REFCLSID clsid)
{
    static const CLSID cls = { 0x00021401, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };       /* CLSID_ShellLink */
    return IsEqualCLSID(clsid, &cls);
}

void link_made(REFCLSID clsid, IUnknown *link)
{
    if (g_set || !link_class(clsid)) return;
    InitOnceExecuteOnce(&g_link_once, link_once_fn, link, NULL);
}
#endif
