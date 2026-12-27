/* lzma.c - see lzma.h. Written for VistaExt from the format's description (the LZMA specification in Igor Pavlov's
 * LZMA SDK, public domain). What has been written is the dictionary: only a stream's beginning is ever asked for. */
#include "vx.h"
#include <stddef.h>
#include "lzma.h"

typedef USHORT prob;
typedef struct { prob choice[2], low[16][8], mid[16][8], high[256]; } lengths;
typedef struct {
    const BYTE *p, *e;
    DWORD range, code;
    BOOL bad;                                       /* the data ended too early */
    prob match[12][16], rep[12], rep0[12], rep1[12], rep2[12], rep0long[12][16], slot[4][64], dist[128], align[16];
    lengths len, replen;
    prob lit[1];                                    /* 0x300 for each of the 2^(lc+lp) contexts */
} lz;

static int bit(lz *z, prob *pr)
{
    DWORD bound = (z->range >> 11) * *pr;
    int b = z->code >= bound;
    if (b) { z->range -= bound; z->code -= bound; *pr -= *pr >> 5; }
    else { z->range = bound; *pr += (2048 - *pr) >> 5; }
    if (z->range < 1u << 24) {
        if (z->p == z->e) z->bad = TRUE;
        z->range <<= 8;
        z->code = z->code << 8 | (z->bad ? 0 : *z->p++);
    }
    return b;
}

static DWORD tree(lz *z, prob *pr, int bits)
{
    DWORD m = 1;
    int i;
    for (i = 0; i < bits; i++) m = m << 1 | bit(z, &pr[m]);
    return m - (1u << bits);
}

static DWORD back(lz *z, prob *pr, int bits)        /* lowest bit first */
{
    DWORD m = 1, v = 0;
    int i;
    for (i = 0; i < bits; i++) { int b = bit(z, &pr[m]); m = m << 1 | b; v |= (DWORD)b << i; }
    return v;
}

static DWORD length(lz *z, lengths *l, DWORD ps)
{
    if (!bit(z, &l->choice[0])) return 2 + tree(z, l->low[ps], 3);
    if (!bit(z, &l->choice[1])) return 10 + tree(z, l->mid[ps], 3);
    return 18 + tree(z, l->high, 8);
}

DWORD vx_lzma(const BYTE *in, DWORD n, BYTE *out, DWORD want)
{
    DWORD d = n ? in[0] : 255, lc = d % 9, lp = d / 9 % 5, pb = d / 45, at = 0, st = 0, r0 = 0, r1 = 0, r2 = 0, r3 = 0, k, len;
    SIZE_T size;
    lz *z;
    if (n < 10 || d >= 225 || lc + lp > 4 || in[5]) return 0;       /* (its first five bytes: the settings, and the dictionary's size) */
    size = sizeof(*z) + ((SIZE_T)0x300 << (lc + lp)) * sizeof(prob);
    if (!(z = HeapAlloc(GetProcessHeap(), 0, size))) return 0;
    for (k = 0; k < (size - offsetof(lz, match)) / sizeof(prob); k++) ((prob *)z->match)[k] = 1024;
    z->range = 0xFFFFFFFF;
    z->code = (DWORD)in[6] << 24 | in[7] << 16 | in[8] << 8 | in[9];
    z->p = in + 10; z->e = in + n;
    z->bad = FALSE;
    while (at < want && !z->bad) {
        DWORD ps = at & ((1u << pb) - 1);
        if (!bit(z, &z->match[st][ps])) {                           /* one byte */
            DWORD was = at ? out[at - 1] : 0, m = 1;
            prob *pr = z->lit + 0x300 * (((at & ((1u << lp) - 1)) << lc) + (was >> (8 - lc)));
            if (st >= 7) {
                DWORD mb = out[at - r0 - 1];
                while (m < 0x100) {
                    DWORD mbit = mb >> 7 & 1, b;
                    mb <<= 1;
                    b = bit(z, &pr[((1 + mbit) << 8) + m]);
                    m = m << 1 | b;
                    if (b != mbit) break;
                }
            }
            while (m < 0x100) m = m << 1 | bit(z, &pr[m]);
            out[at++] = (BYTE)m;
            st = st < 4 ? 0 : st < 10 ? st - 3 : st - 6;
            continue;
        }
        if (!bit(z, &z->rep[st])) {                                 /* a piece from a new place */
            DWORD slot;
            r3 = r2; r2 = r1; r1 = r0;
            len = length(z, &z->len, ps);
            slot = tree(z, z->slot[len < 6 ? len - 2 : 3], 6);
            if (slot < 4) r0 = slot;
            else {
                int more = (int)(slot >> 1) - 1;
                r0 = (2 | (slot & 1)) << more;
                if (slot < 14) r0 += back(z, z->dist + r0 - slot, more);
                else {
                    DWORD v = 0;
                    for (k = more - 4; k; k--) {
                        z->range >>= 1;
                        v <<= 1;
                        if (z->code >= z->range) { z->code -= z->range; v |= 1; }
                        if (z->range < 1u << 24) {
                            if (z->p == z->e) { z->bad = TRUE; break; }
                            z->range <<= 8;
                            z->code = z->code << 8 | *z->p++;
                        }
                    }
                    r0 += (v << 4) + back(z, z->align, 4);
                    if (r0 == 0xFFFFFFFF) break;                    /* the mark at the end */
                }
            }
            st = st < 7 ? 7 : 10;
        } else {                                                    /* from one of the last four places */
            if (!bit(z, &z->rep0[st])) {
                if (!bit(z, &z->rep0long[st][ps])) {
                    if (r0 >= at) break;
                    out[at] = out[at - r0 - 1];
                    at++;
                    st = st < 7 ? 9 : 11;
                    continue;
                }
            } else {
                DWORD r;
                if (!bit(z, &z->rep1[st])) r = r1;
                else {
                    if (!bit(z, &z->rep2[st])) r = r2;
                    else { r = r3; r3 = r2; }
                    r2 = r1;
                }
                r1 = r0;
                r0 = r;
            }
            len = length(z, &z->replen, ps);
            st = st < 7 ? 8 : 11;
        }
        if (r0 >= at) break;                                        /* before the beginning: damaged */
        for (; len && at < want; len--, at++) out[at] = out[at - r0 - 1];
    }
    HeapFree(GetProcessHeap(), 0, z);
    return at;
}
