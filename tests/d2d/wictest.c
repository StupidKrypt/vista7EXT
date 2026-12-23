/* The classes Windows 8 gave to WIC's imaging factory and PNG decoder, on a
 * Windows that does not have them (src/olevx/newclass.c).
 *     wictest <olevx.dll> without|with
 * run.sh takes the classes out of the registry ("without": Vista, and 7 without
 * KB2670838) and puts them back ("with"). */
#define COBJMACROS
#define INITGUID
#include "../../src/common/vx.h"
#include <objbase.h>
#include <wincodec.h>
#include "../../src/common/console.h"

typedef HRESULT (WINAPI *cci_fn)(REFCLSID, IUnknown *, DWORD, REFIID, void **);
typedef HRESULT (WINAPI *ccie_fn)(REFCLSID, IUnknown *, DWORD, COSERVERINFO *, DWORD, MULTI_QI *);

/* {317d06e8-...}, {cacaf262-...}: wincodec.h; written out, the header's names change with _WIN32_WINNT */
static const CLSID factory2 = { 0x317d06e8, 0x5f24, 0x433d, { 0xbd, 0xf7, 0x79, 0xce, 0x68, 0xd8, 0xab, 0xc2 } };
static const CLSID factory1 = { 0xcacaf262, 0x9370, 0x4615, { 0xa1, 0x3b, 0x9f, 0x55, 0x39, 0xda, 0x4c, 0x0a } };
static const CLSID png2 = { 0xe018945b, 0xaa86, 0x4008, { 0x9b, 0xd4, 0x67, 0x77, 0xa1, 0xe4, 0x0c, 0x11 } };
static const CLSID nobody = { 0x317d06e8, 0x5f24, 0x433d, { 0xbd, 0xf7, 0x79, 0xce, 0x68, 0xd8, 0xab, 0xff } };
/* an interface neither class has. (On Vista that is IWICImagingFactory2; Wine's old class has it.) */
static const IID iid_nobody = { 0x7b816b45, 0x1996, 0x4476, { 0xb1, 0x32, 0xde, 0x9e, 0x24, 0x7c, 0x8a, 0xff } };

static int g_bad;
static void check(BOOL ok, const WCHAR *what, HRESULT hr)
{
    con_print(L"  %s  %s (0x%08x)\r\n", ok ? L"ok  " : L"FAIL", what, (UINT)hr);
    if (!ok) g_bad++;
}

/* a picture through the factory: 1 x 1, PNG */
static BOOL draws(IWICImagingFactory *f)
{
    static BYTE png[] = { 0x89, 'P', 'N', 'G', 13, 10, 26, 10, 0, 0, 0, 13, 'I', 'H', 'D', 'R', 0, 0, 0, 1, 0, 0, 0, 1, 8, 6, 0, 0, 0,
        0x1F, 0x15, 0xC4, 0x89, 0, 0, 0, 13, 'I', 'D', 'A', 'T', 0x78, 0x9C, 0x63, 0xF8, 0xCF, 0xC0, 0xF0, 0x1F, 0, 5, 0, 1, 0xFF,
        0x89, 0x99, 0x3D, 0x1D, 0, 0, 0, 0, 'I', 'E', 'N', 'D', 0xAE, 0x42, 0x60, 0x82 };
    IWICStream *s = NULL;
    IWICBitmapDecoder *d = NULL;
    IWICBitmapFrameDecode *fr = NULL;
    UINT w = 0, h = 0;
    BOOL ok = SUCCEEDED(IWICImagingFactory_CreateStream(f, &s)) &&
              SUCCEEDED(IWICStream_InitializeFromMemory(s, png, sizeof(png))) &&
              SUCCEEDED(IWICImagingFactory_CreateDecoderFromStream(f, (IStream *)s, NULL, WICDecodeMetadataCacheOnDemand, &d)) &&
              SUCCEEDED(IWICBitmapDecoder_GetFrame(d, 0, &fr)) && SUCCEEDED(IWICBitmapFrameDecode_GetSize(fr, &w, &h));
    if (fr) IWICBitmapFrameDecode_Release(fr);
    if (d) IWICBitmapDecoder_Release(d);
    if (s) IWICStream_Release(s);
    return ok && w == 1 && h == 1;
}

int wmain(int argc, WCHAR **argv)
{
    HMODULE m;
    cci_fn cci;
    ccie_fn ccie;
    BOOL without;
    IUnknown *u;
    MULTI_QI q[2];
    HRESULT hr;
    if (argc < 3 || !(m = LoadLibraryExW(argv[1], NULL, LOAD_WITH_ALTERED_SEARCH_PATH)) ||
        !(cci = (cci_fn)(void *)GetProcAddress(m, "CoCreateInstance")) ||
        !(ccie = (ccie_fn)(void *)GetProcAddress(m, "CoCreateInstanceEx"))) {
        con_print(L"  FAIL  olevx.dll does not load (%u)\r\n", GetLastError());
        return 1;
    }
    without = !vx_wcsicmp(argv[2], L"without");
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);

    u = NULL;
    hr = CoCreateInstance(&factory2, NULL, CLSCTX_INPROC_SERVER, &IID_IWICImagingFactory, (void **)&u);
    check(without ? hr == REGDB_E_CLASSNOTREG : hr == S_OK, L"Windows' own answer for the class of 8", hr);
    if (u) IUnknown_Release(u);

    /* what the Rockstar Games Launcher, OBS, Edge, Firefox and Zoom ask for */
    u = NULL;
    hr = cci(&factory2, NULL, CLSCTX_INPROC_SERVER, &IID_IWICImagingFactory, (void **)&u);
    check(hr == S_OK && u, L"8's class, the interface every Windows has", hr);
    check(u && draws((IWICImagingFactory *)u), L"... and it opens a picture", hr);
    if (u) IUnknown_Release(u);

    u = (IUnknown *)1;
    hr = cci(&factory2, NULL, CLSCTX_INPROC_SERVER, &iid_nobody, (void **)&u);
    check(hr == (without ? REGDB_E_CLASSNOTREG : E_NOINTERFACE) && !u, L"an interface the old class lacks: Windows' own answer, no object", hr);

    u = NULL;
    hr = cci(&png2, NULL, CLSCTX_INPROC_SERVER, &IID_IWICBitmapDecoder, (void **)&u);
    check(hr == S_OK && u, L"8's class of the PNG decoder", hr);
    if (u) IUnknown_Release(u);

    u = NULL;
    hr = cci(&factory1, NULL, CLSCTX_INPROC_SERVER, &IID_IWICImagingFactory, (void **)&u);
    check(hr == S_OK && u, L"the old class", hr);
    if (u) IUnknown_Release(u);

    u = (IUnknown *)1;
    hr = cci(&nobody, NULL, CLSCTX_INPROC_SERVER, &IID_IWICImagingFactory, (void **)&u);
    check(hr == REGDB_E_CLASSNOTREG && !u, L"a class nobody has: refused", hr);

    u = NULL;
    hr = cci(&factory2, (IUnknown *)&u, CLSCTX_INPROC_SERVER, &IID_IWICImagingFactory, (void **)&u);
    check(FAILED(hr) && !u, L"aggregation: refused", hr);

    q[0].pIID = &IID_IWICImagingFactory; q[0].pItf = NULL; q[0].hr = 0;
    q[1].pIID = &iid_nobody; q[1].pItf = NULL; q[1].hr = 0;
    hr = ccie(&factory2, NULL, CLSCTX_INPROC_SERVER, NULL, 1, q);
    check(hr == S_OK && q[0].hr == S_OK && q[0].pItf, L"CoCreateInstanceEx", hr);
    if (q[0].pItf) IUnknown_Release(q[0].pItf);
    q[0].pItf = NULL;
    hr = ccie(&factory2, NULL, CLSCTX_INPROC_SERVER, NULL, 2, q);
    check(hr == CO_S_NOTALLINTERFACES && q[0].pItf && q[1].hr == E_NOINTERFACE && !q[1].pItf, L"CoCreateInstanceEx, one of two interfaces", hr);
    if (q[0].pItf) IUnknown_Release(q[0].pItf);
    q[1].pItf = NULL;
    q[1].hr = 0;
    hr = ccie(&factory2, NULL, CLSCTX_INPROC_SERVER, NULL, 1, &q[1]);
    check(hr == (without ? REGDB_E_CLASSNOTREG : E_NOINTERFACE) && q[1].hr == hr && !q[1].pItf,
          L"CoCreateInstanceEx, an interface the old class lacks: Windows' own answer", hr);
    con_print(L"  %d failed\r\n", g_bad);
    return g_bad != 0;
}
