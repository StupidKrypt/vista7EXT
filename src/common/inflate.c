/* inflate.c - unpacks Deflate data (RFC 1951): .msix packages (msifix's zip.c), the script of NSIS installers
 * and what a WiX bundle says (vxpatch's native.c). What is read may be anybody's: every length and distance is checked. */
#include "vx.h"
#include "inflate.h"

#define NLIT 288
#define NDIST 32
#define FAST 10
static const USHORT len_base[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
static const BYTE len_more[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
static const BYTE len_order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };

typedef struct {
    USHORT fast[1 << FAST];             /* the next bits: symbol << 4 | its length; 0: a longer code */
    USHORT count[16], sorted[NLIT];
} codes;
typedef struct {
    vx_inflate_read read;
    void *from;
    ULONGLONG at, left, made, size;     /* where the rest lies; made: bytes unpacked so far, of size */
    DWORD in_n, in_at, bits, have, spare;   /* spare: bits made up after the end */
    vx_inflate_write out;
    void *ctx;
    BOOL stopped;
    codes lit, dist;
    BYTE len[NLIT + NDIST], in[65536], win[VX_INFLATE_CHUNK];
} inflater;

static void fill(inflater *s)           /* at least 24 bits */
{
    if (s->have <= 24 && s->in_n - s->in_at >= 4) {     /* four bytes at once; those that do not fit are read again next time, onto themselves */
        s->bits |= *(const DWORD UNALIGNED *)(s->in + s->in_at) << s->have;
        s->in_at += (31 - s->have) >> 3;
        s->have |= 24;
        return;
    }
    while (s->have <= 24) {
        if (s->in_at == s->in_n) {
            s->in_n = s->left > sizeof(s->in) ? sizeof(s->in) : (DWORD)s->left;
            s->in_at = 0;
            if (s->in_n && !s->read(s->from, s->at, s->in, s->in_n)) { s->in_n = 0; s->left = 0; }
            s->at += s->in_n; s->left -= s->in_n;
            if (!s->in_n) { s->have += 8; s->spare += 8; continue; }
        }
        s->bits |= (DWORD)s->in[s->in_at++] << s->have;
        s->have += 8;
    }
}
static BOOL past(const inflater *s) { return s->spare > s->have; }     /* bits were used that are not in the file */

static DWORD take(inflater *s, DWORD n)         /* at most 16 */
{
    DWORD v;
    fill(s);
    v = s->bits & ((1u << n) - 1);
    s->bits >>= n; s->have -= n;
    return v;
}

static DWORD symbol(inflater *s, const codes *c)        /* 0xFFFF: no such code */
{
    DWORD v, n, code = 0, first = 0, index = 0;
    fill(s);
    if ((v = c->fast[s->bits & ((1 << FAST) - 1)])) {
        s->bits >>= v & 15; s->have -= v & 15;
        return v >> 4;
    }
    for (n = 1; n < 16; n++) {
        code |= s->bits >> (n - 1) & 1;
        if (code - first < c->count[n]) {
            s->bits >>= n; s->have -= n;
            return c->sorted[index + code - first];
        }
        index += c->count[n];
        first = (first + c->count[n]) << 1;
        code <<= 1;
    }
    return 0xFFFF;
}

static BOOL set_codes(codes *c, const BYTE *len, DWORD n)
{
    DWORD i, k, l, code = 0, sum = 0, all = 0, next[16], at[16];
    vx_memset(c, 0, sizeof(*c));
    for (i = 0; i < n; i++) c->count[len[i]]++;
    c->count[0] = 0;
    for (l = 1, at[0] = 0, at[1] = 0; l < 16; l++) {
        code = (code + c->count[l - 1]) << 1;
        next[l] = code;
        if (l > 1) at[l] = at[l - 1] + c->count[l - 1];
        sum += (DWORD)c->count[l] << (15 - l); all += c->count[l];
    }
    /* a full set, none, or a single one of one bit (RFC 1951, 3.2.7) */
    if (sum != 1u << 15 && all && !(all == 1 && c->count[1] == 1)) return FALSE;
    for (i = 0; i < n; i++) {
        DWORD back = 0;
        if (!(l = len[i])) continue;
        c->sorted[at[l]++] = (USHORT)i;
        code = next[l]++;
        if (l > FAST) continue;
        for (k = 0; k < l; k++) back |= (code >> k & 1) << (l - 1 - k);
        for (; back < 1 << FAST; back += 1u << l) c->fast[back] = (USHORT)(i << 4 | l);
    }
    return TRUE;
}

static BOOL read_codes(inflater *s, DWORD kind)
{
    DWORD i, n, v, sym, nlit, ndist, ncl;
    if (kind == 1) {
        for (i = 0; i < NLIT; i++) s->len[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
        for (i = 0; i < NDIST; i++) s->len[NLIT + i] = 5;
        return set_codes(&s->lit, s->len, NLIT) && set_codes(&s->dist, s->len + NLIT, NDIST);
    }
    nlit = take(s, 5) + 257; ndist = take(s, 5) + 1; ncl = take(s, 4) + 4;
    if (nlit > 286 || ndist > 30) return FALSE;
    vx_memset(s->len, 0, 19);
    for (i = 0; i < ncl; i++) s->len[len_order[i]] = (BYTE)take(s, 3);
    if (!set_codes(&s->lit, s->len, 19)) return FALSE;
    for (i = 0; i < nlit + ndist; ) {
        if ((sym = symbol(s, &s->lit)) < 16) { s->len[i++] = (BYTE)sym; continue; }
        if (sym > 18 || (sym == 16 && !i)) return FALSE;
        v = sym == 16 ? s->len[i - 1] : 0;
        n = sym == 16 ? 3 + take(s, 2) : sym == 17 ? 3 + take(s, 3) : 11 + take(s, 7);
        if (n > nlit + ndist - i) return FALSE;
        while (n--) s->len[i++] = (BYTE)v;
    }
    return s->len[256] && !past(s) && set_codes(&s->dist, s->len + nlit, ndist) && set_codes(&s->lit, s->len, nlit);
}

static BOOL byte_out(inflater *s, BYTE b)
{
    if (s->made == s->size) return FALSE;
    s->win[s->made++ % VX_INFLATE_CHUNK] = b;
    if (!(s->made % VX_INFLATE_CHUNK) && !s->out(s->ctx, s->win, VX_INFLATE_CHUNK)) { s->stopped = TRUE; return FALSE; }
    return TRUE;
}

/* what was there <back> bytes ago, once more */
static BOOL again(inflater *s, DWORD back, DWORD len)
{
    if (len > s->size - s->made) return FALSE;
    while (len) {
        DWORD to = (DWORD)(s->made % VX_INFLATE_CHUNK), from = (to - back) & (VX_INFLATE_CHUNK - 1), n = len, i;
        if (n > VX_INFLATE_CHUNK - to) n = VX_INFLATE_CHUNK - to;
        if (n > VX_INFLATE_CHUNK - from) n = VX_INFLATE_CHUNK - from;
        if (n <= back) vx_memcpy(s->win + to, s->win + from, n);
        else for (i = 0; i < n; i++) s->win[to + i] = s->win[from + i];     /* it runs into itself: a pattern */
        s->made += n; len -= n;
        if (to + n == VX_INFLATE_CHUNK && !s->out(s->ctx, s->win, VX_INFLATE_CHUNK)) { s->stopped = TRUE; return FALSE; }
    }
    return TRUE;
}

static BOOL inflate(inflater *s)
{
    DWORD last, kind, sym, len, back;
    do {
        last = take(s, 1);
        kind = take(s, 2);
        if (kind == 3) return FALSE;
        if (!kind) {
            take(s, s->have & 7);
            len = take(s, 16);
            if (len != (take(s, 16) ^ 0xFFFF)) return FALSE;
            for (; len; len--) if (past(s) || !byte_out(s, (BYTE)take(s, 8))) return FALSE;
            continue;
        }
        if (!read_codes(s, kind)) return FALSE;
        while ((sym = symbol(s, &s->lit)) != 256) {
            if (past(s)) return FALSE;
            if (sym < 256) { if (!byte_out(s, (BYTE)sym)) return FALSE; continue; }
            if ((sym -= 257) > 28) return FALSE;
            len = len_base[sym] + take(s, len_more[sym]);
            if ((sym = symbol(s, &s->dist)) > 29) return FALSE;
            back = sym < 4 ? sym + 1 : 1 + ((2 + (sym & 1)) << (sym / 2 - 1)) + take(s, sym / 2 - 1);
            if (past(s) || back > s->made) return FALSE;
            if (!again(s, back, len)) return FALSE;
        }
    } while (!last);
    return !past(s) && s->made == s->size;
}

int vx_inflate(vx_inflate_read read, void *from, ULONGLONG at, ULONGLONG packed, ULONGLONG size, vx_inflate_write out, void *to)
{
    inflater *s = HeapAlloc(GetProcessHeap(), 0, sizeof(*s));
    DWORD n;
    int r = VX_INFLATE_DAMAGED;
    if (!s) return r;
    s->read = read; s->from = from; s->at = at; s->left = packed; s->made = 0; s->size = size;
    s->in_n = s->in_at = s->bits = s->have = s->spare = 0;
    s->out = out; s->ctx = to; s->stopped = FALSE;
    if (inflate(s)) {
        n = (DWORD)(s->made % VX_INFLATE_CHUNK);
        r = !n || out(to, s->win, n) ? VX_INFLATE_OK : VX_INFLATE_STOPPED;
    } else if (s->stopped) r = VX_INFLATE_STOPPED;
    HeapFree(GetProcessHeap(), 0, s);
    return r;
}

typedef struct { const BYTE *in; BYTE *out; DWORD n; } memory;
static BOOL from_memory(void *ctx, ULONGLONG at, void *d, DWORD n) { vx_memcpy(d, ((memory *)ctx)->in + (SIZE_T)at, n); return TRUE; }
static BOOL to_memory(void *ctx, const BYTE *d, DWORD n)
{
    memory *m = ctx;
    vx_memcpy(m->out + m->n, d, n);         /* (never more than the size asked for) */
    m->n += n;
    return TRUE;
}

BOOL vx_inflate_memory(const BYTE *packed, DWORD n, BYTE *out, DWORD size)
{
    memory m = { packed, out, 0 };
    return vx_inflate(from_memory, &m, 0, n, size, to_memory, &m) == VX_INFLATE_OK;
}

DWORD vx_inflate_cabinet(const BYTE *d, DWORD n, DWORD blocks, BYTE *out, DWORD size)
{
    inflater *s = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*s));
    memory m = { d, out, 0 };
    DWORD at = 0, packed, whole;
    if (!s) return 0;
    s->read = from_memory; s->from = &m;
    s->out = to_memory; s->ctx = &m;
    /* each: a sum (4 bytes), the packed size, the size, "CK", Deflate data that looks back into the blocks before it */
    for (; blocks && n - at >= 10; blocks--, at += 8 + packed) {
        packed = *(const USHORT UNALIGNED *)(d + at + 4);
        whole = *(const USHORT UNALIGNED *)(d + at + 6);
        if (packed < 2 || packed > n - at - 8 || d[at + 8] != 'C' || d[at + 9] != 'K' || whole > size - s->made) break;
        s->at = at + 10; s->left = packed - 2;
        s->in_n = s->in_at = s->bits = s->have = s->spare = 0;
        s->size = s->made + whole;
        if (!inflate(s)) break;
    }
    if (m.n < s->made && s->made - m.n < VX_INFLATE_CHUNK) to_memory(&m, s->win, (DWORD)(s->made - m.n));
    HeapFree(GetProcessHeap(), 0, s);
    return m.n;
}
