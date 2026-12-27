/* factory.c - CoGetClassObject: the class factories of the classes that CoCreateInstance (wmi.c)
 * answers for in VistaExt's way.
 *
 * .NET (Core 3.0 to 10) never calls CoCreateInstance for a class of the program: it asks for the class's factory and
 * has that make the object. So its programs missed what CoCreateInstance does here: ShareX 21 ended after each
 * picture of the screen, because Vista's taskbar object has no ITaskbarList4; NAudio's programs were silent, because
 * Vista's sound client does not convert formats.
 *
 * The factory made here only passes on: its objects are vx_CoCreateInstance's. All other classes, other computers and
 * other interfaces of a factory are Windows' own affair. */
#include "../common/vx.h"
#define COBJMACROS
#include <objbase.h>
#include "olevx_int.h"
#include "activate.h"
#include "../common/audioconv.h"

HRESULT WINAPI vx_CoCreateInstance(REFCLSID clsid, IUnknown *outer, DWORD ctx, REFIID iid, void **out);

static const GUID iid_unk = { 0x00000000, 0x0000, 0x0000, { 0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
static const GUID iid_fac = { 0x00000001, 0x0000, 0x0000, { 0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };

typedef struct { IClassFactory i; LONG refs; CLSID cls; DWORD ctx; } factory;

static HRESULT STDMETHODCALLTYPE f_qi(IClassFactory *f, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!iid) return E_INVALIDARG;
    if (!IsEqualGUID(iid, &iid_unk) && !IsEqualGUID(iid, &iid_fac)) return E_NOINTERFACE;
    InterlockedIncrement(&((factory *)f)->refs);
    *out = f;
    return S_OK;
}
static ULONG STDMETHODCALLTYPE f_addref(IClassFactory *f) { return (ULONG)InterlockedIncrement(&((factory *)f)->refs); }
static ULONG STDMETHODCALLTYPE f_release(IClassFactory *f)
{
    LONG n = InterlockedDecrement(&((factory *)f)->refs);
    if (!n) HeapFree(GetProcessHeap(), 0, f);
    return (ULONG)n;
}
static HRESULT STDMETHODCALLTYPE f_make(IClassFactory *f, IUnknown *outer, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    return vx_CoCreateInstance(&((factory *)f)->cls, outer, ((factory *)f)->ctx, iid, out);
}
static HRESULT STDMETHODCALLTYPE f_lock(IClassFactory *f, BOOL lock) { return S_OK; }      /* olevx stays loaded */

static IClassFactoryVtbl g_vt = { f_qi, f_addref, f_release, f_make, f_lock };

/* Windows' answer to the question for the factory was hr: is this a class that CoCreateInstance has something for? */
static BOOL ours(REFCLSID clsid, HRESULT hr)
{
    if (activation_class(clsid) || (SUCCEEDED(hr) && vx_audio_class(clsid))) return TRUE;
#if VX_OS < 601
    if (SUCCEEDED(hr)) return taskbar_class(clsid) || link_class(clsid);
#endif
#if VX_OS < 602
    return older_class(clsid, hr) || dmanip_class(clsid, hr);
#else
    return FALSE;
#endif
}

VX_EXPORT HRESULT WINAPI vx_CoGetClassObject(REFCLSID clsid, DWORD ctx, COSERVERINFO *srv, REFIID iid, void **out)
{
    HRESULT hr = CoGetClassObject(clsid, ctx, srv, iid, out);
    factory *f;
    if (srv || !clsid || !iid || !out || !ours(clsid, hr)) return hr;
    if (!IsEqualGUID(iid, &iid_unk) && !IsEqualGUID(iid, &iid_fac)) return hr;
    if (!(f = HeapAlloc(GetProcessHeap(), 0, sizeof(*f)))) return hr;
    VX_TRACE("CoGetClassObject: a class VistaExt has something for");
    f->i.lpVtbl = &g_vt; f->refs = 1; f->cls = *clsid; f->ctx = ctx;
    if (SUCCEEDED(hr) && *out) IUnknown_Release((IUnknown *)*out);
    *out = f;
    return S_OK;
}
