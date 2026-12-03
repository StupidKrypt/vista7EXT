/* json.c - the one Windows Runtime class VistaExt has: an empty
 * Windows.Data.Json.JsonObject, for Vista and 7.
 *
 * Programs written with C++/WinRT make such an object while their DLL loads
 * (a global variable), outside any error handling: without the class, the DLL
 * does not load and the program stops. Spotify.dll is one. What they need it
 * for later (Bluetooth, notifications...) needs other classes of the Windows
 * Runtime, which report "class not registered", and programs handle that.
 *
 * So this object is what its constructor promises, an empty object, and
 * behaves as one when it is read. It cannot be filled: the values for that
 * (JsonValue, JsonArray) come from classes that are not here, and putting
 * somebody else's in says E_NOTIMPL.
 *
 * Interfaces: Microsoft Learn, Windows.Data.Json.JsonObject; numbers and
 * order from Wine's windows.data.json.idl. */
#include "../common/vx.h"
#include <objbase.h>

typedef void *HSTR;
HRESULT WINAPI vx_WindowsCreateString(const WCHAR *src, UINT32 len, HSTR *out);
const WCHAR *WINAPI vx_WindowsGetStringRawBuffer(HSTR s, UINT32 *len);

#define NOT_FOUND ((HRESULT)0x83750009)               /* WEB_E_JSON_VALUE_NOT_FOUND */
#define WRONG_TYPE ((HRESULT)0x8000000E)              /* E_ILLEGAL_METHOD_CALL */

static const GUID iid_inspectable = { 0xAF86E2E0, 0xB12D, 0x4C6A, { 0x9C, 0x5A, 0xD7, 0xAA, 0x65, 0x10, 0x1E, 0x90 } },
    iid_factory = { 0x00000035, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } },
    iid_agile = { 0x94EA2B94, 0xE9CC, 0x49E0, { 0xC0, 0xFF, 0xEE, 0x64, 0xCA, 0x8F, 0x5B, 0x90 } },
    iid_stringable = { 0x96369F54, 0x8EB6, 0x48F0, { 0xAB, 0xCE, 0xC1, 0xB2, 0x11, 0xE6, 0x27, 0xC3 } },
    iid_object = { 0x064E24DD, 0x29C2, 0x4F83, { 0x9A, 0xC1, 0x9E, 0xE1, 0x15, 0x78, 0xBE, 0xB3 } },
    iid_value = { 0xA3219ECB, 0xF0B3, 0x4DCD, { 0xBE, 0xEE, 0x19, 0xD4, 0x8C, 0xD3, 0xED, 0x1E } },
    iid_map = { 0xC9D9A725, 0x786B, 0x5113, { 0xB4, 0xB7, 0x9B, 0x61, 0x76, 0x4C, 0x22, 0x0B } };

static const WCHAR g_class[] = L"Windows.Data.Json.JsonObject";

/* one object, four interfaces: each is the address of its own table pointer */
enum { I_OBJECT, I_VALUE, I_MAP, I_STRING, I_COUNT };
typedef struct { const void *const *vt[I_COUNT]; LONG refs; } json;
typedef struct { const void *const *vt; } iface;

static const void *const vt_object[], *const vt_value[], *const vt_map[], *const vt_string[], *const vt_factory[];

static json *self(iface *i)
{
    const void *const *v = i->vt;
    int n = v == vt_object ? I_OBJECT : v == vt_value ? I_VALUE : v == vt_map ? I_MAP : I_STRING;
    return (json *)((BYTE *)i - n * sizeof(void *));
}

static ULONG STDMETHODCALLTYPE addref(iface *i) { return (ULONG)InterlockedIncrement(&self(i)->refs); }
static ULONG STDMETHODCALLTYPE release(iface *i)
{
    json *j = self(i);
    LONG n = InterlockedDecrement(&j->refs);
    if (!n) HeapFree(GetProcessHeap(), 0, j);
    return (ULONG)n;
}

static HRESULT STDMETHODCALLTYPE query(iface *i, REFIID iid, void **out)
{
    json *j = self(i);
    int n;
    if (!out) return E_POINTER;
    *out = NULL;
    if (IsEqualIID(iid, &IID_IUnknown) || IsEqualIID(iid, &iid_inspectable) || IsEqualIID(iid, &iid_agile) ||
        IsEqualIID(iid, &iid_object)) n = I_OBJECT;
    else if (IsEqualIID(iid, &iid_value)) n = I_VALUE;
    else if (IsEqualIID(iid, &iid_map)) n = I_MAP;
    else if (IsEqualIID(iid, &iid_stringable)) n = I_STRING;
    else return E_NOINTERFACE;
    InterlockedIncrement(&j->refs);
    *out = &j->vt[n];
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE iids(void *i, ULONG *n, GUID **list)
{
    const GUID *const all[] = { &iid_object, &iid_value, &iid_map, &iid_stringable };
    int k;
    if (!n || !list) return E_POINTER;
    *n = 0;
    if (!(*list = CoTaskMemAlloc(sizeof(all) / sizeof(all[0]) * sizeof(GUID)))) return E_OUTOFMEMORY;
    for (k = 0; k < (int)(sizeof(all) / sizeof(all[0])); k++) (*list)[k] = *all[k];
    *n = (ULONG)k;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE class_name(void *i, HSTR *s)
{ return s ? vx_WindowsCreateString(g_class, sizeof(g_class) / sizeof(WCHAR) - 1, s) : E_POINTER; }
static HRESULT STDMETHODCALLTYPE trust(void *i, int *t) { if (!t) return E_POINTER; *t = 0; return S_OK; }    /* BaseTrust */

/* reading: there is nothing in it */
static HRESULT STDMETHODCALLTYPE get_named(void *i, HSTR name, void **v) { if (!v) return E_POINTER; *v = NULL; return NOT_FOUND; }
static HRESULT STDMETHODCALLTYPE get_named_number(void *i, HSTR name, double *v) { if (!v) return E_POINTER; *v = 0; return NOT_FOUND; }
static HRESULT STDMETHODCALLTYPE get_named_bool(void *i, HSTR name, BYTE *v) { if (!v) return E_POINTER; *v = 0; return NOT_FOUND; }
static HRESULT STDMETHODCALLTYPE set_named(void *i, HSTR name, void *v) { VX_TRACE("JsonObject.SetNamedValue: not supported"); return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE value_type(void *i, int *t) { if (!t) return E_POINTER; *t = 5; return S_OK; }          /* Object */
static HRESULT STDMETHODCALLTYPE to_string(void *i, HSTR *s) { return s ? vx_WindowsCreateString(L"{}", 2, s) : E_POINTER; }
static HRESULT STDMETHODCALLTYPE not_this(void *i, void **v) { if (!v) return E_POINTER; *v = NULL; return WRONG_TYPE; }
static HRESULT STDMETHODCALLTYPE not_number(void *i, double *v) { if (!v) return E_POINTER; *v = 0; return WRONG_TYPE; }
static HRESULT STDMETHODCALLTYPE not_bool(void *i, BYTE *v) { if (!v) return E_POINTER; *v = 0; return WRONG_TYPE; }
static HRESULT STDMETHODCALLTYPE get_object(iface *i, void **v) { return query(i, &iid_object, v); }
static HRESULT STDMETHODCALLTYPE map_size(void *i, UINT32 *n) { if (!n) return E_POINTER; *n = 0; return S_OK; }
static HRESULT STDMETHODCALLTYPE map_has(void *i, HSTR key, BYTE *b) { if (!b) return E_POINTER; *b = 0; return S_OK; }
static HRESULT STDMETHODCALLTYPE map_view(void *i, void **v) { if (!v) return E_POINTER; *v = NULL; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE map_insert(void *i, HSTR key, void *v, BYTE *replaced) { if (replaced) *replaced = 0; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE map_remove(void *i, HSTR key) { return NOT_FOUND; }
static HRESULT STDMETHODCALLTYPE map_clear(void *i) { return S_OK; }

#define INSPECTABLE (void *)query, (void *)addref, (void *)release, (void *)iids, (void *)class_name, (void *)trust
static const void *const vt_object[] = { INSPECTABLE, (void *)get_named, (void *)set_named, (void *)get_named /* object */,
    (void *)get_named /* array */, (void *)get_named /* string */, (void *)get_named_number, (void *)get_named_bool };
static const void *const vt_value[] = { INSPECTABLE, (void *)value_type, (void *)to_string, (void *)not_this /* string */,
    (void *)not_number, (void *)not_bool, (void *)not_this /* array */, (void *)get_object };
static const void *const vt_map[] = { INSPECTABLE, (void *)get_named /* Lookup */, (void *)map_size, (void *)map_has,
    (void *)map_view, (void *)map_insert, (void *)map_remove, (void *)map_clear };
static const void *const vt_string[] = { INSPECTABLE, (void *)to_string };

static HRESULT make(void **out)
{
    json *j;
    if (!out) return E_POINTER;
    if (!(*out = j = HeapAlloc(GetProcessHeap(), 0, sizeof(*j)))) return E_OUTOFMEMORY;
    j->vt[I_OBJECT] = vt_object;
    j->vt[I_VALUE] = vt_value;
    j->vt[I_MAP] = vt_map;
    j->vt[I_STRING] = vt_string;
    j->refs = 1;
    return S_OK;
}

/* its activation factory: one for the process, never freed */
static HRESULT STDMETHODCALLTYPE f_query(iface *i, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = IsEqualIID(iid, &IID_IUnknown) || IsEqualIID(iid, &iid_inspectable) || IsEqualIID(iid, &iid_agile) ||
           IsEqualIID(iid, &iid_factory) ? i : NULL;
    return *out ? S_OK : E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE f_refs(iface *i) { return 2; }
static HRESULT STDMETHODCALLTYPE f_iids(void *i, ULONG *n, GUID **list) { if (!n || !list) return E_POINTER; *n = 0; *list = NULL; return S_OK; }
static HRESULT STDMETHODCALLTYPE f_make(iface *i, void **out) { return make(out); }
static const void *const vt_factory[] = { (void *)f_query, (void *)f_refs, (void *)f_refs, (void *)f_iids, (void *)class_name,
    (void *)trust, (void *)f_make };
static iface g_factory = { vt_factory };

static BOOL is_json(HSTR cls)
{
    UINT32 n = 0;
    const WCHAR *s = vx_WindowsGetStringRawBuffer(cls, &n);
    return n == sizeof(g_class) / sizeof(WCHAR) - 1 && !vx_wcsicmp(s, g_class);
}

/* for RoGetActivationFactory and RoActivateInstance */
HRESULT vx_json_factory(HSTR cls, REFIID iid, void **out) { return is_json(cls) ? f_query(&g_factory, iid, out) : REGDB_E_CLASSNOTREG; }
HRESULT vx_json_make(HSTR cls, void **out) { return is_json(cls) ? make(out) : REGDB_E_CLASSNOTREG; }
