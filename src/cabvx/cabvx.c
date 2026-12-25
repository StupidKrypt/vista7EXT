/* cabvx - companion for cabinet.dll on Vista and 7: the Compression API of Windows 8
 * (Microsoft Learn: "Compression API", compressapi.h). The cabinet functions (FCI, FDI)
 * go on to Windows.
 *
 * Buffer mode writes the container that Windows writes, measured with data that Windows 8 and
 * 8.1 packed (tests/backport/t_cab.c):
 *      0  0A 51 E5 C0
 *      4  2 bytes: the header's size, 24
 *      6  the lowest byte of the header's CRC-32 (begun with 0, this byte as 0, not inverted)
 *      7  the algorithm
 *      8  8 bytes: size of the data
 *     16  8 bytes: size of a block (the last one has what is left)
 *     24  each block: 4 bytes, its packed size, then the packed data; when that is
 *         the block's own size, the data is there as it was
 * With COMPRESS_RAW there is one block and nothing else. */
#include "cabvx_int.h"
#if VX_OS < 602

#define RAW 0x20000000u
enum { A_NONE = 1, A_MSZIP, A_XPRESS, A_HUFF, A_LZMS };
#define IS_COMPRESSOR   0x43585656u
#define IS_DECOMPRESSOR 0x44585656u
#define HEAD 24u
#define MAGIC 0xC0E5510Au

typedef PVOID (__cdecl *alloc_t)(PVOID context, SIZE_T size);
typedef VOID (__cdecl *free_t)(PVOID context, PVOID memory);
typedef struct { alloc_t alloc; free_t free; PVOID context; } routines;
typedef struct { DWORD kind, algo; BOOL raw; ULONG block, level; routines mem; void *work; SIZE_T nwork;
                 ULONG nkept; } coder;      /* MSZIP, COMPRESS_RAW: the last block that came out, at the end of <work> */

static PVOID __cdecl heap_alloc(PVOID context, SIZE_T size) { return HeapAlloc(GetProcessHeap(), 0, size); }
static VOID __cdecl heap_free(PVOID context, PVOID memory) { HeapFree(GetProcessHeap(), 0, memory); }
static BOOL fail(DWORD err) { SetLastError(err); return FALSE; }

static SIZE_T work_size(const coder *c, BOOL pack, ULONG block)
{
    switch (c->algo) {
    case A_MSZIP: return mszip_work(pack) + (pack || !c->raw ? 0 : MSZIP_BLOCK);
    case A_XPRESS: return pack ? XPRESS_WORK : 0;
    case A_HUFF: return pack ? XPRESS_HUFF_WORK : 0;
    case A_LZMS: return lzms_work(pack, block);
    }
    return 0;
}

/* memory for blocks of this size: kept until a larger one is needed */
static BOOL room_for(coder *c, ULONG block)
{
    SIZE_T n = work_size(c, c->kind == IS_COMPRESSOR, block);
    if (n <= c->nwork) return TRUE;
    if (c->work) c->mem.free(c->mem.context, c->work);
    c->nwork = 0;
    if (!(c->work = c->mem.alloc(c->mem.context, n))) return FALSE;
    c->nwork = n;
    return TRUE;
}

static BOOL create(DWORD kind, DWORD algorithm, const routines *mem, HANDLE *out)
{
    static const routines own = { heap_alloc, heap_free, NULL };
    DWORD algo = algorithm & ~RAW;
    coder *c;
    if (!out || algo < A_NONE || algo > A_LZMS || (mem && (!mem->alloc || !mem->free))) return fail(ERROR_INVALID_PARAMETER);
    if (!mem) mem = &own;
    if (!(c = mem->alloc(mem->context, sizeof(*c)))) return fail(ERROR_NOT_ENOUGH_MEMORY);
    vx_memset(c, 0, sizeof(*c));
    c->kind = kind; c->algo = algo; c->raw = (algorithm & RAW) != 0; c->mem = *mem;
    c->block = algo == A_MSZIP ? MSZIP_BLOCK : algo == A_LZMS ? 65536 : 1u << 30;
    if (!room_for(c, algo == A_LZMS ? c->block : 0)) { mem->free(mem->context, c); return fail(ERROR_NOT_ENOUGH_MEMORY); }
    *out = c;
    return TRUE;
}
static BOOL destroy(coder *c, DWORD kind)
{
    routines mem;
    if (!c || c->kind != kind) return fail(ERROR_INVALID_HANDLE);
    mem = c->mem;
    c->kind = 0;
    if (c->work) mem.free(mem.context, c->work);
    mem.free(mem.context, c);
    return TRUE;
}
static BOOL reset(coder *c, DWORD kind)
{
    if (!c || c->kind != kind) return fail(ERROR_INVALID_HANDLE);
    c->nkept = 0;
    return TRUE;
}

/* To set or to ask, and only of a compressor: the block size (1) for LZMS, the level (2) for
 * the two Xpress kinds, 0 quick or 1 small. The rest is refused, as on Windows 8. */
static BOOL information(coder *c, DWORD kind, DWORD what, const void *in, void *out, SIZE_T size)
{
    ULONG v, *is = NULL;
    if (!c || c->kind != kind) return fail(ERROR_INVALID_HANDLE);
    if ((!in && !out) || !size) return fail(ERROR_INVALID_PARAMETER);
    if (kind == IS_COMPRESSOR && what == 1 /* COMPRESS_INFORMATION_CLASS_BLOCK_SIZE */ && c->algo == A_LZMS) is = &c->block;
    if (kind == IS_COMPRESSOR && what == 2 /* COMPRESS_INFORMATION_CLASS_LEVEL */ && (c->algo == A_XPRESS || c->algo == A_HUFF)) is = &c->level;
    if (!is) return fail(ERROR_UNSUPPORTED_TYPE);
    if (size != sizeof(v)) return fail(ERROR_BAD_LENGTH);
    if (out) { vx_memcpy(out, is, sizeof(v)); return TRUE; }
    vx_memcpy(&v, in, sizeof(v));
    if (what == 1 ? v < 65536 || v > 64u << 20 : v > 1) return fail(ERROR_INVALID_DATA);
    *is = v;
    return TRUE;
}

/* one block; <out> has room for <nout> bytes. 0 (not enough memory), XP_SMALL... as NTSTATUS */
static NTSTATUS pack_block(coder *c, BYTE *out, SIZE_T nout, const BYTE *in, ULONG nin, ULONG *got)
{
    ULONG room = nout > 0xFFFFFFFFu ? 0xFFFFFFFFu : (ULONG)nout;
    NTSTATUS st = XP_SMALL;
    if (c->algo == A_MSZIP) return mszip_pack(out, room, in, nin, got, c->work);        /* never as it was: Windows writes none and takes none */
    if (room >= nin) room = nin - 1;                    /* not smaller: then as it was */
    if (c->algo == A_XPRESS) st = xpress_pack(out, room, in, nin, got, c->level != 0, c->work);
    else if (c->algo == A_HUFF) st = xpress_huff_pack(out, room, in, nin, got, c->level != 0, c->work);
    else if (c->algo == A_LZMS) st = lzms_pack(out, room, in, nin, got, c->work);
    if (st != XP_SMALL) return st;
    if (nout < nin) return XP_SMALL;
    vx_memcpy(out, in, nin);
    *got = nin;
    return 0;
}

/* Exactly <nout> bytes have to come out. <nbefore>: so many have, right before <out>. */
static NTSTATUS unpack_block(coder *c, BYTE *out, ULONG nout, const BYTE *in, ULONG nin, ULONG nbefore)
{
    ULONG got = 0;
    BYTE *kept;
    NTSTATUS st = XP_BAD;
    if (c->algo != A_MSZIP) {
        if (nin > nout) return XP_BAD;
        if (nin == nout) { vx_memcpy(out, in, nin); return 0; }
    }
    switch (c->algo) {
    case A_MSZIP:
        if (!c->raw) { st = mszip_unpack(out, nout, in, nin, &got, c->work, out - nbefore, nbefore); break; }
        kept = (BYTE *)c->work + mszip_work(FALSE);
        st = mszip_unpack(out, nout, in, nin, &got, c->work, kept, c->nkept);
        c->nkept = !st && got == MSZIP_BLOCK ? MSZIP_BLOCK : 0;     /* only a full block goes on into the next */
        if (c->nkept) vx_memcpy(kept, out, MSZIP_BLOCK);
        break;
    case A_XPRESS: st = xpress_unpack(out, nout, in, nin, &got); break;
    case A_HUFF: st = xpress_huff_unpack(out, nout, in, nin, &got); break;
    case A_LZMS: return lzms_unpack(out, nout, in, nin, c->work);
    }
    return st ? st : got == nout ? 0 : XP_BAD;
}

static ULONG get32(const BYTE *p) { return p[0] | p[1] << 8 | p[2] << 16 | (ULONG)p[3] << 24; }
static void put32(BYTE *p, ULONG v) { p[0] = (BYTE)v; p[1] = (BYTE)(v >> 8); p[2] = (BYTE)(v >> 16); p[3] = (BYTE)(v >> 24); }

static BYTE head_sum(const BYTE *head)
{
    ULONG crc = 0, i, k;
    for (i = 0; i < HEAD; i++) for (crc ^= i == 6 ? 0 : head[i], k = 0; k < 8; k++) crc = crc >> 1 ^ (crc & 1 ? 0xEDB88320u : 0);
    return (BYTE)crc;
}

/* The size that is always enough, as Windows says it: 0 if there is no such number */
static SIZE_T enough(const coder *c, SIZE_T n)
{
    SIZE_T extra = c->algo == A_MSZIP ? 12 : 0, blocks = c->raw ? 1 : (n - 1) / c->block + 1, all;
    all = c->raw ? extra : 32 + blocks * (8 + extra);
    return n + all < n ? 0 : n + all;
}

static BOOL set_size(SIZE_T *to, SIZE_T n, DWORD err)
{
    if (to) *to = n;
    return err ? fail(err) : TRUE;
}

VX_EXPORT BOOL WINAPI vx_Compress(HANDLE handle, const VOID *data, SIZE_T ndata, PVOID buffer, SIZE_T nbuffer, SIZE_T *size)
{
    coder *c = handle;
    const BYTE *in = data;
    BYTE *out = buffer;
    SIZE_T at, left, need;
    ULONG n, got = 0;
    VX_TRACE("Compress");
    if (!c || c->kind != IS_COMPRESSOR) return fail(ERROR_INVALID_HANDLE);
    if (!ndata) return fail(ERROR_INVALID_PARAMETER);
    if (c->raw && ndata > c->block) return set_size(size, c->block, ERROR_BUFFER_OVERFLOW);
    if (!(need = enough(c, ndata))) return fail(ERROR_INVALID_PARAMETER);
    if (!nbuffer) return set_size(size, need, ERROR_INSUFFICIENT_BUFFER);
    if (!in || !out) return fail(ERROR_INVALID_PARAMETER);
    if (!room_for(c, ndata < c->block ? (ULONG)ndata : c->block)) return fail(ERROR_NOT_ENOUGH_MEMORY);
    if (c->raw) {
        if (pack_block(c, out, nbuffer, in, (ULONG)ndata, &got)) return set_size(size, need, ERROR_INSUFFICIENT_BUFFER);
        return set_size(size, got, 0);
    }
    if (nbuffer < HEAD) return set_size(size, need, ERROR_INSUFFICIENT_BUFFER);
    put32(out, MAGIC);
    put32(out + 4, HEAD | c->algo << 24);
    n = ndata < c->block ? (ULONG)ndata : c->block;
    put32(out + 8, (ULONG)ndata); put32(out + 12, (ULONG)((ULONGLONG)ndata >> 32));
    put32(out + 16, n); put32(out + 20, 0);
    out[6] = head_sum(out);
    for (at = HEAD, left = ndata; left; left -= n, in += n, at += got) {
        if (n > left) n = (ULONG)left;
        if (nbuffer - at < 4) return set_size(size, need, ERROR_INSUFFICIENT_BUFFER);
        at += 4;
        if (pack_block(c, out + at, nbuffer - at, in, n, &got)) return set_size(size, need, ERROR_INSUFFICIENT_BUFFER);
        put32(out + at - 4, got);
    }
    return set_size(size, at, 0);
}

VX_EXPORT BOOL WINAPI vx_Decompress(HANDLE handle, const VOID *data, SIZE_T ndata, PVOID buffer, SIZE_T nbuffer, SIZE_T *size)
{
    coder *c = handle;
    const BYTE *in = data;
    BYTE *out = buffer;
    ULONGLONG all, block, most;
    SIZE_T at, left;
    VX_TRACE("Decompress");
    if (!c || c->kind != IS_DECOMPRESSOR) return fail(ERROR_INVALID_HANDLE);
    if (c->raw) {
        if (!nbuffer) return fail(ERROR_INVALID_PARAMETER);
        if (nbuffer > c->block && c->algo != A_LZMS) return set_size(size, c->block, ERROR_BUFFER_OVERFLOW);
        if (!ndata) return set_size(size, nbuffer, ERROR_INSUFFICIENT_BUFFER);
        if (!in || !out) return fail(ERROR_INVALID_PARAMETER);
        if (nbuffer > 1u << 30 || ndata > 0xFFFFFFFFu || unpack_block(c, out, (ULONG)nbuffer, in, (ULONG)ndata, 0))
            return set_size(size, 0, ERROR_BAD_COMPRESSION_BUFFER);
        return set_size(size, nbuffer, 0);
    }
    if (!ndata) {       /* how much packed data there can be for so much room: blocks of one byte, and a header of any size */
        most = 65543 + (ULONGLONG)nbuffer * (c->algo == A_MSZIP ? 21 : 9);
        if (most > (SIZE_T)-1 || nbuffer > (SIZE_T)-1 / 21) most = (SIZE_T)-1;
        return set_size(size, (SIZE_T)most, ERROR_INSUFFICIENT_BUFFER);
    }
    if (!in) return fail(ERROR_INVALID_PARAMETER);
    if (ndata < HEAD + 4 || get32(in) != MAGIC || (get32(in + 4) & 0xFF00FFFF) != (HEAD | c->algo << 24) || in[6] != head_sum(in)) return fail(ERROR_BAD_COMPRESSION_BUFFER);
    all = get32(in + 8) | (ULONGLONG)get32(in + 12) << 32;
    block = get32(in + 16) | (ULONGLONG)get32(in + 20) << 32;
    if (!all || !block || block > all || block > (c->algo == A_MSZIP ? MSZIP_BLOCK : 1u << 30) || all > (SIZE_T)-1)
        return fail(ERROR_BAD_COMPRESSION_BUFFER);
    if (nbuffer < all) return set_size(size, (SIZE_T)all, ERROR_INSUFFICIENT_BUFFER);
    if (!out) return fail(ERROR_INVALID_PARAMETER);
    for (at = HEAD, left = (SIZE_T)all; left; ) {
        ULONG n = left < block ? (ULONG)left : (ULONG)block, packed;
        if (ndata - at < 4) return fail(ERROR_BAD_COMPRESSION_BUFFER);
        packed = get32(in + at);
        at += 4;
        if (packed > ndata - at || unpack_block(c, out, n, in + at, packed, out == buffer ? 0 : (ULONG)block)) return fail(ERROR_BAD_COMPRESSION_BUFFER);
        at += packed; out += n; left -= n;
    }
    return set_size(size, (SIZE_T)all, 0);
}

VX_EXPORT BOOL WINAPI vx_CreateCompressor(DWORD algorithm, const routines *mem, HANDLE *handle)
{
    VX_TRACE("CreateCompressor");
    return create(IS_COMPRESSOR, algorithm, mem, handle);
}
VX_EXPORT BOOL WINAPI vx_CreateDecompressor(DWORD algorithm, const routines *mem, HANDLE *handle)
{
    VX_TRACE("CreateDecompressor");
    return create(IS_DECOMPRESSOR, algorithm, mem, handle);
}
VX_EXPORT BOOL WINAPI vx_CloseCompressor(HANDLE handle) { return destroy(handle, IS_COMPRESSOR); }
VX_EXPORT BOOL WINAPI vx_CloseDecompressor(HANDLE handle) { return destroy(handle, IS_DECOMPRESSOR); }
VX_EXPORT BOOL WINAPI vx_ResetCompressor(HANDLE handle) { return reset(handle, IS_COMPRESSOR); }
VX_EXPORT BOOL WINAPI vx_ResetDecompressor(HANDLE handle) { return reset(handle, IS_DECOMPRESSOR); }
VX_EXPORT BOOL WINAPI vx_SetCompressorInformation(HANDLE handle, DWORD what, const VOID *info, SIZE_T size) { return information(handle, IS_COMPRESSOR, what, info, NULL, size); }
VX_EXPORT BOOL WINAPI vx_SetDecompressorInformation(HANDLE handle, DWORD what, const VOID *info, SIZE_T size) { return information(handle, IS_DECOMPRESSOR, what, info, NULL, size); }
VX_EXPORT BOOL WINAPI vx_QueryCompressorInformation(HANDLE handle, DWORD what, PVOID info, SIZE_T size) { return information(handle, IS_COMPRESSOR, what, NULL, info, size); }
VX_EXPORT BOOL WINAPI vx_QueryDecompressorInformation(HANDLE handle, DWORD what, PVOID info, SIZE_T size) { return information(handle, IS_DECOMPRESSOR, what, NULL, info, size); }
#endif
