/* ntvx - unpacking Xpress data (Windows 8), for Vista and 7, whose ntdll knows only LZNT1.
 *
 * Written from Microsoft's open specification [MS-XCA] (Xpress Compression
 * Algorithm): plain LZ77 (2.4) and LZ77 with Huffman codes (2.2). Every read and
 * write is checked: packed data comes from files and from the network.
 * Checked against data that Windows 8 and 8.1 packed (tests/backport/t_sys.c). */
#include "ntvx_int.h"
#if VX_OS < 602
#include "xpress.h"

#define ST_BAD ((NTSTATUS)0xC0000242L)      /* STATUS_BAD_COMPRESSION_BUFFER */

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
            if (sym == 256 && r.at == r.n) { *got = at; return 0; }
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
#endif
