/* lzfind.h - finding what came before, for the packers (xpress.c, cabvx): the places
 * that begin with the same three bytes are chained, the newest first. */
#ifndef VX_LZFIND_H
#define VX_LZFIND_H
#define LZ_HASH 15
typedef struct {
    const BYTE *in;
    ULONG n, at;            /* bytes there are; places entered so far */
    ULONG window;           /* a power of two: how far back at the most */
    ULONG tries;            /* how many of a chain are looked at */
    ULONG *head, *prev;     /* 1 << LZ_HASH and <window> numbers: a place plus 1, 0 for none */
} lz_find;
#define LZ_FIND_WORK(window) ((1u << LZ_HASH) + (window))       /* numbers behind <work> */

static inline ULONG lz_hash(const BYTE *p) { return ((ULONG)p[0] << 16 | (ULONG)p[1] << 8 | p[2]) * 0x9E3779B1u >> (32 - LZ_HASH); }

static inline void lz_start(lz_find *f, const BYTE *in, ULONG n, ULONG window, ULONG tries, ULONG *work)
{
    f->in = in; f->n = n; f->at = 0; f->window = window; f->tries = tries;
    f->head = work; f->prev = work + (1u << LZ_HASH);
    vx_memset(f->head, 0, sizeof(ULONG) << LZ_HASH);
}

/* enters all places before <to> */
static inline void lz_enter(lz_find *f, ULONG to)
{
    for (; f->at < to; f->at++) {
        ULONG h;
        if (f->n - f->at < 3) { f->at = to; return; }
        h = lz_hash(f->in + f->at);
        f->prev[f->at & (f->window - 1)] = f->head[h];
        f->head[h] = f->at + 1;
    }
}

static inline ULONG lz_same(const BYTE *a, const BYTE *b, ULONG max)
{
    ULONG i = 0;
    while (i < max && a[i] == b[i]) i++;
    return i;
}

/* the longest match (3 to max bytes) at <pos>, less than <window> back: its length, or 0 */
static inline ULONG lz_longest(lz_find *f, ULONG pos, ULONG max, ULONG *back)
{
    ULONG best = 2, at, last = pos + 1, tries = f->tries;
    lz_enter(f, pos);
    if (max > f->n - pos) max = f->n - pos;
    if (max < 3) return 0;
    for (at = f->head[lz_hash(f->in + pos)]; at && at < last && pos + 1 - at < f->window && tries; tries--) {
        const BYTE *a = f->in + at - 1, *b = f->in + pos;
        last = at;
        if (a[best] == b[best] && a[0] == b[0]) {
            ULONG l = lz_same(a, b, max);
            if (l > best) { best = l; *back = pos + 1 - at; if (l == max || l >= 1024) break; }
        }
        at = f->prev[(at - 1) & (f->window - 1)];
    }
    return best > 2 ? best : 0;
}
#endif
