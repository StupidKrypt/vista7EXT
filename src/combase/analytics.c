/* analytics.c - Windows.System.Profile.AnalyticsInfo (Windows 10), for a
 * program told Windows 10 or 11 on Vista, 7, 8 and 8.1.
 *
 * AnalyticsInfo.VersionInfo.DeviceFamilyVersion is the Windows version as a
 * number in a string: major << 48 | minor << 32 | build << 16 | revision,
 * written in decimal ("2814751015246136" is 10.0.19045.6456). Microsoft Learn
 * documents it only as "the version within the device family"; this layout
 * is the one programs decode (not tested here). Programs that
 * check the version this way (UWP-style code, some .NET programs) would
 * otherwise find no class and either stop or go by another source. The
 * answer is the told version (the PEB, as GetVersionEx and RtlGetVersion) with
 * the update revision the registry gives (UBR, src/common/releases.h), so
 * every source says the same. DeviceFamily is "Windows.Desktop" (Microsoft
 * Learn, AnalyticsVersionInfo.DeviceFamily), DeviceForm "Unknown", as
 * ntvx's RtlGetDeviceFamilyInfoEnum says. Not IAnalyticsInfoStatics2
 * (GetSystemPropertiesAsync) nor IAnalyticsVersionInfo2 (ProductName):
 * E_NOINTERFACE, as on Windows 10 before they came.
 *
 * Without a version setting (the PEB has the real version) the class is not
 * there: these Windows have none. In VistaExt's combase on Vista and 7, in
 * olevx on 8 and 8.1 (after Windows' own RoGetActivationFactory found none).
 * Interfaces, their IIDs and the order of their methods: the Windows SDK's
 * windows.system.profile.idl. */
#include "../common/vx.h"
#include "../common/releases.h"
#include <objbase.h>

typedef void *HSTR;
typedef HRESULT (WINAPI *mkstr_fn)(const WCHAR *, UINT32, HSTR *);
static mkstr_fn g_mkstr;

static const GUID iid_inspectable = { 0xAF86E2E0, 0xB12D, 0x4C6A, { 0x9C, 0x5A, 0xD7, 0xAA, 0x65, 0x10, 0x1E, 0x90 } },
    iid_agile = { 0x94EA2B94, 0xE9CC, 0x49E0, { 0xC0, 0xFF, 0xEE, 0x64, 0xCA, 0x8F, 0x5B, 0x90 } },
    iid_statics = { 0x1D5EE066, 0x188D, 0x5BA9, { 0x43, 0x87, 0xAC, 0xAE, 0xB0, 0xE7, 0xE3, 0x05 } },   /* IAnalyticsInfoStatics */
    iid_version = { 0x926130B8, 0x9955, 0x4C74, { 0xBD, 0xC1, 0x7C, 0xD0, 0xDE, 0xCF, 0x9B, 0x03 } };   /* IAnalyticsVersionInfo */

typedef struct { const void *const *vt; } iface;
extern const void *const vt_an_statics[8], *const vt_an_version[8];
static iface g_statics = { vt_an_statics }, g_version = { vt_an_version };

static HRESULT query(iface *i, REFIID iid, void **out)
{
    const GUID *own = i == &g_statics ? &iid_statics : &iid_version;
    if (!out) return E_POINTER;
    *out = IsEqualIID(iid, &IID_IUnknown) || IsEqualIID(iid, &iid_inspectable) || IsEqualIID(iid, &iid_agile) ||
           IsEqualIID(iid, own) ? i : NULL;
    return *out ? S_OK : E_NOINTERFACE;
}
static HRESULT STDMETHODCALLTYPE an_query(iface *i, REFIID iid, void **out) { return query(i, iid, out); }
static ULONG STDMETHODCALLTYPE an_refs(iface *i) { return 2; }
static HRESULT STDMETHODCALLTYPE an_iids(iface *i, ULONG *n, GUID **list) { if (!n || !list) return E_POINTER; *n = 0; *list = NULL; return S_OK; }
static HRESULT STDMETHODCALLTYPE an_name(iface *i, HSTR *s) { if (!s) return E_POINTER; *s = NULL; return S_OK; }
static HRESULT STDMETHODCALLTYPE an_trust(iface *i, int *t) { if (!t) return E_POINTER; *t = 0; return S_OK; }

static HRESULT str(const WCHAR *s, HSTR *out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    return g_mkstr ? g_mkstr(s, (UINT32)vx_wcslen(s), out) : E_NOTIMPL;
}

/* IAnalyticsInfoStatics */
static HRESULT STDMETHODCALLTYPE st_version(iface *i, void **out) { return query(&g_version, &iid_version, out); }
static HRESULT STDMETHODCALLTYPE st_form(iface *i, HSTR *out) { return str(L"Unknown", out); }

/* IAnalyticsVersionInfo */
static HRESULT STDMETHODCALLTYPE ve_family(iface *i, HSTR *out) { return str(L"Windows.Desktop", out); }
static HRESULT STDMETHODCALLTYPE ve_version(iface *i, HSTR *out)
{
    ULONG maj, min, bld;
    const vx_release *r;
    ULONGLONG v;
    WCHAR t[24];
    int n = 0, k;
    vx_peb_version(&maj, &min, &bld);
    r = vx_find_release(bld);
    v = (ULONGLONG)(maj & 0xFFFF) << 48 | (ULONGLONG)(min & 0xFFFF) << 32 | (ULONGLONG)(bld & 0xFFFF) << 16 | (r ? r->ubr & 0xFFFF : 0);
    do { t[n++] = (WCHAR)('0' + v % 10); v /= 10; } while (v && n < 23);
    for (k = 0; k < n / 2; k++) { WCHAR c = t[k]; t[k] = t[n - 1 - k]; t[n - 1 - k] = c; }
    t[n] = 0;
    return str(t, out);
}

const void *const vt_an_statics[8] = {
    (void *)an_query, (void *)an_refs, (void *)an_refs, (void *)an_iids, (void *)an_name, (void *)an_trust,
    (void *)st_version, (void *)st_form
};
const void *const vt_an_version[8] = {
    (void *)an_query, (void *)an_refs, (void *)an_refs, (void *)an_iids, (void *)an_name, (void *)an_trust,
    (void *)ve_family, (void *)ve_version
};

/* told Windows 10 or later (the PEB): only then is the class there */
static BOOL told_ten(void)
{
    ULONG maj;
    vx_peb_version(&maj, NULL, NULL);
    return maj >= 10 && VX_KUSER_NT_MAJOR < 10;
}

/* RoGetActivationFactory: REGDB_E_CLASSNOTREG for any other class, or
 * without a Windows 10 version told. mkstr: WindowsCreateString. */
HRESULT analytics_factory(const WCHAR *cls, UINT32 n, REFIID iid, void **out, void *mkstr)
{
    static const WCHAR name[] = L"Windows.System.Profile.AnalyticsInfo";
    if (!cls || n != sizeof(name) / sizeof(WCHAR) - 1 || vx_wcsicmp(cls, name) || !told_ten()) return REGDB_E_CLASSNOTREG;
    if (mkstr) g_mkstr = (mkstr_fn)mkstr;
    VX_TRACE("Windows Runtime: AnalyticsInfo, with the told Windows version");
    return query(&g_statics, iid, out);
}
