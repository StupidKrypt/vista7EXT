/* dwrvx_int.h - shared COM wrappers and helpers for dwrvx.dll */
#ifndef VX_DWRVX_INT_H
#define VX_DWRVX_INT_H
#include "../common/vx.h"
#include "../common/fontalias.h"
#include <objbase.h>
#include <dwrite_3.h>

extern const GUID g_iid_unknown;
extern const GUID g_iid_factory;
extern const GUID g_iid_factory1;
extern const GUID g_iid_factory2;
extern const GUID g_iid_factory3;
extern const GUID g_iid_factory4;
extern const GUID g_iid_factory5;
extern const GUID g_iid_factory6;
extern const GUID g_iid_rp;
extern const GUID g_iid_rp1;
extern const GUID g_iid_rp2;
extern const GUID g_iid_rp3;
extern const GUID g_iid_fc;
extern const GUID g_iid_fc1;
extern const GUID g_iid_fc2;
extern const GUID g_iid_fl;
extern const GUID g_iid_fl1;
extern const GUID g_iid_ffam;
extern const GUID g_iid_ffam1;
extern const GUID g_iid_ffam2;
extern const GUID g_iid_font;
extern const GUID g_iid_font1;
extern const GUID g_iid_font2;
extern const GUID g_iid_font3;
extern const GUID g_iid_fface;
extern const GUID g_iid_fface1;
extern const GUID g_iid_fface2;
extern const GUID g_iid_fface3;
extern const GUID g_iid_fontset;
extern const GUID g_iid_fsbuilder;
extern const GUID g_iid_fsbuilder1;
extern const GUID g_iid_fsbuilder2;
extern const GUID g_iid_ffref;
extern const GUID g_iid_memloader;
extern const GUID g_iid_ffloader;
extern const GUID g_iid_ffstream;
extern const GUID g_iid_locstr;
extern const GUID g_iid_strlist;
extern const GUID g_iid_dlqueue;
extern const GUID g_iid_fallback;
extern const GUID g_iid_renderer;
extern const GUID g_iid_snapping;
extern const GUID g_iid_format;
extern const GUID g_iid_format1;
extern const GUID g_iid_analysis;
extern const GUID g_iid_analyzer1;
extern const GUID g_iid_analyzer2;
extern const GUID g_iid_fbbuilder;

typedef struct factory_wrap {
    const void *const *vtbl;            /* MUST stay first; real MUST stay second for GO_ON() */
    IDWriteFactory *real;
    IDWriteFactory1 *real1;
    IDWriteFactory2 *real2;
    IDWriteFactory3 *real3;
    IDWriteFactory4 *real4;
    IDWriteFactory5 *real5;
    IUnknown *canon;
    LONG refs;
    SRWLOCK lock;
    IDWriteFontFallback *cached_fb;
    IDWriteFontSet *cached_fs;
    IDWriteFontCollection *cached_fc;
    IDWriteRenderingParams *cached_rp;
} factory_wrap;

_Static_assert(offsetof(factory_wrap, real) == sizeof(void *), "factory_wrap.real offset mismatch");

static inline void *dw_alloc(SIZE_T n) { return HeapAlloc(GetProcessHeap(), 0, n ? n : 1); }
static inline void *dw_zalloc(SIZE_T n) { return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n ? n : 1); }
static inline void dw_free(void *p) { if (p) HeapFree(GetProcessHeap(), 0, p); }
static inline WCHAR *dw_wcsdup(const WCHAR *s)
{
    SIZE_T n;
    WCHAR *p;
    if (!s) return NULL;
    n = vx_wcslen(s) + 1;
    p = dw_alloc(n * sizeof(WCHAR));
    if (p) vx_memcpy(p, s, n * sizeof(WCHAR));
    return p;
}

#define DW_RELEASE(o) do { if (o) { ((IUnknown *)(o))->lpVtbl->Release((IUnknown *)(o)); (o) = NULL; } } while (0)

void dwr_without_service(void);              /* service.c: Vista and 7 */
/* Method n of a wrapper whose second member is Windows' object: the same call,
 * with Windows' object as "this" */
#ifdef _WIN64
#define GO_ON(n) __attribute__((naked)) static void go_on_##n(void) \
    { __asm__ volatile("movq 8(%%rcx), %%rcx\n\tmovq (%%rcx), %%rax\n\tjmpq *%c0(%%rax)" : : "i"((n) * 8)); }
#else
#define GO_ON(n) __attribute__((naked)) static void go_on_##n(void) \
    { __asm__ volatile("movl 4(%%esp), %%eax\n\tmovl 4(%%eax), %%eax\n\tmovl %%eax, 4(%%esp)\n\t" \
                       "movl (%%eax), %%ecx\n\tjmpl *%c0(%%ecx)" : : "i"((n) * 4)); }
#endif

/* dwrvx.c */
factory_wrap *dwr_any_factory(void);
BOOL dwr_is_factory_iid(REFIID iid);
HRESULT dwr_wrap_factory(IUnknown *real, void **out);
UINT32 dwr_code_at(const WCHAR *t, UINT32 i, UINT32 n, UINT32 *units);
BOOL dwr_goes_along(UINT32 c);
UINT32 dwr_scan_run(IDWriteFont *f, const WCHAR *text, UINT32 n, BOOL *first_has);
HRESULT dwr_read_text(IDWriteTextAnalysisSource *source, UINT32 pos, UINT32 len, WCHAR *text, UINT32 room, UINT32 *n);

/* late.c: newer interfaces on Windows' objects, Windows' faces for Windows' code */
enum { LATE_NONE, LATE_FACTORY, LATE_COLLECTION, LATE_FAMILY, LATE_FONT, LATE_FACE, LATE_PARAMS };
HRESULT dwr_qi(void *obj, REFIID iid, void **out);
void dwr_see(void *obj, int kind);
void dwr_see_collection(IDWriteFontCollection *fc);
void dwr_see_gdi(IDWriteGdiInterop *g);
void dwr_see_analyzer(IDWriteTextAnalyzer *a);
void dwr_guard_factory(IDWriteFactory *real);

/* format.c: IDWriteTextFormat1, IDWriteFontFallbackBuilder */
HRESULT dwr_wrap_format(IDWriteTextFormat *real, IDWriteTextFormat **out);
IDWriteTextFormat *dwr_unwrap_format(IDWriteTextFormat *format, IDWriteFontFallback **fallback);
void dwr_use_fallback(factory_wrap *f, IDWriteTextLayout *layout, const WCHAR *text, UINT32 len, IDWriteTextFormat *format, IDWriteFontFallback *fb);
HRESULT dwr_create_fbbuilder(factory_wrap *f, IDWriteFontFallbackBuilder **out);

/* render.c: rendering parameters and modes, grayscale */
HRESULT dwr_wrap_params(IDWriteRenderingParams *real, void **out);
IDWriteRenderingParams *dwr_unwrap_params(IDWriteRenderingParams *rp);
HRESULT dwr_make_params(factory_wrap *f, FLOAT gamma, FLOAT contrast, FLOAT gray, FLOAT ct, DWRITE_PIXEL_GEOMETRY geom,
                        DWRITE_RENDERING_MODE1 mode, DWRITE_GRID_FIT_MODE grid, void **out);
DWRITE_RENDERING_MODE dwr_mode0(DWRITE_RENDERING_MODE1 mode);
HRESULT dwr_recommend(factory_wrap *f, IDWriteFontFace *real, FLOAT em, FLOAT dpix, FLOAT dpiy, const DWRITE_MATRIX *m, BOOL sideways,
                      DWRITE_OUTLINE_THRESHOLD threshold, DWRITE_MEASURING_MODE measuring, IDWriteRenderingParams *rp,
                      DWRITE_RENDERING_MODE *mode, DWRITE_GRID_FIT_MODE *grid);
HRESULT dwr_analysis(IDWriteFactory *real, const DWRITE_GLYPH_RUN *run, const DWRITE_MATRIX *m, DWRITE_RENDERING_MODE mode,
                     DWRITE_MEASURING_MODE measuring, DWRITE_GRID_FIT_MODE grid, DWRITE_TEXT_ANTIALIAS_MODE aa,
                     FLOAT ox, FLOAT oy, IDWriteGlyphRunAnalysis **out);

/* sfnt.c: from the font's own tables */
enum { SFNT_FAMILY_NAME = 1, SFNT_FULL_NAME = 4, SFNT_POSTSCRIPT_NAME = 6 };
HRESULT dwr_sfnt_names(IDWriteFontFace *face, UINT32 id, IDWriteLocalizedStrings **out);
HRESULT dwr_sfnt_ranges(IDWriteFontFace *face, UINT32 room, DWRITE_UNICODE_RANGE *to, UINT32 *n);
void dwr_sfnt_metrics(IDWriteFontFace *face, DWRITE_FONT_METRICS1 *m);
void dwr_sfnt_caret(IDWriteFontFace *face, DWRITE_CARET_METRICS *c);
BOOL dwr_sfnt_monospaced(IDWriteFontFace *face);

/* fontset.c */
/* (hidden: late.c needs its address as a constant, not by way of the import table) */
extern const void *const dwr_fface3_vtbl[49] __attribute__((visibility("hidden")));
HRESULT dwr_find_family_aliased(IDWriteFontCollection *fc, const WCHAR *name, UINT32 *idx, BOOL *exists, const WCHAR **resolved);
IDWriteFontCollection *dwr_unwrap_fc(IDWriteFontCollection *fc);
IDWriteFontFace *dwr_unwrap_fface(IDWriteFontFace *face);
const DWRITE_GLYPH_RUN *dwr_unwrap_run(const DWRITE_GLYPH_RUN *run, DWRITE_GLYPH_RUN *copy);
HRESULT dwr_add_string(IDWriteLocalizedStrings **list, const WCHAR *locale, const WCHAR *text);
HRESULT dwr_wrap_fc1(factory_wrap *fac, IDWriteFontCollection *base, IDWriteFontCollection1 **out);
HRESULT dwr_wrap_fam1(factory_wrap *fac, IDWriteFontFamily *base, IDWriteFontFamily1 **out);
HRESULT dwr_wrap_font3(factory_wrap *fac, IDWriteFont *base, IDWriteFont3 **out);
HRESULT dwr_wrap_fface3(factory_wrap *fac, IDWriteFontFace *base, IDWriteFontFace3 **out);
HRESULT dwr_create_fc_from_fontset(factory_wrap *fac, IDWriteFontSet *fs, IDWriteFontCollection1 **out);
HRESULT dwr_create_mem_loader(IDWriteInMemoryFontFileLoader **out);
HRESULT dwr_get_dl_queue(IDWriteFontDownloadQueue **out);
void dwr_sort_strings(IDWriteLocalizedStrings *list);
HRESULT dwr_add_new_string(IDWriteLocalizedStrings **list, const WCHAR *locale, const WCHAR *text);
HRESULT dwr_as_string_list(IDWriteLocalizedStrings *list, IDWriteStringList **out);
HRESULT dwr_info_strings(IDWriteFont *font, IDWriteFontFace *face, DWRITE_INFORMATIONAL_STRING_ID id, IDWriteLocalizedStrings **out, BOOL *ex);
BOOL dwr_same_file(IDWriteFontFile *a, IDWriteFontFile *b);
void dwr_face_is(IDWriteFontFace3 *face, IDWriteFont *font);

/* sets.c */
IDWriteFont *dwr_font_of(IDWriteFactory *real, IDWriteFontFace *face);
HRESULT dwr_make_ffref(factory_wrap *fac, IDWriteFontFile *file, UINT32 index, DWRITE_FONT_SIMULATIONS sim, IDWriteFont *font,
                       IDWriteFontFaceReference **out);
HRESULT dwr_set_of(factory_wrap *fac, IDWriteFontCollection *fc, IDWriteFontSet **out);
HRESULT dwr_get_sys_fontset(factory_wrap *fac, IDWriteFontSet **out);
HRESULT dwr_create_fsbuilder(factory_wrap *fac, void **out);
HRESULT dwr_collection_of_set(factory_wrap *fac, IDWriteFontSet *set, IDWriteFontCollection **out, UINT32 **families, UINT32 *nfamilies);

#endif
