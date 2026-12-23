/* d2vx.dll - Direct2D companion for Windows Vista and 7.
 *
 * Since Windows 8 a PC always has a Direct3D adapter: without a graphics driver
 * it is Microsoft's, whose device is the software one, WARP ("seamless fallbacks
 * for systems with no GPU", Microsoft Learn's WARP guide). A program made for
 * Windows 10 may therefore ask Direct2D for D2D1_RENDER_TARGET_TYPE_HARDWARE and
 * take a refusal as fatal. Vista and 7 refuse it with D2DERR_NO_HARDWARE_DEVICE
 * (7 with KB2670838: DXGI_ERROR_NOT_FOUND) where there is no 3D driver (a virtual
 * machine, a card without one for them): the Rockstar Games Launcher 1.0.111 draws
 * its first window that way, and ends with "failed to initialize!".
 *
 * Direct2D has the software device on these Windows too, and takes it by itself
 * for D2D1_RENDER_TARGET_TYPE_DEFAULT; only HARDWARE stops at the error
 * (CDefaultRenderTargetFactory::Create, in the d2d1.dll of Vista's Platform
 * Update, 7 and KB2670838). Here it gets it for HARDWARE as well, after these errors.
 * Where Direct3D does make a hardware device, Direct2D refused for another reason
 * (a card below the level asked for): then its answer stands, as every other
 * error does, and as it would on Windows 10.
 *
 * The factory stays Windows' own object; two entries of its function table are
 * pointed here. (One table per kind: for one thread, for more. ID2D1Factory1 of
 * KB2670838 has the same one.) NO_DXGI in a program's settings switches it off.
 *
 * Also here: the functions Windows 8, 8.1 and 10 added to d2d1.dll. Those that
 * only calculate are done; D2D1CreateDevice and D2D1CreateDeviceContext make
 * objects of Direct2D 1.1 (ID2D1Device, ID2D1DeviceContext), which these Windows
 * do not have, and say so. 7 with KB2670838 has six of the eight itself: they
 * are used. */
#include "../common/vx.h"
#include <objbase.h>
#include <d2d1_2.h>

#define NO_HARDWARE ((HRESULT)0x8899000BL)       /* D2DERR_NO_HARDWARE_DEVICE */
#define NO_ADAPTER  ((HRESULT)0x887A0002L)       /* DXGI_ERROR_NOT_FOUND */

typedef HRESULT (STDMETHODCALLTYPE *hwnd_fn)(ID2D1Factory *, const D2D1_RENDER_TARGET_PROPERTIES *,
                                             const D2D1_HWND_RENDER_TARGET_PROPERTIES *, ID2D1HwndRenderTarget **);
typedef HRESULT (STDMETHODCALLTYPE *dc_fn)(ID2D1Factory *, const D2D1_RENDER_TARGET_PROPERTIES *, ID2D1DCRenderTarget **);
typedef struct { const ID2D1FactoryVtbl *vtbl; hwnd_fn hwnd; dc_fn dc; } table;

static const GUID g_iid_factory = { 0x06152247, 0x6f50, 0x465a, { 0x92, 0x45, 0x11, 0x8b, 0xfd, 0x3b, 0x60, 0x07 } };
static SRWLOCK g_lock = SRWLOCK_INIT;
static table g_tables[4];                        /* filled from the start, never emptied */
static volatile LONG g_ntables;

/* Windows' own functions of this factory */
static const table *own(ID2D1Factory *f)
{
    LONG i, n = g_ntables;
    for (i = 0; i < n; i++) if (g_tables[i].vtbl == f->lpVtbl) return &g_tables[i];
    return &g_tables[0];                         /* (not reached: only these tables lead here) */
}

/* Can Direct3D make a hardware device here? Asked as Direct2D asks: by
 * D3D10CreateDevice1, with BGRA, for the lowest level. "No" is kept: Direct2D
 * itself is asked first each time, so a driver that comes later is used. */
static BOOL hardware_here(void)
{
    static volatile LONG none;
    HRESULT (WINAPI *create)(void *, int, HMODULE, UINT, int, UINT, IUnknown **);
    IUnknown *dev = NULL;
    HRESULT hr;
    if (none) return FALSE;
    create = (void *)vx_native(L"d3d10_1.dll", "D3D10CreateDevice1");
    hr = create ? create(NULL, 0 /* D3D10_DRIVER_TYPE_HARDWARE */, NULL, 0x20 /* D3D10_CREATE_DEVICE_BGRA_SUPPORT */,
                         0x9100 /* D3D10_FEATURE_LEVEL_9_1 */, 0x20 /* D3D10_1_SDK_VERSION */, &dev) : E_FAIL;
    if (SUCCEEDED(hr)) {
        if (dev) dev->lpVtbl->Release(dev);
        return TRUE;
    }
    none = 1;
    return FALSE;
}

/* refused for want of hardware? Then the same request, for the software device */
static BOOL without_hardware(HRESULT hr, const D2D1_RENDER_TARGET_PROPERTIES *p, D2D1_RENDER_TARGET_PROPERTIES *soft)
{
    if ((hr != NO_HARDWARE && hr != NO_ADAPTER) || !p || p->type != D2D1_RENDER_TARGET_TYPE_HARDWARE || hardware_here()) return FALSE;
    vx_trace("Direct2D: no 3D driver; hardware rendering asked for, software used");
    *soft = *p;
    soft->type = D2D1_RENDER_TARGET_TYPE_SOFTWARE;
    return TRUE;
}

static HRESULT STDMETHODCALLTYPE create_hwnd(ID2D1Factory *f, const D2D1_RENDER_TARGET_PROPERTIES *p,
                                             const D2D1_HWND_RENDER_TARGET_PROPERTIES *w, ID2D1HwndRenderTarget **out)
{
    const table *t = own(f);
    D2D1_RENDER_TARGET_PROPERTIES soft;
    HRESULT hr = t->hwnd(f, p, w, out);
    return without_hardware(hr, p, &soft) && SUCCEEDED(t->hwnd(f, &soft, w, out)) ? S_OK : hr;
}

static HRESULT STDMETHODCALLTYPE create_dc(ID2D1Factory *f, const D2D1_RENDER_TARGET_PROPERTIES *p, ID2D1DCRenderTarget **out)
{
    const table *t = own(f);
    D2D1_RENDER_TARGET_PROPERTIES soft;
    HRESULT hr = t->dc(f, p, out);
    return without_hardware(hr, p, &soft) && SUCCEEDED(t->dc(f, &soft, out)) ? S_OK : hr;
}

/* one entry of a table (in read-only memory) */
static BOOL point_at(void *const *slot, void *to)
{
    DWORD old;
    if (!VirtualProtect((void *)slot, sizeof(*slot), PAGE_READWRITE, &old) &&
        !VirtualProtect((void *)slot, sizeof(*slot), PAGE_EXECUTE_READWRITE, &old)) return FALSE;
    InterlockedExchangePointer((void *volatile *)slot, to);
    VirtualProtect((void *)slot, sizeof(*slot), old, &old);
    return TRUE;
}

static void take(const ID2D1FactoryVtbl *vt)
{
    LONG i, n;
    AcquireSRWLockExclusive(&g_lock);
    n = g_ntables;
    for (i = 0; i < n && g_tables[i].vtbl != vt; i++) ;
    if (i == n && n < (LONG)(sizeof(g_tables) / sizeof(g_tables[0]))) {
        g_tables[n].vtbl = vt;
        g_tables[n].hwnd = (hwnd_fn)vt->CreateHwndRenderTarget;
        g_tables[n].dc = (dc_fn)vt->CreateDCRenderTarget;
        InterlockedIncrement(&g_ntables);        /* before a call can come here */
        if (!point_at((void *const *)&vt->CreateHwndRenderTarget, (void *)create_hwnd) ||
            !point_at((void *const *)&vt->CreateDCRenderTarget, (void *)create_dc)) VX_TRACE("Direct2D: its table stays as it is");
    }
    ReleaseSRWLockExclusive(&g_lock);
}

VX_EXPORT HRESULT WINAPI vx_D2D1CreateFactory(D2D1_FACTORY_TYPE type, REFIID iid, const D2D1_FACTORY_OPTIONS *opt, void **out)
{
    HRESULT hr = D2D1CreateFactory(type, iid, opt, out);
    ID2D1Factory *f = NULL;
    if (FAILED(hr) || !out || !*out || vx_shim_off(VX_SHIM_NO_DXGI)) return hr;
    /* (it may have been asked for as another interface) */
    if (SUCCEEDED(((IUnknown *)*out)->lpVtbl->QueryInterface((IUnknown *)*out, &g_iid_factory, (void **)&f)) && f) {
        take(f->lpVtbl);
        f->lpVtbl->Release(f);
    }
    return hr;
}

/* ---- functions of newer Windows ------------------------------------------- */
#define D2D L"d2d1.dll"

/* The x87 does the calculating (no C library here): its 64 or 53 bits, rounded
 * to a float once at the end. */
static double x_sqrt(double x) { __asm__("fsqrt" : "+t"(x)); return x; }

/* x to the power y, for x > 0: 2^(y*log2 x), the whole part by fscale */
static double x_pow(double x, double y)
{
    double r;
    __asm__("fyl2x\n\tfld %%st(0)\n\tfrndint\n\tfxch\n\tfsub %%st(1), %%st\n\tf2xm1\n\tfld1\n\tfaddp\n\tfscale\n\tfstp %%st(1)"
            : "=t"(r) : "0"(x), "u"(y) : "st(1)");
    return r;
}

/* The steps of Windows 8.1's d2d1.dll (read with Microsoft's public symbols),
 * which are those of the sRGB standard, IEC 61966-2-1: held to 0..1. */
static float to_linear(float c)
{
    if (!(c > 0.0f)) return 0.0f;
    if (c <= 0.04045f) return c / 12.92f;
    return c < 1.0f ? (float)x_pow((c + 0.055f) / 1.055f, 2.4f) : 1.0f;
}
static float to_srgb(float c)
{
    if (!(c > 0.0f)) return 0.0f;
    if (c <= 0.0031308f) return c * 12.92f;
    return c < 1.0f ? (float)x_pow(c, 1.0f / 2.4f) * 1.055f - 0.055f : 1.0f;
}

/* Windows 8. A colour space it does not know: all zero, as there. */
VX_EXPORT D2D1_COLOR_F WINAPI vx_D2D1ConvertColorSpace(D2D1_COLOR_SPACE from, D2D1_COLOR_SPACE to, const D2D1_COLOR_F *c)
{
    D2D1_COLOR_F r = { 0, 0, 0, 0 };
    float (*f)(float);
    VX_NATIVE_UPDATE(D2D, D2D1ConvertColorSpace, D2D1_COLOR_F, (D2D1_COLOR_SPACE, D2D1_COLOR_SPACE, const D2D1_COLOR_F *), (from, to, c));
    if ((from != D2D1_COLOR_SPACE_SRGB && from != D2D1_COLOR_SPACE_SCRGB) || (to != D2D1_COLOR_SPACE_SRGB && to != D2D1_COLOR_SPACE_SCRGB)) return r;
    if (from == to) return *c;
    f = from == D2D1_COLOR_SPACE_SRGB ? to_linear : to_srgb;
    r.r = f(c->r); r.g = f(c->g); r.b = f(c->b); r.a = c->a;
    return r;
}

/* Windows 8 */
VX_EXPORT void WINAPI vx_D2D1SinCos(FLOAT angle, FLOAT *s, FLOAT *c)
{
    double x, y;
    VX_NATIVE_UPDATE_VOID(D2D, D2D1SinCos, (FLOAT, FLOAT *, FLOAT *), (angle, s, c));
    __asm__("fsincos" : "=t"(y), "=u"(x) : "0"((double)angle));
    *s = (float)x; *c = (float)y;
}

/* Windows 8 */
VX_EXPORT FLOAT WINAPI vx_D2D1Tan(FLOAT angle)
{
    double x, y;
    VX_NATIVE_UPDATE(D2D, D2D1Tan, FLOAT, (FLOAT), (angle));
    __asm__("fsincos" : "=t"(y), "=u"(x) : "0"((double)angle));
    return (float)(x / y);
}

/* Windows 8 */
VX_EXPORT FLOAT WINAPI vx_D2D1Vec3Length(FLOAT x, FLOAT y, FLOAT z)
{
    VX_NATIVE_UPDATE(D2D, D2D1Vec3Length, FLOAT, (FLOAT, FLOAT, FLOAT), (x, y, z));
    return (float)x_sqrt(x * x + y * y + z * z);
}

/* Windows 8.1: the most a length grows by this matrix, that is the larger
 * singular value of its 2x2 part */
VX_EXPORT FLOAT WINAPI vx_D2D1ComputeMaximumScaleFactor(const D2D1_MATRIX_3X2_F *m)
{
    double a = m->m11, b = m->m12, c = m->m21, d = m->m22, sum, dif, mix;
    VX_TRACE("D2D1ComputeMaximumScaleFactor");
    if (b == 0 && c == 0) {
        a = a < 0 ? -a : a; d = d < 0 ? -d : d;
        return (float)(a > d ? a : d);
    }
    sum = a * a + b * b + c * c + d * d;
    dif = a * a + b * b - c * c - d * d;
    mix = 2 * (a * c + b * d);
    return (float)x_sqrt((sum + x_sqrt(dif * dif + mix * mix)) / 2);
}

/* Windows 10: the inner points of a gradient mesh's patch, from the twelve of a
 * Coons patch's edge, which go round it: 00 01 02 03 13 23 33 32 31 30 20 10.
 * Windows takes the Coons surface's own points at a third and two thirds of the
 * way (its weights, measured on Windows 10's d2d1.dll: every one n/81), not the
 * usual formula for the control points; here the same. */
VX_EXPORT void WINAPI vx_D2D1GetGradientMeshInteriorPointsFromCoonsPatch(
    const D2D1_POINT_2F *p00, const D2D1_POINT_2F *p01, const D2D1_POINT_2F *p02, const D2D1_POINT_2F *p03,
    const D2D1_POINT_2F *p13, const D2D1_POINT_2F *p23, const D2D1_POINT_2F *p33, const D2D1_POINT_2F *p32,
    const D2D1_POINT_2F *p31, const D2D1_POINT_2F *p30, const D2D1_POINT_2F *p20, const D2D1_POINT_2F *p10,
    D2D1_POINT_2F *t11, D2D1_POINT_2F *t12, D2D1_POINT_2F *t21, D2D1_POINT_2F *t22)
{
    D2D1_POINT_2F r11, r12, r21, r22;
    VX_TRACE("D2D1GetGradientMeshInteriorPointsFromCoonsPatch");
/* seen from the inner point: its corner; on the two edges that meet there the nearer and the farther
 * points and the corners at their ends; the same on the two edges opposite; the corner opposite */
#define INNER(v, corner, n1, n2, f1, f2, c1, c2, on1, on2, of1, of2, opposite) \
    ((-4 * corner->v + 24 * (n1->v + n2->v) + 12 * (f1->v + f2->v) - 8 * (c1->v + c2->v) + \
      12 * (on1->v + on2->v) + 6 * (of1->v + of2->v) - 7 * opposite->v) / 81)
#define POINT(r, ...) (r.x = INNER(x, __VA_ARGS__), r.y = INNER(y, __VA_ARGS__))
    POINT(r11, p00, p01, p10, p02, p20, p03, p30, p31, p13, p32, p23, p33);
    POINT(r12, p03, p02, p13, p01, p23, p00, p33, p32, p10, p31, p20, p30);
    POINT(r21, p30, p31, p20, p32, p10, p33, p00, p01, p23, p02, p13, p03);
    POINT(r22, p33, p32, p23, p31, p13, p30, p03, p02, p20, p01, p10, p00);
#undef POINT
#undef INNER
    *t11 = r11; *t12 = r12; *t21 = r21; *t22 = r22;
}

/* Windows 8: a Direct2D 1.1 device for a DXGI one. There is no Direct2D 1.1 on
 * Vista and on 7 without KB2670838: the same answer as QueryInterface gives for
 * ID2D1Factory1, which programs that can do without look for. */
VX_EXPORT HRESULT WINAPI vx_D2D1CreateDevice(IDXGIDevice *dxgi, const D2D1_CREATION_PROPERTIES *p, ID2D1Device **out)
{
    VX_NATIVE_UPDATE(D2D, D2D1CreateDevice, HRESULT, (IDXGIDevice *, const D2D1_CREATION_PROPERTIES *, ID2D1Device **), (dxgi, p, out));
    if (!out) return E_INVALIDARG;
    *out = NULL;
    return dxgi ? E_NOINTERFACE : E_INVALIDARG;
}

/* Windows 8: likewise, a device context for a DXGI surface */
VX_EXPORT HRESULT WINAPI vx_D2D1CreateDeviceContext(IDXGISurface *surface, const D2D1_CREATION_PROPERTIES *p, ID2D1DeviceContext **out)
{
    VX_NATIVE_UPDATE(D2D, D2D1CreateDeviceContext, HRESULT, (IDXGISurface *, const D2D1_CREATION_PROPERTIES *, ID2D1DeviceContext **), (surface, p, out));
    if (!out) return E_INVALIDARG;
    *out = NULL;
    return surface ? E_NOINTERFACE : E_INVALIDARG;
}
