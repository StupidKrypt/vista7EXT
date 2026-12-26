/* uri.c - Windows.Foundation.Uri for Vista and 7, on top of urlmon's IUri (Internet Explorer 7 and later).
 * Programs need one mostly to pass it on (PackageManager, packages.c). Equals and CombineUri are here, QueryParsed is
 * not (E_NOTIMPL). Interfaces and the order of their methods: the Windows SDK's windows.foundation.idl. */
#include "../common/vx.h"
#include <objbase.h>
#include <urlmon.h>

typedef void *HSTR;
typedef HRESULT (WINAPI *mkstr_fn)(const WCHAR *, UINT32, HSTR *);
typedef const WCHAR *(WINAPI *text_fn)(HSTR, UINT32 *);
static mkstr_fn g_mkstr;
static text_fn g_text;
static HRESULT (WINAPI *p_CreateUri)(LPCWSTR, DWORD, DWORD_PTR, IUri **);
static HRESULT (WINAPI *p_Combine)(IUri *, LPCWSTR, DWORD, IUri **, DWORD_PTR);
static void (WINAPI *p_free)(BSTR);

static const GUID iid_inspectable = { 0xAF86E2E0, 0xB12D, 0x4C6A, { 0x9C, 0x5A, 0xD7, 0xAA, 0x65, 0x10, 0x1E, 0x90 } },
    iid_agile = { 0x94EA2B94, 0xE9CC, 0x49E0, { 0xC0, 0xFF, 0xEE, 0x64, 0xCA, 0x8F, 0x5B, 0x90 } },
    iid_factory = { 0x00000035, 0x0000, 0x0000, { 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } },
    iid_uri = { 0x9E365E57, 0x48B2, 0x4160, { 0x95, 0x6F, 0xC7, 0x38, 0x51, 0x20, 0xBB, 0xFC } },
    iid_canonical = { 0x758D9661, 0x221C, 0x480F, { 0xA3, 0x39, 0x50, 0x65, 0x66, 0x73, 0xF4, 0x6F } },
    iid_stringable = { 0x96369F54, 0x8EB6, 0x48F0, { 0xAB, 0xCE, 0xC1, 0xB2, 0x11, 0xE6, 0x27, 0xC3 } },
    iid_uri_factory = { 0x44A9796F, 0x723E, 0x4FDF, { 0xA2, 0x18, 0x03, 0x3E, 0x75, 0xB0, 0xC0, 0x84 } };

typedef struct uri uri;
typedef struct { const void *const *vt; uri *u; } face;
struct uri { face f[3]; LONG refs; IUri *i; };
static const void *const vt_uri[], *const vt_canonical[], *const vt_stringable[], *const vt_factory[], *const vt_class[];

static HRESULT wrap(IUri *i, void **out)
{
    uri *u = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*u));
    int k;
    if (!u) { i->lpVtbl->Release(i); return E_OUTOFMEMORY; }
    u->f[0].vt = vt_uri; u->f[1].vt = vt_canonical; u->f[2].vt = vt_stringable;
    for (k = 0; k < 3; k++) u->f[k].u = u;
    u->refs = 1; u->i = i;
    *out = &u->f[0];
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE u_query(face *f, REFIID iid, void **out)
{
    uri *u = f->u;
    if (!out) return E_POINTER;
    *out = IsEqualIID(iid, &IID_IUnknown) || IsEqualIID(iid, &iid_inspectable) || IsEqualIID(iid, &iid_agile) || IsEqualIID(iid, &iid_uri) ? &u->f[0] :
           IsEqualIID(iid, &iid_canonical) ? &u->f[1] : IsEqualIID(iid, &iid_stringable) ? &u->f[2] : NULL;
    if (!*out) return E_NOINTERFACE;
    InterlockedIncrement(&u->refs);
    return S_OK;
}
static ULONG STDMETHODCALLTYPE u_add(face *f) { return (ULONG)InterlockedIncrement(&f->u->refs); }
static ULONG STDMETHODCALLTYPE u_release(face *f)
{
    LONG n = InterlockedDecrement(&f->u->refs);
    if (!n) { f->u->i->lpVtbl->Release(f->u->i); HeapFree(GetProcessHeap(), 0, f->u); }
    return (ULONG)n;
}
static HRESULT STDMETHODCALLTYPE u_iids(void *f, ULONG *n, GUID **list) { if (!n || !list) return E_POINTER; *n = 0; *list = NULL; return S_OK; }
static HRESULT STDMETHODCALLTYPE u_name(void *f, HSTR *s) { if (!s) return E_POINTER; return g_mkstr(L"Windows.Foundation.Uri", 22, s); }
static HRESULT STDMETHODCALLTYPE u_trust(void *f, int *t) { if (!t) return E_POINTER; *t = 0; return S_OK; }

static HRESULT property(face *f, Uri_PROPERTY which, HSTR *out)
{
    BSTR b = NULL;
    HRESULT hr;
    if (!out) return E_POINTER;
    *out = NULL;
    hr = f->u->i->lpVtbl->GetPropertyBSTR(f->u->i, which, &b, 0);
    if (hr == S_OK && b && b[0]) hr = g_mkstr(b, (UINT32)vx_wcslen(b), out);     /* (S_FALSE: it has none, an empty string) */
    if (b) p_free(b);
    return FAILED(hr) ? hr : S_OK;
}
#define PROP(name, which) static HRESULT STDMETHODCALLTYPE name(face *f, HSTR *s) { return property(f, which, s); }
PROP(p_abs, Uri_PROPERTY_ABSOLUTE_URI) PROP(p_display, Uri_PROPERTY_DISPLAY_URI) PROP(p_domain, Uri_PROPERTY_DOMAIN) PROP(p_ext, Uri_PROPERTY_EXTENSION)
PROP(p_fragment, Uri_PROPERTY_FRAGMENT) PROP(p_host, Uri_PROPERTY_HOST) PROP(p_password, Uri_PROPERTY_PASSWORD) PROP(p_path, Uri_PROPERTY_PATH)
PROP(p_query, Uri_PROPERTY_QUERY) PROP(p_raw, Uri_PROPERTY_RAW_URI) PROP(p_scheme, Uri_PROPERTY_SCHEME_NAME) PROP(p_user, Uri_PROPERTY_USER_NAME)
static HRESULT STDMETHODCALLTYPE p_parsed(face *f, void **out) { if (!out) return E_POINTER; *out = NULL; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE p_port(face *f, INT32 *v)
{
    DWORD d = 0;
    if (!v) return E_POINTER;
    f->u->i->lpVtbl->GetPropertyDWORD(f->u->i, Uri_PROPERTY_PORT, &d, 0);
    *v = (INT32)d;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE p_suspicious(face *f, BYTE *v) { if (!v) return E_POINTER; *v = 0; return S_OK; }
static HRESULT STDMETHODCALLTYPE p_equals(face *f, IUnknown *other, BYTE *v)
{
    face *o = NULL;
    BOOL same = FALSE;
    if (!v) return E_POINTER;
    *v = 0;
    if (!other || FAILED(other->lpVtbl->QueryInterface(other, &iid_uri, (void **)&o))) return other ? S_OK : E_POINTER;
    if (o->vt == vt_uri && SUCCEEDED(f->u->i->lpVtbl->IsEqual(f->u->i, o->u->i, &same))) *v = same != 0;
    ((IUnknown *)o)->lpVtbl->Release((IUnknown *)o);
    return S_OK;
}
static HRESULT combine(IUri *base, HSTR rel, void **out)
{
    IUri *i = NULL;
    UINT32 n;
    HRESULT hr;
    if (!out) return E_POINTER;
    *out = NULL;
    if (!p_Combine) return E_NOTIMPL;
    hr = p_Combine(base, rel ? g_text(rel, &n) : L"", 0, &i, 0);
    return FAILED(hr) || !i ? E_INVALIDARG : wrap(i, out);
}
static HRESULT STDMETHODCALLTYPE p_combine(face *f, HSTR rel, void **out) { return combine(f->u->i, rel, out); }

static const void *const vt_uri[] = { (void *)u_query, (void *)u_add, (void *)u_release, (void *)u_iids, (void *)u_name, (void *)u_trust,
    (void *)p_abs, (void *)p_display, (void *)p_domain, (void *)p_ext, (void *)p_fragment, (void *)p_host, (void *)p_password, (void *)p_path, (void *)p_query,
    (void *)p_parsed, (void *)p_raw, (void *)p_scheme, (void *)p_user, (void *)p_port, (void *)p_suspicious, (void *)p_equals, (void *)p_combine };
static const void *const vt_canonical[] = { (void *)u_query, (void *)u_add, (void *)u_release, (void *)u_iids, (void *)u_name, (void *)u_trust, (void *)p_abs, (void *)p_display };
static const void *const vt_stringable[] = { (void *)u_query, (void *)u_add, (void *)u_release, (void *)u_iids, (void *)u_name, (void *)u_trust, (void *)p_display };

/* ---- the class: IUriRuntimeClassFactory; no ActivateInstance ---- */
typedef struct { const void *const *vt; } statics;
static statics g_factory = { vt_factory }, g_class = { vt_class };
static HRESULT STDMETHODCALLTYPE s_query(void *f, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = IsEqualIID(iid, &iid_uri_factory) ? &g_factory : IsEqualIID(iid, &IID_IUnknown) || IsEqualIID(iid, &iid_inspectable) || IsEqualIID(iid, &iid_agile) ||
           IsEqualIID(iid, &iid_factory) ? &g_class : NULL;
    return *out ? S_OK : E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE s_refs(void *f) { return 2; }
static HRESULT parse(HSTR s, IUri **i)
{
    UINT32 n;
    const WCHAR *w = s ? g_text(s, &n) : L"";
    *i = NULL;
    return !w[0] || p_CreateUri(w, Uri_CREATE_ALLOW_IMPLICIT_FILE_SCHEME, 0, i) != S_OK || !*i ? E_INVALIDARG : S_OK;
}
static HRESULT STDMETHODCALLTYPE s_create(void *f, HSTR s, void **out)
{
    IUri *i;
    HRESULT hr;
    if (!out) return E_POINTER;
    *out = NULL;
    return FAILED(hr = parse(s, &i)) ? hr : wrap(i, out);
}
static HRESULT STDMETHODCALLTYPE s_relative(void *f, HSTR base, HSTR rel, void **out)
{
    IUri *i;
    HRESULT hr;
    if (!out) return E_POINTER;
    *out = NULL;
    if (FAILED(hr = parse(base, &i))) return hr;
    hr = combine(i, rel, out);
    i->lpVtbl->Release(i);
    return hr;
}
static HRESULT STDMETHODCALLTYPE s_activate(void *f, void **out) { if (!out) return E_POINTER; *out = NULL; return E_NOTIMPL; }
static const void *const vt_factory[] = { (void *)s_query, (void *)s_refs, (void *)s_refs, (void *)u_iids, (void *)u_name, (void *)u_trust, (void *)s_create, (void *)s_relative };
static const void *const vt_class[] = { (void *)s_query, (void *)s_refs, (void *)s_refs, (void *)u_iids, (void *)u_name, (void *)u_trust, (void *)s_activate };

static HMODULE system_dll(const WCHAR *name)
{
    WCHAR p[MAX_PATH];
    UINT n = GetSystemDirectoryW(p, MAX_PATH - 20);
    if (!n || n >= MAX_PATH - 20) return NULL;
    vx_wcscatn(p, name, MAX_PATH);
    return LoadLibraryW(p);
}
HRESULT uri_factory(const WCHAR *cls, UINT32 n, REFIID iid, void **out, void *mkstr, void *text)
{
    if (!cls || n != 22 || vx_wcsicmp(cls, L"Windows.Foundation.Uri")) return REGDB_E_CLASSNOTREG;
    if (!p_CreateUri) {
        HMODULE m = system_dll(L"\\urlmon.dll"), o = system_dll(L"\\oleaut32.dll");
        g_mkstr = (mkstr_fn)mkstr; g_text = (text_fn)text;
        if (!m || !o || !(p_free = (void *)GetProcAddress(o, "SysFreeString"))) return E_NOTIMPL;
        p_Combine = (void *)GetProcAddress(m, "CoInternetCombineUrlEx");
        p_CreateUri = (void *)GetProcAddress(m, "CreateUri");
        if (!p_CreateUri) return E_NOTIMPL;
        vx_pin((void *)uri_factory);
    }
    return s_query(NULL, iid, out);
}
