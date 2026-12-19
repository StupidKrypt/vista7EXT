/* com.c - COM: the told version in WMI, and setups that ask for Explorer. */
#include <objbase.h>
#include "vxload_int.h"
#include "../common/ntpipe.h"

/* ---- the told version in WMI --------------------------------------------------
 * Win32_OperatingSystem comes from WMI's service, which knows nothing of the
 * program's setting. olevx (VistaExt's ole32 companion) wraps the WMI locator
 * a program creates, so the Version, BuildNumber, Caption and service pack of
 * the operating system objects it gets back match the told version too. The
 * hooks here catch the locators that Windows' own DLLs create for it (.NET's
 * System.Management, wbemdisp), and take the wrapper off again where COM
 * itself needs its own object (CoSetProxyBlanket). */
typedef void *(WINAPI *wrap_fn)(void *obj, REFIID iid);
static wrap_fn g_wrap, g_unwrap;
static BOOL wmi_hooks(void)
{
    static volatile LONG failed;
    wrap_fn w;
    if (g_wrap) return TRUE;
    if (failed) return FALSE;
    /* (two threads may come here at once: both find the same two functions) */
    g_unwrap = (wrap_fn)own_function(L"olevx.dll", "VxWmiUnwrap");
    w = (wrap_fn)own_function(L"olevx.dll", "VxWmiWrap");
    if (!g_unwrap || !w) { failed = 1; return FALSE; }
    g_wrap = w;
    return TRUE;
}

static const GUID g_clsid_locator = { 0x4590f811, 0x1d3a, 0x11d0, { 0x89, 0x1f, 0x00, 0xaa, 0x00, 0x4b, 0x2e, 0x24 } };
static BOOL guid_eq(const GUID *a, const GUID *b)
{
    const ULONG *x = (const ULONG *)a, *y = (const ULONG *)b;
    return x[0] == y[0] && x[1] == y[1] && x[2] == y[2] && x[3] == y[3];
}

typedef HRESULT (WINAPI *cci_fn)(REFCLSID, IUnknown *, DWORD, REFIID, void **);
typedef HRESULT (WINAPI *ccie_fn)(REFCLSID, IUnknown *, DWORD, COSERVERINFO *, DWORD, MULTI_QI *);
typedef HRESULT (WINAPI *cspb_fn)(IUnknown *, DWORD, DWORD, OLECHAR *, DWORD, DWORD, RPC_AUTH_IDENTITY_HANDLE, DWORD);

/* A setup that starts the program it has installed as the user, not as
 * administrator, has Explorer do it, and begins with the list of Explorer's
 * windows (NSIS' StdUtils, WiX' Burn; Raymond Chen, "How can I launch an
 * unelevated process from my elevated process"). VistaExt does not see that
 * start. So its service looks at the new program folders before: this waits
 * until it has ("LOOK", 30 s at most). */
static void ask_before_explorer(const GUID *clsid)
{
    static const GUID shell_windows = { 0x9BA05972, 0xF6A8, 0x11CF, { 0xA4, 0x42, 0x00, 0xA0, 0xC9, 0x0A, 0x8F, 0x39 } };
    WCHAR look[] = L"LOOK";
    if (!g_setup || !clsid || !guid_eq(clsid, &shell_windows)) return;
    trace("a setup asks for Explorer: the service looks at the new programs first", NULL, NULL);
    if (!ntpipe_tell(look, 5, 3000, 30000, TRUE)) trace("the service did not answer", NULL, NULL);
}

static void *g_real_cci, *g_real_ccie, *g_real_cspb;

/* a watched setup, and any setup on Windows 8 (whose ole32 sends its programs to
 * combase.dll): nothing else of its COM calls is touched */
static HRESULT WINAPI hook_cci_watch(REFCLSID clsid, IUnknown *outer, DWORD ctx, REFIID iid, void **out)
{
    ask_before_explorer(clsid);
    return ((cci_fn)g_real_cci)(clsid, outer, ctx, iid, out);
}

static HRESULT WINAPI hook_cci(REFCLSID clsid, IUnknown *outer, DWORD ctx, REFIID iid, void **out)
{
    ULONG a, b, c;
    HRESULT hr;
    ask_before_explorer(clsid);
    hr = ((cci_fn)g_real_cci)(clsid, outer, ctx, iid, out);
    if (hr >= 0 && out && *out && clsid && guid_eq(clsid, &g_clsid_locator) && version_told(&a, &b, &c) && wmi_hooks())
        *out = g_wrap(*out, iid);
    return hr;
}

static HRESULT WINAPI hook_ccie(REFCLSID clsid, IUnknown *outer, DWORD ctx, COSERVERINFO *srv, DWORD n, MULTI_QI *mqi)
{
    ULONG a, b, c, i;
    HRESULT hr;
    ask_before_explorer(clsid);
    hr = ((ccie_fn)g_real_ccie)(clsid, outer, ctx, srv, n, mqi);
    if (hr >= 0 && mqi && clsid && guid_eq(clsid, &g_clsid_locator) && version_told(&a, &b, &c) && wmi_hooks())
        for (i = 0; i < n; i++) if (mqi[i].hr >= 0 && mqi[i].pItf) mqi[i].pItf = g_wrap(mqi[i].pItf, mqi[i].pIID);
    return hr;
}

static HRESULT WINAPI hook_cspb(IUnknown *p, DWORD a, DWORD b, OLECHAR *c, DWORD d, DWORD e, RPC_AUTH_IDENTITY_HANDLE f, DWORD g)
{
    if (p && g_unwrap) p = g_unwrap(p, NULL);
    return ((cspb_fn)g_real_cspb)(p, a, b, c, d, e, f, g);
}

/* ole32 mostly arrives later: before anything is linked to it */
static BYTE *g_dll;                       /* where the functions below are */

void ole32_loaded(BYTE *base, const UNICODE_STRING *full)
{
    if (g_dll || !in_windows(full)) return;
#if VX_OS >= 602
    if (is_file(full, L"combase.dll")) {
        if (g_watch) {
            redirect(base, "CoCreateInstance", (void *)hook_cci_watch, &g_real_cci);
        } else {
            redirect(base, "CoCreateInstance", (void *)hook_cci, &g_real_cci);
            redirect(base, "CoCreateInstanceEx", (void *)hook_ccie, &g_real_ccie);
            redirect(base, "CoSetProxyBlanket", (void *)hook_cspb, &g_real_cspb);
        }
        if (g_real_cci || g_real_ccie || g_real_cspb) g_dll = base;
        return;
    }
    if (!g_setup && is_file(full, L"ole32.dll")) {
        if (g_watch) {
            redirect(base, "CoCreateInstance", (void *)hook_cci_watch, &g_real_cci);
        } else {
            redirect(base, "CoCreateInstance", (void *)hook_cci, &g_real_cci);
            redirect(base, "CoCreateInstanceEx", (void *)hook_ccie, &g_real_ccie);
            redirect(base, "CoSetProxyBlanket", (void *)hook_cspb, &g_real_cspb);
        }
        if (g_real_cci || g_real_ccie || g_real_cspb) g_dll = base;
    }
#else
    if (!is_file(full, L"ole32.dll")) return;
    g_dll = base;
    if (g_watch) { redirect(base, "CoCreateInstance", (void *)hook_cci_watch, &g_real_cci); return; }
    redirect(base, "CoCreateInstance", (void *)hook_cci, &g_real_cci);
    redirect(base, "CoCreateInstanceEx", (void *)hook_ccie, &g_real_ccie);
    redirect(base, "CoSetProxyBlanket", (void *)hook_cspb, &g_real_cspb);
#endif
}

/* unloaded: it may come back, at another place */
void ole32_gone(BYTE *base)
{
    if (base != g_dll) return;
    g_dll = NULL;
    g_real_cci = g_real_ccie = g_real_cspb = NULL;
}
