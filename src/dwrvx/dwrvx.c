/* dwrvx.dll - dwrite companion for Windows Vista, 7 and 8.
 *
 * Chromium versions made after Windows 7's and 8's time (110 and later, and so
 * CEF and Electron programs) ask the DirectWrite factory for IDWriteFactory3,
 * which "Windows 10" always has, and use the answer without looking whether
 * there is one (Steam's web pages crash so: content/child/dwrite_font_proxy).
 * All they want of it is what every factory has, GetSystemFontCollection.
 *
 * So a program told Windows 10 or later gets an IDWriteFactory3: the methods of
 * IDWriteFactory go on to Windows' own factory; the later ones say "not
 * implemented". IDWriteFactory2 (Windows 8.1) is not made up: programs take
 * their older way without it, and Skia could not do without its font fallback.
 * Interfaces and the order of their methods: dwrite.h, dwrite_1.h to _3.h
 * (Microsoft Learn, "IDWriteFactory3 interface").
 *
 * Vista has dwrite.dll only with its Platform Update; without it this DLL does
 * not load either, as it imports dwrite itself. */
#include "../common/vx.h"
#include <objbase.h>

HRESULT WINAPI DWriteCreateFactory(int type, REFIID iid, IUnknown **out);

static const GUID g_factory  = { 0xb859ee5a, 0xd838, 0x4b5b, { 0xa2, 0xe8, 0x1a, 0xdc, 0x7d, 0x93, 0xdb, 0x48 } };
static const GUID g_factory3 = { 0x9a1b41c3, 0xd3bb, 0x466a, { 0x87, 0xfc, 0xfe, 0x67, 0x55, 0x6a, 0x3b, 0x65 } };

typedef struct { const void *const *vtbl; IUnknown *real; LONG refs; } factory3;       /* (go_on reads the second) */

static HRESULT STDMETHODCALLTYPE f3_query(factory3 *f, REFIID iid, void **out)
{
    if (iid && out && IsEqualGUID(iid, &g_factory3)) {
        InterlockedIncrement(&f->refs);
        *out = f;
        return S_OK;
    }
    return f->real->lpVtbl->QueryInterface(f->real, iid, out);
}

static ULONG STDMETHODCALLTYPE f3_addref(factory3 *f) { return (ULONG)InterlockedIncrement(&f->refs); }

static ULONG STDMETHODCALLTYPE f3_release(factory3 *f)
{
    LONG n = InterlockedDecrement(&f->refs);
    if (!n) {
        f->real->lpVtbl->Release(f->real);
        HeapFree(GetProcessHeap(), 0, f);
    }
    return (ULONG)n;
}

/* Method n of IDWriteFactory: the same call, with Windows' factory as "this" */
#ifdef _WIN64
#define GO_ON(n) __attribute__((naked)) static void go_on_##n(void) \
    { __asm__ volatile("movq 8(%%rcx), %%rcx\n\tmovq (%%rcx), %%rax\n\tjmpq *%c0(%%rax)" : : "i"((n) * 8)); }
#else
#define GO_ON(n) __attribute__((naked)) static void go_on_##n(void) \
    { __asm__ volatile("movl 4(%%esp), %%eax\n\tmovl 4(%%eax), %%eax\n\tmovl %%eax, 4(%%esp)\n\t" \
                       "movl (%%eax), %%ecx\n\tjmpl *%c0(%%ecx)" : : "i"((n) * 4)); }
#endif
GO_ON(3)  GO_ON(4)  GO_ON(5)  GO_ON(6)  GO_ON(7)  GO_ON(8)  GO_ON(9)  GO_ON(10) GO_ON(11) GO_ON(12) GO_ON(13)
GO_ON(14) GO_ON(15) GO_ON(16) GO_ON(17) GO_ON(18) GO_ON(19) GO_ON(20) GO_ON(21) GO_ON(22) GO_ON(23)

/* Later methods, by how many arguments they have before the result (every
 * argument takes one place, the floats too) */
typedef ULONG_PTR A;
static HRESULT none(void **out) { if (out) *out = NULL; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE no_0(void *f, void **out) { return none(out); }
static HRESULT STDMETHODCALLTYPE no_1(void *f, A a, void **out) { return none(out); }
static HRESULT STDMETHODCALLTYPE no_3(void *f, A a, A b, A c, void **out) { return none(out); }
static HRESULT STDMETHODCALLTYPE no_4(void *f, A a, A b, A c, A d, void **out) { return none(out); }
static HRESULT STDMETHODCALLTYPE no_6(void *f, A a, A b, A c, A d, A e, A g, void **out) { return none(out); }
static HRESULT STDMETHODCALLTYPE no_7(void *f, A a, A b, A c, A d, A e, A g, A h, void **out) { return none(out); }
static HRESULT STDMETHODCALLTYPE no_8(void *f, A a, A b, A c, A d, A e, A g, A h, A i, void **out) { return none(out); }
static HRESULT STDMETHODCALLTYPE no_eudc(void *f, void **out, A update) { return none(out); }
static HRESULT STDMETHODCALLTYPE no_collection(void *f, A downloadable, void **out, A update) { return none(out); }

static const void *const g_table[40] = {
    (void *)f3_query, (void *)f3_addref, (void *)f3_release,
    (void *)go_on_3, (void *)go_on_4, (void *)go_on_5, (void *)go_on_6, (void *)go_on_7, (void *)go_on_8, (void *)go_on_9,
    (void *)go_on_10, (void *)go_on_11, (void *)go_on_12, (void *)go_on_13, (void *)go_on_14, (void *)go_on_15, (void *)go_on_16,
    (void *)go_on_17, (void *)go_on_18, (void *)go_on_19, (void *)go_on_20, (void *)go_on_21, (void *)go_on_22, (void *)go_on_23,
    /* IDWriteFactory1 */
    (void *)no_eudc,                /* GetEudcFontCollection */
    (void *)no_6,                   /* CreateCustomRenderingParams */
    /* IDWriteFactory2 */
    (void *)no_0, (void *)no_0,     /* GetSystemFontFallback, CreateFontFallbackBuilder */
    (void *)no_7, (void *)no_7,     /* TranslateColorGlyphRun, CreateCustomRenderingParams */
    (void *)no_8,                   /* CreateGlyphRunAnalysis */
    /* IDWriteFactory3 */
    (void *)no_8, (void *)no_7,     /* CreateGlyphRunAnalysis, CreateCustomRenderingParams */
    (void *)no_3, (void *)no_4,     /* CreateFontFaceReference (of a font file; of a path) */
    (void *)no_0, (void *)no_0,     /* GetSystemFontSet, CreateFontSetBuilder */
    (void *)no_1,                   /* CreateFontCollectionFromFontSet */
    (void *)no_collection,          /* GetSystemFontCollection */
    (void *)no_0,                   /* GetFontDownloadQueue */
};

/* ---- Windows' factory, asked for it ---------------------------------------------
 * All factories of a process share dwrite's one function table; its first entry
 * is pointed here when the program makes its first factory. */
typedef HRESULT (STDMETHODCALLTYPE *query_fn)(IUnknown *, REFIID, void **);
static query_fn volatile g_query;

static HRESULT STDMETHODCALLTYPE query(IUnknown *real, REFIID iid, void **out)
{
    HRESULT hr = g_query(real, iid, out);
    factory3 *f;
    if (hr != E_NOINTERFACE || !out || !iid || !IsEqualGUID(iid, &g_factory3)) return hr;
    if (!(f = HeapAlloc(GetProcessHeap(), 0, sizeof(*f)))) return hr;
    vx_trace("DirectWrite: an IDWriteFactory3 in front of Windows' factory");
    real->lpVtbl->AddRef(real);
    f->vtbl = g_table;
    f->real = real;
    f->refs = 1;
    *out = f;
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_DWriteCreateFactory(int type, REFIID iid, IUnknown **out)
{
    static volatile LONG once;
    HRESULT hr = DWriteCreateFactory(type, iid, out);
    ULONG maj, min, bld;
    IUnknown *f, *f3;
    if (FAILED(hr) || g_query) return hr;
    vx_peb_version(&maj, &min, &bld);
    if (maj < 10 || InterlockedExchange(&once, 1)) return hr;
    if (FAILED((*out)->lpVtbl->QueryInterface(*out, &g_factory, (void **)&f))) return hr;
    if (FAILED(f->lpVtbl->QueryInterface(f, &g_factory3, (void **)&f3))) {
        void **slot = (void **)&f->lpVtbl->QueryInterface;
        DWORD old;
        if (VirtualProtect(slot, sizeof(*slot), PAGE_READWRITE, &old)) {
            g_query = (query_fn)*slot;
            InterlockedExchangePointer(slot, (void *)query);
            VirtualProtect(slot, sizeof(*slot), old, &old);
        }
    } else f3->lpVtbl->Release(f3);
    f->lpVtbl->Release(f);
    return hr;
}

BOOL WINAPI DllMainCRTStartup(HINSTANCE h, DWORD r, LPVOID p)
{
    if (r == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(h);
        vx_pin((void *)DllMainCRTStartup);
    }
    return TRUE;
}
