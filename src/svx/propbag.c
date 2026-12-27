/* propbag.c - propsys.dll: Windows 7's PSPropertyBag_... functions.
 *
 * They read and write one value in a program's IPropertyBag (Microsoft Learn,
 * propsys.h). Which type is asked for and written, "name.x" and "name.left" for points and
 * rectangles, "name:FMTID" and "name:PID" for a property key, and what a value of
 * another type gives, was seen with Windows 8.1's own propsys.dll and a bag that notes
 * every call. A failed read leaves the caller's value as it was, unless said here. */
#define COBJMACROS
#include "../common/vx.h"
#include <objbase.h>
#include <oleauto.h>
#include <ocidl.h>
#include <propidl.h>
#include <propkeydef.h>

HRESULT WINAPI VariantToGUID(const VARIANT *, GUID *);          /* propsys.dll, since Vista */

VX_EXPORT HRESULT WINAPI vx_PSPropertyBag_ReadType(IPropertyBag *bag, LPCWSTR name, VARIANT *v, VARTYPE type)
{
    HRESULT hr;
    VX_TRACE("PSPropertyBag_ReadType");
    if (!bag || !name || !v) return E_INVALIDARG;
    vx_memset(v, 0, sizeof(*v));                                /* (an object there is one to load into) */
    V_VT(v) = type;                                             /* the bag may convert, or not */
    hr = IPropertyBag_Read(bag, name, v, NULL);
    if (FAILED(hr)) { VariantInit(v); return hr; }
    if (type != VT_EMPTY && V_VT(v) != type) hr = VariantChangeType(v, v, 0, type);
    if (FAILED(hr)) VariantClear(v);
    return hr;
}

static HRESULT put(IPropertyBag *bag, LPCWSTR name, VARIANT *v)
{
    return bag && name ? IPropertyBag_Write(bag, name, v) : E_INVALIDARG;
}

/* <name><part> on the heap */
static WCHAR *joined(LPCWSTR name, LPCWSTR part)
{
    SIZE_T n = vx_wcslen(name) + vx_wcslen(part) + 1;
    WCHAR *w = CoTaskMemAlloc(n * sizeof(WCHAR));
    if (w) { vx_wcscpyn(w, name, n); vx_wcscatn(w, part, n); }
    return w;
}

/* the numbers: function name, C type, VARIANT's type and member */
#define NUMBER(Name, T, type, member) \
VX_EXPORT HRESULT WINAPI vx_PSPropertyBag_Read##Name(IPropertyBag *bag, LPCWSTR name, T *out) \
{ \
    VARIANT v; \
    HRESULT hr = out ? vx_PSPropertyBag_ReadType(bag, name, &v, type) : E_INVALIDARG; \
    if (SUCCEEDED(hr)) *out = (T)member(&v); \
    return hr; \
} \
VX_EXPORT HRESULT WINAPI vx_PSPropertyBag_Write##Name(IPropertyBag *bag, LPCWSTR name, T value) \
{ \
    VARIANT v; \
    VariantInit(&v); \
    V_VT(&v) = type; \
    member(&v) = value; \
    return put(bag, name, &v); \
}
NUMBER(Int, INT, VT_I4, V_I4)
NUMBER(LONG, LONG, VT_I4, V_I4)
NUMBER(DWORD, DWORD, VT_UI4, V_UI4)
NUMBER(SHORT, SHORT, VT_UI2, V_UI2)             /* (VT_UI2, as Windows 7 and 8.1: a negative number in a bag as VT_I4 does not fit) */
NUMBER(ULONGLONG, ULONGLONG, VT_UI8, V_UI8)

VX_EXPORT HRESULT WINAPI vx_PSPropertyBag_ReadBOOL(IPropertyBag *bag, LPCWSTR name, BOOL *out)
{
    VARIANT v;
    HRESULT hr = out ? vx_PSPropertyBag_ReadType(bag, name, &v, VT_BOOL) : E_INVALIDARG;
    if (SUCCEEDED(hr)) *out = V_BOOL(&v) != VARIANT_FALSE;
    return hr;
}

VX_EXPORT HRESULT WINAPI vx_PSPropertyBag_WriteBOOL(IPropertyBag *bag, LPCWSTR name, BOOL value)
{
    VARIANT v;
    VariantInit(&v);
    V_VT(&v) = VT_BOOL;
    V_BOOL(&v) = value ? VARIANT_TRUE : VARIANT_FALSE;
    return put(bag, name, &v);
}

/* ---- text ------------------------------------------------------------------ */
VX_EXPORT HRESULT WINAPI vx_PSPropertyBag_ReadBSTR(IPropertyBag *bag, LPCWSTR name, BSTR *out)
{
    VARIANT v;
    HRESULT hr;
    if (!out) return E_INVALIDARG;
    *out = NULL;
    hr = vx_PSPropertyBag_ReadType(bag, name, &v, VT_BSTR);
    if (SUCCEEDED(hr)) *out = V_BSTR(&v);
    return hr;
}

VX_EXPORT HRESULT WINAPI vx_PSPropertyBag_WriteBSTR(IPropertyBag *bag, LPCWSTR name, BSTR value)
{
    VARIANT v;
    VariantInit(&v);
    V_VT(&v) = VT_BSTR;
    V_BSTR(&v) = value;
    return put(bag, name, &v);
}

VX_EXPORT HRESULT WINAPI vx_PSPropertyBag_ReadStrAlloc(IPropertyBag *bag, LPCWSTR name, PWSTR *out)
{
    BSTR b;
    HRESULT hr;
    if (!out) return E_INVALIDARG;
    *out = NULL;
    if (FAILED(hr = vx_PSPropertyBag_ReadBSTR(bag, name, &b))) return hr;
    if (!(*out = joined(b ? b : L"", L""))) hr = E_OUTOFMEMORY;
    SysFreeString(b);
    return hr;
}

/* cut to what fits; every failure is E_FAIL and an empty string */
VX_EXPORT HRESULT WINAPI vx_PSPropertyBag_ReadStr(IPropertyBag *bag, LPCWSTR name, LPWSTR out, int cch)
{
    BSTR b;
    if (!out || cch <= 0) return E_INVALIDARG;
    out[0] = 0;
    if (FAILED(vx_PSPropertyBag_ReadBSTR(bag, name, &b))) return E_FAIL;
    if (b) vx_wcscpyn(out, b, cch);
    SysFreeString(b);
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_PSPropertyBag_WriteStr(IPropertyBag *bag, LPCWSTR name, LPCWSTR value)
{
    BSTR b;
    HRESULT hr;
    if (!value) return E_INVALIDARG;
    if (!(b = SysAllocString(value))) return E_OUTOFMEMORY;
    hr = vx_PSPropertyBag_WriteBSTR(bag, name, b);
    SysFreeString(b);
    return hr;
}

/* ---- several numbers: name.x, name.y ... ----------------------------------- */
static HRESULT longs(IPropertyBag *bag, LPCWSTR name, const WCHAR *const *part, int n, LONG *v, BOOL write)
{
    int i;
    HRESULT hr = bag && name ? S_OK : E_INVALIDARG;
    for (i = 0; i < n && SUCCEEDED(hr); i++) {
        WCHAR *w = joined(name, part[i]);
        if (!w) return E_OUTOFMEMORY;
        hr = write ? vx_PSPropertyBag_WriteLONG(bag, w, v[i]) : vx_PSPropertyBag_ReadLONG(bag, w, v + i);
        CoTaskMemFree(w);
    }
    return hr;
}

static const WCHAR *const xy[] = { L".x", L".y" }, *const sides[] = { L".left", L".top", L".right", L".bottom" };

VX_EXPORT HRESULT WINAPI vx_PSPropertyBag_ReadPOINTL(IPropertyBag *bag, LPCWSTR name, POINTL *p)
{
    LONG v[2];
    HRESULT hr = p ? longs(bag, name, xy, 2, v, FALSE) : E_INVALIDARG;
    if (SUCCEEDED(hr)) { p->x = v[0]; p->y = v[1]; }
    return hr;
}

VX_EXPORT HRESULT WINAPI vx_PSPropertyBag_WritePOINTL(IPropertyBag *bag, LPCWSTR name, const POINTL *p)
{
    LONG v[2];
    if (!p) return E_INVALIDARG;
    v[0] = p->x; v[1] = p->y;
    return longs(bag, name, xy, 2, v, TRUE);
}

VX_EXPORT HRESULT WINAPI vx_PSPropertyBag_ReadPOINTS(IPropertyBag *bag, LPCWSTR name, POINTS *p)
{
    LONG v[2];
    HRESULT hr = p ? longs(bag, name, xy, 2, v, FALSE) : E_INVALIDARG;
    if (SUCCEEDED(hr)) { p->x = (SHORT)v[0]; p->y = (SHORT)v[1]; }
    return hr;
}

VX_EXPORT HRESULT WINAPI vx_PSPropertyBag_WritePOINTS(IPropertyBag *bag, LPCWSTR name, const POINTS *p)
{
    LONG v[2];
    if (!p) return E_INVALIDARG;
    v[0] = p->x; v[1] = p->y;
    return longs(bag, name, xy, 2, v, TRUE);
}

VX_EXPORT HRESULT WINAPI vx_PSPropertyBag_ReadRECTL(IPropertyBag *bag, LPCWSTR name, RECTL *r)
{
    RECTL v;
    HRESULT hr = r ? longs(bag, name, sides, 4, &v.left, FALSE) : E_INVALIDARG;
    if (SUCCEEDED(hr)) *r = v;
    return hr;
}

VX_EXPORT HRESULT WINAPI vx_PSPropertyBag_WriteRECTL(IPropertyBag *bag, LPCWSTR name, const RECTL *r)
{
    return r ? longs(bag, name, sides, 4, (LONG *)&r->left, TRUE) : E_INVALIDARG;
}

/* ---- GUIDs and property keys ------------------------------------------------ */
VX_EXPORT HRESULT WINAPI vx_PSPropertyBag_ReadGUID(IPropertyBag *bag, LPCWSTR name, GUID *out)
{
    VARIANT v;
    GUID g;
    HRESULT hr = out ? vx_PSPropertyBag_ReadType(bag, name, &v, VT_EMPTY) : E_INVALIDARG;
    if (FAILED(hr)) return hr;
    hr = VariantToGUID(&v, &g);                 /* "{...}", or an array of 16 bytes */
    VariantClear(&v);
    if (SUCCEEDED(hr)) *out = g;
    return hr;
}

VX_EXPORT HRESULT WINAPI vx_PSPropertyBag_WriteGUID(IPropertyBag *bag, LPCWSTR name, const GUID *g)
{
    WCHAR w[40];
    if (!g || !StringFromGUID2(g, w, 40)) return E_INVALIDARG;
    return vx_PSPropertyBag_WriteStr(bag, name, w);
}

VX_EXPORT HRESULT WINAPI vx_PSPropertyBag_ReadPropertyKey(IPropertyBag *bag, LPCWSTR name, PROPERTYKEY *out)
{
    PROPERTYKEY k;
    WCHAR *f, *p;
    HRESULT hr;
    if (!bag || !name || !out) return E_INVALIDARG;
    vx_memset(out, 0, sizeof(*out));
    f = joined(name, L":FMTID");
    p = joined(name, L":PID");
    hr = f && p ? vx_PSPropertyBag_ReadGUID(bag, f, &k.fmtid) : E_OUTOFMEMORY;
    if (SUCCEEDED(hr)) hr = vx_PSPropertyBag_ReadDWORD(bag, p, &k.pid);
    CoTaskMemFree(f);
    CoTaskMemFree(p);
    if (SUCCEEDED(hr)) *out = k;
    return hr;
}

VX_EXPORT HRESULT WINAPI vx_PSPropertyBag_WritePropertyKey(IPropertyBag *bag, LPCWSTR name, const PROPERTYKEY *k)
{
    WCHAR *f, *p;
    HRESULT hr;
    if (!bag || !name || !k) return E_INVALIDARG;
    f = joined(name, L":FMTID");
    p = joined(name, L":PID");
    hr = f && p ? vx_PSPropertyBag_WriteGUID(bag, f, &k->fmtid) : E_OUTOFMEMORY;
    if (SUCCEEDED(hr)) hr = vx_PSPropertyBag_WriteDWORD(bag, p, k->pid);
    CoTaskMemFree(f);
    CoTaskMemFree(p);
    return hr;
}

/* ---- objects ---------------------------------------------------------------- */
VX_EXPORT HRESULT WINAPI vx_PSPropertyBag_ReadUnknown(IPropertyBag *bag, LPCWSTR name, REFIID iid, void **out)
{
    VARIANT v;
    HRESULT hr;
    if (!out) return E_INVALIDARG;
    if (FAILED(hr = vx_PSPropertyBag_ReadType(bag, name, &v, VT_UNKNOWN))) return hr;
    *out = NULL;
    hr = V_UNKNOWN(&v) ? IUnknown_QueryInterface(V_UNKNOWN(&v), iid, out) : E_FAIL;
    VariantClear(&v);
    return hr;
}

VX_EXPORT HRESULT WINAPI vx_PSPropertyBag_WriteUnknown(IPropertyBag *bag, LPCWSTR name, IUnknown *obj)
{
    VARIANT v;
    if (!obj) return E_INVALIDARG;
    VariantInit(&v);
    V_VT(&v) = VT_UNKNOWN;
    V_UNKNOWN(&v) = obj;
    return put(bag, name, &v);
}

VX_EXPORT HRESULT WINAPI vx_PSPropertyBag_ReadStream(IPropertyBag *bag, LPCWSTR name, IStream **out)
{
    return vx_PSPropertyBag_ReadUnknown(bag, name, &IID_IStream, (void **)out);
}

VX_EXPORT HRESULT WINAPI vx_PSPropertyBag_WriteStream(IPropertyBag *bag, LPCWSTR name, IStream *s)
{
    return vx_PSPropertyBag_WriteUnknown(bag, name, (IUnknown *)s);
}

VX_EXPORT HRESULT WINAPI vx_PSPropertyBag_Delete(IPropertyBag *bag, LPCWSTR name)
{
    VARIANT v;
    VariantInit(&v);                            /* (no value: that is how a bag is told) */
    return put(bag, name, &v);
}
