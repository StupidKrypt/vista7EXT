/* late.c - newer DirectWrite interfaces on Windows' own objects.
 *
 * Programs get most DirectWrite objects from Windows itself: a font from a
 * family, a font face in the callback of IDWriteTextLayout::Draw. A program made
 * for Windows 10 asks such an object for the interface it needs, and stops when
 * the answer is no (gpui, Discord Phoenix's toolkit: font_face.cast::<IDWriteFontFace3>()
 * in DrawGlyphRun, CreateRenderingParams().cast::<IDWriteRenderingParams1>().unwrap()).
 *
 * So the objects stay Windows' own, and only the question is answered: the
 * QueryInterface of their classes is replaced in the method table (all objects of
 * a class share one), and an interface this Windows refuses comes from VistaExt.
 *
 * The other way round, Windows' own code must never see VistaExt's font faces: it
 * reads their insides without asking. Measured with the DWrite.dll of Vista,
 * 7, 7 with KB2670838, 8 and 8.1 (tests/dwrite): GetGlyphs, GetGlyphPlacements,
 * ConvertFontFaceToLOGFONT, IDWriteBitmapRenderTarget::DrawGlyphRun and
 * CreateGlyphRunAnalysis crash. So once VistaExt has made such a face, those
 * methods get Windows' own in its place. That includes Direct2D, which hands the
 * program's glyph runs to DirectWrite's factory. */
#include "dwrvx_int.h"
#include "../common/vtable.h"

/* ---- Replaced methods ----------------------------------------------------- */
typedef HRESULT (STDMETHODCALLTYPE *query_fn)(IUnknown *, REFIID, void **);
enum { MAX_HOOKS = 64 };
static struct { void *const *vt; int slot, kind; void *orig; } g_hooks[MAX_HOOKS];
static volatile LONG g_nhooks;          /* entries are only added, and counted when complete */
static SRWLOCK g_hook_lock = SRWLOCK_INIT;

static int find_hook(void *const *vt, int slot)
{
    int i;
    for (i = 0; i < g_nhooks; i++) if (g_hooks[i].vt == vt && g_hooks[i].slot == slot) return i;
    return -1;
}

static void *replace(void *obj, int slot, int kind, void *fn)
{
    void *const *vt = *(void *const **)obj;
    void *orig = NULL;
    int i;
    AcquireSRWLockExclusive(&g_hook_lock);
    if ((i = find_hook(vt, slot)) >= 0) orig = g_hooks[i].orig;
    else if (g_nhooks < MAX_HOOKS && vt[slot] != fn) {
        i = g_nhooks;
        g_hooks[i].vt = vt;
        g_hooks[i].slot = slot;
        g_hooks[i].kind = kind;
        g_hooks[i].orig = orig = vt[slot];
        InterlockedIncrement(&g_nhooks);     /* (before a call can come through it) */
        if (!vx_table_entry(&vt[slot], fn)) { InterlockedDecrement(&g_nhooks); orig = NULL; }
    }
    ReleaseSRWLockExclusive(&g_hook_lock);
    return orig;
}

/* Windows' own answer, never VistaExt's: for the wrappers themselves */
HRESULT dwr_qi(void *obj, REFIID iid, void **out)
{
    void *const *vt = *(void *const **)obj;
    int i = find_hook(vt, 0);
    *out = NULL;
    return ((query_fn)(i < 0 ? vt[0] : g_hooks[i].orig))(obj, iid, out);
}

/* ---- Newer interfaces ----------------------------------------------------- */
static HRESULT STDMETHODCALLTYPE late_query(IUnknown *obj, REFIID iid, void **out)
{
    int i = find_hook(*(void *const **)obj, 0), kind = i < 0 ? LATE_NONE : g_hooks[i].kind;
    BOOL font3 = kind == LATE_FONT && iid && IsEqualGUID(iid, &g_iid_font3);
    factory_wrap *f;
    IUnknown *w = NULL;
    HRESULT hr;
    if (i < 0) return E_UNEXPECTED;     /* (cannot be: an entry is there before its hook) */
    /* (IDWriteFont2 and IDWriteFont3 have the same IID in Microsoft's headers: Windows
     * 8.1 would answer with the smaller one) */
    if (!font3) {
        hr = ((query_fn)g_hooks[i].orig)(obj, iid, out);
        if (SUCCEEDED(hr) || !out || !iid) return hr;
    } else hr = E_NOINTERFACE;
    if (kind == LATE_FACTORY)
        return dwr_is_factory_iid(iid) ? dwr_wrap_factory(obj, out) : hr;
    if (!out || !(kind == LATE_COLLECTION ? IsEqualGUID(iid, &g_iid_fc1) || IsEqualGUID(iid, &g_iid_fc2) :
                  kind == LATE_FAMILY ? IsEqualGUID(iid, &g_iid_ffam1) || IsEqualGUID(iid, &g_iid_ffam2) || IsEqualGUID(iid, &g_iid_fl1) :
                  kind == LATE_FONT ? font3 || IsEqualGUID(iid, &g_iid_font1) :
                  kind == LATE_FACE ? IsEqualGUID(iid, &g_iid_fface1) || IsEqualGUID(iid, &g_iid_fface2) || IsEqualGUID(iid, &g_iid_fface3) :
                  IsEqualGUID(iid, &g_iid_rp1) || IsEqualGUID(iid, &g_iid_rp2) || IsEqualGUID(iid, &g_iid_rp3)))
        return hr;
    *out = NULL;
    f = dwr_any_factory();
    switch (kind) {
    case LATE_COLLECTION: dwr_wrap_fc1(f, (IDWriteFontCollection *)obj, (IDWriteFontCollection1 **)&w); break;
    case LATE_FAMILY:     dwr_wrap_fam1(f, (IDWriteFontFamily *)obj, (IDWriteFontFamily1 **)&w); break;
    case LATE_FONT:       dwr_wrap_font3(f, (IDWriteFont *)obj, (IDWriteFont3 **)&w); break;
    case LATE_FACE:       dwr_wrap_fface3(f, (IDWriteFontFace *)obj, (IDWriteFontFace3 **)&w); break;
    case LATE_PARAMS:     dwr_wrap_params((IDWriteRenderingParams *)obj, (void **)&w); break;
    }
    if (w) {
        hr = w->lpVtbl->QueryInterface(w, iid, out);
        w->lpVtbl->Release(w);
    }
    if (f) ((IUnknown *)f)->lpVtbl->Release((IUnknown *)f);
    return hr;
}

void dwr_see(void *obj, int kind) { if (obj) replace(obj, 0, kind, (void *)late_query); }

/* ---- Windows' own faces for Windows' own code ------------------------------ */
/* A method whose parameter n (0 = the object) is a font face: Windows' own takes the
 * place of VistaExt's, then the method runs as if called directly. */
#ifdef _WIN64
#define ARG_1 "%%rdx"
#define ARG_2 "%%r8"
#define ARG_3 "%%r9"
#define ARG_8 "72(%%rsp)"
#define TAKES_FACE(name, arg) \
    static void *o_##name; \
    __attribute__((naked)) static void name(void) \
    { __asm__ volatile("movq " arg ", %%rax\n\ttestq %%rax, %%rax\n\tje 1f\n\tleaq %c0(%%rip), %%r10\n\tcmpq %%r10, (%%rax)\n\tjne 1f\n\t" \
                       "movq 8(%%rax), %%rax\n\tmovq %%rax, " arg "\n1:\tjmpq *%c1(%%rip)" : : "i"(dwr_fface3_vtbl), "i"(&o_##name)); }
#else
#define ARG_1 "8(%%esp)"
#define ARG_2 "12(%%esp)"
#define ARG_3 "16(%%esp)"
#define ARG_8 "36(%%esp)"
#define TAKES_FACE(name, arg) \
    static void *o_##name; \
    __attribute__((naked)) static void name(void) \
    { __asm__ volatile("movl " arg ", %%eax\n\ttestl %%eax, %%eax\n\tje 1f\n\tcmpl %0, (%%eax)\n\tjne 1f\n\t" \
                       "movl 4(%%eax), %%eax\n\tmovl %%eax, " arg "\n1:\tjmpl *%c1" : : "i"(dwr_fface3_vtbl), "i"(&o_##name)); }
#endif
TAKES_FACE(get_font_from_face, ARG_1)                /* IDWriteFontCollection */
TAKES_FACE(get_glyphs, ARG_3)                        /* IDWriteTextAnalyzer */
TAKES_FACE(get_placements, ARG_8)
TAKES_FACE(get_gdi_placements, ARG_8)
TAKES_FACE(get_baseline, ARG_1)                      /* IDWriteTextAnalyzer1 */
TAKES_FACE(get_complexity, ARG_3)
TAKES_FACE(get_opportunities, ARG_1)
TAKES_FACE(get_justified, ARG_1)
TAKES_FACE(get_features, ARG_1)                      /* IDWriteTextAnalyzer2 */
TAKES_FACE(check_feature, ARG_1)
TAKES_FACE(face_to_logfont, ARG_1)                   /* IDWriteGdiInterop */

/* (a second class with the same method would need a second function: there is none) */
static void take(void *obj, int slot, void *fn, void **orig)
{
    void *o = *orig ? NULL : ((void *const *)*(void **)obj)[slot];
    if (!o || o == fn) return;
    *orig = o;                                       /* before the function can run */
    if (!replace(obj, slot, LATE_NONE, fn)) *orig = NULL;
}
#define TAKE(obj, slot, name) take(obj, slot, (void *)name, &o_##name)
/* the method's number from the interface's declaration */
#define SLOT(iface, method) ((int)(offsetof(iface##Vtbl, method) / sizeof(void *)))

static HRESULT (STDMETHODCALLTYPE *o_draw_run)(IDWriteBitmapRenderTarget *, FLOAT, FLOAT, DWRITE_MEASURING_MODE, const DWRITE_GLYPH_RUN *,
                                               IDWriteRenderingParams *, COLORREF, RECT *);
static HRESULT STDMETHODCALLTYPE draw_run(IDWriteBitmapRenderTarget *t, FLOAT x, FLOAT y, DWRITE_MEASURING_MODE mm, const DWRITE_GLYPH_RUN *run,
                                          IDWriteRenderingParams *rp, COLORREF c, RECT *box)
{
    DWRITE_GLYPH_RUN copy;
    return o_draw_run(t, x, y, mm, dwr_unwrap_run(run, &copy), dwr_unwrap_params(rp), c, box);
}
static HRESULT (STDMETHODCALLTYPE *o_make_target)(IDWriteGdiInterop *, HDC, UINT32, UINT32, IDWriteBitmapRenderTarget **);
static HRESULT STDMETHODCALLTYPE make_target(IDWriteGdiInterop *g, HDC dc, UINT32 w, UINT32 h, IDWriteBitmapRenderTarget **out)
{
    HRESULT hr = o_make_target(g, dc, w, h, out);
    if (SUCCEEDED(hr) && out && *out) take(*out, 3, (void *)draw_run, (void **)&o_draw_run);
    return hr;
}

void dwr_see_gdi(IDWriteGdiInterop *g)
{
    TAKE(g, 5, face_to_logfont);
    take(g, 7, (void *)make_target, (void **)&o_make_target);
}

void dwr_see_analyzer(IDWriteTextAnalyzer *a)
{
    IUnknown *u;
    TAKE(a, SLOT(IDWriteTextAnalyzer, GetGlyphs), get_glyphs);
    TAKE(a, SLOT(IDWriteTextAnalyzer, GetGlyphPlacements), get_placements);
    TAKE(a, SLOT(IDWriteTextAnalyzer, GetGdiCompatibleGlyphPlacements), get_gdi_placements);
    if (SUCCEEDED(dwr_qi(a, &g_iid_analyzer1, (void **)&u)) && u) {
        TAKE(u, SLOT(IDWriteTextAnalyzer1, GetBaseline), get_baseline);
        TAKE(u, SLOT(IDWriteTextAnalyzer1, GetTextComplexity), get_complexity);
        TAKE(u, SLOT(IDWriteTextAnalyzer1, GetJustificationOpportunities), get_opportunities);
        TAKE(u, SLOT(IDWriteTextAnalyzer1, GetJustifiedGlyphs), get_justified);
        DW_RELEASE(u);
    }
    if (SUCCEEDED(dwr_qi(a, &g_iid_analyzer2, (void **)&u)) && u) {
        TAKE(u, SLOT(IDWriteTextAnalyzer2, GetTypographicFeatures), get_features);
        TAKE(u, SLOT(IDWriteTextAnalyzer2, CheckTypographicFeature), check_feature);
        DW_RELEASE(u);
    }
}

/* The factory: called by Direct2D, not only by the program. Vista's and 7's Direct2D
 * use the public CreateGlyphRunAnalysis. Newer ones use an interface of their own,
 * with a glyph run as first parameter as well: slots 26 and 28 after
 * IDWriteFactory1 on 7 with KB2670838 and 8. On 8.1 the same two are 31 and 33 (after
 * IDWriteFactory2), 36 and 37 take a glyph run too, and 35, which finds gamma and contrast
 * for a font, takes rendering parameters and a font face; 34 gives an object whose
 * methods 3 to 6 take a font face. (Found in their
 * DWrite.dll; the x86 code tells the number of parameters. The IIDs belong to
 * exactly these shapes: 8.1 no longer knows the older one.) */
static const GUID iid_private8  = { 0xbcb681f0, 0x3c20, 0x455c, { 0xb6, 0xba, 0x71, 0x9b, 0x7c, 0x21, 0x05, 0x0b } };
static const GUID iid_private81 = { 0xc0e8d1e0, 0x1284, 0x4337, { 0xba, 0x66, 0x14, 0x55, 0xe6, 0x2c, 0x3a, 0x6e } };
#define TAKES_RUN(name, params, args) \
    static HRESULT (STDMETHODCALLTYPE *o_##name) params; \
    static HRESULT STDMETHODCALLTYPE name params { DWRITE_GLYPH_RUN copy; return o_##name args; }
#define RUN dwr_unwrap_run(run, &copy)
TAKES_RUN(analysis, (IDWriteFactory *f, const DWRITE_GLYPH_RUN *run, FLOAT ppd, const DWRITE_MATRIX *m, int mode, int mm, FLOAT x, FLOAT y, void *out),
          (f, RUN, ppd, m, mode, mm, x, y, out))
TAKES_RUN(analysis8, (IDWriteFactory *f, const DWRITE_GLYPH_RUN *run, const DWRITE_MATRIX *m, int mode, int mm, int aa, FLOAT x, FLOAT y, void *out),
          (f, RUN, m, mode, mm, aa, x, y, out))
TAKES_RUN(analysis8b, (IDWriteFactory *f, const DWRITE_GLYPH_RUN *run, const DWRITE_MATRIX *m, int mode, int mm, int aa, FLOAT x, FLOAT y,
                       void *p, int n, void *out), (f, RUN, m, mode, mm, aa, x, y, p, n, out))
TAKES_RUN(run81_36, (IDWriteFactory *f, const DWRITE_GLYPH_RUN *run, UINT_PTR a, UINT_PTR b, UINT_PTR c, UINT_PTR d, UINT_PTR e, UINT_PTR g),
          (f, RUN, a, b, c, d, e, g))       /* (some are FLOATs: on the stack, so any type of that size does) */
TAKES_RUN(run81_37, (IDWriteFactory *f, const DWRITE_GLYPH_RUN *run, void *a, void *b), (f, RUN, a, b))
TAKES_FACE(blend81, ARG_2)
/* What slot 34 of 8.1's factory gives: Direct2D asks it about the glyphs of a face */
TAKES_FACE(glyphs81_3, ARG_1)
TAKES_FACE(glyphs81_4, ARG_1)
TAKES_FACE(glyphs81_5, ARG_1)
TAKES_FACE(glyphs81_6, ARG_1)

static BOOL same_object(IDWriteFactory *real, REFIID iid)
{
    IUnknown *u = NULL;
    BOOL same = SUCCEEDED(dwr_qi(real, iid, (void **)&u)) && u == (IUnknown *)real;
    DW_RELEASE(u);
    return same;
}

/* before the first of VistaExt's font faces goes to the program */
void dwr_guard_factory(IDWriteFactory *real)
{
    static SRWLOCK lock = SRWLOCK_INIT;
    static volatile LONG done;          /* set last: a second thread waits until every method is replaced */
    IUnknown *u = NULL;
    if (done) return;
    AcquireSRWLockExclusive(&lock);
    if (done) { ReleaseSRWLockExclusive(&lock); return; }
    take(real, 23, (void *)analysis, (void **)&o_analysis);
    if (same_object(real, &iid_private8)) {
        take(real, 26, (void *)analysis8, (void **)&o_analysis8);
        take(real, 28, (void *)analysis8b, (void **)&o_analysis8b);
    } else if (same_object(real, &iid_private81)) {
        take(real, 31, (void *)analysis8, (void **)&o_analysis8);
        take(real, 33, (void *)analysis8b, (void **)&o_analysis8b);
        if (SUCCEEDED(((HRESULT (STDMETHODCALLTYPE *)(IDWriteFactory *, IUnknown **))(*(void ***)real)[34])(real, &u)) && u) {
            TAKE(u, 3, glyphs81_3);
            TAKE(u, 4, glyphs81_4);
            TAKE(u, 5, glyphs81_5);
            TAKE(u, 6, glyphs81_6);
        }
        DW_RELEASE(u);
        TAKE(real, 35, blend81);
        take(real, 36, (void *)run81_36, (void **)&o_run81_36);
        take(real, 37, (void *)run81_37, (void **)&o_run81_37);
    }
    InterlockedExchange(&done, 1);
    ReleaseSRWLockExclusive(&lock);
}

/* ---- Fonts ---------------------------------------------------------------- */
/* All collections share a method table, and so do all families, fonts and faces
 * (1,830 faces of every kind tried): one of each is enough. */
void dwr_see_collection(IDWriteFontCollection *fc)
{
    static LONG done;
    IDWriteFontFamily *fam;
    IDWriteFont *font;
    IDWriteFontFace *face;
    UINT32 i, n;
    if (!fc || done) return;
    dwr_see(fc, LATE_COLLECTION);
    TAKE(fc, 6, get_font_from_face);
    n = fc->lpVtbl->GetFontFamilyCount(fc);
    for (i = 0; i < n && i < 16 && !done; i++) {         /* (a font whose file is gone gives no face) */
        fam = NULL; font = NULL; face = NULL;
        if (SUCCEEDED(fc->lpVtbl->GetFontFamily(fc, i, &fam)) && fam) {
            dwr_see(fam, LATE_FAMILY);
            if (SUCCEEDED(fam->lpVtbl->GetFont(fam, 0, &font)) && font) {
                dwr_see(font, LATE_FONT);
                if (SUCCEEDED(font->lpVtbl->CreateFontFace(font, &face)) && face) {
                    dwr_see(face, LATE_FACE);
                    InterlockedExchange(&done, 1);
                }
            }
        }
        DW_RELEASE(face);
        DW_RELEASE(font);
        DW_RELEASE(fam);
    }
}
