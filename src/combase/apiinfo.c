/* apiinfo.c - Windows.Foundation.Metadata.ApiInformation (Windows 10), for
 * Vista, 7 and 8: "is this part of the Windows Runtime here?" No.
 *
 * Add-ons written with C++/WinRT ask it while their DLL loads (a global
 * variable: IsApiContractPresent("Windows.Foundation.UniversalApiContract", n)),
 * outside any error handling. Without the class the DLL does not load, and the
 * program ends: Signal's notifications. With "not present" they do without what
 * is new, as they do on an early Windows 10.
 * The contracts asked for are all Windows 10's, so "no" is the truth, whatever
 * version the program is told.
 *
 * In VistaExt's combase on Vista and 7, in olevx on Windows 8 (beside its own
 * combase). Interface: Microsoft Learn, ApiInformation; order of the methods
 * from Wine's windows.foundation.metadata.idl. */
#include "../common/vx.h"
#include <objbase.h>

typedef void *HSTR;
static const GUID iid_inspectable = { 0xAF86E2E0, 0xB12D, 0x4C6A, { 0x9C, 0x5A, 0xD7, 0xAA, 0x65, 0x10, 0x1E, 0x90 } },
    iid_agile = { 0x94EA2B94, 0xE9CC, 0x49E0, { 0xC0, 0xFF, 0xEE, 0x64, 0xCA, 0x8F, 0x5B, 0x90 } },
    iid_statics = { 0x997439FE, 0xF681, 0x4A11, { 0xB4, 0x16, 0xC1, 0x3A, 0x47, 0xE8, 0xBA, 0x36 } };

typedef struct { const void *const *vt; } iface;

/* one object for the process, never freed */
static HRESULT STDMETHODCALLTYPE a_query(iface *i, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    if (!iid) { *out = NULL; return E_INVALIDARG; }
    *out = IsEqualIID(iid, &IID_IUnknown) || IsEqualIID(iid, &iid_inspectable) || IsEqualIID(iid, &iid_agile) ||
           IsEqualIID(iid, &iid_statics) ? i : NULL;
    return *out ? S_OK : E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE a_refs(iface *i) { return 2; }
static HRESULT STDMETHODCALLTYPE a_iids(iface *i, ULONG *n, GUID **list) { if (!n || !list) return E_POINTER; *n = 0; *list = NULL; return S_OK; }
static HRESULT STDMETHODCALLTYPE a_name(iface *i, HSTR *s) { if (!s) return E_POINTER; *s = NULL; return S_OK; }     /* (NULL: the empty string) */
static HRESULT STDMETHODCALLTYPE a_trust(iface *i, int *t) { if (!t) return E_POINTER; *t = 0; return S_OK; }
static HRESULT no(BYTE *b) { if (!b) return E_POINTER; *b = 0; return S_OK; }
/* by how many arguments they have before the answer */
static HRESULT STDMETHODCALLTYPE no_1(iface *i, HSTR a, BYTE *b) { return no(b); }
static HRESULT STDMETHODCALLTYPE no_2(iface *i, HSTR a, ULONG_PTR c, BYTE *b) { return no(b); }
static HRESULT STDMETHODCALLTYPE no_3(iface *i, HSTR a, ULONG_PTR c, ULONG_PTR d, BYTE *b) { return no(b); }

static const void *const vt_statics[16] = {
    (void *)a_query, (void *)a_refs, (void *)a_refs, (void *)a_iids, (void *)a_name, (void *)a_trust,
    (void *)no_1,                                   /* IsTypePresent */
    (void *)no_2, (void *)no_3,                     /* IsMethodPresent, ...WithArity */
    (void *)no_2, (void *)no_2, (void *)no_2, (void *)no_2,  /* IsEventPresent, IsPropertyPresent, IsReadOnly..., IsWriteable... */
    (void *)no_2,                                   /* IsEnumNamedValuePresent */
    (void *)no_2, (void *)no_3                      /* IsApiContractPresentByMajor, ...AndMinor */
};
static iface g_statics = { vt_statics };

/* cls: the class's name; REGDB_E_CLASSNOTREG for any other */
HRESULT apiinfo_factory(const WCHAR *cls, UINT32 n, REFIID iid, void **out)
{
    static const WCHAR name[] = L"Windows.Foundation.Metadata.ApiInformation";
    if (!cls || n != sizeof(name) / sizeof(WCHAR) - 1 || vx_wcsicmp(cls, name)) return REGDB_E_CLASSNOTREG;
    VX_TRACE("Windows Runtime: ApiInformation, which says no to everything");
    return a_query(&g_statics, iid, out);
}
