/* nopackage.c - Windows.Storage.ApplicationData and
 * Windows.ApplicationModel.Package on Vista and 7, for programs without a
 * package.
 *
 * Programs ask for ApplicationData.Current or Package.Current to find out
 * whether they run from a package. Since Windows 8 the classes are there, and
 * for a program without one Current fails with "the process has no package
 * identity" (APPMODEL_ERROR_NO_PACKAGE, 0x80073D54), which such programs
 * expect. "Class not registered", which they got here, many do not:
 * Microsoft.Data.Sqlite ended with it, and ShareX with that (Windows 7).
 * There are no packages on Vista and 7, so the answer is always this one.
 *
 * Interfaces, their IIDs and the order of their methods: the Windows SDK's
 * windows.storage.idl and windows.applicationmodel.idl. */
#include "../common/vx.h"
#include <objbase.h>

#define NO_PACKAGE ((HRESULT)0x80073D54)

static const GUID iid_inspectable = { 0xAF86E2E0, 0xB12D, 0x4C6A, { 0x9C, 0x5A, 0xD7, 0xAA, 0x65, 0x10, 0x1E, 0x90 } },
    iid_agile = { 0x94EA2B94, 0xE9CC, 0x49E0, { 0xC0, 0xFF, 0xEE, 0x64, 0xCA, 0x8F, 0x5B, 0x90 } },
    iid_factory = { 0x00000035, 0x0000, 0x0000, { 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } },   /* IActivationFactory */
    iid_data = { 0x5612147B, 0xE843, 0x45E3, { 0x94, 0xD8, 0x06, 0x16, 0x9E, 0x3C, 0x8E, 0x17 } },      /* IApplicationDataStatics */
    iid_package = { 0x4E534BDF, 0x2960, 0x4878, { 0x97, 0xA4, 0x96, 0x24, 0xDE, 0xB7, 0x2F, 0x2D } };   /* IPackageStatics */

typedef struct { const void *const *vt; } iface;
/* one object for each class: its own interface, and IActivationFactory */
static const void *const vt_statics[7], *const vt_factory[7];
static iface g_statics[2] = { { vt_statics }, { vt_statics } }, g_factory[2] = { { vt_factory }, { vt_factory } };

static int class_of(const iface *i) { return i == &g_statics[1] || i == &g_factory[1]; }

static HRESULT query(int c, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = IsEqualIID(iid, c ? &iid_package : &iid_data) ? &g_statics[c] :
           IsEqualIID(iid, &IID_IUnknown) || IsEqualIID(iid, &iid_inspectable) || IsEqualIID(iid, &iid_agile) ||
           IsEqualIID(iid, &iid_factory) ? &g_factory[c] : NULL;
    return *out ? S_OK : E_NOINTERFACE;
}

static HRESULT STDMETHODCALLTYPE np_query(iface *i, REFIID iid, void **out) { return query(class_of(i), iid, out); }
static ULONG STDMETHODCALLTYPE np_refs(iface *i) { return 2; }
static HRESULT STDMETHODCALLTYPE np_iids(iface *i, ULONG *n, GUID **list) { if (!n || !list) return E_POINTER; *n = 0; *list = NULL; return S_OK; }
static HRESULT STDMETHODCALLTYPE np_name(iface *i, void **s) { if (!s) return E_POINTER; *s = NULL; return S_OK; }
static HRESULT STDMETHODCALLTYPE np_trust(iface *i, int *t) { if (!t) return E_POINTER; *t = 0; return S_OK; }
static HRESULT STDMETHODCALLTYPE np_current(iface *i, void **out) { if (!out) return E_POINTER; *out = NULL; return NO_PACKAGE; }
/* neither class can be made */
static HRESULT STDMETHODCALLTYPE np_activate(iface *i, void **out) { if (!out) return E_POINTER; *out = NULL; return E_NOTIMPL; }

static const void *const vt_statics[7] = {
    (void *)np_query, (void *)np_refs, (void *)np_refs, (void *)np_iids, (void *)np_name, (void *)np_trust, (void *)np_current
};
static const void *const vt_factory[7] = {
    (void *)np_query, (void *)np_refs, (void *)np_refs, (void *)np_iids, (void *)np_name, (void *)np_trust, (void *)np_activate
};

/* RoGetActivationFactory: REGDB_E_CLASSNOTREG for any other class */
HRESULT nopackage_factory(const WCHAR *cls, UINT32 n, REFIID iid, void **out)
{
    static const WCHAR *const names[2] = { L"Windows.Storage.ApplicationData", L"Windows.ApplicationModel.Package" };
    int c;
    for (c = 0; c < 2; c++)
        if (cls && n == vx_wcslen(names[c]) && !vx_wcsicmp(cls, names[c])) {
            VX_TRACE("Windows Runtime: a package's class (there is no package)");
            return query(c, iid, out);
        }
    return REGDB_E_CLASSNOTREG;
}
