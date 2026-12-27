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

/* ---- unpacking (../common/inflate.c) ------------------------------------------------ */
static BOOL from_zip(void *z, ULONGLONG at, void *d, DWORD n) { return read_at(z, at, d, n); }

/* stored as it is */
static int copy_out(const zip *z, ULONGLONG at, ULONGLONG left, zip_out out, void *ctx)
{
    BYTE *b = HeapAlloc(GetProcessHeap(), 0, ZIP_CHUNK);
    int r = b ? ZIP_OK : ZIP_DAMAGED;
    DWORD n;
    for (; left && r == ZIP_OK; at += n, left -= n) {
        n = left > ZIP_CHUNK ? ZIP_CHUNK : (DWORD)left;
        if (!read_at(z, at, b, n)) r = ZIP_DAMAGED;
        else if (!out(ctx, b, n)) r = ZIP_STOPPED;
    }
    if (b) HeapFree(GetProcessHeap(), 0, b);
    return r;
}

int zip_read(const zip *z, DWORD i, zip_out out, void *ctx)
{
    const zip_entry *e = &z->e[i];
    ULONGLONG at;
    if (!zip_place(z, i, &at)) return ZIP_DAMAGED;
    if (!e->method) return copy_out(z, at, e->packed, out, ctx);
    return vx_inflate(from_zip, (void *)z, at, e->packed, e->size, out, ctx);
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
