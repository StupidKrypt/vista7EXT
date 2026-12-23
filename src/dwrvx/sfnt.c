/* sfnt.c - what the DirectWrite of Vista and 7 does not say about a font, read
 * from the font's own tables: the full name and the PostScript name (its
 * GetInformationalStrings answers "there is none"), the characters it has,
 * its bounding box, caret, sub- and superscript, and whether it is monospaced.
 *
 * Tables: OpenType specification (learn.microsoft.com/typography/opentype/spec):
 * name, cmap (formats 0, 4, 6, 12), head, hhea, OS/2, post. All values are
 * big-endian, and none is trusted: a font may be a web page's. The results are
 * those of Windows 8.1's IDWriteFontFace1 for all 897 fonts of a Linux PC
 * (tests/dwrite). */
#include "dwrvx_int.h"

#define TAG(a, b, c, d) ((UINT32)(a) | (UINT32)(b) << 8 | (UINT32)(c) << 16 | (UINT32)(d) << 24)

typedef struct { const BYTE *p; UINT32 n; void *ctx; } table;

static BOOL open_table(IDWriteFontFace *face, UINT32 tag, table *t)
{
    const void *p = NULL;
    BOOL there = FALSE;
    t->p = NULL; t->n = 0; t->ctx = NULL;
    if (FAILED(face->lpVtbl->TryGetFontTable(face, tag, &p, &t->n, &t->ctx, &there)) || !there) return FALSE;
    t->p = p;
    return p != NULL;
}
static void close_table(IDWriteFontFace *face, table *t) { if (t->p) face->lpVtbl->ReleaseFontTable(face, t->ctx); }

/* 0 beyond the table's end */
static UINT32 u16(const table *t, UINT32 at) { return at < t->n && t->n - at >= 2 ? (UINT32)t->p[at] << 8 | t->p[at + 1] : 0; }
static UINT32 u32(const table *t, UINT32 at) { return u16(t, at) << 16 | u16(t, at + 2); }
static INT16 i16(const table *t, UINT32 at) { return (INT16)u16(t, at); }

/* ---- names ---------------------------------------------------------------- */
/* Name <id> of the font, in every language it has one (only one for the PostScript
 * name, as Windows 8.1 gives it). *out stays NULL when the font has none. */
HRESULT dwr_sfnt_names(IDWriteFontFace *face, UINT32 id, IDWriteLocalizedStrings **out)
{
    table t;
    UINT32 i, n, base, len, off, k;
    HRESULT hr = S_OK;
    *out = NULL;
    if (!open_table(face, TAG('n', 'a', 'm', 'e'), &t)) return S_OK;
    n = u16(&t, 2);
    base = u16(&t, 4);
    for (i = 0; i < n && SUCCEEDED(hr); i++) {
        UINT32 r = 6 + 12 * i, platform = u16(&t, r), lang = u16(&t, r + 4);
        WCHAR locale[LOCALE_NAME_MAX_LENGTH], text[256];
        if (r + 12 > t.n) break;
        if (platform != 3 || u16(&t, r + 6) != id) continue;        /* Windows' names: UTF-16 */
        if (id == SFNT_POSTSCRIPT_NAME && lang != 0x409) continue;
        len = u16(&t, r + 8);
        off = base + u16(&t, r + 10);
        if (off > t.n || len > t.n - off || len < 2) continue;
        for (k = 0; k < len / 2 && k < ARRAYSIZE(text) - 1; k++) text[k] = (WCHAR)u16(&t, off + 2 * k);
        text[k] = 0;
        if (!LCIDToLocaleName(lang, locale, ARRAYSIZE(locale), 0)) continue;
        hr = dwr_add_string(out, locale, text);
    }
    close_table(face, &t);
    if (FAILED(hr)) DW_RELEASE(*out);
    else dwr_sort_strings(*out);
    return hr;
}

/* ---- characters ----------------------------------------------------------- */
typedef struct { DWRITE_UNICODE_RANGE *to; UINT32 room, n, first, last; BOOL open; } ranges;

static void has_character(ranges *r, UINT32 c)
{
    if (r->open && c == r->last + 1) { r->last = c; return; }
    if (r->open) {
        if (r->n < r->room) { r->to[r->n].first = r->first; r->to[r->n].last = r->last; }
        r->n++;
    }
    r->open = TRUE;
    r->first = r->last = c;
}

/* As IDWriteFontFace1::GetUnicodeRanges: *n is always what there is */
HRESULT dwr_sfnt_ranges(IDWriteFontFace *face, UINT32 room, DWRITE_UNICODE_RANGE *to, UINT32 *n)
{
    ranges r = { to, to ? room : 0 };
    table t;
    UINT32 i, at = 0, best = 0, g, c, count, next = 0;       /* groups are in ascending order: what goes back is skipped, */
    if (!n) return E_INVALIDARG;
    *n = 0;
    if (!open_table(face, TAG('c', 'm', 'a', 'p'), &t)) return S_OK;
    count = u16(&t, 2);
    for (i = 0; i < count && i < 64; i++) {        /* the widest Unicode table, else symbols */
        UINT32 e = 4 + 8 * i, platform = u16(&t, e), enc = u16(&t, e + 2);
        UINT32 rank = platform == 3 ? (enc == 10 ? 5 : enc == 1 ? 3 : enc == 0 ? 1 : 0)
                    : platform == 0 ? (enc == 4 || enc == 6 ? 4 : enc == 5 ? 0 : 2) : 0;
        if (rank > best) { best = rank; at = u32(&t, e + 4); }
    }
    if (best && at < t.n) switch (u16(&t, at)) {
    case 0:
        for (c = 0; c < 256 && at + 6 + c < t.n; c++) if (t.p[at + 6 + c]) has_character(&r, c);
        break;
    case 4: {
        UINT32 segs = u16(&t, at + 6) / 2, end = at + 14, start = end + 2 * segs + 2, delta = start + 2 * segs, offs = delta + 2 * segs;
        for (i = 0; i < segs && start + 2 * i < t.n; i++) {
            UINT32 a = u16(&t, start + 2 * i), z = u16(&t, end + 2 * i), d = u16(&t, delta + 2 * i), o = u16(&t, offs + 2 * i);
            for (c = a > next ? a : next; c <= z && c < 0xFFFF; c++) {   /* or a hostile font keeps us busy for hours */
                g = o ? u16(&t, offs + 2 * i + o + 2 * (c - a)) : c;
                if ((!o || g) && ((g + d) & 0xFFFF)) has_character(&r, c);
            }
            if (z >= next) next = z + 1;
        }
        break; }
    case 6:
        g = u16(&t, at + 6);
        for (i = 0; i < u16(&t, at + 8); i++) if (u16(&t, at + 10 + 2 * i)) has_character(&r, g + i);
        break;
    case 12:
        count = u32(&t, at + 12);
        for (i = 0; i < count && i < t.n / 12; i++) {
            UINT32 e = at + 16 + 12 * i, a = u32(&t, e), z = u32(&t, e + 4);
            g = u32(&t, e + 8);
            for (c = a > next ? a : next; c <= z && c <= 0x10FFFF; c++) if (g + (c - a)) has_character(&r, c);
            if (z >= next) next = z < 0x10FFFF ? z + 1 : 0x110000;
        }
        break;
    }
    close_table(face, &t);
    if (r.open) { r.open = FALSE; if (r.n < r.room) { to[r.n].first = r.first; to[r.n].last = r.last; } r.n++; }
    *n = r.n;
    return r.n > r.room ? HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER) : S_OK;
}

/* ---- numbers -------------------------------------------------------------- */
void dwr_sfnt_metrics(IDWriteFontFace *face, DWRITE_FONT_METRICS1 *m)
{
    table t;
    if (open_table(face, TAG('h', 'e', 'a', 'd'), &t)) {
        m->glyphBoxLeft = i16(&t, 36); m->glyphBoxBottom = i16(&t, 38);
        m->glyphBoxRight = i16(&t, 40); m->glyphBoxTop = i16(&t, 42);
        close_table(face, &t);
    }
    if (open_table(face, TAG('O', 'S', '/', '2'), &t)) {
        m->subscriptSizeX = i16(&t, 10); m->subscriptSizeY = i16(&t, 12);
        m->subscriptPositionX = i16(&t, 14); m->subscriptPositionY = (INT16)-i16(&t, 16);
        m->superscriptSizeX = i16(&t, 18); m->superscriptSizeY = i16(&t, 20);
        m->superscriptPositionX = i16(&t, 22); m->superscriptPositionY = i16(&t, 24);
        m->hasTypographicMetrics = (u16(&t, 62) & 0x80) != 0;       /* USE_TYPO_METRICS */
        close_table(face, &t);
    }
}

void dwr_sfnt_caret(IDWriteFontFace *face, DWRITE_CARET_METRICS *c)
{
    table t;
    c->slopeRise = 1; c->slopeRun = c->offset = 0;
    if (!open_table(face, TAG('h', 'h', 'e', 'a'), &t)) return;
    if (i16(&t, 18) || i16(&t, 20)) { c->slopeRise = i16(&t, 18); c->slopeRun = i16(&t, 20); c->offset = i16(&t, 22); }
    close_table(face, &t);
}

BOOL dwr_sfnt_monospaced(IDWriteFontFace *face)
{
    table t;
    BOOL mono = FALSE;
    if (open_table(face, TAG('p', 'o', 's', 't'), &t)) { mono = u32(&t, 12) != 0; close_table(face, &t); }
    return mono;
}
