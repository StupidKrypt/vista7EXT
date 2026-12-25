/* com8.c - COM's functions of Windows 8 for Vista and 7, in ole32 (olevx) and in
 * combase. Microsoft Learn: the page of each. */
#include "../common/vx.h"

#if VX_OS < 602
#include <objbase.h>

/* As CoWaitForMultipleHandles, but nothing is let in unless asked for (CWMO_DISPATCH_CALLS,
 * CWMO_DISPATCH_WINDOW_MESSAGES): that one always lets calls into a single-threaded apartment. */
VX_EXPORT HRESULT WINAPI vx_CoWaitForMultipleObjects(DWORD flags, DWORD timeout, ULONG n, const HANDLE *h, DWORD *index)
{
    DWORD r;
    VX_TRACE("CoWaitForMultipleObjects");
    if (!index || !h || !n || n > 56 || (flags & ~3u)) return E_INVALIDARG;
    if (flags) return CoWaitForMultipleHandles(0, timeout, n, (HANDLE *)h, index);
    *index = 0;
    r = WaitForMultipleObjectsEx(n, h, FALSE, timeout, FALSE);
    if (r == WAIT_TIMEOUT) return RPC_S_CALLPENDING;
    if (r == WAIT_FAILED) return HRESULT_FROM_WIN32(GetLastError());
    *index = r;
    return S_OK;
}

/* "from within an app container": there are none, every class can be made */
VX_EXPORT HRESULT WINAPI vx_CoCreateInstanceFromApp(REFCLSID clsid, IUnknown *outer, DWORD ctx, PVOID reserved, DWORD n, MULTI_QI *qi)
{
    VX_TRACE("CoCreateInstanceFromApp");
    if (reserved) return E_INVALIDARG;
    return CoCreateInstanceEx(clsid, outer, ctx, NULL, n, qi);
}

/* The list only lifts what an unmarshaling policy (Windows 8) forbids: there is none here,
 * so every unmarshaler already is allowed. */
VX_EXPORT HRESULT WINAPI vx_CoAllowUnmarshalerCLSID(REFCLSID clsid) { VX_TRACE("CoAllowUnmarshalerCLSID"); return clsid ? S_OK : E_INVALIDARG; }
#endif
