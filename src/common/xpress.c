/* Xpress data (Windows 8), for Vista and 7, whose ntdll knows only LZNT1.
 *
 * Written from Microsoft's open specification [MS-XCA] (Xpress Compression
 * Algorithm): plain LZ77 (2.3, 2.4) and LZ77 with Huffman codes (2.1, 2.2). Every read and
 * write is checked: packed data comes from files and from the network.
 * Checked against data that Windows 8 and 8.1 packed (tests/backport/t_sys.c). */
#include "vx.h"
#include "xpress.h"
#include "huffman.h"
#include "lzfind.h"

#define ST_BAD XP_BAD

typedef struct { const BYTE *p; ULONG n, at; ULONG past; } reader;
static ULONG get(reader *r, ULONG bytes)
{
    ULONG v = 0, i;
    if (r->n - r->at < bytes) { r->past += bytes; r->at = r->n; return 0; }
    for (i = 0; i < bytes; i++) v |= (ULONG)r->p[r->at + i] << (8 * i);
    r->at += bytes;
    return v;
}

/* len bytes from <back> before the end; the source may run into what is being written.
 * What does not fit any more is left out. */
static BOOL copy_match(BYTE *out, ULONG nout, ULONG *at, ULONG back, ULONG len)
{
    ULONG i = *at;
    if (back > i) return FALSE;
    if (len > nout - i) len = nout - i;
    for (; len; len--, i++) out[i] = out[i - back];
    *at = i;
    return TRUE;
}

NTSTATUS xpress_unpack(BYTE *out, ULONG nout, const BYTE *in, ULONG nin, ULONG *got)
{
    reader r = { in, nin, 0, 0 };
    ULONG at = 0, flags = 0, left = 0, half = 0;        /* half: where the unused half of a length byte lies, plus 1 */
    while (at < nout) {
        ULONG m, len;
        if (!left) {
            if (r.at == r.n) break;
            flags = get(&r, 4);
            left = 32;
        }
        left--;
        if (r.at == r.n) break;                         /* the end: a match flag without a match */
        if (!(flags >> left & 1)) { out[at++] = in[r.at++]; continue; }
        m = get(&r, 2);
        len = m & 7;
        if (len == 7) {
            if (half) { len = in[half - 1] >> 4; half = 0; }
            else { len = get(&r, 1) & 15; half = r.at; }
            if (len == 15) {
                len = get(&r, 1);
                if (len == 255) {
                    len = get(&r, 2);
                    if (!len) len = get(&r, 4);
                    if (len < 15 + 7) return ST_BAD;
                    len -= 15 + 7;
                }
                len += 15;
            }
            len += 7;
        }
        if (r.past || len > 0xFFFFFFFFu - 3 || !copy_match(out, nout, &at, (m >> 3) + 1, len + 3)) return ST_BAD;
    }
    *got = at;
    return 0;
}

/* 512 codes of up to 15 bits, in order of length, then of number */
typedef struct { USHORT count[16], sorted[512]; } codes;
static BOOL read_codes(codes *c, const BYTE *table)
{
    USHORT at[16];
    ULONG i, fill = 0;
#define LEN(i) (table[(i) / 2] >> ((i) & 1 ? 4 : 0) & 15)
    vx_memset(c->count, 0, sizeof(c->count));
    for (i = 0; i < 512; i++) c->count[LEN(i)]++;
    c->count[0] = 0;
    at[0] = at[1] = 0;
    for (i = 1; i < 16; i++) {
        fill += (ULONG)c->count[i] << (15 - i);
        if (i < 15) at[i + 1] = at[i] + c->count[i];
    }
    if (fill != 1u << 15) return FALSE;                 /* every row of bits is a code, and one only */
    for (i = 0; i < 512; i++) if (LEN(i)) c->sorted[at[LEN(i)]++] = (USHORT)i;
#undef LEN
    return TRUE;
}

NTSTATUS xpress_huff_unpack(BYTE *out, ULONG nout, const BYTE *in, ULONG nin, ULONG *got)
{
    reader r = { in, nin, 0, 0 };
    codes c;
    ULONG at = 0;
    while (at < nout) {
        ULONG bits, end;
        int spare = 16;
        if (r.n - r.at < 256 + 4) { if (r.at == r.n && at) break; return ST_BAD; }
        if (!read_codes(&c, in + r.at)) return ST_BAD;
        r.at += 256;
        bits = get(&r, 2) << 16;
        bits |= get(&r, 2);
        end = nout - at > 65536 ? at + 65536 : nout;
#define TAKE(n) do { ULONG n_ = (n); if (n_) { bits <<= n_; if ((spare -= (int)n_) < 0) { bits |= get(&r, 2) << -spare; spare += 16; } } } while (0)
        while (at < end) {
            ULONG code = 0, first = 0, index = 0, n, sym, len, back, wide;
            for (n = 1; ; n++) {                        /* (the codes are complete: 15 bits always hit one) */
                code = bits >> (32 - n);
                if (code - first < c.count[n]) break;
                index += c.count[n];
                first = (first + c.count[n]) << 1;
            }
            sym = c.sorted[index + code - first];
            TAKE(n);
            if (r.past > 4) return ST_BAD;              /* (the last bits may be made up, not more) */
            if (sym < 256) { out[at++] = (BYTE)sym; continue; }
            /* The end mark is also the code for "three bytes, one back". Windows takes it for that
             * as long as there is room, and calls data bad that is shorter than <out>. Here it ends
             * such data, unless what is left can fill <out> to its last byte. */
            if (sym == 256 && r.at == r.n && !bits && ((nout - at) % 3 || ((nout - at) / 3 - 1) * n > (ULONG)(16 + spare))) { *got = at; return 0; }
            len = sym & 15;
            wide = (sym - 256) >> 4;
            if (len == 15) {
                len = get(&r, 1);
                if (len == 255) {
                    len = get(&r, 2);
                    if (!len) len = get(&r, 4);
                    if (len < 15) return ST_BAD;
                    len -= 15;
                }
                len += 15;
            }
            back = (1u << wide) | (wide ? bits >> (32 - wide) : 0);
            TAKE(wide);
            if (len > 0xFFFFFFFFu - 3 || !copy_match(out, nout, &at, back, len + 3)) return ST_BAD;
        }
#undef TAKE
    }
    *got = at;
    return 0;
}

/* ---- packing ------------------------------------------------------------------------- */
/* a match here, or a better one a byte later? */
static ULONG choose(lz_find *f, ULONG at, ULONG max, ULONG *back)
{
    ULONG len = lz_longest(f, at, max, back), other;
    if (len && len < 32 && max > len + 1 && lz_longest(f, at + 1, max - 1, &other) > len + 1) return 0;
    return len;
}

NTSTATUS xpress_pack(BYTE *out, ULONG nout, const BYTE *in, ULONG nin, ULONG *got, BOOL hard, void *work)
{
    lz_find f;
    ULONG at = 0, o = 4, flags = 0, left = 32, place = 0, half = 0, back = 0;     /* place: where the flags go */
#define PUT(v) do { if (o >= nout) return XP_SMALL; out[o++] = (BYTE)(v); } while (0)
#define FLAG(b) do { flags = flags << 1 | (b); if (!--left) { ULONG i_; for (i_ = 0; i_ < 4; i_++) out[place + i_] = (BYTE)(flags >> 8 * i_); \
        if (nout - o < 4) return XP_SMALL; place = o; o += 4; left = 32; } } while (0)
    if (nout < 4) return XP_SMALL;
    lz_start(&f, in, nin, 8192, hard ? 64 : 8, work);
    while (at < nin) {
        ULONG len = choose(&f, at, nin - at, &back), more;
        if (!len) { PUT(in[at++]); FLAG(0); continue; }
        at += len;
        len -= 3;
        PUT((back - 1) << 3 | (len < 7 ? len : 7));
        PUT((back - 1) >> 5);
        if (len >= 7) {
            more = len - 7 < 15 ? len - 7 : 15;
            if (half) { out[half - 1] |= (BYTE)(more << 4); half = 0; }
            else { PUT(more); half = o; }
            if (more == 15) {
                if (len - 22 < 255) PUT(len - 22);
                else {
                    PUT(255);
                    if (len >> 16) { PUT(0); PUT(0); }
                    PUT(len); PUT(len >> 8);
                    if (len >> 16) { PUT(len >> 16); PUT(len >> 24); }
                }
            }
        }
        FLAG(1);
    }
    flags = left == 32 ? 0xFFFFFFFFu : flags << left | ((1u << left) - 1);      /* the end: matches that are not there */
    for (left = 0; left < 4; left++) out[place + left] = (BYTE)(flags >> 8 * left);
    *got = o;
    return 0;
#undef PUT
#undef FLAG
}

/* the bits lie in 16-bit words, whose places are kept free ahead of the bytes in between, as the unpacker reads them */
typedef struct { BYTE *out; ULONG n, at, one, two, next; int spare; BOOL full; } writer;
static void word(writer *w, ULONG at, ULONG v) { if (at + 2 <= w->n) { w->out[at] = (BYTE)v; w->out[at + 1] = (BYTE)(v >> 8); } else w->full = TRUE; }
static void put(writer *w, ULONG v) { if (w->at < w->n) w->out[w->at] = (BYTE)v; else w->full = TRUE; w->at++; }
static void bits(writer *w, ULONG v, int n)
{
    if (w->spare >= n) { w->spare -= n; w->next = w->next << n | v; return; }
    word(w, w->one, w->next << w->spare | v >> (n - w->spare));
    w->spare += 16 - n;
    w->one = w->two; w->two = w->at; w->at += 2;
    w->next = v;
}

NTSTATUS xpress_huff_pack(BYTE *out, ULONG nout, const BYTE *in, ULONG nin, ULONG *got, BOOL hard, void *work)
{
    ULONG *token = (ULONG *)work + LZ_FIND_WORK(65536), *freq = token + 65537, *huff = freq + 512;
    USHORT *code = (USHORT *)(huff + VX_HUFF_WORK(512));
    BYTE *len = (BYTE *)(code + 512);
    lz_find f;
    writer w = { out, nout };
    ULONG at = 0, end, n, i, back = 0;
    lz_start(&f, in, nin, 65536, hard ? 64 : 12, work);
    do {
        end = nin - at > 65536 ? at + 65536 : nin;
        vx_memset(freq, 0, 512 * sizeof(ULONG));
        for (n = 0; at < end; ) {
            ULONG l = choose(&f, at, end - at, &back), wide = 0, sym;
            if (!l) { freq[token[n++] = in[at++]]++; continue; }
            at += l;
            l -= 3;
            while (back >> wide > 1) wide++;
            sym = 256 + (wide << 4) + (l < 15 ? l : 15);
            freq[sym]++;
            token[n++] = sym;
            token[n++] = back | l << 16;
        }
        if (end == nin) { freq[256]++; token[n++] = 0xFFFFFFFFu; }              /* the end mark */
        for (i = back = 0; i < 512; i++) back += freq[i] != 0;
        if (back < 2) freq[freq[256] ? 0 : 256]++;                              /* a code needs two */
        vx_huff_lengths(freq, 512, 15, len, huff);
        vx_huff_codes(len, 512, code);
        for (i = 0; i < 256; i++) put(&w, len[2 * i] | len[2 * i + 1] << 4);
        w.one = w.at; w.two = w.at + 2; w.at += 4;
        w.spare = 16; w.next = 0;
        for (i = 0; i < n; i++) {
            ULONG sym = token[i], l, wide;
            if (sym == 0xFFFFFFFFu) { bits(&w, code[256], len[256]); continue; }
            bits(&w, code[sym], len[sym]);
            if (sym < 256) continue;
            back = token[++i] & 0xFFFF; l = token[i] >> 16; wide = (sym - 256) >> 4;
            if (l >= 15) {
                if (l - 15 < 255) put(&w, l - 15);
                else { put(&w, 255); put(&w, l & 255); put(&w, l >> 8); }
            }
            bits(&w, back - (1u << wide), (int)wide);
        }
        word(&w, w.one, w.next << w.spare);
        word(&w, w.two, 0);
        if (w.full) return XP_SMALL;
    } while (at < nin);
    *got = w.at;
    return 0;
}
