/* activate.c - ApplicationActivationManager (Windows 8) for the packages that msifix installed: setups start the program they
 * have just installed by its package's name. Any other name: on 8 and 8.1 Windows' own answers, before "there is no such
 * program". A setup runs with administrator rights and its program should not: Explorer starts it, as the person who is
 * signed in (then there is no process number to give, and arguments cannot be passed: E_NOTIMPL). */
#include "../common/vx.h"
#include "../common/packapp.h"
#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>
#include "activate.h"

#define NO_SUCH_APP ((HRESULT)0x80270254)       /* E_APPLICATION_NOT_REGISTERED */
static const CLSID clsid_manager = { 0x45BA127D, 0x10A8, 0x46EA, { 0x8A, 0xB7, 0x56, 0xEA, 0x90, 0x78, 0x94, 0x3C } };
static const GUID iid_manager = { 0x2E941141, 0x7F97, 0x4756, { 0xBA, 0x1D, 0x9D, 0xEC, 0xDE, 0x89, 0x4A, 0x3D } };

typedef struct { const void *const *vt; LONG refs; void *own; } manager;
typedef HRESULT (STDMETHODCALLTYPE *app_fn)(void *, LPCWSTR, LPCWSTR, int, DWORD *);
typedef HRESULT (STDMETHODCALLTYPE *file_fn)(void *, LPCWSTR, void *, LPCWSTR, DWORD *);
typedef HRESULT (STDMETHODCALLTYPE *link_fn)(void *, LPCWSTR, void *, DWORD *);

static HRESULT STDMETHODCALLTYPE a_query(manager *m, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = IsEqualIID(iid, &IID_IUnknown) || IsEqualIID(iid, &iid_manager) ? m : NULL;
    if (!*out) return E_NOINTERFACE;
    InterlockedIncrement(&m->refs);
    return S_OK;
}
static ULONG STDMETHODCALLTYPE a_add(manager *m) { return (ULONG)InterlockedIncrement(&m->refs); }
static ULONG STDMETHODCALLTYPE a_release(manager *m)
{
    LONG n = InterlockedDecrement(&m->refs);
    if (!n) { if (m->own) ((IUnknown *)m->own)->lpVtbl->Release(m->own); HeapFree(GetProcessHeap(), 0, m); }
    return (ULONG)n;
}
static HRESULT STDMETHODCALLTYPE a_app(manager *m, LPCWSTR id, LPCWSTR args, int options, DWORD *pid)
{
    WCHAR exe[MAX_PATH], line[MAX_PATH + 4], explorer[MAX_PATH];
    SHELLEXECUTEINFOW i;
    UINT n;
    if (pid) *pid = 0;
    if (!id || !pid) return E_INVALIDARG;
    if (!package_app(id, exe)) return m->own ? ((app_fn)(*(void ***)m->own)[3])(m->own, id, args, options, pid) : NO_SUCH_APP;
    vx_memset(&i, 0, sizeof(i));
    i.cbSize = sizeof(i); i.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI; i.nShow = SW_SHOWNORMAL;
    i.lpFile = exe; i.lpParameters = args;
    if (IsUserAnAdmin()) {
        if (args && args[0]) return E_NOTIMPL;
        n = GetWindowsDirectoryW(explorer, MAX_PATH - 14);
        if (!n || n >= MAX_PATH - 14) return E_FAIL;
        vx_wcscatn(explorer, L"\\explorer.exe", MAX_PATH);
        wsprintfW(line, L"\"%s\"", exe);
        i.lpFile = explorer; i.lpParameters = line;
        i.fMask &= ~(ULONG)SEE_MASK_NOCLOSEPROCESS;
    }
    if (!ShellExecuteExW(&i)) return HRESULT_FROM_WIN32(GetLastError());
    if (i.hProcess) { *pid = GetProcessId(i.hProcess); CloseHandle(i.hProcess); }
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE a_file(manager *m, LPCWSTR id, void *items, LPCWSTR verb, DWORD *pid) { if (pid) *pid = 0; return m->own ? ((file_fn)(*(void ***)m->own)[4])(m->own, id, items, verb, pid) : E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE a_link(manager *m, LPCWSTR id, void *items, DWORD *pid) { if (pid) *pid = 0; return m->own ? ((link_fn)(*(void ***)m->own)[5])(m->own, id, items, pid) : E_NOTIMPL; }
static const void *const vt_manager[] = { (void *)a_query, (void *)a_add, (void *)a_release, (void *)a_app, (void *)a_file, (void *)a_link };

BOOL activation_class(REFCLSID clsid) { return IsEqualCLSID(clsid, &clsid_manager); }
BOOL activation_made(REFCLSID clsid, IUnknown *outer, DWORD ctx, REFIID iid, void **out, HRESULT *hr)
{
    manager *m;
    if (!clsid || !IsEqualCLSID(clsid, &clsid_manager) || outer || !out || !iid) return FALSE;
    *out = NULL;
    if (!(m = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*m)))) { *hr = E_OUTOFMEMORY; return TRUE; }
    m->vt = vt_manager; m->refs = 1;
#if VX_OS >= 602
    if (FAILED(CoCreateInstance(clsid, NULL, ctx, &iid_manager, &m->own))) m->own = NULL;
#endif
    *hr = a_query(m, iid, out);
    a_release(m);
    return TRUE;
}
