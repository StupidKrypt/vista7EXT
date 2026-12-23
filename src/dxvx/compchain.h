/* compchain.h - swap chains for DirectComposition where Windows has none (compchain.c) */
#ifndef VX_DXVX_COMPCHAIN_H
#define VX_DXVX_COMPCHAIN_H
#include <dxgi1_2.h>
/* IDXGIFactory2::CreateSwapChainForComposition; <fac> and <dev> are Windows' own objects */
HRESULT comp_chain_create(IDXGIFactory *fac, IUnknown *dev, const DXGI_SWAP_CHAIN_DESC1 *d, IDXGISwapChain1 **out);
#endif
