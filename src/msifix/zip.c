/* zip.c - reading Windows 10's packages, which are zip files (APPNOTE.TXT, with its 64-bit form; RFC 1951). Everything
 * in the file is checked before it is used: it comes from anywhere, and is read with administrator rights. */
#include "msix.h"

#define DIRECTORY_MAX (128u << 20)

static WORD  u2(const BYTE *p) { return (WORD)(p[0] | p[1] << 8); }
static DWORD u4(const BYTE *p) { return u2(p) | (DWORD)u2(p + 2) << 16; }
static ULONGLONG u8(const BYTE *p) { return u4(p) | (ULONGLONG)u4(p + 4) << 32; }

static BOOL read_at(const zip *z, ULONGLONG at, void *d, DWORD n)
{
    LARGE_INTEGER o;
    DWORD got;
    if (at > z->size || n > z->size - at) return FALSE;
    o.QuadPart = (LONGLONG)(z->base + at);
    return SetFilePointerEx(z->file, o, NULL, FILE_BEGIN) && ReadFile(z->file, d, n, &got, NULL) && got == n;
}

static int hex(BYTE c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }

/* names are UTF-8, and what a web address does not take is written %20 (Microsoft Learn, "App package file names") */
static DWORD plain_name(BYTE *s, DWORD n)
{
    DWORD i, o = 0;
    for (i = 0; i < n; i++) {
        if (s[i] == '%' && i + 2 < n && hex(s[i + 1]) >= 0 && hex(s[i + 2]) >= 0) {
            s[o++] = (BYTE)(hex(s[i + 1]) << 4 | hex(s[i + 2]));
            i += 2;
        } else s[o++] = s[i];
    }
    return o;
}

BOOL zip_open(zip *z, HANDLE file, ULONGLONG base, ULONGLONG size)
{
    BYTE *b = NULL, *p, *end, x[56];
    ULONGLONG dir, cb, n, at;
    DWORD tail, i, k, len, more, note;
    SIZE_T used = 0, room;
    HANDLE heap = GetProcessHeap();
    vx_memset(z, 0, sizeof(*z));
    z->file = file; z->base = base; z->size = size;
    if (size < 22) return FALSE;
    /* the end record is the last thing in the file, but for a note of at most 64 KB */
    tail = size > 65557 ? 65557 : (DWORD)size;
    if (!(b = HeapAlloc(heap, 0, tail)) || !read_at(z, size - tail, b, tail)) goto bad;
    for (i = tail - 22; u4(b + i) != 0x06054B50; i--) if (!i) goto bad;
    n = u2(b + i + 10); cb = u4(b + i + 12); dir = u4(b + i + 16);
    at = size - tail + i;
    if (n == 0xFFFF || cb == 0xFFFFFFFF || dir == 0xFFFFFFFF) {
        if (at < 20 || !read_at(z, at - 20, x, 20) || u4(x) != 0x07064B50 || !read_at(z, u8(x + 8), x, 56) || u4(x) != 0x06064B50) goto bad;
        n = u8(x + 32); cb = u8(x + 40); dir = u8(x + 48);
    }
    HeapFree(heap, 0, b);
    b = NULL;
    if (cb > DIRECTORY_MAX || n > cb / 46 || dir > size || cb > size - dir) goto bad;
    room = (SIZE_T)cb + (SIZE_T)n + 1;
    if (!(b = HeapAlloc(heap, 0, (SIZE_T)cb + 1)) || !read_at(z, dir, b, (DWORD)cb) ||
        !(z->e = HeapAlloc(heap, HEAP_ZERO_MEMORY, ((SIZE_T)n + 1) * sizeof(*z->e))) || !(z->names = HeapAlloc(heap, 0, room * sizeof(WCHAR)))) goto bad;
    for (p = b, end = b + cb; z->n < n; z->n++) {
        zip_entry *e = &z->e[z->n];
        int w;
        if (end - p < 46 || u4(p) != 0x02014B50) goto bad;
        len = u2(p + 28); more = u2(p + 30); note = u2(p + 32);
        if ((SIZE_T)(end - p) < (SIZE_T)46 + len + more + note) goto bad;
        e->method = u2(p + 10);
        e->packed = u4(p + 20); e->size = u4(p + 24); e->at = u4(p + 42);
        for (i = 0; i + 4 <= more; i += 4 + k) {
            const BYTE *f = p + 46 + len + i;
            DWORD o = 4;
            if ((k = u2(f + 2)) > more - i - 4) goto bad;
            if (u2(f) != 1) continue;
            if (e->size == 0xFFFFFFFF)   { if (o + 8 > k + 4) goto bad; e->size = u8(f + o); o += 8; }
            if (e->packed == 0xFFFFFFFF) { if (o + 8 > k + 4) goto bad; e->packed = u8(f + o); o += 8; }
            if (e->at == 0xFFFFFFFF)     { if (o + 8 > k + 4) goto bad; e->at = u8(f + o); }
        }
        if (u2(p + 8) & 1) goto bad;                                /* encrypted */
        if ((e->method && e->method != 8) || (!e->method && e->packed != e->size)) goto bad;
        i = plain_name(p + 46, len);
        e->name = used;
        w = i ? MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (char *)p + 46, (int)i, z->names + used, (int)i) : 0;
        if (w <= 0) goto bad;
        for (k = 0; k < (DWORD)w; k++) {
            if (!z->names[used + k]) goto bad;
            if (z->names[used + k] == '/') z->names[used + k] = '\\';
        }
        z->names[used + w] = 0;
        used += (SIZE_T)w + 1;
        p += 46 + len + more + note;
    }
    HeapFree(heap, 0, b);
    return TRUE;
bad:
    if (b) HeapFree(heap, 0, b);
    return FALSE;
}

const WCHAR *zip_name(const zip *z, DWORD i) { return z->names + z->e[i].name; }

int zip_find(const zip *z, const WCHAR *name)
{
    DWORD i;
    int found = -1;
    for (i = 0; i < z->n; i++)
        if (!vx_wcsicmp(zip_name(z, i), name)) { if (found >= 0) return -1; found = (int)i; }
    return found;
}

BOOL zip_place(const zip *z, DWORD i, ULONGLONG *at)
{
    BYTE h[30];
    if (!read_at(z, z->e[i].at, h, 30) || u4(h) != 0x04034B50) return FALSE;
    *at = z->e[i].at + 30 + u2(h + 26) + u2(h + 28);
    return *at <= z->size && z->e[i].packed <= z->size - *at;
}

/* ---- unpacking (Deflate) ----------------------------------------------------------- */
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
    const zip *z;
    ULONGLONG at, left, made, size;     /* in the file; made: bytes unpacked so far, of size */
    DWORD in_n, in_at, bits, have, spare;   /* spare: bits made up after the end */
    zip_out out;
    void *ctx;
    BOOL stopped;
    codes lit, dist;
    BYTE len[NLIT + NDIST], in[65536], win[ZIP_CHUNK];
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
            if (s->in_n && !read_at(s->z, s->at, s->in, s->in_n)) { s->in_n = 0; s->left = 0; }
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
    s->win[s->made++ % ZIP_CHUNK] = b;
    if (!(s->made % ZIP_CHUNK) && !s->out(s->ctx, s->win, ZIP_CHUNK)) { s->stopped = TRUE; return FALSE; }
    return TRUE;
}

/* what was there <back> bytes ago, once more */
static BOOL again(inflater *s, DWORD back, DWORD len)
{
    if (len > s->size - s->made) return FALSE;
    while (len) {
        DWORD to = (DWORD)(s->made % ZIP_CHUNK), from = (to - back) & (ZIP_CHUNK - 1), n = len, i;
        if (n > ZIP_CHUNK - to) n = ZIP_CHUNK - to;
        if (n > ZIP_CHUNK - from) n = ZIP_CHUNK - from;
        if (n <= back) vx_memcpy(s->win + to, s->win + from, n);
        else for (i = 0; i < n; i++) s->win[to + i] = s->win[from + i];     /* it runs into itself: a pattern */
        s->made += n; len -= n;
        if (to + n == ZIP_CHUNK && !s->out(s->ctx, s->win, ZIP_CHUNK)) { s->stopped = TRUE; return FALSE; }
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

int zip_read(const zip *z, DWORD i, zip_out out, void *ctx)
{
    const zip_entry *e = &z->e[i];
    inflater *s;
    ULONGLONG at;
    DWORD n;
    int r = ZIP_DAMAGED;
    if (!zip_place(z, i, &at) || !(s = HeapAlloc(GetProcessHeap(), 0, sizeof(*s)))) return ZIP_DAMAGED;
    s->z = z; s->at = at; s->left = e->packed; s->made = 0; s->size = e->size;
    s->in_n = s->in_at = s->bits = s->have = s->spare = 0;
    s->out = out; s->ctx = ctx; s->stopped = FALSE;
    if (!e->method) {
        for (r = ZIP_OK; s->left && r == ZIP_OK; s->at += n, s->left -= n) {
            n = s->left > ZIP_CHUNK ? ZIP_CHUNK : (DWORD)s->left;
            if (!read_at(z, s->at, s->win, n)) r = ZIP_DAMAGED;
            else if (!out(ctx, s->win, n)) r = ZIP_STOPPED;
        }
    } else if (inflate(s)) {
        n = (DWORD)(s->made % ZIP_CHUNK);
        r = !n || out(ctx, s->win, n) ? ZIP_OK : ZIP_STOPPED;
    } else if (s->stopped) r = ZIP_STOPPED;
    HeapFree(GetProcessHeap(), 0, s);
    return r;
}

typedef struct { BYTE *d; DWORD n; } memory;
static BOOL to_memory(void *ctx, const BYTE *d, DWORD n)
{
    memory *m = ctx;
    vx_memcpy(m->d + m->n, d, n);           /* (zip_read never gives more than the entry's size) */
    m->n += n;
    return TRUE;
}

BYTE *zip_load(const zip *z, const WCHAR *name, DWORD max, DWORD *n)
{
    memory m = { NULL, 0 };
    int i = zip_find(z, name);
    if (i < 0 || z->e[i].size > max || !(m.d = HeapAlloc(GetProcessHeap(), 0, (SIZE_T)z->e[i].size + 1))) return NULL;
    if (zip_read(z, (DWORD)i, to_memory, &m) != ZIP_OK) { HeapFree(GetProcessHeap(), 0, m.d); return NULL; }
    *n = m.n;
    return m.d;
}
