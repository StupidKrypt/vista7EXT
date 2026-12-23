/* render.c - rendering parameters, rendering modes and grayscale glyphs for
 * DirectWrite versions that lack them. What is said here about Windows was
 * measured with its own DWrite.dll files (tests/dwrite), 8.1's as the model. */
#include "dwrvx_int.h"

/* ---- IDWriteRenderingParams3 ----------------------------------------------- */
/* Windows takes rendering parameters by looking into the object, not by calling it
 * (GetRecommendedRenderingMode, GetAlphaBlendParams; Direct2D passes them on). The
 * object is plain data in every version: gamma, contrast, [grayscale contrast,
 * with IDWriteRenderingParams1], ClearType level, pixel geometry, mode,
 * [grid fit, with IDWriteRenderingParams2], then a pointer to what Windows worked out
 * from them, NULL at first (IDWriteBitmapRenderTarget::DrawGlyphRun follows and sets it).
 * So the wrapper starts as a copy, with room for that pointer. */
typedef struct {
    const void *const *vtbl;
    UINT32 data[9];                     /* MUST stay second */
    void *windows[4];                   /* MUST stay third, and zero */
    LONG refs;
    IDWriteRenderingParams *real;
    FLOAT gray_contrast;
    DWRITE_GRID_FIT_MODE grid_fit;
    DWRITE_RENDERING_MODE1 mode;
} params;

static HRESULT STDMETHODCALLTYPE rp_query(params *r, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!iid) return E_INVALIDARG;
    if (IsEqualGUID(iid, &g_iid_unknown) || IsEqualGUID(iid, &g_iid_rp) ||
        IsEqualGUID(iid, &g_iid_rp1) || IsEqualGUID(iid, &g_iid_rp2) || IsEqualGUID(iid, &g_iid_rp3)) {
        InterlockedIncrement(&r->refs);
        *out = r;
        return S_OK;
    }
    return dwr_qi(r->real, iid, out);
}
static ULONG STDMETHODCALLTYPE rp_addref(params *r) { return (ULONG)InterlockedIncrement(&r->refs); }
static ULONG STDMETHODCALLTYPE rp_release(params *r)
{
    LONG n = InterlockedDecrement(&r->refs);
    if (!n) { DW_RELEASE(r->real); dw_free(r); }
    return (ULONG)n;
}
static FLOAT STDMETHODCALLTYPE rp_gamma(params *r) { return r->real->lpVtbl->GetGamma(r->real); }
static FLOAT STDMETHODCALLTYPE rp_contrast(params *r) { return r->real->lpVtbl->GetEnhancedContrast(r->real); }
static FLOAT STDMETHODCALLTYPE rp_ct(params *r) { return r->real->lpVtbl->GetClearTypeLevel(r->real); }
static DWRITE_PIXEL_GEOMETRY STDMETHODCALLTYPE rp_geom(params *r) { return r->real->lpVtbl->GetPixelGeometry(r->real); }
static DWRITE_RENDERING_MODE STDMETHODCALLTYPE rp_mode(params *r) { return r->real->lpVtbl->GetRenderingMode(r->real); }
static FLOAT STDMETHODCALLTYPE rp_gray(params *r) { return r->gray_contrast; }
static DWRITE_GRID_FIT_MODE STDMETHODCALLTYPE rp_grid(params *r) { return r->grid_fit; }
static DWRITE_RENDERING_MODE1 STDMETHODCALLTYPE rp_mode1(params *r) { return r->mode; }

static const void *const g_rp3_vtbl[11] = {
    (void *)rp_query, (void *)rp_addref, (void *)rp_release,
    (void *)rp_gamma, (void *)rp_contrast, (void *)rp_ct, (void *)rp_geom, (void *)rp_mode,
    (void *)rp_gray, (void *)rp_grid, (void *)rp_mode1
};

/* GetGrayscaleEnhancedContrast without IDWriteRenderingParams1: 1.0, what 7 with
 * KB2670838, 8 and 8.1 have on a display nobody has tuned */
HRESULT dwr_wrap_params(IDWriteRenderingParams *real, void **out)
{
    IDWriteRenderingParams1 *r1 = NULL;
    IDWriteRenderingParams2 *r2 = NULL;
    const UINT32 *from = (const UINT32 *)((void *const *)real + 1);
    FLOAT gamma = real->lpVtbl->GetGamma(real);
    params *w = dw_zalloc(sizeof(*w));
    if (!w) return E_OUTOFMEMORY;
    w->vtbl = g_rp3_vtbl;
    w->refs = 1;
    (w->real = real)->lpVtbl->AddRef(real);
    dwr_qi(real, &g_iid_rp1, (void **)&r1);
    dwr_qi(real, &g_iid_rp2, (void **)&r2);
    w->gray_contrast = r1 ? r1->lpVtbl->GetGrayscaleEnhancedContrast(r1) : 1.0f;
    w->grid_fit = r2 ? r2->lpVtbl->GetGridFitMode(r2) : DWRITE_GRID_FIT_MODE_DEFAULT;
    w->mode = (DWRITE_RENDERING_MODE1)real->lpVtbl->GetRenderingMode(real);
    if (from[0] == *(const UINT32 *)&gamma)         /* (else: not the object known above) */
        vx_memcpy(w->data, from, (7 + !!r1 + !!r2) * sizeof(UINT32));
    DW_RELEASE(r1);
    DW_RELEASE(r2);
    *out = w;
    return S_OK;
}

/* For Windows' methods that keep something in the object: theirs, which also frees it */
IDWriteRenderingParams *dwr_unwrap_params(IDWriteRenderingParams *rp)
{
    return rp && ((params *)rp)->vtbl == g_rp3_vtbl ? ((params *)rp)->real : rp;
}

DWRITE_RENDERING_MODE dwr_mode0(DWRITE_RENDERING_MODE1 mode)
{
    /* NATURAL_SYMMETRIC_DOWNSAMPLED (Windows 10): the same look, made another way */
    return (int)mode > (int)DWRITE_RENDERING_MODE_OUTLINE ? DWRITE_RENDERING_MODE_NATURAL_SYMMETRIC : (DWRITE_RENDERING_MODE)mode;
}

HRESULT dwr_make_params(factory_wrap *f, FLOAT gamma, FLOAT contrast, FLOAT gray, FLOAT ct, DWRITE_PIXEL_GEOMETRY geom,
                        DWRITE_RENDERING_MODE1 mode, DWRITE_GRID_FIT_MODE grid, void **out)
{
    IDWriteRenderingParams *base = NULL;
    HRESULT hr;
    if (!out) return E_POINTER;
    *out = NULL;
    if (!(gray >= 0.0f)) return E_INVALIDARG;
    if (f->real2)
        hr = f->real2->lpVtbl->CreateCustomRenderingParams(f->real2, gamma, contrast, gray, ct, geom, dwr_mode0(mode), grid, (IDWriteRenderingParams2 **)&base);
    else if (f->real1)
        hr = f->real1->lpVtbl->CreateCustomRenderingParams(f->real1, gamma, contrast, gray, ct, geom, dwr_mode0(mode), (IDWriteRenderingParams1 **)&base);
    else
        hr = f->real->lpVtbl->CreateCustomRenderingParams(f->real, gamma, contrast, ct, geom, dwr_mode0(mode), &base);
    if (FAILED(hr) || !base) return FAILED(hr) ? hr : E_FAIL;
    hr = dwr_wrap_params(base, out);
    DW_RELEASE(base);
    if (SUCCEEDED(hr)) {
        params *w = *out;
        w->gray_contrast = gray;
        w->grid_fit = grid;
        w->mode = mode;
    }
    return hr;
}

/* ---- GetRecommendedRenderingMode -------------------------------------------- */
/* sqrtf, without a runtime library */
static inline float root(float x) { __asm__("fsqrt" : "+t"(x)); return x; }

/* IDWriteFontFace2's method for faces that have only IDWriteFontFace's. The size
 * that counts is that in pixels on the screen, stretched as far as the matrix
 * stretches anything (its largest singular value). From 100 (or 350, for text
 * that need not be smooth) glyphs are drawn as outlines. Below, the font's "gasp" table
 * decides, which the old method reads for us; text that does not stand
 * upright gets the mode that is smooth both ways. A mode in the parameters
 * comes before all that. Windows' method takes no parameters for "the
 * default ones"; the old one refuses that with E_INVALIDARG. */
HRESULT dwr_recommend(factory_wrap *f, IDWriteFontFace *real, FLOAT em, FLOAT dpix, FLOAT dpiy, const DWRITE_MATRIX *m, BOOL sideways,
                      DWRITE_OUTLINE_THRESHOLD threshold, DWRITE_MEASURING_MODE measuring, IDWriteRenderingParams *rp,
                      DWRITE_RENDERING_MODE *mode, DWRITE_GRID_FIT_MODE *grid)
{
    static const DWRITE_MATRIX one = { 1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f };
    DWRITE_RENDERING_MODE r = rp ? rp->lpVtbl->GetRenderingMode(rp) : DWRITE_RENDERING_MODE_DEFAULT;
    DWRITE_GRID_FIT_MODE g = DWRITE_GRID_FIT_MODE_DEFAULT;
    IDWriteRenderingParams2 *r2 = NULL;
    float size = em * (dpix > dpiy ? dpix : dpiy) / 96.0f, sum, det;
    HRESULT hr;
    if (mode) *mode = DWRITE_RENDERING_MODE_DEFAULT;
    if (grid) *grid = DWRITE_GRID_FIT_MODE_DEFAULT;
    if (!mode || !(em > 0.0f) || !(dpix > 0.0f) || !(dpiy > 0.0f) || (UINT)threshold > DWRITE_OUTLINE_THRESHOLD_ALIASED) return E_INVALIDARG;
    if (!m) m = &one;
    sum = m->m11 * m->m11 + m->m12 * m->m12 + m->m21 * m->m21 + m->m22 * m->m22;
    det = m->m11 * m->m22 - m->m12 * m->m21;
    det = sum * sum - 4.0f * det * det;
    size *= root((sum + root(det > 0.0f ? det : 0.0f)) * 0.5f);

    if (rp && SUCCEEDED(rp->lpVtbl->QueryInterface(rp, &g_iid_rp2, (void **)&r2)) && r2) {
        g = r2->lpVtbl->GetGridFitMode(r2);
        DW_RELEASE(r2);
    }
    if (r == DWRITE_RENDERING_MODE_DEFAULT) {
        if (size >= (threshold == DWRITE_OUTLINE_THRESHOLD_ALIASED ? 350.0f : 100.0f)) r = DWRITE_RENDERING_MODE_OUTLINE;
        else {
            BOOL straight = !m->m12 && !m->m21, quarter = !m->m11 && !m->m22;
            if (f && !f->cached_rp) {
                IDWriteRenderingParams *p = NULL;
                f->real->lpVtbl->CreateRenderingParams(f->real, &p);
                if (InterlockedCompareExchangePointer((void **)&f->cached_rp, p, NULL)) DW_RELEASE(p);
            }
            hr = real->lpVtbl->GetRecommendedRenderingMode(real, size > 0.0f ? size : em, 1.0f, measuring, f ? f->cached_rp : rp, &r);
            if (FAILED(hr)) return hr;
            if (r == DWRITE_RENDERING_MODE_NATURAL && !(sideways ? quarter : straight)) r = DWRITE_RENDERING_MODE_NATURAL_SYMMETRIC;
        }
    }
    *mode = r;
    if (!grid) return S_OK;
    /* hinting needs one axis of the glyph along one of the screen */
    if (g == DWRITE_GRID_FIT_MODE_DEFAULT)
        g = r == DWRITE_RENDERING_MODE_OUTLINE || (m->m11 && m->m12 && m->m21 && m->m22) ? DWRITE_GRID_FIT_MODE_DISABLED : DWRITE_GRID_FIT_MODE_ENABLED;
    *grid = g;
    return S_OK;
}

/* ---- Grayscale --------------------------------------------------------------- */
/* DWRITE_TEXT_ANTIALIAS_MODE_GRAYSCALE came with IDWriteFactory2. Without it only
 * ClearType is smooth, and that analysis has nothing of the texture type that
 * grayscale uses: "an empty rectangle if there are no glyphs of the specified
 * texture type" (GetAlphaTextureBounds). gpui draws all text that way.
 *
 * ClearType's three values per pixel are each the coverage of a window one pixel wide,
 * centred on that third of the pixel. So the middle one is the coverage of the
 * pixel itself, which is what grayscale is. Against 8.1's own grayscale (125,000
 * pixels, 4 fonts, 9 sizes) a least squares fit gives it the weight 0.88 and the
 * others 0.07; what remains is that ClearType counts 6 samples across a pixel
 * and grayscale 8. The mean of the three would blur the glyph over 5/3 pixels. */
typedef struct {
    const void *const *vtbl;
    LONG refs;
    IDWriteGlyphRunAnalysis *real;      /* ClearType */
} gray;

static HRESULT STDMETHODCALLTYPE ga_query(gray *a, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!iid || (!IsEqualGUID(iid, &g_iid_unknown) && !IsEqualGUID(iid, &g_iid_analysis))) return E_NOINTERFACE;
    InterlockedIncrement(&a->refs);
    *out = a;
    return S_OK;
}
static ULONG STDMETHODCALLTYPE ga_addref(gray *a) { return (ULONG)InterlockedIncrement(&a->refs); }
static ULONG STDMETHODCALLTYPE ga_release(gray *a)
{
    LONG n = InterlockedDecrement(&a->refs);
    if (!n) { DW_RELEASE(a->real); dw_free(a); }
    return (ULONG)n;
}
static HRESULT STDMETHODCALLTYPE ga_bounds(gray *a, DWRITE_TEXTURE_TYPE type, RECT *box)
{
    if (!box) return E_INVALIDARG;
    box->left = box->top = box->right = box->bottom = 0;
    if (type == DWRITE_TEXTURE_CLEARTYPE_3x1) return S_OK;
    if (type != DWRITE_TEXTURE_ALIASED_1x1) return E_INVALIDARG;
    /* (ClearType's own rectangle: up to an empty column wider at either side) */
    return a->real->lpVtbl->GetAlphaTextureBounds(a->real, DWRITE_TEXTURE_CLEARTYPE_3x1, box);
}
static HRESULT STDMETHODCALLTYPE ga_texture(gray *a, DWRITE_TEXTURE_TYPE type, const RECT *box, BYTE *to, UINT32 room)
{
    UINT64 w, n, i;
    BYTE *ct;
    HRESULT hr;
    if (!box || !to || box->left >= box->right || box->top >= box->bottom) return E_INVALIDARG;
    if (type == DWRITE_TEXTURE_CLEARTYPE_3x1) return 0x88985009; /* DWRITE_E_UNSUPPORTEDOPERATION */
    if (type != DWRITE_TEXTURE_ALIASED_1x1) return E_INVALIDARG;
    w = (UINT64)((INT64)box->right - box->left);
    n = w * (UINT64)((INT64)box->bottom - box->top);
    if (n > room) return HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER);
    if (n > 0x7FFFFFFF / 3 || !(ct = dw_alloc((SIZE_T)n * 3))) return E_OUTOFMEMORY;
    hr = a->real->lpVtbl->CreateAlphaTexture(a->real, DWRITE_TEXTURE_CLEARTYPE_3x1, box, ct, (UINT32)n * 3);
    if (SUCCEEDED(hr)) for (i = 0; i < n; i++) to[i] = ct[3 * i + 1];
    dw_free(ct);
    return hr;
}
static HRESULT STDMETHODCALLTYPE ga_blend(gray *a, IDWriteRenderingParams *rp, FLOAT *gamma, FLOAT *contrast, FLOAT *ct)
{
    IDWriteRenderingParams1 *r1 = NULL;
    if (!rp || !gamma || !contrast || !ct) return E_INVALIDARG;
    *gamma = rp->lpVtbl->GetGamma(rp);
    *contrast = 1.0f;
    *ct = 0.0f;
    if (SUCCEEDED(rp->lpVtbl->QueryInterface(rp, &g_iid_rp1, (void **)&r1)) && r1) {
        *contrast = r1->lpVtbl->GetGrayscaleEnhancedContrast(r1);
        DW_RELEASE(r1);
    }
    return S_OK;
}
static const void *const g_gray_vtbl[6] = {
    (void *)ga_query, (void *)ga_addref, (void *)ga_release, (void *)ga_bounds, (void *)ga_texture, (void *)ga_blend
};

/* IDWriteFactory2's CreateGlyphRunAnalysis on a factory without it (run: with Windows' own face) */
HRESULT dwr_analysis(IDWriteFactory *real, const DWRITE_GLYPH_RUN *run, const DWRITE_MATRIX *m, DWRITE_RENDERING_MODE mode,
                     DWRITE_MEASURING_MODE measuring, DWRITE_GRID_FIT_MODE grid, DWRITE_TEXT_ANTIALIAS_MODE aa,
                     FLOAT ox, FLOAT oy, IDWriteGlyphRunAnalysis **out)
{
    /* "Do not hint" cannot be said to the old method, but it does not hint text that is
     * turned, however little. 1/32768 moves a glyph 2,000 pixels away by 1/16 pixel;
     * Windows 8 takes less than about 1/100000 for straight. */
    static const float tilt = 1.0f / 32768;
    DWRITE_MATRIX turned;
    IDWriteGlyphRunAnalysis *base = NULL;
    gray *w;
    HRESULT hr;
    if (!out) return E_INVALIDARG;
    *out = NULL;
    if ((UINT)grid > DWRITE_GRID_FIT_MODE_ENABLED || (UINT)aa > DWRITE_TEXT_ANTIALIAS_MODE_GRAYSCALE) return E_INVALIDARG;
    if (grid == DWRITE_GRID_FIT_MODE_DISABLED && mode != DWRITE_RENDERING_MODE_ALIASED) {
        static const DWRITE_MATRIX one = { 1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f };
        const DWRITE_MATRIX *b = m ? m : &one;
        if (!b->m11 || !b->m12 || !b->m21 || !b->m22) {
            turned.m11 = b->m11 + tilt * b->m21; turned.m12 = b->m12 + tilt * b->m22;
            turned.m21 = b->m21 - tilt * b->m11; turned.m22 = b->m22 - tilt * b->m12;
            turned.dx = b->dx; turned.dy = b->dy;
            m = &turned;
        }
    }
    hr = real->lpVtbl->CreateGlyphRunAnalysis(real, run, 1.0f, m, mode, measuring, ox, oy, &base);
    if (FAILED(hr) || !base) return FAILED(hr) ? hr : E_FAIL;
    if (aa != DWRITE_TEXT_ANTIALIAS_MODE_GRAYSCALE || mode == DWRITE_RENDERING_MODE_ALIASED) { *out = base; return S_OK; }
    if (!(w = dw_zalloc(sizeof(*w)))) { DW_RELEASE(base); return E_OUTOFMEMORY; }
    w->vtbl = g_gray_vtbl;
    w->refs = 1;
    w->real = base;
    *out = (IDWriteGlyphRunAnalysis *)w;
    return S_OK;
}
