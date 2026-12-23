/* sets.c - fonts by reference: IDWriteFontFaceReference, IDWriteFontSet,
 * IDWriteFontSetBuilder2, and font collections made of a set, for DirectWrite
 * before Windows 10.
 *
 * Which fonts, names, order and errors a set gives was measured with the
 * DWrite.dll of Windows 10 and 11, which agree (tests/dwrite). The names, weights
 * and styles come from Windows' own DirectWrite: for a font the program brought
 * along from a collection Windows makes of its file. */
#include "dwrvx_int.h"

#define E_NOT_A_FONT ((HRESULT)0x88985000)      /* DWRITE_E_FILEFORMAT */
#define BOLD(s)    ((s) & DWRITE_FONT_SIMULATIONS_BOLD)
#define OBLIQUE(s) ((s) & DWRITE_FONT_SIMULATIONS_OBLIQUE)

/* ---- A collection of font files ------------------------------------------- */
typedef struct {
    const void *const *vtbl;
    LONG refs;
    IDWriteFontFile *const *files;      /* the caller's: DirectWrite is through with them when it has the collection */
    UINT32 n, at;
} file_list;                            /* the loader, and its own enumerator */

static const GUID g_iid_fc_loader = { 0xcca920e4, 0x52f0, 0x492b, { 0xbf, 0xa8, 0x29, 0xc7, 0x2e, 0xe0, 0xa4, 0x68 } };
static const GUID g_iid_ff_enum   = { 0x72755049, 0x5ff7, 0x435d, { 0x83, 0x48, 0x4b, 0xe9, 0x7c, 0xfa, 0x6c, 0x7c } };
static const void *const g_loader_vtbl[4];
static const void *const g_files_vtbl[5];

static file_list *new_list(const void *const *vtbl, IDWriteFontFile *const *files, UINT32 n)
{
    file_list *l = dw_zalloc(sizeof(*l));
    if (!l) return NULL;
    l->vtbl = vtbl;
    l->refs = 1;
    l->files = files;
    l->n = n;
    return l;
}
static HRESULT STDMETHODCALLTYPE fl_query(file_list *l, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!iid || (!IsEqualGUID(iid, &g_iid_unknown) && !IsEqualGUID(iid, l->vtbl == g_loader_vtbl ? &g_iid_fc_loader : &g_iid_ff_enum)))
        return E_NOINTERFACE;
    InterlockedIncrement(&l->refs);
    *out = l;
    return S_OK;
}
static ULONG STDMETHODCALLTYPE fl_addref(file_list *l) { return (ULONG)InterlockedIncrement(&l->refs); }
static ULONG STDMETHODCALLTYPE fl_release(file_list *l)
{
    LONG n = InterlockedDecrement(&l->refs);
    if (!n) dw_free(l);
    return (ULONG)n;
}
static HRESULT STDMETHODCALLTYPE fl_enum(file_list *l, IDWriteFactory *f, const void *key, UINT32 size, IDWriteFontFileEnumerator **out)
    { return (*out = (IDWriteFontFileEnumerator *)new_list(g_files_vtbl, l->files, l->n)) ? S_OK : E_OUTOFMEMORY; }
static HRESULT STDMETHODCALLTYPE fl_next(file_list *l, BOOL *there)
{
    if ((*there = l->at < l->n)) l->at++;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE fl_current(file_list *l, IDWriteFontFile **out)
{
    *out = NULL;
    if (!l->at) return E_FAIL;
    (*out = l->files[l->at - 1])->lpVtbl->AddRef(*out);
    return S_OK;
}
static const void *const g_loader_vtbl[4] = { (void *)fl_query, (void *)fl_addref, (void *)fl_release, (void *)fl_enum };
static const void *const g_files_vtbl[5] = { (void *)fl_query, (void *)fl_addref, (void *)fl_release, (void *)fl_next, (void *)fl_current };

static HRESULT collection_of(IDWriteFactory *real, IDWriteFontFile *const *files, UINT32 n, IDWriteFontCollection **out)
{
    static LONG serial;
    LONG key = InterlockedIncrement(&serial);       /* never the same twice */
    file_list *l = new_list(g_loader_vtbl, files, n);
    HRESULT hr;
    *out = NULL;
    if (!l) return E_OUTOFMEMORY;
    if (SUCCEEDED(hr = real->lpVtbl->RegisterFontCollectionLoader(real, (IDWriteFontCollectionLoader *)l))) {
        hr = real->lpVtbl->CreateCustomFontCollection(real, (IDWriteFontCollectionLoader *)l, &key, sizeof(key), out);
        real->lpVtbl->UnregisterFontCollectionLoader(real, (IDWriteFontCollectionLoader *)l);
    }
    fl_release(l);
    if (SUCCEEDED(hr) && !*out) hr = E_FAIL;
    if (SUCCEEDED(hr)) dwr_see_collection(*out);
    return hr;
}

/* What the file is; for a font n faces */
static HRESULT analyze(IDWriteFontFile *file, DWRITE_FONT_FACE_TYPE *type, UINT32 *n)
{
    DWRITE_FONT_FILE_TYPE ft;
    BOOL known = FALSE;
    HRESULT hr = file->lpVtbl->Analyze(file, &known, &ft, type, n);
    if (hr == E_FAIL) return E_NOT_A_FONT;          /* (old Windows, of a file too short for any font) */
    return FAILED(hr) ? hr : known ? S_OK : E_NOT_A_FONT;
}

/* A face straight from its file */
static HRESULT open_face(IDWriteFactory *real, IDWriteFontFile *file, UINT32 index, DWRITE_FONT_SIMULATIONS sim, IDWriteFontFace **out)
{
    DWRITE_FONT_FACE_TYPE type;
    UINT32 n = 0;
    HRESULT hr = analyze(file, &type, &n);
    *out = NULL;
    return FAILED(hr) ? hr : real->lpVtbl->CreateFontFace(real, type, 1, &file, index, sim, out);
}

/* The font as DirectWrite sees it, with its names, weight and style: from Windows' own
 * collection, or for a font the program brought along from one made of its file.
 * A face may be simulated in a way its family is not (a light font made bold):
 * then the font it is made of. */
IDWriteFont *dwr_font_of(IDWriteFactory *real, IDWriteFontFace *face)
{
    IDWriteFontCollection *fc = NULL;
    IDWriteFontFile *file = NULL;
    IDWriteFontFace *plain = NULL;
    IDWriteFont *font = NULL;
    UINT32 n = 0;
    int i;
    if (SUCCEEDED(face->lpVtbl->GetFiles(face, &n, NULL)) && n == 1 && FAILED(face->lpVtbl->GetFiles(face, &n, &file))) file = NULL;
    if (file && face->lpVtbl->GetSimulations(face) && FAILED(open_face(real, file, face->lpVtbl->GetIndex(face), 0, &plain))) plain = NULL;
    for (i = 0; i < 2 && !font; i++) {
        if (FAILED(i ? file ? collection_of(real, &file, 1, &fc) : E_FAIL : real->lpVtbl->GetSystemFontCollection(real, &fc, FALSE)) || !fc) continue;
        if (FAILED(fc->lpVtbl->GetFontFromFontFace(fc, face, &font))) font = NULL;
        if (!font && plain && FAILED(fc->lpVtbl->GetFontFromFontFace(fc, plain, &font))) font = NULL;
        DW_RELEASE(fc);
    }
    DW_RELEASE(plain);
    DW_RELEASE(file);
    return font;
}

/* ---- One font ------------------------------------------------------------- */
/* Shared by references, sets and builders. It holds Windows' factory, not VistaExt's:
 * that one keeps the set of all fonts, and would never go away. */
enum { NAME_IDS = 14 };                 /* DWRITE_FONT_PROPERTY_ID 1 to 13 */
typedef struct { DWRITE_FONT_PROPERTY_ID id; WCHAR *value, *locale; } property;
typedef struct {
    LONG refs;
    IDWriteFactory *real;
    IDWriteFontFile *file;              /* with index: read when asked for (located()) */
    UINT32 index;
    IDWriteFont *font;                  /* likewise (font_of()) */
    LONG looked;
    IUnknown *names[NAME_IDS];          /* likewise (names_of()) */
    property *props;                    /* the program's own (AddFontFaceReference), instead of the font's */
    UINT32 nprops;
} item;

static IUnknown g_no_name;              /* in names[]: looked, there is none */

static void drop_item(item *it)
{
    UINT32 i;
    if (!it || InterlockedDecrement(&it->refs)) return;
    for (i = 0; i < NAME_IDS; i++) if (it->names[i] != &g_no_name) DW_RELEASE(it->names[i]);
    for (i = 0; i < it->nprops; i++) { dw_free(it->props[i].value); dw_free(it->props[i].locale); }
    dw_free(it->props);
    DW_RELEASE(it->file);
    DW_RELEASE(it->font);
    DW_RELEASE(it->real);
    dw_free(it);
}
static item *new_item(IDWriteFactory *real, IDWriteFontFile *file, UINT32 index, IDWriteFont *font)
{
    item *it = dw_zalloc(sizeof(*it));
    if (!it) return NULL;
    it->refs = 1;
    (it->real = real)->lpVtbl->AddRef(real);
    if ((it->file = file)) file->lpVtbl->AddRef(file);
    it->index = index;
    if ((it->font = font)) font->lpVtbl->AddRef(font);
    return it;
}

static BOOL located(item *it)
{
    IDWriteFontFace *face = NULL;
    IDWriteFontFile *file = NULL;
    UINT32 n = 1;
    if (it->file) return TRUE;
    if (FAILED(it->font->lpVtbl->CreateFontFace(it->font, &face)) || !face) return FALSE;
    if (SUCCEEDED(face->lpVtbl->GetFiles(face, &n, &file)) && file) {
        it->index = face->lpVtbl->GetIndex(face);
        if (InterlockedCompareExchangePointer((void **)&it->file, file, NULL)) DW_RELEASE(file);
    }
    DW_RELEASE(face);
    return it->file != NULL;
}

static IDWriteFont *font_of(item *it)
{
    IDWriteFontFace *face = NULL;
    IDWriteFont *font = NULL;
    if (it->font || it->looked) return it->font;
    if (SUCCEEDED(open_face(it->real, it->file, it->index, 0, &face)) && face) font = dwr_font_of(it->real, face);
    DW_RELEASE(face);
    if (font && InterlockedCompareExchangePointer((void **)&it->font, font, NULL)) DW_RELEASE(font);
    InterlockedExchange(&it->looked, 1);
    return it->font;
}

static HRESULT info_of(IDWriteFont *font, DWRITE_INFORMATIONAL_STRING_ID id, IDWriteLocalizedStrings **l)
{
    BOOL there;
    return dwr_info_strings(font, NULL, id, l, &there);
}

static HRESULT read_names(item *it, UINT32 id, IDWriteLocalizedStrings **l)
{
    IDWriteFont *font;
    IDWriteFontFamily *fam = NULL;
    WCHAR digits[8];
    UINT32 i, v = 0;
    HRESULT hr = S_OK;
    if (it->nprops) {
        for (i = 0; i < it->nprops && SUCCEEDED(hr); i++)
            if (it->props[i].id == id) hr = dwr_add_string(l, it->props[i].locale, it->props[i].value);
        if (FAILED(hr) || *l) return hr;
        if (id == DWRITE_FONT_PROPERTY_ID_TYPOGRAPHIC_FAMILY_NAME) return read_names(it, DWRITE_FONT_PROPERTY_ID_WEIGHT_STRETCH_STYLE_FAMILY_NAME, l);
        if (id == DWRITE_FONT_PROPERTY_ID_TYPOGRAPHIC_FACE_NAME) return read_names(it, DWRITE_FONT_PROPERTY_ID_WEIGHT_STRETCH_STYLE_FACE_NAME, l);
        return S_OK;
    }
    if (!(font = font_of(it))) return S_OK;
    switch (id) {
    case DWRITE_FONT_PROPERTY_ID_TYPOGRAPHIC_FAMILY_NAME:
        if (FAILED(hr = info_of(font, DWRITE_INFORMATIONAL_STRING_TYPOGRAPHIC_FAMILY_NAMES, l)) || *l) return hr;
        /* fall through */
    case DWRITE_FONT_PROPERTY_ID_WIN32_FAMILY_NAME:
        if (FAILED(hr = info_of(font, DWRITE_INFORMATIONAL_STRING_WIN32_FAMILY_NAMES, l)) || *l) return hr;
        /* fall through */
    case DWRITE_FONT_PROPERTY_ID_WEIGHT_STRETCH_STYLE_FAMILY_NAME:
        if (SUCCEEDED(hr = font->lpVtbl->GetFontFamily(font, &fam))) hr = fam->lpVtbl->GetFamilyNames(fam, l);
        DW_RELEASE(fam);
        return hr;
    case DWRITE_FONT_PROPERTY_ID_TYPOGRAPHIC_FACE_NAME:
        if (FAILED(hr = info_of(font, DWRITE_INFORMATIONAL_STRING_TYPOGRAPHIC_SUBFAMILY_NAMES, l)) || *l) return hr;
        if (FAILED(hr = info_of(font, DWRITE_INFORMATIONAL_STRING_WIN32_SUBFAMILY_NAMES, l)) || *l) return hr;
        /* fall through */
    case DWRITE_FONT_PROPERTY_ID_WEIGHT_STRETCH_STYLE_FACE_NAME:
        return font->lpVtbl->GetFaceNames(font, l);
    case DWRITE_FONT_PROPERTY_ID_FULL_NAME:       return info_of(font, DWRITE_INFORMATIONAL_STRING_FULL_NAME, l);
    case DWRITE_FONT_PROPERTY_ID_POSTSCRIPT_NAME: return info_of(font, DWRITE_INFORMATIONAL_STRING_POSTSCRIPT_NAME, l);
    case DWRITE_FONT_PROPERTY_ID_WEIGHT:  v = font->lpVtbl->GetWeight(font); break;
    case DWRITE_FONT_PROPERTY_ID_STRETCH: v = font->lpVtbl->GetStretch(font); break;
    case DWRITE_FONT_PROPERTY_ID_STYLE:   v = font->lpVtbl->GetStyle(font); break;
    default: return S_OK;       /* script and semantic tags: Windows 10 has them for a few of its own fonts */
    }
    digits[i = 7] = 0;
    do digits[--i] = (WCHAR)('0' + v % 10); while ((v /= 10) && i);
    return dwr_add_string(l, L"", digits + i);
}

/* A property of the font in all its languages; no reference is added. NULL: it has none */
static IDWriteLocalizedStrings *names_of(item *it, UINT32 id)
{
    IDWriteLocalizedStrings *l = NULL;
    IUnknown *u;
    if (!id || id >= NAME_IDS) return NULL;
    if (!it->names[id]) {
        if (FAILED(read_names(it, id, &l))) DW_RELEASE(l);
        u = l ? (IUnknown *)l : &g_no_name;
        if (InterlockedCompareExchangePointer((void **)&it->names[id], u, NULL)) DW_RELEASE(l);
    }
    u = it->names[id];
    return u == &g_no_name ? NULL : (IDWriteLocalizedStrings *)u;
}

/* String i (or its language), to be freed */
static WCHAR *string_at(IDWriteLocalizedStrings *l, UINT32 i, BOOL language)
{
    UINT32 n = 0;
    WCHAR *s;
    if (FAILED(language ? l->lpVtbl->GetLocaleNameLength(l, i, &n) : l->lpVtbl->GetStringLength(l, i, &n)) || n > 0xFFFF) return NULL;
    if (!(s = dw_zalloc((n + 1) * sizeof(WCHAR)))) return NULL;
    if (SUCCEEDED(language ? l->lpVtbl->GetLocaleName(l, i, s, n + 1) : l->lpVtbl->GetString(l, i, s, n + 1))) return s;
    dw_free(s);
    return NULL;
}
static BOOL has_string(IDWriteLocalizedStrings *l, const WCHAR *s)
{
    UINT32 i, n = l ? l->lpVtbl->GetCount(l) : 0;
    BOOL same = FALSE;
    for (i = 0; i < n && !same; i++) {
        WCHAR *t = string_at(l, i, FALSE);
        same = t && !vx_wcsicmp(t, s);
        dw_free(t);
    }
    return same;
}
static BOOL share_a_name(IDWriteLocalizedStrings *a, IDWriteLocalizedStrings *b)
{
    UINT32 i, n = a && b ? a->lpVtbl->GetCount(a) : 0;
    BOOL same = FALSE;
    for (i = 0; i < n && !same; i++) {
        WCHAR *t = string_at(a, i, FALSE);
        same = t && has_string(b, t);
        dw_free(t);
    }
    return same;
}

/* ---- IDWriteFontFaceReference --------------------------------------------- */
typedef struct {
    const void *const *vtbl;
    LONG refs;
    item *it;
    DWRITE_FONT_SIMULATIONS sim;
} reference;

static const void *const g_ref_vtbl[17];

static HRESULT new_reference(item *it, DWRITE_FONT_SIMULATIONS sim, IDWriteFontFaceReference **out)
{
    reference *r = dw_zalloc(sizeof(*r));
    if (!r) return E_OUTOFMEMORY;
    r->vtbl = g_ref_vtbl;
    r->refs = 1;
    InterlockedIncrement(&(r->it = it)->refs);
    r->sim = sim;
    *out = (IDWriteFontFaceReference *)r;
    return S_OK;
}

/* file with index, or font, or both */
HRESULT dwr_make_ffref(factory_wrap *fac, IDWriteFontFile *file, UINT32 index, DWRITE_FONT_SIMULATIONS sim, IDWriteFont *font,
                       IDWriteFontFaceReference **out)
{
    item *it;
    HRESULT hr;
    if (!out) return E_POINTER;
    *out = NULL;
    if (!fac || (!file && !font) || (UINT)sim > (DWRITE_FONT_SIMULATIONS_BOLD | DWRITE_FONT_SIMULATIONS_OBLIQUE)) return E_INVALIDARG;
    if (!(it = new_item(fac->real, file, index, font))) return E_OUTOFMEMORY;
    hr = located(it) ? new_reference(it, sim, out) : E_FAIL;
    drop_item(it);
    return hr;
}

static HRESULT STDMETHODCALLTYPE fr_query(reference *r, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!iid || (!IsEqualGUID(iid, &g_iid_unknown) && !IsEqualGUID(iid, &g_iid_ffref))) return E_NOINTERFACE;
    InterlockedIncrement(&r->refs);
    *out = r;
    return S_OK;
}
static ULONG STDMETHODCALLTYPE fr_addref(reference *r) { return (ULONG)InterlockedIncrement(&r->refs); }
static ULONG STDMETHODCALLTYPE fr_release(reference *r)
{
    LONG n = InterlockedDecrement(&r->refs);
    if (!n) { drop_item(r->it); dw_free(r); }
    return (ULONG)n;
}
static HRESULT STDMETHODCALLTYPE fr_create_sim(reference *r, DWRITE_FONT_SIMULATIONS sim, IDWriteFontFace3 **out)
{
    item *it = r->it;
    IDWriteFontFace *base = NULL;
    factory_wrap *f = NULL;
    HRESULT hr = E_FAIL;
    if (!out) return E_POINTER;
    *out = NULL;
    /* (from the font where it can be: the same object every time) */
    if (it->font && it->font->lpVtbl->GetSimulations(it->font) == sim) hr = it->font->lpVtbl->CreateFontFace(it->font, &base);
    if (FAILED(hr) || !base) hr = open_face(it->real, it->file, it->index, sim, &base);
    if (FAILED(hr) || !base) return FAILED(hr) ? hr : E_FAIL;
    if (SUCCEEDED(hr = dwr_wrap_factory((IUnknown *)it->real, (void **)&f))) {
        hr = dwr_wrap_fface3(f, base, out);
        if (SUCCEEDED(hr) && it->font) dwr_face_is(*out, it->font);
        ((IUnknown *)f)->lpVtbl->Release((IUnknown *)f);
    }
    DW_RELEASE(base);
    return hr;
}
static HRESULT STDMETHODCALLTYPE fr_create(reference *r, IDWriteFontFace3 **out) { return fr_create_sim(r, r->sim, out); }
static BOOL STDMETHODCALLTYPE fr_equals(reference *r, IDWriteFontFaceReference *other)
{
    reference *o = (reference *)other;
    if (!o || o->vtbl != g_ref_vtbl) return FALSE;
    return o == r || (o->sim == r->sim && o->it->index == r->it->index && dwr_same_file(o->it->file, r->it->file));
}
static UINT32 STDMETHODCALLTYPE fr_index(reference *r) { return r->it->index; }
static DWRITE_FONT_SIMULATIONS STDMETHODCALLTYPE fr_sim(reference *r) { return r->sim; }
static HRESULT STDMETHODCALLTYPE fr_file(reference *r, IDWriteFontFile **out)
{
    if (!out) return E_POINTER;
    (*out = r->it->file)->lpVtbl->AddRef(r->it->file);
    return S_OK;
}
static IDWriteFontFileStream *stream_of(reference *r)
{
    const void *key = NULL;
    UINT32 size = 0;
    IDWriteFontFile *file = r->it->file;
    IDWriteFontFileLoader *loader = NULL;
    IDWriteFontFileStream *s = NULL;
    if (SUCCEEDED(file->lpVtbl->GetReferenceKey(file, &key, &size)) && SUCCEEDED(file->lpVtbl->GetLoader(file, &loader)) && loader &&
        FAILED(loader->lpVtbl->CreateStreamFromKey(loader, key, size, &s))) s = NULL;
    DW_RELEASE(loader);
    return s;
}
static UINT64 STDMETHODCALLTYPE fr_filesize(reference *r)
{
    IDWriteFontFileStream *s = stream_of(r);
    UINT64 n = 0;
    if (s && FAILED(s->lpVtbl->GetFileSize(s, &n))) n = 0;
    DW_RELEASE(s);
    return n;
}
static HRESULT STDMETHODCALLTYPE fr_filetime(reference *r, FILETIME *ft)
{
    IDWriteFontFileStream *s;
    UINT64 t = 0;
    HRESULT hr = E_FAIL;
    if (!ft) return E_POINTER;
    if ((s = stream_of(r))) hr = s->lpVtbl->GetLastWriteTime(s, &t);
    DW_RELEASE(s);
    ft->dwLowDateTime = (DWORD)t;
    ft->dwHighDateTime = (DWORD)(t >> 32);
    return hr;
}
/* Every font is on the computer: nothing has to be downloaded */
static DWRITE_LOCALITY STDMETHODCALLTYPE fr_locality(reference *r) { return DWRITE_LOCALITY_LOCAL; }
static HRESULT STDMETHODCALLTYPE fr_enqueue(reference *r) { return S_OK; }
static HRESULT STDMETHODCALLTYPE fr_enqueue_text(reference *r, const void *what, UINT32 n) { return S_OK; }
static HRESULT STDMETHODCALLTYPE fr_enqueue_part(reference *r, UINT64 at, UINT64 n) { return S_OK; }

static const void *const g_ref_vtbl[17] = {
    (void *)fr_query, (void *)fr_addref, (void *)fr_release,
    (void *)fr_create, (void *)fr_create_sim, (void *)fr_equals, (void *)fr_index, (void *)fr_sim,
    (void *)fr_file, (void *)fr_filesize, (void *)fr_filesize, (void *)fr_filetime, (void *)fr_locality,
    (void *)fr_enqueue, (void *)fr_enqueue_text, (void *)fr_enqueue_text, (void *)fr_enqueue_part
};

/* ---- IDWriteFontSet and its builder ---------------------------------------- */
typedef struct { item *it; DWRITE_FONT_SIMULATIONS sim; } entry;
typedef struct {
    const void *const *vtbl;
    LONG refs;
    IDWriteFactory *real;
    UINT32 n, room;
    entry *e;
    BOOL all;                           /* the set of all fonts Windows has */
} font_set;

static const void *const g_set_vtbl[13];
static const void *const g_builder_vtbl[10];

static font_set *new_set(const void *const *vtbl, IDWriteFactory *real)
{
    font_set *s = dw_zalloc(sizeof(*s));
    if (!s) return NULL;
    s->vtbl = vtbl;
    s->refs = 1;
    (s->real = real)->lpVtbl->AddRef(real);
    return s;
}
static HRESULT add(font_set *s, item *it, DWRITE_FONT_SIMULATIONS sim)
{
    if (s->n == s->room) {
        UINT32 room = s->room ? s->room * 2 : 16;
        entry *e = s->e ? HeapReAlloc(GetProcessHeap(), 0, s->e, room * sizeof(*e)) : dw_alloc(room * sizeof(*e));
        if (!e) return E_OUTOFMEMORY;
        s->e = e;
        s->room = room;
    }
    InterlockedIncrement(&it->refs);
    s->e[s->n].it = it;
    s->e[s->n++].sim = sim;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE fs_query(font_set *s, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!iid) return E_INVALIDARG;
    if (!IsEqualGUID(iid, &g_iid_unknown) && !(s->vtbl == g_set_vtbl ? IsEqualGUID(iid, &g_iid_fontset) :
        IsEqualGUID(iid, &g_iid_fsbuilder) || IsEqualGUID(iid, &g_iid_fsbuilder1) || IsEqualGUID(iid, &g_iid_fsbuilder2))) return E_NOINTERFACE;
    InterlockedIncrement(&s->refs);
    *out = s;
    return S_OK;
}
static ULONG STDMETHODCALLTYPE fs_addref(font_set *s) { return (ULONG)InterlockedIncrement(&s->refs); }
static ULONG STDMETHODCALLTYPE fs_release(font_set *s)
{
    LONG n = InterlockedDecrement(&s->refs);
    if (!n) {
        while (s->n) drop_item(s->e[--s->n].it);
        dw_free(s->e);
        DW_RELEASE(s->real);
        dw_free(s);
    }
    return (ULONG)n;
}
static UINT32 STDMETHODCALLTYPE fs_count(font_set *s) { return s->n; }
static HRESULT STDMETHODCALLTYPE fs_getref(font_set *s, UINT32 i, IDWriteFontFaceReference **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (i >= s->n) return E_INVALIDARG;
    return located(s->e[i].it) ? new_reference(s->e[i].it, s->e[i].sim, out) : E_FAIL;
}
static HRESULT find_file(font_set *s, IDWriteFontFile *file, UINT32 index, UINT32 *at, BOOL *there)
{
    UINT32 i;
    for (i = 0; i < s->n; i++) {
        item *it = s->e[i].it;
        if (!located(it) || it->index != index || !dwr_same_file(it->file, file)) continue;
        *at = i;
        *there = TRUE;
        break;
    }
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE fs_findref(font_set *s, IDWriteFontFaceReference *ref, UINT32 *at, BOOL *there)
{
    IDWriteFontFile *file = NULL;
    HRESULT hr;
    if (!at || !there) return E_POINTER;
    *at = ~0u;
    *there = FALSE;
    if (!ref) return E_INVALIDARG;
    if (FAILED(hr = ref->lpVtbl->GetFontFile(ref, &file)) || !file) return FAILED(hr) ? hr : E_FAIL;
    hr = find_file(s, file, ref->lpVtbl->GetFontFaceIndex(ref), at, there);
    DW_RELEASE(file);
    return hr;
}
static HRESULT STDMETHODCALLTYPE fs_findface(font_set *s, IDWriteFontFace *face, UINT32 *at, BOOL *there)
{
    IDWriteFontFile *file = NULL;
    UINT32 n = 1;
    HRESULT hr;
    if (!at || !there) return E_POINTER;
    *at = ~0u;
    *there = FALSE;
    if (!face) return E_INVALIDARG;
    if (FAILED(hr = face->lpVtbl->GetFiles(face, &n, &file)) || !file) return FAILED(hr) ? hr : E_FAIL;
    hr = find_file(s, file, face->lpVtbl->GetIndex(face), at, there);
    DW_RELEASE(file);
    return hr;
}

/* Which of the strings is for one of the languages in "zh-tw;en-us"; else English, else the first */
static UINT32 preferred(IDWriteLocalizedStrings *l, const WCHAR *languages)
{
    WCHAR one[LOCALE_NAME_MAX_LENGTH];
    UINT32 i, at = 0;
    BOOL there = FALSE;
    while (*languages && !there) {
        for (i = 0; languages[i] && languages[i] != ';'; i++) if (i < ARRAYSIZE(one) - 1) one[i] = languages[i];
        one[i < ARRAYSIZE(one) ? i : ARRAYSIZE(one) - 1] = 0;
        languages += i + (languages[i] == ';');
        if (FAILED(l->lpVtbl->FindLocaleName(l, one, &at, &there))) there = FALSE;
    }
    if (!there && (FAILED(l->lpVtbl->FindLocaleName(l, L"en-us", &at, &there)) || !there)) at = 0;
    return at;
}
/* languages: NULL for all of them */
static HRESULT STDMETHODCALLTYPE fs_values_in(font_set *s, DWRITE_FONT_PROPERTY_ID id, const WCHAR *languages, IDWriteStringList **out)
{
    IDWriteLocalizedStrings *all = NULL;
    UINT32 i, k;
    HRESULT hr = S_OK;
    if (!out) return E_POINTER;
    *out = NULL;
    for (i = 0; i < s->n && SUCCEEDED(hr); i++) {
        IDWriteLocalizedStrings *l = names_of(s->e[i].it, id);
        UINT32 n = l ? l->lpVtbl->GetCount(l) : 0, one = n && languages ? preferred(l, languages) : 0;
        for (k = languages ? one : 0; k < n && SUCCEEDED(hr) && (!languages || k == one); k++) {
            WCHAR *text = string_at(l, k, FALSE), *language = string_at(l, k, TRUE);
            hr = text && language ? dwr_add_new_string(&all, language, text) : E_OUTOFMEMORY;
            dw_free(text);
            dw_free(language);
        }
    }
    if (SUCCEEDED(hr)) hr = dwr_as_string_list(all, out);
    DW_RELEASE(all);
    return hr;
}
static HRESULT STDMETHODCALLTYPE fs_values(font_set *s, DWRITE_FONT_PROPERTY_ID id, IDWriteStringList **out) { return fs_values_in(s, id, NULL, out); }
static HRESULT STDMETHODCALLTYPE fs_values_at(font_set *s, UINT32 i, DWRITE_FONT_PROPERTY_ID id, BOOL *there, IDWriteLocalizedStrings **out)
{
    if (!out || !there) return E_POINTER;
    *out = NULL;
    *there = FALSE;
    if (i >= s->n) return E_INVALIDARG;
    if ((*out = names_of(s->e[i].it, id))) { (*out)->lpVtbl->AddRef(*out); *there = TRUE; }
    return S_OK;
}

/* In any language, whatever localeName says. Weight, stretch and style find nothing in
 * Windows 10 and 11 either. */
static BOOL matches(item *it, const DWRITE_FONT_PROPERTY *p, const WCHAR *value)
{
    if (p->propertyId >= DWRITE_FONT_PROPERTY_ID_WEIGHT && p->propertyId <= DWRITE_FONT_PROPERTY_ID_STYLE) return FALSE;
    return value && *value && has_string(names_of(it, p->propertyId), value);
}
static HRESULT STDMETHODCALLTYPE fs_occurs(font_set *s, const DWRITE_FONT_PROPERTY *p, UINT32 *n)
{
    UINT32 i;
    if (!p || !n) return E_POINTER;
    for (*n = i = 0; i < s->n; i++) *n += matches(s->e[i].it, p, p->propertyValue);
    return S_OK;
}

/* A family Windows 10 has and this Windows does not is replaced as everywhere (fontalias.h) */
static BOOL is_family(DWRITE_FONT_PROPERTY_ID id)
{
    return id == DWRITE_FONT_PROPERTY_ID_WEIGHT_STRETCH_STYLE_FAMILY_NAME || id == DWRITE_FONT_PROPERTY_ID_TYPOGRAPHIC_FAMILY_NAME ||
           id == DWRITE_FONT_PROPERTY_ID_WIN32_FAMILY_NAME;
}
static const WCHAR *family_here(font_set *s, const DWRITE_FONT_PROPERTY *p)
{
    const vx_font_alias_entry *al;
    DWRITE_FONT_PROPERTY q = *p;
    UINT32 n = 0;
    if (!is_family(p->propertyId) || !(al = vx_find_font_alias(p->propertyValue))) return p->propertyValue;
    if (SUCCEEDED(fs_occurs(s, p, &n)) && n) return p->propertyValue;
    if ((q.propertyValue = al->fallback1) && SUCCEEDED(fs_occurs(s, &q, &n)) && n) return al->fallback1;
    if ((q.propertyValue = al->fallback2) && SUCCEEDED(fs_occurs(s, &q, &n)) && n) return al->fallback2;
    return p->propertyValue;
}
static HRESULT STDMETHODCALLTYPE fs_match(font_set *s, const DWRITE_FONT_PROPERTY *props, UINT32 np, IDWriteFontSet **out)
{
    const WCHAR **values;
    font_set *to;
    UINT32 i, k;
    HRESULT hr = S_OK;
    if (!out) return E_POINTER;
    *out = NULL;
    if (np && !props) return E_INVALIDARG;
    for (k = 0; k < np; k++) if (!props[k].propertyValue) return E_INVALIDARG;
    if (!(to = new_set(g_set_vtbl, s->real))) return E_OUTOFMEMORY;
    if (!(values = dw_alloc((SIZE_T)np * sizeof(*values)))) { fs_release(to); return E_OUTOFMEMORY; }
    for (k = 0; k < np; k++) values[k] = family_here(s, &props[k]);
    for (i = 0; i < s->n && SUCCEEDED(hr); i++) {
        for (k = 0; k < np && matches(s->e[i].it, &props[k], values[k]); k++) ;
        if (k == np) hr = add(to, s->e[i].it, s->e[i].sim);
    }
    dw_free(values);
    if (FAILED(hr)) { fs_release(to); return hr; }
    *out = (IDWriteFontSet *)to;
    return S_OK;
}

/* The family's fonts, the nearest first, simulated as far as they are not bold or slanted
 * enough. When: measured. How near: weight, stretch and style as directions in
 * space (the scale is that of "WPF Font Selection Model"), and a font made bold
 * is 120 further away than a bold one. The first is Windows 10's in all 212 cases
 * tried (any number from 100 to 139 does that). */
static int distance(IDWriteFont *font, int weight, int stretch, int style, DWRITE_FONT_SIMULATIONS *sim)
{
    int w = font->lpVtbl->GetWeight(font), y = font->lpVtbl->GetStyle(font), dw, dx, dy;
    *sim = (weight > 550 && w < 550 && weight - w > 150 ? DWRITE_FONT_SIMULATIONS_BOLD : 0) | (style && !y ? DWRITE_FONT_SIMULATIONS_OBLIQUE : 0);
    if (OBLIQUE(*sim)) y = DWRITE_FONT_STYLE_OBLIQUE;
    dw = BOLD(*sim) ? (weight > 700 ? weight - 700 : 700 - weight) + 120 : weight - w;
    dx = 220 * ((int)font->lpVtbl->GetStretch(font) - stretch);
    dy = 140 * (y - style);
    return dw * dw + dx * dx + dy * dy;
}
static HRESULT STDMETHODCALLTYPE fs_match_family(font_set *s, const WCHAR *family, DWRITE_FONT_WEIGHT weight, DWRITE_FONT_STRETCH stretch,
                                                 DWRITE_FONT_STYLE style, IDWriteFontSet **out)
{
    DWRITE_FONT_PROPERTY p = { DWRITE_FONT_PROPERTY_ID_WEIGHT_STRETCH_STYLE_FAMILY_NAME, family, L"" };
    font_set *to;
    UINT32 i, k;
    int *away;
    HRESULT hr;
    if (!out) return E_POINTER;
    *out = NULL;
    if (!family || (UINT)weight - 1 >= 999 || (UINT)stretch - 1 >= 9 || (UINT)style > DWRITE_FONT_STYLE_ITALIC) return E_INVALIDARG;
    if (FAILED(hr = fs_match(s, &p, 1, out))) return hr;
    to = (font_set *)*out;
    if (!(away = dw_alloc(to->n * sizeof(*away)))) { fs_release(to); *out = NULL; return E_OUTOFMEMORY; }
    for (i = 0; i < to->n; i++) {
        entry e = to->e[i];
        IDWriteFont *font = font_of(e.it);
        int d = font ? distance(font, weight, stretch, style, &e.sim) : 0x7FFFFFFF;
        for (k = i; k && away[k - 1] > d; k--) { away[k] = away[k - 1]; to->e[k] = to->e[k - 1]; }
        away[k] = d;
        to->e[k] = e;
    }
    dw_free(away);
    return S_OK;
}

static const void *const g_set_vtbl[13] = {
    (void *)fs_query, (void *)fs_addref, (void *)fs_release,
    (void *)fs_count, (void *)fs_getref, (void *)fs_findref, (void *)fs_findface,
    (void *)fs_values, (void *)fs_values_in, (void *)fs_values_at, (void *)fs_occurs,
    (void *)fs_match_family, (void *)fs_match
};

/* The fonts of a collection. Those Windows makes of others (bold, slanted) are no fonts of a set. */
static HRESULT add_collection(font_set *s, IDWriteFontCollection *fc)
{
    UINT32 i, k, nfam = fc->lpVtbl->GetFontFamilyCount(fc);
    HRESULT hr = S_OK;
    for (i = 0; i < nfam && SUCCEEDED(hr); i++) {
        IDWriteFontFamily *fam = NULL;
        UINT32 n = SUCCEEDED(fc->lpVtbl->GetFontFamily(fc, i, &fam)) && fam ? fam->lpVtbl->GetFontCount(fam) : 0;
        for (k = 0; k < n && SUCCEEDED(hr); k++) {
            IDWriteFont *font = NULL;
            if (FAILED(fam->lpVtbl->GetFont(fam, k, &font)) || !font) continue;
            if (!font->lpVtbl->GetSimulations(font)) {
                item *it = new_item(s->real, NULL, 0, font);
                hr = it ? add(s, it, DWRITE_FONT_SIMULATIONS_NONE) : E_OUTOFMEMORY;
                drop_item(it);
            }
            DW_RELEASE(font);
        }
        DW_RELEASE(fam);
    }
    return hr;
}
HRESULT dwr_set_of(factory_wrap *fac, IDWriteFontCollection *fc, IDWriteFontSet **out)
{
    font_set *s = new_set(g_set_vtbl, fac->real);
    HRESULT hr = s ? add_collection(s, fc) : E_OUTOFMEMORY;
    if (SUCCEEDED(hr)) *out = (IDWriteFontSet *)s;
    else if (s) fs_release(s);
    return hr;
}

HRESULT dwr_get_sys_fontset(factory_wrap *fac, IDWriteFontSet **out)
{
    IDWriteFontCollection *fc = NULL;
    IDWriteFontSet *s = NULL;
    HRESULT hr;
    if (!out) return E_POINTER;
    *out = NULL;
    if (!fac->cached_fs) {
        if (FAILED(hr = fac->real->lpVtbl->GetSystemFontCollection(fac->real, &fc, FALSE)) || !fc) return FAILED(hr) ? hr : E_FAIL;
        dwr_see_collection(fc);
        hr = dwr_set_of(fac, fc, &s);
        DW_RELEASE(fc);
        if (FAILED(hr)) return hr;
        ((font_set *)s)->all = TRUE;
        if (InterlockedCompareExchangePointer((void **)&fac->cached_fs, s, NULL)) DW_RELEASE(s);
    }
    (*out = fac->cached_fs)->lpVtbl->AddRef(fac->cached_fs);
    return S_OK;
}

/* ---- IDWriteFontSetBuilder2 ------------------------------------------------ */
static HRESULT STDMETHODCALLTYPE sb_add_with(font_set *b, IDWriteFontFaceReference *ref, const DWRITE_FONT_PROPERTY *props, UINT32 np)
{
    IDWriteFontFile *file = NULL;
    item *it = NULL;
    DWRITE_FONT_SIMULATIONS sim;
    UINT32 i;
    HRESULT hr;
    if (!ref || (np && !props) || np > 0xFFFF) return E_INVALIDARG;
    for (i = 0; i < np; i++) if (!props[i].propertyValue) return E_INVALIDARG;
    sim = ref->lpVtbl->GetSimulations(ref);
    if (!np && *(const void *const **)ref == g_ref_vtbl) return add(b, ((reference *)ref)->it, sim);
    if (FAILED(hr = ref->lpVtbl->GetFontFile(ref, &file)) || !file) return FAILED(hr) ? hr : E_FAIL;
    if (!(it = new_item(b->real, file, ref->lpVtbl->GetFontFaceIndex(ref), NULL))) hr = E_OUTOFMEMORY;
    DW_RELEASE(file);
    if (it && np) {
        if (!(it->props = dw_zalloc(np * sizeof(*it->props)))) hr = E_OUTOFMEMORY;
        for (i = 0; i < np && SUCCEEDED(hr); i++) {
            property *p = &it->props[it->nprops++];
            p->id = props[i].propertyId;
            p->value = dw_wcsdup(props[i].propertyValue);
            p->locale = dw_wcsdup(props[i].localeName ? props[i].localeName : L"");
            if (!p->value || !p->locale) hr = E_OUTOFMEMORY;
        }
    }
    if (SUCCEEDED(hr)) hr = add(b, it, sim);
    drop_item(it);
    return hr;
}
static HRESULT STDMETHODCALLTYPE sb_add(font_set *b, IDWriteFontFaceReference *ref) { return sb_add_with(b, ref, NULL, 0); }
static HRESULT STDMETHODCALLTYPE sb_add_set(font_set *b, IDWriteFontSet *set)
{
    font_set *s = (font_set *)set;
    UINT32 i;
    HRESULT hr = S_OK;
    if (!s) return E_INVALIDARG;
    if (s->vtbl == g_set_vtbl) {
        for (i = 0; i < s->n && SUCCEEDED(hr); i++) hr = add(b, s->e[i].it, s->e[i].sim);
        return hr;
    }
    for (i = 0; i < set->lpVtbl->GetFontCount(set) && SUCCEEDED(hr); i++) {
        IDWriteFontFaceReference *ref = NULL;
        if (SUCCEEDED(hr = set->lpVtbl->GetFontFaceReference(set, i, &ref))) hr = sb_add(b, ref);
        DW_RELEASE(ref);
    }
    return hr;
}
static HRESULT STDMETHODCALLTYPE sb_create(font_set *b, IDWriteFontSet **out)
{
    font_set *s;
    UINT32 i;
    HRESULT hr = S_OK;
    if (!out) return E_POINTER;
    *out = NULL;
    if (!(s = new_set(g_set_vtbl, b->real))) return E_OUTOFMEMORY;
    for (i = 0; i < b->n && SUCCEEDED(hr); i++) hr = add(s, b->e[i].it, b->e[i].sim);
    if (FAILED(hr)) { fs_release(s); return hr; }
    *out = (IDWriteFontSet *)s;
    return S_OK;
}
/* All fonts of the file, in its order */
static HRESULT STDMETHODCALLTYPE sb_add_file(font_set *b, IDWriteFontFile *file)
{
    DWRITE_FONT_FACE_TYPE type;
    IDWriteFontCollection *fc = NULL;
    font_set *in = NULL;
    UINT32 n = 0, i, k;
    HRESULT hr;
    if (!file) return E_INVALIDARG;
    if (FAILED(hr = analyze(file, &type, &n))) return hr;
    if (SUCCEEDED(collection_of(b->real, &file, 1, &fc)) && (in = new_set(g_set_vtbl, b->real))) add_collection(in, fc);
    for (i = 0; i < n && SUCCEEDED(hr); i++) {
        item *it = NULL;
        for (k = 0; in && k < in->n && !it; k++) if (located(in->e[k].it) && in->e[k].it->index == i) InterlockedIncrement(&(it = in->e[k].it)->refs);
        if (!it) it = new_item(b->real, file, i, NULL);         /* (a font DirectWrite keeps out of collections) */
        hr = it ? add(b, it, DWRITE_FONT_SIMULATIONS_NONE) : E_OUTOFMEMORY;
        drop_item(it);
    }
    if (in) fs_release(in);
    DW_RELEASE(fc);
    return hr;
}
/* Windows before 10 makes no instances of variable fonts: their default one is all there is */
static HRESULT STDMETHODCALLTYPE sb_add_font(font_set *b, IDWriteFontFile *file, UINT32 index, DWRITE_FONT_SIMULATIONS sim,
                                             const DWRITE_FONT_AXIS_VALUE *values, UINT32 nvalues, const DWRITE_FONT_AXIS_RANGE *ranges, UINT32 nranges,
                                             const DWRITE_FONT_PROPERTY *props, UINT32 np)
{
    IDWriteFontFaceReference *ref;
    item *it;
    HRESULT hr;
    if (!file) return E_INVALIDARG;
    if (nvalues) { VX_TRACE("IDWriteFontSetBuilder2::AddFont: no variable fonts here"); return E_NOTIMPL; }
    if (!(it = new_item(b->real, file, index, NULL))) return E_OUTOFMEMORY;
    if (SUCCEEDED(hr = new_reference(it, sim, &ref))) { hr = sb_add_with(b, ref, props, np); DW_RELEASE(ref); }
    drop_item(it);
    return hr;
}
static HRESULT STDMETHODCALLTYPE sb_add_path(font_set *b, const WCHAR *path)
{
    IDWriteFontFile *file = NULL;
    HRESULT hr;
    if (!path) return E_INVALIDARG;
    if (SUCCEEDED(hr = b->real->lpVtbl->CreateFontFileReference(b->real, path, NULL, &file))) hr = sb_add_file(b, file);
    DW_RELEASE(file);
    return hr;
}
static const void *const g_builder_vtbl[10] = {
    (void *)fs_query, (void *)fs_addref, (void *)fs_release,
    (void *)sb_add_with, (void *)sb_add, (void *)sb_add_set, (void *)sb_create, (void *)sb_add_file,
    (void *)sb_add_font, (void *)sb_add_path
};

HRESULT dwr_create_fsbuilder(factory_wrap *fac, void **out)
{
    if (!out) return E_POINTER;
    return (*out = new_set(g_builder_vtbl, fac->real)) ? S_OK : E_OUTOFMEMORY;
}

/* ---- A collection of a set's fonts ------------------------------------------ */
/* Windows makes it of the files. A file may hold more than the set asks for (one
 * font of a .ttc): *families is then which of the collection's families count,
 * or NULL for all. */
HRESULT dwr_collection_of_set(factory_wrap *fac, IDWriteFontSet *set, IDWriteFontCollection **out, UINT32 **families, UINT32 *nfamilies)
{
    font_set *s = (font_set *)set;
    IDWriteFontFile **files;
    UINT32 i, k, n = 0, nfam;
    HRESULT hr;
    *out = NULL;
    *families = NULL;
    *nfamilies = 0;
    if (s->vtbl != g_set_vtbl) return E_INVALIDARG;
    if (s->all) return fac->real->lpVtbl->GetSystemFontCollection(fac->real, out, FALSE);
    if (!(files = dw_alloc((SIZE_T)s->n * sizeof(*files)))) return E_OUTOFMEMORY;
    for (i = 0; i < s->n; i++) {
        item *it = s->e[i].it;
        if (it->nprops) VX_TRACE("IDWriteFontSet with names of the program's own: its collection has the fonts' names");
        if (!located(it)) continue;
        for (k = 0; k < n && !dwr_same_file(files[k], it->file); k++) ;
        if (k == n) files[n++] = it->file;
    }
    hr = collection_of(fac->real, files, n, out);
    dw_free(files);
    if (FAILED(hr)) return hr;
    nfam = (*out)->lpVtbl->GetFontFamilyCount(*out);
    if (!(*families = dw_alloc((SIZE_T)nfam * sizeof(**families)))) { DW_RELEASE(*out); return E_OUTOFMEMORY; }
    for (i = 0; i < nfam; i++) {
        IDWriteFontFamily *fam = NULL;
        IDWriteLocalizedStrings *names = NULL;
        if (SUCCEEDED((*out)->lpVtbl->GetFontFamily(*out, i, &fam)) && SUCCEEDED(fam->lpVtbl->GetFamilyNames(fam, &names)))
            for (k = 0; k < s->n; k++) {
                item *it = s->e[k].it;
                IDWriteLocalizedStrings *own = it->nprops ? NULL : names_of(it, DWRITE_FONT_PROPERTY_ID_WEIGHT_STRETCH_STYLE_FAMILY_NAME);
                if (it->nprops || share_a_name(names, own)) { (*families)[(*nfamilies)++] = i; break; }
            }
        DW_RELEASE(names);
        DW_RELEASE(fam);
    }
    if (*nfamilies == nfam) { dw_free(*families); *families = NULL; }
    return S_OK;
}
