/* What Windows 7 has and Vista lacks, the other DLLs: wtsapi32, wsdapi, newdev, tdh, sechost. */
#include "bp.h"
#include <wtsapi32.h>
#include <sddl.h>
#include <setupapi.h>
#include <objbase.h>
#define wt L"wtsapi32.dll"
#define ws L"wsdapi.dll"

/* ---- wtsapi32 ------------------------------------------------------------- */
typedef struct { DWORD env; int state; DWORD id; WCHAR *name, *host, *user, *domain, *farm; } SES1;
typedef struct { DWORD session, pid; WCHAR *name; PSID sid; DWORD threads, handles, page, peakpage, ws_, peakws; LARGE_INTEGER user, kernel; } PROC1;
typedef struct { DWORD session, pid; WCHAR *name; PSID sid; } PROC0;

void t_wts(void)
{
    DWORD level, n, i, me = GetCurrentProcessId(), mysession = 0, need = 0;
    SES1 *s = NULL;
    PROC1 *p = NULL;
    BOOL found;
    WCHAR (*names)[33];
    DWORD *cfg;
    FN(wt, WTSEnumerateSessionsExW, BOOL, (HANDLE, DWORD *, DWORD, SES1 **, DWORD *));
    FN(wt, WTSEnumerateSessionsExA, BOOL, (HANDLE, DWORD *, DWORD, SES1 **, DWORD *));
    FN(wt, WTSFreeMemoryExW, BOOL, (int, void *, ULONG));
    FN(wt, WTSFreeMemoryExA, BOOL, (int, void *, ULONG));
    FN(wt, WTSEnumerateProcessesExW, BOOL, (HANDLE, DWORD *, DWORD, PROC1 **, DWORD *));
    FN(wt, WTSEnumerateProcessesExA, BOOL, (HANDLE, DWORD *, DWORD, PROC1 **, DWORD *));
    FN(wt, WTSOpenServerExW, HANDLE, (WCHAR *));
    FN(wt, WTSCloseServer, void, (HANDLE));
    FN(wt, WTSEnumerateListenersW, BOOL, (HANDLE, void *, DWORD, void *, DWORD *));
    FN(wt, WTSQueryListenerConfigW, BOOL, (HANDLE, void *, DWORD, const WCHAR *, void *));
    FN(wt, WTSGetListenerSecurityW, BOOL, (HANDLE, void *, DWORD, const WCHAR *, SECURITY_INFORMATION, PSECURITY_DESCRIPTOR, DWORD, DWORD *));
    if (!bp_vista_only() || !pWTSEnumerateSessionsExW || !pWTSEnumerateProcessesExW || !pWTSFreeMemoryExW) return;
    ProcessIdToSessionId(me, &mysession);

    level = 1; n = 0;
    OK(pWTSEnumerateSessionsExW(NULL, &level, 0, &s, &n)); OK(n > 0);
    for (found = FALSE, i = 0; s && i < n; i++) {
        if (s[i].id != mysession) continue;
        found = TRUE; OK(s[i].name != NULL); EQ(s[i].env, s[i].id);
        INFO(L"  session %u state %d '%s' user '%s' domain '%s'\r\n", s[i].id, s[i].state, s[i].name, s[i].user ? s[i].user : L"-", s[i].domain ? s[i].domain : L"-");
    }
    OK(found);
    if (s) OK(pWTSFreeMemoryExW(2, s, n));
    level = 1; s = NULL;
    OK(pWTSEnumerateSessionsExA(NULL, &level, 0, &s, &n));
    if (s) { OK(((char *)s[0].name)[1] != 0 || !((char *)s[0].name)[0]); OK(pWTSFreeMemoryExA(2, s, n)); }
    level = 2; FAILS(pWTSEnumerateSessionsExW(NULL, &level, 0, &s, &n), ERROR_INVALID_PARAMETER);
    level = 1; FAILS(pWTSEnumerateSessionsExW(NULL, &level, 1, &s, &n), ERROR_INVALID_PARAMETER);

    level = 1; n = 0;
    OK(pWTSEnumerateProcessesExW(NULL, &level, (DWORD)-2, &p, &n)); OK(n > 1);
    for (found = FALSE, i = 0; p && i < n; i++) {
        if (p[i].pid != me) continue;
        found = TRUE;
        OK(p[i].name && !vx_wcsicmp(p[i].name, L"bptest.exe")); EQ(p[i].session, mysession);
        OK(p[i].threads >= 1 && p[i].threads < 200); 
        if (!bp_wine) { OK(p[i].handles > 3); OK(p[i].ws_ > 0x10000 && p[i].ws_ <= p[i].peakws); OK(p[i].page > 0x1000 && p[i].page <= p[i].peakpage); OK(p[i].sid && IsValidSid(p[i].sid)); }
    }
    OK(found);
    if (p) OK(pWTSFreeMemoryExW(1, p, n));
    level = 0; n = 0;
    OK(pWTSEnumerateProcessesExW(NULL, &level, mysession, &p, &n));         /* one session, short form */
    for (found = FALSE, i = 0; p && i < n; i++) { PROC0 *q = (PROC0 *)p + i; if (q->pid == me) found = TRUE; if (q->session != mysession) break; }
    OK(found); EQ(i, n);
    if (p) OK(pWTSFreeMemoryExW(0, p, n));
    level = 0; n = 5; OK(pWTSEnumerateProcessesExW(NULL, &level, 0x7654321, &p, &n)); EQ(n, 0);
    if (p) pWTSFreeMemoryExW(0, p, 0);
    level = 7; FAILS(pWTSEnumerateProcessesExW(NULL, &level, 0, &p, &n), ERROR_INVALID_PARAMETER);

    if (bp_vx && pWTSEnumerateListenersW) { FAILS(pWTSEnumerateListenersW(NULL, &n, 0, NULL, &n), ERROR_INVALID_PARAMETER); FAILS(pWTSEnumerateListenersW(NULL, NULL, 1, NULL, &n), ERROR_INVALID_PARAMETER); }
    if (bp_wine || !pWTSEnumerateListenersW || !pWTSQueryListenerConfigW || !pWTSGetListenerSecurityW) return;
    n = 0; OK(pWTSEnumerateListenersW(NULL, NULL, 0, NULL, &n)); OK(n >= 1);
    names = LocalAlloc(LPTR, (n + 1) * sizeof(*names)); cfg = LocalAlloc(LPTR, 4096);
    OK(pWTSEnumerateListenersW(NULL, NULL, 0, names, &n));
    for (found = FALSE, i = 0; i < n; i++) { INFO(L"  listener '%s'\r\n", names[i]); if (!vx_wcsicmp(names[i], L"RDP-Tcp")) found = TRUE; }
    OK(found);
    OK(pWTSQueryListenerConfigW(NULL, NULL, 0, L"RDP-Tcp", cfg));
    INFO(L"  version %u enabled %u count %u port %u level %u\r\n", cfg[0], cfg[1], cfg[2], cfg[17], cfg[24]);
    EQ(cfg[17], 3389); OK(cfg[1] <= 1); OK(cfg[24] >= 1 && cfg[24] <= 4);
    OK(!pWTSQueryListenerConfigW(NULL, NULL, 0, L"NoSuch", cfg));
    OK(!pWTSGetListenerSecurityW(NULL, NULL, 0, L"RDP-Tcp", DACL_SECURITY_INFORMATION, NULL, 0, &need)); EQ(GetLastError(), ERROR_INSUFFICIENT_BUFFER);
    OK(need >= 20 && need < 4096);
    if (need >= 20 && need < 4096) {
        BOOL there = FALSE, def;
        PACL acl = NULL;
        OK(pWTSGetListenerSecurityW(NULL, NULL, 0, L"RDP-Tcp", DACL_SECURITY_INFORMATION, cfg, need, &need));
        OK(IsValidSecurityDescriptor(cfg)); OK(GetSecurityDescriptorDacl(cfg, &there, &acl, &def)); OK(there && acl && acl->AceCount);
    }
    LocalFree(names); LocalFree(cfg);
}

/* ---- wsdapi ---------------------------------------------------------------- */
void t_wsd(void)
{
    static const WCHAR all[] = L" !\"#$%&'()*+,-./0129:;<=>?@AZ[\\]^_`az{|}~\x7f\x80\xe9\x20ac\xD83D\xDE00";
    static const WCHAR all_enc[] = L"%20!%22#$%25&'()*+,-./0129:;%3C=%3E?@AZ[%5C]%5E_%60az%7B%7C%7D~%7F%C2%80%C3%A9%E2%82%AC%F0%9F%98%80";
    static const struct { const WCHAR *s, *r; DWORD n; HRESULT hr; } dec[] = {
        { L"a%20b", L"a b", 3, 0 }, { L"%", NULL, 77, E_FAIL }, { L"%2", NULL, 77, E_FAIL }, { L"%zz", NULL, 77, E_FAIL }, { L"%41%", NULL, 77, E_FAIL },
        { L"%E2%82%AC", L"\x20ac", 1, 0 }, { L"%c3%a9", L"\xe9", 1, 0 }, { L"%C3", L"\xfffd", 1, 0 }, { L"a+b", L"a+b", 3, 0 }, { L"%00x", L"", 2, 0 },
        { L"", NULL, 77, E_INVALIDARG }, { L"\xe9%41", L"\xe9" L"A", 2, 0 } };
    LPWSTR o = NULL;
    DWORD n;
    unsigned i;
    IUnknown *u;
    FN(ws, WSDUriEncode, HRESULT, (LPCWSTR, DWORD, LPWSTR *, DWORD *));
    FN(ws, WSDUriDecode, HRESULT, (LPCWSTR, DWORD, LPWSTR *, DWORD *));
    FN(ws, WSDFreeLinkedMemory, void, (void *));
    FN(ws, WSDCreateDiscoveryProvider2, HRESULT, (void *, void *, DWORD, IUnknown **));
    FN(ws, WSDCreateDiscoveryPublisher2, HRESULT, (void *, void *, DWORD, IUnknown **));
    FN(ws, WSDCreateDeviceHost2, HRESULT, (LPCWSTR, void *, void *, DWORD, IUnknown **));
    FN(ws, WSDCreateDeviceProxy2, HRESULT, (LPCWSTR, LPCWSTR, void *, void *, DWORD, IUnknown **));
    if (!bp_vista_only() || !pWSDUriEncode || !pWSDUriDecode || !pWSDFreeLinkedMemory) return;
    EQ(pWSDUriEncode(all, vx_wcslen(all), &o, &n), S_OK); EQ(n, 99); OK(o && !vx_wcscmp(o, all_enc));
    if (o) { LPWSTR b = NULL; EQ(pWSDUriDecode(o, vx_wcslen(o), &b, &n), S_OK); EQ(n, 47); OK(b && !vx_wcscmp(b, all)); pWSDFreeLinkedMemory(b); pWSDFreeLinkedMemory(o); }
    EQ((DWORD)pWSDUriEncode(L"abc d", 0, &o, &n), (DWORD)E_INVALIDARG); EQ((DWORD)pWSDUriEncode(NULL, 5, &o, &n), (DWORD)E_INVALIDARG); EQ((DWORD)pWSDUriEncode(L"abc d", 5, NULL, &n), (DWORD)E_POINTER);
    o = NULL; EQ(pWSDUriEncode(L"abc d", 3, &o, NULL), S_OK); OK(o && !vx_wcscmp(o, L"abc")); pWSDFreeLinkedMemory(o);
    for (i = 0; i < sizeof(dec) / sizeof(*dec); i++) {
        o = NULL; n = 77;
        EQ((DWORD)pWSDUriDecode(dec[i].s, vx_wcslen(dec[i].s), &o, &n), (DWORD)dec[i].hr); EQ(n, dec[i].n);
        OK(dec[i].r ? o && !vx_wcscmp(o, dec[i].r) : !o);
        if (o) pWSDFreeLinkedMemory(o);
    }
    if (bp_wine && !bp_vx) return;
    if (bp_vx) {                        /* settings Vista cannot keep: refused, never dropped */
        DWORD set[4] = { 1 };
        u = (IUnknown *)1; EQ((DWORD)pWSDCreateDiscoveryProvider2(NULL, set, 1, &u), (DWORD)E_NOTIMPL); OK(!u);
        u = (IUnknown *)1; EQ((DWORD)pWSDCreateDeviceProxy2(L"urn:uuid:1", L"urn:uuid:2", NULL, set, 1, &u), (DWORD)E_NOTIMPL); OK(!u);
    }
    if (bp_wine) return;                /* (Wine's makes no device hosts) */
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    u = NULL; EQ(pWSDCreateDiscoveryProvider2(NULL, NULL, 0, &u), S_OK); if (u) u->lpVtbl->Release(u);
    u = NULL; EQ(pWSDCreateDiscoveryPublisher2(NULL, NULL, 0, &u), S_OK); if (u) u->lpVtbl->Release(u);
    u = NULL; EQ(pWSDCreateDeviceHost2(L"urn:uuid:3d6a1c5e-6d6a-4b39-8b3d-0a0b0c0d0e0f", NULL, NULL, 0, &u), S_OK); if (u) u->lpVtbl->Release(u);
    CoUninitialize();
}

/* whoever looks these functions up by name in Windows' own DLL gets them too (companions.h, VX_FEW_ASK) */
static void t_asked(void)
{
    static const struct { const WCHAR *dll; const char *fn; } a[] = { { L"secur32.dll", "SspiExcludePackage" }, { L"credui.dll", "SspiPromptForCredentialsW" }, { L"propsys.dll", "PSPropertyBag_ReadStr" },
        { L"wtsapi32.dll", "WTSEnumerateSessionsExW" }, { L"wsdapi.dll", "WSDUriEncode" }, { L"newdev.dll", "DiUninstallDevice" }, { L"tdh.dll", "TdhFormatProperty" } };
    HMODULE k = bp_load(L"kernelvx.dll"), svx = bp_load(L"svx.dll"), m;
    FARPROC (WINAPI *get)(HMODULE, LPCSTR) = (void *)GetProcAddress(k, "GetProcAddress");
    unsigned i;
    for (i = 0; i < sizeof(a) / sizeof(*a); i++) {
        FARPROC own, f;
        if (!(m = LoadLibraryW(a[i].dll))) { INFO(L"  no %s\r\n", a[i].dll); continue; }
        own = GetProcAddress(m, a[i].fn);
        f = get(m, a[i].fn);
        bp_check(f && f == (own ? own : GetProcAddress(svx, a[i].fn)), a[i].fn, __LINE__, i);
        FAILS(get(m, "NoSuchFunctionAtAll"), ERROR_PROC_NOT_FOUND);
    }
    m = LoadLibraryW(L"version.dll");           /* (another DLL is not given them) */
    OK(!get(m, "TdhFormatProperty"));
}

/* ---- newdev, sechost ------------------------------------------------------- */
void t_vista(void)
{
    HMODULE adv = bp_vx ? bp_load(L"advapivx.dll") : NULL;      /* (what svx passes on for sechost ends there) */
    /* (nothing is uninstalled here: only what it refuses) */
    FN(L"newdev.dll", DiUninstallDevice, BOOL, (HWND, HDEVINFO, SP_DEVINFO_DATA *, DWORD, BOOL *));
    FN(L"sechost.dll", LookupAccountSidLocalW, BOOL, (PSID, LPWSTR, LPDWORD, LPWSTR, LPDWORD, PSID_NAME_USE));
    FN(L"sechost.dll", LookupAccountNameLocalW, BOOL, (LPCWSTR, PSID, LPDWORD, LPWSTR, LPDWORD, PSID_NAME_USE));
    FN(L"sechost.dll", OpenSCManagerW, SC_HANDLE, (LPCWSTR, LPCWSTR, DWORD));
    SP_DEVINFO_DATA d = { sizeof(d) };
    if (!bp_vista_only()) return;
    if (bp_vx) t_asked();
    if (pDiUninstallDevice && (bp_vx || !bp_wine)) {
        FAILS(pDiUninstallDevice(NULL, NULL, &d, 1, NULL), ERROR_INVALID_FLAGS);
        OK(!pDiUninstallDevice(NULL, INVALID_HANDLE_VALUE, &d, 0, NULL));
    }
    if (pLookupAccountSidLocalW && pLookupAccountNameLocalW) {
        BYTE sid[68], back[68];
        WCHAR name[100], dom[100];
        DWORD cb = sizeof(sid), n = 100, k = 100;
        SID_NAME_USE use;
        CreateWellKnownSid(WinLocalSystemSid, NULL, sid, &cb);
        OK(pLookupAccountSidLocalW(sid, name, &n, dom, &k, &use)); OK(name[0]); EQ(use, SidTypeWellKnownGroup);
        cb = sizeof(back); k = 100;
        OK(pLookupAccountNameLocalW(name, back, &cb, dom, &k, &use)); OK(EqualSid(sid, back));
    }
    if (pOpenSCManagerW) { SC_HANDLE h = pOpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT); OK(h); if (h) CloseServiceHandle(h); }
}
