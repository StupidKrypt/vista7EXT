/* format.c - IDWriteTextFormat1 and font fallbacks of the program's own
 * (IDWriteFontFallbackBuilder) for Vista, 7 and 8. */
#include "dwrvx_int.h"

/* ---- IDWriteTextFormat1 ----------------------------------------------------- */
/* CreateTextFormat gives this object from the start, not only when it is asked for the
 * interface: it has values to remember, and programs let go of the one pointer and
 * use the other. Windows reads a text format through its methods only
 * (CreateTextLayout, CreateGdiCompatibleTextLayout, CreateEllipsisTrimmingSign: tried
 * with Vista's, 7's and 8's DWrite.dll), so Direct2D's DrawText can have it too. */
typedef struct {
    const void *const *vtbl;
    IDWriteTextFormat *real;            /* MUST stay second for GO_ON() */
    LONG refs;
    DWRITE_VERTICAL_GLYPH_ORIENTATION vertical;
    DWRITE_OPTICAL_ALIGNMENT optical;
    BOOL last_line;
    SRWLOCK lock;
    IDWriteFontFallback *fallback;
} text_format;

GO_ON(3)  GO_ON(4)  GO_ON(5)  GO_ON(6)  GO_ON(7)  GO_ON(8)  GO_ON(9)  GO_ON(10) GO_ON(11) GO_ON(12)
GO_ON(13) GO_ON(14) GO_ON(15) GO_ON(16) GO_ON(17) GO_ON(18) GO_ON(19) GO_ON(20) GO_ON(21) GO_ON(22)
GO_ON(23) GO_ON(24) GO_ON(25) GO_ON(26) GO_ON(27)

static HRESULT STDMETHODCALLTYPE tf_query(text_format *t, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!iid) return E_INVALIDARG;
    if (!IsEqualGUID(iid, &g_iid_unknown) && !IsEqualGUID(iid, &g_iid_format) && !IsEqualGUID(iid, &g_iid_format1))
        return t->real->lpVtbl->QueryInterface(t->real, iid, out);
    InterlockedIncrement(&t->refs);
    *out = t;
    return S_OK;
}
static ULONG STDMETHODCALLTYPE tf_addref(text_format *t) { return (ULONG)InterlockedIncrement(&t->refs); }
static ULONG STDMETHODCALLTYPE tf_release(text_format *t)
{
    LONG n = InterlockedDecrement(&t->refs);
    if (!n) { DW_RELEASE(t->fallback); DW_RELEASE(t->real); dw_free(t); }
    return (ULONG)n;
}
/* These three are kept and given back, and change nothing: upright letters exist only in
 * columns, which these Windows refuse anyway (SetReadingDirection); the others move
 * the ends of lines by a few pixels. No program would do anything about an error. */
static HRESULT STDMETHODCALLTYPE tf_set_vertical(text_format *t, DWRITE_VERTICAL_GLYPH_ORIENTATION v)
{
    if ((UINT)v > DWRITE_VERTICAL_GLYPH_ORIENTATION_STACKED) return E_INVALIDARG;
    t->vertical = v;
    return S_OK;
}
static DWRITE_VERTICAL_GLYPH_ORIENTATION STDMETHODCALLTYPE tf_vertical(text_format *t) { return t->vertical; }
static HRESULT STDMETHODCALLTYPE tf_set_last_line(text_format *t, BOOL wrap)
{
    if (!wrap) VX_TRACE("IDWriteTextFormat1::SetLastLineWrapping(FALSE): the last line wraps all the same");
    t->last_line = !!wrap;
    return S_OK;
}
static BOOL STDMETHODCALLTYPE tf_last_line(text_format *t) { return t->last_line; }
static HRESULT STDMETHODCALLTYPE tf_set_optical(text_format *t, DWRITE_OPTICAL_ALIGNMENT a)
{
    if ((UINT)a > DWRITE_OPTICAL_ALIGNMENT_NO_SIDE_BEARINGS) return E_INVALIDARG;
    if (a) VX_TRACE("IDWriteTextFormat1::SetOpticalAlignment: side bearings stay");
    t->optical = a;
    return S_OK;
}
static DWRITE_OPTICAL_ALIGNMENT STDMETHODCALLTYPE tf_optical(text_format *t) { return t->optical; }
static HRESULT STDMETHODCALLTYPE tf_set_fallback(text_format *t, IDWriteFontFallback *fb)
{
    IDWriteFontFallback *old;
    if (fb) fb->lpVtbl->AddRef(fb);
    AcquireSRWLockExclusive(&t->lock);
    old = t->fallback;
    t->fallback = fb;
    ReleaseSRWLockExclusive(&t->lock);
    DW_RELEASE(old);
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE tf_fallback(text_format *t, IDWriteFontFallback **out)
{
    if (!out) return E_INVALIDARG;
    AcquireSRWLockShared(&t->lock);
    if ((*out = t->fallback)) (*out)->lpVtbl->AddRef(*out);
    ReleaseSRWLockShared(&t->lock);
    return S_OK;
}

static const void *const g_format_vtbl[36] = {
    (void *)tf_query, (void *)tf_addref, (void *)tf_release,
    (void *)go_on_3, (void *)go_on_4, (void *)go_on_5, (void *)go_on_6, (void *)go_on_7, (void *)go_on_8, (void *)go_on_9,
    (void *)go_on_10, (void *)go_on_11, (void *)go_on_12, (void *)go_on_13, (void *)go_on_14, (void *)go_on_15, (void *)go_on_16,
    (void *)go_on_17, (void *)go_on_18, (void *)go_on_19, (void *)go_on_20, (void *)go_on_21, (void *)go_on_22, (void *)go_on_23,
    (void *)go_on_24, (void *)go_on_25, (void *)go_on_26, (void *)go_on_27,
    (void *)tf_set_vertical, (void *)tf_vertical, (void *)tf_set_last_line, (void *)tf_last_line,
    (void *)tf_set_optical, (void *)tf_optical, (void *)tf_set_fallback, (void *)tf_fallback
};
_Static_assert(offsetof(text_format, real) == sizeof(void *), "text_format.real offset mismatch");

/* <real> itself where Windows has the interface (8.1); takes over the reference */
HRESULT dwr_wrap_format(IDWriteTextFormat *real, IDWriteTextFormat **out)
{
    IUnknown *f1 = NULL;
    text_format *t;
    if (SUCCEEDED(real->lpVtbl->QueryInterface(real, &g_iid_format1, (void **)&f1)) && f1) {
        DW_RELEASE(f1);
        *out = real;
        return S_OK;
    }
    if (!(t = dw_zalloc(sizeof(*t)))) { DW_RELEASE(real); return E_OUTOFMEMORY; }
    t->vtbl = g_format_vtbl;
    t->refs = 1;
    t->real = real;
    t->last_line = TRUE;
    InitializeSRWLock(&t->lock);
    *out = (IDWriteTextFormat *)t;
    return S_OK;
}

/* *fallback: the program's own, with a reference, or NULL */
IDWriteTextFormat *dwr_unwrap_format(IDWriteTextFormat *format, IDWriteFontFallback **fallback)
{
    *fallback = NULL;
    if (!format || *(const void *const **)format != g_format_vtbl) return format;
    tf_fallback((text_format *)format, fallback);
    return ((text_format *)format)->real;
}

/* ---- IDWriteFontFallbackBuilder --------------------------------------------- */
typedef struct {                        /* never changes once made: shared by builder and fallbacks */
    LONG refs;
    IDWriteFontFallback *next;          /* AddMappings: another fallback is asked here (then the rest is unused) */
    DWRITE_UNICODE_RANGE *ranges;
    WCHAR **names;
    UINT32 nranges, nnames;
    IDWriteFontCollection *fonts;       /* NULL: Windows' */
    WCHAR *locale, *base;
    FLOAT scale;
} mapping;

typedef struct {
    const void *const *vtbl;
    LONG refs;
    factory_wrap *fac;
    UINT32 n, room;
    mapping **maps;
} mappings;                             /* the builder, and a fallback it made */

static const void *const g_builder_vtbl[6];
static const void *const g_fallback_vtbl[4];

static void drop_mapping(mapping *m)
{
    UINT32 i;
    if (!m || InterlockedDecrement(&m->refs)) return;
    for (i = 0; i < m->nnames; i++) dw_free(m->names[i]);
    dw_free(m->names);
    dw_free(m->ranges);
    dw_free(m->locale);
    dw_free(m->base);
    DW_RELEASE(m->fonts);
    DW_RELEASE(m->next);
    dw_free(m);
}

static HRESULT STDMETHODCALLTYPE ms_query(mappings *b, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!iid || (!IsEqualGUID(iid, &g_iid_unknown) && !IsEqualGUID(iid, b->vtbl == g_builder_vtbl ? &g_iid_fbbuilder : &g_iid_fallback)))
        return E_NOINTERFACE;
    InterlockedIncrement(&b->refs);
    *out = b;
    return S_OK;
}
static ULONG STDMETHODCALLTYPE ms_addref(mappings *b) { return (ULONG)InterlockedIncrement(&b->refs); }
static ULONG STDMETHODCALLTYPE ms_release(mappings *b)
{
    LONG n = InterlockedDecrement(&b->refs);
    if (!n) {
        UINT32 i;
        for (i = 0; i < b->n; i++) drop_mapping(b->maps[i]);
        dw_free(b->maps);
        ((IUnknown *)b->fac)->lpVtbl->Release((IUnknown *)b->fac);
        dw_free(b);
    }
    return (ULONG)n;
}

static mappings *new_mappings(factory_wrap *f, const void *const *vtbl)
{
    mappings *b = dw_zalloc(sizeof(*b));
    if (!b) return NULL;
    b->vtbl = vtbl;
    b->refs = 1;
    ((IUnknown *)(b->fac = f))->lpVtbl->AddRef((IUnknown *)f);
    return b;
}

static HRESULT add_mapping(mappings *b, mapping *m)     /* takes the reference */
{
    if (b->n == b->room) {
        UINT32 room = b->room ? b->room * 2 : 8;
        mapping **p = b->maps ? HeapReAlloc(GetProcessHeap(), 0, b->maps, room * sizeof(*p)) : dw_alloc(room * sizeof(*p));
        if (!p) { drop_mapping(m); return E_OUTOFMEMORY; }
        b->maps = p;
        b->room = room;
    }
    b->maps[b->n++] = m;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE bd_add(mappings *b, const DWRITE_UNICODE_RANGE *ranges, UINT32 nranges, const WCHAR **names, UINT32 nnames,
                                        IDWriteFontCollection *fonts, const WCHAR *locale, const WCHAR *base, FLOAT scale)
{
    mapping *m;
    UINT32 i;
    if (!ranges || !nranges || nranges > 0x110000 || !names || !nnames || nnames > 0x10000 || !(scale >= 0.0f)) return E_INVALIDARG;
    if (!(m = dw_zalloc(sizeof(*m)))) return E_OUTOFMEMORY;
    m->refs = 1;
    m->scale = scale;
    m->ranges = dw_alloc(nranges * sizeof(*ranges));
    m->names = dw_zalloc(nnames * sizeof(*m->names));
    if (locale && *locale) m->locale = dw_wcsdup(locale);
    if (base && *base) m->base = dw_wcsdup(base);
    if (!m->ranges || !m->names || (locale && *locale && !m->locale) || (base && *base && !m->base)) goto no_memory;
    vx_memcpy(m->ranges, ranges, (m->nranges = nranges) * sizeof(*ranges));
    for (i = 0; i < nnames; i++, m->nnames++) if (!(m->names[i] = dw_wcsdup(names[i] ? names[i] : L""))) goto no_memory;
    if (fonts) (m->fonts = fonts)->lpVtbl->AddRef(fonts);
    return add_mapping(b, m);
no_memory:
    drop_mapping(m);
    return E_OUTOFMEMORY;
}

static HRESULT STDMETHODCALLTYPE bd_add_all(mappings *b, IDWriteFontFallback *fb)
{
    mapping *m;
    if (!fb) return E_INVALIDARG;
    if (!(m = dw_zalloc(sizeof(*m)))) return E_OUTOFMEMORY;
    m->refs = 1;
    (m->next = fb)->lpVtbl->AddRef(fb);
    return add_mapping(b, m);
}

static HRESULT STDMETHODCALLTYPE bd_create(mappings *b, IDWriteFontFallback **out)
{
    mappings *f;
    UINT32 i;
    HRESULT hr = S_OK;
    if (!out) return E_INVALIDARG;
    *out = NULL;
    if (!(f = new_mappings(b->fac, g_fallback_vtbl))) return E_OUTOFMEMORY;
    for (i = 0; i < b->n && SUCCEEDED(hr); i++) {
        InterlockedIncrement(&b->maps[i]->refs);
        hr = add_mapping(f, b->maps[i]);
    }
    if (FAILED(hr)) { ms_release(f); return hr; }
    *out = (IDWriteFontFallback *)f;
    return S_OK;
}
static const void *const g_builder_vtbl[6] = {
    (void *)ms_query, (void *)ms_addref, (void *)ms_release, (void *)bd_add, (void *)bd_add_all, (void *)bd_create
};

HRESULT dwr_create_fbbuilder(factory_wrap *f, IDWriteFontFallbackBuilder **out)
{
    if (!out) return E_INVALIDARG;
    return (*out = (IDWriteFontFallbackBuilder *)new_mappings(f, g_builder_vtbl)) ? S_OK : E_OUTOFMEMORY;
}

/* ---- Choosing a font --------------------------------------------------------- */
typedef struct {                        /* what is asked for */
    const WCHAR *text, *locale, *family;
    UINT32 n;
    IDWriteFont *base;                  /* the program's font (it comes first), or NULL */
    IDWriteFontCollection *system;
    DWRITE_FONT_WEIGHT weight;
    DWRITE_FONT_STRETCH stretch;
    DWRITE_FONT_STYLE style;
} wanted;
typedef struct { IDWriteFont *font; IDWriteFontCollection *fonts; const WCHAR *name; UINT32 len; FLOAT scale; } found;

static BOOL covers(const mapping *m, UINT32 c)
{
    UINT32 i;
    for (i = 0; i < m->nranges; i++) if (c >= m->ranges[i].first && c <= m->ranges[i].last) return TRUE;
    return FALSE;
}
/* "zh" is for "zh-TW" too */
static BOOL for_locale(const WCHAR *mine, const WCHAR *text)
{
    SIZE_T n;
    if (!mine) return TRUE;
    n = vx_wcslen(mine);
    return text && !vx_wcsnicmp(mine, text, n) && (!text[n] || text[n] == '-');
}
static BOOL has(IDWriteFont *font, UINT32 c)
{
    BOOL yes = FALSE;
    return font && SUCCEEDED(font->lpVtbl->HasCharacter(font, c, &yes)) && yes;
}

/* *used: the name it has there (dwr_find_family_aliased) */
static IDWriteFont *font_of(IDWriteFontCollection *fonts, const WCHAR *name, const wanted *w, const WCHAR **used)
{
    IDWriteFontFamily *fam = NULL;
    IDWriteFont *font = NULL;
    UINT32 idx = 0;
    BOOL there = FALSE;
    if (fonts && name && *name && SUCCEEDED(dwr_find_family_aliased(fonts, name, &idx, &there, used)) && there &&
        SUCCEEDED(fonts->lpVtbl->GetFontFamily(fonts, idx, &fam)) && fam)
        fam->lpVtbl->GetFirstMatchingFont(fam, w->weight, w->stretch, w->style, &font);
    DW_RELEASE(fam);
    return font;
}

/* The program's own mapping for the first character: the font, and how far it reaches (as
 * in 8.1: the same mapping and the same font, up to what the program's font has itself) */
static BOOL choose(const mappings *f, const wanted *w, found *r)
{
    UINT32 i, k, units, c = dwr_code_at(w->text, 0, w->n, &units);
    for (i = 0; i < f->n; i++) {
        const mapping *m = f->maps[i];
        if (m->next) {
            if (*(const void *const **)m->next == g_fallback_vtbl && choose((const mappings *)m->next, w, r)) return TRUE;
            continue;
        }
        if (!covers(m, c) || !for_locale(m->locale, w->locale) || (m->base && (!w->family || vx_wcsicmp(m->base, w->family)))) continue;
        for (k = 0; k < m->nnames; k++) {
            r->fonts = m->fonts ? m->fonts : w->system;
            if (!has(r->font = font_of(r->fonts, m->names[k], w, &r->name), c)) { DW_RELEASE(r->font); continue; }
            r->scale = m->scale;
            for (r->len = units; r->len < w->n; r->len += units) {
                c = dwr_code_at(w->text, r->len, w->n, &units);
                if (!dwr_goes_along(c) && (!covers(m, c) || !has(r->font, c) || has(w->base, c))) break;
            }
            return TRUE;
        }
    }
    return FALSE;
}

/* The base family counts only together with a collection, and then comes first (8.1) */
static HRESULT STDMETHODCALLTYPE fb2_map(mappings *f, IDWriteTextAnalysisSource *source, UINT32 pos, UINT32 len,
                                         IDWriteFontCollection *fonts, const WCHAR *family,
                                         DWRITE_FONT_WEIGHT weight, DWRITE_FONT_STYLE style, DWRITE_FONT_STRETCH stretch,
                                         UINT32 *mapped, IDWriteFont **font, FLOAT *scale)
{
    WCHAR text[256];
    wanted w = { text, NULL, family, 0, NULL, NULL, weight, stretch, style };
    found r = { NULL };
    UINT32 i, units, k;
    BOOL first = FALSE;
    HRESULT hr;
    if (mapped) *mapped = 0;
    if (font) *font = NULL;
    if (scale) *scale = 1.0f;
    if (!source || !mapped || !font || !scale) return E_INVALIDARG;
    if (FAILED(hr = dwr_read_text(source, pos, len, text, ARRAYSIZE(text), &w.n)) || !w.n) return hr;
    if (FAILED(source->lpVtbl->GetLocaleName(source, pos, &k, &w.locale))) w.locale = NULL;
    if (!w.weight) w.weight = DWRITE_FONT_WEIGHT_NORMAL;
    if (!w.stretch) w.stretch = DWRITE_FONT_STRETCH_NORMAL;
    dwr_code_at(text, 0, w.n, &units);

    w.base = font_of(fonts, family, &w, NULL);
    if (w.base) {
        k = dwr_scan_run(w.base, text, w.n, &first);
        if (first) { *mapped = k; *font = w.base; return S_OK; }
    }
    f->fac->real->lpVtbl->GetSystemFontCollection(f->fac->real, &w.system, FALSE);
    if (choose(f, &w, &r)) {
        *mapped = r.len;
        *font = r.font;
        *scale = r.scale;
    } else {
        for (i = 0; i < f->n && !*font; i++) {              /* the system's, in their turn */
            IDWriteFontFallback *n = f->maps[i]->next;
            if (n && *(const void *const **)n != g_fallback_vtbl)
                hr = n->lpVtbl->MapCharacters(n, source, pos, len, fonts, family, weight, style, stretch, mapped, font, scale);
        }
        if (!*font) { *mapped = units; *scale = 1.0f; hr = S_OK; }
    }
    DW_RELEASE(w.system);
    DW_RELEASE(w.base);
    return hr;
}
static const void *const g_fallback_vtbl[4] = { (void *)ms_query, (void *)ms_addref, (void *)ms_release, (void *)fb2_map };

/* Windows' layout knows only its own fallback. The characters the format's font lacks and
 * the program has a mapping for get that mapping's font as if the program had set it.
 * (A family the program sets for part of the text later wins there; its missing
 * characters then come from Windows' own fallback.) */
void dwr_use_fallback(factory_wrap *f, IDWriteTextLayout *layout, const WCHAR *text, UINT32 len, IDWriteTextFormat *format, IDWriteFontFallback *fb)
{
    WCHAR locale[LOCALE_NAME_MAX_LENGTH], *family = NULL;
    wanted w = { NULL };
    IDWriteFontCollection *fonts = NULL;
    UINT32 pos, units, n;
    if (*(const void *const **)fb != g_fallback_vtbl || !text) return;
    if (FAILED(format->lpVtbl->GetLocaleName(format, locale, ARRAYSIZE(locale)))) locale[0] = 0;
    n = format->lpVtbl->GetFontFamilyNameLength(format) + 1;
    if (!(family = dw_zalloc(n * sizeof(WCHAR)))) return;
    format->lpVtbl->GetFontFamilyName(format, family, n);
    format->lpVtbl->GetFontCollection(format, &fonts);
    w.locale = locale;
    w.family = family;
    w.weight = format->lpVtbl->GetFontWeight(format);
    w.stretch = format->lpVtbl->GetFontStretch(format);
    w.style = format->lpVtbl->GetFontStyle(format);
    f->real->lpVtbl->GetSystemFontCollection(f->real, &w.system, FALSE);
    w.base = font_of(fonts ? fonts : w.system, family, &w, NULL);
    for (pos = 0; pos < len; pos += units) {
        UINT32 c = dwr_code_at(text, pos, len, &units);
        found r = { NULL };
        DWRITE_TEXT_RANGE range;
        if (c <= ' ' || dwr_goes_along(c) || has(w.base, c)) continue;
        w.text = text + pos;
        w.n = len - pos;
        if (!choose((const mappings *)fb, &w, &r)) continue;
        range.startPosition = pos;
        range.length = units = r.len;
        layout->lpVtbl->SetFontCollection(layout, dwr_unwrap_fc(r.fonts), range);
        layout->lpVtbl->SetFontFamilyName(layout, r.name, range);
        if (r.scale > 0.0f && r.scale != 1.0f) layout->lpVtbl->SetFontSize(layout, format->lpVtbl->GetFontSize(format) * r.scale, range);
        DW_RELEASE(r.font);
    }
    DW_RELEASE(w.base);
    DW_RELEASE(w.system);
    DW_RELEASE(fonts);
    dw_free(family);
}
