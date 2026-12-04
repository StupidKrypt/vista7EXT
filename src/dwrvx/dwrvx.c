/* dwrvx.dll - dwrite companion for Windows Vista, 7 and 8.
 *
 * Programs told Windows 10 (Chromium 110 and later, and so CEF and Electron)
 * take its DirectWrite for granted. They ask the factory for IDWriteFactory3 and
 * use the answer unseen, and since Chromium 152 they end themselves if there is
 * no IDWriteFactory2 (Windows 8.1) or 3 (content/browser/renderer_host/
 * dwrite_font_proxy_impl_win.cc, "Check failed: factory2_"). What they use:
 * GetSystemFontCollection, which every factory has, and the font fallback (which
 * font has these characters).
 *
 * So a program told Windows 10 or later gets an IDWriteFactory2 and 3: the methods
 * of IDWriteFactory go on to Windows' own factory. The font fallback asks Windows'
 * text layout, which has always had it inside: the text is laid out and "drawn"
 * to a renderer that only looks at the font (what Skia does itself on a Windows
 * without the interface). The other later methods say "not implemented", or "no
 * colours" for coloured glyphs.
 * Interfaces and the order of their methods: dwrite.h, dwrite_1.h to _3.h
 * (Microsoft Learn, "IDWriteFactory3 interface", "IDWriteFontFallback::
 * MapCharacters", "IDWriteTextLayout::Draw").
 *
 * Vista has dwrite.dll only with its Platform Update; without it this DLL does
 * not load either, as it imports dwrite itself. */
#include "../common/vx.h"
#include <objbase.h>

HRESULT WINAPI DWriteCreateFactory(int type, REFIID iid, IUnknown **out);

static const GUID g_unknown  = { 0, 0, 0, { 0xc0, 0, 0, 0, 0, 0, 0, 0x46 } };
static const GUID g_factory  = { 0xb859ee5a, 0xd838, 0x4b5b, { 0xa2, 0xe8, 0x1a, 0xdc, 0x7d, 0x93, 0xdb, 0x48 } };
static const GUID g_factory2 = { 0x0439fc60, 0xca44, 0x4994, { 0x8d, 0xee, 0x3a, 0x9a, 0xf7, 0xb7, 0x32, 0xec } };
static const GUID g_fallback = { 0xefa008f9, 0xf7a1, 0x48bf, { 0xb0, 0x5c, 0xf2, 0x24, 0x71, 0x3c, 0xc0, 0xff } };
static const GUID g_renderer = { 0xef8a8135, 0x5cc6, 0x45fe, { 0x88, 0x25, 0xc5, 0xa0, 0x72, 0x4e, 0xb8, 0x19 } };
static const GUID g_snapping = { 0xeaf3a2da, 0xecf4, 0x4d24, { 0xb6, 0x44, 0xb3, 0x4f, 0x68, 0x42, 0x02, 0x4b } };
static const GUID g_factory3 = { 0x9a1b41c3, 0xd3bb, 0x466a, { 0x87, 0xfc, 0xfe, 0x67, 0x55, 0x6a, 0x3b, 0x65 } };

typedef struct { const void *const *vtbl; IUnknown *real; LONG refs; } factory3;       /* (go_on reads the second) */

typedef HRESULT (STDMETHODCALLTYPE *query_fn)(IUnknown *, REFIID, void **);
static query_fn volatile g_query;                /* Windows' own QueryInterface (below) */

/* Windows' own IDWriteFactory2 (8.1), or NULL */
static IUnknown *real2(factory3 *f)
{
    IUnknown *r = NULL;
    return g_query && SUCCEEDED(g_query(f->real, &g_factory2, (void **)&r)) ? r : NULL;
}

static HRESULT STDMETHODCALLTYPE f3_query(factory3 *f, REFIID iid, void **out)
{
    if (iid && out && (IsEqualGUID(iid, &g_factory3) || IsEqualGUID(iid, &g_factory2))) {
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

/* ---- the font fallback ----------------------------------------------------------- */
/* method n of a DirectWrite object, with its type */
#define M(o, n, ret, ...) ((ret (STDMETHODCALLTYPE *)(void *, ##__VA_ARGS__))(*(void ***)(o))[n])
#define RELEASE(o) do { if (o) ((IUnknown *)(o))->lpVtbl->Release((IUnknown *)(o)); } while (0)
enum { LOOK_AT = 256 };                          /* characters looked at in one call (the caller goes on behind them) */

typedef struct { IUnknown *face; FLOAT size; UINT32 count; } glyph_run;         /* (the beginning of DWRITE_GLYPH_RUN) */
typedef struct { const WCHAR *locale, *text; UINT32 len; const UINT16 *clusters; UINT32 pos; } run_text;

/* A renderer that keeps the font of the text's first run. It lives on the stack
 * of map_characters: a layout does not keep its renderer. */
typedef struct { const void *const *vtbl; IUnknown *face; UINT32 len; } looker;

static HRESULT STDMETHODCALLTYPE lk_query(looker *l, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!IsEqualGUID(iid, &g_unknown) && !IsEqualGUID(iid, &g_snapping) && !IsEqualGUID(iid, &g_renderer)) return E_NOINTERFACE;
    *out = l;
    return S_OK;
}
static ULONG STDMETHODCALLTYPE lk_ref(looker *l) { return 1; }
static HRESULT STDMETHODCALLTYPE lk_nosnap(looker *l, void *ctx, BOOL *no) { *no = FALSE; return S_OK; }
static HRESULT STDMETHODCALLTYPE lk_transform(looker *l, void *ctx, FLOAT *m)
{
    m[0] = m[3] = 1.0f;
    m[1] = m[2] = m[4] = m[5] = 0.0f;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE lk_dip(looker *l, void *ctx, FLOAT *d) { *d = 1.0f; return S_OK; }
static HRESULT STDMETHODCALLTYPE lk_run(looker *l, void *ctx, FLOAT x, FLOAT y, int mode, const glyph_run *run, const run_text *t, IUnknown *effect)
{
    if (!l->face && run && run->face && t && t->pos == 0 && t->len) {
        (l->face = run->face)->lpVtbl->AddRef(run->face);
        l->len = t->len;
    }
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE lk_line(looker *l, void *ctx, FLOAT x, FLOAT y, const void *line, IUnknown *effect) { return S_OK; }
static HRESULT STDMETHODCALLTYPE lk_object(looker *l, void *ctx, FLOAT x, FLOAT y, IUnknown *o, BOOL side, BOOL rtl, IUnknown *effect) { return S_OK; }

static const void *const g_looker[10] = {
    (void *)lk_query, (void *)lk_ref, (void *)lk_ref, (void *)lk_nosnap, (void *)lk_transform, (void *)lk_dip,
    (void *)lk_run, (void *)lk_line, (void *)lk_line, (void *)lk_object
};

typedef struct { const void *const *vtbl; IUnknown *real; LONG refs; } fallback;       /* (real: Windows' factory) */

static HRESULT STDMETHODCALLTYPE fb_query(fallback *b, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!iid || (!IsEqualGUID(iid, &g_unknown) && !IsEqualGUID(iid, &g_fallback))) return E_NOINTERFACE;
    InterlockedIncrement(&b->refs);
    *out = b;
    return S_OK;
}

static UINT32 code_at(const WCHAR *t, UINT32 i, UINT32 n, UINT32 *units)
{
    if (t[i] >= 0xD800 && t[i] < 0xDC00 && i + 1 < n && t[i + 1] >= 0xDC00 && t[i + 1] < 0xE000) {
        *units = 2;
        return 0x10000 + ((UINT32)(t[i] - 0xD800) << 10) + (t[i + 1] - 0xDC00);
    }
    *units = 1;
    return t[i];
}

/* marks that go with the character before them, in whatever font that one has */
static BOOL goes_along(UINT32 c)
{
    return (c >= 0x0300 && c < 0x0370) || (c >= 0x200B && c < 0x2010) || (c >= 0x20D0 && c < 0x2100) ||
           (c >= 0xFE00 && c < 0xFE10) || (c >= 0x1F3FB && c < 0x1F400) || (c >= 0xE0000 && c < 0xE0200);
}

/* The font (of the collection, or Windows' fonts) for the beginning of the
 * text, and how many characters it is for; no font (and S_OK) if none has them. */
static HRESULT STDMETHODCALLTYPE fb_map(fallback *b, void *source, UINT32 pos, UINT32 len, IUnknown *fonts, const WCHAR *family,
                                        int weight, int style, int stretch, UINT32 *mapped, IUnknown **font, FLOAT *scale)
{
    WCHAR text[LOOK_AT];
    const WCHAR *part, *locale = NULL;
    IUnknown *own = NULL, *format = NULL, *layout = NULL, *f = NULL;
    looker l = { g_looker, NULL, 0 };
    UINT32 n = 0, i, units, plen;
    BOOL has = FALSE, also;
    HRESULT hr;
    if (mapped) *mapped = 0;
    if (font) *font = NULL;
    if (scale) *scale = 1.0f;
    if (!source || !mapped || !font || !scale) return E_INVALIDARG;
    if (!len) return S_OK;
    while (n < len && n < LOOK_AT) {
        part = NULL;
        plen = 0;
        if (FAILED(hr = M(source, 3, HRESULT, UINT32, const WCHAR **, UINT32 *)(source, pos + n, &part, &plen))) return hr;
        if (!part || !plen) break;
        for (i = 0; i < plen && n < len && n < LOOK_AT; i++) text[n++] = part[i];
    }
    if (!n) return S_OK;
    if (n == LOOK_AT && len > LOOK_AT && text[n - 1] >= 0xD800 && text[n - 1] < 0xDC00) n--;       /* (half a pair) */
    if (FAILED(M(source, 6, HRESULT, UINT32, UINT32 *, const WCHAR **)(source, pos, &plen, &locale)) || !locale) locale = L"";

    if (!fonts) {
        if (FAILED(hr = M(b->real, 3, HRESULT, IUnknown **, BOOL)(b->real, &own, FALSE))) return hr;
        fonts = own;
    }
    hr = M(b->real, 15, HRESULT, const WCHAR *, IUnknown *, int, int, int, FLOAT, const WCHAR *, IUnknown **)
         (b->real, family ? family : L"", fonts, weight, style, stretch, 72.0f, locale, &format);
    if (SUCCEEDED(hr)) {
        M(format, 5, HRESULT, int)(format, 1 /* DWRITE_WORD_WRAPPING_NO_WRAP */);
        hr = M(b->real, 18, HRESULT, const WCHAR *, UINT32, IUnknown *, FLOAT, FLOAT, IUnknown **)
             (b->real, text, n, format, 200.0f, 200.0f, &layout);
    }
    if (SUCCEEDED(hr)) hr = M(layout, 58, HRESULT, void *, void *, FLOAT, FLOAT)(layout, NULL, &l, 0.0f, 0.0f);
    /* (a font that is not in the collection: Windows' fallback looks in its own
     * fonts; the caller could not use it) */
    if (SUCCEEDED(hr) && l.face && FAILED(M(fonts, 6, HRESULT, IUnknown *, IUnknown **)(fonts, l.face, &f))) f = NULL;

    code_at(text, 0, n, &units);
    *mapped = units;
    if (f) {
        /* the layout draws what no font has with its first font's "missing"
         * sign: the same run can have both, so it is looked at one by one */
        if (l.len > n) l.len = n;
        for (i = 0; i < l.len; i += units) {
            UINT32 c = code_at(text, i, n, &units);
            also = FALSE;
            if (i && goes_along(c)) continue;
            if (FAILED(M(f, 12, HRESULT, UINT32, BOOL *)(f, c, &also))) also = FALSE;
            if (!i) has = also;
            else if (!also != !has) break;
        }
        *mapped = i < n ? i : n;
        if (has) { *font = f; f = NULL; }
    }
    RELEASE(f);
    RELEASE(l.face);
    RELEASE(layout);
    RELEASE(format);
    RELEASE(own);
    return hr;
}

static const void *const g_fb_table[4] = { (void *)fb_query, (void *)f3_addref, (void *)f3_release, (void *)fb_map };

static HRESULT STDMETHODCALLTYPE f2_fallback(factory3 *f, IUnknown **out)
{
    IUnknown *r = real2(f);
    fallback *b;
    HRESULT hr = S_OK;
    if (!out) { RELEASE(r); return E_POINTER; }
    *out = NULL;
    if (r) hr = M(r, 26, HRESULT, IUnknown **)(r, out);
    else if ((b = HeapAlloc(GetProcessHeap(), 0, sizeof(*b)))) {
        b->vtbl = g_fb_table;
        (b->real = f->real)->lpVtbl->AddRef(f->real);
        b->refs = 1;
        *out = (IUnknown *)b;
    } else hr = E_OUTOFMEMORY;
    RELEASE(r);
    return hr;
}

/* Windows' older factory has no fonts with colours in layers */
static HRESULT STDMETHODCALLTYPE f2_colours(factory3 *f, FLOAT x, FLOAT y, const void *run, const void *text, int mode, const void *m, UINT32 palette, IUnknown **out)
{
    IUnknown *r = real2(f);
    HRESULT hr = 0x8898500C /* DWRITE_E_NOCOLOR */;
    if (r) hr = M(r, 28, HRESULT, FLOAT, FLOAT, const void *, const void *, int, const void *, UINT32, IUnknown **)(r, x, y, run, text, mode, m, palette, out);
    else if (out) *out = NULL;
    RELEASE(r);
    return hr;
}

/* without the choice of grid fitting and antialiasing, which the older one has not */
static HRESULT STDMETHODCALLTYPE f2_analysis(factory3 *f, const void *run, const void *m, int mode, int measuring, int grid, int aa, FLOAT x, FLOAT y, IUnknown **out)
{
    IUnknown *r = real2(f);
    HRESULT hr;
    if (r) hr = M(r, 30, HRESULT, const void *, const void *, int, int, int, int, FLOAT, FLOAT, IUnknown **)(r, run, m, mode, measuring, grid, aa, x, y, out);
    else hr = M(f->real, 23, HRESULT, const void *, FLOAT, const void *, int, int, FLOAT, FLOAT, IUnknown **)(f->real, run, 1.0f, m, mode, measuring, x, y, out);
    RELEASE(r);
    return hr;
}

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
    (void *)f2_fallback, (void *)no_0,  /* GetSystemFontFallback, CreateFontFallbackBuilder */
    (void *)f2_colours, (void *)no_7,   /* TranslateColorGlyphRun, CreateCustomRenderingParams */
    (void *)f2_analysis,                /* CreateGlyphRunAnalysis */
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
static HRESULT STDMETHODCALLTYPE query(IUnknown *real, REFIID iid, void **out)
{
    HRESULT hr = g_query(real, iid, out);
    factory3 *f;
    if (hr != E_NOINTERFACE || !out || !iid || (!IsEqualGUID(iid, &g_factory3) && !IsEqualGUID(iid, &g_factory2))) return hr;
    if (!(f = HeapAlloc(GetProcessHeap(), 0, sizeof(*f)))) return hr;
    vx_trace("DirectWrite: an IDWriteFactory2/3 in front of Windows' factory");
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
