/* Direct Manipulation as gpui (Discord's Phoenix client) uses it: dmaniptest own | <olevx.dll> */
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <shellapi.h>
#include <objbase.h>
#include <directmanipulation.h>
static int bad;
static void check(HRESULT hr, HRESULT want, const char *what) { char b[300]; DWORD n; wsprintfA(b, "%s %s (0x%x)\r\n", hr == want ? "  ok   " : "  FAIL ", what, hr); WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), b, lstrlenA(b), &n, 0); if (hr != want) bad++; }
typedef struct { const IDirectManipulationViewportEventHandlerVtbl *vt; LONG refs; } eh;
static HRESULT WINAPI q(IDirectManipulationViewportEventHandler *t, REFIID i, void **o) { *o = 0; return E_NOINTERFACE; }
static ULONG WINAPI ar(IDirectManipulationViewportEventHandler *t) { return ++((eh *)t)->refs; }
static ULONG WINAPI re(IDirectManipulationViewportEventHandler *t) { return --((eh *)t)->refs; }
static HRESULT WINAPI c1(IDirectManipulationViewportEventHandler *t, IDirectManipulationViewport *v, DIRECTMANIPULATION_STATUS a, DIRECTMANIPULATION_STATUS b) { return S_OK; }
static HRESULT WINAPI c2(IDirectManipulationViewportEventHandler *t, IDirectManipulationViewport *v) { return S_OK; }
static HRESULT WINAPI c3(IDirectManipulationViewportEventHandler *t, IDirectManipulationViewport *v, IDirectManipulationContent *c) { return S_OK; }
static const IDirectManipulationViewportEventHandlerVtbl evt = { q, ar, re, c1, c2, c3 };
void mainCRTStartup(void)
{
    int n; WCHAR **v = CommandLineToArgvW(GetCommandLineW(), &n);
    BOOL own = n < 2 || !lstrcmpiW(v[1], L"own");
    HMODULE m = own ? GetModuleHandleW(L"ole32.dll") : LoadLibraryW(v[1]);
    HRESULT (WINAPI *make)(REFCLSID, IUnknown *, DWORD, REFIID, void **) = m ? (void *)GetProcAddress(m, "CoCreateInstance") : 0;
    IDirectManipulationManager *mg = 0; IDirectManipulationUpdateManager *up = 0; IDirectManipulationViewport *vp = 0; DWORD cookie = 0; DIRECTMANIPULATION_STATUS st = 99;
    RECT r = { 0, 0, 1000, 1000 }, r2 = { 0 }; eh h = { &evt, 1 }; ULONG left;
    HWND w = CreateWindowExA(0, "STATIC", "t", WS_POPUP, 0, 0, 100, 100, 0, 0, 0, 0);
    CoInitialize(0);
    if (!make) ExitProcess(2);
    check(make(&CLSID_DirectManipulationManager, 0, CLSCTX_INPROC_SERVER, &IID_IDirectManipulationManager, (void **)&mg), S_OK, "the manager");
    if (!mg) { check(1, 0, "RESULT: FAILED"); ExitProcess(1); }
    check(IDirectManipulationManager_GetUpdateManager(mg, &IID_IDirectManipulationUpdateManager, (void **)&up), S_OK, "GetUpdateManager");
    check(IDirectManipulationManager_CreateViewport(mg, 0, w, &IID_IDirectManipulationViewport, (void **)&vp), S_OK, "CreateViewport");
    check(IDirectManipulationViewport_ActivateConfiguration(vp, DIRECTMANIPULATION_CONFIGURATION_INTERACTION | DIRECTMANIPULATION_CONFIGURATION_TRANSLATION_X | DIRECTMANIPULATION_CONFIGURATION_SCALING), S_OK, "ActivateConfiguration");
    check(IDirectManipulationViewport_SetViewportOptions(vp, DIRECTMANIPULATION_VIEWPORT_OPTIONS_MANUALUPDATE), S_OK, "SetViewportOptions");
    check(IDirectManipulationViewport_SetViewportRect(vp, &r), S_OK, "SetViewportRect");
    check(IDirectManipulationViewport_GetViewportRect(vp, &r2), S_OK, "GetViewportRect"); check(r2.right, 1000, "the same rectangle");
    check(IDirectManipulationManager_Activate(mg, w), S_OK, "Activate");
    check(IDirectManipulationViewport_Enable(vp), S_OK, "Enable");
    check(IDirectManipulationViewport_AddEventHandler(vp, w, (void *)&h, &cookie), S_OK, "AddEventHandler"); check(h.refs > 1 && cookie, 1, "it is held");
    check(IDirectManipulationUpdateManager_Update(up, 0), S_FALSE, "Update: nothing moves");
    check(IDirectManipulationViewport_GetStatus(vp, &st), S_OK, "GetStatus"); check(st != DIRECTMANIPULATION_RUNNING && st != DIRECTMANIPULATION_INERTIA, 1, "no gesture runs");
    check(IDirectManipulationViewport_Stop(vp), S_FALSE, "Stop: nothing to stop"); check(IDirectManipulationViewport_Abandon(vp), S_OK, "Abandon");
    check(IDirectManipulationManager_Deactivate(mg, w), S_OK, "Deactivate");
    left = IDirectManipulationViewport_Release(vp); if (!own) check(left, 0, "the viewport is gone");
    left = IDirectManipulationUpdateManager_Release(up); if (!own) check(left, 0, "the update manager is gone");
    left = IDirectManipulationManager_Release(mg); if (!own) { check(left, 0, "the manager is gone"); check(h.refs, 1, "the handler is let go"); }
    check(bad, 0, bad ? "RESULT: FAILED" : "RESULT: passed"); ExitProcess(bad);
}
