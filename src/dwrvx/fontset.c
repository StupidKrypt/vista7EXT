/* fontset.c - IDWriteFontCollection1, IDWriteFontFamily1, IDWriteFont3,
 * IDWriteFontFace3, IDWriteInMemoryFontFileLoader, and font aliasing
 * for dwrvx.dll. */
#include "dwrvx_int.h"

/* ---- LocalizedStrings & StringList helpers --------------------------------- */
typedef struct {
    const void *const *vtbl;
    LONG refs;
    UINT32 count;
    struct { WCHAR *locale, *str; } *items;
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
    if (!n) {
        UINT32 i;
        for (i = 0; i < l->count; i++) { dw_free(l->items[i].str); dw_free(l->items[i].locale); }
        dw_free(l->items);
        dw_free(l);
    }
    return (ULONG)n;
}
static UINT32 STDMETHODCALLTYPE ls_count(locstr_wrap *l) { return l->count; }
static HRESULT STDMETHODCALLTYPE ls_find(locstr_wrap *l, const WCHAR *loc, UINT32 *idx, BOOL *exists)
{
    UINT32 i;
    if (!idx || !exists) return E_POINTER;
    *idx = ~0u;
    *exists = FALSE;
    for (i = 0; loc && i < l->count; i++) if (!vx_wcsicmp(loc, l->items[i].locale)) { *idx = i; *exists = TRUE; break; }
    return S_OK;
}
static HRESULT ls_length(locstr_wrap *l, UINT32 idx, BOOL locale, UINT32 *len)
{
    if (!len) return E_POINTER;
    if (idx >= l->count) return E_INVALIDARG;
    *len = (UINT32)vx_wcslen(locale ? l->items[idx].locale : l->items[idx].str);
    return S_OK;
}
static HRESULT ls_copy(locstr_wrap *l, UINT32 idx, BOOL locale, WCHAR *buf, UINT32 sz)
{
    const WCHAR *src;
    if (!buf) return E_POINTER;
    if (idx >= l->count) return E_INVALIDARG;
    src = locale ? l->items[idx].locale : l->items[idx].str;
    if (sz <= vx_wcslen(src)) return 0x8007007A; /* HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER) */
    vx_wcscpyn(buf, src, sz);
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE ls_loclen(locstr_wrap *l, UINT32 idx, UINT32 *len) { return ls_length(l, idx, TRUE, len); }
static HRESULT STDMETHODCALLTYPE ls_loc(locstr_wrap *l, UINT32 idx, WCHAR *buf, UINT32 sz) { return ls_copy(l, idx, TRUE, buf, sz); }
static HRESULT STDMETHODCALLTYPE ls_strlen(locstr_wrap *l, UINT32 idx, UINT32 *len) { return ls_length(l, idx, FALSE, len); }
static HRESULT STDMETHODCALLTYPE ls_str(locstr_wrap *l, UINT32 idx, WCHAR *buf, UINT32 sz) { return ls_copy(l, idx, FALSE, buf, sz); }

static const void *const g_ls_vtbl[9] = {
    (void *)ls_query, (void *)ls_addref, (void *)ls_release,
    (void *)ls_count, (void *)ls_find, (void *)ls_loclen, (void *)ls_loc, (void *)ls_strlen, (void *)ls_str
};

/* One more string for *list, which is made with the first */
HRESULT dwr_add_string(IDWriteLocalizedStrings **list, const WCHAR *locale, const WCHAR *text)
{
    locstr_wrap *l = (locstr_wrap *)*list;
    void *p;
    if (!l) {
        if (!(l = dw_zalloc(sizeof(*l)))) return E_OUTOFMEMORY;
        l->vtbl = g_ls_vtbl;
        l->refs = 1;
        *list = (IDWriteLocalizedStrings *)l;
    }
    p = l->items ? HeapReAlloc(GetProcessHeap(), 0, l->items, (l->count + 1) * sizeof(*l->items)) : dw_alloc(sizeof(*l->items));
    if (!p) return E_OUTOFMEMORY;
    l->items = p;
    l->items[l->count].locale = dw_wcsdup(locale);
    l->items[l->count].str = dw_wcsdup(text);
    l->count++;
    return l->items[l->count - 1].locale && l->items[l->count - 1].str ? S_OK : E_OUTOFMEMORY;
}

/* Windows has the names of a font in the order of the locale names; a program that finds
 * no name in its own language takes the first */
void dwr_sort_strings(IDWriteLocalizedStrings *list)
{
    locstr_wrap *l = (locstr_wrap *)list;
    UINT32 i, k;
    if (l) for (i = 1; i < l->count; i++)
        for (k = i; k && lstrcmpiW(l->items[k - 1].locale, l->items[k].locale) > 0; k--) {
            WCHAR *a = l->items[k].locale, *b = l->items[k].str;
            l->items[k] = l->items[k - 1];
            l->items[k - 1].locale = a;
            l->items[k - 1].str = b;
        }
}

/* The same without what is there already */
HRESULT dwr_add_new_string(IDWriteLocalizedStrings **list, const WCHAR *locale, const WCHAR *text)
{
    const locstr_wrap *l = (const locstr_wrap *)*list;
    UINT32 i;
    for (i = 0; l && i < l->count; i++) if (!vx_wcsicmp(l->items[i].str, text) && !vx_wcsicmp(l->items[i].locale, locale)) return S_OK;
    return dwr_add_string(list, locale, text);
}

/* IDWriteStringList has the same methods but FindLocaleName */
static HRESULT STDMETHODCALLTYPE sl_query(locstr_wrap *l, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!iid || (!IsEqualGUID(iid, &g_iid_unknown) && !IsEqualGUID(iid, &g_iid_strlist))) return E_NOINTERFACE;
    InterlockedIncrement(&l->refs);
    *out = l;
    return S_OK;
}
static const void *const g_sl_vtbl[8] = {
    (void *)sl_query, (void *)ls_addref, (void *)ls_release,
    (void *)ls_count, (void *)ls_loclen, (void *)ls_loc, (void *)ls_strlen, (void *)ls_str
};
/* list (its only reference): NULL for no strings */
HRESULT dwr_as_string_list(IDWriteLocalizedStrings *list, IDWriteStringList **out)
{
    locstr_wrap *l = (locstr_wrap *)list;
    if (!l && !(l = dw_zalloc(sizeof(*l)))) return E_OUTOFMEMORY;
    if (!list) l->refs = 1;
    else InterlockedIncrement(&l->refs);
    l->vtbl = g_sl_vtbl;
    *out = (IDWriteStringList *)l;
    return S_OK;
}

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
/* There is one wrapper per font at a time, whichever of Windows' objects it was asked
 * from: programs compare font faces by address (gpui finds a face of a text layout
 * among its own that way). DirectWrite does the same from 7 with KB2670838 on; Vista
 * and 7 make a new face for the same file. */
typedef struct {
    const void *const *vtbl;
    IDWriteFontFace *real;              /* MUST stay second (late.c) */
    LONG refs;
    factory_wrap *fac;
    IDWriteFontFace1 *real1;
    IDWriteFontFace2 *real2;
    IDWriteFont *font;                  /* asked for the first time: ff3_font() */
    LONG looked;
    IDWriteFontFile *file;              /* with index and simulations: which font it is */
    UINT32 index;
    DWRITE_FONT_SIMULATIONS sim;
} fface3_wrap;

static SRWLOCK g_face_lock = SRWLOCK_INIT;
static fface3_wrap **g_faces;
static UINT32 g_nfaces, g_facecap;

/* DirectWrite's own idea of the same file: the loader and its key */
BOOL dwr_same_file(IDWriteFontFile *a, IDWriteFontFile *b)
{
    IDWriteFontFileLoader *la = NULL, *lb = NULL;
    const void *ka, *kb;
    UINT32 na = 0, nb = 0;
    BOOL same = a == b;
    if (same || !a || !b) return same;
    if (SUCCEEDED(a->lpVtbl->GetReferenceKey(a, &ka, &na)) && SUCCEEDED(b->lpVtbl->GetReferenceKey(b, &kb, &nb)) && na == nb) {
        const BYTE *x = ka, *y = kb;
        while (na && *x == *y) { x++; y++; na--; }
        same = !na && SUCCEEDED(a->lpVtbl->GetLoader(a, &la)) && SUCCEEDED(b->lpVtbl->GetLoader(b, &lb)) && la == lb;
    }
    DW_RELEASE(la);
    DW_RELEASE(lb);
    return same;
}

/* The font as DirectWrite sees it, with its names, weight and style */
static IDWriteFont *ff3_font(fface3_wrap *w)
{
    IDWriteFont *font;
    if (w->font || w->looked) return w->font;
    font = w->fac ? dwr_font_of(w->fac->real, w->real) : NULL;
    if (font && InterlockedCompareExchangePointer((void **)&w->font, font, NULL)) DW_RELEASE(font);
    InterlockedExchange(&w->looked, 1);
    return w->font;
}
/* known already, from who asked for the face */
void dwr_face_is(IDWriteFontFace3 *face, IDWriteFont *font)
{
    fface3_wrap *w = (fface3_wrap *)face;
    font->lpVtbl->AddRef(font);
    if (InterlockedCompareExchangePointer((void **)&w->font, font, NULL)) font->lpVtbl->Release(font);
}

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
    return dwr_qi(w->real, iid, out);
}
static ULONG STDMETHODCALLTYPE ff3_addref(fface3_wrap *w) { return (ULONG)InterlockedIncrement(&w->refs); }
static ULONG STDMETHODCALLTYPE ff3_release(fface3_wrap *w)
{
    LONG n = InterlockedDecrement(&w->refs);
    if (!n) {
        /* (dwr_wrap_fface3 may have given it out again meanwhile, and that reference may even be gone) */
        UINT32 i;
        AcquireSRWLockExclusive(&g_face_lock);
        for (i = 0; i < g_nfaces && g_faces[i] != w; i++) ;
        if (i == g_nfaces || w->refs) { ReleaseSRWLockExclusive(&g_face_lock); return 0; }
        g_faces[i] = g_faces[--g_nfaces];
        ReleaseSRWLockExclusive(&g_face_lock);
        DW_RELEASE(w->file);
        DW_RELEASE(w->real2);
        DW_RELEASE(w->real1);
        DW_RELEASE(w->real);
        DW_RELEASE(w->font);
        if (w->fac) ((IUnknown *)w->fac)->lpVtbl->Release((IUnknown *)w->fac);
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
    dwr_sfnt_metrics(w->real, m);
}
static HRESULT STDMETHODCALLTYPE ff3_gdimetrics1(fface3_wrap *w, FLOAT sz, FLOAT dip, const DWRITE_MATRIX *tr, DWRITE_FONT_METRICS1 *m)
{
    DWRITE_FONT_METRICS m0;
    HRESULT hr;
    if (w->real1) return w->real1->lpVtbl->GetGdiCompatibleMetrics(w->real1, sz, dip, tr, m);
    if (!m) return E_POINTER;
    hr = w->real->lpVtbl->GetGdiCompatibleMetrics(w->real, sz, dip, tr, &m0);
    if (SUCCEEDED(hr)) { vx_memset(m, 0, sizeof(*m)); dwr_sfnt_metrics(w->real, m); vx_memcpy(m, &m0, sizeof(m0)); }
    return hr;
}
static void STDMETHODCALLTYPE ff3_caret(fface3_wrap *w, DWRITE_CARET_METRICS *c)
{
    if (w->real1) { w->real1->lpVtbl->GetCaretMetrics(w->real1, c); return; }
    if (c) dwr_sfnt_caret(w->real, c);
}
static HRESULT STDMETHODCALLTYPE ff3_uranges(fface3_wrap *w, UINT32 maxc, DWRITE_UNICODE_RANGE *r, UINT32 *c)
{
    if (w->real1) return w->real1->lpVtbl->GetUnicodeRanges(w->real1, maxc, r, c);
    return dwr_sfnt_ranges(w->real, maxc, r, c);
}
static BOOL STDMETHODCALLTYPE ff3_mono(fface3_wrap *w) { return w->real1 ? w->real1->lpVtbl->IsMonospacedFont(w->real1) : dwr_sfnt_monospaced(w->real); }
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
    return dwr_recommend(w->fac, w->real, sz, dx, dy, tr, sw, th, mm, NULL, rm, NULL);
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
    if (w->real2) return w->real2->lpVtbl->GetRecommendedRenderingMode(w->real2, sz, dx, dy, tr, sw, th, mm, rp, rm, gf);
    return dwr_recommend(w->fac, w->real, sz, dx, dy, tr, sw, th, mm, rp, rm, gf);
}

/* IDWriteFontFace3 slots 35..48 */
static DWRITE_FONT_WEIGHT STDMETHODCALLTYPE ff3_weight(fface3_wrap *w);
static DWRITE_FONT_STRETCH STDMETHODCALLTYPE ff3_stretch(fface3_wrap *w);
static DWRITE_FONT_STYLE STDMETHODCALLTYPE ff3_style(fface3_wrap *w);
/* Vista's and 7's DirectWrite know no full and no PostScript name. face: NULL for the font's */
HRESULT dwr_info_strings(IDWriteFont *font, IDWriteFontFace *face, DWRITE_INFORMATIONAL_STRING_ID id, IDWriteLocalizedStrings **out, BOOL *ex)
{
    HRESULT hr = S_OK;
    IDWriteFontFace *own = NULL;
    if (!out || !ex) return E_POINTER;
    *out = NULL;
    *ex = FALSE;
    if (font && (FAILED(hr = font->lpVtbl->GetInformationalStrings(font, id, out, ex)) || *ex)) return hr;
    if (id != DWRITE_INFORMATIONAL_STRING_FULL_NAME && id != DWRITE_INFORMATIONAL_STRING_POSTSCRIPT_NAME) return hr;
    if (!face && (FAILED(hr = font->lpVtbl->CreateFontFace(font, &own)) || !(face = own))) return FAILED(hr) ? hr : E_FAIL;
    if (id == DWRITE_INFORMATIONAL_STRING_FULL_NAME) hr = dwr_sfnt_names(face, SFNT_FULL_NAME, out);
    else hr = dwr_sfnt_names(face, SFNT_POSTSCRIPT_NAME, out);
    DW_RELEASE(own);
    *ex = *out != NULL;
    return hr;
}
static HRESULT STDMETHODCALLTYPE ff3_getref(fface3_wrap *w, IDWriteFontFaceReference **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    return w->file ? dwr_make_ffref(w->fac, w->file, w->index, w->sim, ff3_font(w), out) : E_FAIL;
}
static void STDMETHODCALLTYPE ff3_panose(fface3_wrap *w, DWRITE_PANOSE *p)
{
    IDWriteFont1 *f1 = NULL;
    IDWriteFont *font = ff3_font(w);
    if (!p) return;
    vx_memset(p, 0, sizeof(*p));
    if (font && SUCCEEDED(dwr_qi(font, &g_iid_font1, (void **)&f1))) {
        f1->lpVtbl->GetPanose(f1, p);
        DW_RELEASE(f1);
    }
}
/* What the face is simulated to be, beyond the font it is made of (dwr_font_of) */
static UINT32 more_than(fface3_wrap *w, IDWriteFont *font, DWRITE_FONT_SIMULATIONS sim)
    { return font && (w->sim & sim & ~font->lpVtbl->GetSimulations(font)); }
static DWRITE_FONT_WEIGHT STDMETHODCALLTYPE ff3_weight(fface3_wrap *w)
{
    IDWriteFont *f = ff3_font(w);
    return more_than(w, f, DWRITE_FONT_SIMULATIONS_BOLD) ? DWRITE_FONT_WEIGHT_BOLD : f ? f->lpVtbl->GetWeight(f) : DWRITE_FONT_WEIGHT_NORMAL;
}
static DWRITE_FONT_STRETCH STDMETHODCALLTYPE ff3_stretch(fface3_wrap *w)
    { IDWriteFont *f = ff3_font(w); return f ? f->lpVtbl->GetStretch(f) : DWRITE_FONT_STRETCH_NORMAL; }
static DWRITE_FONT_STYLE STDMETHODCALLTYPE ff3_style(fface3_wrap *w)
{
    IDWriteFont *f = ff3_font(w);
    DWRITE_FONT_STYLE style = f ? f->lpVtbl->GetStyle(f) : DWRITE_FONT_STYLE_NORMAL;
    return !style && more_than(w, f, DWRITE_FONT_SIMULATIONS_OBLIQUE) ? DWRITE_FONT_STYLE_OBLIQUE : style;
}
static HRESULT STDMETHODCALLTYPE ff3_famnames(fface3_wrap *w, IDWriteLocalizedStrings **out)
{
    IDWriteFontFamily *fam = NULL;
    IDWriteFont *font = ff3_font(w);
    HRESULT hr;
    if (!out) return E_POINTER;
    *out = NULL;
    if (font && SUCCEEDED(font->lpVtbl->GetFontFamily(font, &fam)) && fam) {
        hr = fam->lpVtbl->GetFamilyNames(fam, out);
        DW_RELEASE(fam);
        return hr;
    }
    if (FAILED(hr = dwr_sfnt_names(w->real, SFNT_FAMILY_NAME, out)) || *out) return hr;
    return dwr_add_string(out, L"en-us", L"");
}
static HRESULT STDMETHODCALLTYPE ff3_facenames(fface3_wrap *w, IDWriteLocalizedStrings **out)
{
    IDWriteFont *font = ff3_font(w);
    if (!out) return E_POINTER;
    *out = NULL;
    if (font) return font->lpVtbl->GetFaceNames(font, out);
    return dwr_add_string(out, L"en-us", L"Regular");
}
static HRESULT STDMETHODCALLTYPE ff3_infostr(fface3_wrap *w, DWRITE_INFORMATIONAL_STRING_ID id, IDWriteLocalizedStrings **out, BOOL *ex)
    { return dwr_info_strings(ff3_font(w), w->real, id, out, ex); }
static BOOL STDMETHODCALLTYPE ff3_haschar(fface3_wrap *w, UINT32 cp)
{
    UINT16 g = 0;
    if (SUCCEEDED(w->real->lpVtbl->GetGlyphIndices(w->real, &cp, 1, &g))) return g != 0;
    return FALSE;
}
static HRESULT STDMETHODCALLTYPE ff3_recmode3(fface3_wrap *w, FLOAT sz, FLOAT dx, FLOAT dy, const DWRITE_MATRIX *tr, BOOL sw, DWRITE_OUTLINE_THRESHOLD th, DWRITE_MEASURING_MODE mm, IDWriteRenderingParams *rp, DWRITE_RENDERING_MODE1 *rm, DWRITE_GRID_FIT_MODE *gf)
{
    DWRITE_RENDERING_MODE r0 = DWRITE_RENDERING_MODE_DEFAULT;
    HRESULT hr;
    if (!rm) return E_INVALIDARG;
    hr = ff3_recmode2(w, sz, dx, dy, tr, sw, th, mm, rp, &r0, gf);
    *rm = (DWRITE_RENDERING_MODE1)r0;
    return hr;
}
static BOOL STDMETHODCALLTYPE ff3_charlocal(fface3_wrap *w, UINT32 cp) { return TRUE; }
static BOOL STDMETHODCALLTYPE ff3_glyphlocal(fface3_wrap *w, UINT16 g) { return TRUE; }
static HRESULT STDMETHODCALLTYPE ff3_charslocal(fface3_wrap *w, const WCHAR *c, UINT32 n, BOOL enq, BOOL *loc)
    { if (!loc) return E_POINTER; *loc = TRUE; return S_OK; }
static HRESULT STDMETHODCALLTYPE ff3_glyphslocal(fface3_wrap *w, const UINT16 *g, UINT32 n, BOOL enq, BOOL *loc)
    { if (!loc) return E_POINTER; *loc = TRUE; return S_OK; }

const void *const dwr_fface3_vtbl[49] = {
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

/* base: Windows' own */
HRESULT dwr_wrap_fface3(factory_wrap *fac, IDWriteFontFace *base, IDWriteFontFace3 **out)
{
    fface3_wrap *w, *new;
    IDWriteFontFile *file = NULL;
    UINT32 n = 0, i, index;
    DWRITE_FONT_SIMULATIONS sim;
    if (!out) return E_POINTER;
    *out = NULL;
    if (!base) return E_INVALIDARG;
    if (*(const void **)base == dwr_fface3_vtbl) {
        base->lpVtbl->AddRef(base);
        *out = (IDWriteFontFace3 *)base;
        return S_OK;
    }
    if (fac) dwr_guard_factory(fac->real);
    index = base->lpVtbl->GetIndex(base);
    sim = base->lpVtbl->GetSimulations(base);
    if (SUCCEEDED(base->lpVtbl->GetFiles(base, &n, NULL)) && n == 1 && FAILED(base->lpVtbl->GetFiles(base, &n, &file))) file = NULL;

    /* (made before the lock: Windows' code and the program's font loaders run in here) */
    if (!(new = dw_zalloc(sizeof(*new)))) { DW_RELEASE(file); return E_OUTOFMEMORY; }
    new->vtbl = dwr_fface3_vtbl;
    new->refs = 1;
    if ((new->fac = fac)) ((IUnknown *)fac)->lpVtbl->AddRef((IUnknown *)fac);
    (new->real = base)->lpVtbl->AddRef(base);
    new->file = file;
    new->index = index;
    new->sim = sim;
    dwr_qi(base, &g_iid_fface1, (void **)&new->real1);
    dwr_qi(base, &g_iid_fface2, (void **)&new->real2);

    AcquireSRWLockExclusive(&g_face_lock);
    for (w = NULL, i = 0; i < g_nfaces && !w; i++) {
        fface3_wrap *o = g_faces[i];
        if (o->real == base || (o->index == index && o->sim == sim && file && dwr_same_file(o->file, file)))
            InterlockedIncrement(&(w = o)->refs);
    }
    if (!w && g_nfaces == g_facecap) {
        UINT32 cap = g_facecap ? g_facecap * 2 : 32;
        fface3_wrap **p = g_faces ? HeapReAlloc(GetProcessHeap(), 0, g_faces, cap * sizeof(*p)) : dw_alloc(cap * sizeof(*p));
        if (p) { g_faces = p; g_facecap = cap; }
    }
    if (!w && g_nfaces < g_facecap) { g_faces[g_nfaces++] = w = new; new = NULL; }
    ReleaseSRWLockExclusive(&g_face_lock);
    if (new) {                          /* there was one already (or no memory for the list) */
        DW_RELEASE(new->file);
        DW_RELEASE(new->real2);
        DW_RELEASE(new->real1);
        DW_RELEASE(new->real);
        if (fac) ((IUnknown *)fac)->lpVtbl->Release((IUnknown *)fac);
        dw_free(new);
    }
    *out = (IDWriteFontFace3 *)w;
    return w ? S_OK : E_OUTOFMEMORY;
}

/* A glyph run for Windows' own code */
const DWRITE_GLYPH_RUN *dwr_unwrap_run(const DWRITE_GLYPH_RUN *run, DWRITE_GLYPH_RUN *copy)
{
    if (!run || !run->fontFace || *(const void *const **)run->fontFace != dwr_fface3_vtbl) return run;
    *copy = *run;
    copy->fontFace = ((fface3_wrap *)run->fontFace)->real;
    return copy;
}

IDWriteFontFace *dwr_unwrap_fface(IDWriteFontFace *face)
{
    if (face && *(const void **)face == dwr_fface3_vtbl) return ((fface3_wrap *)face)->real;
    return face;
}

/* ---- IDWriteFont3 wrapper ------------------------------------------------- */
typedef struct {
    const void *const *vtbl;
    LONG refs;
    factory_wrap *fac;
    IDWriteFont *real;
    IDWriteFont1 *real1;
    IDWriteFont2 *real2;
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
    return dwr_qi(w->real, iid, out);
}
static ULONG STDMETHODCALLTYPE fnt3_addref(font3_wrap *w) { return (ULONG)InterlockedIncrement(&w->refs); }
static ULONG STDMETHODCALLTYPE fnt3_release(font3_wrap *w)
{
    LONG n = InterlockedDecrement(&w->refs);
    if (!n) {
        DW_RELEASE(w->real2);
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
    { return dwr_info_strings(w->real, NULL, id, out, ex); }
static DWRITE_FONT_SIMULATIONS STDMETHODCALLTYPE fnt3_sim(font3_wrap *w) { return w->real->lpVtbl->GetSimulations(w->real); }
static void STDMETHODCALLTYPE fnt3_metrics0(font3_wrap *w, DWRITE_FONT_METRICS *m) { w->real->lpVtbl->GetMetrics(w->real, m); }
static HRESULT STDMETHODCALLTYPE fnt3_hasch0(font3_wrap *w, UINT32 cp, BOOL *ex) { return w->real->lpVtbl->HasCharacter(w->real, cp, ex); }
static HRESULT STDMETHODCALLTYPE fnt3_mkface0(font3_wrap *w, IDWriteFontFace **out) { return w->real->lpVtbl->CreateFontFace(w->real, out); }
/* IDWriteFont1 without Windows': from the font's face */
static IDWriteFontFace *fnt3_face(font3_wrap *w)
{
    IDWriteFontFace *face = NULL;
    return SUCCEEDED(w->real->lpVtbl->CreateFontFace(w->real, &face)) ? face : NULL;
}
static void STDMETHODCALLTYPE fnt3_metrics1(font3_wrap *w, DWRITE_FONT_METRICS1 *m)
{
    DWRITE_FONT_METRICS m0;
    IDWriteFontFace *face;
    if (w->real1) { w->real1->lpVtbl->GetMetrics(w->real1, m); return; }
    if (!m) return;
    vx_memset(m, 0, sizeof(*m));
    if ((face = fnt3_face(w))) dwr_sfnt_metrics(face, m);
    DW_RELEASE(face);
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
    IDWriteFontFace *face;
    HRESULT hr;
    if (w->real1) return w->real1->lpVtbl->GetUnicodeRanges(w->real1, m, r, c);
    if (c) *c = 0;
    if (!(face = fnt3_face(w))) return E_FAIL;
    hr = dwr_sfnt_ranges(face, m, r, c);
    DW_RELEASE(face);
    return hr;
}
static BOOL STDMETHODCALLTYPE fnt3_mono(font3_wrap *w)
{
    IDWriteFontFace *face;
    BOOL mono;
    if (w->real1) return w->real1->lpVtbl->IsMonospacedFont(w->real1);
    if (!(face = fnt3_face(w))) return FALSE;
    mono = dwr_sfnt_monospaced(face);
    DW_RELEASE(face);
    return mono;
}
static BOOL STDMETHODCALLTYPE fnt3_color(font3_wrap *w) { return w->real2 ? w->real2->lpVtbl->IsColorFont(w->real2) : FALSE; }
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
static const void *const g_font3_vtbl[24];
static BOOL STDMETHODCALLTYPE fnt3_equals(font3_wrap *w, IDWriteFont *other)
{
    if (other && *(const void *const **)other == g_font3_vtbl) other = ((font3_wrap *)other)->real;
    return other == w->real;
}
static HRESULT STDMETHODCALLTYPE fnt3_getref(font3_wrap *w, IDWriteFontFaceReference **out)
    { return dwr_make_ffref(w->fac, NULL, 0, w->real->lpVtbl->GetSimulations(w->real), w->real, out); }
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

HRESULT dwr_wrap_font3(factory_wrap *fac, IDWriteFont *base, IDWriteFont3 **out)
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
    dwr_qi(base, &g_iid_font1, (void **)&w->real1);
    dwr_qi(base, &g_iid_font2, (void **)&w->real2);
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
        IsEqualGUID(iid, &g_iid_ffam) || IsEqualGUID(iid, &g_iid_ffam1) || IsEqualGUID(iid, &g_iid_ffam2)) {
        InterlockedIncrement(&w->refs);
        *out = w;
        return S_OK;
    }
    if (IsEqualGUID(iid, &g_iid_fl1)) {
        InterlockedIncrement(&w->refs);
        *out = &w->fl1_vtbl;
        return S_OK;
    }
    return dwr_qi(w->real, iid, out);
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
    hr = dwr_wrap_font3(w->fac, f, out);
    DW_RELEASE(f);
    return hr;
}
static HRESULT STDMETHODCALLTYPE fm1_getref(fam1_wrap *w, UINT32 idx, IDWriteFontFaceReference **out)
{
    IDWriteFont *f = NULL;
    HRESULT hr;
    if (!out) return E_POINTER;
    *out = NULL;
    if (FAILED(hr = w->real->lpVtbl->GetFont(w->real, idx, &f)) || !f) return FAILED(hr) ? hr : E_FAIL;
    hr = dwr_make_ffref(w->fac, NULL, 0, f->lpVtbl->GetSimulations(f), f, out);
    DW_RELEASE(f);
    return hr;
}
/* IDWriteFontFamily2 and IDWriteFontCollection2 are here for their font lists (Qt 6.8
 * lists a PC's fonts through them). What they add besides is for variable
 * fonts, whose instances DirectWrite before Windows 10 cannot make. */
static HRESULT no_axes(void **out)
{
    VX_TRACE("DirectWrite: a method for variable fonts: not on this Windows");
    if (!out) return E_POINTER;
    *out = NULL;
    return E_NOTIMPL;
}
static HRESULT STDMETHODCALLTYPE fm2_match(fam1_wrap *w, const DWRITE_FONT_AXIS_VALUE *v, UINT32 n, void **out) { return no_axes(out); }
static HRESULT STDMETHODCALLTYPE fm2_set(fam1_wrap *w, void **out) { return no_axes(out); }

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

static const void *const g_fam1_vtbl[14] = {
    (void *)fm1_query, (void *)fm1_addref, (void *)fm1_release,
    (void *)fm1_col, (void *)fm1_cnt, (void *)fm1_get0, (void *)fm1_names, (void *)fm1_first, (void *)fm1_match,
    (void *)fm1_loc, (void *)fm1_get3, (void *)fm1_getref,
    (void *)fm2_match, (void *)fm2_set
};

HRESULT dwr_wrap_fam1(factory_wrap *fac, IDWriteFontFamily *base, IDWriteFontFamily1 **out)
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

/* ---- IDWriteFontCollection1 wrapper --------------------------------------- */
typedef struct {
    const void *const *vtbl;
    LONG refs;
    factory_wrap *fac;
    IDWriteFontCollection *real;
    IDWriteFontSet *fs;                 /* the one it was made of */
    UINT32 *families;                   /* which of Windows' families it has, or NULL for all */
    UINT32 nfamilies;
} fc1_wrap;

static HRESULT STDMETHODCALLTYPE fc1_query(fc1_wrap *c, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!iid) return E_INVALIDARG;
    if (IsEqualGUID(iid, &g_iid_unknown) || IsEqualGUID(iid, &g_iid_fc) || IsEqualGUID(iid, &g_iid_fc1) || IsEqualGUID(iid, &g_iid_fc2)) {
        InterlockedIncrement(&c->refs);
        *out = c;
        return S_OK;
    }
    return dwr_qi(c->real, iid, out);
}
static ULONG STDMETHODCALLTYPE fc1_addref(fc1_wrap *c) { return (ULONG)InterlockedIncrement(&c->refs); }
static ULONG STDMETHODCALLTYPE fc1_release(fc1_wrap *c)
{
    LONG n = InterlockedDecrement(&c->refs);
    if (!n) {
        DW_RELEASE(c->real);
        DW_RELEASE(c->fs);
        dw_free(c->families);
        if (c->fac) ((IUnknown *)c->fac)->lpVtbl->Release((IUnknown *)c->fac);
        dw_free(c);
    }
    return (ULONG)n;
}
static UINT32 STDMETHODCALLTYPE fc1_count(fc1_wrap *c) { return c->families ? c->nfamilies : c->real->lpVtbl->GetFontFamilyCount(c->real); }
static HRESULT STDMETHODCALLTYPE fc1_getfam0(fc1_wrap *c, UINT32 idx, IDWriteFontFamily **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (c->families) {
        if (idx >= c->nfamilies) return E_INVALIDARG;
        idx = c->families[idx];
    }
    return c->real->lpVtbl->GetFontFamily(c->real, idx, out);
}
static HRESULT STDMETHODCALLTYPE fc1_find(fc1_wrap *c, const WCHAR *name, UINT32 *idx, BOOL *ex)
{
    UINT32 i;
    HRESULT hr = dwr_find_family_aliased(c->real, name, idx, ex, NULL);
    if (FAILED(hr) || !*ex || !c->families) return hr;
    for (i = 0; i < c->nfamilies; i++) if (c->families[i] == *idx) { *idx = i; return hr; }
    *idx = ~0u;
    *ex = FALSE;
    return hr;
}
static HRESULT STDMETHODCALLTYPE fc1_fromface(fc1_wrap *c, IDWriteFontFace *face, IDWriteFont **out)
{
    IDWriteFontFace *raw = face;
    if (!out) return E_POINTER;
    *out = NULL;
    if (!face) return E_INVALIDARG;
    raw = dwr_unwrap_fface(face);
    return c->real->lpVtbl->GetFontFromFontFace(c->real, raw, out);
}
static const void *const g_fc1_vtbl[13];
IDWriteFontCollection *dwr_unwrap_fc(IDWriteFontCollection *fc)
{
    if (fc && *(const void **)fc == g_fc1_vtbl) return ((fc1_wrap *)fc)->real;
    return fc;
}
static HRESULT STDMETHODCALLTYPE fc1_getfs(fc1_wrap *c, IDWriteFontSet **out)
{
    IDWriteFontCollection *all = NULL;
    HRESULT hr;
    if (!out) return E_POINTER;
    *out = NULL;
    if (c->fs) { (*out = c->fs)->lpVtbl->AddRef(c->fs); return S_OK; }
    c->fac->real->lpVtbl->GetSystemFontCollection(c->fac->real, &all, FALSE);
    hr = all == c->real ? dwr_get_sys_fontset(c->fac, out) : dwr_set_of(c->fac, c->real, out);
    DW_RELEASE(all);
    return hr;
}
static HRESULT STDMETHODCALLTYPE fc1_getfam1(fc1_wrap *c, UINT32 idx, IDWriteFontFamily1 **out)
{
    IDWriteFontFamily *fam = NULL;
    HRESULT hr;
    if (!out) return E_POINTER;
    *out = NULL;
    if (FAILED(hr = fc1_getfam0(c, idx, &fam)) || !fam) return FAILED(hr) ? hr : E_FAIL;
    hr = dwr_wrap_fam1(c->fac, fam, out);
    DW_RELEASE(fam);
    return hr;
}
static HRESULT STDMETHODCALLTYPE fc2_match(fc1_wrap *c, const WCHAR *family, const DWRITE_FONT_AXIS_VALUE *v, UINT32 n, void **out) { return no_axes(out); }
/* Whichever was asked for, these are the families this Windows has */
static DWRITE_FONT_FAMILY_MODEL STDMETHODCALLTYPE fc2_model(fc1_wrap *c) { return DWRITE_FONT_FAMILY_MODEL_WEIGHT_STRETCH_STYLE; }
static HRESULT STDMETHODCALLTYPE fc2_set(fc1_wrap *c, void **out) { return no_axes(out); }

static const void *const g_fc1_vtbl[13] = {
    (void *)fc1_query, (void *)fc1_addref, (void *)fc1_release,
    (void *)fc1_count, (void *)fc1_getfam0, (void *)fc1_find, (void *)fc1_fromface,
    (void *)fc1_getfs, (void *)fc1_getfam1,
    (void *)fc1_getfam1, (void *)fc2_match, (void *)fc2_model, (void *)fc2_set
};

HRESULT dwr_wrap_fc1(factory_wrap *fac, IDWriteFontCollection *base, IDWriteFontCollection1 **out)
{
    fc1_wrap *c;
    if (!out) return E_POINTER;
    *out = NULL;
    if (!base || !fac) return E_INVALIDARG;
    c = dw_zalloc(sizeof(*c));
    if (!c) return E_OUTOFMEMORY;
    c->vtbl = g_fc1_vtbl;
    c->refs = 1;
    if ((c->fac = fac)) ((IUnknown *)fac)->lpVtbl->AddRef((IUnknown *)fac);
    (c->real = base)->lpVtbl->AddRef(base);
    *out = (IDWriteFontCollection1 *)c;
    return S_OK;
}

HRESULT dwr_create_fc_from_fontset(factory_wrap *fac, IDWriteFontSet *fs, IDWriteFontCollection1 **out)
{
    IDWriteFontCollection *real = NULL;
    UINT32 *families = NULL, n = 0;
    HRESULT hr;
    if (!out) return E_POINTER;
    *out = NULL;
    if (!fs) return E_INVALIDARG;
    if (SUCCEEDED(hr = dwr_collection_of_set(fac, fs, &real, &families, &n)) && SUCCEEDED(hr = dwr_wrap_fc1(fac, real, out))) {
        fc1_wrap *c = (fc1_wrap *)*out;
        (c->fs = fs)->lpVtbl->AddRef(fs);
        c->families = families;
        c->nfamilies = n;
        families = NULL;
    }
    dw_free(families);
    DW_RELEASE(real);
    return hr;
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
