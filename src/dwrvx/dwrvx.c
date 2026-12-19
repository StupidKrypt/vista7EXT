/* dwrvx.dll - DirectWrite companion for Windows Vista, 7, 8 and 8.1.
 *
 * Implements IDWriteFactory1..5 wrappers on top of Vista/7/8's DirectWrite:
 *   - Direct interception of DWriteCreateFactory(..., IID_IDWriteFactory1..5)
 *     and QueryInterface with identity-preserving cached factory wrappers
 *   - Native IDWriteFactory1/2 slot forwarding on Win7+PU / Win8 / Win8.1
 *   - IDWriteFactory3::CreateGlyphRunAnalysis (fixes Chrome invisible text!)
 *   - IDWriteFactory3::GetSystemFontCollection / GetSystemFontSet /
 *     CreateFontSetBuilder / CreateFontCollectionFromFontSet / CreateFontFaceReference
 *   - IDWriteFactory1/2/3::CreateCustomRenderingParams (IDWriteRenderingParams1..3)
 *   - IDWriteFactory5::CreateInMemoryFontFileLoader (for web/bundled fonts)
 *   - Fast-path IDWriteFontFallback::MapCharacters with font family aliasing
 */
#include "dwrvx_int.h"

/* ---- Exact GUIDs (no -luuid dependency) ------------------------------------ */
const GUID g_iid_unknown   = { 0x00000000, 0x0000, 0x0000, { 0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
const GUID g_iid_factory   = { 0xb859ee5a, 0xd838, 0x4b5b, { 0xa2, 0xe8, 0x1a, 0xdc, 0x7d, 0x93, 0xdb, 0x48 } };
const GUID g_iid_factory1  = { 0x30572f99, 0xdac6, 0x41db, { 0xa1, 0x6e, 0x04, 0x86, 0x30, 0x7e, 0x60, 0x6a } };
const GUID g_iid_factory2  = { 0x0439fc60, 0xca44, 0x4994, { 0x8d, 0xee, 0x3a, 0x9a, 0xf7, 0xb7, 0x32, 0xec } };
const GUID g_iid_factory3  = { 0x9a1b41c3, 0xd3bb, 0x466a, { 0x87, 0xfc, 0xfe, 0x67, 0x55, 0x6a, 0x3b, 0x65 } };
const GUID g_iid_factory4  = { 0x4b0b5bd3, 0x0797, 0x4549, { 0x8a, 0xc5, 0xfe, 0x91, 0x5c, 0xc5, 0x38, 0x56 } };
const GUID g_iid_factory5  = { 0x958db99a, 0xbe2a, 0x4f09, { 0xaf, 0x7d, 0x65, 0x18, 0x98, 0x03, 0xd1, 0xd3 } };
const GUID g_iid_rp        = { 0x2f0da53a, 0x2add, 0x47cd, { 0x82, 0xee, 0xd9, 0xec, 0x34, 0x68, 0x8e, 0x75 } };
const GUID g_iid_rp1       = { 0x94413cf4, 0xa6fc, 0x4248, { 0x8b, 0x50, 0x66, 0x74, 0x34, 0x8f, 0xca, 0xd3 } };
const GUID g_iid_rp2       = { 0xf9d711c3, 0x9777, 0x40ae, { 0x87, 0xe8, 0x3e, 0x5a, 0xf9, 0xbf, 0x09, 0x48 } };
const GUID g_iid_rp3       = { 0xb7924baa, 0x391b, 0x412a, { 0x8c, 0x5c, 0xe4, 0x4c, 0xc2, 0xd8, 0x67, 0xdc } };
const GUID g_iid_fc        = { 0xa84cee02, 0x3eea, 0x4eee, { 0xa8, 0x27, 0x87, 0xc1, 0xa0, 0x2a, 0x0f, 0xcc } };
const GUID g_iid_fc1       = { 0x53585141, 0xd9f8, 0x4095, { 0x83, 0x21, 0xd7, 0x3c, 0xf6, 0xbd, 0x11, 0x6c } };
const GUID g_iid_fl        = { 0x1a0d8438, 0x1d97, 0x4ec1, { 0xae, 0xf9, 0xa2, 0xfb, 0x86, 0xed, 0x6a, 0xcb } };
const GUID g_iid_fl1       = { 0xda20d8ef, 0x812a, 0x4c43, { 0x98, 0x02, 0x62, 0xec, 0x4a, 0xbd, 0x7a, 0xde } };
const GUID g_iid_ffam      = { 0xda20d8ef, 0x812a, 0x4c43, { 0x98, 0x02, 0x62, 0xec, 0x4a, 0xbd, 0x7a, 0xdd } };
const GUID g_iid_ffam1     = { 0xda20d8ef, 0x812a, 0x4c43, { 0x98, 0x02, 0x62, 0xec, 0x4a, 0xbd, 0x7a, 0xdf } };
const GUID g_iid_font      = { 0xacd16696, 0x8c14, 0x4f5d, { 0x87, 0x7e, 0xfe, 0x3f, 0xc1, 0xd3, 0x27, 0x37 } };
const GUID g_iid_font1     = { 0xacd16696, 0x8c14, 0x4f5d, { 0x87, 0x7e, 0xfe, 0x3f, 0xc1, 0xd3, 0x27, 0x38 } };
const GUID g_iid_font2     = { 0x29748ed6, 0x8c9c, 0x4a6a, { 0xbe, 0x0b, 0xd9, 0x12, 0xe8, 0x53, 0x89, 0x44 } };
const GUID g_iid_font3     = { 0x29748ed6, 0x8c9c, 0x4a6a, { 0xbe, 0x0b, 0xd9, 0x12, 0xe8, 0x53, 0x89, 0x44 } };
const GUID g_iid_fface     = { 0x5f49804d, 0x7024, 0x4d43, { 0xbf, 0xa9, 0xd2, 0x59, 0x84, 0xf5, 0x38, 0x49 } };
const GUID g_iid_fface1    = { 0xa71efdb4, 0x9fdb, 0x4838, { 0xad, 0x90, 0xcf, 0xc3, 0xbe, 0x8c, 0x3d, 0xaf } };
const GUID g_iid_fface2    = { 0xd8b768ff, 0x64bc, 0x4e66, { 0x98, 0x2b, 0xec, 0x8e, 0x87, 0xf6, 0x93, 0xf7 } };
const GUID g_iid_fface3    = { 0xd37d7598, 0x09be, 0x4222, { 0xa2, 0x36, 0x20, 0x81, 0x34, 0x1c, 0xc1, 0xf2 } };
const GUID g_iid_fontset   = { 0x53585141, 0xd9f8, 0x4095, { 0x83, 0x21, 0xd7, 0x3c, 0xf6, 0xbd, 0x11, 0x6b } };
const GUID g_iid_fsbuilder = { 0x2f642afe, 0x9c68, 0x4f40, { 0xb8, 0xbe, 0x45, 0x74, 0x01, 0xaf, 0xcb, 0x3d } };
const GUID g_iid_fsbuilder1= { 0x3ff7715f, 0x3cdc, 0x4dc6, { 0x9b, 0x72, 0xec, 0x56, 0x21, 0xdc, 0xca, 0xfd } };
const GUID g_iid_ffref     = { 0x5e7fa7ca, 0xdde3, 0x424c, { 0x89, 0xf0, 0x9f, 0xcd, 0x6f, 0xed, 0x58, 0xcd } };
const GUID g_iid_memloader = { 0xdc102f47, 0xa12d, 0x4b1c, { 0x82, 0x2d, 0x9e, 0x11, 0x7e, 0x33, 0x04, 0x3f } };
const GUID g_iid_ffloader  = { 0x727cad4e, 0xd6af, 0x4c9e, { 0x8a, 0x08, 0xd6, 0x95, 0xb1, 0x1c, 0xaa, 0x49 } };
const GUID g_iid_ffstream  = { 0x6d4865fe, 0x0ab8, 0x4d91, { 0x8f, 0x62, 0x5d, 0xd6, 0xbe, 0x34, 0xa3, 0xe0 } };
const GUID g_iid_locstr    = { 0x08256209, 0x099a, 0x4b34, { 0xb8, 0x6d, 0xc2, 0x2b, 0x11, 0x0e, 0x77, 0x71 } };
const GUID g_iid_strlist   = { 0xcfee3140, 0x1157, 0x47ca, { 0x8b, 0x85, 0x31, 0xbf, 0xcf, 0x3f, 0x2d, 0x0e } };
const GUID g_iid_dlqueue   = { 0xb71e6052, 0x5aea, 0x4fa3, { 0x83, 0x2e, 0xf6, 0x0d, 0x43, 0x1f, 0x7e, 0x91 } };
const GUID g_iid_fallback  = { 0xefa008f9, 0xf7a1, 0x48bf, { 0xb0, 0x5c, 0xf2, 0x24, 0x71, 0x3c, 0xc0, 0xff } };
const GUID g_iid_renderer  = { 0xef8a8135, 0x5cc6, 0x45fe, { 0x88, 0x25, 0xc5, 0xa0, 0x72, 0x4e, 0xb8, 0x19 } };
const GUID g_iid_snapping  = { 0xeaf3a2da, 0xecf4, 0x4d24, { 0xb6, 0x44, 0xb3, 0x4f, 0x68, 0x42, 0x02, 0x4b } };

/* ---- Factory wrapper cache & vtable hook table ----------------------------- */
typedef HRESULT (STDMETHODCALLTYPE *query_fn)(IUnknown *, REFIID, void **);
static SRWLOCK g_hook_lock = SRWLOCK_INIT;
static struct { void *const *vtbl; query_fn orig; } g_hooks[8];
static int g_nhooks;

static SRWLOCK g_wrap_lock = SRWLOCK_INIT;
static factory_wrap **g_wraps;
static UINT32 g_nwraps, g_capwraps;

static query_fn orig_qi_for(IUnknown *obj)
{
    void *const *vt = *(void *const **)obj;
    int i;
    AcquireSRWLockShared(&g_hook_lock);
    for (i = 0; i < g_nhooks; i++) {
        if (g_hooks[i].vtbl == vt) {
            query_fn fn = g_hooks[i].orig;
            ReleaseSRWLockShared(&g_hook_lock);
            return fn;
        }
    }
    ReleaseSRWLockShared(&g_hook_lock);
    return obj->lpVtbl->QueryInterface;
}

static BOOL is_wrapped_factory_iid(REFIID iid)
{
    return iid && (IsEqualGUID(iid, &g_iid_factory5) || IsEqualGUID(iid, &g_iid_factory4) ||
                   IsEqualGUID(iid, &g_iid_factory3) || IsEqualGUID(iid, &g_iid_factory2) ||
                   IsEqualGUID(iid, &g_iid_factory1) || IsEqualGUID(iid, &g_iid_factory));
}

static HRESULT STDMETHODCALLTYPE f_query(factory_wrap *f, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!iid) return E_INVALIDARG;
    if (IsEqualGUID(iid, &g_iid_unknown) || is_wrapped_factory_iid(iid)) {
        InterlockedIncrement(&f->refs);
        *out = f;
        return S_OK;
    }
    return orig_qi_for((IUnknown *)f->real)((IUnknown *)f->real, iid, out);
}

static ULONG STDMETHODCALLTYPE f_addref(factory_wrap *f) { return (ULONG)InterlockedIncrement(&f->refs); }

static ULONG STDMETHODCALLTYPE f_release(factory_wrap *f)
{
    LONG n;
    AcquireSRWLockExclusive(&g_wrap_lock);
    n = InterlockedDecrement(&f->refs);
    if (!n) {
        UINT32 i;
        for (i = 0; i < g_nwraps; i++) {
            if (g_wraps[i] == f) {
                g_wraps[i] = g_wraps[--g_nwraps];
                break;
            }
        }
    }
    ReleaseSRWLockExclusive(&g_wrap_lock);
    if (!n) {
        DW_RELEASE(f->cached_fb);
        DW_RELEASE(f->cached_fs);
        DW_RELEASE(f->cached_fc);
        DW_RELEASE(f->real5);
        DW_RELEASE(f->real4);
        DW_RELEASE(f->real3);
        DW_RELEASE(f->real2);
        DW_RELEASE(f->real1);
        DW_RELEASE(f->real);
        DW_RELEASE(f->canon);
        dw_free(f);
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
GO_ON(4)  GO_ON(5)  GO_ON(6)  GO_ON(7)  GO_ON(8)  GO_ON(9)  GO_ON(10) GO_ON(11)
GO_ON(12) GO_ON(13) GO_ON(14) GO_ON(16) GO_ON(17) GO_ON(18) GO_ON(19) GO_ON(20)
GO_ON(21) GO_ON(22)

static const DWRITE_GLYPH_RUN *unwrap_glyph_run(const DWRITE_GLYPH_RUN *run, DWRITE_GLYPH_RUN *copy)
{
    IDWriteFontFace *raw;
    if (!run || !run->fontFace) return run;
    raw = dwr_unwrap_fface(run->fontFace);
    if (raw == run->fontFace) return run;
    *copy = *run;
    copy->fontFace = raw;
    return copy;
}

/* Slot 23: IDWriteFactory::CreateGlyphRunAnalysis (unwrap fface3_wrap for native dwrite.dll) */
static HRESULT STDMETHODCALLTYPE f_analysis(factory_wrap *f, const DWRITE_GLYPH_RUN *run, FLOAT ppd,
                                            const DWRITE_MATRIX *m, DWRITE_RENDERING_MODE mode,
                                            DWRITE_MEASURING_MODE measuring, FLOAT ox, FLOAT oy,
                                            IDWriteGlyphRunAnalysis **out)
{
    DWRITE_GLYPH_RUN copy;
    return f->real->lpVtbl->CreateGlyphRunAnalysis(f->real, unwrap_glyph_run(run, &copy), ppd, m, mode, measuring, ox, oy, out);
}

/* Slot 3: IDWriteFactory::GetSystemFontCollection */
static HRESULT STDMETHODCALLTYPE f_get_sys_fc(factory_wrap *f, IDWriteFontCollection **out, BOOL check_updates)
{
    IDWriteFontCollection *base = NULL;
    IDWriteFontCollection1 *wrapped = NULL;
    HRESULT hr;
    if (!out) return E_POINTER;
    *out = NULL;
    if (FAILED(hr = f->real->lpVtbl->GetSystemFontCollection(f->real, &base, check_updates)) || !base)
        return FAILED(hr) ? hr : E_FAIL;
    hr = dwr_wrap_fc1(f, base, &wrapped);
    DW_RELEASE(base);
    *out = (IDWriteFontCollection *)wrapped;
    return hr;
}

/* Slot 15: IDWriteFactory::CreateTextFormat with font family aliasing */
static HRESULT STDMETHODCALLTYPE f_create_text_format(factory_wrap *f, const WCHAR *family, IDWriteFontCollection *fc,
                                                       DWRITE_FONT_WEIGHT weight, DWRITE_FONT_STYLE style,
                                                       DWRITE_FONT_STRETCH stretch, FLOAT size, const WCHAR *locale,
                                                       IDWriteTextFormat **out)
{
    const WCHAR *use_fam = family;
    IDWriteFontCollection *sys_fc = NULL;
    IDWriteFontCollection *raw_fc = dwr_unwrap_fc(fc);
    IDWriteFontCollection *chk_fc = raw_fc;
    if (family && *family && vx_find_font_alias(family)) {
        if (!chk_fc) {
            if (SUCCEEDED(f->real->lpVtbl->GetSystemFontCollection(f->real, &sys_fc, FALSE))) chk_fc = sys_fc;
        }
        if (chk_fc) {
            UINT32 idx = 0;
            BOOL ex = FALSE;
            dwr_find_family_aliased(chk_fc, family, &idx, &ex, &use_fam);
        }
        DW_RELEASE(sys_fc);
    }
    return f->real->lpVtbl->CreateTextFormat(f->real, use_fam, raw_fc, weight, style, stretch, size, locale, out);
}

/* ---- IDWriteRenderingParams3 wrapper -------------------------------------- */
typedef struct {
    const void *const *vtbl;
    LONG refs;
    IDWriteRenderingParams *real;
    FLOAT gray_contrast;
    DWRITE_GRID_FIT_MODE grid_fit;
    DWRITE_RENDERING_MODE1 rm1;
} rp3_wrap;

static HRESULT STDMETHODCALLTYPE rp_query(rp3_wrap *r, REFIID iid, void **out)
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
    return r->real->lpVtbl->QueryInterface(r->real, iid, out);
}
static ULONG STDMETHODCALLTYPE rp_addref(rp3_wrap *r) { return (ULONG)InterlockedIncrement(&r->refs); }
static ULONG STDMETHODCALLTYPE rp_release(rp3_wrap *r)
{
    LONG n = InterlockedDecrement(&r->refs);
    if (!n) { DW_RELEASE(r->real); dw_free(r); }
    return (ULONG)n;
}
static FLOAT STDMETHODCALLTYPE rp_gamma(rp3_wrap *r) { return r->real->lpVtbl->GetGamma(r->real); }
static FLOAT STDMETHODCALLTYPE rp_contrast(rp3_wrap *r) { return r->real->lpVtbl->GetEnhancedContrast(r->real); }
static FLOAT STDMETHODCALLTYPE rp_ct(rp3_wrap *r) { return r->real->lpVtbl->GetClearTypeLevel(r->real); }
static DWRITE_PIXEL_GEOMETRY STDMETHODCALLTYPE rp_geom(rp3_wrap *r) { return r->real->lpVtbl->GetPixelGeometry(r->real); }
static DWRITE_RENDERING_MODE STDMETHODCALLTYPE rp_mode(rp3_wrap *r) { return r->real->lpVtbl->GetRenderingMode(r->real); }
static FLOAT STDMETHODCALLTYPE rp_gray(rp3_wrap *r) { return r->gray_contrast; }
static DWRITE_GRID_FIT_MODE STDMETHODCALLTYPE rp_grid(rp3_wrap *r) { return r->grid_fit; }
static DWRITE_RENDERING_MODE1 STDMETHODCALLTYPE rp_mode1(rp3_wrap *r) { return r->rm1; }

static const void *const g_rp3_vtbl[11] = {
    (void *)rp_query, (void *)rp_addref, (void *)rp_release,
    (void *)rp_gamma, (void *)rp_contrast, (void *)rp_ct, (void *)rp_geom, (void *)rp_mode,
    (void *)rp_gray, (void *)rp_grid, (void *)rp_mode1
};

static DWRITE_RENDERING_MODE down_rm1(DWRITE_RENDERING_MODE1 rm1)
{
    if (rm1 == DWRITE_RENDERING_MODE1_NATURAL_SYMMETRIC_DOWNSAMPLED)
        return DWRITE_RENDERING_MODE_NATURAL_SYMMETRIC;
    if ((int)rm1 > (int)DWRITE_RENDERING_MODE_OUTLINE)
        return DWRITE_RENDERING_MODE_NATURAL_SYMMETRIC;
    return (DWRITE_RENDERING_MODE)rm1;
}

static HRESULT wrap_rp3(factory_wrap *f, FLOAT gamma, FLOAT contrast, FLOAT gray, FLOAT ct,
                        DWRITE_PIXEL_GEOMETRY geom, DWRITE_RENDERING_MODE1 rm1, DWRITE_GRID_FIT_MODE grid,
                        void **out)
{
    IDWriteRenderingParams *base = NULL;
    rp3_wrap *w;
    HRESULT hr;
    if (!out) return E_POINTER;
    *out = NULL;
    hr = f->real->lpVtbl->CreateCustomRenderingParams(f->real, gamma, contrast, ct, geom, down_rm1(rm1), &base);
    if (FAILED(hr) || !base) return FAILED(hr) ? hr : E_FAIL;
    w = dw_zalloc(sizeof(*w));
    if (!w) { DW_RELEASE(base); return E_OUTOFMEMORY; }
    w->vtbl = g_rp3_vtbl;
    w->refs = 1;
    w->real = base;
    w->gray_contrast = gray;
    w->grid_fit = grid;
    w->rm1 = rm1;
    *out = w;
    return S_OK;
}

/* ---- IDWriteFontFallback fast-path + layout fallback ---------------------- */
enum { LOOK_AT = 256 };
typedef struct { const void *const *vtbl; IUnknown *face; UINT32 len; } looker;

static HRESULT STDMETHODCALLTYPE lk_query(looker *l, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!IsEqualGUID(iid, &g_iid_unknown) && !IsEqualGUID(iid, &g_iid_snapping) && !IsEqualGUID(iid, &g_iid_renderer))
        return E_NOINTERFACE;
    *out = l;
    return S_OK;
}
static ULONG STDMETHODCALLTYPE lk_ref(looker *l) { return 1; }
static HRESULT STDMETHODCALLTYPE lk_nosnap(looker *l, void *ctx, BOOL *no) { *no = FALSE; return S_OK; }
static HRESULT STDMETHODCALLTYPE lk_transform(looker *l, void *ctx, FLOAT *m)
{
    m[0] = m[3] = 1.0f; m[1] = m[2] = m[4] = m[5] = 0.0f;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE lk_dip(looker *l, void *ctx, FLOAT *d) { *d = 1.0f; return S_OK; }
static HRESULT STDMETHODCALLTYPE lk_run(looker *l, void *ctx, FLOAT x, FLOAT y, DWRITE_MEASURING_MODE mode,
                                        const DWRITE_GLYPH_RUN *run, const DWRITE_GLYPH_RUN_DESCRIPTION *t, IUnknown *effect)
{
    if (!l->face && run && run->fontFace && t && t->textPosition == 0 && t->stringLength) {
        (l->face = (IUnknown *)run->fontFace)->lpVtbl->AddRef((IUnknown *)run->fontFace);
        l->len = t->stringLength;
    }
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE lk_line(looker *l, void *ctx, FLOAT x, FLOAT y, const void *line, IUnknown *effect) { return S_OK; }
static HRESULT STDMETHODCALLTYPE lk_object(looker *l, void *ctx, FLOAT x, FLOAT y, IUnknown *o, BOOL side, BOOL rtl, IUnknown *effect) { return S_OK; }

static const void *const g_looker[10] = {
    (void *)lk_query, (void *)lk_ref, (void *)lk_ref, (void *)lk_nosnap, (void *)lk_transform, (void *)lk_dip,
    (void *)lk_run, (void *)lk_line, (void *)lk_line, (void *)lk_object
};

typedef struct {
    const void *const *vtbl;
    LONG refs;
    IDWriteFactory *real;
    IDWriteFontCollection *sys_fc;
} fallback;

static HRESULT STDMETHODCALLTYPE fb_query(fallback *b, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!iid || (!IsEqualGUID(iid, &g_iid_unknown) && !IsEqualGUID(iid, &g_iid_fallback))) return E_NOINTERFACE;
    InterlockedIncrement(&b->refs);
    *out = b;
    return S_OK;
}
static ULONG STDMETHODCALLTYPE fb_addref(fallback *b) { return (ULONG)InterlockedIncrement(&b->refs); }
static ULONG STDMETHODCALLTYPE fb_release(fallback *b)
{
    LONG n = InterlockedDecrement(&b->refs);
    if (!n) { DW_RELEASE(b->sys_fc); DW_RELEASE(b->real); dw_free(b); }
    return (ULONG)n;
}

static UINT32 code_at(const WCHAR *t, UINT32 i, UINT32 n, UINT32 *units)
{
    if (i + 1 < n && t[i] >= 0xD800 && t[i] < 0xDC00 && t[i + 1] >= 0xDC00 && t[i + 1] < 0xE000) {
        *units = 2;
        return 0x10000 + ((UINT32)(t[i] - 0xD800) << 10) + (t[i + 1] - 0xDC00);
    }
    *units = 1;
    return t[i];
}

static BOOL goes_along(UINT32 c)
{
    return (c >= 0x0300 && c < 0x0370) || (c >= 0x200B && c < 0x2010) || (c >= 0x20D0 && c < 0x2100) ||
           (c >= 0xFE00 && c < 0xFE10) || (c >= 0x1F3FB && c < 0x1F400) || (c >= 0xE0000 && c < 0xE0200);
}

static UINT32 scan_font_run(IDWriteFont *f, const WCHAR *text, UINT32 n, BOOL *first_has)
{
    UINT32 i = 0, units = 1;
    BOOL has0 = FALSE;
    while (i < n) {
        UINT32 c = code_at(text, i, n, &units);
        BOOL also = FALSE;
        if (i && goes_along(c)) { i += units; continue; }
        if (FAILED(f->lpVtbl->HasCharacter(f, c, &also))) also = FALSE;
        if (!i) has0 = also;
        else if (!also != !has0) break;
        i += units;
    }
    *first_has = has0;
    return i;
}

static HRESULT try_family_match(IDWriteFontCollection *fc, const WCHAR *family,
                                DWRITE_FONT_WEIGHT weight, DWRITE_FONT_STYLE style, DWRITE_FONT_STRETCH stretch,
                                UINT32 first_cp, IDWriteFont **out_font)
{
    UINT32 idx = 0;
    BOOL ex = FALSE;
    IDWriteFontFamily *fam = NULL;
    IDWriteFont *f = NULL;
    BOOL has = FALSE;
    *out_font = NULL;
    if (!fc || !family || !*family) return S_FALSE;
    if (FAILED(dwr_find_family_aliased(fc, family, &idx, &ex, NULL)) || !ex) return S_FALSE;
    if (FAILED(fc->lpVtbl->GetFontFamily(fc, idx, &fam)) || !fam) return S_FALSE;
    if (SUCCEEDED(fam->lpVtbl->GetFirstMatchingFont(fam, weight, stretch, style, &f)) && f) {
        if (SUCCEEDED(f->lpVtbl->HasCharacter(f, first_cp, &has)) && has) {
            *out_font = f;
            DW_RELEASE(fam);
            return S_OK;
        }
        DW_RELEASE(f);
    }
    DW_RELEASE(fam);
    return S_FALSE;
}

static HRESULT STDMETHODCALLTYPE fb_map(fallback *b, IDWriteTextAnalysisSource *source, UINT32 pos, UINT32 len,
                                        IDWriteFontCollection *fonts, const WCHAR *family,
                                        DWRITE_FONT_WEIGHT weight, DWRITE_FONT_STYLE style, DWRITE_FONT_STRETCH stretch,
                                        UINT32 *mapped, IDWriteFont **font, FLOAT *scale)
{
    static const WCHAR *const fallback_fams[] = {
        L"Segoe UI", L"Segoe UI Emoji", L"Segoe UI Symbol", L"Arial", L"Tahoma",
        L"Meiryo", L"Microsoft YaHei", L"Malgun Gothic", L"SimSun", L"Calibri",
        L"Lucida Sans Unicode", L"Cambria Math", L"MS Gothic", L"Times New Roman"
    };
    const WCHAR *locale_cjk = NULL;
    WCHAR text[LOOK_AT];
    const WCHAR *part, *locale = NULL;
    IDWriteTextFormat *format = NULL;
    IDWriteTextLayout *layout = NULL;
    IDWriteFont *f = NULL;
    looker l = { g_looker, NULL, 0 };
    UINT32 n = 0, i, units, plen, first_cp;
    BOOL has = FALSE;
    HRESULT hr = S_OK;

    if (mapped) *mapped = 0;
    if (font) *font = NULL;
    if (scale) *scale = 1.0f;
    if (!source || !mapped || !font || !scale) return E_INVALIDARG;
    if (!len) return S_OK;

    while (n < len && n < LOOK_AT) {
        part = NULL; plen = 0;
        if (FAILED(hr = source->lpVtbl->GetTextAtPosition(source, pos + n, &part, &plen))) return hr;
        if (!part || !plen) break;
        for (i = 0; i < plen && n < len && n < LOOK_AT; i++) text[n++] = part[i];
    }
    if (!n) return S_OK;
    if (n == LOOK_AT && len > LOOK_AT && text[n - 1] >= 0xD800 && text[n - 1] < 0xDC00) n--;
    if (FAILED(source->lpVtbl->GetLocaleName(source, pos, &plen, &locale)) || !locale) locale = L"";

    if ((int)weight == 0) weight = DWRITE_FONT_WEIGHT_NORMAL;
    if ((int)stretch == 0) stretch = DWRITE_FONT_STRETCH_NORMAL;

    if (!fonts) fonts = b->sys_fc;
    first_cp = code_at(text, 0, n, &units);

    /* Fast path 1: caller's base family (with alias resolution) */
    if (family && *family && try_family_match(fonts, family, weight, style, stretch, first_cp, &f) == S_OK && f) {
        UINT32 run_len = scan_font_run(f, text, n, &has);
        if (has) {
            *mapped = run_len;
            *font = f;
            return S_OK;
        }
        DW_RELEASE(f);
    }

    /* Fast path 1.5: locale-preferred CJK font before generic list */
    if (locale && locale[0] && locale[1]) {
        if (!vx_wcsnicmp(locale, L"zh", 2)) locale_cjk = L"Microsoft YaHei";
        else if (!vx_wcsnicmp(locale, L"ko", 2)) locale_cjk = L"Malgun Gothic";
        else if (!vx_wcsnicmp(locale, L"ja", 2)) locale_cjk = L"Meiryo";
    }
    if (locale_cjk && try_family_match(fonts, locale_cjk, weight, style, stretch, first_cp, &f) == S_OK && f) {
        UINT32 run_len = scan_font_run(f, text, n, &has);
        if (has) {
            *mapped = run_len;
            *font = f;
            return S_OK;
        }
        DW_RELEASE(f);
    }

    /* Fast path 2: prioritized system fallback families */
    for (i = 0; i < sizeof(fallback_fams) / sizeof(fallback_fams[0]); i++) {
        if (try_family_match(fonts, fallback_fams[i], weight, style, stretch, first_cp, &f) == S_OK && f) {
            UINT32 run_len = scan_font_run(f, text, n, &has);
            if (has) {
                *mapped = run_len;
                *font = f;
                return S_OK;
            }
            DW_RELEASE(f);
        }
    }

    /* Slow fallback: let DirectWrite TextLayout shape & select a font */
    {
        IDWriteFontCollection *raw_fonts = dwr_unwrap_fc(fonts);
        const WCHAR *use_fam = family ? family : L"";
        if (family && *family && raw_fonts && vx_find_font_alias(family)) {
            UINT32 fidx = 0;
            BOOL fex = FALSE;
            dwr_find_family_aliased(raw_fonts, family, &fidx, &fex, &use_fam);
        }
        hr = b->real->lpVtbl->CreateTextFormat(b->real, use_fam, raw_fonts, weight, style, stretch, 72.0f, locale, &format);
    }
    if (SUCCEEDED(hr) && format) {
        format->lpVtbl->SetWordWrapping(format, DWRITE_WORD_WRAPPING_NO_WRAP);
        if (source->lpVtbl->GetParagraphReadingDirection(source) == DWRITE_READING_DIRECTION_RIGHT_TO_LEFT)
            format->lpVtbl->SetReadingDirection(format, DWRITE_READING_DIRECTION_RIGHT_TO_LEFT);
        hr = b->real->lpVtbl->CreateTextLayout(b->real, text, n, format, 200.0f, 200.0f, &layout);
    }
    if (SUCCEEDED(hr) && layout)
        hr = layout->lpVtbl->Draw(layout, NULL, (IDWriteTextRenderer *)&l, 0.0f, 0.0f);
    if (SUCCEEDED(hr) && l.face && fonts &&
        FAILED(fonts->lpVtbl->GetFontFromFontFace(fonts, (IDWriteFontFace *)l.face, &f)))
        f = NULL;

    *mapped = units;
    if (f) {
        UINT32 cap = l.len && l.len <= n ? l.len : n;
        UINT32 run_len = scan_font_run(f, text, cap, &has);
        *mapped = run_len;
        if (has) { *font = f; f = NULL; }
    }
    DW_RELEASE(f);
    DW_RELEASE(l.face);
    DW_RELEASE(layout);
    DW_RELEASE(format);
    return hr;
}

static const void *const g_fb_table[4] = {
    (void *)fb_query, (void *)fb_addref, (void *)fb_release, (void *)fb_map
};

/* ---- IDWriteFactory1..5 slot implementations ------------------------------ */
/* [24] IDWriteFactory1::GetEudcFontCollection */
static HRESULT STDMETHODCALLTYPE f1_eudc(factory_wrap *f, IDWriteFontCollection **out, BOOL check_updates)
{
    if (f->real1) return f->real1->lpVtbl->GetEudcFontCollection(f->real1, out, check_updates);
    if (out) *out = NULL;
    return E_NOTIMPL;
}

/* [25] IDWriteFactory1::CreateCustomRenderingParams */
static HRESULT STDMETHODCALLTYPE f1_params(factory_wrap *f, FLOAT gamma, FLOAT contrast, FLOAT gray, FLOAT ct,
                                           DWRITE_PIXEL_GEOMETRY geom, DWRITE_RENDERING_MODE mode, IDWriteRenderingParams1 **out)
{
    if (f->real1) return f->real1->lpVtbl->CreateCustomRenderingParams(f->real1, gamma, contrast, gray, ct, geom, mode, out);
    return wrap_rp3(f, gamma, contrast, gray, ct, geom, (DWRITE_RENDERING_MODE1)mode, DWRITE_GRID_FIT_MODE_DEFAULT, (void **)out);
}

/* [26] IDWriteFactory2::GetSystemFontFallback */
static HRESULT STDMETHODCALLTYPE f2_fallback(factory_wrap *f, IDWriteFontFallback **out)
{
    fallback *b;
    if (!out) return E_POINTER;
    *out = NULL;
    if (f->real2) return f->real2->lpVtbl->GetSystemFontFallback(f->real2, out);
    AcquireSRWLockExclusive(&f->lock);
    if (f->cached_fb) {
        (*out = f->cached_fb)->lpVtbl->AddRef(f->cached_fb);
        ReleaseSRWLockExclusive(&f->lock);
        return S_OK;
    }
    b = dw_zalloc(sizeof(*b));
    if (!b) { ReleaseSRWLockExclusive(&f->lock); return E_OUTOFMEMORY; }
    b->vtbl = g_fb_table;
    b->refs = 1;
    (b->real = f->real)->lpVtbl->AddRef(f->real);
    f->real->lpVtbl->GetSystemFontCollection(f->real, &b->sys_fc, FALSE);
    f->cached_fb = (IDWriteFontFallback *)b;
    (*out = (IDWriteFontFallback *)b)->lpVtbl->AddRef((IDWriteFontFallback *)b);
    ReleaseSRWLockExclusive(&f->lock);
    return S_OK;
}

/* [27] IDWriteFactory2::CreateFontFallbackBuilder */
static HRESULT STDMETHODCALLTYPE f2_fb_builder(factory_wrap *f, IDWriteFontFallbackBuilder **out)
{
    if (f->real2) return f->real2->lpVtbl->CreateFontFallbackBuilder(f->real2, out);
    if (out) *out = NULL;
    return E_NOTIMPL;
}

/* [28] IDWriteFactory2::TranslateColorGlyphRun */
static HRESULT STDMETHODCALLTYPE f2_colours(factory_wrap *f, FLOAT ox, FLOAT oy, const DWRITE_GLYPH_RUN *run,
                                            const DWRITE_GLYPH_RUN_DESCRIPTION *desc, DWRITE_MEASURING_MODE mode,
                                            const DWRITE_MATRIX *m, UINT32 pal, IDWriteColorGlyphRunEnumerator **out)
{
    DWRITE_GLYPH_RUN copy;
    if (f->real2) return f->real2->lpVtbl->TranslateColorGlyphRun(f->real2, ox, oy, unwrap_glyph_run(run, &copy), desc, mode, m, pal, out);
    if (out) *out = NULL;
    return 0x8898500C /* DWRITE_E_NOCOLOR */;
}

/* [29] IDWriteFactory2::CreateCustomRenderingParams */
static HRESULT STDMETHODCALLTYPE f2_params(factory_wrap *f, FLOAT gamma, FLOAT contrast, FLOAT gray, FLOAT ct,
                                           DWRITE_PIXEL_GEOMETRY geom, DWRITE_RENDERING_MODE mode,
                                           DWRITE_GRID_FIT_MODE grid, IDWriteRenderingParams2 **out)
{
    if (f->real2) return f->real2->lpVtbl->CreateCustomRenderingParams(f->real2, gamma, contrast, gray, ct, geom, mode, grid, out);
    return wrap_rp3(f, gamma, contrast, gray, ct, geom, (DWRITE_RENDERING_MODE1)mode, grid, (void **)out);
}

/* [30] IDWriteFactory2::CreateGlyphRunAnalysis */
static HRESULT STDMETHODCALLTYPE f2_analysis(factory_wrap *f, const DWRITE_GLYPH_RUN *run, const DWRITE_MATRIX *m,
                                             DWRITE_RENDERING_MODE mode, DWRITE_MEASURING_MODE measuring,
                                             DWRITE_GRID_FIT_MODE grid, DWRITE_TEXT_ANTIALIAS_MODE aa,
                                             FLOAT ox, FLOAT oy, IDWriteGlyphRunAnalysis **out)
{
    DWRITE_GLYPH_RUN copy;
    const DWRITE_GLYPH_RUN *ur = unwrap_glyph_run(run, &copy);
    if (f->real2) return f->real2->lpVtbl->CreateGlyphRunAnalysis(f->real2, ur, m, mode, measuring, grid, aa, ox, oy, out);
    return f->real->lpVtbl->CreateGlyphRunAnalysis(f->real, ur, 1.0f, m, mode, measuring, ox, oy, out);
}

/* [31] IDWriteFactory3::CreateGlyphRunAnalysis (fixes Chrome invisible text!) */
static HRESULT STDMETHODCALLTYPE f3_analysis(factory_wrap *f, const DWRITE_GLYPH_RUN *run, const DWRITE_MATRIX *m,
                                             DWRITE_RENDERING_MODE1 mode1, DWRITE_MEASURING_MODE measuring,
                                             DWRITE_GRID_FIT_MODE grid, DWRITE_TEXT_ANTIALIAS_MODE aa,
                                             FLOAT ox, FLOAT oy, IDWriteGlyphRunAnalysis **out)
{
    DWRITE_GLYPH_RUN copy;
    const DWRITE_GLYPH_RUN *ur = unwrap_glyph_run(run, &copy);
    DWRITE_RENDERING_MODE mode;
    if (f->real3) return f->real3->lpVtbl->CreateGlyphRunAnalysis(f->real3, ur, m, mode1, measuring, grid, aa, ox, oy, out);
    mode = down_rm1(mode1);
    if (f->real2) return f->real2->lpVtbl->CreateGlyphRunAnalysis(f->real2, ur, m, mode, measuring, grid, aa, ox, oy, out);
    return f->real->lpVtbl->CreateGlyphRunAnalysis(f->real, ur, 1.0f, m, mode, measuring, ox, oy, out);
}

/* [32] IDWriteFactory3::CreateCustomRenderingParams */
static HRESULT STDMETHODCALLTYPE f3_params(factory_wrap *f, FLOAT gamma, FLOAT contrast, FLOAT gray, FLOAT ct,
                                           DWRITE_PIXEL_GEOMETRY geom, DWRITE_RENDERING_MODE1 mode1,
                                           DWRITE_GRID_FIT_MODE grid, IDWriteRenderingParams3 **out)
{
    if (f->real3) return f->real3->lpVtbl->CreateCustomRenderingParams(f->real3, gamma, contrast, gray, ct, geom, mode1, grid, out);
    return wrap_rp3(f, gamma, contrast, gray, ct, geom, mode1, grid, (void **)out);
}

/* [33] IDWriteFactory3::CreateFontFaceReference (from IDWriteFontFile) */
static HRESULT STDMETHODCALLTYPE f3_ffref_file(factory_wrap *f, IDWriteFontFile *file, UINT32 index,
                                               DWRITE_FONT_SIMULATIONS sim, IDWriteFontFaceReference **out)
{
    if (f->real3) return f->real3->lpVtbl->CreateFontFaceReference_1(f->real3, file, index, sim, out);
    return dwr_make_ffref(f, file, index, sim, NULL, NULL, NULL, NULL,
                          DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STRETCH_NORMAL, DWRITE_FONT_STYLE_NORMAL, out);
}

/* [34] IDWriteFactory3::CreateFontFaceReference (from path) */
static HRESULT STDMETHODCALLTYPE f3_ffref_path(factory_wrap *f, const WCHAR *path, const FILETIME *wt, UINT32 index,
                                               DWRITE_FONT_SIMULATIONS sim, IDWriteFontFaceReference **out)
{
    IDWriteFontFile *file = NULL;
    HRESULT hr;
    if (f->real3) return f->real3->lpVtbl->CreateFontFaceReference(f->real3, path, wt, index, sim, out);
    if (!out) return E_POINTER;
    *out = NULL;
    if (!path) return E_INVALIDARG;
    hr = f->real->lpVtbl->CreateFontFileReference(f->real, path, wt, &file);
    if (FAILED(hr) || !file) return FAILED(hr) ? hr : E_FAIL;
    hr = dwr_make_ffref(f, file, index, sim, NULL, NULL, NULL, NULL,
                        DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STRETCH_NORMAL, DWRITE_FONT_STYLE_NORMAL, out);
    DW_RELEASE(file);
    return hr;
}

/* [35] IDWriteFactory3::GetSystemFontSet */
static HRESULT STDMETHODCALLTYPE f3_sys_fontset(factory_wrap *f, IDWriteFontSet **out)
{
    if (f->real3) return f->real3->lpVtbl->GetSystemFontSet(f->real3, out);
    return dwr_get_sys_fontset(f, out);
}

/* [36] IDWriteFactory3::CreateFontSetBuilder */
static HRESULT STDMETHODCALLTYPE f3_fsbuilder(factory_wrap *f, IDWriteFontSetBuilder **out)
{
    if (f->real3) return f->real3->lpVtbl->CreateFontSetBuilder(f->real3, out);
    return dwr_create_fsbuilder(f, (IDWriteFontSetBuilder1 **)out);
}

/* [37] IDWriteFactory3::CreateFontCollectionFromFontSet */
static HRESULT STDMETHODCALLTYPE f3_fc_from_fs(factory_wrap *f, IDWriteFontSet *fs, IDWriteFontCollection1 **out)
{
    if (f->real3) return f->real3->lpVtbl->CreateFontCollectionFromFontSet(f->real3, fs, out);
    return dwr_create_fc_from_fontset(f, fs, out);
}

/* [38] IDWriteFactory3::GetSystemFontCollection */
static HRESULT STDMETHODCALLTYPE f3_sys_fc1(factory_wrap *f, BOOL downloadable, IDWriteFontCollection1 **out, BOOL check_updates)
{
    IDWriteFontCollection *base = NULL;
    HRESULT hr;
    if (f->real3) return f->real3->lpVtbl->GetSystemFontCollection(f->real3, downloadable, out, check_updates);
    if (!out) return E_POINTER;
    *out = NULL;
    if (FAILED(hr = f->real->lpVtbl->GetSystemFontCollection(f->real, &base, check_updates)) || !base)
        return FAILED(hr) ? hr : E_FAIL;
    hr = dwr_wrap_fc1(f, base, out);
    DW_RELEASE(base);
    return hr;
}

/* [39] IDWriteFactory3::GetFontDownloadQueue */
static HRESULT STDMETHODCALLTYPE f3_dlqueue(factory_wrap *f, IDWriteFontDownloadQueue **out)
{
    if (f->real3) return f->real3->lpVtbl->GetFontDownloadQueue(f->real3, out);
    return dwr_get_dl_queue(out);
}

/* [40] IDWriteFactory4::TranslateColorGlyphRun */
static HRESULT STDMETHODCALLTYPE f4_colours(factory_wrap *f, D2D1_POINT_2F origin, const DWRITE_GLYPH_RUN *run,
                                            const DWRITE_GLYPH_RUN_DESCRIPTION *desc, DWRITE_GLYPH_IMAGE_FORMATS fmts,
                                            DWRITE_MEASURING_MODE mode, const DWRITE_MATRIX *m, UINT32 pal,
                                            IDWriteColorGlyphRunEnumerator1 **out)
{
    DWRITE_GLYPH_RUN copy;
    if (f->real4) return f->real4->lpVtbl->TranslateColorGlyphRun(f->real4, origin, unwrap_glyph_run(run, &copy), desc, fmts, mode, m, pal, out);
    if (out) *out = NULL;
    return 0x8898500C /* DWRITE_E_NOCOLOR */;
}

/* [41] IDWriteFactory4::ComputeGlyphOrigins_1 */
static HRESULT STDMETHODCALLTYPE f4_origins1(factory_wrap *f, const DWRITE_GLYPH_RUN *run, D2D1_POINT_2F origin, D2D1_POINT_2F *out)
{
    DWRITE_GLYPH_RUN copy;
    UINT32 i;
    FLOAT x = origin.x;
    if (f->real4) return f->real4->lpVtbl->ComputeGlyphOrigins_1(f->real4, unwrap_glyph_run(run, &copy), origin, out);
    if (!run || !out) return E_INVALIDARG;
    for (i = 0; i < run->glyphCount; i++) {
        out[i].x = x + (run->glyphOffsets ? run->glyphOffsets[i].advanceOffset : 0.0f);
        out[i].y = origin.y - (run->glyphOffsets ? run->glyphOffsets[i].ascenderOffset : 0.0f);
        x += run->glyphAdvances ? run->glyphAdvances[i] : 0.0f;
    }
    return S_OK;
}

/* [42] IDWriteFactory4::ComputeGlyphOrigins */
static HRESULT STDMETHODCALLTYPE f4_origins(factory_wrap *f, const DWRITE_GLYPH_RUN *run, DWRITE_MEASURING_MODE mm,
                                            D2D1_POINT_2F origin, const DWRITE_MATRIX *m, D2D1_POINT_2F *out)
{
    DWRITE_GLYPH_RUN copy;
    if (f->real4) return f->real4->lpVtbl->ComputeGlyphOrigins(f->real4, unwrap_glyph_run(run, &copy), mm, origin, m, out);
    return f4_origins1(f, run, origin, out);
}

/* [43] IDWriteFactory5::CreateFontSetBuilder */
static HRESULT STDMETHODCALLTYPE f5_fsbuilder1(factory_wrap *f, IDWriteFontSetBuilder1 **out)
{
    if (f->real5) return f->real5->lpVtbl->CreateFontSetBuilder(f->real5, out);
    return dwr_create_fsbuilder(f, out);
}

/* [44] IDWriteFactory5::CreateInMemoryFontFileLoader */
static HRESULT STDMETHODCALLTYPE f5_memloader(factory_wrap *f, IDWriteInMemoryFontFileLoader **out)
{
    if (f->real5) return f->real5->lpVtbl->CreateInMemoryFontFileLoader(f->real5, out);
    return dwr_create_mem_loader(out);
}

/* [45] IDWriteFactory5::CreateHttpFontFileLoader */
static HRESULT STDMETHODCALLTYPE f5_httploader(factory_wrap *f, const WCHAR *url, const WCHAR *hdrs, IDWriteRemoteFontFileLoader **out)
{
    if (f->real5) return f->real5->lpVtbl->CreateHttpFontFileLoader(f->real5, url, hdrs, out);
    if (out) *out = NULL;
    return E_NOTIMPL;
}

/* [46] IDWriteFactory5::AnalyzeContainerType */
static DWRITE_CONTAINER_TYPE STDMETHODCALLTYPE f5_container(factory_wrap *f, const void *data, UINT32 sz)
{
    if (f->real5) return f->real5->lpVtbl->AnalyzeContainerType(f->real5, data, sz);
    return DWRITE_CONTAINER_TYPE_UNKNOWN;
}

/* [47] IDWriteFactory5::UnpackFontFile */
static HRESULT STDMETHODCALLTYPE f5_unpack(factory_wrap *f, DWRITE_CONTAINER_TYPE t, const void *d, UINT32 sz, IDWriteFontFileStream **out)
{
    if (f->real5) return f->real5->lpVtbl->UnpackFontFile(f->real5, t, d, sz, out);
    if (out) *out = NULL;
    return E_NOTIMPL;
}

static const void *const g_table[48] = {
    (void *)f_query, (void *)f_addref, (void *)f_release,
    (void *)f_get_sys_fc, (void *)go_on_4, (void *)go_on_5, (void *)go_on_6, (void *)go_on_7, (void *)go_on_8, (void *)go_on_9,
    (void *)go_on_10, (void *)go_on_11, (void *)go_on_12, (void *)go_on_13, (void *)go_on_14, (void *)f_create_text_format, (void *)go_on_16,
    (void *)go_on_17, (void *)go_on_18, (void *)go_on_19, (void *)go_on_20, (void *)go_on_21, (void *)go_on_22, (void *)f_analysis,
    /* IDWriteFactory1 */
    (void *)f1_eudc, (void *)f1_params,
    /* IDWriteFactory2 */
    (void *)f2_fallback, (void *)f2_fb_builder, (void *)f2_colours, (void *)f2_params, (void *)f2_analysis,
    /* IDWriteFactory3 */
    (void *)f3_analysis, (void *)f3_params, (void *)f3_ffref_file, (void *)f3_ffref_path,
    (void *)f3_sys_fontset, (void *)f3_fsbuilder, (void *)f3_fc_from_fs, (void *)f3_sys_fc1, (void *)f3_dlqueue,
    /* IDWriteFactory4 */
    (void *)f4_colours, (void *)f4_origins1, (void *)f4_origins,
    /* IDWriteFactory5 */
    (void *)f5_fsbuilder1, (void *)f5_memloader, (void *)f5_httploader, (void *)f5_container, (void *)f5_unpack
};

/* ---- Wrapping & Factory Hook Entry Points --------------------------------- */
static HRESULT wrap_factory(IUnknown *real_unk, void **out)
{
    IUnknown *canon = NULL;
    IDWriteFactory *real0 = NULL;
    factory_wrap *f;
    query_fn qi;
    UINT32 i;
    if (!real_unk || !out) return E_POINTER;
    *out = NULL;
    qi = orig_qi_for(real_unk);
    if (FAILED(qi(real_unk, &g_iid_unknown, (void **)&canon)) || !canon) return E_FAIL;
    if (FAILED(qi(real_unk, &g_iid_factory, (void **)&real0)) || !real0) {
        DW_RELEASE(canon);
        return E_NOINTERFACE;
    }

    AcquireSRWLockExclusive(&g_wrap_lock);
    for (i = 0; i < g_nwraps; i++) {
        if (g_wraps[i]->canon == canon) {
            f = g_wraps[i];
            InterlockedIncrement(&f->refs);
            ReleaseSRWLockExclusive(&g_wrap_lock);
            DW_RELEASE(real0);
            DW_RELEASE(canon);
            *out = f;
            return S_OK;
        }
    }
    if (g_nwraps == g_capwraps) {
        UINT32 nc = g_capwraps ? g_capwraps * 2 : 8;
        factory_wrap **nw = g_wraps ? HeapReAlloc(GetProcessHeap(), 0, g_wraps, nc * sizeof(*nw)) : dw_alloc(nc * sizeof(*nw));
        if (!nw) {
            ReleaseSRWLockExclusive(&g_wrap_lock);
            DW_RELEASE(real0);
            DW_RELEASE(canon);
            return E_OUTOFMEMORY;
        }
        g_wraps = nw;
        g_capwraps = nc;
    }
    f = dw_zalloc(sizeof(*f));
    if (!f) {
        ReleaseSRWLockExclusive(&g_wrap_lock);
        DW_RELEASE(real0);
        DW_RELEASE(canon);
        return E_OUTOFMEMORY;
    }
    f->vtbl = g_table;
    f->real = real0;
    f->canon = canon;
    f->refs = 1;
    InitializeSRWLock(&f->lock);
    qi((IUnknown *)real0, &g_iid_factory1, (void **)&f->real1);
    qi((IUnknown *)real0, &g_iid_factory2, (void **)&f->real2);
    qi((IUnknown *)real0, &g_iid_factory3, (void **)&f->real3);
    qi((IUnknown *)real0, &g_iid_factory4, (void **)&f->real4);
    qi((IUnknown *)real0, &g_iid_factory5, (void **)&f->real5);
    g_wraps[g_nwraps++] = f;
    ReleaseSRWLockExclusive(&g_wrap_lock);
    VX_TRACE("DirectWrite: wrapped IDWriteFactory1..5");
    *out = f;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE hooked_qi(IUnknown *real, REFIID iid, void **out)
{
    query_fn orig = orig_qi_for(real);
    HRESULT hr = orig(real, iid, out);
    if (hr == E_NOINTERFACE && out && is_wrapped_factory_iid(iid))
        return wrap_factory(real, out);
    return hr;
}

static void hook_factory_vtable(IUnknown *obj)
{
    void *const *vt;
    void **slot;
    DWORD old;
    int i;
    if (!obj) return;
    vt = *(void *const **)obj;
    if (vt == (void *const *)g_table) return;
    AcquireSRWLockExclusive(&g_hook_lock);
    for (i = 0; i < g_nhooks; i++) {
        if (g_hooks[i].vtbl == vt) {
            ReleaseSRWLockExclusive(&g_hook_lock);
            return;
        }
    }
    if (g_nhooks < (int)(sizeof(g_hooks) / sizeof(g_hooks[0]))) {
        slot = (void **)&((IUnknownVtbl *)vt)->QueryInterface;
        if (*slot != (void *)hooked_qi &&
            (VirtualProtect(slot, sizeof(*slot), PAGE_READWRITE, &old) ||
             VirtualProtect(slot, sizeof(*slot), PAGE_EXECUTE_READWRITE, &old))) {
            g_hooks[g_nhooks].vtbl = vt;
            g_hooks[g_nhooks].orig = (query_fn)*slot;
            g_nhooks++;
            InterlockedExchangePointer(slot, (void *)hooked_qi);
            VirtualProtect(slot, sizeof(*slot), old, &old);
        }
    }
    ReleaseSRWLockExclusive(&g_hook_lock);
}

VX_EXPORT HRESULT WINAPI vx_DWriteCreateFactory(DWRITE_FACTORY_TYPE type, REFIID iid, IUnknown **out)
{
    HRESULT hr;
    IUnknown *base = NULL;
    if (!out) return E_POINTER;
    *out = NULL;
    hr = DWriteCreateFactory(type, iid, out);
    if (SUCCEEDED(hr) && *out) {
        if (vx_shim_off(VX_SHIM_NO_DWRITE)) return S_OK;
        hook_factory_vtable(*out);
        if (iid && (IsEqualGUID(iid, &g_iid_factory) || IsEqualGUID(iid, &g_iid_factory1) ||
                    IsEqualGUID(iid, &g_iid_factory2) || IsEqualGUID(iid, &g_iid_factory3) ||
                    IsEqualGUID(iid, &g_iid_factory4) || IsEqualGUID(iid, &g_iid_factory5))) {
            void *wrapped = NULL;
            if (SUCCEEDED(wrap_factory(*out, &wrapped)) && wrapped) {
                (*out)->lpVtbl->Release(*out);
                *out = (IUnknown *)wrapped;
            }
        }
        return S_OK;
    }
    if (hr == E_NOINTERFACE && is_wrapped_factory_iid(iid)) {
        hr = DWriteCreateFactory(type, &g_iid_factory, &base);
        if (SUCCEEDED(hr) && base) {
            hook_factory_vtable(base);
            hr = wrap_factory(base, (void **)out);
            base->lpVtbl->Release(base);
        }
    }
    return hr;
}
