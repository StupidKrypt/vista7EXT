/* dwdump.c - uses DirectWrite the way programs for Windows 10 do and writes down
 * what comes back, one fact a line. The same program with Windows 10's own
 * DWrite.dll gives the reference (tests/dwrite/run.sh, compare.py).
 *
 *   dwdump native|vx <folder with fonts\> <output file> [sections]
 *
 * native: Windows' DWriteCreateFactory. vx: that of the dwrvx.dll beside this program,
 * on top of the Windows it runs on.
 * Lines: "PIX name w h hex" are pixels, compared by their error; "NUM name ..." numbers
 * with a tolerance; "OK"/"BAD name" what the program checks itself; the rest is
 * compared as text. "BEGIN section" shows how far it got after a crash. */
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <initguid.h>
#include <d2d1.h>
#include <dwrite_3.h>
#include <string.h>

int __cdecl _snprintf(char *, size_t, const char *, ...);
int __cdecl __getmainargs(int *, char ***, char ***, int, int *);
int __cdecl atoi(const char *);

static HANDLE g_out;
static int g_bad, g_good;
static char g_line[1 << 17];
static int g_n;
static void put(const char *s) { while (*s && g_n < (int)sizeof(g_line) - 2) g_line[g_n++] = *s++; }
#define P(...) do { char b_[600]; _snprintf(b_, 599, __VA_ARGS__); b_[599] = 0; put(b_); } while (0)
static void end_line(void) { DWORD w; g_line[g_n++] = '\n'; WriteFile(g_out, g_line, g_n, &w, NULL); g_n = 0; }
static void wide(const WCHAR *s) { for (; s && *s; s++) { if (*s >= 32 && *s < 127) P("%c", *s); else P("\\u%04x", *s); } }
static void check(const char *name, BOOL ok) { if (ok) g_good++; else g_bad++; P("%s %s", ok ? "OK" : "BAD", name); end_line(); }

/* overloads whose C names differ between headers: by position */
#define CALL(obj, slot, type, ...) (((HRESULT (STDMETHODCALLTYPE *) type)((void ***)(obj))[0][slot])(__VA_ARGS__))
#define SET_VALUES(s, id, l)          CALL(s, 7, (void *, int, IDWriteStringList **), s, id, l)
#define SET_VALUES_IN(s, id, loc, l)  CALL(s, 8, (void *, int, const WCHAR *, IDWriteStringList **), s, id, loc, l)
#define SET_VALUES_AT(s, i, id, e, l) CALL(s, 9, (void *, UINT32, int, BOOL *, IDWriteLocalizedStrings **), s, i, id, e, l)
#define SET_MATCH(s, n, w, st, y, o)  CALL(s, 11, (void *, const WCHAR *, int, int, int, IDWriteFontSet **), s, n, w, st, y, o)
#define SET_MATCH_P(s, p, n, o)       CALL(s, 12, (void *, const DWRITE_FONT_PROPERTY *, UINT32, IDWriteFontSet **), s, p, n, o)

static IDWriteFactory5 *f5;
static IDWriteFactory *f0;
static WCHAR g_fonts[MAX_PATH];
static BOOL g_vx;

static void strings(IDWriteLocalizedStrings *l)
{
    UINT32 i, n = l ? IDWriteLocalizedStrings_GetCount(l) : 0;
    P("{");
    for (i = 0; i < n; i++) {
        WCHAR a[90] = L"", b[300] = L"";
        IDWriteLocalizedStrings_GetLocaleName(l, i, a, 90);
        IDWriteLocalizedStrings_GetString(l, i, b, 300);
        if (i) P(",");
        CharLowerW(a);
        wide(a); P(":"); wide(b);
    }
    P("}");
    if (l) IDWriteLocalizedStrings_Release(l);
}
static IDWriteFontFile *file_of(const WCHAR *name)
{
    WCHAR p[MAX_PATH];
    IDWriteFontFile *ff = NULL;
    lstrcpyW(p, g_fonts); lstrcatW(p, name);
    IDWriteFactory_CreateFontFileReference(f0, p, NULL, &ff);
    return ff;
}

/* ---- font sets ------------------------------------------------------------- */
static const WCHAR *const g_files[] = { L"LiberationSans-Regular.ttf", L"LiberationSans-Bold.ttf", L"LiberationSans-Italic.ttf",
    L"LiberationMono-Regular.ttf", L"wqy-zenhei.ttc", L"DejaVuSansCondensed.ttf", L"DejaVuSans.ttf" };

static void entry(IDWriteFontSet *s, UINT32 i, BOOL full)
{
    IDWriteFontFaceReference *r = NULL;
    IDWriteFontFace3 *f = NULL;
    HRESULT hr;
    int id;
    P("  #%u", i);
    for (id = 1; id <= 13; id++) {
        BOOL there = 9;
        IDWriteLocalizedStrings *l = NULL;
        if (!full && id != 1 && id != 3 && id != 10) continue;
        hr = SET_VALUES_AT(s, i, id, &there, &l);
        P(" p%d", id);
        if (hr) P("!%08lx", (long)hr); else if (!there) P("-"); else strings(l);
    }
    hr = IDWriteFontSet_GetFontFaceReference(s, i, &r);
    if (r) hr = IDWriteFontFaceReference_CreateFontFace(r, &f);
    if (f) {
        IDWriteFontFaceReference *again = NULL;
        IDWriteLocalizedStrings *l = NULL;
        P(" ref %u/%d face %u/%d w%d s%d y%d", IDWriteFontFaceReference_GetFontFaceIndex(r), IDWriteFontFaceReference_GetSimulations(r),
          IDWriteFontFace3_GetIndex(f), IDWriteFontFace3_GetSimulations(f), IDWriteFontFace3_GetWeight(f), IDWriteFontFace3_GetStretch(f), IDWriteFontFace3_GetStyle(f));
        IDWriteFontFace3_GetFontFaceReference(f, &again);
        P(" back %d", again && IDWriteFontFaceReference_Equals(again, r));
        if (full) { IDWriteFontFace3_GetFamilyNames(f, &l); strings(l); IDWriteFontFace3_GetFaceNames(f, &l); strings(l); }
        if (again) IDWriteFontFaceReference_Release(again);
        IDWriteFontFace3_Release(f);
    } else P(" no face %08lx", (long)hr);
    if (r) IDWriteFontFaceReference_Release(r);
    end_line();
}
static void set(const char *name, IDWriteFontSet *s, BOOL full)
{
    UINT32 i, n = s ? IDWriteFontSet_GetFontCount(s) : 0;
    P("%s: %u fonts", name, n); end_line();
    for (i = 0; i < n; i++) entry(s, i, full);
}
static void collection(const char *name, IDWriteFontCollection *c)
{
    UINT32 i, k, n = c ? IDWriteFontCollection_GetFontFamilyCount(c) : 0;
    P("collection %s: %u families", name, n); end_line();
    for (i = 0; i < n; i++) {
        IDWriteFontFamily *fam = NULL;
        IDWriteLocalizedStrings *l = NULL;
        c->lpVtbl->GetFontFamily(c, i, &fam);
        IDWriteFontFamily_GetFamilyNames(fam, &l);
        P("  family "); strings(l);
        for (k = 0; k < IDWriteFontFamily_GetFontCount(fam); k++) {
            IDWriteFont *font = NULL;
            IDWriteFontFamily_GetFont(fam, k, &font);
            /* (the names of simulated fonts are Windows' own affair) */
            P(" [%d %d %d sim %d]", IDWriteFont_GetWeight(font), IDWriteFont_GetStretch(font), IDWriteFont_GetStyle(font), IDWriteFont_GetSimulations(font));
            IDWriteFont_Release(font);
        }
        end_line();
        IDWriteFontFamily_Release(fam);
    }
}
static IDWriteFontSet *all_files(void)
{
    IDWriteFontSetBuilder1 *b = NULL;
    IDWriteFontSet *s = NULL;
    UINT i;
    IDWriteFactory5_CreateFontSetBuilder(f5, &b);
    for (i = 0; i < ARRAYSIZE(g_files); i++) {
        IDWriteFontFile *ff = file_of(g_files[i]);
        HRESULT hr = IDWriteFontSetBuilder1_AddFontFile(b, ff);
        if (hr) { P("AddFontFile "); wide(g_files[i]); P(" %08lx", (long)hr); end_line(); }
        if (ff) IDWriteFontFile_Release(ff);
    }
    IDWriteFontSetBuilder1_CreateFontSet(b, &s);
    IDWriteFontSetBuilder1_Release(b);
    return s;
}
static void t_sets(void)
{
    static const struct { const WCHAR *n; int w, s, y; } m[] = { { L"Liberation Sans", 400, 5, 0 }, { L"Liberation Sans", 700, 5, 0 }, { L"liberation sans", 700, 5, 2 },
        { L"Liberation Sans", 300, 5, 1 }, { L"Liberation Mono", 700, 5, 2 }, { L"DejaVu Sans", 400, 5, 0 }, { L"DejaVu Sans", 400, 3, 0 },
        { L"WenQuanYi Zen Hei", 900, 5, 0 }, { L"No Such", 400, 5, 0 }, { L"", 400, 5, 0 }, { L"Liberation Sans", 700, 0, 0 } };
    static const struct { int id; const WCHAR *v; } pr[] = { { 1, L"Liberation Sans" }, { 2, L"DejaVu Sans" }, { 5, L"DejaVu Sans" }, { 4, L"Liberation Sans Bold" },
        { 6, L"LiberationSans-Bold" }, { 10, L"700" }, { 1, L"\x6587\x6cc9\x9a5b\x7b49\x5bec\x6b63\x9ed1" }, { 3, L"Bold" }, { 1, L"" }, { 9, L"Text" } };
    IDWriteFontSetBuilder1 *b = NULL;
    IDWriteFontSet *s = NULL, *o;
    IDWriteFontCollection1 *c = NULL;
    IDWriteFontFile *ff;
    UINT32 i, k, ix = 5;
    BOOL ex = 5;
    HRESULT hr;

    IDWriteFactory5_CreateFontSetBuilder(f5, &b);
    hr = IDWriteFontSetBuilder1_CreateFontSet(b, &s);
    P("empty set %08lx %u", (long)hr, IDWriteFontSet_GetFontCount(s)); end_line();
    hr = IDWriteFactory5_CreateFontCollectionFromFontSet(f5, s, &c);
    P("its collection %08lx %u", (long)hr, c ? IDWriteFontCollection1_GetFontFamilyCount(c) : 99); end_line();
    if (c) { hr = ((IDWriteFontCollection *)c)->lpVtbl->FindFamilyName((IDWriteFontCollection *)c, L"Arial", &ix, &ex); P("find there %08lx %x %d", (long)hr, ix, ex); end_line(); IDWriteFontCollection1_Release(c); }
    P("AddFontFile(NULL) %08lx", (long)IDWriteFontSetBuilder1_AddFontFile(b, NULL)); end_line();
    ff = file_of(L"notafont.ttf");
    P("AddFontFile(no font) %08lx", (long)IDWriteFontSetBuilder1_AddFontFile(b, ff)); end_line();
    IDWriteFontSetBuilder1_Release(b);
    IDWriteFontSet_Release(s);

    s = all_files();
    set("all", s, TRUE);
    for (i = 0; i < ARRAYSIZE(m); i++) {
        o = NULL;
        hr = SET_MATCH(s, m[i].n, m[i].w, m[i].s, m[i].y, &o);
        P("match "); wide(m[i].n); P(" %d/%d/%d %08lx", m[i].w, m[i].s, m[i].y, (long)hr); end_line();
        set(" ->", o, FALSE);
        if (o) IDWriteFontSet_Release(o);
    }
    for (i = 0; i < ARRAYSIZE(pr); i++) {
        DWRITE_FONT_PROPERTY q = { pr[i].id, pr[i].v, L"" };
        UINT32 n = 77;
        o = NULL;
        hr = IDWriteFontSet_GetPropertyOccurrenceCount(s, &q, &n);
        P("property %d ", pr[i].id); wide(pr[i].v); P(" %08lx %u", (long)hr, n); end_line();
        SET_MATCH_P(s, &q, 1, &o);
        set(" ->", o, FALSE);
        if (o) IDWriteFontSet_Release(o);
    }
    for (i = 1; i <= 13; i++) {
        IDWriteStringList *l = NULL;
        hr = SET_VALUES(s, i, &l);
        P("values %u %08lx:", i, (long)hr);
        for (k = 0; l && k < IDWriteStringList_GetCount(l); k++) {
            WCHAR x[90] = L"", y[300] = L"";
            IDWriteStringList_GetLocaleName(l, k, x, 90); IDWriteStringList_GetString(l, k, y, 300);
            CharLowerW(x);
            P(" ["); wide(x); P(":"); wide(y); P("]");
        }
        end_line();
        if (l) IDWriteStringList_Release(l);
    }
    c = NULL;
    hr = IDWriteFactory5_CreateFontCollectionFromFontSet(f5, s, &c);
    P("collection of all %08lx", (long)hr); end_line();
    collection("all", (IDWriteFontCollection *)c);
    o = NULL;
    if (c) { hr = IDWriteFontCollection1_GetFontSet(c, &o); P("its set %08lx %u", (long)hr, o ? IDWriteFontSet_GetFontCount(o) : 0); end_line(); IDWriteFontCollection1_Release(c); }
    { DWRITE_FONT_PROPERTY q = { 1, L"WenQuanYi Zen Hei Mono", L"" }; o = NULL; c = NULL; SET_MATCH_P(s, &q, 1, &o); IDWriteFactory5_CreateFontCollectionFromFontSet(f5, o, &c); collection("one of a ttc", (IDWriteFontCollection *)c);
      if (c) { ((IDWriteFontCollection *)c)->lpVtbl->FindFamilyName((IDWriteFontCollection *)c, L"WenQuanYi Zen Hei Mono", &ix, &ex); P("find one %x %d", ix, ex); ((IDWriteFontCollection *)c)->lpVtbl->FindFamilyName((IDWriteFontCollection *)c, L"WenQuanYi Zen Hei", &ix, &ex); P(" other %x %d", ix, ex); end_line(); } }
    {   /* references */
        IDWriteFontFaceReference *r = NULL, *r2 = NULL;
        IDWriteFontFace3 *f = NULL;
        IDWriteFontSet *none = NULL;
        IDWriteFontSet_GetFontFaceReference(s, 1, &r);
        ix = ex = 7; hr = IDWriteFontSet_FindFontFaceReference(s, r, &ix, &ex); P("find reference %08lx %x %d", (long)hr, ix, ex); end_line();
        IDWriteFontFaceReference_CreateFontFace(r, &f);
        ix = ex = 7; hr = IDWriteFontSet_FindFontFace(s, (IDWriteFontFace *)f, &ix, &ex); P("find face %08lx %x %d", (long)hr, ix, ex); end_line();
        P("size %u", (UINT)IDWriteFontFaceReference_GetLocalFileSize(r)); P(" locality %d", IDWriteFontFaceReference_GetLocality(r)); end_line();
        P("reference 999 %08lx", (long)IDWriteFontSet_GetFontFaceReference(s, 999, &r2)); end_line();
        ff = file_of(L"notafont.ttf"); r2 = NULL;
        hr = IDWriteFactory5_CreateFontFaceReference_1(f5, ff, 0, 0, &r2); P("reference to no font %08lx", (long)hr); f = NULL; if (r2) P(" face %08lx", (long)IDWriteFontFaceReference_CreateFontFace(r2, &f)); end_line();
        IDWriteFactory5_CreateFontSetBuilder(f5, &b); IDWriteFontSetBuilder1_CreateFontSet(b, &none);
        ix = ex = 7; hr = IDWriteFontSet_FindFontFaceReference(none, r, &ix, &ex); P("find in empty %08lx %x %d", (long)hr, ix, ex); end_line();
        {   static const DWRITE_FONT_PROPERTY q[] = { { 1, L"My Family", L"en-us" }, { 3, L"My Face", L"en-us" }, { 10, L"350", L"" } };
            hr = b->lpVtbl->AddFontFaceReference_1(b, r, q, 3); P("own names %08lx", (long)hr); end_line();
            hr = IDWriteFontSetBuilder1_AddFontFaceReference(b, r); P("plain %08lx", (long)hr); end_line();
            hr = IDWriteFontSetBuilder1_AddFontSet(b, s); P("set %08lx", (long)hr); end_line();
            o = NULL; IDWriteFontSetBuilder1_CreateFontSet(b, &o); set("own", o, TRUE); }
    }
}

/* ---- text like gpui (Discord's new client, Zed) ------------------------------ */
typedef struct { const void *const *vtbl; IDWriteFontFace3 *mine; int known; } renderer;
static HRESULT STDMETHODCALLTYPE r_query(renderer *r, REFIID iid, void **out)
{
    /* (Windows 10 asks for its newer renderers too, and would call methods this one has not) */
    BOOL known = IsEqualGUID(iid, &IID_IUnknown) || IsEqualGUID(iid, &IID_IDWritePixelSnapping) || IsEqualGUID(iid, &IID_IDWriteTextRenderer);
    *out = known ? r : NULL;
    return known ? S_OK : E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE r_ref(renderer *r) { return 1; }
static HRESULT STDMETHODCALLTYPE r_nosnap(renderer *r, void *c, BOOL *no) { *no = FALSE; return S_OK; }
static HRESULT STDMETHODCALLTYPE r_matrix(renderer *r, void *c, DWRITE_MATRIX *m) { static const DWRITE_MATRIX one = { 1, 0, 0, 1, 0, 0 }; *m = one; return S_OK; }
static HRESULT STDMETHODCALLTYPE r_dip(renderer *r, void *c, FLOAT *d) { *d = 1; return S_OK; }
static HRESULT STDMETHODCALLTYPE r_run(renderer *r, void *c, FLOAT x, FLOAT y, DWRITE_MEASURING_MODE mm, const DWRITE_GLYPH_RUN *run, const DWRITE_GLYPH_RUN_DESCRIPTION *d, IUnknown *e)
{
    IDWriteFontFace3 *f = NULL;
    IUnknown *u = NULL, *u2 = NULL;
    IDWriteLocalizedStrings *l = NULL;
    BOOL there = FALSE;
    UINT32 i;
    HRESULT hr = IDWriteFontFace_QueryInterface(run->fontFace, &IID_IDWriteFontFace3, (void **)&f);
    P("  run %u+%u level %u face3 %08lx", d->textPosition, d->stringLength, run->bidiLevel, (long)hr);
    if (f) {
        IDWriteFontFace3_GetFamilyNames(f, &l); strings(l);
        P(" w%d y%d", IDWriteFontFace3_GetWeight(f), IDWriteFontFace3_GetStyle(f));
        l = NULL; hr = IDWriteFontFace3_GetInformationalStrings(f, DWRITE_INFORMATIONAL_STRING_POSTSCRIPT_NAME, &l, &there); P(" %08lx %d", (long)hr, there); strings(l);
        if (r->mine) {      /* the same address for the same font */
            IDWriteFontFace3_QueryInterface(f, &IID_IUnknown, (void **)&u);
            IDWriteFontFace3_QueryInterface(r->mine, &IID_IUnknown, (void **)&u2);
            if (u == u2) r->known++;
            IUnknown_Release(u); IUnknown_Release(u2);
        }
        IDWriteFontFace3_Release(f);
    }
    P(" glyphs");
    for (i = 0; i < run->glyphCount; i++) P(" %u", run->glyphIndices[i]);
    end_line();
    P("NUM   at %.3f %.3f size %.3f advances", x, y, run->fontEmSize);
    for (i = 0; i < run->glyphCount; i++) P(" %.3f", run->glyphAdvances[i]);
    end_line();
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE r_other(void) { return S_OK; }
static const void *const g_renderer[10] = { (void *)r_query, (void *)r_ref, (void *)r_ref, (void *)r_nosnap, (void *)r_matrix, (void *)r_dip, (void *)r_run };

static IDWriteFontCollection1 *g_mine;       /* a collection of the test's fonts */
static IDWriteFontFace3 *face3(const WCHAR *file, UINT32 index, int sim)
{
    IDWriteFontFile *ff = file_of(file);
    IDWriteFontFaceReference *r = NULL;
    IDWriteFontFace3 *f = NULL;
    IDWriteFactory5_CreateFontFaceReference_1(f5, ff, index, sim, &r);
    if (r) { IDWriteFontFaceReference_CreateFontFace(r, &f); IDWriteFontFaceReference_Release(r); }
    IDWriteFontFile_Release(ff);
    return f;
}
static void t_layout(void)
{
    static const WCHAR text[] = L"Office AV \x4f60\x597d \x5d0\x5d1 end";
    static const DWRITE_UNICODE_RANGE han = { 0x4e00, 0x9fff }, heb = { 0x590, 0x5ff };
    const WCHAR *cjk[] = { L"WenQuanYi Zen Hei Mono" }, *dv[] = { L"No Such Font", L"DejaVu Sans" };
    IDWriteFontSet *s = all_files();
    IDWriteTextFormat *tf = NULL;
    IDWriteTextFormat1 *tf1 = NULL;
    IDWriteFontFallbackBuilder *fb = NULL;
    IDWriteFontFallback *fall = NULL, *got = NULL, *sys = NULL;
    IDWriteTextLayout *lay = NULL;
    IDWriteTypography *ty = NULL;
    DWRITE_TEXT_METRICS tm;
    DWRITE_LINE_METRICS lm[4];
    DWRITE_TEXT_RANGE all = { 0, ARRAYSIZE(text) - 1 }, part = { 7, 2 };
    void *vt[10];
    renderer r = { NULL };
    UINT32 n = 0;
    HRESULT hr;
    int i;
    for (i = 0; i < 10; i++) vt[i] = g_renderer[i] ? (void *)g_renderer[i] : (void *)r_other;
    IDWriteFactory5_CreateFontCollectionFromFontSet(f5, s, &g_mine);
    hr = IDWriteFactory_CreateTextFormat(f0, L"Liberation Sans", (IDWriteFontCollection *)g_mine, 400, 0, 5, 16.0f, L"en-us", &tf);
    P("CreateTextFormat %08lx", (long)hr); end_line();
    hr = IDWriteTextFormat_QueryInterface(tf, &IID_IDWriteTextFormat1, (void **)&tf1);
    P("TextFormat1 %08lx", (long)hr); end_line();
    if (tf1) {
        P("defaults %d %d %d", IDWriteTextFormat1_GetVerticalGlyphOrientation(tf1), IDWriteTextFormat1_GetLastLineWrapping(tf1), IDWriteTextFormat1_GetOpticalAlignment(tf1)); end_line();
        P("bad values %08lx %08lx", (long)IDWriteTextFormat1_SetVerticalGlyphOrientation(tf1, 9), (long)IDWriteTextFormat1_SetOpticalAlignment(tf1, 9)); end_line();
        hr = IDWriteFactory5_CreateFontFallbackBuilder(f5, &fb); P("builder %08lx", (long)hr); end_line();
        P("bad mappings %08lx %08lx %08lx", (long)IDWriteFontFallbackBuilder_AddMapping(fb, &han, 0, cjk, 1, NULL, NULL, NULL, 1.0f),
          (long)IDWriteFontFallbackBuilder_AddMapping(fb, &han, 1, cjk, 0, NULL, NULL, NULL, 1.0f), (long)IDWriteFontFallbackBuilder_AddMapping(fb, &han, 1, cjk, 1, NULL, NULL, NULL, -1.0f)); end_line();
        hr = IDWriteFontFallbackBuilder_AddMapping(fb, &han, 1, cjk, 1, (IDWriteFontCollection *)g_mine, NULL, NULL, 1.0f); P("mapping %08lx", (long)hr);
        hr = IDWriteFontFallbackBuilder_AddMapping(fb, &heb, 1, dv, 2, (IDWriteFontCollection *)g_mine, NULL, NULL, 1.0f); P(" %08lx", (long)hr);
        hr = IDWriteFactory5_GetSystemFontFallback(f5, &sys); P(" system %08lx", (long)hr);
        hr = IDWriteFontFallbackBuilder_AddMappings(fb, sys); P(" %08lx", (long)hr); end_line();
        hr = IDWriteFontFallbackBuilder_CreateFontFallback(fb, &fall); P("fallback %08lx", (long)hr); end_line();
        P("set %08lx", (long)IDWriteTextFormat1_SetFontFallback(tf1, fall)); IDWriteTextFormat1_GetFontFallback(tf1, &got); P(" same %d", got == fall); end_line();
        P("tabs %08lx", (long)IDWriteTextFormat1_SetIncrementalTabStop(tf1, 40.0f)); end_line();
    }
    hr = IDWriteFactory_CreateTextLayout(f0, text, ARRAYSIZE(text) - 1, tf, 1e30f > 1 ? (FLOAT)1e6 : 0, 1e6f, &lay);
    P("layout %08lx", (long)hr); end_line();
    if (!lay) return;
    r.vtbl = (const void *const *)vt;
    r.mine = face3(L"LiberationSans-Regular.ttf", 0, 0);
    P("draw"); end_line();
    hr = IDWriteTextLayout_Draw(lay, NULL, (IDWriteTextRenderer *)&r, 0.0f, 0.0f); P("drawn %08lx", (long)hr); end_line(); if (g_vx) check("same address for the same font", r.known > 0);   /* (gpui's key; Windows 10 only for faces of one collection) */
    IDWriteTextLayout_GetMetrics(lay, &tm); P("NUM metrics %.3f %.3f", tm.width, tm.height); end_line();
    IDWriteTextLayout_GetLineMetrics(lay, lm, 4, &n); P("NUM line %.3f %.3f", lm[0].height, lm[0].baseline); end_line();
    /* later runs: gpui sets each one's font on the layout */
    IDWriteTextLayout_SetFontCollection(lay, (IDWriteFontCollection *)g_mine, part);
    hr = IDWriteTextLayout_SetFontFamilyName(lay, L"Liberation Mono", part); P("set family %08lx", (long)hr);
    IDWriteTextLayout_SetFontWeight(lay, 700, part);
    IDWriteFactory_CreateTypography(f0, &ty);
    { DWRITE_FONT_FEATURE liga = { DWRITE_FONT_FEATURE_TAG_STANDARD_LIGATURES, 0 }; IDWriteTypography_AddFontFeature(ty, liga); }
    IDWriteTextLayout_SetTypography(lay, ty, all); end_line();
    hr = IDWriteTextLayout_Draw(lay, NULL, (IDWriteTextRenderer *)&r, 0.0f, 0.0f); P("drawn %08lx", (long)hr); end_line();
    IDWriteTextLayout_GetMetrics(lay, &tm); P("NUM metrics %.3f %.3f", tm.width, tm.height); end_line();
}

/* ---- pixels ------------------------------------------------------------------ */
static void pixels(const char *name, const BYTE *p, int w, int h)
{
    static const char hex[] = "0123456789abcdef";
    int i;
    P("PIX %s %d %d ", name, w, h);
    for (i = 0; i < w * h; i++) { char c[3] = { hex[p[i] >> 4], hex[p[i] & 15], 0 }; put(c); }
    end_line();
}
static UINT16 g_glyphs[8];
static FLOAT g_adv[8];
static void run_of(DWRITE_GLYPH_RUN *run, IDWriteFontFace3 *f, FLOAT em)
{
    static const UINT32 cp[] = { 'R', 'a', 'g', 'e', 'W' };
    DWRITE_GLYPH_METRICS gm[5];
    DWRITE_FONT_METRICS fm;
    int i;
    f->lpVtbl->GetGlyphIndices(f, cp, 5, g_glyphs);
    f->lpVtbl->GetDesignGlyphMetrics(f, g_glyphs, 5, gm, FALSE);
    ((IDWriteFontFace *)f)->lpVtbl->GetMetrics((IDWriteFontFace *)f, &fm);
    for (i = 0; i < 5; i++) g_adv[i] = gm[i].advanceWidth * em / fm.designUnitsPerEm;
    memset(run, 0, sizeof(*run));
    run->fontFace = (IDWriteFontFace *)f;
    run->fontEmSize = em;
    run->glyphCount = 5;
    run->glyphIndices = g_glyphs;
    run->glyphAdvances = g_adv;
}
static BYTE g_pix[1 << 15];
static void t_analysis(void)
{
    static const struct { const char *n; int mode, grid, aa; BOOL f2; } k[] = {
        { "aliased", DWRITE_RENDERING_MODE1_ALIASED, DWRITE_GRID_FIT_MODE_ENABLED, DWRITE_TEXT_ANTIALIAS_MODE_CLEARTYPE },
        { "gray-symmetric", DWRITE_RENDERING_MODE1_NATURAL_SYMMETRIC, DWRITE_GRID_FIT_MODE_ENABLED, DWRITE_TEXT_ANTIALIAS_MODE_GRAYSCALE },
        { "gray-symmetric-nofit", DWRITE_RENDERING_MODE1_NATURAL_SYMMETRIC, DWRITE_GRID_FIT_MODE_DISABLED, DWRITE_TEXT_ANTIALIAS_MODE_GRAYSCALE },
        { "gray-natural", DWRITE_RENDERING_MODE1_NATURAL, DWRITE_GRID_FIT_MODE_DEFAULT, DWRITE_TEXT_ANTIALIAS_MODE_GRAYSCALE },
        { "ct-symmetric", DWRITE_RENDERING_MODE1_NATURAL_SYMMETRIC, DWRITE_GRID_FIT_MODE_ENABLED, DWRITE_TEXT_ANTIALIAS_MODE_CLEARTYPE },
        { "ct-natural", DWRITE_RENDERING_MODE1_NATURAL, DWRITE_GRID_FIT_MODE_DEFAULT, DWRITE_TEXT_ANTIALIAS_MODE_CLEARTYPE },
        { "ct-symmetric-nofit", DWRITE_RENDERING_MODE1_NATURAL_SYMMETRIC, DWRITE_GRID_FIT_MODE_DISABLED, DWRITE_TEXT_ANTIALIAS_MODE_CLEARTYPE },
        { "gray-f2", DWRITE_RENDERING_MODE_NATURAL_SYMMETRIC, DWRITE_GRID_FIT_MODE_DEFAULT, DWRITE_TEXT_ANTIALIAS_MODE_GRAYSCALE, TRUE } };
    static const FLOAT ems[] = { 13.0f, 20.0f };
    IDWriteFontFace3 *faces[3] = { face3(L"LiberationSans-Regular.ttf", 0, 0), face3(L"DejaVuSans.ttf", 0, 0), face3(L"LiberationSans-Regular.ttf", 0, 3) };
    DWRITE_GLYPH_RUN run;
    UINT i, e, a;
    for (a = 0; a < 3; a++) for (e = 0; e < 2; e++) for (i = 0; i < ARRAYSIZE(k); i++) {
        IDWriteGlyphRunAnalysis *an = NULL;
        BOOL gray = k[i].aa == DWRITE_TEXT_ANTIALIAS_MODE_GRAYSCALE, one = gray || k[i].mode == DWRITE_RENDERING_MODE1_ALIASED;
        RECT box = { 0, 0, 0, 0 }, empty = { 1, 1, 1, 1 }, frame = { -4, -24, 92, 8 };
        char name[64];
        int w = frame.right - frame.left, h = frame.bottom - frame.top;
        HRESULT hr;
        run_of(&run, faces[a], ems[e]);
        if (k[i].f2) hr = ((IDWriteFactory2 *)f5)->lpVtbl->CreateGlyphRunAnalysis((IDWriteFactory2 *)f5, &run, NULL, k[i].mode, DWRITE_MEASURING_MODE_NATURAL, k[i].grid, k[i].aa, 0.0f, 0.0f, &an);
        else hr = ((IDWriteFactory3 *)f5)->lpVtbl->CreateGlyphRunAnalysis((IDWriteFactory3 *)f5, &run, NULL, k[i].mode, DWRITE_MEASURING_MODE_NATURAL, k[i].grid, k[i].aa, 0.0f, 0.0f, &an);
        _snprintf(name, 63, "%s-%u-%d", k[i].n, a, (int)ems[e]);
        if (hr) { P("%s %08lx", name, (long)hr); end_line(); continue; }
        hr = IDWriteGlyphRunAnalysis_GetAlphaTextureBounds(an, one ? DWRITE_TEXTURE_CLEARTYPE_3x1 : DWRITE_TEXTURE_ALIASED_1x1, &empty);
        P("%s other type %08lx %d", name, (long)hr, IsRectEmpty(&empty)); end_line();
        hr = IDWriteGlyphRunAnalysis_GetAlphaTextureBounds(an, one ? DWRITE_TEXTURE_ALIASED_1x1 : DWRITE_TEXTURE_CLEARTYPE_3x1, &box);
        check(name, !hr && !IsRectEmpty(&box) && box.left >= frame.left && box.top >= frame.top && box.right <= frame.right && box.bottom <= frame.bottom);
        memset(g_pix, 0, sizeof(g_pix));
        hr = IDWriteGlyphRunAnalysis_CreateAlphaTexture(an, one ? DWRITE_TEXTURE_ALIASED_1x1 : DWRITE_TEXTURE_CLEARTYPE_3x1, &frame, g_pix, w * h * (one ? 1 : 3));
        if (hr) { P("%s texture %08lx", name, (long)hr); end_line(); }
        else pixels(name, g_pix, w * (one ? 1 : 3), h);
        if (gray && !e && !a) {
            IDWriteRenderingParams3 *rp = NULL;
            FLOAT g = 0, c = 0, l = 0;
            P("%s errors %08lx %08lx %08lx", name, (long)IDWriteGlyphRunAnalysis_CreateAlphaTexture(an, DWRITE_TEXTURE_CLEARTYPE_3x1, &frame, g_pix, sizeof(g_pix)),
              (long)IDWriteGlyphRunAnalysis_CreateAlphaTexture(an, DWRITE_TEXTURE_ALIASED_1x1, &frame, g_pix, 5), (long)IDWriteGlyphRunAnalysis_CreateAlphaTexture(an, DWRITE_TEXTURE_ALIASED_1x1, &empty, g_pix, sizeof(g_pix))); end_line();
            ((IDWriteFactory3 *)f5)->lpVtbl->CreateCustomRenderingParams((IDWriteFactory3 *)f5, 1.8f, 0.5f, 0.75f, 0.25f, DWRITE_PIXEL_GEOMETRY_RGB, DWRITE_RENDERING_MODE1_DEFAULT, DWRITE_GRID_FIT_MODE_DEFAULT, &rp);
            hr = IDWriteGlyphRunAnalysis_GetAlphaBlendParams(an, (IDWriteRenderingParams *)rp, &g, &c, &l);
            P("%s blend %08lx %.2f %.2f %.2f", name, (long)hr, g, c, l); end_line();
        }
        IDWriteGlyphRunAnalysis_Release(an);
    }
}

static void t_params(void)
{
    static const FLOAT ems[] = { 8, 12, 16, 48, 99, 101, 351 };
    IDWriteRenderingParams *rp = NULL;
    IDWriteRenderingParams1 *r1 = NULL;
    IDWriteRenderingParams3 *r3 = NULL;
    IDWriteFontFace3 *f = face3(L"LiberationSans-Regular.ttf", 0, 0);
    HRESULT hr;
    int i, k;
    IDWriteFactory_CreateRenderingParams(f0, &rp);
    hr = IDWriteRenderingParams_QueryInterface(rp, &IID_IDWriteRenderingParams1, (void **)&r1); P("Params1 %08lx", (long)hr); end_line();
    check("gray contrast", r1 && IDWriteRenderingParams1_GetGrayscaleEnhancedContrast(r1) >= 0.0f);
    hr = ((IDWriteFactory3 *)f5)->lpVtbl->CreateCustomRenderingParams((IDWriteFactory3 *)f5, 2.0f, 0.5f, 0.75f, 0.25f, DWRITE_PIXEL_GEOMETRY_BGR, DWRITE_RENDERING_MODE1_NATURAL, DWRITE_GRID_FIT_MODE_DISABLED, &r3);
    P("custom %08lx", (long)hr);
    if (r3) P(" %.2f %.2f %.2f %.2f %d %d %d", IDWriteRenderingParams3_GetGamma(r3), IDWriteRenderingParams3_GetEnhancedContrast(r3), IDWriteRenderingParams3_GetGrayscaleEnhancedContrast(r3),
              IDWriteRenderingParams3_GetClearTypeLevel(r3), IDWriteRenderingParams3_GetPixelGeometry(r3), r3->lpVtbl->GetRenderingMode1(r3), IDWriteRenderingParams3_GetGridFitMode(r3));
    end_line();
    r3 = NULL;
    P("bad gray %08lx", (long)((IDWriteFactory3 *)f5)->lpVtbl->CreateCustomRenderingParams((IDWriteFactory3 *)f5, 2.0f, 0.5f, -1.0f, 0.25f, 0, 0, 0, &r3)); end_line();
    for (k = 0; k < 2; k++) for (i = 0; i < 7; i++) {
        static const DWRITE_MATRIX turned = { 0.8f, 0.6f, -0.6f, 0.8f, 0, 0 };
        DWRITE_RENDERING_MODE1 m = 99;
        DWRITE_GRID_FIT_MODE g = 99;
        hr = f->lpVtbl->GetRecommendedRenderingMode(f, ems[i], 96, 96, k ? &turned : NULL, FALSE, DWRITE_OUTLINE_THRESHOLD_ANTIALIASED, DWRITE_MEASURING_MODE_NATURAL, NULL, &m, &g);
        P("recommended %d %d %08lx mode %d grid %d", (int)ems[i], k, (long)hr, m, g); end_line();
    }
}

/* ---- the face where Windows' own code gets it --------------------------------- */
static void t_native(void)
{
    static const WCHAR text[] = L"Affine Wave";
    IDWriteFontFace3 *f = face3(L"LiberationSans-Regular.ttf", 0, 0);
    IDWriteTextAnalyzer *an = NULL;
    IDWriteGdiInterop *gdi = NULL;
    IDWriteBitmapRenderTarget *t = NULL;
    IDWriteRenderingParams3 *rp = NULL;
    DWRITE_SCRIPT_ANALYSIS sa = { 0 };
    DWRITE_SHAPING_TEXT_PROPERTIES tp[32];
    DWRITE_SHAPING_GLYPH_PROPERTIES gp[32];
    DWRITE_GLYPH_OFFSET off[32];
    UINT16 map[32], g[32];
    FLOAT adv[32];
    UINT32 n = 0, i;
    LOGFONTW lf;
    HRESULT hr;
    DWRITE_GLYPH_RUN run;
    if (!f) { check("face", FALSE); return; }
    { DWRITE_FONT_METRICS1 fm; DWRITE_CARET_METRICS c; DWRITE_UNICODE_RANGE rg[4]; f->lpVtbl->GetMetrics(f, &fm);
      P("metrics %u %u %u %u %d %u box %d %d %d %d sub %d %d %d %d sup %d %d %d %d typo %d", fm.designUnitsPerEm, fm.ascent, fm.descent, fm.lineGap, fm.capHeight, fm.xHeight, fm.glyphBoxLeft, fm.glyphBoxTop, fm.glyphBoxRight, fm.glyphBoxBottom,
        fm.subscriptPositionX, fm.subscriptPositionY, fm.subscriptSizeX, fm.subscriptSizeY, fm.superscriptPositionX, fm.superscriptPositionY, fm.superscriptSizeX, fm.superscriptSizeY, fm.hasTypographicMetrics); end_line();
      f->lpVtbl->GetCaretMetrics(f, &c); P("caret %d %d %d mono %d", c.slopeRise, c.slopeRun, c.offset, f->lpVtbl->IsMonospacedFont(f)); end_line();
      hr = f->lpVtbl->GetUnicodeRanges(f, 0, NULL, &n); P("ranges %08lx %u", (long)hr, n); hr = f->lpVtbl->GetUnicodeRanges(f, 4, rg, &n); P(" %08lx %u %x-%x %x-%x", (long)hr, n, rg[0].first, rg[0].last, rg[3].first, rg[3].last); end_line();
      P("has a %d snowman %d colour %d", f->lpVtbl->HasCharacter(f, 'a'), f->lpVtbl->HasCharacter(f, 0x2603), f->lpVtbl->IsColorFont(f)); end_line(); }
    IDWriteFactory_CreateTextAnalyzer(f0, &an);
    sa.script = 0;
    { IDWriteTextLayout *none = NULL; (void)none; }
    hr = IDWriteTextAnalyzer_GetGlyphs(an, text, 11, (IDWriteFontFace *)f, FALSE, FALSE, &sa, L"en-us", NULL, NULL, NULL, 0, 32, map, tp, g, gp, &n);
    P("GetGlyphs %08lx %u:", (long)hr, n); for (i = 0; !hr && i < n; i++) P(" %u", g[i]); end_line();
    if (!hr) {
        hr = IDWriteTextAnalyzer_GetGlyphPlacements(an, text, map, tp, 11, g, gp, n, (IDWriteFontFace *)f, 16.0f, FALSE, FALSE, &sa, L"en-us", NULL, NULL, 0, adv, off);
        P("NUM placements %d", (int)hr); for (i = 0; !hr && i < n; i++) P(" %.3f", adv[i]); end_line();
        hr = IDWriteTextAnalyzer_GetGdiCompatibleGlyphPlacements(an, text, map, tp, 11, g, gp, n, (IDWriteFontFace *)f, 16.0f, 1.0f, NULL, FALSE, FALSE, FALSE, &sa, L"en-us", NULL, NULL, 0, adv, off);
        P("NUM gdi placements %d", (int)hr); for (i = 0; !hr && i < n; i++) P(" %.3f", adv[i]); end_line();
    }
    {   /* the newer analyzer's (7 with its platform update, 8 and later) with VistaExt's face and Windows' own: the same answers */
        IDWriteTextAnalyzer1 *a1 = NULL; IDWriteTextAnalyzer2 *a2 = NULL; IDWriteFontFace *two[2] = { (IDWriteFontFace *)f, NULL };
        IDWriteFontFile *ff = file_of(L"LiberationSans-Regular.ttf"); int w;
        IDWriteFactory_CreateFontFace(f0, DWRITE_FONT_FACE_TYPE_TRUETYPE, 1, &ff, 0, 0, &two[1]);
        IDWriteTextAnalyzer_QueryInterface(an, &IID_IDWriteTextAnalyzer1, (void **)&a1);
        IDWriteTextAnalyzer_QueryInterface(an, &IID_IDWriteTextAnalyzer2, (void **)&a2);
        P("INFO analyzer1 %d analyzer2 %d", a1 != NULL, a2 != NULL); end_line();
        if (a1 && two[1]) {
            static struct { HRESULT h[8]; DWRITE_JUSTIFICATION_OPPORTUNITY jo[32]; FLOAT ja[32]; DWRITE_GLYPH_OFFSET jo2[32]; INT32 base; BOOL there, simple; UINT32 upto; UINT16 ix[32];
                            FLOAT aa[32]; DWRITE_GLYPH_OFFSET ao[32]; UINT32 jn, tags; UINT16 cl[32], jg[32]; DWRITE_FONT_FEATURE_TAG tag[64]; UINT8 on[32]; } r[2];
            static DWRITE_SCRIPT_ANALYSIS latin;
            static DWRITE_GLYPH_OFFSET zero[32]; static FLOAT ten[32];
            memset(r, 0, sizeof(r));
            for (i = 0; i < 32; i++) ten[i] = 10.0f;
            latin.script = 49;                                /* (any that is not 0: read as an address when the wrong method is taken) */
            for (w = 0; w < 2; w++) {
                r[w].h[0] = a1->lpVtbl->GetBaseline(a1, two[w], DWRITE_BASELINE_ROMAN, FALSE, TRUE, latin, L"en-us", &r[w].base, &r[w].there);
                r[w].h[1] = a1->lpVtbl->GetTextComplexity(a1, text, 11, two[w], &r[w].simple, &r[w].upto, r[w].ix);
                r[w].h[2] = a1->lpVtbl->GetJustificationOpportunities(a1, two[w], 16.0f, latin, 11, n, text, map, gp, r[w].jo);
                r[w].h[3] = a1->lpVtbl->JustifyGlyphAdvances(a1, 200.0f, n, r[w].jo, ten, zero, r[w].ja, r[w].jo2);
                r[w].h[4] = a1->lpVtbl->GetJustifiedGlyphs(a1, two[w], 16.0f, latin, 11, n, 32, map, g, ten, r[w].ja, zero, gp, &r[w].jn, r[w].cl, r[w].jg, r[w].aa, r[w].ao);
                if (a2) {
                    r[w].h[5] = a2->lpVtbl->GetTypographicFeatures(a2, two[w], latin, L"en-us", 64, &r[w].tags, r[w].tag);
                    r[w].h[6] = a2->lpVtbl->CheckTypographicFeature(a2, two[w], latin, L"en-us", DWRITE_FONT_FEATURE_TAG_KERNING, n, g, r[w].on);
                }
            }
            P("INFO analyzer answers"); for (i = 0; i < 7; i++) P(" %08lx", (long)r[0].h[i]); P(" simple %d %u baseline %d", r[0].simple, r[0].upto, r[0].base); end_line();
            check("the newer analyzer with VistaExt's face: as with Windows' own", !memcmp(&r[0], &r[1], sizeof(r[0])));
            check("... and GetTextComplexity answers", r[0].h[1] == S_OK && r[0].upto > 0);
        }
        if (a1) IDWriteTextAnalyzer1_Release(a1);
        if (a2) IDWriteTextAnalyzer2_Release(a2);
        if (two[1]) IDWriteFontFace_Release(two[1]);
    }
    IDWriteFactory_GetGdiInterop(f0, &gdi);
    memset(&lf, 0, sizeof(lf));
    hr = IDWriteGdiInterop_ConvertFontFaceToLOGFONT(gdi, (IDWriteFontFace *)f, &lf); P("logfont %08lx %ld ", (long)hr, lf.lfWeight); wide(lf.lfFaceName); end_line();
    {   /* gpui asks for it with every run it draws */
        IDWriteFontFace *nat = NULL; IDWriteFontFile *ff = file_of(L"LiberationSans-Regular.ttf"); IDWriteFontFace3 *a = NULL; LARGE_INTEGER t0, t1, fq;
        IDWriteFactory_CreateFontFace(f0, DWRITE_FONT_FACE_TYPE_TRUETYPE, 1, &ff, 0, 0, &nat);
        QueryPerformanceFrequency(&fq); QueryPerformanceCounter(&t0);
        for (i = 0; nat && i < 1000; i++) { a = NULL; IDWriteFontFace_QueryInterface(nat, &IID_IDWriteFontFace3, (void **)&a); if (a) IDWriteFontFace3_Release(a); }
        QueryPerformanceCounter(&t1);
        P("INFO FontFace3 asked for: %ld us", (long)((double)(t1.QuadPart - t0.QuadPart) * 1000 / (double)fq.QuadPart)); end_line();
        check("FontFace3 of a plain face", a != NULL);
    }
    if (g_mine) {
        IDWriteFont *font = NULL;
        hr = IDWriteFontCollection1_GetFontFromFontFace(g_mine, (IDWriteFontFace *)f, &font); P("font of face %08lx", (long)hr); if (font) P(" w%d", IDWriteFont_GetWeight(font)); end_line();
        if (font) {
            IDWriteFontFamily *fam = NULL; IDWriteFontCollection *c = NULL; IDWriteFontCollection1 *c1 = NULL; IDWriteFont3 *f3 = NULL; IDWriteLocalizedStrings *l = NULL; BOOL there = FALSE;
            IDWriteFont_GetFontFamily(font, &fam); IDWriteFontFamily_GetFontCollection(fam, &c);
            hr = IDWriteFontCollection_QueryInterface(c, &IID_IDWriteFontCollection1, (void **)&c1); P("Collection1 of family %08lx", (long)hr); end_line();
            hr = IDWriteFont_QueryInterface(font, &IID_IDWriteFont3, (void **)&f3); P("Font3 %08lx", (long)hr);
            if (f3) { hr = f3->lpVtbl->GetInformationalStrings(f3, DWRITE_INFORMATIONAL_STRING_FULL_NAME, &l, &there); P(" %08lx %d", (long)hr, there); strings(l); } end_line();
        }
    }
    ((IDWriteFactory3 *)f5)->lpVtbl->CreateCustomRenderingParams((IDWriteFactory3 *)f5, 1.8f, 0.5f, 0.5f, 1.0f, DWRITE_PIXEL_GEOMETRY_RGB, DWRITE_RENDERING_MODE1_NATURAL_SYMMETRIC, DWRITE_GRID_FIT_MODE_DEFAULT, &rp);
    hr = IDWriteGdiInterop_CreateBitmapRenderTarget(gdi, NULL, 80, 32, &t); P("bitmap target %08lx", (long)hr); end_line();
    if (t) {
        HDC dc = IDWriteBitmapRenderTarget_GetMemoryDC(t);
        DIBSECTION ds;
        RECT all = { 0, 0, 80, 32 };
        IDWriteBitmapRenderTarget_SetPixelsPerDip(t, 1.0f);
        FillRect(dc, &all, GetStockObject(WHITE_BRUSH));
        run_of(&run, f, 20.0f);
        hr = IDWriteBitmapRenderTarget_DrawGlyphRun(t, 4.0f, 22.0f, DWRITE_MEASURING_MODE_NATURAL, &run, (IDWriteRenderingParams *)rp, 0, NULL); P("DrawGlyphRun %08lx", (long)hr); end_line();
        GdiFlush();
        if (GetObjectW(GetCurrentObject(dc, OBJ_BITMAP), sizeof(ds), &ds) && ds.dsBm.bmBits) {
            for (i = 0; i < 80 * 32; i++) memcpy(g_pix + 3 * i, (BYTE *)ds.dsBm.bmBits + 4 * i, 3);
            pixels("ct-target", g_pix, 240, 32);
        }
    }
    {   IDWriteColorGlyphRunEnumerator *e = NULL; IDWriteColorGlyphRunEnumerator1 *e1 = NULL; D2D1_POINT_2F o = { 0, 0 };
        run_of(&run, f, 20.0f);
        hr = ((IDWriteFactory2 *)f5)->lpVtbl->TranslateColorGlyphRun((IDWriteFactory2 *)f5, 0, 0, &run, NULL, DWRITE_MEASURING_MODE_NATURAL, NULL, 0, &e); P("colours %08lx", (long)hr);
        hr = ((IDWriteFactory4 *)f5)->lpVtbl->TranslateColorGlyphRun((IDWriteFactory4 *)f5, o, &run, NULL, 0xff, DWRITE_MEASURING_MODE_NATURAL, NULL, 0, &e1); P(" %08lx", (long)hr); end_line(); }
}

/* ---- fonts in memory, and the list of fonts as Qt 6.8 reads it ------------------ */
static void t_memory(void)
{
    WCHAR p[MAX_PATH];
    HANDLE h;
    DWORD size, got = 0;
    void *data;
    IDWriteInMemoryFontFileLoader *ld = NULL;
    IDWriteFontFile *ff = NULL;
    IDWriteFontSetBuilder1 *b = NULL;
    IDWriteFontSet *s = NULL;
    IDWriteFontCollection1 *c = NULL;
    HRESULT hr;
    lstrcpyW(p, g_fonts); lstrcatW(p, L"LiberationSans-Bold.ttf");
    h = CreateFileW(p, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    size = GetFileSize(h, NULL);
    data = HeapAlloc(GetProcessHeap(), 0, size);
    ReadFile(h, data, size, &got, NULL);
    CloseHandle(h);
    hr = IDWriteFactory5_CreateInMemoryFontFileLoader(f5, &ld); P("loader %08lx", (long)hr);
    hr = IDWriteFactory_RegisterFontFileLoader(f0, (IDWriteFontFileLoader *)ld); P(" %08lx", (long)hr);
    hr = IDWriteInMemoryFontFileLoader_CreateInMemoryFontFileReference(ld, f0, data, size, NULL, &ff); P(" %08lx count %u", (long)hr, IDWriteInMemoryFontFileLoader_GetFileCount(ld)); end_line();
    HeapFree(GetProcessHeap(), 0, data);
    IDWriteFactory5_CreateFontSetBuilder(f5, &b);
    hr = IDWriteFontSetBuilder1_AddFontFile(b, ff); P("add %08lx", (long)hr); end_line();
    IDWriteFontSetBuilder1_CreateFontSet(b, &s);
    set("memory", s, TRUE);
    IDWriteFactory5_CreateFontCollectionFromFontSet(f5, s, &c);
    collection("memory", (IDWriteFontCollection *)c);
}
static void t_system(void)
{
    IDWriteFactory6 *f6 = NULL;
    IDWriteFontCollection2 *c = NULL;
    IDWriteFontCollection1 *c1 = NULL;
    IDWriteFontSet *s = NULL, *s2 = NULL;
    UINT32 i, k, fonts = 0, plain = 0, bad = 0, n;
    DWORD t0 = GetTickCount(), t1, t2;
    HRESULT hr = IDWriteFactory5_QueryInterface(f5, &IID_IDWriteFactory6, (void **)&f6);
    check("Factory6", !hr && f6);
    if (!f6) return;
    hr = f6->lpVtbl->GetSystemFontCollection(f6, FALSE, DWRITE_FONT_FAMILY_MODEL_TYPOGRAPHIC, &c);
    check("Factory6 collection", !hr && c);
    if (!c) return;
    n = c->lpVtbl->GetFontFamilyCount(c);
    for (i = 0; i < n; i++) {
        IDWriteFontFamily2 *fam = NULL;
        IDWriteLocalizedStrings *l = NULL;
        if (c->lpVtbl->GetFontFamily(c, i, &fam) || !fam) { bad++; continue; }
        if (fam->lpVtbl->GetFamilyNames(fam, &l) || !l) bad++; else IDWriteLocalizedStrings_Release(l);
        for (k = 0; k < fam->lpVtbl->GetFontCount(fam); k++) {
            IDWriteFont3 *font = NULL;
            BOOL there;
            l = NULL;
            if (((IDWriteFontFamily1 *)fam)->lpVtbl->GetFont((IDWriteFontFamily1 *)fam, k, &font) || !font) { bad++; continue; }
            fonts++;
            if (!font->lpVtbl->GetSimulations(font)) {
                plain++;
                if (font->lpVtbl->GetInformationalStrings(font, DWRITE_INFORMATIONAL_STRING_WIN32_FAMILY_NAMES, &l, &there) || !there) bad++; else IDWriteLocalizedStrings_Release(l);
            }
            font->lpVtbl->Release(font);
        }
        fam->lpVtbl->Release(fam);
    }
    t1 = GetTickCount();
    P("INFO system %u families %u fonts %u plain %u bad %lu ms", n, fonts, plain, bad, t1 - t0); end_line();
    check("system fonts listed", n && fonts && !bad);
    IDWriteFactory5_GetSystemFontSet(f5, &s); IDWriteFactory5_GetSystemFontSet(f5, &s2);
    check("one system set", s && s == s2);
    check("system set without simulated fonts", s && IDWriteFontSet_GetFontCount(s) >= plain);
    {   DWRITE_FONT_PROPERTY q = { 2, NULL, L"" }; IDWriteFontFamily *fam = NULL; IDWriteLocalizedStrings *l = NULL; WCHAR name[200] = L""; IDWriteFontSet *o = NULL;
        t1 = GetTickCount();
        ((IDWriteFontCollection *)c)->lpVtbl->GetFontFamily((IDWriteFontCollection *)c, 0, &fam); IDWriteFontFamily_GetFamilyNames(fam, &l); IDWriteLocalizedStrings_GetString(l, 0, name, 200); q.propertyValue = name; q.propertyId = 1;
        SET_MATCH_P(s, &q, 1, &o); t2 = GetTickCount();
        check("first family found in the set", o && IDWriteFontSet_GetFontCount(o) > 0);
        q.propertyId = 2; SET_MATCH_P(s, &q, 1, &o);
        P("INFO match %lu ms, typographic %lu ms", t2 - t1, GetTickCount() - t2); end_line(); }
    hr = IDWriteFactory5_GetSystemFontCollection(f5, FALSE, &c1, FALSE);
    s2 = NULL; IDWriteFontCollection1_GetFontSet(c1, &s2);
    check("system collection's set", s2 && IDWriteFontSet_GetFontCount(s2) == IDWriteFontSet_GetFontCount(s));
}

/* ---- Direct2D: draws the same with either face ----------------------------------- */
typedef HRESULT (WINAPI *d2d_create)(D2D1_FACTORY_TYPE, REFIID, const D2D1_FACTORY_OPTIONS *, void **);
static BOOL d2d_draw(ID2D1Factory *d2, int what, IDWriteFontFace *face, IDWriteTextFormat *tf, BYTE *to)
{
    static const D2D1_RECT_F all = { 0, 0, 160, 40 };
    D2D1_RENDER_TARGET_PROPERTIES rp = { D2D1_RENDER_TARGET_TYPE_SOFTWARE, { DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE }, 96, 96 };
    BITMAPINFO bi = { { sizeof(BITMAPINFOHEADER), 160, -40, 1, 32 } };
    D2D1_COLOR_F white = { 1, 1, 1, 1 }, black = { 0, 0, 0, 1 };
    D2D1_POINT_2F at = { 4, 26 }, zero = { 4, 4 };
    ID2D1DCRenderTarget *t = NULL;
    ID2D1SolidColorBrush *br = NULL;
    IDWriteTextLayout *lay = NULL;
    RECT box = { 0, 0, 160, 40 };
    void *bits = NULL;
    HDC dc = CreateCompatibleDC(NULL);
    HBITMAP bmp = CreateDIBSection(dc, &bi, 0, &bits, NULL, 0);
    HRESULT hr;
    SelectObject(dc, bmp);
    if (FAILED(hr = ID2D1Factory_CreateDCRenderTarget(d2, &rp, &t))) { P("INFO d2d target %08lx", (long)hr); end_line(); return FALSE; }
    ID2D1DCRenderTarget_BindDC(t, dc, &box);
    ID2D1RenderTarget_CreateSolidColorBrush((ID2D1RenderTarget *)t, &black, NULL, &br);
    ID2D1RenderTarget_BeginDraw((ID2D1RenderTarget *)t);
    ID2D1RenderTarget_Clear((ID2D1RenderTarget *)t, &white);
    ID2D1RenderTarget_SetTextAntialiasMode((ID2D1RenderTarget *)t, what == 3 ? D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE : D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
    if (what == 0 || what == 3) {
        DWRITE_GLYPH_RUN run;
        run_of(&run, (IDWriteFontFace3 *)face, 20.0f);
        ID2D1RenderTarget_DrawGlyphRun((ID2D1RenderTarget *)t, at, &run, (ID2D1Brush *)br, DWRITE_MEASURING_MODE_NATURAL);
    } else if (what == 1) {
        ID2D1RenderTarget_DrawText((ID2D1RenderTarget *)t, L"Wave text", 9, tf, &all, (ID2D1Brush *)br, D2D1_DRAW_TEXT_OPTIONS_NONE, DWRITE_MEASURING_MODE_NATURAL);
    } else {
        IDWriteFactory_CreateTextLayout(f0, L"Wave text", 9, tf, 160, 40, &lay);
        ID2D1RenderTarget_DrawTextLayout((ID2D1RenderTarget *)t, zero, lay, (ID2D1Brush *)br, D2D1_DRAW_TEXT_OPTIONS_NONE);
    }
    hr = ID2D1RenderTarget_EndDraw((ID2D1RenderTarget *)t, NULL, NULL);
    GdiFlush();
    memcpy(to, bits, 160 * 40 * 4);
    ID2D1DCRenderTarget_Release(t);
    DeleteObject(bmp);
    DeleteDC(dc);
    if (hr) { P("INFO d2d draw %d %08lx", what, (long)hr); end_line(); }
    return SUCCEEDED(hr);
}
static BOOL ink(const BYTE *p) { int i, n = 0; for (i = 0; i < 160 * 40 * 4; i++) if ((i & 3) != 3 && p[i] < 128) n++; return n > 60; }
static void t_d2d(void)
{
    static BYTE a[160 * 40 * 4], b[160 * 40 * 4];
    HMODULE m = LoadLibraryW(L"d2d1.dll");
    d2d_create mk = m ? (d2d_create)GetProcAddress(m, "D2D1CreateFactory") : NULL;
    HRESULT (WINAPI *own)(int, REFIID, IUnknown **) = (void *)GetProcAddress(GetModuleHandleW(L"dwrite.dll"), "DWriteCreateFactory");
    ID2D1Factory *d2 = NULL;
    IDWriteFactory *nf = NULL;
    IDWriteFontFile *ff = file_of(L"LiberationSans-Regular.ttf");
    IDWriteFontFace *nat = NULL;
    IDWriteFontFace3 *f = face3(L"LiberationSans-Regular.ttf", 0, 0);
    IDWriteTextFormat *tf = NULL, *ntf = NULL;
    IDWriteFontCollection *sys = NULL;
    static const D2D1_FACTORY_OPTIONS none;
    int i, k, same;
    if (!mk || mk(D2D1_FACTORY_TYPE_SINGLE_THREADED, &IID_ID2D1Factory, &none, (void **)&d2) || !d2) { P("INFO no Direct2D"); end_line(); return; }
    own(DWRITE_FACTORY_TYPE_SHARED, &IID_IDWriteFactory, (IUnknown **)&nf);
    IDWriteFactory_CreateFontFace(nf, DWRITE_FONT_FACE_TYPE_TRUETYPE, 1, &ff, 0, 0, &nat);
    IDWriteFactory_GetSystemFontCollection(f0, &sys, FALSE);
    IDWriteFactory_CreateTextFormat(f0, L"Tahoma", sys, 400, 0, 5, 18.0f, L"en-us", &tf);
    IDWriteFactory_CreateTextFormat(nf, L"Tahoma", NULL, 400, 0, 5, 18.0f, L"en-us", &ntf);
    if (!d2d_draw(d2, 0, nat, NULL, a)) return;
    for (i = 0; i < 4; i++) {
        static const char *const n[] = { "Direct2D DrawGlyphRun", "Direct2D DrawText", "Direct2D DrawTextLayout", "Direct2D DrawGlyphRun grayscale" };
        if (!d2d_draw(d2, i, nat, ntf, a) || !d2d_draw(d2, i, (IDWriteFontFace *)f, tf, b)) { check(n[i], FALSE); continue; }
        for (k = same = 0; k < (int)sizeof(a); k++) same += a[k] == b[k];
        P("INFO %s: %d of %d bytes the same, ink %d %d", n[i], same, (int)sizeof(a), ink(a), ink(b)); end_line();
        check(n[i], ink(b) && same == (int)sizeof(a));
    }
}

/* Where a fault is, and the return addresses on the stack, as module+offset (Direct2D
 * catches some itself and only says "no memory") */
static void place(ULONG_PTR a)
{
    HMODULE m = NULL;
    WCHAR n[MAX_PATH] = L"", *b;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)a, &m) || !m) { P(" ?"); return; }
    GetModuleFileNameW(m, n, MAX_PATH);
    for (b = n + lstrlenW(n); b > n && b[-1] != '\\'; b--) ;
    P(" "); wide(b); P("+%lx", (unsigned long)(a - (ULONG_PTR)m));
}
static LONG g_told = 100;       /* (0 from Direct2D on: C++ exceptions too) */
static LONG CALLBACK fault(EXCEPTION_POINTERS *e)
{
    ULONG_PTR *sp;
    MEMORY_BASIC_INFORMATION mi;
    int i, k;
    if (e->ExceptionRecord->ExceptionCode >> 28 < 0xC || (g_told >= 100 && e->ExceptionRecord->ExceptionCode >> 28 != 0xC) || InterlockedIncrement(&g_told) % 100 > 6) return EXCEPTION_CONTINUE_SEARCH;
#ifdef _WIN64
    sp = (ULONG_PTR *)e->ContextRecord->Rsp;
#else
    sp = (ULONG_PTR *)e->ContextRecord->Esp;
#endif
    if (g_n) end_line();
    P("INFO fault %08lx", e->ExceptionRecord->ExceptionCode); place((ULONG_PTR)e->ExceptionRecord->ExceptionAddress); P(" stack");
    for (i = k = 0; i < 400 && k < 24; i++)
        if (sp[i] > 0x10000 && VirtualQuery((void *)sp[i], &mi, sizeof(mi)) && mi.Type == MEM_IMAGE && (mi.Protect & 0xF0)) { place(sp[i]); k++; }
    end_line();
    return EXCEPTION_CONTINUE_SEARCH;
}

int main(int argc, char **argv)
{
    static const struct { const char *name; void (*run)(void); } all[] = { { "params", t_params }, { "sets", t_sets }, { "layout", t_layout }, { "analysis", t_analysis },
        { "native", t_native }, { "memory", t_memory }, { "system", t_system }, { "d2d", t_d2d } };
    HRESULT (WINAPI *mk)(int, REFIID, IUnknown **);
    WCHAR out[MAX_PATH];
    UINT i;
    int k;
    HRESULT hr;
    if (argc < 4) return 2;
    g_vx = !strcmp(argv[1], "vx");
    MultiByteToWideChar(CP_ACP, 0, argv[2], -1, g_fonts, MAX_PATH);
    lstrcatW(g_fonts, L"\\");
    MultiByteToWideChar(CP_ACP, 0, argv[3], -1, out, MAX_PATH);
    g_out = CreateFileW(out, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, 0, NULL);
    CoInitialize(NULL);
    AddVectoredExceptionHandler(1, fault);
    mk = (void *)GetProcAddress(LoadLibraryW(g_vx ? L"dwrvx.dll" : L"dwrite.dll"), "DWriteCreateFactory");
    if (!mk) { P("BAD no DWriteCreateFactory %lu", GetLastError()); end_line(); return 1; }
    hr = mk(DWRITE_FACTORY_TYPE_SHARED, &IID_IDWriteFactory5, (IUnknown **)&f5);
    if (hr) { P("BAD Factory5 %08lx", (long)hr); end_line(); return 1; }
    f0 = (IDWriteFactory *)f5;
    for (i = 0; i < ARRAYSIZE(all); i++) {
        for (k = 4; k < argc && strcmp(argv[k], all[i].name); k++) ;
        if (argc > 4 && k == argc) continue;
        P("BEGIN %s", all[i].name); end_line();
        if (all[i].run == t_d2d) g_told = 0;
        all[i].run();
    }
    P("END good %d bad %d", g_good, g_bad); end_line();
    return g_bad ? 1 : 0;
}
void mainCRTStartup(void) { int c = 0, s = 0; char **v = 0, **e = 0; __getmainargs(&c, &v, &e, 0, &s); ExitProcess(main(c, v)); }
