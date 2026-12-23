/* compchain.h - between VistaExt's dcomp.dll (src/dcomp/tree.c) and dxgi.dll
 * (src/dxvx/compchain.c): a swap chain made with CreateSwapChainForComposition
 * has no window until a visual tree shows it in one. The tree finds this
 * interface on the chain with QueryInterface and says where. A content without it
 * is not a chain of VistaExt's. */
#ifndef VX_COMPCHAIN_H
#define VX_COMPCHAIN_H
#include <objbase.h>

static const GUID IID_VxCompChain = { 0x1dbcdbfa, 0x2a02, 0x43a9, { 0xb3, 0x30, 0xe2, 0xf0, 0xf7, 0x08, 0xc5, 0x07 } };

typedef struct VxCompChain { const struct VxCompChainVtbl *lpVtbl; } VxCompChain;
typedef struct VxCompChainVtbl {
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(VxCompChain *This, REFIID iid, void **out);
    ULONG   (STDMETHODCALLTYPE *AddRef)(VxCompChain *This);
    ULONG   (STDMETHODCALLTYPE *Release)(VxCompChain *This);
    /* from now on the picture goes into this window's client area, its upper
     * left corner at <at>, only the part inside <clip> (NULL: all). hwnd NULL:
     * nowhere. A chain is in one window at a time (DXGI_ERROR_INVALID_CALL) */
    HRESULT (STDMETHODCALLTYPE *Bind)(VxCompChain *This, HWND hwnd, POINT at, const RECT *clip);
} VxCompChainVtbl;

#endif
