/* A d2d1.dll for d2dtest.c: a factory that answers as Vista's and 7's do on a PC
 * without a 3D driver, and notes what it was asked for. As in Windows' (read
 * from Vista's and 7's d2d1.dll with Microsoft's public symbols): HARDWARE is
 * refused with D2DERR_NO_HARDWARE_DEVICE, DEFAULT and SOFTWARE get the software
 * device, and a factory for one thread has another function table than one for
 * more. */
#define COBJMACROS
#define INITGUID
#include "../../src/common/vx.h"
#include <objbase.h>
#include <d2d1.h>

#define NO_HARDWARE ((HRESULT)0x8899000BL)
__declspec(dllexport) D2D1_RENDER_TARGET_PROPERTIES fake_asked[8];
__declspec(dllexport) int fake_calls;
__declspec(dllexport) HRESULT fake_hardware = NO_HARDWARE, fake_software = S_OK;   /* the answers */

static LONG g_refs = 1;
typedef struct { void **vt; } obj;

static HRESULT STDMETHODCALLTYPE qi(obj *f, REFIID iid, void **out)
{
    if (!IsEqualGUID(iid, &IID_IUnknown) && !IsEqualGUID(iid, &IID_ID2D1Factory)) { *out = NULL; return E_NOINTERFACE; }
    g_refs++;
    *out = f;
    return S_OK;
}
static ULONG STDMETHODCALLTYPE addref(obj *f) { return (ULONG)++g_refs; }
static ULONG STDMETHODCALLTYPE release(obj *f) { return (ULONG)--g_refs; }
static HRESULT STDMETHODCALLTYPE other(obj *f) { return E_NOTIMPL; }

static HRESULT answer(const D2D1_RENDER_TARGET_PROPERTIES *p, void **out)
{
    HRESULT hr = p->type == D2D1_RENDER_TARGET_TYPE_HARDWARE ? fake_hardware : fake_software;
    if (fake_calls < 8) fake_asked[fake_calls] = *p;
    fake_calls++;
    *out = SUCCEEDED(hr) ? (void *)&g_refs : NULL;
    return hr;
}
static HRESULT STDMETHODCALLTYPE hwnd(obj *f, const D2D1_RENDER_TARGET_PROPERTIES *p, const D2D1_HWND_RENDER_TARGET_PROPERTIES *w,
                                      ID2D1HwndRenderTarget **out)
{
    return w && w->hwnd == (HWND)0x1234 ? answer(p, (void **)out) : E_INVALIDARG;
}
static HRESULT STDMETHODCALLTYPE dc(obj *f, const D2D1_RENDER_TARGET_PROPERTIES *p, ID2D1DCRenderTarget **out) { return answer(p, (void **)out); }

#define O (void *)other
#define TABLE { (void *)qi, (void *)addref, (void *)release, O, O, O, O, O, O, O, O, O, O, O, (void *)hwnd, O, (void *)dc }
static void *const g_single[17] = TABLE, *const g_multi[17] = TABLE;     /* (const: read-only memory, as in Windows') */
static obj g_f[2] = { { (void **)g_single }, { (void **)g_multi } };
__declspec(dllexport) void *fake_tables[2] = { (void *)g_single, (void *)g_multi };

/* d3d10_1.dll's part: can a hardware device be made? */
__declspec(dllexport) int fake_d3d_calls, fake_d3d_args = 1;
__declspec(dllexport) HRESULT fake_d3d = 0x887A0004;          /* DXGI_ERROR_UNSUPPORTED: no driver */
HRESULT WINAPI fake_D3D10CreateDevice1(void *adapter, int type, HMODULE sw, UINT flags, int level, UINT sdk, void **out)
{
    fake_d3d_calls++;
    if (adapter || type || sw || flags != 0x20 || level != 0x9100 || sdk != 0x20) fake_d3d_args = 0;
    *out = SUCCEEDED(fake_d3d) ? (void *)&g_f[0] : NULL;
    return fake_d3d;
}

HRESULT WINAPI fake_D2D1CreateFactory(D2D1_FACTORY_TYPE type, REFIID iid, const D2D1_FACTORY_OPTIONS *opt, void **out)
{
    if (type > D2D1_FACTORY_TYPE_MULTI_THREADED) { *out = NULL; return E_INVALIDARG; }
    return qi(&g_f[type], iid, out);
}
BOOL WINAPI DllMainCRTStartup(HINSTANCE h, DWORD r, LPVOID p) { return TRUE; }
