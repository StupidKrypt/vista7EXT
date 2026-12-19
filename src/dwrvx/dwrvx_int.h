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
extern const GUID g_iid_rp;
extern const GUID g_iid_rp1;
extern const GUID g_iid_rp2;
extern const GUID g_iid_rp3;
extern const GUID g_iid_fc;
extern const GUID g_iid_fc1;
extern const GUID g_iid_fl;
extern const GUID g_iid_fl1;
extern const GUID g_iid_ffam;
extern const GUID g_iid_ffam1;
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

HRESULT dwr_find_family_aliased(IDWriteFontCollection *fc, const WCHAR *name, UINT32 *idx, BOOL *exists, const WCHAR **resolved);
IDWriteFontCollection *dwr_unwrap_fc(IDWriteFontCollection *fc);
IDWriteFontFace *dwr_unwrap_fface(IDWriteFontFace *face);
HRESULT dwr_wrap_fc1(factory_wrap *fac, IDWriteFontCollection *base, IDWriteFontCollection1 **out);
HRESULT dwr_wrap_fface3(factory_wrap *fac, IDWriteFontFace *base, IDWriteFontFace3 **out);
HRESULT dwr_make_ffref(factory_wrap *fac, IDWriteFontFile *file, UINT32 index, DWRITE_FONT_SIMULATIONS sim,
                       IDWriteFont *font, const WCHAR *family, const WCHAR *full, const WCHAR *face,
                       DWRITE_FONT_WEIGHT weight, DWRITE_FONT_STRETCH stretch, DWRITE_FONT_STYLE style,
                       IDWriteFontFaceReference **out);
HRESULT dwr_get_sys_fontset(factory_wrap *fac, IDWriteFontSet **out);
HRESULT dwr_create_fsbuilder(factory_wrap *fac, IDWriteFontSetBuilder1 **out);
HRESULT dwr_create_fc_from_fontset(factory_wrap *fac, IDWriteFontSet *fs, IDWriteFontCollection1 **out);
HRESULT dwr_create_mem_loader(IDWriteInMemoryFontFileLoader **out);
HRESULT dwr_get_dl_queue(IDWriteFontDownloadQueue **out);

#endif
