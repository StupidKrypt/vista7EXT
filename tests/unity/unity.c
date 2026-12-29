/* unity.exe: Unity 6 asks its device for ID3D11Device1, never looks at the answer and calls CheckFeatureSupport on it.
 * Direct3D 11.0 (Vista; 7 without its Platform Update) has no such interface: the game ended there.
 * Run with d11vx.dll, dxvx.dll and UnityPlayer.dll (player.c) beside it. */
#define COBJMACROS
#include <windows.h>
#include <initguid.h>
#include <d3d11_1.h>
static const GUID unk = { 0, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };   /* IUnknown */
static int g_pass, g_fail;
static void say(const char *f, ...) { char b[1024]; DWORD n; va_list a; va_start(a, f); n = wvsprintfA(b, f, a); va_end(a); WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), b, n, &n, NULL); }
#define CHECK(c, ...) do { if (c) { g_pass++; say("ok    "); } else { g_fail++; say("FAIL  "); } say(__VA_ARGS__); say("\r\n"); } while (0)
static ULONG refs(void *o) { IUnknown_AddRef((IUnknown *)o); return IUnknown_Release((IUnknown *)o); }
void *memset(void *d, int c, size_t n) { char *p = d; while (n--) *p++ = (char)c; return d; }
int mainCRTStartup(void)
{
    HMODULE d11 = LoadLibraryW(L"d11vx.dll"), up;
    PFN_D3D11_CREATE_DEVICE make = d11 ? (PFN_D3D11_CREATE_DEVICE)(void *)GetProcAddress(d11, "D3D11CreateDevice") : NULL;
    HRESULT (*ask)(ID3D11Device *, ID3D11Device1 **), hr, hr2;
    ID3D11Device *dev = NULL, *d2 = NULL; ID3D11DeviceContext *ctx = NULL; ID3D11Device1 *one = NULL, *two = NULL;
    IUnknown *a = NULL, *b = NULL; BOOL native; ULONG before;
    D3D11_FEATURE_DATA_D3D11_OPTIONS o, p; D3D11_FEATURE_DATA_THREADING t, u;
    D3D11_BUFFER_DESC bd; ID3D11Buffer *buf = NULL;
    if (!make) { say("FAIL  no d11vx.dll (%u)\r\n", GetLastError()); ExitProcess(1); }
    hr = make(NULL, D3D_DRIVER_TYPE_WARP, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &dev, NULL, &ctx);
    CHECK(SUCCEEDED(hr) && dev, "a device without UnityPlayer.dll: 0x%08x", hr);
    if (!dev) ExitProcess(1);
    native = SUCCEEDED(ID3D11Device_QueryInterface(dev, &IID_ID3D11Device1, (void **)&one));
    say("      Windows' own ID3D11Device1: %s\r\n", native ? "yes" : "no");
    if (one) { ID3D11Device1_Release(one); one = NULL; }
    ID3D11DeviceContext_Release(ctx); ctx = NULL; ID3D11Device_Release(dev); dev = NULL;

    up = LoadLibraryW(L"UnityPlayer.dll"); ask = up ? (void *)GetProcAddress(up, "ask") : NULL;
    if (!ask) { say("FAIL  no UnityPlayer.dll\r\n"); ExitProcess(1); }
    make(NULL, D3D_DRIVER_TYPE_WARP, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &dev, NULL, &ctx);
    if (!dev) { say("FAIL  no second device\r\n"); ExitProcess(1); }
    before = refs(dev);
    hr = ask(dev, &one);
    CHECK(SUCCEEDED(hr) && one, "Unity gets ID3D11Device1: 0x%08x", hr);
    hr = ID3D11Device_QueryInterface(dev, &IID_ID3D11Device1, (void **)&two);
    CHECK(SUCCEEDED(hr) == native, "everyone else gets Windows' answer: 0x%08x", hr);
    if (two) { ID3D11Device1_Release(two); two = NULL; }
    if (one) {
        memset(&o, 0xCC, sizeof(o)); memset(&p, 0xCC, sizeof(p));
        hr = ID3D11Device1_CheckFeatureSupport(one, D3D11_FEATURE_D3D11_OPTIONS, &o, sizeof(o));
        hr2 = ID3D11Device_CheckFeatureSupport(dev, D3D11_FEATURE_D3D11_OPTIONS, &p, sizeof(p));
        CHECK(hr == hr2 && o.OutputMergerLogicOp == p.OutputMergerLogicOp && (native || FAILED(hr)), "options of 11.1: 0x%08x, the device itself 0x%08x", hr, hr2);
        hr = ID3D11Device1_CheckFeatureSupport(one, D3D11_FEATURE_THREADING, &t, sizeof(t));
        ID3D11Device_CheckFeatureSupport(dev, D3D11_FEATURE_THREADING, &u, sizeof(u));
        CHECK(hr == S_OK && t.DriverConcurrentCreates == u.DriverConcurrentCreates, "a feature of 11.0 through it: 0x%08x", hr);
        CHECK(ID3D11Device1_GetFeatureLevel(one) == ID3D11Device_GetFeatureLevel(dev), "feature level %x", ID3D11Device1_GetFeatureLevel(one));
        memset(&bd, 0, sizeof(bd)); bd.ByteWidth = 64; bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        hr = ID3D11Device1_CreateBuffer(one, &bd, NULL, &buf);
        if (buf) ID3D11Buffer_GetDevice(buf, &d2);
        CHECK(hr == S_OK && d2 == dev, "a buffer made with it belongs to the real device: 0x%08x", hr);
        if (d2) ID3D11Device_Release(d2);
        if (buf) ID3D11Buffer_Release(buf);
        ID3D11Device1_QueryInterface(one, &unk, (void **)&a); ID3D11Device_QueryInterface(dev, &unk, (void **)&b);
        CHECK(a && a == b, "one object to COM");
        if (a) IUnknown_Release(a);
        if (b) IUnknown_Release(b);
        ask(dev, &two); if (two) ID3D11Device1_Release(two);
        if (!native) {
            D3D11_BLEND_DESC1 bl; ID3D11BlendState1 *bs = (void *)1; ID3D11DeviceContext1 *c1 = (void *)1;
            memset(&bl, 0, sizeof(bl));
            hr = ID3D11Device1_CreateBlendState1(one, &bl, &bs);
            CHECK(FAILED(hr) && !bs, "what 11.0 cannot do is refused, with no object: 0x%08x", hr);
            ID3D11Device1_GetImmediateContext1(one, &c1);
            CHECK(!c1, "no context of 11.1");
        }
        ID3D11Device1_AddRef(one); ID3D11Device1_Release(one);
        ID3D11Device1_Release(one);
        CHECK(refs(dev) == before, "references: %u before, %u after", before, refs(dev));
    }
    ID3D11DeviceContext_Release(ctx);
    CHECK(ID3D11Device_Release(dev) == 0, "the device goes with its last reference");
    say("unity: %d passed, %d failed\r\n", g_pass, g_fail);
    ExitProcess(g_fail != 0);
}
