/* fontset.c - IDWriteFontCollection1, IDWriteFontFamily1, IDWriteFont3,
 * IDWriteFontFace3, IDWriteFontSet, IDWriteFontSetBuilder1,
 * IDWriteFontFaceReference, IDWriteInMemoryFontFileLoader, and font aliasing
 * for dwrvx.dll. */
#include "dwrvx_int.h"

/* ---- LocalizedStrings & StringList helpers --------------------------------- */
typedef struct {
    const void *const *vtbl;
    LONG refs;
    WCHAR *str;
    WCHAR *locale;
} locstr_wrap;

static HRESULT STDMETHODCALLTYPE ls_query(locstr_wrap *l, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!iid || (!IsEqualGUID(iid, &g_iid_unknown) && !IsEqualGUID(iid, &g_iid_locstr))) return E_NOINTERFACE;
    InterlockedIncrement(&l->refs);
    *out = l;
    return S_OK;
}
static ULONG STDMETHODCALLTYPE ls_addref(locstr_wrap *l) { return (ULONG)InterlockedIncrement(&l->refs); }
static ULONG STDMETHODCALLTYPE ls_release(locstr_wrap *l)
{
    LONG n = InterlockedDecrement(&l->refs);
    if (!n) { dw_free(l->str); dw_free(l->locale); dw_free(l); }
    return (ULONG)n;
}
static UINT32 STDMETHODCALLTYPE ls_count(locstr_wrap *l) { return l->str ? 1 : 0; }
static HRESULT STDMETHODCALLTYPE ls_find(locstr_wrap *l, const WCHAR *loc, UINT32 *idx, BOOL *exists)
{
    if (!idx || !exists) return E_POINTER;
    *idx = 0;
    *exists = l->str && loc && !vx_wcsicmp(loc, l->locale ? l->locale : L"en-us");
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE ls_loclen(locstr_wrap *l, UINT32 idx, UINT32 *len)
{
    if (!len) return E_POINTER;
    if (!l->str || idx > 0) return E_INVALIDARG;
    *len = (UINT32)vx_wcslen(l->locale ? l->locale : L"en-us");
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE ls_loc(locstr_wrap *l, UINT32 idx, WCHAR *buf, UINT32 sz)
{
    const WCHAR *src;
    if (!buf) return E_POINTER;
    if (!l->str || idx > 0) return E_INVALIDARG;
    src = l->locale ? l->locale : L"en-us";
    if (sz <= vx_wcslen(src)) return 0x8007007A; /* HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER) */
    vx_wcscpyn(buf, src, sz);
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE ls_strlen(locstr_wrap *l, UINT32 idx, UINT32 *len)
{
    if (!len) return E_POINTER;
    if (!l->str || idx > 0) return E_INVALIDARG;
    *len = (UINT32)vx_wcslen(l->str);
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE ls_str(locstr_wrap *l, UINT32 idx, WCHAR *buf, UINT32 sz)
{
    if (!buf) return E_POINTER;
    if (!l->str || idx > 0) return E_INVALIDARG;
    if (sz <= vx_wcslen(l->str)) return 0x8007007A;
    vx_wcscpyn(buf, l->str, sz);
    return S_OK;
}

static const void *const g_ls_vtbl[9] = {
    (void *)ls_query, (void *)ls_addref, (void *)ls_release,
    (void *)ls_count, (void *)ls_find, (void *)ls_loclen, (void *)ls_loc, (void *)ls_strlen, (void *)ls_str
};

static IDWriteLocalizedStrings *make_locstr(const WCHAR *val)
{
    locstr_wrap *l = dw_zalloc(sizeof(*l));
    if (!l) return NULL;
    l->vtbl = g_ls_vtbl;
    l->refs = 1;
    l->str = val ? dw_wcsdup(val) : NULL;
    l->locale = dw_wcsdup(L"en-us");
    return (IDWriteLocalizedStrings *)l;
}

typedef struct {
    const void *const *vtbl;
    LONG refs;
    UINT32 count;
    WCHAR **items;
} strlist_wrap;

static HRESULT STDMETHODCALLTYPE sl_query(strlist_wrap *s, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!iid || (!IsEqualGUID(iid, &g_iid_unknown) && !IsEqualGUID(iid, &g_iid_strlist))) return E_NOINTERFACE;
    InterlockedIncrement(&s->refs);
    *out = s;
    return S_OK;
}
static ULONG STDMETHODCALLTYPE sl_addref(strlist_wrap *s) { return (ULONG)InterlockedIncrement(&s->refs); }
static ULONG STDMETHODCALLTYPE sl_release(strlist_wrap *s)
{
    LONG n = InterlockedDecrement(&s->refs);
    if (!n) {
        UINT32 i;
        for (i = 0; i < s->count; i++) dw_free(s->items[i]);
        dw_free(s->items);
        dw_free(s);
    }
    return (ULONG)n;
}
static UINT32 STDMETHODCALLTYPE sl_count(strlist_wrap *s) { return s->count; }
static HRESULT STDMETHODCALLTYPE sl_loclen(strlist_wrap *s, UINT32 idx, UINT32 *len)
{
    if (!len) return E_POINTER;
    if (idx >= s->count) return E_INVALIDARG;
    *len = 5; /* "en-us" */
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE sl_loc(strlist_wrap *s, UINT32 idx, WCHAR *buf, UINT32 sz)
{
    if (!buf) return E_POINTER;
    if (idx >= s->count) return E_INVALIDARG;
    if (sz < 6) return 0x8007007A;
    vx_wcscpyn(buf, L"en-us", sz);
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE sl_strlen(strlist_wrap *s, UINT32 idx, UINT32 *len)
{
    if (!len) return E_POINTER;
    if (idx >= s->count) return E_INVALIDARG;
    *len = (UINT32)vx_wcslen(s->items[idx]);
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE sl_str(strlist_wrap *s, UINT32 idx, WCHAR *buf, UINT32 sz)
{
    if (!buf) return E_POINTER;
    if (idx >= s->count) return E_INVALIDARG;
    if (sz <= vx_wcslen(s->items[idx])) return 0x8007007A;
    vx_wcscpyn(buf, s->items[idx], sz);
    return S_OK;
}

static const void *const g_sl_vtbl[8] = {
    (void *)sl_query, (void *)sl_addref, (void *)sl_release,
    (void *)sl_count, (void *)sl_loclen, (void *)sl_loc, (void *)sl_strlen, (void *)sl_str
};

/* ---- Font family aliasing ------------------------------------------------- */
HRESULT dwr_find_family_aliased(IDWriteFontCollection *fc, const WCHAR *name, UINT32 *idx, BOOL *exists, const WCHAR **resolved)
{
    HRESULT hr;
    const vx_font_alias_entry *al;
    if (resolved) *resolved = name;
    if (!fc || !name || !idx || !exists) return E_INVALIDARG;
    hr = fc->lpVtbl->FindFamilyName(fc, name, idx, exists);
    if (SUCCEEDED(hr) && *exists) return hr;
    al = vx_find_font_alias(name);
    if (!al) return hr;
    if (al->fallback1 && SUCCEEDED(fc->lpVtbl->FindFamilyName(fc, al->fallback1, idx, exists)) && *exists) {
        if (resolved) *resolved = al->fallback1;
        return S_OK;
    }
    if (al->fallback2 && SUCCEEDED(fc->lpVtbl->FindFamilyName(fc, al->fallback2, idx, exists)) && *exists) {
        if (resolved) *resolved = al->fallback2;
        return S_OK;
    }
    return hr;
}

/* ---- IDWriteFontFace3 wrapper --------------------------------------------- */
typedef struct {
    const void *const *vtbl;
    LONG refs;
    factory_wrap *fac;
    IDWriteFontFace *real;
    IDWriteFontFace1 *real1;
    IDWriteFontFace2 *real2;
    IDWriteFont *font;
    WCHAR *family;
    WCHAR *face;
} fface3_wrap;

static const void *const g_fface3_vtbl[49];

static HRESULT STDMETHODCALLTYPE ff3_query(fface3_wrap *w, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!iid) return E_INVALIDARG;
    if (IsEqualGUID(iid, &g_iid_unknown) || IsEqualGUID(iid, &g_iid_fface) ||
        IsEqualGUID(iid, &g_iid_fface1) || IsEqualGUID(iid, &g_iid_fface2) || IsEqualGUID(iid, &g_iid_fface3)) {
        InterlockedIncrement(&w->refs);
        *out = w;
        return S_OK;
    }
    return w->real->lpVtbl->QueryInterface(w->real, iid, out);
}
static ULONG STDMETHODCALLTYPE ff3_addref(fface3_wrap *w) { return (ULONG)InterlockedIncrement(&w->refs); }
static ULONG STDMETHODCALLTYPE ff3_release(fface3_wrap *w)
{
    LONG n = InterlockedDecrement(&w->refs);
    if (!n) {
        DW_RELEASE(w->real2);
        DW_RELEASE(w->real1);
        DW_RELEASE(w->real);
        DW_RELEASE(w->font);
        if (w->fac) ((IUnknown *)w->fac)->lpVtbl->Release((IUnknown *)w->fac);
        dw_free(w->family);
        dw_free(w->face);
        dw_free(w);
    }
    return (ULONG)n;
}
/* Base IDWriteFontFace slots 3..17 */
static DWRITE_FONT_FACE_TYPE STDMETHODCALLTYPE ff3_type(fface3_wrap *w) { return w->real->lpVtbl->GetType(w->real); }
static HRESULT STDMETHODCALLTYPE ff3_files(fface3_wrap *w, UINT32 *n, IDWriteFontFile **f) { return w->real->lpVtbl->GetFiles(w->real, n, f); }
static UINT32 STDMETHODCALLTYPE ff3_index(fface3_wrap *w) { return w->real->lpVtbl->GetIndex(w->real); }
static DWRITE_FONT_SIMULATIONS STDMETHODCALLTYPE ff3_sim(fface3_wrap *w) { return w->real->lpVtbl->GetSimulations(w->real); }
static BOOL STDMETHODCALLTYPE ff3_sym(fface3_wrap *w) { return w->real->lpVtbl->IsSymbolFont(w->real); }
static void STDMETHODCALLTYPE ff3_metrics(fface3_wrap *w, DWRITE_FONT_METRICS *m) { w->real->lpVtbl->GetMetrics(w->real, m); }
static UINT16 STDMETHODCALLTYPE ff3_gcount(fface3_wrap *w) { return w->real->lpVtbl->GetGlyphCount(w->real); }
static HRESULT STDMETHODCALLTYPE ff3_dgmetrics(fface3_wrap *w, const UINT16 *g, UINT32 c, DWRITE_GLYPH_METRICS *m, BOOL sw)
    { return w->real->lpVtbl->GetDesignGlyphMetrics(w->real, g, c, m, sw); }
static HRESULT STDMETHODCALLTYPE ff3_gindices(fface3_wrap *w, const UINT32 *cp, UINT32 c, UINT16 *g)
    { return w->real->lpVtbl->GetGlyphIndices(w->real, cp, c, g); }
static HRESULT STDMETHODCALLTYPE ff3_table(fface3_wrap *w, UINT32 tag, const void **d, UINT32 *sz, void **ctx, BOOL *ex)
    { return w->real->lpVtbl->TryGetFontTable(w->real, tag, d, sz, ctx, ex); }
static void STDMETHODCALLTYPE ff3_reltable(fface3_wrap *w, void *ctx) { w->real->lpVtbl->ReleaseFontTable(w->real, ctx); }
static HRESULT STDMETHODCALLTYPE ff3_outline(fface3_wrap *w, FLOAT sz, const UINT16 *g, const FLOAT *adv, const DWRITE_GLYPH_OFFSET *off, UINT32 c, BOOL sw, BOOL rtl, IDWriteGeometrySink *s)
    { return w->real->lpVtbl->GetGlyphRunOutline(w->real, sz, g, adv, off, c, sw, rtl, s); }
static HRESULT STDMETHODCALLTYPE ff3_recmode(fface3_wrap *w, FLOAT sz, FLOAT dip, DWRITE_MEASURING_MODE m, IDWriteRenderingParams *rp, DWRITE_RENDERING_MODE *rm)
    { return w->real->lpVtbl->GetRecommendedRenderingMode(w->real, sz, dip, m, rp, rm); }
static HRESULT STDMETHODCALLTYPE ff3_gdimetrics(fface3_wrap *w, FLOAT sz, FLOAT dip, const DWRITE_MATRIX *tr, DWRITE_FONT_METRICS *m)
    { return w->real->lpVtbl->GetGdiCompatibleMetrics(w->real, sz, dip, tr, m); }
static HRESULT STDMETHODCALLTYPE ff3_gdigmetrics(fface3_wrap *w, FLOAT sz, FLOAT dip, const DWRITE_MATRIX *tr, BOOL nat, const UINT16 *g, UINT32 c, DWRITE_GLYPH_METRICS *m, BOOL sw)
    { return w->real->lpVtbl->GetGdiCompatibleGlyphMetrics(w->real, sz, dip, tr, nat, g, c, m, sw); }

/* IDWriteFontFace1 slots 18..29 */
static void STDMETHODCALLTYPE ff3_metrics1(fface3_wrap *w, DWRITE_FONT_METRICS1 *m)
{
    DWRITE_FONT_METRICS m0;
    if (w->real1) { w->real1->lpVtbl->GetMetrics(w->real1, m); return; }
    if (!m) return;
    vx_memset(m, 0, sizeof(*m));
    w->real->lpVtbl->GetMetrics(w->real, &m0);
    vx_memcpy(m, &m0, sizeof(m0));
    m->glyphBoxLeft = 0; m->glyphBoxTop = m0.ascent; m->glyphBoxRight = m0.designUnitsPerEm; m->glyphBoxBottom = -m0.descent;
    m->subscriptPositionX = 0; m->subscriptPositionY = -(INT16)(m0.descent / 2);
    m->subscriptSizeX = m->subscriptSizeY = (INT16)(m0.designUnitsPerEm * 2 / 3);
    m->superscriptPositionX = 0; m->superscriptPositionY = (INT16)(m0.ascent / 2);
    m->superscriptSizeX = m->superscriptSizeY = (INT16)(m0.designUnitsPerEm * 2 / 3);
    m->hasTypographicMetrics = FALSE;
}
static HRESULT STDMETHODCALLTYPE ff3_gdimetrics1(fface3_wrap *w, FLOAT sz, FLOAT dip, const DWRITE_MATRIX *tr, DWRITE_FONT_METRICS1 *m)
{
    DWRITE_FONT_METRICS m0;
    HRESULT hr;
    if (w->real1) return w->real1->lpVtbl->GetGdiCompatibleMetrics(w->real1, sz, dip, tr, m);
    if (!m) return E_POINTER;
    hr = w->real->lpVtbl->GetGdiCompatibleMetrics(w->real, sz, dip, tr, &m0);
    if (SUCCEEDED(hr)) { vx_memset(m, 0, sizeof(*m)); vx_memcpy(m, &m0, sizeof(m0)); }
    return hr;
}
static void STDMETHODCALLTYPE ff3_caret(fface3_wrap *w, DWRITE_CARET_METRICS *c)
{
    if (w->real1) { w->real1->lpVtbl->GetCaretMetrics(w->real1, c); return; }
    if (c) { c->slopeRise = 1; c->slopeRun = 0; c->offset = 0; }
}
static HRESULT STDMETHODCALLTYPE ff3_uranges(fface3_wrap *w, UINT32 maxc, DWRITE_UNICODE_RANGE *r, UINT32 *c)
{
    if (w->real1) return w->real1->lpVtbl->GetUnicodeRanges(w->real1, maxc, r, c);
    if (c) *c = 0;
    return E_NOTIMPL;
}
static BOOL STDMETHODCALLTYPE ff3_mono(fface3_wrap *w) { return w->real1 ? w->real1->lpVtbl->IsMonospacedFont(w->real1) : FALSE; }
static HRESULT STDMETHODCALLTYPE ff3_advances(fface3_wrap *w, UINT32 n, const UINT16 *g, INT32 *adv, BOOL sw)
{
    DWRITE_GLYPH_METRICS *m;
    UINT32 i;
    HRESULT hr;
    if (w->real1) return w->real1->lpVtbl->GetDesignGlyphAdvances(w->real1, n, g, adv, sw);
    if (!n) return S_OK;
    if (!g || !adv) return E_POINTER;
    m = dw_alloc(n * sizeof(*m));
    if (!m) return E_OUTOFMEMORY;
    hr = w->real->lpVtbl->GetDesignGlyphMetrics(w->real, g, n, m, sw);
    if (SUCCEEDED(hr)) for (i = 0; i < n; i++) adv[i] = sw ? m[i].advanceHeight : m[i].advanceWidth;
    dw_free(m);
    return hr;
}
static HRESULT STDMETHODCALLTYPE ff3_gdiadvances(fface3_wrap *w, FLOAT sz, FLOAT dip, const DWRITE_MATRIX *tr, BOOL nat, BOOL sw, UINT32 n, const UINT16 *g, INT32 *adv)
{
    DWRITE_GLYPH_METRICS *m;
    UINT32 i;
    HRESULT hr;
    if (w->real1) return w->real1->lpVtbl->GetGdiCompatibleGlyphAdvances(w->real1, sz, dip, tr, nat, sw, n, g, adv);
    if (!n) return S_OK;
    if (!g || !adv) return E_POINTER;
    m = dw_alloc(n * sizeof(*m));
    if (!m) return E_OUTOFMEMORY;
    hr = w->real->lpVtbl->GetGdiCompatibleGlyphMetrics(w->real, sz, dip, tr, nat, g, n, m, sw);
    if (SUCCEEDED(hr)) for (i = 0; i < n; i++) adv[i] = sw ? m[i].advanceHeight : m[i].advanceWidth;
    dw_free(m);
    return hr;
}
static HRESULT STDMETHODCALLTYPE ff3_kern(fface3_wrap *w, UINT32 n, const UINT16 *g, INT32 *adj)
{
    if (w->real1) return w->real1->lpVtbl->GetKerningPairAdjustments(w->real1, n, g, adj);
    if (adj && n) vx_memset(adj, 0, n * sizeof(INT32));
    return S_OK;
}
static BOOL STDMETHODCALLTYPE ff3_haskern(fface3_wrap *w) { return w->real1 ? w->real1->lpVtbl->HasKerningPairs(w->real1) : FALSE; }
static HRESULT STDMETHODCALLTYPE ff3_recmode1(fface3_wrap *w, FLOAT sz, FLOAT dx, FLOAT dy, const DWRITE_MATRIX *tr, BOOL sw, DWRITE_OUTLINE_THRESHOLD th, DWRITE_MEASURING_MODE mm, DWRITE_RENDERING_MODE *rm)
{
    if (w->real1) return w->real1->lpVtbl->GetRecommendedRenderingMode(w->real1, sz, dx, dy, tr, sw, th, mm, rm);
    return w->real->lpVtbl->GetRecommendedRenderingMode(w->real, sz, dy > 0 ? dy / 96.0f : 1.0f, mm, NULL, rm);
}
static HRESULT STDMETHODCALLTYPE ff3_vert(fface3_wrap *w, UINT32 n, const UINT16 *nom, UINT16 *vert)
{
    if (w->real1) return w->real1->lpVtbl->GetVerticalGlyphVariants(w->real1, n, nom, vert);
    if (nom && vert && n) vx_memcpy(vert, nom, n * sizeof(UINT16));
    return S_OK;
}
static BOOL STDMETHODCALLTYPE ff3_hasvert(fface3_wrap *w) { return w->real1 ? w->real1->lpVtbl->HasVerticalGlyphVariants(w->real1) : FALSE; }

/* IDWriteFontFace2 slots 30..34 */
static BOOL STDMETHODCALLTYPE ff3_iscolor(fface3_wrap *w) { return w->real2 ? w->real2->lpVtbl->IsColorFont(w->real2) : FALSE; }
static UINT32 STDMETHODCALLTYPE ff3_palcount(fface3_wrap *w) { return w->real2 ? w->real2->lpVtbl->GetColorPaletteCount(w->real2) : 0; }
static UINT32 STDMETHODCALLTYPE ff3_palents(fface3_wrap *w) { return w->real2 ? w->real2->lpVtbl->GetPaletteEntryCount(w->real2) : 0; }
static HRESULT STDMETHODCALLTYPE ff3_palvals(fface3_wrap *w, UINT32 p, UINT32 first, UINT32 c, DWRITE_COLOR_F *e)
    { return w->real2 ? w->real2->lpVtbl->GetPaletteEntries(w->real2, p, first, c, e) : 0x8898500C /* DWRITE_E_NOCOLOR */; }
static HRESULT STDMETHODCALLTYPE ff3_recmode2(fface3_wrap *w, FLOAT sz, FLOAT dx, FLOAT dy, const DWRITE_MATRIX *tr, BOOL sw, DWRITE_OUTLINE_THRESHOLD th, DWRITE_MEASURING_MODE mm, IDWriteRenderingParams *rp, DWRITE_RENDERING_MODE *rm, DWRITE_GRID_FIT_MODE *gf)
{
    HRESULT hr;
    if (w->real2) return w->real2->lpVtbl->GetRecommendedRenderingMode(w->real2, sz, dx, dy, tr, sw, th, mm, rp, rm, gf);
    if (gf) *gf = DWRITE_GRID_FIT_MODE_DEFAULT;
    hr = w->real->lpVtbl->GetRecommendedRenderingMode(w->real, sz, dy > 0 ? dy / 96.0f : 1.0f, mm, rp, rm);
    return hr;
}

/* IDWriteFontFace3 slots 35..48 */
static HRESULT STDMETHODCALLTYPE ff3_getref(fface3_wrap *w, IDWriteFontFaceReference **out)
{
    IDWriteFontFile *file = NULL;
    UINT32 n = 1;
    HRESULT hr;
    if (!out) return E_POINTER;
    *out = NULL;
    if (FAILED(hr = w->real->lpVtbl->GetFiles(w->real, &n, &file)) || !file) return FAILED(hr) ? hr : E_FAIL;
    hr = dwr_make_ffref(w->fac, file, w->real->lpVtbl->GetIndex(w->real), w->real->lpVtbl->GetSimulations(w->real),
                        w->font, w->family, NULL, w->face, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STRETCH_NORMAL, DWRITE_FONT_STYLE_NORMAL, out);
    DW_RELEASE(file);
    return hr;
}
static void STDMETHODCALLTYPE ff3_panose(fface3_wrap *w, DWRITE_PANOSE *p)
{
    IDWriteFont1 *f1 = NULL;
    if (!p) return;
    vx_memset(p, 0, sizeof(*p));
    if (w->font && SUCCEEDED(w->font->lpVtbl->QueryInterface(w->font, &g_iid_font1, (void **)&f1))) {
        f1->lpVtbl->GetPanose(f1, p);
        DW_RELEASE(f1);
    }
}
static DWRITE_FONT_WEIGHT STDMETHODCALLTYPE ff3_weight(fface3_wrap *w)
    { return w->font ? w->font->lpVtbl->GetWeight(w->font) : DWRITE_FONT_WEIGHT_NORMAL; }
static DWRITE_FONT_STRETCH STDMETHODCALLTYPE ff3_stretch(fface3_wrap *w)
    { return w->font ? w->font->lpVtbl->GetStretch(w->font) : DWRITE_FONT_STRETCH_NORMAL; }
static DWRITE_FONT_STYLE STDMETHODCALLTYPE ff3_style(fface3_wrap *w)
    { return w->font ? w->font->lpVtbl->GetStyle(w->font) : DWRITE_FONT_STYLE_NORMAL; }
static HRESULT STDMETHODCALLTYPE ff3_famnames(fface3_wrap *w, IDWriteLocalizedStrings **out)
{
    IDWriteFontFamily *fam = NULL;
    HRESULT hr;
    if (!out) return E_POINTER;
    *out = NULL;
    if (w->font && SUCCEEDED(w->font->lpVtbl->GetFontFamily(w->font, &fam)) && fam) {
        hr = fam->lpVtbl->GetFamilyNames(fam, out);
        DW_RELEASE(fam);
        return hr;
    }
    *out = make_locstr(w->family ? w->family : L"Segoe UI");
    return *out ? S_OK : E_OUTOFMEMORY;
}
static HRESULT STDMETHODCALLTYPE ff3_facenames(fface3_wrap *w, IDWriteLocalizedStrings **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (w->font) return w->font->lpVtbl->GetFaceNames(w->font, out);
    *out = make_locstr(w->face ? w->face : L"Regular");
    return *out ? S_OK : E_OUTOFMEMORY;
}
static HRESULT STDMETHODCALLTYPE ff3_infostr(fface3_wrap *w, DWRITE_INFORMATIONAL_STRING_ID id, IDWriteLocalizedStrings **out, BOOL *ex)
{
    if (!out || !ex) return E_POINTER;
    *out = NULL;
    *ex = FALSE;
    if (w->font) return w->font->lpVtbl->GetInformationalStrings(w->font, id, out, ex);
    return S_OK;
}
static BOOL STDMETHODCALLTYPE ff3_haschar(fface3_wrap *w, UINT32 cp)
{
    BOOL ex = FALSE;
    UINT16 g = 0;
    if (w->font && SUCCEEDED(w->font->lpVtbl->HasCharacter(w->font, cp, &ex))) return ex;
    if (SUCCEEDED(w->real->lpVtbl->GetGlyphIndices(w->real, &cp, 1, &g))) return g != 0;
    return FALSE;
}
static HRESULT STDMETHODCALLTYPE ff3_recmode3(fface3_wrap *w, FLOAT sz, FLOAT dx, FLOAT dy, const DWRITE_MATRIX *tr, BOOL sw, DWRITE_OUTLINE_THRESHOLD th, DWRITE_MEASURING_MODE mm, IDWriteRenderingParams *rp, DWRITE_RENDERING_MODE1 *rm, DWRITE_GRID_FIT_MODE *gf)
{
    DWRITE_RENDERING_MODE r0 = DWRITE_RENDERING_MODE_DEFAULT;
    HRESULT hr = ff3_recmode2(w, sz, dx, dy, tr, sw, th, mm, rp, &r0, gf);
    if (rm) *rm = (DWRITE_RENDERING_MODE1)r0;
    return hr;
}
static BOOL STDMETHODCALLTYPE ff3_charlocal(fface3_wrap *w, UINT32 cp) { return TRUE; }
static BOOL STDMETHODCALLTYPE ff3_glyphlocal(fface3_wrap *w, UINT16 g) { return TRUE; }
static HRESULT STDMETHODCALLTYPE ff3_charslocal(fface3_wrap *w, const WCHAR *c, UINT32 n, BOOL enq, BOOL *loc)
    { if (!loc) return E_POINTER; *loc = TRUE; return S_OK; }
static HRESULT STDMETHODCALLTYPE ff3_glyphslocal(fface3_wrap *w, const UINT16 *g, UINT32 n, BOOL enq, BOOL *loc)
    { if (!loc) return E_POINTER; *loc = TRUE; return S_OK; }

static const void *const g_fface3_vtbl[49] = {
    (void *)ff3_query, (void *)ff3_addref, (void *)ff3_release,
    (void *)ff3_type, (void *)ff3_files, (void *)ff3_index, (void *)ff3_sim, (void *)ff3_sym,
    (void *)ff3_metrics, (void *)ff3_gcount, (void *)ff3_dgmetrics, (void *)ff3_gindices,
    (void *)ff3_table, (void *)ff3_reltable, (void *)ff3_outline, (void *)ff3_recmode,
    (void *)ff3_gdimetrics, (void *)ff3_gdigmetrics,
    (void *)ff3_metrics1, (void *)ff3_gdimetrics1, (void *)ff3_caret, (void *)ff3_uranges,
    (void *)ff3_mono, (void *)ff3_advances, (void *)ff3_gdiadvances, (void *)ff3_kern,
    (void *)ff3_haskern, (void *)ff3_recmode1, (void *)ff3_vert, (void *)ff3_hasvert,
    (void *)ff3_iscolor, (void *)ff3_palcount, (void *)ff3_palents, (void *)ff3_palvals, (void *)ff3_recmode2,
    (void *)ff3_getref, (void *)ff3_panose, (void *)ff3_weight, (void *)ff3_stretch, (void *)ff3_style,
    (void *)ff3_famnames, (void *)ff3_facenames, (void *)ff3_infostr, (void *)ff3_haschar,
    (void *)ff3_recmode3, (void *)ff3_charlocal, (void *)ff3_glyphlocal, (void *)ff3_charslocal, (void *)ff3_glyphslocal
};

HRESULT dwr_wrap_fface3(factory_wrap *fac, IDWriteFontFace *base, IDWriteFontFace3 **out)
{
    fface3_wrap *w;
    IDWriteFontCollection *fc = NULL;
    if (!out) return E_POINTER;
    *out = NULL;
    if (!base) return E_INVALIDARG;
    if (*(const void **)base == g_fface3_vtbl) {
        base->lpVtbl->AddRef(base);
        *out = (IDWriteFontFace3 *)base;
        return S_OK;
    }
    w = dw_zalloc(sizeof(*w));
    if (!w) return E_OUTOFMEMORY;
    w->vtbl = g_fface3_vtbl;
    w->refs = 1;
    w->fac = fac;
    if (fac) ((IUnknown *)fac)->lpVtbl->AddRef((IUnknown *)fac);
    (w->real = base)->lpVtbl->AddRef(base);
    base->lpVtbl->QueryInterface(base, &g_iid_fface1, (void **)&w->real1);
    base->lpVtbl->QueryInterface(base, &g_iid_fface2, (void **)&w->real2);
    if (fac && SUCCEEDED(fac->real->lpVtbl->GetSystemFontCollection(fac->real, &fc, FALSE)) && fc) {
        fc->lpVtbl->GetFontFromFontFace(fc, base, &w->font);
        DW_RELEASE(fc);
    }
    *out = (IDWriteFontFace3 *)w;
    return S_OK;
}

/* ---- IDWriteFontFaceReference wrapper ------------------------------------- */
typedef struct {
    const void *const *vtbl;
    LONG refs;
    factory_wrap *fac;
    IDWriteFactory *raw_fac;
    IDWriteFontFile *file;
    UINT32 index;
    DWRITE_FONT_SIMULATIONS sim;
    IDWriteFont *font;
    WCHAR *family;
    WCHAR *full;
    WCHAR *face;
    DWRITE_FONT_WEIGHT weight;
    DWRITE_FONT_STRETCH stretch;
    DWRITE_FONT_STYLE style;
} ffref_wrap;

static const void *const g_ffref_vtbl[17];

static HRESULT STDMETHODCALLTYPE fr_query(ffref_wrap *r, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!iid || (!IsEqualGUID(iid, &g_iid_unknown) && !IsEqualGUID(iid, &g_iid_ffref))) return E_NOINTERFACE;
    InterlockedIncrement(&r->refs);
    *out = r;
    return S_OK;
}
static ULONG STDMETHODCALLTYPE fr_addref(ffref_wrap *r) { return (ULONG)InterlockedIncrement(&r->refs); }
static ULONG STDMETHODCALLTYPE fr_release(ffref_wrap *r)
{
    LONG n = InterlockedDecrement(&r->refs);
    if (!n) {
        DW_RELEASE(r->file);
        DW_RELEASE(r->font);
        DW_RELEASE(r->raw_fac);
        if (r->fac) ((IUnknown *)r->fac)->lpVtbl->Release((IUnknown *)r->fac);
        dw_free(r->family);
        dw_free(r->full);
        dw_free(r->face);
        dw_free(r);
    }
    return (ULONG)n;
}
static HRESULT STDMETHODCALLTYPE fr_create_sim(ffref_wrap *r, DWRITE_FONT_SIMULATIONS sim, IDWriteFontFace3 **out)
{
    static const DWRITE_FONT_FACE_TYPE types[] = {
        DWRITE_FONT_FACE_TYPE_TRUETYPE, DWRITE_FONT_FACE_TYPE_OPENTYPE_COLLECTION,
        DWRITE_FONT_FACE_TYPE_CFF, DWRITE_FONT_FACE_TYPE_TYPE1
    };
    IDWriteFontFace *base = NULL;
    HRESULT hr = E_FAIL;
    UINT i;
    if (!out) return E_POINTER;
    *out = NULL;
    if (r->font && sim == r->font->lpVtbl->GetSimulations(r->font))
        hr = r->font->lpVtbl->CreateFontFace(r->font, &base);
    if ((FAILED(hr) || !base) && r->file && (r->fac || r->raw_fac)) {
        IDWriteFactory *raw = r->fac ? r->fac->real : r->raw_fac;
        for (i = 0; i < sizeof(types) / sizeof(types[0]); i++) {
            hr = raw->lpVtbl->CreateFontFace(raw, types[i], 1, &r->file, r->index, sim, &base);
            if (SUCCEEDED(hr) && base) break;
        }
    }
    if (FAILED(hr) || !base) return FAILED(hr) ? hr : E_FAIL;
    hr = dwr_wrap_fface3(r->fac, base, out);
    if (SUCCEEDED(hr) && *out) {
        fface3_wrap *w = (fface3_wrap *)*out;
        if (!w->font && r->font) (w->font = r->font)->lpVtbl->AddRef(r->font);
        if (!w->family && r->family) w->family = dw_wcsdup(r->family);
        if (!w->face && r->face) w->face = dw_wcsdup(r->face);
    }
    DW_RELEASE(base);
    return hr;
}
IDWriteFontFace *dwr_unwrap_fface(IDWriteFontFace *face)
{
    if (face && *(const void **)face == g_fface3_vtbl) return ((fface3_wrap *)face)->real;
    return face;
}
static HRESULT STDMETHODCALLTYPE fr_create(ffref_wrap *r, IDWriteFontFace3 **out) { return fr_create_sim(r, r->sim, out); }
static BOOL STDMETHODCALLTYPE fr_equals(ffref_wrap *r, IDWriteFontFaceReference *other)
{
    ffref_wrap *o;
    if (!other) return FALSE;
    if (other == (IDWriteFontFaceReference *)r) return TRUE;
    if (*(const void **)other != g_ffref_vtbl) return FALSE;
    o = (ffref_wrap *)other;
    return r->file == o->file && r->index == o->index && r->sim == o->sim;
}
static UINT32 STDMETHODCALLTYPE fr_index(ffref_wrap *r) { return r->index; }
static DWRITE_FONT_SIMULATIONS STDMETHODCALLTYPE fr_sim(ffref_wrap *r) { return r->sim; }
static HRESULT STDMETHODCALLTYPE fr_file(ffref_wrap *r, IDWriteFontFile **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!r->file) return E_FAIL;
    (*out = r->file)->lpVtbl->AddRef(r->file);
    return S_OK;
}
static UINT64 STDMETHODCALLTYPE fr_filesize(ffref_wrap *r)
{
    const void *key = NULL;
    UINT32 ksz = 0;
    IDWriteFontFileLoader *ldr = NULL;
    IDWriteFontFileStream *stm = NULL;
    UINT64 sz = 0;
    if (r->file && SUCCEEDED(r->file->lpVtbl->GetReferenceKey(r->file, &key, &ksz)) &&
        SUCCEEDED(r->file->lpVtbl->GetLoader(r->file, &ldr)) && ldr) {
        if (SUCCEEDED(ldr->lpVtbl->CreateStreamFromKey(ldr, key, ksz, &stm)) && stm) {
            stm->lpVtbl->GetFileSize(stm, &sz);
            DW_RELEASE(stm);
        }
        DW_RELEASE(ldr);
    }
    return sz;
}
static HRESULT STDMETHODCALLTYPE fr_filetime(ffref_wrap *r, FILETIME *ft)
{
    const void *key = NULL;
    UINT32 ksz = 0;
    IDWriteFontFileLoader *ldr = NULL;
    IDWriteFontFileStream *stm = NULL;
    UINT64 wt = 0;
    HRESULT hr = E_FAIL;
    if (!ft) return E_POINTER;
    ft->dwLowDateTime = ft->dwHighDateTime = 0;
    if (r->file && SUCCEEDED(r->file->lpVtbl->GetReferenceKey(r->file, &key, &ksz)) &&
        SUCCEEDED(r->file->lpVtbl->GetLoader(r->file, &ldr)) && ldr) {
        if (SUCCEEDED(hr = ldr->lpVtbl->CreateStreamFromKey(ldr, key, ksz, &stm)) && stm) {
            hr = stm->lpVtbl->GetLastWriteTime(stm, &wt);
            if (SUCCEEDED(hr)) {
                ft->dwLowDateTime = (DWORD)wt;
                ft->dwHighDateTime = (DWORD)(wt >> 32);
            }
            DW_RELEASE(stm);
        }
        DW_RELEASE(ldr);
    }
    return hr;
}
static DWRITE_LOCALITY STDMETHODCALLTYPE fr_locality(ffref_wrap *r) { return DWRITE_LOCALITY_LOCAL; }
static HRESULT STDMETHODCALLTYPE fr_enq0(ffref_wrap *r) { return S_OK; }
static HRESULT STDMETHODCALLTYPE fr_enq_ch(ffref_wrap *r, const WCHAR *c, UINT32 n) { return S_OK; }
static HRESULT STDMETHODCALLTYPE fr_enq_gl(ffref_wrap *r, const UINT16 *g, UINT32 n) { return S_OK; }
static HRESULT STDMETHODCALLTYPE fr_enq_fr(ffref_wrap *r, UINT64 o, UINT64 s) { return S_OK; }

static const void *const g_ffref_vtbl[17] = {
    (void *)fr_query, (void *)fr_addref, (void *)fr_release,
    (void *)fr_create, (void *)fr_create_sim, (void *)fr_equals, (void *)fr_index, (void *)fr_sim,
    (void *)fr_file, (void *)fr_filesize, (void *)fr_filesize, (void *)fr_filetime, (void *)fr_locality,
    (void *)fr_enq0, (void *)fr_enq_ch, (void *)fr_enq_gl, (void *)fr_enq_fr
};

HRESULT dwr_make_ffref(factory_wrap *fac, IDWriteFontFile *file, UINT32 index, DWRITE_FONT_SIMULATIONS sim,
                       IDWriteFont *font, const WCHAR *family, const WCHAR *full, const WCHAR *face,
                       DWRITE_FONT_WEIGHT weight, DWRITE_FONT_STRETCH stretch, DWRITE_FONT_STYLE style,
                       IDWriteFontFaceReference **out)
{
    ffref_wrap *r;
    if (!out) return E_POINTER;
    *out = NULL;
    if (!file && !font) return E_INVALIDARG;
    r = dw_zalloc(sizeof(*r));
    if (!r) return E_OUTOFMEMORY;
    r->vtbl = g_ffref_vtbl;
    r->refs = 1;
    r->fac = fac;
    if (fac) ((IUnknown *)fac)->lpVtbl->AddRef((IUnknown *)fac);
    else if (font) {
        IDWriteFontFamily *fam = NULL;
        IDWriteFontCollection *fc = NULL;
        if (SUCCEEDED(font->lpVtbl->GetFontFamily(font, &fam)) && fam) {
            DW_RELEASE(fam);
        }
        (void)fc;
    }
    if (file) (r->file = file)->lpVtbl->AddRef(file);
    r->index = index;
    r->sim = sim;
    if (font) (r->font = font)->lpVtbl->AddRef(font);
    r->family = dw_wcsdup(family);
    r->full = dw_wcsdup(full);
    r->face = dw_wcsdup(face);
    r->weight = weight ? weight : DWRITE_FONT_WEIGHT_NORMAL;
    r->stretch = stretch ? stretch : DWRITE_FONT_STRETCH_NORMAL;
    r->style = style;
    *out = (IDWriteFontFaceReference *)r;
    return S_OK;
}

/* ---- IDWriteFont3 wrapper ------------------------------------------------- */
typedef struct {
    const void *const *vtbl;
    LONG refs;
    factory_wrap *fac;
    IDWriteFont *real;
    IDWriteFont1 *real1;
} font3_wrap;

static HRESULT STDMETHODCALLTYPE fnt3_query(font3_wrap *w, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!iid) return E_INVALIDARG;
    if (IsEqualGUID(iid, &g_iid_unknown) || IsEqualGUID(iid, &g_iid_font) ||
        IsEqualGUID(iid, &g_iid_font1) || IsEqualGUID(iid, &g_iid_font2) || IsEqualGUID(iid, &g_iid_font3)) {
        InterlockedIncrement(&w->refs);
        *out = w;
        return S_OK;
    }
    return w->real->lpVtbl->QueryInterface(w->real, iid, out);
}
static ULONG STDMETHODCALLTYPE fnt3_addref(font3_wrap *w) { return (ULONG)InterlockedIncrement(&w->refs); }
static ULONG STDMETHODCALLTYPE fnt3_release(font3_wrap *w)
{
    LONG n = InterlockedDecrement(&w->refs);
    if (!n) {
        DW_RELEASE(w->real1);
        DW_RELEASE(w->real);
        if (w->fac) ((IUnknown *)w->fac)->lpVtbl->Release((IUnknown *)w->fac);
        dw_free(w);
    }
    return (ULONG)n;
}
static HRESULT STDMETHODCALLTYPE fnt3_fam(font3_wrap *w, IDWriteFontFamily **out) { return w->real->lpVtbl->GetFontFamily(w->real, out); }
static DWRITE_FONT_WEIGHT STDMETHODCALLTYPE fnt3_weight(font3_wrap *w) { return w->real->lpVtbl->GetWeight(w->real); }
static DWRITE_FONT_STRETCH STDMETHODCALLTYPE fnt3_stretch(font3_wrap *w) { return w->real->lpVtbl->GetStretch(w->real); }
static DWRITE_FONT_STYLE STDMETHODCALLTYPE fnt3_style(font3_wrap *w) { return w->real->lpVtbl->GetStyle(w->real); }
static BOOL STDMETHODCALLTYPE fnt3_sym(font3_wrap *w) { return w->real->lpVtbl->IsSymbolFont(w->real); }
static HRESULT STDMETHODCALLTYPE fnt3_faces(font3_wrap *w, IDWriteLocalizedStrings **out) { return w->real->lpVtbl->GetFaceNames(w->real, out); }
static HRESULT STDMETHODCALLTYPE fnt3_info(font3_wrap *w, DWRITE_INFORMATIONAL_STRING_ID id, IDWriteLocalizedStrings **out, BOOL *ex)
    { return w->real->lpVtbl->GetInformationalStrings(w->real, id, out, ex); }
static DWRITE_FONT_SIMULATIONS STDMETHODCALLTYPE fnt3_sim(font3_wrap *w) { return w->real->lpVtbl->GetSimulations(w->real); }
static void STDMETHODCALLTYPE fnt3_metrics0(font3_wrap *w, DWRITE_FONT_METRICS *m) { w->real->lpVtbl->GetMetrics(w->real, m); }
static HRESULT STDMETHODCALLTYPE fnt3_hasch0(font3_wrap *w, UINT32 cp, BOOL *ex) { return w->real->lpVtbl->HasCharacter(w->real, cp, ex); }
static HRESULT STDMETHODCALLTYPE fnt3_mkface0(font3_wrap *w, IDWriteFontFace **out) { return w->real->lpVtbl->CreateFontFace(w->real, out); }
static void STDMETHODCALLTYPE fnt3_metrics1(font3_wrap *w, DWRITE_FONT_METRICS1 *m)
{
    DWRITE_FONT_METRICS m0;
    if (w->real1) { w->real1->lpVtbl->GetMetrics(w->real1, m); return; }
    if (!m) return;
    vx_memset(m, 0, sizeof(*m));
    w->real->lpVtbl->GetMetrics(w->real, &m0);
    vx_memcpy(m, &m0, sizeof(m0));
}
static void STDMETHODCALLTYPE fnt3_panose(font3_wrap *w, DWRITE_PANOSE *p)
{
    if (w->real1) { w->real1->lpVtbl->GetPanose(w->real1, p); return; }
    if (p) vx_memset(p, 0, sizeof(*p));
}
static HRESULT STDMETHODCALLTYPE fnt3_uranges(font3_wrap *w, UINT32 m, DWRITE_UNICODE_RANGE *r, UINT32 *c)
{
    if (w->real1) return w->real1->lpVtbl->GetUnicodeRanges(w->real1, m, r, c);
    if (c) *c = 0;
    return E_NOTIMPL;
}
static BOOL STDMETHODCALLTYPE fnt3_mono(font3_wrap *w) { return w->real1 ? w->real1->lpVtbl->IsMonospacedFont(w->real1) : FALSE; }
static BOOL STDMETHODCALLTYPE fnt3_color(font3_wrap *w) { return FALSE; }
static HRESULT STDMETHODCALLTYPE fnt3_mkface3(font3_wrap *w, IDWriteFontFace3 **out)
{
    IDWriteFontFace *base = NULL;
    HRESULT hr;
    if (!out) return E_POINTER;
    *out = NULL;
    if (FAILED(hr = w->real->lpVtbl->CreateFontFace(w->real, &base)) || !base) return FAILED(hr) ? hr : E_FAIL;
    hr = dwr_wrap_fface3(w->fac, base, out);
    DW_RELEASE(base);
    return hr;
}
static BOOL STDMETHODCALLTYPE fnt3_equals(font3_wrap *w, IDWriteFont *other)
{
    if (!other) return FALSE;
    if (other == (IDWriteFont *)w || other == w->real) return TRUE;
    return FALSE;
}
static HRESULT STDMETHODCALLTYPE fnt3_getref(font3_wrap *w, IDWriteFontFaceReference **out)
{
    IDWriteFontFace *face = NULL;
    IDWriteFontFile *file = NULL;
    UINT32 n = 1;
    HRESULT hr;
    if (!out) return E_POINTER;
    *out = NULL;
    if (FAILED(hr = w->real->lpVtbl->CreateFontFace(w->real, &face)) || !face) return FAILED(hr) ? hr : E_FAIL;
    if (SUCCEEDED(hr = face->lpVtbl->GetFiles(face, &n, &file)) && file) {
        hr = dwr_make_ffref(w->fac, file, face->lpVtbl->GetIndex(face), face->lpVtbl->GetSimulations(face),
                            w->real, NULL, NULL, NULL,
                            w->real->lpVtbl->GetWeight(w->real), w->real->lpVtbl->GetStretch(w->real),
                            w->real->lpVtbl->GetStyle(w->real), out);
        DW_RELEASE(file);
    }
    DW_RELEASE(face);
    return hr;
}
static BOOL STDMETHODCALLTYPE fnt3_hasch3(font3_wrap *w, UINT32 cp)
{
    BOOL ex = FALSE;
    w->real->lpVtbl->HasCharacter(w->real, cp, &ex);
    return ex;
}
static DWRITE_LOCALITY STDMETHODCALLTYPE fnt3_locality(font3_wrap *w) { return DWRITE_LOCALITY_LOCAL; }

static const void *const g_font3_vtbl[24] = {
    (void *)fnt3_query, (void *)fnt3_addref, (void *)fnt3_release,
    (void *)fnt3_fam, (void *)fnt3_weight, (void *)fnt3_stretch, (void *)fnt3_style,
    (void *)fnt3_sym, (void *)fnt3_faces, (void *)fnt3_info, (void *)fnt3_sim,
    (void *)fnt3_metrics0, (void *)fnt3_hasch0, (void *)fnt3_mkface0,
    (void *)fnt3_metrics1, (void *)fnt3_panose, (void *)fnt3_uranges, (void *)fnt3_mono,
    (void *)fnt3_color, (void *)fnt3_mkface3, (void *)fnt3_equals, (void *)fnt3_getref,
    (void *)fnt3_hasch3, (void *)fnt3_locality
};

static HRESULT wrap_font3(factory_wrap *fac, IDWriteFont *base, IDWriteFont3 **out)
{
    font3_wrap *w;
    if (!out) return E_POINTER;
    *out = NULL;
    if (!base) return E_INVALIDARG;
    w = dw_zalloc(sizeof(*w));
    if (!w) return E_OUTOFMEMORY;
    w->vtbl = g_font3_vtbl;
    w->refs = 1;
    w->fac = fac;
    if (fac) ((IUnknown *)fac)->lpVtbl->AddRef((IUnknown *)fac);
    (w->real = base)->lpVtbl->AddRef(base);
    base->lpVtbl->QueryInterface(base, &g_iid_font1, (void **)&w->real1);
    *out = (IDWriteFont3 *)w;
    return S_OK;
}

/* ---- IDWriteFontFamily1 wrapper ------------------------------------------- */
typedef struct {
    const void *const *vtbl;
    const void *const *fl1_vtbl; /* secondary interface for IID_IDWriteFontList1 (9 slots, distinct from IDWriteFontFamily1's 12 slots) */
    LONG refs;
    factory_wrap *fac;
    IDWriteFontFamily *real;
} fam1_wrap;

static HRESULT STDMETHODCALLTYPE fm1_query(fam1_wrap *w, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!iid) return E_INVALIDARG;
    if (IsEqualGUID(iid, &g_iid_unknown) || IsEqualGUID(iid, &g_iid_fl) ||
        IsEqualGUID(iid, &g_iid_ffam) || IsEqualGUID(iid, &g_iid_ffam1)) {
        InterlockedIncrement(&w->refs);
        *out = w;
        return S_OK;
    }
    if (IsEqualGUID(iid, &g_iid_fl1)) {
        InterlockedIncrement(&w->refs);
        *out = &w->fl1_vtbl;
        return S_OK;
    }
    return w->real->lpVtbl->QueryInterface(w->real, iid, out);
}
static ULONG STDMETHODCALLTYPE fm1_addref(fam1_wrap *w) { return (ULONG)InterlockedIncrement(&w->refs); }
static ULONG STDMETHODCALLTYPE fm1_release(fam1_wrap *w)
{
    LONG n = InterlockedDecrement(&w->refs);
    if (!n) {
        DW_RELEASE(w->real);
        if (w->fac) ((IUnknown *)w->fac)->lpVtbl->Release((IUnknown *)w->fac);
        dw_free(w);
    }
    return (ULONG)n;
}
static HRESULT STDMETHODCALLTYPE fm1_col(fam1_wrap *w, IDWriteFontCollection **out) { return w->real->lpVtbl->GetFontCollection(w->real, out); }
static UINT32 STDMETHODCALLTYPE fm1_cnt(fam1_wrap *w) { return w->real->lpVtbl->GetFontCount(w->real); }
static HRESULT STDMETHODCALLTYPE fm1_get0(fam1_wrap *w, UINT32 idx, IDWriteFont **out) { return w->real->lpVtbl->GetFont(w->real, idx, out); }
static HRESULT STDMETHODCALLTYPE fm1_names(fam1_wrap *w, IDWriteLocalizedStrings **out) { return w->real->lpVtbl->GetFamilyNames(w->real, out); }
static HRESULT STDMETHODCALLTYPE fm1_first(fam1_wrap *w, DWRITE_FONT_WEIGHT wt, DWRITE_FONT_STRETCH st, DWRITE_FONT_STYLE sy, IDWriteFont **out)
    { return w->real->lpVtbl->GetFirstMatchingFont(w->real, wt, st, sy, out); }
static HRESULT STDMETHODCALLTYPE fm1_match(fam1_wrap *w, DWRITE_FONT_WEIGHT wt, DWRITE_FONT_STRETCH st, DWRITE_FONT_STYLE sy, IDWriteFontList **out)
    { return w->real->lpVtbl->GetMatchingFonts(w->real, wt, st, sy, out); }
static DWRITE_LOCALITY STDMETHODCALLTYPE fm1_loc(fam1_wrap *w, UINT32 idx) { return DWRITE_LOCALITY_LOCAL; }
static HRESULT STDMETHODCALLTYPE fm1_get3(fam1_wrap *w, UINT32 idx, IDWriteFont3 **out)
{
    IDWriteFont *f = NULL;
    HRESULT hr;
    if (!out) return E_POINTER;
    *out = NULL;
    if (FAILED(hr = w->real->lpVtbl->GetFont(w->real, idx, &f)) || !f) return FAILED(hr) ? hr : E_FAIL;
    hr = wrap_font3(w->fac, f, out);
    DW_RELEASE(f);
    return hr;
}
static HRESULT STDMETHODCALLTYPE fm1_getref(fam1_wrap *w, UINT32 idx, IDWriteFontFaceReference **out)
{
    IDWriteFont *f = NULL;
    IDWriteFontFace *face = NULL;
    IDWriteFontFile *file = NULL;
    UINT32 n = 1;
    HRESULT hr;
    if (!out) return E_POINTER;
    *out = NULL;
    if (FAILED(hr = w->real->lpVtbl->GetFont(w->real, idx, &f)) || !f) return FAILED(hr) ? hr : E_FAIL;
    if (SUCCEEDED(hr = f->lpVtbl->CreateFontFace(f, &face)) && face) {
        if (SUCCEEDED(hr = face->lpVtbl->GetFiles(face, &n, &file)) && file) {
            hr = dwr_make_ffref(w->fac, file, face->lpVtbl->GetIndex(face), face->lpVtbl->GetSimulations(face),
                                f, NULL, NULL, NULL,
                                f->lpVtbl->GetWeight(f), f->lpVtbl->GetStretch(f), f->lpVtbl->GetStyle(f), out);
            DW_RELEASE(file);
        }
        DW_RELEASE(face);
    }
    DW_RELEASE(f);
    return hr;
}

static inline fam1_wrap *fl1_parent(void *p)
{
    return (fam1_wrap *)((BYTE *)p - FIELD_OFFSET(fam1_wrap, fl1_vtbl));
}
static HRESULT STDMETHODCALLTYPE fl1_query(void *p, REFIID iid, void **out) { return fm1_query(fl1_parent(p), iid, out); }
static ULONG   STDMETHODCALLTYPE fl1_addref(void *p) { return fm1_addref(fl1_parent(p)); }
static ULONG   STDMETHODCALLTYPE fl1_release(void *p) { return fm1_release(fl1_parent(p)); }
static HRESULT STDMETHODCALLTYPE fl1_col(void *p, IDWriteFontCollection **out) { return fm1_col(fl1_parent(p), out); }
static UINT32  STDMETHODCALLTYPE fl1_cnt(void *p) { return fm1_cnt(fl1_parent(p)); }
static HRESULT STDMETHODCALLTYPE fl1_get0(void *p, UINT32 idx, IDWriteFont **out) { return fm1_get0(fl1_parent(p), idx, out); }
static DWRITE_LOCALITY STDMETHODCALLTYPE fl1_loc(void *p, UINT32 idx) { return fm1_loc(fl1_parent(p), idx); }
static HRESULT STDMETHODCALLTYPE fl1_get3(void *p, UINT32 idx, IDWriteFont3 **out) { return fm1_get3(fl1_parent(p), idx, out); }
static HRESULT STDMETHODCALLTYPE fl1_getref(void *p, UINT32 idx, IDWriteFontFaceReference **out) { return fm1_getref(fl1_parent(p), idx, out); }

static const void *const g_fl1_vtbl[9] = {
    (void *)fl1_query, (void *)fl1_addref, (void *)fl1_release,
    (void *)fl1_col, (void *)fl1_cnt, (void *)fl1_get0,
    (void *)fl1_loc, (void *)fl1_get3, (void *)fl1_getref
};

static const void *const g_fam1_vtbl[12] = {
    (void *)fm1_query, (void *)fm1_addref, (void *)fm1_release,
    (void *)fm1_col, (void *)fm1_cnt, (void *)fm1_get0, (void *)fm1_names, (void *)fm1_first, (void *)fm1_match,
    (void *)fm1_loc, (void *)fm1_get3, (void *)fm1_getref
};

static HRESULT wrap_fam1(factory_wrap *fac, IDWriteFontFamily *base, IDWriteFontFamily1 **out)
{
    fam1_wrap *w;
    if (!out) return E_POINTER;
    *out = NULL;
    if (!base) return E_INVALIDARG;
    w = dw_zalloc(sizeof(*w));
    if (!w) return E_OUTOFMEMORY;
    w->vtbl = g_fam1_vtbl;
    w->fl1_vtbl = g_fl1_vtbl;
    w->refs = 1;
    w->fac = fac;
    if (fac) ((IUnknown *)fac)->lpVtbl->AddRef((IUnknown *)fac);
    (w->real = base)->lpVtbl->AddRef(base);
    *out = (IDWriteFontFamily1 *)w;
    return S_OK;
}

/* ---- IDWriteFontSet implementation ---------------------------------------- */
typedef struct {
    IDWriteFontFile *file;
    UINT32 index;
    DWRITE_FONT_SIMULATIONS sim;
    IDWriteFont *font;
    WCHAR *family;
    WCHAR *full;
    WCHAR *face;
    DWRITE_FONT_WEIGHT weight;
    DWRITE_FONT_STRETCH stretch;
    DWRITE_FONT_STYLE style;
} fs_entry;

typedef struct {
    const void *const *vtbl;
    LONG refs;
    factory_wrap *fac;
    IDWriteFactory *raw_fac;
    UINT32 count;
    fs_entry *entries;
} fontset_wrap;

static const void *const g_fontset_vtbl[13];

static WCHAR *read_loc_str(IDWriteLocalizedStrings *ls)
{
    UINT32 cnt = 0, idx = 0, len = 0;
    BOOL ex = FALSE;
    WCHAR *buf;
    if (!ls) return NULL;
    cnt = ls->lpVtbl->GetCount(ls);
    if (!cnt) return NULL;
    if (FAILED(ls->lpVtbl->FindLocaleName(ls, L"en-us", &idx, &ex)) || !ex) idx = 0;
    if (FAILED(ls->lpVtbl->GetStringLength(ls, idx, &len))) return NULL;
    buf = dw_alloc((len + 1) * sizeof(WCHAR));
    if (!buf) return NULL;
    if (FAILED(ls->lpVtbl->GetString(ls, idx, buf, len + 1))) { dw_free(buf); return NULL; }
    return buf;
}

static HRESULT STDMETHODCALLTYPE fs_query(fontset_wrap *s, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!iid || (!IsEqualGUID(iid, &g_iid_unknown) && !IsEqualGUID(iid, &g_iid_fontset))) return E_NOINTERFACE;
    InterlockedIncrement(&s->refs);
    *out = s;
    return S_OK;
}
static ULONG STDMETHODCALLTYPE fs_addref(fontset_wrap *s) { return (ULONG)InterlockedIncrement(&s->refs); }
static ULONG STDMETHODCALLTYPE fs_release(fontset_wrap *s)
{
    LONG n = InterlockedDecrement(&s->refs);
    if (!n) {
        UINT32 i;
        for (i = 0; i < s->count; i++) {
            DW_RELEASE(s->entries[i].file);
            DW_RELEASE(s->entries[i].font);
            dw_free(s->entries[i].family);
            dw_free(s->entries[i].full);
            dw_free(s->entries[i].face);
        }
        dw_free(s->entries);
        DW_RELEASE(s->raw_fac);
        if (s->fac) ((IUnknown *)s->fac)->lpVtbl->Release((IUnknown *)s->fac);
        dw_free(s);
    }
    return (ULONG)n;
}
static UINT32 STDMETHODCALLTYPE fs_count(fontset_wrap *s) { return s->count; }
static HRESULT STDMETHODCALLTYPE fs_getref(fontset_wrap *s, UINT32 idx, IDWriteFontFaceReference **out)
{
    fs_entry *e;
    HRESULT hr;
    if (!out) return E_POINTER;
    *out = NULL;
    if (idx >= s->count) return E_INVALIDARG;
    e = &s->entries[idx];
    hr = dwr_make_ffref(s->fac, e->file, e->index, e->sim, e->font, e->family, e->full, e->face,
                          e->weight, e->stretch, e->style, out);
    if (SUCCEEDED(hr) && *out && !s->fac && s->raw_fac)
        (((ffref_wrap *)*out)->raw_fac = s->raw_fac)->lpVtbl->AddRef(s->raw_fac);
    return hr;
}
static HRESULT STDMETHODCALLTYPE fs_findref(fontset_wrap *s, IDWriteFontFaceReference *ref, UINT32 *idx, BOOL *ex)
{
    UINT32 i;
    IDWriteFontFile *f = NULL;
    UINT32 fi;
    if (!idx || !ex) return E_POINTER;
    *idx = 0; *ex = FALSE;
    if (!ref) return E_INVALIDARG;
    if (SUCCEEDED(ref->lpVtbl->GetFontFile(ref, &f)) && f) {
        fi = ref->lpVtbl->GetFontFaceIndex(ref);
        for (i = 0; i < s->count; i++) {
            if (s->entries[i].file == f && s->entries[i].index == fi) {
                *idx = i; *ex = TRUE; break;
            }
        }
        DW_RELEASE(f);
    }
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE fs_findface(fontset_wrap *s, IDWriteFontFace *face, UINT32 *idx, BOOL *ex)
{
    IDWriteFontFace *raw = face;
    IDWriteFontFile *f = NULL;
    UINT32 n = 1, fi, i;
    if (!idx || !ex) return E_POINTER;
    *idx = 0; *ex = FALSE;
    if (!face) return E_INVALIDARG;
    if (*(const void **)face == g_fface3_vtbl) raw = ((fface3_wrap *)face)->real;
    if (SUCCEEDED(raw->lpVtbl->GetFiles(raw, &n, &f)) && f) {
        fi = raw->lpVtbl->GetIndex(raw);
        for (i = 0; i < s->count; i++) {
            if (s->entries[i].file == f && s->entries[i].index == fi) {
                *idx = i; *ex = TRUE; break;
            }
        }
        DW_RELEASE(f);
    }
    return S_OK;
}

static const WCHAR *entry_prop_str(const fs_entry *e, DWRITE_FONT_PROPERTY_ID id)
{
    switch (id) {
    case DWRITE_FONT_PROPERTY_ID_WEIGHT_STRETCH_STYLE_FAMILY_NAME:
    case DWRITE_FONT_PROPERTY_ID_TYPOGRAPHIC_FAMILY_NAME:
    case DWRITE_FONT_PROPERTY_ID_WIN32_FAMILY_NAME:
        return e->family;
    case DWRITE_FONT_PROPERTY_ID_WEIGHT_STRETCH_STYLE_FACE_NAME:
    case DWRITE_FONT_PROPERTY_ID_TYPOGRAPHIC_FACE_NAME:
        return e->face;
    case DWRITE_FONT_PROPERTY_ID_FULL_NAME:
        return e->full ? e->full : e->family;
    case DWRITE_FONT_PROPERTY_ID_POSTSCRIPT_NAME:
        return e->full ? e->full : e->family;
    default:
        return NULL;
    }
}

static HRESULT STDMETHODCALLTYPE fs_props_loc(fontset_wrap *s, DWRITE_FONT_PROPERTY_ID id, const WCHAR *locs, IDWriteStringList **out)
{
    strlist_wrap *sl;
    UINT32 i, j, cap;
    if (!out) return E_POINTER;
    *out = NULL;
    sl = dw_zalloc(sizeof(*sl));
    if (!sl) return E_OUTOFMEMORY;
    sl->vtbl = g_sl_vtbl;
    sl->refs = 1;
    cap = s->count ? s->count : 1;
    sl->items = dw_zalloc(cap * sizeof(WCHAR *));
    if (!sl->items) { dw_free(sl); return E_OUTOFMEMORY; }
    for (i = 0; i < s->count; i++) {
        const WCHAR *v = entry_prop_str(&s->entries[i], id);
        BOOL dup = FALSE;
        if (!v || !*v) continue;
        for (j = 0; j < sl->count; j++) if (!vx_wcsicmp(sl->items[j], v)) { dup = TRUE; break; }
        if (!dup) {
            WCHAR *copy = dw_wcsdup(v);
            if (!copy) { sl_release(sl); return E_OUTOFMEMORY; }
            sl->items[sl->count++] = copy;
        }
    }
    *out = (IDWriteStringList *)sl;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE fs_props(fontset_wrap *s, DWRITE_FONT_PROPERTY_ID id, IDWriteStringList **out)
    { return fs_props_loc(s, id, NULL, out); }
static HRESULT STDMETHODCALLTYPE fs_prop_at(fontset_wrap *s, UINT32 idx, DWRITE_FONT_PROPERTY_ID id, BOOL *ex, IDWriteLocalizedStrings **out)
{
    const WCHAR *v;
    if (!out || !ex) return E_POINTER;
    *out = NULL; *ex = FALSE;
    if (idx >= s->count) return E_INVALIDARG;
    v = entry_prop_str(&s->entries[idx], id);
    if (v && *v) {
        *out = make_locstr(v);
        *ex = *out != NULL;
        return *out ? S_OK : E_OUTOFMEMORY;
    }
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE fs_occ(fontset_wrap *s, const DWRITE_FONT_PROPERTY *p, UINT32 *cnt)
{
    UINT32 i, n = 0;
    if (!p || !cnt) return E_POINTER;
    for (i = 0; i < s->count; i++) {
        const WCHAR *v = entry_prop_str(&s->entries[i], p->propertyId);
        if (v && p->propertyValue && !vx_wcsicmp(v, p->propertyValue)) n++;
    }
    *cnt = n;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE fs_match_props(fontset_wrap *s, const DWRITE_FONT_PROPERTY *props, UINT32 pc, IDWriteFontSet **out)
{
    fontset_wrap *dst;
    UINT32 i, j, cap = 0;
    if (!out) return E_POINTER;
    *out = NULL;
    if (pc && !props) return E_INVALIDARG;
    dst = dw_zalloc(sizeof(*dst));
    if (!dst) return E_OUTOFMEMORY;
    dst->vtbl = g_fontset_vtbl;
    dst->refs = 1;
    if ((dst->fac = s->fac)) ((IUnknown *)s->fac)->lpVtbl->AddRef((IUnknown *)s->fac);
    else if ((dst->raw_fac = s->raw_fac)) s->raw_fac->lpVtbl->AddRef(s->raw_fac);
    cap = s->count ? s->count : 1;
    dst->entries = dw_zalloc(cap * sizeof(fs_entry));
    if (!dst->entries) { fs_release(dst); return E_OUTOFMEMORY; }
    for (i = 0; i < s->count; i++) {
        const fs_entry *e = &s->entries[i];
        BOOL ok = TRUE;
        for (j = 0; j < pc && ok; j++) {
            const WCHAR *v = entry_prop_str(e, props[j].propertyId);
            if (v) {
                const WCHAR *want = props[j].propertyValue;
                const vx_font_alias_entry *al;
                if (!want || !*want) continue;
                if (!vx_wcsicmp(v, want)) continue;
                if ((props[j].propertyId == DWRITE_FONT_PROPERTY_ID_FAMILY_NAME ||
                     props[j].propertyId == DWRITE_FONT_PROPERTY_ID_PREFERRED_FAMILY_NAME ||
                     props[j].propertyId == DWRITE_FONT_PROPERTY_ID_WIN32_FAMILY_NAME) &&
                    (al = vx_find_font_alias(want)) &&
                    ((al->fallback1 && !vx_wcsicmp(v, al->fallback1)) || (al->fallback2 && !vx_wcsicmp(v, al->fallback2))))
                    continue;
                ok = FALSE;
            }
        }
        if (ok) {
            fs_entry *d = &dst->entries[dst->count++];
            *d = *e;
            if (d->file) d->file->lpVtbl->AddRef(d->file);
            if (d->font) d->font->lpVtbl->AddRef(d->font);
            d->family = dw_wcsdup(e->family);
            d->full = dw_wcsdup(e->full);
            d->face = dw_wcsdup(e->face);
        }
    }
    *out = (IDWriteFontSet *)dst;
    return S_OK;
}
static UINT32 font_match_dist(const fs_entry *e, DWRITE_FONT_WEIGHT wt, DWRITE_FONT_STRETCH st, DWRITE_FONT_STYLE sy)
{
    UINT32 d_style = (e->style == sy) ? 0 : ((e->style != DWRITE_FONT_STYLE_NORMAL && sy != DWRITE_FONT_STYLE_NORMAL) ? 1 : 2);
    UINT32 d_stretch = (e->stretch > st) ? (UINT32)(e->stretch - st) : (UINT32)(st - e->stretch);
    UINT32 d_weight = (e->weight > wt) ? (UINT32)(e->weight - wt) : (UINT32)(wt - e->weight);
    return (d_style << 20) | (d_stretch << 12) | (d_weight & 0xFFFu);
}

static HRESULT STDMETHODCALLTYPE fs_match1(fontset_wrap *s, const WCHAR *fam, DWRITE_FONT_WEIGHT wt, DWRITE_FONT_STRETCH st, DWRITE_FONT_STYLE sy, IDWriteFontSet **out)
{
    DWRITE_FONT_PROPERTY prop;
    HRESULT hr;
    fontset_wrap *res;
    UINT32 i, j;
    if (!fam || !*fam) hr = fs_match_props(s, NULL, 0, out);
    else {
        prop.propertyId = DWRITE_FONT_PROPERTY_ID_FAMILY_NAME;
        prop.propertyValue = fam;
        prop.localeName = L"";
        hr = fs_match_props(s, &prop, 1, out);
    }
    if (FAILED(hr) || !out || !*out) return hr;
    /* Sort matching entries by closest (style, stretch, weight) so callers
     * selecting index 0 receive the requested Bold/Italic face instead of Regular. */
    res = (fontset_wrap *)*out;
    for (i = 1; i < res->count; i++) {
        fs_entry tmp = res->entries[i];
        UINT32 dt = font_match_dist(&tmp, wt, st, sy);
        j = i;
        while (j > 0 && font_match_dist(&res->entries[j - 1], wt, st, sy) > dt) {
            res->entries[j] = res->entries[j - 1];
            j--;
        }
        res->entries[j] = tmp;
    }
    return S_OK;
}

static const void *const g_fontset_vtbl[13] = {
    (void *)fs_query, (void *)fs_addref, (void *)fs_release,
    (void *)fs_count, (void *)fs_getref, (void *)fs_findref, (void *)fs_findface,
    (void *)fs_props, (void *)fs_props_loc, (void *)fs_prop_at, (void *)fs_occ,
    (void *)fs_match1, (void *)fs_match_props
};

HRESULT dwr_get_sys_fontset(factory_wrap *fac, IDWriteFontSet **out)
{
    IDWriteFontCollection *fc = NULL;
    fontset_wrap *fs;
    UINT32 nfam, i, j, cap = 64;
    if (!out) return E_POINTER;
    *out = NULL;
    if (!fac) return E_INVALIDARG;
    AcquireSRWLockExclusive(&fac->lock);
    if (fac->cached_fs) {
        (*out = fac->cached_fs)->lpVtbl->AddRef(fac->cached_fs);
        ReleaseSRWLockExclusive(&fac->lock);
        return S_OK;
    }
    ReleaseSRWLockExclusive(&fac->lock);

    if (FAILED(fac->real->lpVtbl->GetSystemFontCollection(fac->real, &fc, FALSE)) || !fc) return E_FAIL;
    fs = dw_zalloc(sizeof(*fs));
    if (!fs) { DW_RELEASE(fc); return E_OUTOFMEMORY; }
    fs->vtbl = g_fontset_vtbl;
    fs->refs = 1;
    fs->entries = dw_zalloc(cap * sizeof(fs_entry));
    if (!fs->entries) { DW_RELEASE(fc); dw_free(fs); return E_OUTOFMEMORY; }
    nfam = fc->lpVtbl->GetFontFamilyCount(fc);
    for (i = 0; i < nfam; i++) {
        IDWriteFontFamily *fam = NULL;
        IDWriteLocalizedStrings *fnames = NULL;
        WCHAR *fam_str = NULL;
        UINT32 nf;
        if (FAILED(fc->lpVtbl->GetFontFamily(fc, i, &fam)) || !fam) continue;
        if (SUCCEEDED(fam->lpVtbl->GetFamilyNames(fam, &fnames)) && fnames) {
            fam_str = read_loc_str(fnames);
            DW_RELEASE(fnames);
        }
        nf = fam->lpVtbl->GetFontCount(fam);
        for (j = 0; j < nf; j++) {
            IDWriteFont *f = NULL;
            IDWriteFontFace *face = NULL;
            IDWriteFontFile *file = NULL;
            IDWriteLocalizedStrings *fcs = NULL, *fulls = NULL;
            BOOL ex = FALSE;
            UINT32 nfiles = 1;
            if (FAILED(fam->lpVtbl->GetFont(fam, j, &f)) || !f) continue;
            if (SUCCEEDED(f->lpVtbl->CreateFontFace(f, &face)) && face) {
                if (SUCCEEDED(face->lpVtbl->GetFiles(face, &nfiles, &file)) && file) {
                    if (fs->count == cap) {
                        fs_entry *ne = HeapReAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, fs->entries, (cap * 2) * sizeof(fs_entry));
                        if (!ne) { DW_RELEASE(file); DW_RELEASE(face); DW_RELEASE(f); break; }
                        fs->entries = ne;
                        cap *= 2;
                    }
                    {
                        fs_entry *e = &fs->entries[fs->count++];
                        e->file = file; /* take ref */
                        e->index = face->lpVtbl->GetIndex(face);
                        e->sim = face->lpVtbl->GetSimulations(face);
                        (e->font = f)->lpVtbl->AddRef(f);
                        e->family = dw_wcsdup(fam_str);
                        if (SUCCEEDED(f->lpVtbl->GetFaceNames(f, &fcs)) && fcs) { e->face = read_loc_str(fcs); DW_RELEASE(fcs); }
                        if (SUCCEEDED(f->lpVtbl->GetInformationalStrings(f, DWRITE_INFORMATIONAL_STRING_FULL_NAME, &fulls, &ex)) && ex && fulls) {
                            e->full = read_loc_str(fulls);
                            DW_RELEASE(fulls);
                        }
                        e->weight = f->lpVtbl->GetWeight(f);
                        e->stretch = f->lpVtbl->GetStretch(f);
                        e->style = f->lpVtbl->GetStyle(f);
                    }
                }
                DW_RELEASE(face);
            }
            DW_RELEASE(f);
        }
        dw_free(fam_str);
        DW_RELEASE(fam);
    }
    DW_RELEASE(fc);

    AcquireSRWLockExclusive(&fac->lock);
    if (fac->cached_fs) {
        (*out = fac->cached_fs)->lpVtbl->AddRef(fac->cached_fs);
        ReleaseSRWLockExclusive(&fac->lock);
        fs_release(fs);
        return S_OK;
    }
    /* Avoid fac<->fs reference cycle: fs->fac is NULL for cached_fs; hold raw_fac instead */
    fs->fac = NULL;
    (fs->raw_fac = fac->real)->lpVtbl->AddRef(fac->real);
    fac->cached_fs = (IDWriteFontSet *)fs;
    (*out = (IDWriteFontSet *)fs)->lpVtbl->AddRef((IDWriteFontSet *)fs);
    ReleaseSRWLockExclusive(&fac->lock);
    return S_OK;
}

/* ---- IDWriteFontSetBuilder1 implementation -------------------------------- */
typedef struct {
    const void *const *vtbl;
    LONG refs;
    factory_wrap *fac;
    UINT32 count, cap;
    fs_entry *entries;
} fsbuilder_wrap;

static HRESULT STDMETHODCALLTYPE fsb_query(fsbuilder_wrap *b, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!iid || (!IsEqualGUID(iid, &g_iid_unknown) && !IsEqualGUID(iid, &g_iid_fsbuilder) && !IsEqualGUID(iid, &g_iid_fsbuilder1)))
        return E_NOINTERFACE;
    InterlockedIncrement(&b->refs);
    *out = b;
    return S_OK;
}
static ULONG STDMETHODCALLTYPE fsb_addref(fsbuilder_wrap *b) { return (ULONG)InterlockedIncrement(&b->refs); }
static ULONG STDMETHODCALLTYPE fsb_release(fsbuilder_wrap *b)
{
    LONG n = InterlockedDecrement(&b->refs);
    if (!n) {
        UINT32 i;
        for (i = 0; i < b->count; i++) {
            DW_RELEASE(b->entries[i].file);
            DW_RELEASE(b->entries[i].font);
            dw_free(b->entries[i].family);
            dw_free(b->entries[i].full);
            dw_free(b->entries[i].face);
        }
        dw_free(b->entries);
        if (b->fac) ((IUnknown *)b->fac)->lpVtbl->Release((IUnknown *)b->fac);
        dw_free(b);
    }
    return (ULONG)n;
}
static HRESULT fsb_grow(fsbuilder_wrap *b)
{
    if (b->count < b->cap) return S_OK;
    UINT32 nc = b->cap ? b->cap * 2 : 16;
    fs_entry *ne = b->entries ? HeapReAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, b->entries, nc * sizeof(fs_entry))
                              : dw_zalloc(nc * sizeof(fs_entry));
    if (!ne) return E_OUTOFMEMORY;
    b->entries = ne;
    b->cap = nc;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE fsb_addref_props(fsbuilder_wrap *b, IDWriteFontFaceReference *ref, const DWRITE_FONT_PROPERTY *props, UINT32 pc)
{
    HRESULT hr;
    IDWriteFontFile *f = NULL;
    fs_entry *e;
    UINT32 i;
    if (!ref) return E_INVALIDARG;
    if (pc && !props) return E_INVALIDARG;
    if (FAILED(hr = fsb_grow(b))) return hr;
    e = &b->entries[b->count];
    vx_memset(e, 0, sizeof(*e));
    if (SUCCEEDED(ref->lpVtbl->GetFontFile(ref, &f)) && f) e->file = f;
    e->index = ref->lpVtbl->GetFontFaceIndex(ref);
    e->sim = ref->lpVtbl->GetSimulations(ref);
    e->weight = DWRITE_FONT_WEIGHT_NORMAL;
    e->stretch = DWRITE_FONT_STRETCH_NORMAL;
    e->style = DWRITE_FONT_STYLE_NORMAL;
    if (*(const void **)ref == g_ffref_vtbl) {
        ffref_wrap *r = (ffref_wrap *)ref;
        if (r->font) (e->font = r->font)->lpVtbl->AddRef(r->font);
        if (r->family) e->family = dw_wcsdup(r->family);
        if (r->full) e->full = dw_wcsdup(r->full);
        if (r->face) e->face = dw_wcsdup(r->face);
        e->weight = r->weight;
        e->stretch = r->stretch;
        e->style = r->style;
    }
    for (i = 0; i < pc; i++) {
        if (props[i].propertyId == DWRITE_FONT_PROPERTY_ID_FAMILY_NAME ||
            props[i].propertyId == DWRITE_FONT_PROPERTY_ID_PREFERRED_FAMILY_NAME) {
            dw_free(e->family); e->family = dw_wcsdup(props[i].propertyValue);
        }
        if (props[i].propertyId == DWRITE_FONT_PROPERTY_ID_FULL_NAME) {
            dw_free(e->full); e->full = dw_wcsdup(props[i].propertyValue);
        }
        if (props[i].propertyId == DWRITE_FONT_PROPERTY_ID_FACE_NAME) {
            dw_free(e->face); e->face = dw_wcsdup(props[i].propertyValue);
        }
    }
    b->count++;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE fsb_addref_plain(fsbuilder_wrap *b, IDWriteFontFaceReference *ref)
    { return fsb_addref_props(b, ref, NULL, 0); }
static HRESULT STDMETHODCALLTYPE fsb_addset(fsbuilder_wrap *b, IDWriteFontSet *fs)
{
    UINT32 n, i;
    HRESULT hr = S_OK;
    if (!fs) return E_INVALIDARG;
    n = fs->lpVtbl->GetFontCount(fs);
    for (i = 0; i < n && SUCCEEDED(hr); i++) {
        IDWriteFontFaceReference *ref = NULL;
        if (SUCCEEDED(hr = fs->lpVtbl->GetFontFaceReference(fs, i, &ref)) && ref) {
            hr = fsb_addref_plain(b, ref);
            DW_RELEASE(ref);
        }
    }
    return hr;
}
static HRESULT STDMETHODCALLTYPE fsb_create(fsbuilder_wrap *b, IDWriteFontSet **out)
{
    fontset_wrap *fs;
    UINT32 i;
    if (!out) return E_POINTER;
    *out = NULL;
    fs = dw_zalloc(sizeof(*fs));
    if (!fs) return E_OUTOFMEMORY;
    fs->vtbl = g_fontset_vtbl;
    fs->refs = 1;
    if ((fs->fac = b->fac)) ((IUnknown *)b->fac)->lpVtbl->AddRef((IUnknown *)b->fac);
    fs->count = b->count;
    fs->entries = dw_zalloc((b->count ? b->count : 1) * sizeof(fs_entry));
    if (!fs->entries) { fs_release(fs); return E_OUTOFMEMORY; }
    for (i = 0; i < b->count; i++) {
        fs->entries[i] = b->entries[i];
        if (fs->entries[i].file) fs->entries[i].file->lpVtbl->AddRef(fs->entries[i].file);
        if (fs->entries[i].font) fs->entries[i].font->lpVtbl->AddRef(fs->entries[i].font);
        fs->entries[i].family = dw_wcsdup(b->entries[i].family);
        fs->entries[i].full = dw_wcsdup(b->entries[i].full);
        fs->entries[i].face = dw_wcsdup(b->entries[i].face);
    }
    *out = (IDWriteFontSet *)fs;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE fsb_addfile(fsbuilder_wrap *b, IDWriteFontFile *file)
{
    IDWriteFontFaceReference *ref = NULL;
    HRESULT hr;
    if (!file) return E_INVALIDARG;
    hr = dwr_make_ffref(b->fac, file, 0, DWRITE_FONT_SIMULATIONS_NONE, NULL, NULL, NULL, NULL,
                        DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STRETCH_NORMAL, DWRITE_FONT_STYLE_NORMAL, &ref);
    if (SUCCEEDED(hr) && ref) {
        hr = fsb_addref_plain(b, ref);
        DW_RELEASE(ref);
    }
    return hr;
}

static const void *const g_fsbuilder_vtbl[8] = {
    (void *)fsb_query, (void *)fsb_addref, (void *)fsb_release,
    (void *)fsb_addref_props, (void *)fsb_addref_plain, (void *)fsb_addset, (void *)fsb_create, (void *)fsb_addfile
};

HRESULT dwr_create_fsbuilder(factory_wrap *fac, IDWriteFontSetBuilder1 **out)
{
    fsbuilder_wrap *b;
    if (!out) return E_POINTER;
    *out = NULL;
    b = dw_zalloc(sizeof(*b));
    if (!b) return E_OUTOFMEMORY;
    b->vtbl = g_fsbuilder_vtbl;
    b->refs = 1;
    if ((b->fac = fac)) ((IUnknown *)fac)->lpVtbl->AddRef((IUnknown *)fac);
    *out = (IDWriteFontSetBuilder1 *)b;
    return S_OK;
}

/* ---- IDWriteFontCollection1 wrapper --------------------------------------- */
typedef struct {
    const void *const *vtbl;
    LONG refs;
    factory_wrap *fac;
    IDWriteFontCollection *real;
    IDWriteFontSet *fs;
} fc1_wrap;

static HRESULT STDMETHODCALLTYPE fc1_query(fc1_wrap *c, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!iid) return E_INVALIDARG;
    if (IsEqualGUID(iid, &g_iid_unknown) || IsEqualGUID(iid, &g_iid_fc) || IsEqualGUID(iid, &g_iid_fc1)) {
        InterlockedIncrement(&c->refs);
        *out = c;
        return S_OK;
    }
    return c->real ? c->real->lpVtbl->QueryInterface(c->real, iid, out) : E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE fc1_addref(fc1_wrap *c) { return (ULONG)InterlockedIncrement(&c->refs); }
static ULONG STDMETHODCALLTYPE fc1_release(fc1_wrap *c)
{
    LONG n = InterlockedDecrement(&c->refs);
    if (!n) {
        DW_RELEASE(c->real);
        DW_RELEASE(c->fs);
        if (c->fac) ((IUnknown *)c->fac)->lpVtbl->Release((IUnknown *)c->fac);
        dw_free(c);
    }
    return (ULONG)n;
}
static UINT32 STDMETHODCALLTYPE fc1_count(fc1_wrap *c)
{
    if (c->real) return c->real->lpVtbl->GetFontFamilyCount(c->real);
    return 0;
}
static HRESULT STDMETHODCALLTYPE fc1_getfam0(fc1_wrap *c, UINT32 idx, IDWriteFontFamily **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!c->real) return E_NOTIMPL;
    return c->real->lpVtbl->GetFontFamily(c->real, idx, out);
}
static HRESULT STDMETHODCALLTYPE fc1_find(fc1_wrap *c, const WCHAR *name, UINT32 *idx, BOOL *ex)
{
    if (!c->real) {
        if (idx) *idx = 0;
        if (ex) *ex = FALSE;
        return S_OK;
    }
    return dwr_find_family_aliased(c->real, name, idx, ex, NULL);
}
static HRESULT STDMETHODCALLTYPE fc1_fromface(fc1_wrap *c, IDWriteFontFace *face, IDWriteFont **out)
{
    IDWriteFontFace *raw = face;
    if (!out) return E_POINTER;
    *out = NULL;
    if (!c->real || !face) return E_INVALIDARG;
    raw = dwr_unwrap_fface(face);
    return c->real->lpVtbl->GetFontFromFontFace(c->real, raw, out);
}
static const void *const g_fc1_vtbl[9];
IDWriteFontCollection *dwr_unwrap_fc(IDWriteFontCollection *fc)
{
    if (fc && *(const void **)fc == g_fc1_vtbl) return ((fc1_wrap *)fc)->real;
    return fc;
}
static HRESULT STDMETHODCALLTYPE fc1_getfs(fc1_wrap *c, IDWriteFontSet **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (c->fs) { (*out = c->fs)->lpVtbl->AddRef(c->fs); return S_OK; }
    return dwr_get_sys_fontset(c->fac, out);
}
static HRESULT STDMETHODCALLTYPE fc1_getfam1(fc1_wrap *c, UINT32 idx, IDWriteFontFamily1 **out)
{
    IDWriteFontFamily *fam = NULL;
    HRESULT hr;
    if (!out) return E_POINTER;
    *out = NULL;
    if (!c->real) return E_NOTIMPL;
    if (FAILED(hr = c->real->lpVtbl->GetFontFamily(c->real, idx, &fam)) || !fam) return FAILED(hr) ? hr : E_FAIL;
    hr = wrap_fam1(c->fac, fam, out);
    DW_RELEASE(fam);
    return hr;
}

static const void *const g_fc1_vtbl[9] = {
    (void *)fc1_query, (void *)fc1_addref, (void *)fc1_release,
    (void *)fc1_count, (void *)fc1_getfam0, (void *)fc1_find, (void *)fc1_fromface,
    (void *)fc1_getfs, (void *)fc1_getfam1
};

HRESULT dwr_wrap_fc1(factory_wrap *fac, IDWriteFontCollection *base, IDWriteFontCollection1 **out)
{
    fc1_wrap *c;
    if (!out) return E_POINTER;
    *out = NULL;
    if (!base) return E_INVALIDARG;
    c = dw_zalloc(sizeof(*c));
    if (!c) return E_OUTOFMEMORY;
    c->vtbl = g_fc1_vtbl;
    c->refs = 1;
    if ((c->fac = fac)) ((IUnknown *)fac)->lpVtbl->AddRef((IUnknown *)fac);
    (c->real = base)->lpVtbl->AddRef(base);
    *out = (IDWriteFontCollection1 *)c;
    return S_OK;
}

/* Custom IDWriteFontCollectionLoader + IDWriteFontFileEnumerator so
 * CreateFontCollectionFromFontSet actually exposes in-memory / custom font
 * files added via IDWriteFontSetBuilder1::AddFontFile instead of returning
 * the system font collection. */
static const GUID g_iid_fc_loader = { 0xcca920e4, 0x52f0, 0x492b, { 0xbf, 0xa8, 0x29, 0xc7, 0x2e, 0xe0, 0xa4, 0x68 } };
static const GUID g_iid_ff_enum   = { 0x72755049, 0x5ff7, 0x435d, { 0x83, 0x48, 0x4b, 0xe9, 0x7c, 0xfa, 0x6c, 0x7c } };

typedef struct {
    const void *const *vtbl;
    LONG refs;
    IDWriteFontFile **files;
    UINT32 count;
    UINT32 cur;
} fs_enum_obj;

static HRESULT STDMETHODCALLTYPE fse_query(fs_enum_obj *e, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!iid) return E_INVALIDARG;
    if (IsEqualGUID(iid, &g_iid_unknown) || IsEqualGUID(iid, &g_iid_ff_enum)) {
        InterlockedIncrement(&e->refs);
        *out = e;
        return S_OK;
    }
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE fse_addref(fs_enum_obj *e) { return (ULONG)InterlockedIncrement(&e->refs); }
static ULONG STDMETHODCALLTYPE fse_release(fs_enum_obj *e)
{
    LONG n = InterlockedDecrement(&e->refs);
    if (!n) {
        UINT32 i;
        for (i = 0; i < e->count; i++) DW_RELEASE(e->files[i]);
        dw_free(e->files);
        dw_free(e);
    }
    return (ULONG)n;
}
static HRESULT STDMETHODCALLTYPE fse_next(fs_enum_obj *e, BOOL *has_cur)
{
    if (!has_cur) return E_POINTER;
    if (e->cur < e->count) {
        e->cur++;
        *has_cur = TRUE;
    } else {
        *has_cur = FALSE;
    }
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE fse_cur(fs_enum_obj *e, IDWriteFontFile **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!e->cur || e->cur > e->count) return E_FAIL;
    *out = e->files[e->cur - 1];
    if (*out) (*out)->lpVtbl->AddRef(*out);
    return S_OK;
}
static const void *const g_fse_vtbl[5] = {
    (void *)fse_query, (void *)fse_addref, (void *)fse_release, (void *)fse_next, (void *)fse_cur
};

typedef struct {
    const void *const *vtbl;
    LONG refs;
} fs_col_loader;

static HRESULT STDMETHODCALLTYPE fsl_query(fs_col_loader *l, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!iid) return E_INVALIDARG;
    if (IsEqualGUID(iid, &g_iid_unknown) || IsEqualGUID(iid, &g_iid_fc_loader)) {
        InterlockedIncrement(&l->refs);
        *out = l;
        return S_OK;
    }
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE fsl_addref(fs_col_loader *l) { return (ULONG)InterlockedIncrement(&l->refs); }
static ULONG STDMETHODCALLTYPE fsl_release(fs_col_loader *l)
{
    LONG n = InterlockedDecrement(&l->refs);
    if (!n) dw_free(l);
    return (ULONG)n;
}
static HRESULT STDMETHODCALLTYPE fsl_create_enum(fs_col_loader *l, IDWriteFactory *fac, const void *key, UINT32 key_sz,
                                                 IDWriteFontFileEnumerator **out)
{
    fontset_wrap *fs;
    fs_enum_obj *e;
    UINT32 i, cnt = 0;
    (void)l; (void)fac;
    if (!out) return E_POINTER;
    *out = NULL;
    if (!key || key_sz != sizeof(void *)) return E_INVALIDARG;
    fs = *(fontset_wrap *const *)key;
    if (!fs) return E_INVALIDARG;
    e = dw_zalloc(sizeof(*e));
    if (!e) return E_OUTOFMEMORY;
    e->vtbl = g_fse_vtbl;
    e->refs = 1;
    if (fs->count) {
        e->files = dw_zalloc(fs->count * sizeof(IDWriteFontFile *));
        if (!e->files) { fse_release(e); return E_OUTOFMEMORY; }
        for (i = 0; i < fs->count; i++) {
            if (fs->entries[i].file) {
                e->files[cnt] = fs->entries[i].file;
                e->files[cnt]->lpVtbl->AddRef(e->files[cnt]);
                cnt++;
            }
        }
        e->count = cnt;
    }
    *out = (IDWriteFontFileEnumerator *)e;
    return S_OK;
}
static const void *const g_fsl_vtbl[4] = {
    (void *)fsl_query, (void *)fsl_addref, (void *)fsl_release, (void *)fsl_create_enum
};

HRESULT dwr_create_fc_from_fontset(factory_wrap *fac, IDWriteFontSet *fs, IDWriteFontCollection1 **out)
{
    fc1_wrap *c;
    if (!out) return E_POINTER;
    *out = NULL;
    if (!fs) return E_INVALIDARG;
    c = dw_zalloc(sizeof(*c));
    if (!c) return E_OUTOFMEMORY;
    c->vtbl = g_fc1_vtbl;
    c->refs = 1;
    if ((c->fac = fac)) ((IUnknown *)fac)->lpVtbl->AddRef((IUnknown *)fac);
    (c->fs = fs)->lpVtbl->AddRef(fs);
    if (fac && *(const void *const **)fs == g_fontset_vtbl) {
        fontset_wrap *fsw = (fontset_wrap *)fs;
        if (fsw->count > 0) {
            fs_col_loader *ldr = dw_zalloc(sizeof(*ldr));
            if (ldr) {
                ldr->vtbl = g_fsl_vtbl;
                ldr->refs = 1;
                if (SUCCEEDED(fac->real->lpVtbl->RegisterFontCollectionLoader(fac->real, (IDWriteFontCollectionLoader *)ldr))) {
                    const void *key = fsw;
                    fac->real->lpVtbl->CreateCustomFontCollection(fac->real, (IDWriteFontCollectionLoader *)ldr, &key, sizeof(key), &c->real);
                    fac->real->lpVtbl->UnregisterFontCollectionLoader(fac->real, (IDWriteFontCollectionLoader *)ldr);
                }
                fsl_release(ldr);
            }
        }
    }
    if (!c->real && fac) fac->real->lpVtbl->GetSystemFontCollection(fac->real, &c->real, FALSE);
    *out = (IDWriteFontCollection1 *)c;
    return S_OK;
}

/* ---- IDWriteInMemoryFontFileLoader & Stream ------------------------------- */
typedef struct {
    UINT32 key;
    BYTE *data;
    const BYTE *cdata;
    UINT32 size;
    IUnknown *owner;
} mem_file_rec;

typedef struct {
    const void *const *vtbl;
    LONG refs;
    SRWLOCK lock;
    UINT32 next_key;
    UINT32 count, cap;
    mem_file_rec *recs;
} memloader_wrap;

typedef struct {
    const void *const *vtbl;
    LONG refs;
    const BYTE *data;
    UINT32 size;
    BYTE *owned;
    IUnknown *owner;
} memstream_wrap;

static HRESULT STDMETHODCALLTYPE mst_query(memstream_wrap *s, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!iid || (!IsEqualGUID(iid, &g_iid_unknown) && !IsEqualGUID(iid, &g_iid_ffstream))) return E_NOINTERFACE;
    InterlockedIncrement(&s->refs);
    *out = s;
    return S_OK;
}
static ULONG STDMETHODCALLTYPE mst_addref(memstream_wrap *s) { return (ULONG)InterlockedIncrement(&s->refs); }
static ULONG STDMETHODCALLTYPE mst_release(memstream_wrap *s)
{
    LONG n = InterlockedDecrement(&s->refs);
    if (!n) {
        DW_RELEASE(s->owner);
        dw_free(s->owned);
        dw_free(s);
    }
    return (ULONG)n;
}
static HRESULT STDMETHODCALLTYPE mst_read(memstream_wrap *s, const void **start, UINT64 off, UINT64 sz, void **ctx)
{
    if (!start || !ctx) return E_POINTER;
    *start = NULL; *ctx = NULL;
    if (off > s->size || sz > s->size - off) return E_BOUNDS;
    *start = s->data + off;
    return S_OK;
}
static void STDMETHODCALLTYPE mst_relfrag(memstream_wrap *s, void *ctx) {}
static HRESULT STDMETHODCALLTYPE mst_getsize(memstream_wrap *s, UINT64 *sz)
{
    if (!sz) return E_POINTER;
    *sz = s->size;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE mst_getwt(memstream_wrap *s, UINT64 *wt)
{
    if (!wt) return E_POINTER;
    *wt = 0;
    return S_OK;
}

static const void *const g_memstream_vtbl[7] = {
    (void *)mst_query, (void *)mst_addref, (void *)mst_release,
    (void *)mst_read, (void *)mst_relfrag, (void *)mst_getsize, (void *)mst_getwt
};

static HRESULT STDMETHODCALLTYPE ml_query(memloader_wrap *m, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!iid || (!IsEqualGUID(iid, &g_iid_unknown) && !IsEqualGUID(iid, &g_iid_ffloader) && !IsEqualGUID(iid, &g_iid_memloader)))
        return E_NOINTERFACE;
    InterlockedIncrement(&m->refs);
    *out = m;
    return S_OK;
}
static ULONG STDMETHODCALLTYPE ml_addref(memloader_wrap *m) { return (ULONG)InterlockedIncrement(&m->refs); }
static ULONG STDMETHODCALLTYPE ml_release(memloader_wrap *m)
{
    LONG n = InterlockedDecrement(&m->refs);
    if (!n) {
        UINT32 i;
        for (i = 0; i < m->count; i++) {
            DW_RELEASE(m->recs[i].owner);
            dw_free(m->recs[i].data);
        }
        dw_free(m->recs);
        dw_free(m);
    }
    return (ULONG)n;
}
static HRESULT STDMETHODCALLTYPE ml_stream(memloader_wrap *m, const void *key, UINT32 ksz, IDWriteFontFileStream **out)
{
    UINT32 k, i;
    memstream_wrap *s = NULL;
    if (!out) return E_POINTER;
    *out = NULL;
    if (!key || ksz != sizeof(UINT32)) return E_INVALIDARG;
    k = *(const UINT32 *)key;
    AcquireSRWLockShared(&m->lock);
    for (i = 0; i < m->count; i++) {
        if (m->recs[i].key == k) {
            s = dw_zalloc(sizeof(*s));
            if (s) {
                s->vtbl = g_memstream_vtbl;
                s->refs = 1;
                s->size = m->recs[i].size;
                if (m->recs[i].owner) {
                    (s->owner = m->recs[i].owner)->lpVtbl->AddRef(m->recs[i].owner);
                    s->data = m->recs[i].cdata;
                } else {
                    s->owned = dw_alloc(s->size);
                    if (!s->owned) { dw_free(s); s = NULL; }
                    else { vx_memcpy(s->owned, m->recs[i].data, s->size); s->data = s->owned; }
                }
            }
            break;
        }
    }
    ReleaseSRWLockShared(&m->lock);
    if (!s) return E_FAIL;
    *out = (IDWriteFontFileStream *)s;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE ml_create_ref(memloader_wrap *m, IDWriteFactory *fac, const void *data, UINT32 size, IUnknown *owner, IDWriteFontFile **out)
{
    UINT32 key;
    HRESULT hr;
    if (!out) return E_POINTER;
    *out = NULL;
    if (!fac || !data || !size) return E_INVALIDARG;
    AcquireSRWLockExclusive(&m->lock);
    if (m->count == m->cap) {
        UINT32 nc = m->cap ? m->cap * 2 : 16;
        mem_file_rec *nr = m->recs ? HeapReAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, m->recs, nc * sizeof(*nr))
                                   : dw_zalloc(nc * sizeof(*nr));
        if (!nr) { ReleaseSRWLockExclusive(&m->lock); return E_OUTOFMEMORY; }
        m->recs = nr;
        m->cap = nc;
    }
    key = ++m->next_key;
    {
        mem_file_rec *r = &m->recs[m->count];
        r->key = key;
        r->size = size;
        if (owner) {
            (r->owner = owner)->lpVtbl->AddRef(owner);
            r->cdata = (const BYTE *)data;
        } else {
            r->data = dw_alloc(size);
            if (!r->data) { ReleaseSRWLockExclusive(&m->lock); return E_OUTOFMEMORY; }
            vx_memcpy(r->data, data, size);
        }
        m->count++;
    }
    ReleaseSRWLockExclusive(&m->lock);
    hr = fac->lpVtbl->CreateCustomFontFileReference(fac, &key, sizeof(key), (IDWriteFontFileLoader *)m, out);
    if (FAILED(hr)) {
        AcquireSRWLockExclusive(&m->lock);
        if (m->count > 0 && m->recs[m->count - 1].key == key) {
            mem_file_rec *r = &m->recs[--m->count];
            DW_RELEASE(r->owner);
            dw_free(r->data);
            vx_memset(r, 0, sizeof(*r));
        }
        ReleaseSRWLockExclusive(&m->lock);
    }
    return hr;
}
static UINT32 STDMETHODCALLTYPE ml_getcount(memloader_wrap *m)
{
    UINT32 c;
    AcquireSRWLockShared(&m->lock);
    c = m->count;
    ReleaseSRWLockShared(&m->lock);
    return c;
}

static const void *const g_memloader_vtbl[6] = {
    (void *)ml_query, (void *)ml_addref, (void *)ml_release,
    (void *)ml_stream, (void *)ml_create_ref, (void *)ml_getcount
};

HRESULT dwr_create_mem_loader(IDWriteInMemoryFontFileLoader **out)
{
    memloader_wrap *m;
    if (!out) return E_POINTER;
    *out = NULL;
    m = dw_zalloc(sizeof(*m));
    if (!m) return E_OUTOFMEMORY;
    m->vtbl = g_memloader_vtbl;
    m->refs = 1;
    InitializeSRWLock(&m->lock);
    *out = (IDWriteInMemoryFontFileLoader *)m;
    return S_OK;
}

/* ---- IDWriteFontDownloadQueue stub ---------------------------------------- */
typedef struct { const void *const *vtbl; LONG refs; } dlq_wrap;
static HRESULT STDMETHODCALLTYPE dq_query(dlq_wrap *d, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!iid || (!IsEqualGUID(iid, &g_iid_unknown) && !IsEqualGUID(iid, &g_iid_dlqueue))) return E_NOINTERFACE;
    InterlockedIncrement(&d->refs);
    *out = d;
    return S_OK;
}
static ULONG STDMETHODCALLTYPE dq_addref(dlq_wrap *d) { return (ULONG)InterlockedIncrement(&d->refs); }
static ULONG STDMETHODCALLTYPE dq_release(dlq_wrap *d)
{
    LONG n = InterlockedDecrement(&d->refs);
    if (!n) dw_free(d);
    return (ULONG)n;
}
static HRESULT STDMETHODCALLTYPE dq_add(dlq_wrap *d, IDWriteFontDownloadListener *l, UINT32 *tok)
    { if (tok) *tok = 1; return S_OK; }
static HRESULT STDMETHODCALLTYPE dq_rem(dlq_wrap *d, UINT32 tok) { return S_OK; }
static BOOL STDMETHODCALLTYPE dq_empty(dlq_wrap *d) { return TRUE; }
static HRESULT STDMETHODCALLTYPE dq_begin(dlq_wrap *d, IUnknown *ctx) { return S_OK; }
static HRESULT STDMETHODCALLTYPE dq_cancel(dlq_wrap *d) { return S_OK; }
static UINT64 STDMETHODCALLTYPE dq_gen(dlq_wrap *d) { return 0; }

static const void *const g_dlq_vtbl[9] = {
    (void *)dq_query, (void *)dq_addref, (void *)dq_release,
    (void *)dq_add, (void *)dq_rem, (void *)dq_empty, (void *)dq_begin, (void *)dq_cancel, (void *)dq_gen
};

HRESULT dwr_get_dl_queue(IDWriteFontDownloadQueue **out)
{
    dlq_wrap *d;
    if (!out) return E_POINTER;
    *out = NULL;
    d = dw_zalloc(sizeof(*d));
    if (!d) return E_OUTOFMEMORY;
    d->vtbl = g_dlq_vtbl;
    d->refs = 1;
    *out = (IDWriteFontDownloadQueue *)d;
    return S_OK;
}
