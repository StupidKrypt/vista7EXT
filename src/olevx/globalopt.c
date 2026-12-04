/* globalopt.c - COM's exception handling setting, on Vista.
 *
 * A program can tell COM not to swallow crashes inside its calls:
 * CoCreateInstance(CLSID_GlobalOptions), then
 * IGlobalOptions::Set(COMGLB_EXCEPTION_HANDLING, ...). Microsoft Learn
 * (IGlobalOptions) lists that for Vista, but Vista SP2 refuses it with E_FAIL,
 * and every other property too (tried with a program of our own, with and
 * without VistaExt). Google's updater, which installs Chrome, insists on it and
 * stops itself.
 * Here it is accepted and remembered. Nothing else changes: COM goes on
 * handling such exceptions, as it does for every other program on Vista. The
 * other properties keep Windows' answer.
 *
 * All these objects of a process share ole32's one function table; its entries
 * are pointed here when the program makes its first one. */
#include "../common/vx.h"

#if VX_OS < 601
#include <objbase.h>
#include "olevx_int.h"

#define EXCEPTION_HANDLING 1                  /* COMGLB_EXCEPTION_HANDLING */
#define MOST 2                                /* COMGLB_EXCEPTION_DONOT_HANDLE_ANY */

typedef HRESULT (STDMETHODCALLTYPE *opt_set_fn)(void *, int, ULONG_PTR);
typedef HRESULT (STDMETHODCALLTYPE *opt_query_fn)(void *, int, ULONG_PTR *);
static opt_set_fn volatile g_set;
static opt_query_fn volatile g_query;
static volatile LONG g_value;                 /* 0: COMGLB_EXCEPTION_HANDLE, the default */

static HRESULT STDMETHODCALLTYPE opt_set(void *o, int prop, ULONG_PTR v)
{
    HRESULT hr = g_set(o, prop, v);
    if (hr != E_FAIL || prop != EXCEPTION_HANDLING || v > MOST) return hr;
    vx_trace("COM's exception handling setting accepted, not used");
    InterlockedExchange(&g_value, (LONG)v);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE opt_query(void *o, int prop, ULONG_PTR *v)
{
    HRESULT hr = g_query(o, prop, v);
    if (hr != E_FAIL || prop != EXCEPTION_HANDLING || !v) return hr;
    *v = (ULONG_PTR)g_value;
    return S_OK;
}

void vx_options_made(REFCLSID clsid, IUnknown *obj)
{
    static const GUID cls = { 0x0000034B, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };        /* CLSID_GlobalOptions */
    static const GUID itf = { 0x0000015B, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };        /* IID_IGlobalOptions */
    static volatile LONG once;
    void *const *vt;
    void *o;
    if (g_set || !IsEqualCLSID(clsid, &cls) || InterlockedExchange(&once, 1)) return;
    if (FAILED(obj->lpVtbl->QueryInterface(obj, &itf, &o))) return;
    vt = *(void *const **)o;                  /* QueryInterface, AddRef, Release, Set, Query (objidl.h) */
    if (vx_point(&vt[4], (void *)opt_query, (void *volatile *)&g_query))
        vx_point(&vt[3], (void *)opt_set, (void *volatile *)&g_set);
    ((IUnknown *)o)->lpVtbl->Release(o);
}
#endif
