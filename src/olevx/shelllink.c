/* shelllink.c - shortcuts with an application ID, on Vista.
 *
 * Windows 7's taskbar groups windows by an "AppUserModelID", and programs put
 * theirs into their shortcuts: IShellLink -> IPropertyStore -> SetValue
 * (System.AppUserModel.ID) -> Commit (Microsoft Learn, "Application User Model
 * IDs (AppUserModelIDs)", "Where to assign an AppUserModelID"). Vista has no
 * such property and refuses it; a program that takes the refusal seriously
 * makes no shortcut at all, or stops (Discord's updater does). Vista's taskbar
 * has no use for the ID, so it is accepted and left out: everything else of the
 * shortcut stays as it is.
 *
 * All shortcut objects of a process share shell32's one function table for
 * IPropertyStore; its SetValue entry is pointed here when the program makes
 * its first shortcut object. */
#include "../common/vx.h"

#if VX_OS < 601
#include <objbase.h>
#include <shlobj.h>
#include <propsys.h>

/* System.AppUserModel.*: ID (5), RelaunchCommand (2), ... (propkey.h) */
static const GUID g_appusermodel = { 0x9F4C2855, 0x9F79, 0x4B39, { 0xA8, 0xD0, 0xE1, 0xD4, 0x2D, 0xE1, 0xD5, 0xF3 } };

typedef HRESULT (STDMETHODCALLTYPE *set_fn)(IPropertyStore *, REFPROPERTYKEY, REFPROPVARIANT);
static set_fn volatile g_set;

static HRESULT STDMETHODCALLTYPE set_value(IPropertyStore *ps, REFPROPERTYKEY key, REFPROPVARIANT v)
{
    HRESULT hr = g_set(ps, key, v);
    if (FAILED(hr) && key && IsEqualGUID(&key->fmtid, &g_appusermodel)) {
        vx_trace("shortcut: application ID accepted, not kept");
        hr = S_OK;
    }
    return hr;
}

void vx_link_made(REFCLSID clsid, IUnknown *link)
{
    static const CLSID cls = { 0x00021401, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };       /* CLSID_ShellLink */
    static volatile LONG once;
    IPropertyStore *ps;
    if (g_set || !IsEqualCLSID(clsid, &cls) || InterlockedExchange(&once, 1)) return;
    if (SUCCEEDED(link->lpVtbl->QueryInterface(link, &IID_IPropertyStore, (void **)&ps))) {
        set_fn *slot = (set_fn *)(void *)&ps->lpVtbl->SetValue;
        DWORD old;
        if (VirtualProtect(slot, sizeof(*slot), PAGE_READWRITE, &old)) {
            g_set = *slot;
            InterlockedExchangePointer((void *volatile *)slot, (void *)set_value);
            VirtualProtect(slot, sizeof(*slot), old, &old);
        }
        ps->lpVtbl->Release(ps);
    }
}
#endif
