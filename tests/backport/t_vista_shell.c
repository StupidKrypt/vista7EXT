/* shell32: SHGetItemFromDataObject, SHGetItemFromObject, StgMakeUniqueName (Windows 7). VXBP_SHELL32: the
 * shell32.dll to ask instead (a Windows 7 one in Wine). */
#define COBJMACROS
#include "bp.h"
#include <objbase.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <shellapi.h>
#define sh L"shell32.dll"

/* ---- a storage that has every name up to the given try, and writes down what it is asked ---- */
static int g_full, g_tries, g_commits;
static WCHAR g_last[300], g_names[8][60];
static DWORD g_mode;
static HRESULT WINAPI no(void) { return E_NOTIMPL; }
static ULONG WINAPI ref(void *s) { return 1; }
static HRESULT WINAPI qi_same(void *s, REFIID r, void **p) { *p = s; return S_OK; }
static void *g_vt[24], *g_made[1] = { g_vt };
static HRESULT WINAPI create(void *s, const WCHAR *n, DWORD mode, DWORD a, DWORD b, void **o)
{
    if (g_tries < 8) vx_wcscpyn(g_names[g_tries], n, 60);
    g_mode = mode;
    if (g_tries++ < g_full) return STG_E_FILEALREADYEXISTS;
    *o = g_made;
    return S_OK;
}
static HRESULT WINAPI commit(void *s, DWORD f) { g_commits++; return S_OK; }

static void t_unique(HRESULT (WINAPI *f)(void *, PCWSTR, DWORD, REFIID, void **))
{
    static const WCHAR *const t[][3] = { { L"name.txt", L"name (2).txt", L"name (3).txt" }, { L"name", L"name (2)", L"name (3)" }, { L"name (3).txt", L"name (2).txt", L"name (3).txt" }, { L"a.b.c", L"a.b (2).c", L"a.b (3).c" },
        { L"a (12)", L"a (2)", L"a (3)" }, { L"n (190).t", L"n (2).t", L"n (3).t" }, { L"a (x).t", L"a (x) (2).t", L"a (x) (3).t" }, { L"a(3).t", L"a(2).t", L"a(3).t" }, { L"a.t (4)", L"a.t (2)", L"a.t (3)" }, { L".ext", L" (2).ext", L" (3).ext" }, { L"a (3) b (4).t", L"a (2) b (4).t", L"a (3) b (4).t" }, { L"", L" (2)", L" (3)" } };
    static void *vt[24], *st[1] = { vt };
    unsigned i, k;
    void *o;
    for (i = 0; i < 24; i++) vt[i] = g_vt[i] = no;
    vt[1] = vt[2] = g_vt[1] = g_vt[2] = ref; g_vt[0] = qi_same; vt[3] = vt[5] = create; vt[9] = commit;     /* CreateStream, CreateStorage, Commit */
    for (i = 0; i < sizeof(t) / sizeof(*t); i++) {
        g_full = 2; g_tries = g_commits = 0; o = NULL;
        EQ(f(st, t[i][0], STGM_READWRITE | STGM_SHARE_EXCLUSIVE, i & 1 ? &IID_IStorage : &IID_IStream, &o), S_OK); OK(o == g_made); EQ(g_tries, 3); EQ(g_mode, STGM_READWRITE | STGM_SHARE_EXCLUSIVE); EQ(g_commits, 1);
        for (k = 0; k < 3; k++) { if (vx_wcscmp(g_names[k], t[i][k])) INFO(L"  '%s', not '%s'\r\n", g_names[k], t[i][k]); OK(!vx_wcscmp(g_names[k], t[i][k])); }
    }
    g_full = 100000; g_tries = 0; EQ((DWORD)f(st, L"n", 2, &IID_IStream, &o), (DWORD)STG_E_FILEALREADYEXISTS); EQ(g_tries, 999);
    g_full = g_tries = 0; EQ((DWORD)f(st, L"n", 2, &IID_IUnknown, &o), (DWORD)E_INVALIDARG); EQ(g_tries, 0);
}

/* ---- a data object with what it is given ---- */
static HGLOBAL g_ids, g_drop, g_url;
static HRESULT WINAPI get_data(void *s, FORMATETC *f, STGMEDIUM *m)
{
    HGLOBAL h = f->cfFormat == CF_HDROP ? g_drop : f->cfFormat == RegisterClipboardFormatW(L"Shell IDList Array") ? g_ids : f->cfFormat == RegisterClipboardFormatW(L"UniformResourceLocatorW") ? g_url : NULL;
    void *p;
    if (!h || !(f->tymed & TYMED_HGLOBAL)) return DV_E_FORMATETC;
    m->tymed = TYMED_HGLOBAL; m->pUnkForRelease = NULL;
    p = GlobalAlloc(GPTR, GlobalSize(h));
    vx_memcpy(p, h, GlobalSize(h));
    m->hGlobal = p;
    return S_OK;
}
static HRESULT WINAPI query(void *s, FORMATETC *f)
{
    STGMEDIUM m;
    HRESULT hr = get_data(s, f, &m);
    if (hr == S_OK) GlobalFree(m.hGlobal);
    return hr;
}
static HRESULT WINAPI qi_data(void *s, REFIID r, void **p)
{
    if (IsEqualGUID(r, &IID_IUnknown) || IsEqualGUID(r, &IID_IDataObject)) { *p = s; return S_OK; }
    *p = NULL;
    return E_NOINTERFACE;
}
static HGLOBAL drop(const WCHAR *a, const WCHAR *b)
{
    DROPFILES *d = GlobalAlloc(GPTR, sizeof(*d) + (vx_wcslen(a) + vx_wcslen(b) + 3) * 2);
    WCHAR *p = (WCHAR *)(d + 1);
    d->pFiles = sizeof(*d); d->fWide = TRUE;
    vx_wcscpyn(p, a, MAX_PATH); p += vx_wcslen(a) + 1;
    vx_wcscpyn(p, b, MAX_PATH);
    return d;
}
static HGLOBAL ids(PIDLIST_ABSOLUTE a, PIDLIST_ABSOLUTE b)
{
    UINT na = ILGetSize(a), nb = b ? ILGetSize(b) : 0;
    UINT *p = GlobalAlloc(GPTR, 4 * sizeof(UINT) + 2 + na + nb);
    p[0] = b ? 2 : 1; p[1] = 4 * sizeof(UINT); p[2] = p[1] + 2; p[3] = p[2] + na;       /* the folder: the desktop, an empty list */
    vx_memcpy((BYTE *)p + p[2], a, na);
    if (b) vx_memcpy((BYTE *)p + p[3], b, nb);
    return p;
}
static BOOL is(IShellItem *i, const WCHAR *path)
{
    WCHAR *s = NULL;
    BOOL ok;
    if (!i) return FALSE;
    ok = SUCCEEDED(IShellItem_GetDisplayName(i, SIGDN_DESKTOPABSOLUTEPARSING, &s)) && !vx_wcsicmp(s, path);
    if (!ok) INFO(L"  '%s', not '%s'\r\n", s ? s : L"", path);
    CoTaskMemFree(s);
    IShellItem_Release(i);
    return ok;
}

void t_shell(void)
{
    HRESULT (WINAPI *from_data)(void *, DWORD, REFIID, void **), (WINAPI *from_obj)(void *, REFIID, void **);
    HRESULT (WINAPI *unique)(void *, PCWSTR, DWORD, REFIID, void **);
    static void *vt[24], *d[1] = { vt };
    WCHAR other[MAX_PATH], win[MAX_PATH], sys[MAX_PATH], lnk[MAX_PATH];
    HMODULE m;
    IShellItem *i;
    IShellFolder *desk;
    IShellLinkW *l;
    IPersistFile *pf;
    PIDLIST_ABSOLUTE a, b;
    HRESULT hr;
    unsigned k;
    if (GetEnvironmentVariableW(L"VXBP_SHELL32", other, MAX_PATH) && (m = LoadLibraryW(other))) {
        from_data = (void *)GetProcAddress(m, "SHGetItemFromDataObject"); from_obj = (void *)GetProcAddress(m, "SHGetItemFromObject"); unique = (void *)GetProcAddress(m, "StgMakeUniqueName");
    } else {
        from_data = (void *)bp_get(sh, "SHGetItemFromDataObject"); from_obj = (void *)bp_get(sh, "SHGetItemFromObject"); unique = (void *)bp_get(sh, "StgMakeUniqueName");
        if (bp_wine && !(bp_vx && bp_vista_only())) return;
    }
    if (unique) t_unique(unique);
    if (!from_data || !from_obj) return;
    CoInitialize(NULL);
    GetWindowsDirectoryW(win, MAX_PATH); GetSystemDirectoryW(sys, MAX_PATH);
    if (sizeof(void *) == 4) vx_wcscpyn(sys, win, MAX_PATH);            /* (never mind which of the two it is) */
    for (k = 0; k < 24; k++) vt[k] = no;
    vt[0] = qi_data; vt[1] = vt[2] = ref; vt[3] = get_data; vt[5] = query;
    /* nothing in it */
    i = (void *)1; OK(FAILED(from_data(d, 0, &IID_IShellItem, (void **)&i))); OK(!i);
    /* files */
    g_drop = drop(win, L"");
    EQ(from_data(d, 0, &IID_IShellItem, (void **)&i), S_OK); OK(is(i, win));
    EQ(from_data(d, 8, &IID_IShellItem, (void **)&i), S_OK); OK(is(i, win));
    i = NULL; OK(FAILED(from_data(d, 2, &IID_IShellItem, (void **)&i))); OK(!i);
    i = NULL; OK(FAILED(from_data(d, 0, &IID_IStream, (void **)&i))); OK(!i);
    g_drop = drop(win, sys);
    EQ(from_data(d, 0, &IID_IShellItem, (void **)&i), S_OK); OK(is(i, win));
    hr = from_data(d, 8, &IID_IShellItem, (void **)&i); INFO(L"  two files, only if one: %x\r\n", hr); if (bp_vx && bp_vista_only()) OK(FAILED(hr));       /* (Learn; 7 and 8.1 give the first) */
    /* items; they come before files */
    a = ILCreateFromPathW(sys); b = ILCreateFromPathW(win);
    g_ids = ids(a, NULL); EQ(from_data(d, 8, &IID_IShellItem, (void **)&i), S_OK); OK(is(i, sys)); EQ(from_data(d, 2, &IID_IShellItem, (void **)&i), S_OK); OK(is(i, sys));
    g_ids = ids(b, a); EQ(from_data(d, 0, &IID_IShellItem, (void **)&i), S_OK); OK(is(i, win)); OK(FAILED(from_data(d, 8 | 2 | 4, &IID_IShellItem, (void **)&i)));
    /* a shortcut to the Windows folder */
    GetLongPathNameW(bp_tmp, lnk, MAX_PATH); vx_wcscatn(lnk, L"vx.lnk", MAX_PATH);
    if (SUCCEEDED(CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void **)&l))) {
        IShellLinkW_SetPath(l, win); IShellLinkW_QueryInterface(l, &IID_IPersistFile, (void **)&pf); EQ(IPersistFile_Save(pf, lnk, TRUE), S_OK); IPersistFile_Release(pf); IShellLinkW_Release(l);
        g_ids = NULL; g_drop = drop(lnk, L"");
        EQ(from_data(d, 0, &IID_IShellItem, (void **)&i), S_OK); OK(is(i, lnk));
        hr = from_data(d, 1, &IID_IShellItem, (void **)&i);
        if (bp_wine && hr) INFO(L"  Wine does not follow the shortcut: %x\r\n", hr); else { EQ(hr, S_OK); OK(is(i, win)); }
        DeleteFileW(lnk);
    }
    g_ids = NULL; g_drop = drop(win, L"");
    EQ(from_data(d, 1, &IID_IShellItem, (void **)&i), S_OK); OK(is(i, win));      /* no shortcut: itself */
    /* an address (7 to 8.1 make an item only of one the browser knows) */
    if (!bp_wine && bp_vx && bp_vista_only()) {
        g_drop = NULL; g_url = GlobalAlloc(GPTR, 60); vx_wcscpyn(g_url, L"http://vx.test/", 30);
        EQ(from_data(d, 0, &IID_IShellItem, (void **)&i), S_OK); OK(is(i, L"http://vx.test/")); OK(FAILED(from_data(d, 4, &IID_IShellItem, (void **)&i)));
    }
    /* from an object: an item, a folder, something else */
    EQ(SHCreateItemFromIDList(b, &IID_IShellItem, (void **)&i), S_OK);
    { IShellItem *j = NULL; EQ(from_obj(i, &IID_IShellItem, (void **)&j), S_OK); OK(is(j, win)); IShellItem_Release(i); }
    if (SUCCEEDED(SHGetDesktopFolder(&desk))) {
        IShellFolder *f = NULL;
        if (SUCCEEDED(IShellFolder_BindToObject(desk, b, NULL, &IID_IShellFolder, (void **)&f))) { i = NULL; EQ(from_obj(f, &IID_IShellItem, (void **)&i), S_OK); OK(is(i, win)); IShellFolder_Release(f); }
        IShellFolder_Release(desk);
    }
    g_drop = NULL; i = (void *)1; OK(FAILED(from_obj(d, &IID_IShellItem, (void **)&i))); OK(!i);
    CoUninitialize();
}
