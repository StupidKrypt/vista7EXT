/* taskbar.c - Windows 7's taskbar interfaces on Vista.
 *
 * ITaskbarList3 and 4 put a small picture or a progress bar on a program's taskbar button and
 * buttons under its preview. Vista's taskbar can do none of that, and its CLSID_TaskbarList says
 * E_NOINTERFACE. Programs made for Windows 10 do not expect that: OBS Studio 33 calls the object
 * without looking (platform-windows.cpp, TaskbarOverlaySetStatus) and ends as soon as a recording starts.
 *
 * So Vista's object gets the newer interfaces. What Vista's taskbar has is done by Vista;
 * what it lacks succeeds and shows nothing, as on Windows 7 with small taskbar buttons
 * (Microsoft Learn, ITaskbarList3::SetOverlayIcon: no overlay is shown there, and S_OK).
 * Nothing depends on it: Windows sends "TaskbarButtonCreated" from 7 on, which programs that ask wait for. */
#if VX_OS < 601
#include "../common/vx.h"
#define COBJMACROS
#include <objbase.h>
#include <shobjidl.h>
#include "olevx_int.h"

static const GUID clsid_list = { 0x56fdf344, 0xfd6d, 0x11d0, { 0x95, 0x8a, 0x00, 0x60, 0x97, 0xc9, 0xa0, 0x90 } };
static const GUID iid_unk    = { 0x00000000, 0x0000, 0x0000, { 0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
static const GUID iid_list   = { 0x56fdf342, 0xfd6d, 0x11d0, { 0x95, 0x8a, 0x00, 0x60, 0x97, 0xc9, 0xa0, 0x90 } };
static const GUID iid_list2  = { 0x602d4995, 0xb13a, 0x429b, { 0xa6, 0x6e, 0x19, 0x35, 0xe4, 0x4f, 0x43, 0x17 } };
static const GUID iid_list3  = { 0xea1afb91, 0x9e28, 0x4b86, { 0x90, 0xe9, 0x9e, 0x9f, 0x8a, 0x5e, 0xef, 0xaf } };
static const GUID iid_list4  = { 0xc43dc798, 0x95d1, 0x4bea, { 0x90, 0x30, 0xbb, 0x99, 0xe2, 0x98, 0x3a, 0x1a } };

typedef struct { ITaskbarList4 i; LONG refs; ITaskbarList2 *own; } list;
#define OWN(t) (((list *)(t))->own)

static HRESULT STDMETHODCALLTYPE t_qi(ITaskbarList4 *t, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!iid) return E_INVALIDARG;
    if (!IsEqualGUID(iid, &iid_unk) && !IsEqualGUID(iid, &iid_list) && !IsEqualGUID(iid, &iid_list2) &&
        !IsEqualGUID(iid, &iid_list3) && !IsEqualGUID(iid, &iid_list4)) return E_NOINTERFACE;
    InterlockedIncrement(&((list *)t)->refs);
    *out = t;
    return S_OK;
}
static ULONG STDMETHODCALLTYPE t_addref(ITaskbarList4 *t) { return (ULONG)InterlockedIncrement(&((list *)t)->refs); }
static ULONG STDMETHODCALLTYPE t_release(ITaskbarList4 *t)
{
    LONG n = InterlockedDecrement(&((list *)t)->refs);
    if (!n) {
        ITaskbarList2_Release(OWN(t));
        HeapFree(GetProcessHeap(), 0, t);
    }
    return (ULONG)n;
}
/* Vista's own */
static HRESULT STDMETHODCALLTYPE t_init(ITaskbarList4 *t) { return ITaskbarList2_HrInit(OWN(t)); }
static HRESULT STDMETHODCALLTYPE t_add(ITaskbarList4 *t, HWND w) { return ITaskbarList2_AddTab(OWN(t), w); }
static HRESULT STDMETHODCALLTYPE t_delete(ITaskbarList4 *t, HWND w) { return ITaskbarList2_DeleteTab(OWN(t), w); }
static HRESULT STDMETHODCALLTYPE t_activate(ITaskbarList4 *t, HWND w) { return ITaskbarList2_ActivateTab(OWN(t), w); }
static HRESULT STDMETHODCALLTYPE t_alt(ITaskbarList4 *t, HWND w) { return ITaskbarList2_SetActiveAlt(OWN(t), w); }
static HRESULT STDMETHODCALLTYPE t_full(ITaskbarList4 *t, HWND w, BOOL f) { return ITaskbarList2_MarkFullscreenWindow(OWN(t), w, f); }
/* what its taskbar cannot show */
static HRESULT STDMETHODCALLTYPE t_value(ITaskbarList4 *t, HWND w, ULONGLONG done, ULONGLONG all) { return S_OK; }
static HRESULT STDMETHODCALLTYPE t_state(ITaskbarList4 *t, HWND w, TBPFLAG f) { return S_OK; }
static HRESULT STDMETHODCALLTYPE t_register(ITaskbarList4 *t, HWND tab, HWND w) { return S_OK; }
static HRESULT STDMETHODCALLTYPE t_unregister(ITaskbarList4 *t, HWND tab) { return S_OK; }
static HRESULT STDMETHODCALLTYPE t_order(ITaskbarList4 *t, HWND tab, HWND before) { return S_OK; }
static HRESULT STDMETHODCALLTYPE t_active(ITaskbarList4 *t, HWND tab, HWND w, DWORD zero) { return S_OK; }
static HRESULT STDMETHODCALLTYPE t_buttons(ITaskbarList4 *t, HWND w, UINT n, THUMBBUTTON *b) { return S_OK; }
static HRESULT STDMETHODCALLTYPE t_images(ITaskbarList4 *t, HWND w, HIMAGELIST l) { return S_OK; }
static HRESULT STDMETHODCALLTYPE t_overlay(ITaskbarList4 *t, HWND w, HICON i, LPCWSTR text) { return S_OK; }
static HRESULT STDMETHODCALLTYPE t_text(ITaskbarList4 *t, HWND w, LPCWSTR text) { return S_OK; }
static HRESULT STDMETHODCALLTYPE t_clip(ITaskbarList4 *t, HWND w, RECT *r) { return S_OK; }
static HRESULT STDMETHODCALLTYPE t_tab(ITaskbarList4 *t, HWND tab, STPFLAG f) { return S_OK; }

static ITaskbarList4Vtbl g_vt = { t_qi, t_addref, t_release, t_init, t_add, t_delete, t_activate, t_alt, t_full, t_value, t_state,
    t_register, t_unregister, t_order, t_active, t_buttons, t_buttons, t_images, t_overlay, t_text, t_clip, t_tab };

BOOL taskbar_class(REFCLSID clsid) { return IsEqualGUID(clsid, &clsid_list); }

/* CoCreateInstance was asked for the taskbar: FALSE where it is about something else, and COM does it */
BOOL taskbar_made(REFCLSID clsid, IUnknown *outer, DWORD ctx, REFIID iid, void **out, HRESULT *hr)
{
    ITaskbarList2 *own = NULL;
    list *t;
    if (!clsid || !iid || !out || outer || !IsEqualGUID(clsid, &clsid_list)) return FALSE;
    *out = NULL;
    *hr = CoCreateInstance(clsid, NULL, ctx, &iid_list2, (void **)&own);
    if (FAILED(*hr) || !own) return FALSE;
    if (!(t = HeapAlloc(GetProcessHeap(), 0, sizeof(*t)))) {
        ITaskbarList2_Release(own);
        *hr = E_OUTOFMEMORY;
        return TRUE;
    }
    t->i.lpVtbl = &g_vt;
    t->refs = 1;
    t->own = own;
    *hr = t_qi(&t->i, iid, out);
    t_release(&t->i);
    return TRUE;
}
#endif
