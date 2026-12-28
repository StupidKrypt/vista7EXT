/* index.c - reading an SQLite file (sqlite.org, "Database File Format"): all rows of one table, in the file's order.
 * Winget's list is one. Its rows are short: a row that does not fit in its page (an "overflow") is left out. */
#include "store.h"

typedef struct { const BYTE *d; DWORD n, page, pages, left; row_fn fn; void *ctx; BOOL stop; } walk;

static DWORD be2(const BYTE *p) { return (DWORD)p[0] << 8 | p[1]; }
static DWORD be4(const BYTE *p) { return be2(p) << 16 | be2(p + 2); }

BOOL index_ok(const blob *b)
{
    DWORD page;
    if (b->n < 512 || vx_strcmp((const char *)b->d, "SQLite format 3")) return FALSE;       /* (its 16th byte is a 0) */
    page = be2(b->d + 16);
    return page >= 512 && page <= 32768 && !(page & (page - 1)) && b->n >= page && be4(b->d + 56) == 1 /* UTF-8 */;
}

static BOOL varint(const BYTE **p, const BYTE *end, ULONGLONG *v)
{
    int i;
    *v = 0;
    for (i = 0; i < 9; i++) {
        BYTE c;
        if (*p >= end) return FALSE;
        c = *(*p)++;
        if (i == 8) { *v = *v << 8 | c; return TRUE; }
        *v = *v << 7 | (c & 0x7F);
        if (!(c & 0x80)) return TRUE;
    }
    return TRUE;
}

static BOOL record(const BYTE *p, DWORD n, field *f)
{
    const BYTE *h = p, *end = p + n, *body;
    ULONGLONG hn, t, len;
    int i, k;
    vx_memset(f, 0, FIELDS * sizeof(*f));
    if (!varint(&h, end, &hn) || hn > n) return FALSE;
    body = p + (DWORD)hn;
    for (i = 0; i < FIELDS && h < p + (DWORD)hn; i++) {
        if (!varint(&h, p + (DWORD)hn, &t)) return FALSE;
        len = t >= 12 ? (t - 12) / 2 : t < 5 ? t : t == 5 ? 6 : t < 8 ? 8 : 0;
        if (len > (ULONGLONG)(end - body)) return FALSE;
        if (t >= 12) { f[i].type = t & 1 ? F_TEXT : F_BLOB; f[i].s.s = (const char *)body; f[i].s.n = (DWORD)len; }
        else if (t == 8 || t == 9) { f[i].type = F_INT; f[i].i = (LONGLONG)t - 8; }
        else if (t && t < 7) {
            f[i].type = F_INT;
            f[i].i = (signed char)body[0];
            for (k = 1; k < (int)len; k++) f[i].i = (LONGLONG)((ULONGLONG)f[i].i << 8 | body[k]);
        }
        body += (DWORD)len;
    }
    return TRUE;
}

static void page_rows(walk *w, DWORD no, int depth)
{
    const BYTE *pg, *h, *p, *end;
    DWORD kind, cells, i, at, head;
    ULONGLONG n, row;
    field f[FIELDS];
    if (w->stop || depth > 16 || !no || no > w->pages || !w->left) return;       /* (each page is met once: a ring ends) */
    w->left--;
    pg = w->d + (SIZE_T)(no - 1) * w->page;
    end = pg + w->page;
    h = pg + (no == 1 ? 100 : 0);
    kind = h[0];
    if (kind != 2 && kind != 5 && kind != 10 && kind != 13) return;
    head = kind < 8 ? 12 : 8;
    cells = be2(h + 3);
    if (cells > (DWORD)(end - h - head) / 2) return;
    for (i = 0; i < cells && !w->stop; i++) {
        at = be2(h + head + 2 * i);
        if (at + 4 > w->page) return;
        p = pg + at;
        if (kind < 8) { page_rows(w, be4(p), depth + 1); p += 4; }
        if (kind == 5 || w->stop) continue;
        if (!varint(&p, end, &n)) return;
        row = 0;
        if (kind == 13 && !varint(&p, end, &row)) return;
        if (n > (ULONGLONG)(end - p) || !record(p, (DWORD)n, f)) continue;
        if (kind == 13 && f[0].type == F_NULL) { f[0].type = F_INT; f[0].i = (LONGLONG)row; }   /* INTEGER PRIMARY KEY */
        if (!w->fn(w->ctx, f)) w->stop = TRUE;
    }
    if (kind < 8) page_rows(w, be4(h + 8), depth + 1);
}

static void rows(const blob *b, DWORD root, row_fn fn, void *ctx)
{
    walk w;
    w.d = b->d; w.n = b->n; w.page = be2(b->d + 16);
    w.left = w.pages = b->n / w.page;
    w.fn = fn; w.ctx = ctx; w.stop = FALSE;
    page_rows(&w, root, 0);
}

typedef struct { const char *name; DWORD root; } wanted;
static BOOL is_table(void *ctx, const field *f)              /* type, name, table, first page, SQL */
{
    wanted *t = ctx;
    SIZE_T n = vx_strlen(t->name), i;
    if (f[0].type != F_TEXT || f[0].s.n != 5 || *f[0].s.s != 't' || f[1].type != F_TEXT || f[1].s.n != n || f[3].type != F_INT) return TRUE;
    for (i = 0; i < n; i++) if (f[1].s.s[i] != t->name[i]) return TRUE;
    t->root = f[3].i > 0 && f[3].i < 0x7FFFFFFF ? (DWORD)f[3].i : 0;
    return FALSE;
}

void index_rows(const blob *b, const char *table, row_fn fn, void *ctx)
{
    wanted t = { table, 0 };
    if (!index_ok(b)) return;
    rows(b, 1, is_table, &t);
    if (t.root) rows(b, t.root, fn, ctx);
}
