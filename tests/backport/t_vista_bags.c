/* propsys: PSPropertyBag_... (Windows 7) on a bag of our own that keeps up to 16 values */
#define COBJMACROS
#include "bp.h"
#include <objbase.h>
#include <oleauto.h>
#include <ocidl.h>
#include <propkeydef.h>
#define ps L"propsys.dll"
#define HR(x) ((DWORD)(x))

static int vx_memcmp(const void *a, const void *b, unsigned n) { const BYTE *x = a, *y = b; while (n--) if (*x++ != *y++) return 1; return 0; }
static struct { WCHAR name[40]; VARIANT v; } kept[16];
static int nkept, nputs;
static HRESULT g_fail;
static HRESULT WINAPI b_qi(IPropertyBag *p, REFIID r, void **o) { *o = p; return S_OK; }
static ULONG WINAPI b_ref(IPropertyBag *p) { return 2; }
static int find(LPCWSTR n) { int i; for (i = 0; i < nkept; i++) if (!vx_wcscmp(kept[i].name, n)) return i; return -1; }
static HRESULT WINAPI b_read(IPropertyBag *p, LPCOLESTR n, VARIANT *v, IErrorLog *l)
{
    int i = find(n);
    if (g_fail) return g_fail;
    if (i < 0) return E_INVALIDARG;
    VariantInit(v);
    return VariantCopy(v, &kept[i].v);
}
static HRESULT WINAPI b_write(IPropertyBag *p, LPCOLESTR n, VARIANT *v)
{
    int i = find(n);
    if (g_fail) return g_fail;
    nputs++;
    if (i < 0) { if (nkept == 16) return E_OUTOFMEMORY; i = nkept++; vx_wcscpyn(kept[i].name, n, 40); }
    return VariantCopy(&kept[i].v, v);
}
static IPropertyBagVtbl b_vt = { b_qi, b_ref, b_ref, b_read, b_write };
static IPropertyBag bag = { &b_vt };
static void clear(void) { while (nkept) VariantClear(&kept[--nkept].v); nputs = 0; }
static VARTYPE type_of(LPCWSTR n) { int i = find(n); return i < 0 ? 0xFFFF : V_VT(&kept[i].v); }

/* write, look at the type kept, read back */
#define TRIP(Name, T, value, vt, equal) do { \
    FN(ps, PSPropertyBag_Write##Name, HRESULT, (IPropertyBag *, LPCWSTR, T)); FN(ps, PSPropertyBag_Read##Name, HRESULT, (IPropertyBag *, LPCWSTR, T *)); \
    if (pPSPropertyBag_Write##Name && pPSPropertyBag_Read##Name) { T v_ = value, r_; vx_memset(&r_, 0xCC, sizeof(r_)); clear(); \
        EQ(pPSPropertyBag_Write##Name(&bag, L"p", v_), S_OK); EQ(type_of(L"p"), vt); \
        EQ(pPSPropertyBag_Read##Name(&bag, L"p", &r_), S_OK); OK(equal); \
        vx_memset(&r_, 0xCC, sizeof(r_)); g_fail = E_ACCESSDENIED; EQ(HR(pPSPropertyBag_Read##Name(&bag, L"p", &r_)), HR(E_ACCESSDENIED)); g_fail = 0; \
        EQ(*(BYTE *)&r_, 0xCC); } } while (0)
/* the same for structures, which go by pointer; "part" is one of the names written */
#define TRIPS(Name, T, value, part, vt, puts) do { \
    FN(ps, PSPropertyBag_Write##Name, HRESULT, (IPropertyBag *, LPCWSTR, const T *)); FN(ps, PSPropertyBag_Read##Name, HRESULT, (IPropertyBag *, LPCWSTR, T *)); \
    if (pPSPropertyBag_Write##Name && pPSPropertyBag_Read##Name) { T v_ = value, r_; vx_memset(&r_, 0, sizeof(r_)); clear(); \
        EQ(pPSPropertyBag_Write##Name(&bag, L"p", &v_), S_OK); EQ(type_of(part), vt); EQ(nputs, puts); \
        EQ(pPSPropertyBag_Read##Name(&bag, L"p", &r_), S_OK); OK(!vx_memcmp(&v_, &r_, sizeof(r_))); } } while (0)

static void put_i4(LONG n) { clear(); nkept = 1; vx_wcscpyn(kept[0].name, L"p", 40); VariantInit(&kept[0].v); V_VT(&kept[0].v) = VT_I4; V_I4(&kept[0].v) = n; }
static void put_str(LPCWSTR s) { clear(); nkept = 1; vx_wcscpyn(kept[0].name, L"p", 40); VariantInit(&kept[0].v); V_VT(&kept[0].v) = VT_BSTR; V_BSTR(&kept[0].v) = SysAllocString(s); }

void t_bags(void)
{
    const POINTL pl = { -1, 2 }; const POINTS pt = { 3, -4 }; const RECTL rl = { 5, 6, 7, -8 };
    const GUID g = { 0x11223344, 0x5566, 0x7788, { 0xAA, 2, 3, 4, 5, 6, 7, 8 } };
    PROPERTYKEY pk; 
    FN(ps, PSPropertyBag_ReadStr, HRESULT, (IPropertyBag *, LPCWSTR, LPWSTR, int));
    FN(ps, PSPropertyBag_WriteStr, HRESULT, (IPropertyBag *, LPCWSTR, LPCWSTR));
    FN(ps, PSPropertyBag_ReadStrAlloc, HRESULT, (IPropertyBag *, LPCWSTR, PWSTR *));
    FN(ps, PSPropertyBag_ReadBSTR, HRESULT, (IPropertyBag *, LPCWSTR, BSTR *));
    FN(ps, PSPropertyBag_WriteBSTR, HRESULT, (IPropertyBag *, LPCWSTR, BSTR));
    FN(ps, PSPropertyBag_ReadInt, HRESULT, (IPropertyBag *, LPCWSTR, INT *));
    FN(ps, PSPropertyBag_ReadSHORT, HRESULT, (IPropertyBag *, LPCWSTR, SHORT *));
    FN(ps, PSPropertyBag_ReadBOOL, HRESULT, (IPropertyBag *, LPCWSTR, BOOL *));
    FN(ps, PSPropertyBag_ReadType, HRESULT, (IPropertyBag *, LPCWSTR, VARIANT *, VARTYPE));
    FN(ps, PSPropertyBag_ReadGUID, HRESULT, (IPropertyBag *, LPCWSTR, GUID *));
    FN(ps, PSPropertyBag_WriteGUID, HRESULT, (IPropertyBag *, LPCWSTR, const GUID *));
    FN(ps, PSPropertyBag_WriteUnknown, HRESULT, (IPropertyBag *, LPCWSTR, IUnknown *));
    FN(ps, PSPropertyBag_ReadUnknown, HRESULT, (IPropertyBag *, LPCWSTR, REFIID, void **));
    FN(ps, PSPropertyBag_WriteStream, HRESULT, (IPropertyBag *, LPCWSTR, IStream *));
    FN(ps, PSPropertyBag_ReadStream, HRESULT, (IPropertyBag *, LPCWSTR, IStream **));
    FN(ps, PSPropertyBag_Delete, HRESULT, (IPropertyBag *, LPCWSTR));
    WCHAR s[60];
    PWSTR w;
    BSTR b;
    INT i;
    SHORT h;
    BOOL y;
    VARIANT v;
    GUID g2;
    void *o;
    IStream *st = NULL;
    if (!bp_vista_only()) return;
    pk.fmtid = g; pk.pid = 77;
    CoInitialize(NULL);
    TRIP(Int, INT, -5, VT_I4, r_ == -5);
    TRIP(LONG, LONG, -6, VT_I4, r_ == -6);
    TRIP(DWORD, DWORD, 0xFFFFFFFE, VT_UI4, r_ == 0xFFFFFFFE);
    TRIP(ULONGLONG, ULONGLONG, 0x1122334455667788ULL, VT_UI8, r_ == 0x1122334455667788ULL);
    TRIP(SHORT, SHORT, -7, VT_UI2, r_ == -7);
    TRIP(BOOL, BOOL, 5, VT_BOOL, r_ == 1);
    TRIP(BOOL, BOOL, 0, VT_BOOL, r_ == 0);
    TRIPS(POINTL, POINTL, pl, L"p.y", VT_I4, 2);
    TRIPS(POINTS, POINTS, pt, L"p.x", VT_I4, 2);
    TRIPS(RECTL, RECTL, rl, L"p.bottom", VT_I4, 4);
    if (!pPSPropertyBag_ReadStr || !pPSPropertyBag_ReadInt || !pPSPropertyBag_ReadType || !pPSPropertyBag_WriteStr) { clear(); return; }
    if (!bp_wine || bp_vx) {            /* (Windows' own in Wine ends the program here) */
        TRIPS(GUID, GUID, g, L"p", VT_BSTR, 1);
        TRIPS(PropertyKey, PROPERTYKEY, pk, L"p:FMTID", VT_BSTR, 2);
        EQ(type_of(L"p:PID"), VT_UI4);
    }

    /* text */
    clear();
    EQ(pPSPropertyBag_WriteStr(&bag, L"p", L"some text"), S_OK); EQ(type_of(L"p"), VT_BSTR);
    EQ(HR(pPSPropertyBag_WriteStr(&bag, L"p", NULL)), HR(E_INVALIDARG));
    EQ(pPSPropertyBag_ReadStr(&bag, L"p", s, 60), S_OK); OK(!vx_wcscmp(s, L"some text"));
    EQ(pPSPropertyBag_ReadStr(&bag, L"p", s, 5), S_OK); OK(!vx_wcscmp(s, L"some"));
    if (bp_vx) EQ(HR(pPSPropertyBag_ReadStr(&bag, L"p", s, 0)), HR(E_INVALIDARG));      /* (Windows writes one character past the end) */
    s[0] = 'Q'; EQ(HR(pPSPropertyBag_ReadStr(&bag, L"none", s, 60)), HR(E_FAIL)); EQ(s[0], 0);
    w = NULL; EQ(pPSPropertyBag_ReadStrAlloc(&bag, L"p", &w), S_OK); OK(w && !vx_wcscmp(w, L"some text")); CoTaskMemFree(w);
    w = (PWSTR)1; EQ(HR(pPSPropertyBag_ReadStrAlloc(&bag, L"none", &w)), HR(E_INVALIDARG)); OK(!w);
    b = NULL; EQ(pPSPropertyBag_ReadBSTR(&bag, L"p", &b), S_OK); EQ(SysStringLen(b), 9); SysFreeString(b);

    /* a value of another type is converted, as VariantChangeType does */
    put_i4(70000);
    EQ(pPSPropertyBag_ReadStr(&bag, L"p", s, 60), S_OK); OK(!vx_wcscmp(s, L"70000"));
    h = 9; EQ(HR(pPSPropertyBag_ReadSHORT(&bag, L"p", &h)), HR(DISP_E_OVERFLOW)); EQ(h, 9);
    EQ(pPSPropertyBag_ReadBOOL(&bag, L"p", &y), S_OK); EQ(y, 1);
    if (!bp_wine || !bp_vx) EQ(HR(pPSPropertyBag_ReadGUID(&bag, L"p", &g2)), HR(E_INVALIDARG));
    put_str(L"12"); EQ(pPSPropertyBag_ReadInt(&bag, L"p", &i), S_OK); EQ(i, 12);
    put_str(L"none"); i = 9; EQ(HR(pPSPropertyBag_ReadInt(&bag, L"p", &i)), HR(DISP_E_TYPEMISMATCH)); EQ(i, 9);
    put_str(L"12"); EQ(pPSPropertyBag_ReadType(&bag, L"p", &v, VT_EMPTY), S_OK); EQ(V_VT(&v), VT_BSTR); VariantClear(&v);
    EQ(pPSPropertyBag_ReadType(&bag, L"p", &v, VT_I2), S_OK); EQ(V_VT(&v), VT_I2); EQ(V_I2(&v), 12);
    EQ(HR(pPSPropertyBag_ReadType(&bag, L"p", &v, VT_UNKNOWN)), HR(DISP_E_TYPEMISMATCH)); EQ(V_VT(&v), VT_EMPTY);
    EQ(pPSPropertyBag_Delete(&bag, L"p"), S_OK); EQ(type_of(L"p"), VT_EMPTY);
    i = 9; EQ(pPSPropertyBag_ReadInt(&bag, L"p", &i), S_OK); EQ(i, 0);

    /* objects */
    clear();
    EQ(HR(pPSPropertyBag_WriteUnknown(&bag, L"p", NULL)), HR(E_INVALIDARG));
    CreateStreamOnHGlobal(NULL, TRUE, &st);
    if (st) {
        EQ(pPSPropertyBag_WriteStream(&bag, L"p", st), S_OK); EQ(type_of(L"p"), VT_UNKNOWN);
        o = NULL; EQ(pPSPropertyBag_ReadStream(&bag, L"p", (IStream **)&o), S_OK); OK(o == st); if (o) IStream_Release((IStream *)o);
        o = NULL; EQ(HR(pPSPropertyBag_ReadUnknown(&bag, L"p", &IID_IPersist, &o)), HR(E_NOINTERFACE)); OK(!o);
        clear();
        EQ(IStream_Release(st), 0);     /* every reference has been given back */
    }
    clear();
    CoUninitialize();
}
