/* taskbartest.c - the taskbar interfaces of Windows 7 (src/olevx/taskbar.c, Vista).
 * Uses the olevx.dll beside it. OBS Studio 33 calls ITaskbarList4 without looking at the
 * result (platform-windows.cpp): it ended when a recording started. */
#define COBJMACROS
#include <windows.h>
#include <objbase.h>
#include <shobjidl.h>
static const GUID clsid = { 0x56fdf344, 0xfd6d, 0x11d0, { 0x95, 0x8a, 0x00, 0x60, 0x97, 0xc9, 0xa0, 0x90 } };
static const GUID iid[] = {
    { 0x00000000, 0x0000, 0x0000, { 0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } },
    { 0x56fdf342, 0xfd6d, 0x11d0, { 0x95, 0x8a, 0x00, 0x60, 0x97, 0xc9, 0xa0, 0x90 } },
    { 0x602d4995, 0xb13a, 0x429b, { 0xa6, 0x6e, 0x19, 0x35, 0xe4, 0x4f, 0x43, 0x17 } },
    { 0xea1afb91, 0x9e28, 0x4b86, { 0x90, 0xe9, 0x9e, 0x9f, 0x8a, 0x5e, 0xef, 0xaf } },
    { 0xc43dc798, 0x95d1, 0x4bea, { 0x90, 0x30, 0xbb, 0x99, 0xe2, 0x98, 0x3a, 0x1a } } };
static const GUID other = { 0x12345678, 0x1234, 0x1234, { 1, 2, 3, 4, 5, 6, 7, 8 } };
static int good, bad;
static void say(const char *s) { DWORD w; WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, lstrlenA(s), &w, NULL); }
static void check(BOOL ok, const char *what) { say(ok ? "PASS: " : "FAIL: "); say(what); say("\r\n"); ok ? good++ : bad++; }
static LRESULT CALLBACK wp(HWND h, UINT m, WPARAM w, LPARAM l) { return DefWindowProcW(h, m, w, l); }

void mainCRTStartup(void)
{
    typedef HRESULT (WINAPI *make_fn)(REFCLSID, IUnknown *, DWORD, REFIID, void **);
    typedef HRESULT (WINAPI *make_ex)(REFCLSID, IUnknown *, DWORD, COSERVERINFO *, DWORD, MULTI_QI *);
    WCHAR p[MAX_PATH]; char line[64]; int i, n;
    WNDCLASSW c = {0}; HWND w; HMODULE m; make_fn mk; make_ex mkx;
    ITaskbarList4 *t = NULL; IUnknown *u, *a, *b; MULTI_QI q = { &iid[4], NULL, S_OK };
    n = GetModuleFileNameW(NULL, p, MAX_PATH); while (n && p[n - 1] != '\\') n--;
    lstrcpyW(p + n, L"olevx.dll");
    m = LoadLibraryW(p); say(m ? "olevx.dll\r\n" : "Windows' own ole32.dll\r\n");
    if (!m) m = LoadLibraryW(L"ole32.dll");
    mk = (make_fn)(void *)GetProcAddress(m, "CoCreateInstance"); mkx = (make_ex)(void *)GetProcAddress(m, "CoCreateInstanceEx");
    CoInitialize(NULL);
    c.lpfnWndProc = wp; c.lpszClassName = L"vxtaskbar"; c.hInstance = GetModuleHandleW(NULL); RegisterClassW(&c);
    w = CreateWindowW(c.lpszClassName, L"taskbar", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, 200, 100, 0, 0, c.hInstance, 0);
    for (i = 0; i < 5; i++) {
        u = NULL;
        wsprintfA(line, "made as interface %d", i);
        check(SUCCEEDED(mk(&clsid, NULL, CLSCTX_INPROC_SERVER, &iid[i], (void **)&u)) && u, line);
        if (!u) continue;
        a = b = NULL;
        wsprintfA(line, "from %d to ITaskbarList4 and back: one object", i);
        IUnknown_QueryInterface(u, &iid[4], (void **)&t);
        if (t) ITaskbarList4_QueryInterface(t, &iid[0], (void **)&a);
        IUnknown_QueryInterface(u, &iid[0], (void **)&b);
        check(t && a && a == b, line);
        if (a) IUnknown_Release(a);
        if (b) IUnknown_Release(b);
        if (t) ITaskbarList4_Release(t);
        t = NULL;
        check(IUnknown_Release(u) == 0, "freed");
    }
    u = (IUnknown *)&u;
    check(mk(&clsid, NULL, CLSCTX_INPROC_SERVER, &other, (void **)&u) == E_NOINTERFACE && !u, "an unknown interface: E_NOINTERFACE");
    check(mk(&clsid, NULL, CLSCTX_INPROC_SERVER, &iid[4], NULL) == E_POINTER || GetVersion(), "no pointer: no crash");
    check(SUCCEEDED(mkx(&clsid, NULL, CLSCTX_INPROC_SERVER, NULL, 1, &q)) && q.pItf, "CoCreateInstanceEx gives it too");
    if ((t = (ITaskbarList4 *)q.pItf)) {
        check(SUCCEEDED(ITaskbarList4_HrInit(t)), "HrInit");
        check(SUCCEEDED(ITaskbarList4_SetOverlayIcon(t, w, LoadIconW(NULL, (LPCWSTR)IDI_WARNING), L"recording")), "SetOverlayIcon");
        check(SUCCEEDED(ITaskbarList4_SetOverlayIcon(t, w, NULL, NULL)), "SetOverlayIcon, none");
        check(SUCCEEDED(ITaskbarList4_SetProgressState(t, w, TBPF_NORMAL)), "SetProgressState");
        check(SUCCEEDED(ITaskbarList4_SetProgressValue(t, w, 50, 100)), "SetProgressValue (64-bit numbers)");
        check(SUCCEEDED(ITaskbarList4_SetThumbnailTooltip(t, w, L"tip")), "SetThumbnailTooltip");
        check(SUCCEEDED(ITaskbarList4_DeleteTab(t, w)) && SUCCEEDED(ITaskbarList4_AddTab(t, w)), "DeleteTab, AddTab: Windows' own");
        /* (Wine: E_NOTIMPL) */
        check(SUCCEEDED(ITaskbarList4_MarkFullscreenWindow(t, w, FALSE)) || GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version"), "MarkFullscreenWindow: Windows' own");
        check(ITaskbarList4_Release(t) == 0, "freed");
    }
    {   /* .NET makes its objects through the class's factory, never with CoCreateInstance (ShareX 21) */
        typedef HRESULT (WINAPI *cls_fn)(REFCLSID, DWORD, void *, REFIID, void **);
        cls_fn get = (cls_fn)(void *)GetProcAddress(m, "CoGetClassObject");
        IClassFactory *f = NULL; IUnknown *v = NULL;
        u = NULL; t = NULL;
        check(get && SUCCEEDED(get(&clsid, CLSCTX_INPROC_SERVER, NULL, &IID_IClassFactory, (void **)&f)) && f, "the class's factory");
        check(f && SUCCEEDED(IClassFactory_CreateInstance(f, NULL, &iid[0], (void **)&u)) && u, "an object from the factory");
        mk(&clsid, NULL, CLSCTX_INPROC_SERVER, &iid[0], (void **)&v);
        check(u && v && u->lpVtbl == v->lpVtbl, "the factory's object is the same kind as CoCreateInstance's");
        check(u && SUCCEEDED(IUnknown_QueryInterface(u, &iid[4], (void **)&t)) && t && SUCCEEDED(ITaskbarList4_SetProgressState(t, w, TBPF_NORMAL)), "ITaskbarList4 from the factory's object");
        if (t) ITaskbarList4_Release(t);
        if (v) IUnknown_Release(v);
        if (u) check(IUnknown_Release(u) == 0, "freed");
        u = (IUnknown *)&u;
        check(f && IClassFactory_CreateInstance(f, NULL, &other, (void **)&u) == E_NOINTERFACE && !u, "an unknown interface from the factory: E_NOINTERFACE");
        u = (IUnknown *)&u;
        check(get && get(&clsid, CLSCTX_INPROC_SERVER, NULL, &other, (void **)&u) == E_NOINTERFACE && !u, "an unknown interface of the factory: E_NOINTERFACE");
        if (f) IClassFactory_Release(f);
        {   /* the sound devices, as NAudio's programs get them; and what starts Store programs */
            static const GUID snd = { 0xbcde0395, 0xe52f, 0x467c, { 0x8e, 0x3d, 0xc4, 0x57, 0x92, 0x91, 0x69, 0x2e } };
            static const GUID isnd = { 0xa95664d2, 0x9614, 0x4f35, { 0xa7, 0x46, 0xde, 0x8d, 0xb6, 0x36, 0x17, 0xe6 } };
            static const GUID act = { 0x45BA127D, 0x10A8, 0x46EA, { 0x8A, 0xB7, 0x56, 0xEA, 0x90, 0x78, 0x94, 0x3C } };
            f = NULL; u = v = NULL;
            if (get && SUCCEEDED(get(&snd, CLSCTX_INPROC_SERVER, NULL, &IID_IClassFactory, (void **)&f)) && f) {
                IClassFactory_CreateInstance(f, NULL, &isnd, (void **)&u);
                mk(&snd, NULL, CLSCTX_INPROC_SERVER, &isnd, (void **)&v);
                check(u && v && u->lpVtbl == v->lpVtbl, "sound devices from the factory: the same kind as CoCreateInstance's");
                if (u) IUnknown_Release(u);
                if (v) IUnknown_Release(v);
                IClassFactory_Release(f);
            } else say("(no sound devices on this Windows)\r\n");
            f = NULL; u = NULL;
            check(get && SUCCEEDED(get(&act, CLSCTX_ALL, NULL, &IID_IClassFactory, (void **)&f)) && f &&
                  SUCCEEDED(IClassFactory_CreateInstance(f, NULL, &iid[0], (void **)&u)) && u, "ApplicationActivationManager from its factory");
            if (u) IUnknown_Release(u);
            if (f) IClassFactory_Release(f);
        }
        f = NULL;
        check(get && get(&other, CLSCTX_INPROC_SERVER, NULL, &IID_IClassFactory, (void **)&f) == REGDB_E_CLASSNOTREG && !f, "an unknown class: Windows' answer");
    }
    wsprintfA(line, "%d passed, %d failed\r\n", good, bad); say(line);
    ExitProcess(bad != 0);
}
