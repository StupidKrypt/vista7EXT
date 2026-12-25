/* items.c - shell32: Windows 7's SHGetItemFromDataObject, SHGetItemFromObject and StgMakeUniqueName, for
 * Vista, which has shell items and what they are made of, but not these ways to them
 * (Microsoft Learn, shobjidl_core.h, shlobj_core.h). */
#define COBJMACROS
#include "../common/vx.h"
#include <objbase.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <shellapi.h>

#if VX_OS < 601
enum { TRAVERSE_LINK = 1, NO_HDROP = 2, NO_URL = 4, ONLY_IF_ONE = 8 };

static HRESULT data(IDataObject *d, UINT format, STGMEDIUM *m)
{
    FORMATETC f = { (CLIPFORMAT)format, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    HRESULT hr;
    vx_memset(m, 0, sizeof(*m));
    hr = IDataObject_GetData(d, &f, m);
    if (SUCCEEDED(hr) && (m->tymed != TYMED_HGLOBAL || !m->hGlobal)) { ReleaseStgMedium(m); hr = DV_E_TYMED; }
    return hr;
}

/* the first of the items, as the shell passes them; *n: how many there are */
static HRESULT from_ids(IDataObject *d, UINT *n, IShellItem **item)
{
    STGMEDIUM m;
    const CIDA *a;
    PIDLIST_ABSOLUTE id = NULL;
    SIZE_T size;
    HRESULT hr = data(d, RegisterClipboardFormatW(L"Shell IDList Array"), &m);
    if (FAILED(hr)) return hr;
    size = GlobalSize(m.hGlobal);
    a = GlobalLock(m.hGlobal);
    hr = E_INVALIDARG;
    if (a && size >= sizeof(UINT) * 3 && (*n = a->cidl) && a->aoffset[0] < size - 1 && a->aoffset[1] < size - 1)
        hr = (id = ILCombine((PCIDLIST_ABSOLUTE)((const BYTE *)a + a->aoffset[0]), (PCUIDLIST_RELATIVE)((const BYTE *)a + a->aoffset[1]))) ? S_OK : E_OUTOFMEMORY;
    if (a) GlobalUnlock(m.hGlobal);
    ReleaseStgMedium(&m);
    if (id) {
        hr = SHCreateItemFromIDList(id, &IID_IShellItem, (void **)item);
        CoTaskMemFree(id);
    }
    return hr;
}

static HRESULT from_files(IDataObject *d, UINT *n, IShellItem **item)
{
    STGMEDIUM m;
    WCHAR *path;
    UINT len;
    HRESULT hr = data(d, CF_HDROP, &m);
    if (FAILED(hr)) return hr;
    *n = DragQueryFileW((HDROP)m.hGlobal, 0xFFFFFFFF, NULL, 0);
    len = *n ? DragQueryFileW((HDROP)m.hGlobal, 0, NULL, 0) + 1 : 1;
    hr = len > 1 ? E_OUTOFMEMORY : E_INVALIDARG;
    if (len > 1 && (path = CoTaskMemAlloc(len * sizeof(WCHAR)))) {
        DragQueryFileW((HDROP)m.hGlobal, 0, path, len);
        hr = SHCreateItemFromParsingName(path, NULL, &IID_IShellItem, (void **)item);
        CoTaskMemFree(path);
    }
    ReleaseStgMedium(&m);
    return hr;
}

static HRESULT from_url(IDataObject *d, IShellItem **item)
{
    STGMEDIUM m;
    WCHAR *url;
    const void *p;
    SIZE_T n;
    BOOL wide = TRUE;
    HRESULT hr = data(d, RegisterClipboardFormatW(L"UniformResourceLocatorW"), &m);
    if (FAILED(hr)) { wide = FALSE; hr = data(d, RegisterClipboardFormatW(L"UniformResourceLocator"), &m); }
    if (FAILED(hr)) return hr;
    n = GlobalSize(m.hGlobal);
    hr = E_OUTOFMEMORY;
    if ((p = GlobalLock(m.hGlobal))) {
        if ((url = CoTaskMemAlloc((n + 1) * sizeof(WCHAR)))) {
            vx_memset(url, 0, (n + 1) * sizeof(WCHAR));         /* (the text may lack its end) */
            if (wide) vx_memcpy(url, p, n & ~(SIZE_T)1); else MultiByteToWideChar(CP_ACP, 0, p, (int)n, url, (int)n);
            hr = SHCreateItemFromParsingName(url, NULL, &IID_IShellItem, (void **)item);
            CoTaskMemFree(url);
        }
        GlobalUnlock(m.hGlobal);
    }
    ReleaseStgMedium(&m);
    return hr;
}

/* a shortcut: what it points to instead */
static HRESULT follow(IShellItem **item)
{
    IShellLinkW *link;
    IShellItem *to = NULL;
    PIDLIST_ABSOLUTE id = NULL;
    SFGAOF is = 0;
    HRESULT hr;
    if (FAILED(IShellItem_GetAttributes(*item, SFGAO_LINK, &is)) || !(is & SFGAO_LINK)) return S_OK;
    if (FAILED(hr = IShellItem_BindToHandler(*item, NULL, &BHID_SFUIObject, &IID_IShellLinkW, (void **)&link))) return hr;
    hr = IShellLinkW_GetIDList(link, &id);
    IShellLinkW_Release(link);
    if (hr != S_OK || !id) return FAILED(hr) ? hr : E_FAIL;     /* (S_FALSE: it has none) */
    hr = SHCreateItemFromIDList(id, &IID_IShellItem, (void **)&to);
    CoTaskMemFree(id);
    if (SUCCEEDED(hr)) { IShellItem_Release(*item); *item = to; }
    return hr;
}

VX_EXPORT HRESULT WINAPI vx_SHGetItemFromDataObject(IDataObject *d, DWORD flags, REFIID riid, void **ppv)
{
    IShellItem *item = NULL;
    UINT n = 1;
    HRESULT hr;
    VX_TRACE("SHGetItemFromDataObject");
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    if (!d) return E_INVALIDARG;
    hr = from_ids(d, &n, &item);
    if (FAILED(hr) && !(flags & NO_HDROP)) hr = from_files(d, &n, &item);
    if (FAILED(hr) && !(flags & NO_URL)) { n = 1; hr = from_url(d, &item); }
    if (SUCCEEDED(hr) && (flags & ONLY_IF_ONE) && n != 1) hr = E_FAIL;
    if (SUCCEEDED(hr) && (flags & TRAVERSE_LINK)) hr = follow(&item);
    if (SUCCEEDED(hr)) hr = IShellItem_QueryInterface(item, riid, ppv);
    if (item) IShellItem_Release(item);
    return hr;
}

VX_EXPORT HRESULT WINAPI vx_SHGetItemFromObject(IUnknown *o, REFIID riid, void **ppv)
{
    IShellItem *item;
    PIDLIST_ABSOLUTE id = NULL;
    HRESULT hr;
    VX_TRACE("SHGetItemFromObject");
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    if (!o) return E_INVALIDARG;
    if (SUCCEEDED(IUnknown_QueryInterface(o, &IID_IShellItem, (void **)&item))) {
        hr = IShellItem_QueryInterface(item, riid, ppv);
        IShellItem_Release(item);
        return hr;
    }
    if (FAILED(hr = SHGetIDListFromObject(o, &id))) return hr;
    hr = SHCreateItemFromIDList(id, riid, ppv);
    CoTaskMemFree(id);
    return hr;
}

/* "name.ext", "name (2).ext" and so on up to 999, a number that is there already is counted up from 2:
 * the names Windows 7 tries, in its order */
VX_EXPORT HRESULT WINAPI vx_StgMakeUniqueName(IStorage *in, PCWSTR spec, DWORD mode, REFIID riid, void **ppv)
{
    const WCHAR *p, *head, *tail = NULL, *open = NULL;
    BOOL stream = riid && IsEqualGUID(riid, &IID_IStream);
    WCHAR name[MAX_PATH];
    IUnknown *made = NULL;
    HRESULT hr;
    int i;
    VX_TRACE("StgMakeUniqueName");
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    if (!in || !spec || !riid || (!stream && !IsEqualGUID(riid, &IID_IStorage)) || vx_wcslen(spec) >= MAX_PATH - 10) return E_INVALIDARG;
    for (p = spec; *p && !tail; p++) if (*p == '(') {
        for (head = p + 1; *head >= '0' && *head <= '9'; head++) ;
        if (head > p + 1 && *head == ')') { open = p; tail = head + 1; }
    }
    if (!tail) {
        for (tail = p = spec + vx_wcslen(spec); p > spec; ) if (*--p == '.') { tail = p; break; }
        head = tail;
    } else head = open;
    vx_wcscpyn(name, spec, MAX_PATH);
    for (i = 2; ; i++) {
        hr = stream ? IStorage_CreateStream(in, name, mode, 0, 0, (IStream **)&made) : IStorage_CreateStorage(in, name, mode, 0, 0, (IStorage **)&made);
        if (hr != STG_E_FILEALREADYEXISTS || i > 999) break;
        vx_wcscpyn(name, spec, (head - spec) + 1);
        wsprintfW(name + (head - spec), open ? L"(%d)" : L" (%d)", i);
        vx_wcscatn(name, tail, MAX_PATH);
    }
    if (FAILED(hr)) return hr;
    if (SUCCEEDED(hr = IStorage_Commit(in, STGC_DEFAULT))) hr = IUnknown_QueryInterface(made, riid, ppv);
    IUnknown_Release(made);
    return hr;
}
#endif
