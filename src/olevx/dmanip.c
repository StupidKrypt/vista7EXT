/* dmanip.c - Direct Manipulation (Windows 8) on Vista and 7: there, and never a gesture.
 *
 * Programs use it to take scrolling and pinching from a precision touchpad or a touch screen:
 * they are told of a finger (WM_POINTER..., DM_POINTERHITTEST), hand it to a viewport
 * (SetContact), and the viewport reports the movement to a handler. Vista and 7 send none of
 * these messages (a touchpad there is a mouse, with a wheel), so there is never a finger to hand
 * over and nothing to report. Discord's Phoenix client (gpui, window/direct_manipulation.rs) makes
 * a manager and a viewport with each window and ends when it cannot.
 *
 * So the objects are made, keep what they are told, and stay "ready". What would need a
 * finger, or draws (contents, compositors), is refused. */
#include "../common/vx.h"

#if VX_OS < 602
#define COBJMACROS
#include <objbase.h>
#include <directmanipulation.h>
#include "olevx_int.h"

static const GUID cls_manager = { 0x54e211b6, 0x3650, 0x4f75, { 0x83, 0x34, 0xfa, 0x35, 0x95, 0x98, 0xe1, 0xc5 } };
static const GUID iid_unk     = { 0x00000000, 0x0000, 0x0000, { 0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
static const GUID iid_manager = { 0xfbf5d3b4, 0x70c7, 0x4163, { 0x93, 0x22, 0x5a, 0x6f, 0x66, 0x0d, 0x6f, 0xbc } };
static const GUID iid_updates = { 0xb0ae62fd, 0xbe34, 0x46e7, { 0x9c, 0xaa, 0xd3, 0x61, 0xfa, 0xcb, 0xb9, 0xcc } };
static const GUID iid_view    = { 0x28b85a3d, 0x60a0, 0x48bd, { 0x9b, 0xa1, 0x5c, 0xe8, 0xd9, 0xea, 0x3a, 0x6d } };

#define NEW(T) ((T *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(T)))
#define FREE(p) HeapFree(GetProcessHeap(), 0, p)
#define NO(what) (vx_trace("Direct Manipulation: " what " is not there on this Windows"), E_NOTIMPL)

static HRESULT give(void *obj, REFIID iid, const GUID *is, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!iid || (!IsEqualGUID(iid, &iid_unk) && !IsEqualGUID(iid, is))) return E_NOINTERFACE;
    IUnknown_AddRef((IUnknown *)obj);
    *out = obj;
    return S_OK;
}

/* ---- the update manager ----------------------------------------------------- */
typedef struct { IDirectManipulationUpdateManager i; LONG refs; } updates;
#define U IDirectManipulationUpdateManager *t
static HRESULT STDMETHODCALLTYPE u_qi(U, REFIID iid, void **out) { return give(t, iid, &iid_updates, out); }
static ULONG STDMETHODCALLTYPE u_addref(U) { return (ULONG)InterlockedIncrement(&((updates *)t)->refs); }
static ULONG STDMETHODCALLTYPE u_release(U) { LONG n = InterlockedDecrement(&((updates *)t)->refs); if (!n) FREE(t); return (ULONG)n; }
static HRESULT STDMETHODCALLTYPE u_register(U, HANDLE h, IDirectManipulationUpdateHandler *handler, DWORD *cookie) { if (cookie) *cookie = 0; return NO("RegisterWaitHandleCallback"); }
static HRESULT STDMETHODCALLTYPE u_unregister(U, DWORD cookie) { return E_INVALIDARG; }
static HRESULT STDMETHODCALLTYPE u_update(U, IDirectManipulationFrameInfoProvider *frame) { return S_FALSE; }     /* nothing moves: as Windows 8 */
static IDirectManipulationUpdateManagerVtbl g_uvt = { u_qi, u_addref, u_release, u_register, u_unregister, u_update };

/* ---- a viewport --------------------------------------------------------------- */
#define HANDLERS 8
typedef struct {
    IDirectManipulationViewport i;
    LONG refs;
    SRWLOCK lock;
    DIRECTMANIPULATION_STATUS status;
    RECT rect;
    IUnknown *tag;
    UINT32 tag_id;
    IDirectManipulationViewportEventHandler *handler[HANDLERS];
} view;
#define V IDirectManipulationViewport *t
#define VIEW ((view *)t)

static void drop_handlers(view *v)
{
    IDirectManipulationViewportEventHandler *h[HANDLERS];
    int i;
    AcquireSRWLockExclusive(&v->lock);
    for (i = 0; i < HANDLERS; i++) { h[i] = v->handler[i]; v->handler[i] = NULL; }
    ReleaseSRWLockExclusive(&v->lock);
    for (i = 0; i < HANDLERS; i++) if (h[i]) IUnknown_Release((IUnknown *)h[i]);
}
static HRESULT STDMETHODCALLTYPE v_qi(V, REFIID iid, void **out) { return give(t, iid, &iid_view, out); }
static ULONG STDMETHODCALLTYPE v_addref(V) { return (ULONG)InterlockedIncrement(&VIEW->refs); }
static ULONG STDMETHODCALLTYPE v_release(V)
{
    LONG n = InterlockedDecrement(&VIEW->refs);
    if (!n) { drop_handlers(VIEW); if (VIEW->tag) IUnknown_Release(VIEW->tag); FREE(t); }
    return (ULONG)n;
}
static HRESULT STDMETHODCALLTYPE v_enable(V) { VIEW->status = DIRECTMANIPULATION_READY; return S_OK; }
static HRESULT STDMETHODCALLTYPE v_disable(V) { VIEW->status = DIRECTMANIPULATION_DISABLED; return S_OK; }
static HRESULT STDMETHODCALLTYPE v_contact(V, UINT32 id) { return NO("SetContact"); }
static HRESULT STDMETHODCALLTYPE v_nocontact(V, UINT32 id) { return S_OK; }
static HRESULT STDMETHODCALLTYPE v_ok(V) { return S_OK; }
static HRESULT STDMETHODCALLTYPE v_stop(V) { return S_FALSE; }                         /* nothing to stop: as Windows 8 */
static HRESULT STDMETHODCALLTYPE v_status(V, DIRECTMANIPULATION_STATUS *s) { if (!s) return E_POINTER; *s = VIEW->status; return S_OK; }
static HRESULT STDMETHODCALLTYPE v_get_tag(V, REFIID iid, void **obj, UINT32 *id)
{
    if (id) *id = VIEW->tag_id;
    if (!obj) return S_OK;
    *obj = NULL;
    return VIEW->tag ? IUnknown_QueryInterface(VIEW->tag, iid, obj) : S_OK;
}
static HRESULT STDMETHODCALLTYPE v_set_tag(V, IUnknown *obj, UINT32 id)
{
    IUnknown *old = VIEW->tag;
    if (obj) IUnknown_AddRef(obj);
    VIEW->tag = obj; VIEW->tag_id = id;
    if (old) IUnknown_Release(old);
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE v_get_rect(V, RECT *r) { if (!r) return E_POINTER; *r = VIEW->rect; return S_OK; }
static HRESULT STDMETHODCALLTYPE v_set_rect(V, const RECT *r) { if (!r) return E_POINTER; VIEW->rect = *r; return S_OK; }
static HRESULT STDMETHODCALLTYPE v_zoom(V, const float l, const float tp, const float r, const float b, BOOL animate) { return S_OK; }
static HRESULT STDMETHODCALLTYPE v_matrix(V, const float *m, DWORD n) { return m && n == 6 ? S_OK : E_INVALIDARG; }
static HRESULT STDMETHODCALLTYPE v_primary(V, REFIID iid, void **out) { if (out) *out = NULL; return NO("GetPrimaryContent"); }
static HRESULT STDMETHODCALLTYPE v_content(V, IDirectManipulationContent *c) { return NO("a viewport's content"); }
static HRESULT STDMETHODCALLTYPE v_options(V, DIRECTMANIPULATION_VIEWPORT_OPTIONS o) { return S_OK; }
static HRESULT STDMETHODCALLTYPE v_config(V, DIRECTMANIPULATION_CONFIGURATION c) { return S_OK; }
static HRESULT STDMETHODCALLTYPE v_gesture(V, DIRECTMANIPULATION_GESTURE_CONFIGURATION c) { return S_OK; }
static HRESULT STDMETHODCALLTYPE v_chain(V, DIRECTMANIPULATION_MOTION_TYPES m) { return S_OK; }
static HRESULT STDMETHODCALLTYPE v_add(V, HWND w, IDirectManipulationViewportEventHandler *h, DWORD *cookie)
{
    int i;
    if (!h || !cookie) return E_INVALIDARG;
    AcquireSRWLockExclusive(&VIEW->lock);
    for (i = 0; i < HANDLERS && VIEW->handler[i]; i++) ;
    if (i < HANDLERS) { IUnknown_AddRef((IUnknown *)h); VIEW->handler[i] = h; }
    ReleaseSRWLockExclusive(&VIEW->lock);
    *cookie = i < HANDLERS ? (DWORD)i + 1 : 0;
    return i < HANDLERS ? S_OK : E_OUTOFMEMORY;
}
static HRESULT STDMETHODCALLTYPE v_remove(V, DWORD cookie)
{
    IDirectManipulationViewportEventHandler *h = NULL;
    AcquireSRWLockExclusive(&VIEW->lock);
    if (cookie && cookie <= HANDLERS) { h = VIEW->handler[cookie - 1]; VIEW->handler[cookie - 1] = NULL; }
    ReleaseSRWLockExclusive(&VIEW->lock);
    if (!h) return E_INVALIDARG;
    IUnknown_Release((IUnknown *)h);
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE v_mode(V, DIRECTMANIPULATION_INPUT_MODE m) { return S_OK; }
/* the end of a viewport: a handler often holds it in turn */
static HRESULT STDMETHODCALLTYPE v_abandon(V) { VIEW->status = DIRECTMANIPULATION_BUILDING; drop_handlers(VIEW); return S_OK; }
static IDirectManipulationViewportVtbl g_vvt = {
    v_qi, v_addref, v_release, v_enable, v_disable, v_contact, v_nocontact, v_ok, v_status, v_get_tag, v_set_tag, v_get_rect, v_set_rect, v_zoom,
    v_matrix, v_matrix, v_primary, v_content, v_content, v_options, v_config, v_config, v_config, v_gesture, v_chain, v_add, v_remove, v_mode, v_mode, v_stop, v_abandon,
};

/* ---- the manager ---------------------------------------------------------------- */
typedef struct { IDirectManipulationManager i; LONG refs; } manager;
#define M IDirectManipulationManager *t
static HRESULT STDMETHODCALLTYPE m_qi(M, REFIID iid, void **out) { return give(t, iid, &iid_manager, out); }
static ULONG STDMETHODCALLTYPE m_addref(M) { return (ULONG)InterlockedIncrement(&((manager *)t)->refs); }
static ULONG STDMETHODCALLTYPE m_release(M) { LONG n = InterlockedDecrement(&((manager *)t)->refs); if (!n) FREE(t); return (ULONG)n; }
static HRESULT STDMETHODCALLTYPE m_window(M, HWND w) { return IsWindow(w) ? S_OK : E_INVALIDARG; }
static HRESULT STDMETHODCALLTYPE m_deactivate(M, HWND w) { return S_OK; }                /* (the window may be gone) */
static HRESULT STDMETHODCALLTYPE m_hittest(M, HWND w, HWND target, DIRECTMANIPULATION_HITTEST_TYPE type) { return S_OK; }
static HRESULT STDMETHODCALLTYPE m_input(M, const MSG *msg, BOOL *handled) { if (!msg || !handled) return E_POINTER; *handled = FALSE; return S_OK; }
static HRESULT STDMETHODCALLTYPE m_updates(M, REFIID iid, void **out)
{
    updates *u = NEW(updates);
    HRESULT hr;
    if (!u) return E_OUTOFMEMORY;
    u->i.lpVtbl = &g_uvt; u->refs = 1;
    hr = u_qi(&u->i, iid, out);
    u_release(&u->i);
    return hr;
}
static HRESULT STDMETHODCALLTYPE m_view(M, IDirectManipulationFrameInfoProvider *frame, HWND w, REFIID iid, void **out)
{
    view *v;
    HRESULT hr;
    if (out) *out = NULL;
    if (!IsWindow(w)) return E_INVALIDARG;
    if (!(v = NEW(view))) return E_OUTOFMEMORY;
    v->i.lpVtbl = &g_vvt; v->refs = 1; v->status = DIRECTMANIPULATION_BUILDING;
    hr = v_qi(&v->i, iid, out);
    v_release(&v->i);
    return hr;
}
static HRESULT STDMETHODCALLTYPE m_content(M, IDirectManipulationFrameInfoProvider *frame, REFCLSID cls, REFIID iid, void **out) { if (out) *out = NULL; return NO("CreateContent"); }
static IDirectManipulationManagerVtbl g_mvt = { m_qi, m_addref, m_release, m_window, m_deactivate, m_hittest, m_input, m_updates, m_view, m_content };

/* CoCreateInstance for the class, after Windows' answer hr; FALSE: not this class */
BOOL dmanip_class(REFCLSID clsid, HRESULT hr) { return hr == REGDB_E_CLASSNOTREG && clsid && IsEqualGUID(clsid, &cls_manager); }

BOOL dmanip_made(REFCLSID clsid, IUnknown *outer, REFIID iid, void **out, HRESULT *hr)
{
    manager *m;
    if (!dmanip_class(clsid, *hr) || outer || !out) return FALSE;
    VX_TRACE("Direct Manipulation: VistaExt's, without gestures");
    if (!(m = NEW(manager))) { *hr = E_OUTOFMEMORY; return TRUE; }
    m->i.lpVtbl = &g_mvt; m->refs = 1;
    *hr = m_qi(&m->i, iid, out);
    m_release(&m->i);
    return TRUE;
}
#endif
