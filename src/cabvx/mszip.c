/* cabvx - MSZIP: "CK", then Deflate data (RFC 1951). A block may repeat what the one before
 * ended with, if that was a full one (measured on Windows 8.1). The packer here does not
 * use that: each of its blocks can be unpacked by itself. */
#include "cabvx_int.h"
#if VX_OS < 602
#include "../common/huffman.h"
#include "../common/lzfind.h"

#define NLIT 288
#define NDIST 32
static const USHORT len_base[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
static const BYTE len_more[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
static const BYTE len_order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
/* distances: symbol s (from 4) begins at 1 + ((2 + s % 2) << (s / 2 - 1)), with s / 2 - 1 more bits */
static ULONG dist_more(ULONG s) { return s < 4 ? 0 : s / 2 - 1; }
static ULONG dist_base(ULONG s) { return s < 4 ? s + 1 : 1 + ((2 + (s & 1)) << (s / 2 - 1)); }

static void fixed_lengths(BYTE *len)            /* NLIT of them, then NDIST */
{
    ULONG i;
    for (i = 0; i < NLIT; i++) len[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
    for (i = 0; i < NDIST; i++) len[NLIT + i] = 5;
}

/* ---- unpacking ----------------------------------------------------------------------- */
typedef struct {
    const BYTE *in; ULONG n, at, bits, have;
    BOOL past;
    BYTE len[NLIT + NDIST];
    USHORT lits[NLIT], dists[NDIST];
    vx_huff_dec lit, dist;
} inflater;

static ULONG take(inflater *z, ULONG n)         /* at most 16 */
{
    ULONG v;
    while (z->have < n) {
        if (z->at < z->n) z->bits |= (ULONG)z->in[z->at++] << z->have; else z->past = TRUE;
        z->have += 8;
    }
    v = z->bits & ((1u << n) - 1);
    z->bits >>= n; z->have -= n;
    return v;
}

static ULONG symbol(inflater *z, const vx_huff_dec *d)      /* 0xFFFF: no such code */
{
    ULONG code = 0, first = 0, index = 0, n;
    for (n = 1; n < 16; n++) {
        code |= take(z, 1);
        if (code - first < d->count[n]) return d->sorted[index + code - first];
        index += d->count[n];
        first = (first + d->count[n]) << 1;
        code <<= 1;
    }
    return 0xFFFF;
}

static BOOL read_tables(inflater *z)
{
    ULONG nlit = take(z, 5) + 257, ndist = take(z, 5) + 1, ncl = take(z, 4) + 4, i, n, v, sym;
    BYTE all[NLIT + NDIST];
    if (nlit > 286 || ndist > 30) return FALSE;
    vx_memset(z->len, 0, 19);
    for (i = 0; i < ncl; i++) z->len[len_order[i]] = (BYTE)take(z, 3);
    if (!vx_huff_sort(&z->lit, z->len, 19, TRUE)) return FALSE;
    for (i = 0; i < nlit + ndist; ) {
        if ((sym = symbol(z, &z->lit)) < 16) { all[i++] = (BYTE)sym; continue; }
        if (sym > 18 || (sym == 16 && !i)) return FALSE;
        v = sym == 16 ? all[i - 1] : 0;
        n = sym == 16 ? 3 + take(z, 2) : sym == 17 ? 3 + take(z, 3) : 11 + take(z, 7);
        if (n > nlit + ndist - i) return FALSE;
        while (n--) all[i++] = (BYTE)v;
    }
    vx_memset(z->len, 0, sizeof(z->len));
    vx_memcpy(z->len, all, nlit);
    vx_memcpy(z->len + NLIT, all + nlit, ndist);
    return z->len[256] != 0;
}

/* a full set of codes, or a single one of one bit (RFC 1951, 3.2.7) */
static BOOL codes_right(const vx_huff_dec *d)
{
    ULONG i, fill = 0, n = 0;
    for (i = 1; i < 16; i++) { fill += (ULONG)d->count[i] << (15 - i); n += d->count[i]; }
    return fill == 1u << 15 || !n || (n == 1 && d->count[1] == 1);
}

NTSTATUS mszip_unpack(BYTE *out, ULONG nout, const BYTE *in, ULONG nin, ULONG *got, void *work, const BYTE *before, ULONG nbefore)
{
    inflater *z = work;
    ULONG at = 0, last, kind, sym, len, back;
    if (nin < 2 || in[0] != 'C' || in[1] != 'K') return XP_BAD;
    z->in = in; z->n = nin; z->at = 2; z->bits = z->have = 0; z->past = FALSE;
    z->lit.sorted = z->lits; z->dist.sorted = z->dists;
    do {
        last = take(z, 1);
        kind = take(z, 2);
        if (kind == 0) {
            take(z, z->have & 7);
            len = take(z, 16);
            if (len != (take(z, 16) ^ 0xFFFF) || z->past) return XP_BAD;
            z->at -= z->have / 8; z->bits = z->have = 0;
            if (len > z->n - z->at || len > nout - at) return XP_BAD;
            vx_memcpy(out + at, in + z->at, len);
            at += len; z->at += len;
            continue;
        }
        if (kind == 3) return XP_BAD;
        if (kind == 1) fixed_lengths(z->len);
        else if (!read_tables(z)) return XP_BAD;
        if (!vx_huff_sort(&z->lit, z->len, NLIT, FALSE) || !vx_huff_sort(&z->dist, z->len + NLIT, NDIST, FALSE) ||
            !codes_right(&z->lit) || !codes_right(&z->dist)) return XP_BAD;
        while ((sym = symbol(z, &z->lit)) != 256) {
            if (z->past) return XP_BAD;
            if (sym < 256) { if (at == nout) return XP_BAD; out[at++] = (BYTE)sym; continue; }
            if ((sym -= 257) > 28) return XP_BAD;
            len = len_base[sym] + take(z, len_more[sym]);
            if ((sym = symbol(z, &z->dist)) > 29) return XP_BAD;
            back = dist_base(sym) + take(z, dist_more(sym));
            if (z->past || back > at + nbefore || len > nout - at) return XP_BAD;
            for (; len && back > at; len--, at++) out[at] = before[nbefore + at - back];
            for (; len; len--, at++) out[at] = out[at - back];
        }
        if (z->past) return XP_BAD;
    } while (!last);
    if (z->past) return XP_BAD;
    *got = at;
    return 0;
}

/* ---- packing ------------------------------------------------------------------------- */
typedef struct {
    ULONG find[LZ_FIND_WORK(MSZIP_BLOCK)];
    ULONG token[MSZIP_BLOCK + 1];           /* a byte, or 1 << 31 | length << 16 | distance */
    ULONG freq[NLIT + NDIST], huff[VX_HUFF_WORK(NLIT)];
    USHORT code[NLIT + NDIST], clcode[19];
    BYTE len[NLIT + NDIST], fixed[NLIT + NDIST], clen[19], runs[2 * (NLIT + NDIST)];
    BYTE *out; ULONG nout, at, bits, have;
} deflater;

static void give(deflater *z, ULONG v, ULONG n)     /* at most 16 */
{
    z->bits |= v << z->have;
    for (z->have += n; z->have >= 8; z->have -= 8, z->bits >>= 8, z->at++) if (z->at < z->nout) z->out[z->at] = (BYTE)z->bits;
}
static void give_code(deflater *z, ULONG code, ULONG n)     /* codes go with their first bit first */
{
    ULONG i, v = 0;
    for (i = 0; i < n; i++) v |= (code >> i & 1) << (n - 1 - i);
    give(z, v, n);
}

static ULONG len_symbol(ULONG len) { ULONG s = 28; while (len_base[s] > len) s--; return s; }
static ULONG dist_symbol(ULONG back)
{
    ULONG s = 0, v = back - 1;
    if (v < 4) return v;
    while (v >> s > 3) s++;
    return 2 * s + (v >> s);
}

static ULONG cost(const deflater *z, const BYTE *len)
{
    ULONG i, n = 0;
    for (i = 0; i < NLIT + NDIST; i++) n += z->freq[i] * len[i];
    return n;
}

SIZE_T mszip_work(BOOL pack) { return pack ? sizeof(deflater) : sizeof(inflater); }

NTSTATUS mszip_pack(BYTE *out, ULONG nout, const BYTE *in, ULONG nin, ULONG *got, void *work)
{
    deflater *z = work;
    lz_find f;
    ULONG at, i, n = 0, r = 0, more = 0, nlit, ndist, ncl, own, back = 0, other, plain;
    if (nout < 2) return XP_SMALL;
    lz_start(&f, in, nin, MSZIP_BLOCK, 32, z->find);
    vx_memset(z->freq, 0, sizeof(z->freq));
    for (at = 0; at < nin; ) {
        ULONG len = lz_longest(&f, at, 258, &back);
        if (len && len < 32 && lz_longest(&f, at + 1, 258, &other) > len) len = 0;
        if (!len) { z->freq[in[at]]++; z->token[n++] = in[at++]; continue; }
        at += len;
        z->token[n++] = 1u << 31 | len << 16 | back;
        i = len_symbol(len); z->freq[257 + i]++; more += len_more[i];
        i = dist_symbol(back); z->freq[NLIT + i]++; more += dist_more(i);
    }
    z->freq[256]++;
    vx_huff_lengths(z->freq, NLIT, 15, z->len, z->huff);
    vx_huff_lengths(z->freq + NLIT, NDIST, 15, z->len + NLIT, z->huff);
    for (i = 0; i < NDIST; i++) if (z->len[NLIT + i]) break;
    if (i == NDIST) z->len[NLIT] = 1;                   /* there has to be a distance code */
    /* the lengths of the codes, themselves packed */
    for (nlit = 286; !z->len[nlit - 1]; nlit--) ;
    for (ndist = 30; ndist > 1 && !z->len[NLIT + ndist - 1]; ) ndist--;
    {
        ULONG freq[19], total = nlit + ndist, v, run;
#define LEN(i) z->len[(i) < nlit ? (i) : NLIT + (i) - nlit]
        vx_memset(freq, 0, sizeof(freq));
        for (i = 0; i < total; i += run) {
            v = LEN(i);
            for (run = 1; i + run < total && LEN(i + run) == v; ) run++;
            if (!v && run >= 3) {
                if (run > 138) run = 138;
                z->runs[r] = run > 10 ? 18 : 17; z->runs[r + 1] = (BYTE)(run - (run > 10 ? 11 : 3));
            } else if (i && LEN(i - 1) == v && run >= 3) {
                if (run > 6) run = 6;
                z->runs[r] = 16; z->runs[r + 1] = (BYTE)(run - 3);
            } else { run = 1; z->runs[r] = (BYTE)v; z->runs[r + 1] = 0; }
            freq[z->runs[r]]++;
            r += 2;
        }
#undef LEN
        for (i = v = 0; i < 19; i++) v += freq[i] != 0;
        if (v < 2) freq[freq[0] ? 1 : 0]++;
        vx_huff_lengths(freq, 19, 7, z->clen, z->huff);
        vx_huff_codes(z->clen, 19, z->clcode);
        for (ncl = 19; ncl > 4 && !z->clen[len_order[ncl - 1]]; ncl--) ;
        own = 14 + 3 * ncl + cost(z, z->len) + freq[16] * 2 + freq[17] * 3 + freq[18] * 7;
        for (i = 0; i < 19; i++) own += freq[i] * z->clen[i];
    }
    fixed_lengths(z->fixed);
    plain = cost(z, z->fixed);
    z->out = out; z->nout = nout; z->at = 2; z->bits = z->have = 0;
    out[0] = 'C'; out[1] = 'K';
    give(z, 1, 1);                                      /* the last block, as it is the only one */
    if ((own < plain ? own : plain) + more >= nin * 8 + 32) {
        give(z, 0, 7);
        give(z, nin, 16); give(z, nin ^ 0xFFFF, 16);
        if (z->at > nout || nin > nout - z->at) return XP_SMALL;
        vx_memcpy(out + z->at, in, nin);
        *got = z->at + nin;
        return 0;
    }
    if (own < plain) {
        give(z, 2, 2);
        give(z, nlit - 257, 5); give(z, ndist - 1, 5); give(z, ncl - 4, 4);
        for (i = 0; i < ncl; i++) give(z, z->clen[len_order[i]], 3);
        for (i = 0; i < r; i += 2) {
            give_code(z, z->clcode[z->runs[i]], z->clen[z->runs[i]]);
            if (z->runs[i] > 15) give(z, z->runs[i + 1], z->runs[i] == 16 ? 2 : z->runs[i] == 17 ? 3 : 7);
        }
    } else {
        give(z, 1, 2);
        vx_memcpy(z->len, z->fixed, sizeof(z->len));
    }
    vx_huff_codes(z->len, NLIT, z->code);
    vx_huff_codes(z->len + NLIT, NDIST, z->code + NLIT);
    for (i = 0; i < n; i++) {
        ULONG t = z->token[i], len, s;
        if (!(t >> 31)) { give_code(z, z->code[t], z->len[t]); continue; }
        len = t >> 16 & 0x7FFF; back = t & 0xFFFF;
        s = len_symbol(len);
        give_code(z, z->code[257 + s], z->len[257 + s]);
        give(z, len - len_base[s], len_more[s]);
        s = dist_symbol(back);
        give_code(z, z->code[NLIT + s], z->len[NLIT + s]);
        give(z, back - dist_base(s), dist_more(s));
    }
    give_code(z, z->code[256], z->len[256]);
    if (z->have) give(z, 0, 8 - z->have);
    if (z->at > nout) return XP_SMALL;
    *got = z->at;
    return 0;
}
#endif
