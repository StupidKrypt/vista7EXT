/* vxprop.dll - VistaExt's page in a program's Properties, beside Windows' own
 * "Compatibility": whether VistaExt runs the program, the Windows version it
 * is told, and its other settings - the same as in VistaExt's window.
 *
 * A property sheet handler (Microsoft Learn, "How to Register and Implement a
 * Property Sheet Handler for a File Type"): Explorer loads it for .exe files and
 * shortcuts (registered by src/vxpatch/explorer.c while VistaExt is on), calls
 * IShellExtInit::Initialize with the file and IShellPropSheetExt::AddPages.
 * Windows offers no way to add to its own Compatibility page, so this is a page
 * of its own.
 *
 * It runs inside Explorer: it only reads the registry and starts VistaExt's
 * window to change anything ("vxcenter /job", as administrator, as the window
 * itself does: the settings are the PC's, for all users; from VistaExt's folder,
 * which the registration names). No VistaExt function
 * goes into Explorer, nothing here is pinned, and the DLL unloads once the
 * Properties window is closed.
 *
 * Its look: Windows' own controls in their current style, which a DLL in
 * another program must ask for itself (Microsoft Learn, "Using ComCtl32.dll
 * Version 6 in an Application That Uses Extensions, Plug-ins, or a DLL That Is
 * Brought into a Process": the manifest is resource 2, and the page gets it as
 * its activation context, PSP_USEFUSIONCONTEXT). */
#include "../common/vx.h"
#include "../common/change.h"
#include "../vxpatch/patchlib.h"                  /* (VXP_CHROMIUM_ARGS only: nothing of it is linked) */
#include <objbase.h>
#include <shlobj.h>
#include <shellapi.h>
#include <prsht.h>
#include <commctrl.h>
#include "resource.h"

/* {F8A888D0-2EAB-4191-83F4-40D4C8D4C1DE} (also in src/vxpatch/explorer.c) */
static const GUID CLSID_VxProp = { 0xf8a888d0, 0x2eab, 0x4191, { 0x83, 0xf4, 0x40, 0xd4, 0xc8, 0xd4, 0xc1, 0xde } };

static HINSTANCE g_inst;
static volatile LONG g_refs;            /* objects, locks and open pages: the DLL may unload at 0 */
static HANDLE g_actctx = INVALID_HANDLE_VALUE;

#define MEMORY VX_REG_ROOT L"\\Memory"
enum { OP_APPLY = 1, OP_UNDO = 2 };     /* vxcenter's (src/vxcenter/center_int.h) */

/* ---- the page ------------------------------------------------------------------ */
typedef struct {
    WCHAR path[MAX_PATH];               /* the program (a shortcut's target) */
    WCHAR custom[40];                   /* its own version given by number, if it has one */
    BOOL was_on;                        /* VistaExt ran it when the page opened */
    DWORD shims;                        /* preserved per-app shim flags */
    BOOL loading;                       /* suppress PropSheet_Changed during load() */
    WCHAR was[600];                     /* its settings then */
} page;

static BOOL ends_with_i(const WCHAR *s, const WCHAR *end)
{
    SIZE_T a = vx_wcslen(s), b = vx_wcslen(end);
    return a >= b && !vx_wcsicmp(s + a - b, end);
}

/* VistaExt runs it: registered, and not only watched (a setup that runs by itself) */
static BOOL runs_it(const WCHAR *path)
{
    WCHAR kind[16];
    DWORD type = 0, cb = sizeof(kind) - sizeof(WCHAR);
    HKEY k;
    BOOL r;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, MEMORY, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) return FALSE;
    vx_memset(kind, 0, sizeof(kind));
    r = !RegQueryValueExW(k, path, NULL, &type, (BYTE *)kind, &cb) && type == REG_SZ && vx_wcsicmp(kind, L"watch");
    RegCloseKey(k);
    return r;
}

static void show_state(HWND d, const page *p)
{
    BOOL on = IsDlgButtonChecked(d, IDC_ON) == BST_CHECKED, vx = vx_setting(L"Enabled", 1) != 0;
    static const int settings[] = { IDC_VERTEXT, IDC_VER, IDC_CHROMIUM, IDC_WV2, IDC_ARGTEXT, IDC_ARGS };
    unsigned i;
    EnableWindow(GetDlgItem(d, IDC_ON), vx);
    for (i = 0; i < sizeof(settings) / sizeof(settings[0]); i++) EnableWindow(GetDlgItem(d, settings[i]), vx && on);
    SetDlgItemTextW(d, IDC_STATUS,
        !vx ? L"VistaExt is turned off. Turn it on with its icon in the notification area to change this." :
        on != p->was_on ? L"Windows asks for administrator rights when you click OK or Apply: the settings are for all users "
                               L"of this PC." :
        on ? L"VistaExt runs this program. The settings are for all users of this PC." :
             L"This program runs on this Windows as it is.");
}

static void load(HWND d, page *p)
{
    WCHAR layer[600] = L"", global[64], first[120];
    vx_layer l;
    const vx_osver *g = NULL;
    vx_layer gl;
    HWND cb = GetDlgItem(d, IDC_VER);
    int i, sel = 0;
    p->loading = TRUE;
    if (!vx_lookup_layer(p->path, layer, 600)) layer[0] = 0;
    vx_parse_layer(layer, &l);
    vx_wcscpyn(p->was, layer, 600);
    p->was_on = runs_it(p->path) && !l.off;
    p->shims = l.shims;
    CheckDlgButton(d, IDC_ON, p->was_on ? BST_CHECKED : BST_UNCHECKED);
    /* 0: what all programs are told, 1: the real version, then each one */
    if (vx_global_version(global, 64)) { vx_parse_layer(global, &gl); g = gl.ver; }
#if VX_OS < 602
    if (g && g->major == 10 && g->build >= 22000 && !vx_wcsnicmp(l.args, VXP_CHROMIUM_ARGS, vx_wcslen(VXP_CHROMIUM_ARGS)))
        vx_wcscpyn(first, L"The same as all programs (Windows 10 for Chromium programs)", 120);      /* (common.c) */
    else
#endif
    if (g == &gl.custom) wsprintfW(first, L"The same as all programs (%u.%u.%u)", g->major, g->minor, g->build);
    else wsprintfW(first, L"The same as all programs (%s)", g && g->label ? g->label : L"this PC's own version");
    SendMessageW(cb, CB_RESETCONTENT, 0, 0);
    SendMessageW(cb, CB_ADDSTRING, 0, (LPARAM)first);
    SendMessageW(cb, CB_ADDSTRING, 0, (LPARAM)L"This PC's own version");
    for (i = 0; i < vx_osver_count; i++) SendMessageW(cb, CB_ADDSTRING, 0, (LPARAM)vx_osvers[i].label);
    p->custom[0] = 0;
    if (l.real) sel = 1;
    for (i = 0; i < vx_osver_count; i++) if (l.ver == &vx_osvers[i]) sel = i + 2;
    if (l.ver == &l.custom) {
        WCHAR t[80];
        vx_wcscpyn(p->custom, l.customtok, 40);
        wsprintfW(t, L"Its own: %u.%u.%u", l.custom.major, l.custom.minor, l.custom.build);
        SendMessageW(cb, CB_ADDSTRING, 0, (LPARAM)t);
        sel = vx_osver_count + 2;
    }
    SendMessageW(cb, CB_SETCURSEL, sel, 0);
    CheckDlgButton(d, IDC_WV2, l.webview2 ? BST_CHECKED : BST_UNCHECKED);
    {   /* the Chromium preset shows as its checkbox (src/vxcenter/window.c) */
        WCHAR *a = l.args;
        SIZE_T n = vx_wcslen(VXP_CHROMIUM_ARGS);
        SIZE_T g = vx_wcslen(VX_CHROMIUM_GPU_ARGS);
        BOOL chromium = FALSE;
        if (!vx_wcsnicmp(a, VXP_CHROMIUM_ARGS, n) && (a[n] == 0 || a[n] == ' ')) { chromium = TRUE; a += n; }
        else if (!vx_wcsnicmp(a, VX_CHROMIUM_GPU_ARGS, g) && (a[g] == 0 || a[g] == ' ')) { chromium = TRUE; a += g; }
        CheckDlgButton(d, IDC_CHROMIUM, chromium ? BST_CHECKED : BST_UNCHECKED);
        if (chromium) while (*a == ' ') a++;
        SetDlgItemTextW(d, IDC_ARGS, a);
    }
    show_state(d, p);
    p->loading = FALSE;
}

static void read_controls(HWND d, const page *p, WCHAR *layer, SIZE_T cch)
{
    WCHAR args[512], all[600], tok[40], csd[24];
    vx_osver cv;
    const vx_osver *v = NULL;
    int sel = (int)SendDlgItemMessageW(d, IDC_VER, CB_GETCURSEL, 0, 0);
    GetDlgItemTextW(d, IDC_ARGS, args, 512);
    all[0] = 0;
    if (IsDlgButtonChecked(d, IDC_CHROMIUM) == BST_CHECKED) {
        BOOL hw_gpu = (p->shims & VX_SHIM_GPU) != 0 || vx_setting(L"EnableGpu", 0) != 0;
        vx_wcscatn(all, hw_gpu ? VX_CHROMIUM_GPU_ARGS : VXP_CHROMIUM_ARGS, 600);
    }
    if (args[0]) { if (all[0]) vx_wcscatn(all, L" ", 600); vx_wcscatn(all, args, 600); }
    if (sel == 1) v = &vx_osver_real;
    else if (sel >= 2 && sel < vx_osver_count + 2) v = &vx_osvers[sel - 2];
    else if (sel == vx_osver_count + 2 && p->custom[0] && vx_parse_custom(p->custom, &cv, tok, 40, csd, 24)) v = &cv;
    vx_make_layer_ex(layer, cch, v, IsDlgButtonChecked(d, IDC_WV2) == BST_CHECKED, p->shims, all);
}

/* VistaExt's tools, in the folder its registration names (Explorer's own
 * folder is not theirs) */
static BOOL tool(const WCHAR *file, WCHAR *out)
{
    HKEY k;
    DWORD type = 0, cb = (MAX_PATH - 40) * sizeof(WCHAR);
    LONG r;
    out[0] = 0;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Classes\\CLSID\\{F8A888D0-2EAB-4191-83F4-40D4C8D4C1DE}", 0,
                      KEY_QUERY_VALUE | VX_REG_VIEW, &k)) return FALSE;
    r = RegQueryValueExW(k, L"Tools", NULL, &type, (BYTE *)out, &cb);
    RegCloseKey(k);
    if (r || type != REG_SZ || cb < 2 * sizeof(WCHAR)) { out[0] = 0; return FALSE; }
    out[cb / sizeof(WCHAR)] = 0;
    {
        SIZE_T len = vx_wcslen(out);
        if (!len) return FALSE;
        if (out[len - 1] != '\\') vx_wcscatn(out, L"\\", MAX_PATH);
    }
    vx_wcscatn(out, file, MAX_PATH);
    return GetFileAttributesW(out) != INVALID_FILE_ATTRIBUTES;
}

/* vxcenter as administrator (Windows asks); the page keeps painting meanwhile.
 * FALSE: the user said no, or it could not start. */
static BOOL run_as_admin(HWND owner, const WCHAR *args)
{
    SHELLEXECUTEINFOW se;
    WCHAR exe[MAX_PATH];
    MSG m;
    if (!tool(L"vxcenter.exe", exe)) return FALSE;
    vx_memset(&se, 0, sizeof(se));
    se.cbSize = sizeof(se);
    se.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI;
    se.hwnd = owner;
    se.lpVerb = L"runas";
    se.lpFile = exe;
    se.lpParameters = args;
    se.nShow = SW_HIDE;
    if (!ShellExecuteExW(&se) || !se.hProcess) return FALSE;
    EnableWindow(owner, FALSE);
    {
        BOOL quit = FALSE;
        while (!quit && MsgWaitForMultipleObjects(1, &se.hProcess, FALSE, 600000, QS_ALLINPUT) == WAIT_OBJECT_0 + 1)
            while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) {
                if (m.message == WM_QUIT) { PostQuitMessage((int)m.wParam); quit = TRUE; break; }
                TranslateMessage(&m);
                DispatchMessageW(&m);
            }
        if (quit) WaitForSingleObject(se.hProcess, 600000);
    }
    EnableWindow(owner, TRUE);
    CloseHandle(se.hProcess);
    return TRUE;
}

/* the same settings, however written ("DEFAULT" is "") */
static BOOL same_layer(const WCHAR *a, const WCHAR *b)
{
    WCHAR x[600], y[600];
    vx_layer la, lb;
    vx_parse_layer(a, &la);
    vx_parse_layer(b, &lb);
    vx_make_layer_ex(x, 600, la.real ? &vx_osver_real : la.ver, la.webview2, la.shims, la.args);
    vx_make_layer_ex(y, 600, lb.real ? &vx_osver_real : lb.ver, lb.webview2, lb.shims, lb.args);
    return !vx_wcsicmp(x, y);
}

/* OK or Apply: VistaExt's window does it, as administrator. FALSE: not done. */
static BOOL apply(HWND d, page *p)
{
    WCHAR layer[600], args[MAX_PATH + 700];
    BOOL on = IsDlgButtonChecked(d, IDC_ON) == BST_CHECKED, usual;
    read_controls(d, p, layer, 600);
    if (on == p->was_on && (!on || same_layer(layer, p->was))) return TRUE;      /* nothing changed */
    wsprintfW(args, L"/job 0 %d \"%s\" ", on ? OP_APPLY : OP_UNDO, p->path);
    /* only "on" was ticked: the settings VistaExt recommends (a Chromium program does
     * not start without its switches; what is recommended, vxcenter knows) */
    usual = on && !p->was_on && same_layer(layer, p->was);
    if (on) vx_wcscatn(args, usual ? LAYER_RECOMMENDED : layer, MAX_PATH + 700);
    if (!run_as_admin(GetParent(d), args)) {
        /* (the user said no to Windows' question, or VistaExt's window is missing) */
        SetDlgItemTextW(d, IDC_STATUS, L"Nothing was changed: that needs administrator rights. Click Apply to try again.");
        return FALSE;
    }
    load(d, p);
    /* what is saved now is what was asked for */
    if (on != p->was_on || (on && !usual && !same_layer(layer, p->was))) {
        SetDlgItemTextW(d, IDC_STATUS, on ? L"VistaExt could not set this program up. Its window says why: click VistaExt window."
                                          : L"VistaExt could not undo this. Its window says why: click VistaExt window.");
        return FALSE;
    }
    return TRUE;
}

static INT_PTR CALLBACK page_proc(HWND d, UINT msg, WPARAM wp, LPARAM lp)
{
    page *p = (page *)GetWindowLongPtrW(d, DWLP_USER);
    switch (msg) {
    case WM_INITDIALOG:
        p = (page *)((PROPSHEETPAGEW *)lp)->lParam;
        SetWindowLongPtrW(d, DWLP_USER, (LONG_PTR)p);
        load(d, p);
        return TRUE;
    case WM_COMMAND:
        if (p && p->loading) return FALSE;
        switch (LOWORD(wp)) {
        case IDC_WINDOW: {
            WCHAR exe[MAX_PATH], arg[MAX_PATH + 4];
            wsprintfW(arg, L"\"%s\"", p->path);
            if (tool(L"vxcenter.exe", exe)) ShellExecuteW(d, NULL, exe, arg, NULL, SW_SHOWNORMAL);
            return TRUE;
        }
        case IDC_ON: case IDC_CHROMIUM: case IDC_WV2:
            if (HIWORD(wp) == BN_CLICKED) { show_state(d, p); PropSheet_Changed(GetParent(d), d); }
            return TRUE;
        case IDC_VER:
            if (HIWORD(wp) == CBN_SELCHANGE) PropSheet_Changed(GetParent(d), d);
            return TRUE;
        case IDC_ARGS:
            if (HIWORD(wp) == EN_CHANGE) PropSheet_Changed(GetParent(d), d);
            return TRUE;
        }
        break;
    case WM_NOTIFY:
        if (((NMHDR *)lp)->code == PSN_APPLY) {
            SetWindowLongPtrW(d, DWLP_MSGRESULT, apply(d, p) ? PSNRET_NOERROR : PSNRET_INVALID_NOCHANGEPAGE);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

static UINT CALLBACK page_callback(HWND w, UINT msg, PROPSHEETPAGEW *psp)
{
    if (msg == PSPCB_RELEASE) {
        HeapFree(GetProcessHeap(), 0, (void *)psp->lParam);
        InterlockedDecrement(&g_refs);
    }
    return 1;
}

/* ---- the COM object ---------------------------------------------------------------- */
typedef struct {
    IShellExtInit init;
    IShellPropSheetExt sheet;
    LONG refs;
    WCHAR path[MAX_PATH];
} ext;

#define FROM_INIT(i)  ((ext *)(i))
#define FROM_SHEET(s) ((ext *)((BYTE *)(s) - offsetof(ext, sheet)))

static HRESULT query(ext *e, REFIID riid, void **out)
{
    if (IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &IID_IShellExtInit)) *out = &e->init;
    else if (IsEqualIID(riid, &IID_IShellPropSheetExt)) *out = &e->sheet;
    else { *out = NULL; return E_NOINTERFACE; }
    InterlockedIncrement(&e->refs);
    return S_OK;
}

static ULONG release(ext *e)
{
    LONG n = InterlockedDecrement(&e->refs);
    if (!n) { HeapFree(GetProcessHeap(), 0, e); InterlockedDecrement(&g_refs); }
    return (ULONG)n;
}

/* the program: an .exe, or the .exe a shortcut points at; never one of Windows' own */
static BOOL program_of(const WCHAR *file, WCHAR *out)
{
    WCHAR win[MAX_PATH];
    UINT n;
    out[0] = 0;
    if (ends_with_i(file, L".lnk")) {
        IShellLinkW *sl;
        IPersistFile *pf;
        WIN32_FIND_DATAW fd;
        if (FAILED(CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void **)&sl))) return FALSE;
        if (SUCCEEDED(sl->lpVtbl->QueryInterface(sl, &IID_IPersistFile, (void **)&pf))) {
            if (SUCCEEDED(pf->lpVtbl->Load(pf, file, STGM_READ)) && sl->lpVtbl->GetPath(sl, out, MAX_PATH, &fd, 0) != S_OK) out[0] = 0;
            pf->lpVtbl->Release(pf);
        }
        sl->lpVtbl->Release(sl);
    } else vx_wcscpyn(out, file, MAX_PATH);
    if (!out[0] || !ends_with_i(out, L".exe") || GetFileAttributesW(out) == INVALID_FILE_ATTRIBUTES) return FALSE;
    vx_real_path(out, out);
    n = GetWindowsDirectoryW(win, MAX_PATH);
    return !(n && n < MAX_PATH - 1 && !vx_wcsnicmp(out, win, n) && out[n] == '\\');
}

static HRESULT STDMETHODCALLTYPE init_qi(IShellExtInit *i, REFIID riid, void **out) { return query(FROM_INIT(i), riid, out); }
static ULONG STDMETHODCALLTYPE init_addref(IShellExtInit *i) { return (ULONG)InterlockedIncrement(&FROM_INIT(i)->refs); }
static ULONG STDMETHODCALLTYPE init_release(IShellExtInit *i) { return release(FROM_INIT(i)); }

/* one file only (Properties of several files show no such page) */
static HRESULT STDMETHODCALLTYPE init_initialize(IShellExtInit *i, PCIDLIST_ABSOLUTE folder, IDataObject *data, HKEY key)
{
    ext *e = FROM_INIT(i);
    FORMATETC fe = { CF_HDROP, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    STGMEDIUM sm;
    WCHAR file[MAX_PATH];
    BOOL ok = FALSE;
    if (!data || FAILED(data->lpVtbl->GetData(data, &fe, &sm))) return E_INVALIDARG;
    {
        HDROP drop = (HDROP)GlobalLock(sm.hGlobal);
        if (drop) {
            ok = DragQueryFileW(drop, 0xFFFFFFFF, NULL, 0) == 1 && DragQueryFileW(drop, 0, file, MAX_PATH) &&
                 program_of(file, e->path);
            GlobalUnlock(sm.hGlobal);
        }
    }
    ReleaseStgMedium(&sm);
    return ok ? S_OK : E_FAIL;
}

static HRESULT STDMETHODCALLTYPE sheet_qi(IShellPropSheetExt *s, REFIID riid, void **out) { return query(FROM_SHEET(s), riid, out); }
static ULONG STDMETHODCALLTYPE sheet_addref(IShellPropSheetExt *s) { return (ULONG)InterlockedIncrement(&FROM_SHEET(s)->refs); }
static ULONG STDMETHODCALLTYPE sheet_release(IShellPropSheetExt *s) { return release(FROM_SHEET(s)); }

static void ensure_actctx(void)
{
    static volatile LONG state; /* 0 = uninit, 1 = creating, 2 = ready */
    ACTCTXW ac;
    if (!g_inst || state == 2) return;
    if (InterlockedCompareExchange(&state, 1, 0) == 0) {
        vx_memset(&ac, 0, sizeof(ac));
        ac.cbSize = sizeof(ac);
        ac.dwFlags = ACTCTX_FLAG_HMODULE_VALID | ACTCTX_FLAG_RESOURCE_NAME_VALID;
        ac.hModule = g_inst;
        ac.lpResourceName = MAKEINTRESOURCEW(2);
        g_actctx = CreateActCtxW(&ac);
        InterlockedExchange(&state, 2);
    } else {
        while (state == 1) SwitchToThread();
    }
}

static HRESULT STDMETHODCALLTYPE sheet_add(IShellPropSheetExt *s, LPFNSVADDPROPSHEETPAGE add, LPARAM lp)
{
    ext *e = FROM_SHEET(s);
    PROPSHEETPAGEW psp;
    HPROPSHEETPAGE h;
    page *p;
    if (!e->path[0] || !(p = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(page)))) return E_FAIL;
    ensure_actctx();
    vx_wcscpyn(p->path, e->path, MAX_PATH);
    vx_memset(&psp, 0, sizeof(psp));
    psp.dwSize = sizeof(psp);
    psp.dwFlags = PSP_USECALLBACK | (g_actctx != INVALID_HANDLE_VALUE ? PSP_USEFUSIONCONTEXT : 0);
    psp.hInstance = g_inst;
    psp.pszTemplate = MAKEINTRESOURCEW(IDD_PAGE);
    psp.pfnDlgProc = page_proc;
    psp.pfnCallback = page_callback;
    psp.lParam = (LPARAM)p;
    psp.hActCtx = g_actctx;
    InterlockedIncrement(&g_refs);                      /* until PSPCB_RELEASE */
    if (!(h = CreatePropertySheetPageW(&psp))) { InterlockedDecrement(&g_refs); HeapFree(GetProcessHeap(), 0, p); return E_FAIL; }
    if (!add(h, lp)) { DestroyPropertySheetPage(h); return E_FAIL; }   /* (its callback frees p) */
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE sheet_replace(IShellPropSheetExt *s, UINT id, LPFNSVADDPROPSHEETPAGE fn, LPARAM lp) { return E_NOTIMPL; }

static IShellExtInitVtbl g_init_vt = { init_qi, init_addref, init_release, init_initialize };
static IShellPropSheetExtVtbl g_sheet_vt = { sheet_qi, sheet_addref, sheet_release, sheet_add, sheet_replace };

/* ---- the class factory -------------------------------------------------------------- */
static HRESULT STDMETHODCALLTYPE cf_qi(IClassFactory *f, REFIID riid, void **out)
{
    if (IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &IID_IClassFactory)) { *out = f; InterlockedIncrement(&g_refs); return S_OK; }
    *out = NULL;
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE cf_addref(IClassFactory *f) { return (ULONG)InterlockedIncrement(&g_refs); }
static ULONG STDMETHODCALLTYPE cf_release(IClassFactory *f) { return (ULONG)InterlockedDecrement(&g_refs); }

static HRESULT STDMETHODCALLTYPE cf_create(IClassFactory *f, IUnknown *outer, REFIID riid, void **out)
{
    ext *e;
    HRESULT hr;
    *out = NULL;
    if (outer) return CLASS_E_NOAGGREGATION;
    if (!(e = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(ext)))) return E_OUTOFMEMORY;
    e->init.lpVtbl = &g_init_vt;
    e->sheet.lpVtbl = &g_sheet_vt;
    e->refs = 1;
    InterlockedIncrement(&g_refs);
    hr = query(e, riid, out);
    release(e);
    return hr;
}

static HRESULT STDMETHODCALLTYPE cf_lock(IClassFactory *f, BOOL lock)
{
    if (lock) InterlockedIncrement(&g_refs); else InterlockedDecrement(&g_refs);
    return S_OK;
}

static IClassFactoryVtbl g_cf_vt = { cf_qi, cf_addref, cf_release, cf_create, cf_lock };
static IClassFactory g_cf = { &g_cf_vt };

HRESULT WINAPI DllGetClassObject(REFCLSID clsid, REFIID riid, void **out)
{
    *out = NULL;
    if (!IsEqualCLSID(clsid, &CLSID_VxProp)) return CLASS_E_CLASSNOTAVAILABLE;
    return cf_qi(&g_cf, riid, out);
}

HRESULT WINAPI DllCanUnloadNow(void) { return g_refs ? S_FALSE : S_OK; }

BOOL WINAPI DllMainCRTStartup(HINSTANCE h, DWORD reason, LPVOID reserved)
{
    if (reason == DLL_PROCESS_ATTACH) {
        g_inst = h;
        DisableThreadLibraryCalls(h);
    } else if (reason == DLL_PROCESS_DETACH && g_actctx && g_actctx != INVALID_HANDLE_VALUE && !reserved) {
        ReleaseActCtx(g_actctx);
        g_actctx = INVALID_HANDLE_VALUE;
    }
    return TRUE;
}
