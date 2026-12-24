/* small.c - wsdapi.dll, newdev.dll and sechost.dll: the few functions of Windows 7's that
 * Vista's own can do. (Microsoft Learn: wsdutil.h, wsdhost.h, wsdclient.h, wsddisco.h, newdev.h,
 * winbase.h) */
#include "../common/vx.h"
#include <sddl.h>
#include <setupapi.h>
#include <cfgmgr32.h>
#include <objbase.h>

/* ---- wsdapi: Web Services on Devices ------------------------------------------ */
void *WINAPI WSDAllocateLinkedMemory(void *parent, SIZE_T cb);

/* the result is the caller's, freed with WSDFreeLinkedMemory; cut at its first zero or not, "n" tells */
static HRESULT linked(const WCHAR *s, DWORD n, LPWSTR *out, DWORD *cch)
{
    WCHAR *w = WSDAllocateLinkedMemory(NULL, ((SIZE_T)n + 1) * sizeof(WCHAR));
    if (!w) return E_OUTOFMEMORY;
    vx_memcpy(w, s, n * sizeof(WCHAR));
    w[n] = 0;
    *out = w;
    if (cch) *cch = n;
    return S_OK;
}

static BYTE *utf8(const WCHAR *s, DWORD n, int *cb)
{
    BYTE *b;
    *cb = WideCharToMultiByte(CP_UTF8, 0, s, (int)n, NULL, 0, NULL, NULL);
    if (*cb <= 0 || !(b = LocalAlloc(LPTR, *cb))) return NULL;
    WideCharToMultiByte(CP_UTF8, 0, s, (int)n, (char *)b, *cb, NULL, NULL);
    return b;
}

/* What stays as it is was seen with Windows 7's: letters, digits and the characters a URI is
 * made of (RFC 3986). All others as %XX of their UTF-8 bytes. */
VX_EXPORT HRESULT WINAPI vx_WSDUriEncode(LPCWSTR s, DWORD n, LPWSTR *out, DWORD *cch)
{
    static const char hex[] = "0123456789ABCDEF", plain[] = "!#$&'()*+,-./:;=?@[]_~";
    BYTE *b;
    WCHAR *w;
    int cb, i, k;
    DWORD at = 0;
    HRESULT hr;
    VX_TRACE("WSDUriEncode");
    if (!s || !n || n > 0x1000000) return E_INVALIDARG;
    if (!out) return E_POINTER;
    if (!(b = utf8(s, n, &cb))) return E_OUTOFMEMORY;
    if (!(w = LocalAlloc(LPTR, ((SIZE_T)cb * 3 + 1) * sizeof(WCHAR)))) { LocalFree(b); return E_OUTOFMEMORY; }
    for (i = 0; i < cb; i++) {
        BYTE c = b[i];
        BOOL keep = (c >= '0' && c <= '9') || ((c | 32) >= 'a' && (c | 32) <= 'z');
        for (k = 0; !keep && plain[k]; k++) keep = c == (BYTE)plain[k];
        if (keep) { w[at++] = c; continue; }
        w[at++] = '%';
        w[at++] = hex[c >> 4];
        w[at++] = hex[c & 15];
    }
    hr = linked(w, at, out, cch);
    LocalFree(w);
    LocalFree(b);
    return hr;
}

static int digit(BYTE c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; }

VX_EXPORT HRESULT WINAPI vx_WSDUriDecode(LPCWSTR s, DWORD n, LPWSTR *out, DWORD *cch)
{
    BYTE *b;
    WCHAR *w;
    int cb, i, k = 0;
    HRESULT hr = S_OK;
    VX_TRACE("WSDUriDecode");
    if (!s || !n || n > 0x1000000) return E_INVALIDARG;
    if (!out) return E_POINTER;
    if (!(b = utf8(s, n, &cb))) return E_OUTOFMEMORY;
    for (i = 0; i < cb; i++, k++) {
        if (b[i] != '%') { b[k] = b[i]; continue; }
        if (i + 2 >= cb || digit(b[i + 1]) < 0 || digit(b[i + 2]) < 0) { hr = E_FAIL; break; }
        b[k] = (BYTE)(digit(b[i + 1]) << 4 | digit(b[i + 2]));
        i += 2;
    }
    if (SUCCEEDED(hr)) {
        if ((w = LocalAlloc(LPTR, (SIZE_T)k * sizeof(WCHAR) + 2))) {
            hr = linked(w, (DWORD)MultiByteToWideChar(CP_UTF8, 0, (char *)b, k, w, k), out, cch);
            LocalFree(w);
        } else hr = E_OUTOFMEMORY;
    }
    LocalFree(b);
    return hr;
}

/* The four "...2" functions take a list of settings (signed messages, certificates, sizes). Vista's
 * library has none of them: without settings they are the older functions, with any they
 * fail, so that no program believes its messages are signed. */
HRESULT WINAPI WSDCreateDiscoveryProvider(IUnknown *, IUnknown **);
HRESULT WINAPI WSDCreateDiscoveryPublisher(IUnknown *, IUnknown **);
#define NO_SETTINGS(out, n) do { if (!(out)) return E_POINTER; *(out) = NULL; if (n) return E_NOTIMPL; } while (0)

VX_EXPORT HRESULT WINAPI vx_WSDCreateDeviceHost2(LPCWSTR id, IUnknown *ctx, const void *settings, DWORD n, IUnknown **out)
{
    VX_TRACE("WSDCreateDeviceHost2");
    HRESULT (WINAPI *f)(LPCWSTR, IUnknown *, IUnknown **) = (void *)vx_native(L"wsdapi.dll", "WSDCreateDeviceHost");
    NO_SETTINGS(out, n);
    return f ? f(id, ctx, out) : E_NOTIMPL;
}

VX_EXPORT HRESULT WINAPI vx_WSDCreateDeviceProxy2(LPCWSTR device, LPCWSTR id, IUnknown *ctx, const void *settings, DWORD n, IUnknown **out)
{
    VX_TRACE("WSDCreateDeviceProxy2");
    HRESULT (WINAPI *f)(LPCWSTR, LPCWSTR, IUnknown *, IUnknown **) = (void *)vx_native(L"wsdapi.dll", "WSDCreateDeviceProxy");
    NO_SETTINGS(out, n);
    return f ? f(device, id, ctx, out) : E_NOTIMPL;
}

VX_EXPORT HRESULT WINAPI vx_WSDCreateDiscoveryProvider2(IUnknown *ctx, const void *settings, DWORD n, IUnknown **out)
{
    VX_TRACE("WSDCreateDiscoveryProvider2");
    NO_SETTINGS(out, n);
    return WSDCreateDiscoveryProvider(ctx, out);
}

VX_EXPORT HRESULT WINAPI vx_WSDCreateDiscoveryPublisher2(IUnknown *ctx, const void *settings, DWORD n, IUnknown **out)
{
    VX_TRACE("WSDCreateDiscoveryPublisher2");
    NO_SETTINGS(out, n);
    return WSDCreateDiscoveryPublisher(ctx, out);
}

/* ---- newdev: DiUninstallDevice --------------------------------------------------
 * DIF_REMOVE for the device and, once that worked, for the devices that were below it. */
static BOOL remove_one(HDEVINFO set, SP_DEVINFO_DATA *dev, BOOL *restart)
{
    SP_REMOVEDEVICE_PARAMS r;
    SP_DEVINSTALL_PARAMS_W *p;
    vx_memset(&r, 0, sizeof(r));
    r.ClassInstallHeader.cbSize = sizeof(r.ClassInstallHeader);
    r.ClassInstallHeader.InstallFunction = DIF_REMOVE;
    r.Scope = DI_REMOVEDEVICE_GLOBAL;
    if (!SetupDiSetClassInstallParamsW(set, dev, &r.ClassInstallHeader, sizeof(r)) || !SetupDiCallClassInstaller(DIF_REMOVE, set, dev)) return FALSE;
    if ((p = LocalAlloc(LPTR, sizeof(*p)))) {
        p->cbSize = sizeof(*p);
        if (SetupDiGetDeviceInstallParamsW(set, dev, p) && (p->Flags & (DI_NEEDREBOOT | DI_NEEDRESTART))) *restart = TRUE;
        LocalFree(p);
    }
    return TRUE;
}

typedef struct { WCHAR *id; DWORD n, cap; } idlist;             /* MAX_DEVICE_ID_LEN characters each */

/* everything below <node>, the lowest first */
static void below(DEVINST node, idlist *l, int depth)
{
    DEVINST c;
    if (depth > 16 || CM_Get_Child(&c, node, 0) != CR_SUCCESS) return;
    do {
        below(c, l, depth + 1);
        if (l->n < l->cap && CM_Get_Device_IDW(c, l->id + (SIZE_T)l->n * MAX_DEVICE_ID_LEN, MAX_DEVICE_ID_LEN, 0) == CR_SUCCESS) l->n++;
    } while (CM_Get_Sibling(&c, c, 0) == CR_SUCCESS);
}

VX_EXPORT BOOL WINAPI vx_DiUninstallDevice(HWND parent, HDEVINFO set, SP_DEVINFO_DATA *dev, DWORD flags, BOOL *need_restart)
{
    SID_IDENTIFIER_AUTHORITY nt = { SECURITY_NT_AUTHORITY };
    PSID admins = NULL;
    BOOL admin = FALSE, restart = FALSE;
    idlist l = { NULL, 0, 256 };
    DWORD i;
    VX_TRACE("DiUninstallDevice");
    if (flags) { SetLastError(ERROR_INVALID_FLAGS); return FALSE; }
    if (!dev || !set || set == INVALID_HANDLE_VALUE) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (AllocateAndInitializeSid(&nt, 2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_ADMINS, 0, 0, 0, 0, 0, 0, &admins)) {
        if (!CheckTokenMembership(NULL, admins, &admin)) admin = FALSE;
        FreeSid(admins);
    }
    if (!admin) { SetLastError(ERROR_ACCESS_DENIED); return FALSE; }
    if ((l.id = LocalAlloc(LPTR, (SIZE_T)l.cap * MAX_DEVICE_ID_LEN * sizeof(WCHAR)))) below(dev->DevInst, &l, 0);
    if (!remove_one(set, dev, &restart)) {
        i = GetLastError();
        LocalFree(l.id);
        SetLastError(i);
        return FALSE;
    }
    for (i = 0; i < l.n; i++) {                 /* (whether these go too is not told: Windows 7 the same) */
        HDEVINFO s = SetupDiCreateDeviceInfoList(NULL, NULL);
        SP_DEVINFO_DATA d;
        if (s == INVALID_HANDLE_VALUE) continue;
        d.cbSize = sizeof(d);
        if (SetupDiOpenDeviceInfoW(s, l.id + (SIZE_T)i * MAX_DEVICE_ID_LEN, parent, 0, &d)) remove_one(s, &d, &restart);
        SetupDiDestroyDeviceInfoList(s);
    }
    LocalFree(l.id);
    if (need_restart) *need_restart = restart;
    else if (restart) SetupPromptReboot(NULL, parent, FALSE);
    SetLastError(0);
    return TRUE;
}

/* ---- sechost -----------------------------------------------------------------
 * Names of accounts "as this PC knows them": Vista has one lookup for both. (Its service functions
 * are in Vista's advapi32, tools/gen.py passes them on.) */
VX_EXPORT BOOL WINAPI vx_LookupAccountSidLocalW(PSID sid, LPWSTR name, LPDWORD cn, LPWSTR domain, LPDWORD cd, PSID_NAME_USE use)
{
    VX_TRACE("LookupAccountSidLocalW");
    return LookupAccountSidW(NULL, sid, name, cn, domain, cd, use);
}

VX_EXPORT BOOL WINAPI vx_LookupAccountSidLocalA(PSID sid, LPSTR name, LPDWORD cn, LPSTR domain, LPDWORD cd, PSID_NAME_USE use)
{
    VX_TRACE("LookupAccountSidLocalA");
    return LookupAccountSidA(NULL, sid, name, cn, domain, cd, use);
}

VX_EXPORT BOOL WINAPI vx_LookupAccountNameLocalW(LPCWSTR account, PSID sid, LPDWORD cs, LPWSTR domain, LPDWORD cd, PSID_NAME_USE use)
{
    VX_TRACE("LookupAccountNameLocalW");
    return LookupAccountNameW(NULL, account, sid, cs, domain, cd, use);
}

VX_EXPORT BOOL WINAPI vx_LookupAccountNameLocalA(LPCSTR account, PSID sid, LPDWORD cs, LPSTR domain, LPDWORD cd, PSID_NAME_USE use)
{
    VX_TRACE("LookupAccountNameLocalA");
    return LookupAccountNameA(NULL, account, sid, cs, domain, cd, use);
}
