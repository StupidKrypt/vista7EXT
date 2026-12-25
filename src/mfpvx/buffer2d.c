/* mfpvx - two-dimensional media buffers and the names of formats, which Windows 8 added to
 * mfplat.dll: MFCreate2DMediaBuffer, MFCreateMediaBufferFromMediaType,
 * MFCreateWICBitmapBuffer, MFMapDX9FormatToDXGIFormat, MFMapDXGIFormatToDX9Format.
 *
 * After Wine 11.23, dlls/mfplat/buffer.c and mediatype.c (https://gitlab.winehq.org/wine/wine,
 * tag wine-11.23, commit 6a4bd25bb98dd0a840bef4a5ee8e8f4e07f3a987):
 *
 * Copyright 2018 Alistair Leslie-Hughes
 * Copyright 2017 Alistair Leslie-Hughes (mediatype.c)
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301, USA
 *
 * Changed for VistaExt, 2026-12-24: only buffers in the computer's memory and WIC bitmaps
 * (Direct3D's are Windows' own or mfpvx.c's); a table of formats by their number instead of
 * GUIDs; sizes that do not fit 32 bits are refused; copying between two such buffers
 * (Copy2DTo); buffers of the C library's malloc on the process heap; no debug messages.
 * MFCreateWICBitmapBuffer is not Wine's. */
#include "../common/vx.h"
#if VX_OS < 602
#include <objbase.h>
#include <d3d9types.h>
#include <dxgiformat.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mferror.h>
#include <wincodec.h>

#define CC(a, b, c, d) ((DWORD)(BYTE)(a) | (DWORD)(BYTE)(b) << 8 | (DWORD)(BYTE)(c) << 16 | (DWORD)(BYTE)(d) << 24)

static const GUID iid_unknown = { 0x00000000, 0, 0, { 0xc0, 0, 0, 0, 0, 0, 0, 0x46 } };
static const GUID iid_buffer = { 0x045fa593, 0x8799, 0x42b8, { 0xbc, 0x8d, 0x89, 0x68, 0xc6, 0x45, 0x35, 0x07 } };
static const GUID iid_2d = { 0x7dc9d5f9, 0x9ed9, 0x44ec, { 0x9b, 0xbf, 0x06, 0x00, 0xbb, 0x58, 0x9f, 0xbb } };
static const GUID iid_2d2 = { 0x33ae5ea6, 0x4316, 0x436f, { 0x8d, 0xdd, 0xd7, 0x3d, 0x22, 0xf8, 0x29, 0xec } };
static const GUID iid_service = { 0xfa993888, 0x4383, 0x415a, { 0xa9, 0x30, 0xdd, 0x47, 0x2a, 0x8c, 0xf6, 0xf7 } };

typedef struct {
    IMFMediaBufferVtbl *lpVtbl;
    IMF2DBuffer2Vtbl *lp2d;
    IMFGetServiceVtbl *lpService;
    LONG refs;
    CRITICAL_SECTION cs;
    BYTE *mem, *data;                               /* the allocation, and in it the image, aligned */
    DWORD max, current;
    /* the image: rows of "width" bytes, "pitch" apart in memory and packed in a linear copy */
    DWORD format, width, height, pitch, plane;
    BOOL bottom_up, plain;                          /* plain: one row of bytes, no image */
    BYTE *linear;
    DWORD locks;
    IWICBitmap *wic;                                /* the image is this bitmap's memory, while it is locked */
    IWICBitmapLock *held;
} buffer;
#define B1(p) ((buffer *)(p))
#define B2(p) CONTAINING_RECORD(p, buffer, lp2d)
#define BS(p) CONTAINING_RECORD(p, buffer, lpService)

/* ---- formats ----------------------------------------------------------------- */
static const struct { DWORD id; BYTE bpp, align, yuv; } formats[] = {
    { D3DFMT_X1R5G5B5, 16, 3, 0 }, { D3DFMT_R5G6B5, 16, 3, 0 }, { D3DFMT_R8G8B8, 24, 3, 0 }, { D3DFMT_A8R8G8B8, 32, 3, 0 }, { D3DFMT_X8R8G8B8, 32, 3, 0 },
    { D3DFMT_A8B8G8R8, 32, 3, 0 }, { D3DFMT_A2R10G10B10, 32, 3, 0 }, { D3DFMT_A2B10G10R10, 32, 3, 0 }, { D3DFMT_P8, 8, 3, 0 }, { D3DFMT_L8, 8, 3, 0 },
    { D3DFMT_D16, 16, 3, 0 }, { D3DFMT_L16, 16, 3, 0 }, { D3DFMT_A16B16G16R16F, 64, 3, 0 },
    { CC('A','Y','U','V'), 32, 3, 1 }, { CC('I','M','C','1'), 16, 3, 1 }, { CC('I','M','C','3'), 16, 3, 1 },
    { CC('I','M','C','2'), 12, 0, 1 }, { CC('I','M','C','4'), 12, 0, 1 }, { CC('I','4','2','0'), 12, 0, 1 }, { CC('I','Y','U','V'), 12, 0, 1 },
    { CC('N','V','1','1'), 12, 0, 1 }, { CC('N','V','1','2'), 12, 0, 1 }, { CC('Y','V','1','2'), 12, 0, 1 }, { CC('P','0','1','0'), 24, 0, 1 },
    { CC('U','Y','V','Y'), 16, 0, 1 }, { CC('Y','U','Y','2'), 16, 0, 1 }, { CC('Y','V','Y','U'), 16, 0, 1 },
};

static ULONGLONG row_bytes(DWORD format, DWORD width, BOOL *yuv)        /* 0: not a format of this kind */
{
    unsigned i;
    for (i = 0; i < sizeof(formats) / sizeof(*formats); i++) {
        if (formats[i].id != format) continue;
        *yuv = formats[i].yuv;
        if (format == CC('P','0','1','0')) return (ULONGLONG)width * 2;
        return ((ULONGLONG)width * (formats[i].bpp / 8) + formats[i].align) & ~(ULONGLONG)formats[i].align;
    }
    return 0;
}

static void rows(BYTE *to, DWORD to_pitch, const BYTE *from, DWORD from_pitch, DWORD width, DWORD lines)
{
    for (; lines--; to += to_pitch, from += from_pitch) vx_memcpy(to, from, width);
}

/* a whole image with its colour planes */
static void copy_image(const buffer *b, BYTE *to, DWORD to_pitch, const BYTE *from, DWORD from_pitch)
{
    DWORD w = b->width, h = b->height;
    rows(to, to_pitch, from, from_pitch, w, h);
    to += (SIZE_T)to_pitch * h;
    from += (SIZE_T)from_pitch * h;
    switch (b->format) {
        case CC('I','M','C','1'): case CC('I','M','C','3'):
            rows(to, to_pitch, from, from_pitch, w / 2, h);
            break;
        case CC('I','M','C','2'): case CC('I','M','C','4'): case CC('N','V','1','1'):
        case CC('Y','V','1','2'): case CC('I','4','2','0'): case CC('I','Y','U','V'):
            rows(to, to_pitch / 2, from, from_pitch / 2, w / 2, h);
            break;
        case CC('N','V','1','2'): case CC('P','0','1','0'):
            rows(to, to_pitch, from, from_pitch, w, h / 2);
            break;
    }
}

/* ---- IMFMediaBuffer ----------------------------------------------------------- */
static HRESULT WINAPI b_qi(IMFMediaBuffer *me, REFIID iid, void **out)
{
    buffer *b = B1(me);
    if (!out) return E_POINTER;
    if (IsEqualGUID(iid, &iid_unknown) || IsEqualGUID(iid, &iid_buffer)) *out = b;
    else if (!b->plain && (IsEqualGUID(iid, &iid_2d) || IsEqualGUID(iid, &iid_2d2))) *out = &b->lp2d;
    else if (!b->plain && IsEqualGUID(iid, &iid_service)) *out = &b->lpService;
    else { *out = NULL; return E_NOINTERFACE; }
    InterlockedIncrement(&b->refs);
    return S_OK;
}
static ULONG WINAPI b_addref(IMFMediaBuffer *me) { return InterlockedIncrement(&B1(me)->refs); }
static ULONG WINAPI b_release(IMFMediaBuffer *me)
{
    buffer *b = B1(me);
    LONG n = InterlockedDecrement(&b->refs);
    if (n) return n;
    if (b->held) b->held->lpVtbl->Release(b->held);
    if (b->wic) b->wic->lpVtbl->Release(b->wic);
    if (b->linear) HeapFree(GetProcessHeap(), 0, b->linear);
    if (b->mem) HeapFree(GetProcessHeap(), 0, b->mem);
    DeleteCriticalSection(&b->cs);
    HeapFree(GetProcessHeap(), 0, b);
    return 0;
}

/* a WIC bitmap gives its memory only while it is locked: with the first lock here and until the last */
static HRESULT hold(buffer *b)
{
    UINT stride = 0, size = 0;
    HRESULT hr;
    if (!b->wic || b->held) return S_OK;
    if (FAILED(hr = b->wic->lpVtbl->Lock(b->wic, NULL, WICBitmapLockRead | WICBitmapLockWrite, &b->held))) { b->held = NULL; return hr; }
    if (FAILED(hr = b->held->lpVtbl->GetStride(b->held, &stride)) || FAILED(hr = b->held->lpVtbl->GetDataPointer(b->held, &size, &b->data))) {
        b->held->lpVtbl->Release(b->held);
        b->held = NULL;
        return hr;
    }
    b->pitch = stride;
    b->max = size;
    return S_OK;
}
static void let_go(buffer *b) { if (b->held) { b->held->lpVtbl->Release(b->held); b->held = NULL; b->data = NULL; } }

static HRESULT WINAPI b_lock(IMFMediaBuffer *me, BYTE **data, DWORD *max, DWORD *current)
{
    buffer *b = B1(me);
    HRESULT hr = S_OK;
    if (!data) return b->plain ? E_INVALIDARG : E_POINTER;
    if (b->plain) {
        *data = b->data;
        if (max) *max = b->max;
        if (current) *current = b->current;
        return S_OK;
    }
    /* a linear copy of the image, which goes back with the last Unlock */
    EnterCriticalSection(&b->cs);
    if (!b->linear) {
        if (b->locks) hr = MF_E_INVALIDREQUEST;
        else if (!(b->linear = HeapAlloc(GetProcessHeap(), 0, b->plane))) hr = E_OUTOFMEMORY;
        else if (FAILED(hr = hold(b))) { HeapFree(GetProcessHeap(), 0, b->linear); b->linear = NULL; }
        else copy_image(b, b->linear, b->width, b->data, b->pitch);
    }
    if (SUCCEEDED(hr)) {
        b->locks++;
        *data = b->linear;
        if (max) *max = b->plane;
        if (current) *current = b->plane;
    }
    LeaveCriticalSection(&b->cs);
    return hr;
}

static HRESULT WINAPI b_unlock(IMFMediaBuffer *me)
{
    buffer *b = B1(me);
    if (b->plain) return S_OK;
    EnterCriticalSection(&b->cs);
    if (b->linear && !--b->locks) {
        copy_image(b, b->data, b->pitch, b->linear, b->width);
        HeapFree(GetProcessHeap(), 0, b->linear);
        b->linear = NULL;
        let_go(b);
    }
    LeaveCriticalSection(&b->cs);
    return S_OK;
}

static HRESULT WINAPI b_getcur(IMFMediaBuffer *me, DWORD *n) { if (!n) return E_INVALIDARG; *n = B1(me)->current; return S_OK; }
static HRESULT WINAPI b_setcur(IMFMediaBuffer *me, DWORD n) { if (n > B1(me)->max) return E_INVALIDARG; B1(me)->current = n; return S_OK; }
static HRESULT WINAPI b_getmax(IMFMediaBuffer *me, DWORD *n) { if (!n) return E_INVALIDARG; *n = B1(me)->max; return S_OK; }
static IMFMediaBufferVtbl b_vtbl = { b_qi, b_addref, b_release, b_lock, b_unlock, b_getcur, b_setcur, b_getmax };

/* ---- IMF2DBuffer2 -------------------------------------------------------------- */
static HRESULT WINAPI d_qi(IMF2DBuffer2 *me, REFIID iid, void **out) { return b_qi((IMFMediaBuffer *)B2(me), iid, out); }
static ULONG WINAPI d_addref(IMF2DBuffer2 *me) { return b_addref((IMFMediaBuffer *)B2(me)); }
static ULONG WINAPI d_release(IMF2DBuffer2 *me) { return b_release((IMFMediaBuffer *)B2(me)); }

static void first_row(const buffer *b, BYTE **row, LONG *pitch)
{
    *row = b->bottom_up ? b->data + (SIZE_T)b->pitch * (b->height - 1) : b->data;
    *pitch = b->bottom_up ? -(LONG)b->pitch : (LONG)b->pitch;
}

static HRESULT WINAPI d_locksize(IMF2DBuffer2 *me, MF2DBuffer_LockFlags flags, BYTE **row, LONG *pitch, BYTE **start, DWORD *len)
{
    buffer *b = B2(me);
    HRESULT hr;
    if (!row || !pitch || !start || !len) return E_POINTER;
    EnterCriticalSection(&b->cs);
    if (b->linear) hr = MF_E_UNEXPECTED;
    else if (SUCCEEDED(hr = hold(b))) {
        b->locks++;
        first_row(b, row, pitch);
        *start = b->data;
        *len = b->max;
    }
    LeaveCriticalSection(&b->cs);
    return hr;
}
static HRESULT WINAPI d_lock(IMF2DBuffer2 *me, BYTE **row, LONG *pitch)
{
    BYTE *start;
    DWORD len;
    return d_locksize(me, MF2DBuffer_LockFlags_ReadWrite, row, pitch, &start, &len);
}
static HRESULT WINAPI d_unlock(IMF2DBuffer2 *me)
{
    buffer *b = B2(me);
    HRESULT hr = S_OK;
    EnterCriticalSection(&b->cs);
    if (!b->linear) {
        if (!b->locks) hr = HRESULT_FROM_WIN32(ERROR_WAS_UNLOCKED);
        else if (!--b->locks) let_go(b);
    }
    LeaveCriticalSection(&b->cs);
    return hr;
}
static HRESULT WINAPI d_scan0(IMF2DBuffer2 *me, BYTE **row, LONG *pitch)
{
    buffer *b = B2(me);
    HRESULT hr = S_OK;
    if (!row || !pitch) return E_POINTER;
    EnterCriticalSection(&b->cs);
    if (b->linear || !b->locks) hr = HRESULT_FROM_WIN32(ERROR_WAS_UNLOCKED);
    else first_row(b, row, pitch);
    LeaveCriticalSection(&b->cs);
    return hr;
}
static HRESULT WINAPI d_contiguous(IMF2DBuffer2 *me, BOOL *is) { if (!is) return E_POINTER; *is = FALSE; return S_OK; }
static HRESULT WINAPI d_length(IMF2DBuffer2 *me, DWORD *n) { if (!n) return E_POINTER; *n = B2(me)->plane; return S_OK; }

static HRESULT copy_linear(buffer *b, BYTE *linear, DWORD n, BOOL out)
{
    BYTE *row, *start;
    LONG pitch;
    DWORD len;
    HRESULT hr;
    if (!linear) return E_POINTER;
    if (n < b->plane) return E_INVALIDARG;
    if (FAILED(hr = d_locksize((IMF2DBuffer2 *)&b->lp2d, out ? MF2DBuffer_LockFlags_Read : MF2DBuffer_LockFlags_Write, &row, &pitch, &start, &len))) return hr;
    if (out) copy_image(b, linear, b->width, b->data, b->pitch);
    else copy_image(b, b->data, b->pitch, linear, b->width);
    return d_unlock((IMF2DBuffer2 *)&b->lp2d);
}
static HRESULT WINAPI d_copyto(IMF2DBuffer2 *me, BYTE *to, DWORD n) { return copy_linear(B2(me), to, n, TRUE); }
static HRESULT WINAPI d_copyfrom(IMF2DBuffer2 *me, const BYTE *from, DWORD n) { return copy_linear(B2(me), (BYTE *)from, n, FALSE); }

/* "The destination buffer must be the same size and format as the source" */
static HRESULT WINAPI d_copy2d(IMF2DBuffer2 *me, IMF2DBuffer2 *to)
{
    buffer *b = B2(me);
    BYTE *t;
    DWORD n = 0;
    HRESULT hr;
    if (!to) return E_POINTER;
    if (FAILED(hr = to->lpVtbl->GetContiguousLength(to, &n))) return hr;
    if (n != b->plane) return E_INVALIDARG;
    if (!(t = HeapAlloc(GetProcessHeap(), 0, n))) return E_OUTOFMEMORY;
    if (SUCCEEDED(hr = copy_linear(b, t, n, TRUE))) hr = to->lpVtbl->ContiguousCopyFrom(to, t, n);
    HeapFree(GetProcessHeap(), 0, t);
    return hr;
}
static IMF2DBuffer2Vtbl d_vtbl = { d_qi, d_addref, d_release, d_lock, d_unlock, d_scan0, d_contiguous, d_length, d_copyto, d_copyfrom, d_locksize, d_copy2d };

static HRESULT WINAPI s_qi(IMFGetService *me, REFIID iid, void **out) { return b_qi((IMFMediaBuffer *)BS(me), iid, out); }
static ULONG WINAPI s_addref(IMFGetService *me) { return b_addref((IMFMediaBuffer *)BS(me)); }
static ULONG WINAPI s_release(IMFGetService *me) { return b_release((IMFMediaBuffer *)BS(me)); }
static HRESULT WINAPI s_get(IMFGetService *me, REFGUID service, REFIID iid, void **out)
{
    static const GUID mr_buffer = { 0xa562248c, 0x9ac6, 0x4ffc, { 0x9f, 0xba, 0x3a, 0xf8, 0xf8, 0xad, 0x1a, 0x4d } };      /* MR_BUFFER_SERVICE */
    buffer *b = BS(me);
    if (!out) return E_POINTER;
    *out = NULL;
    if (b->wic && IsEqualGUID(service, &mr_buffer)) return b->wic->lpVtbl->QueryInterface(b->wic, iid, out);
    return E_NOTIMPL;
}
static IMFGetServiceVtbl s_vtbl = { s_qi, s_addref, s_release, s_get };

/* ---- making them ---------------------------------------------------------------- */
static HRESULT make(ULONGLONG size, DWORD align, buffer **out)      /* align: a power of 2 less 1, as MF_16_BYTE_ALIGNMENT */
{
    buffer *b;
    if (align < MF_16_BYTE_ALIGNMENT) align = MF_16_BYTE_ALIGNMENT;
    align |= align >> 1; align |= align >> 2; align |= align >> 4; align |= align >> 8; align |= align >> 16;
    if (size > 0x7FFFFFFF || align > 0xFFFFF) return E_INVALIDARG;
    if (!(b = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*b)))) return E_OUTOFMEMORY;
    if (!(b->mem = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, (SIZE_T)size + align))) { HeapFree(GetProcessHeap(), 0, b); return E_OUTOFMEMORY; }
    b->data = (BYTE *)(((ULONG_PTR)b->mem + align) & ~(ULONG_PTR)align);
    b->lpVtbl = &b_vtbl;
    b->lp2d = &d_vtbl;
    b->lpService = &s_vtbl;
    b->refs = 1;
    b->max = (DWORD)size;
    InitializeCriticalSection(&b->cs);
    *out = b;
    return S_OK;
}

static HRESULT make_plain(ULONGLONG size, DWORD align, IMFMediaBuffer **out)
{
    buffer *b;
    HRESULT hr = make(size, align, &b);
    if (FAILED(hr)) return hr;
    b->plain = TRUE;
    *out = (IMFMediaBuffer *)b;
    return S_OK;
}

static HRESULT make_2d(DWORD width, DWORD height, DWORD format, BOOL bottom_up, IMFMediaBuffer **out)
{
    BOOL yuv = FALSE;
    ULONGLONG w = row_bytes(format, width, &yuv), pitch, plane, max;
    DWORD align = MF_64_BYTE_ALIGNMENT;
    buffer *b;
    HRESULT hr;
    if (!w || (yuv && bottom_up)) return MF_E_INVALIDMEDIATYPE;
    if (w > 0x3FFFFFFF || !height || height > 0x1000000) return w > 0x3FFFFFFF || height ? E_INVALIDARG : MF_E_INVALIDMEDIATYPE;
    switch (format) {
        case CC('I','M','C','1'): case CC('I','M','C','2'): case CC('I','M','C','3'): case CC('I','M','C','4'):
        case CC('Y','V','1','2'): case CC('N','V','1','1'): case CC('I','4','2','0'): case CC('I','Y','U','V'):
            align = MF_128_BYTE_ALIGNMENT;
    }
    pitch = (w + align) & ~(ULONGLONG)align;
    plane = w * height;
    max = pitch * height;
    switch (format) {
        case CC('I','M','C','1'): case CC('I','M','C','3'):
            plane *= 2; max *= 2;
            break;
        case CC('I','M','C','2'): case CC('I','M','C','4'): case CC('N','V','1','1'):
        case CC('Y','V','1','2'): case CC('I','4','2','0'): case CC('I','Y','U','V'):
            plane = w * 3 / 2 * height; max = max * 3 / 2;
            break;
        case CC('N','V','1','2'): case CC('P','0','1','0'):
            plane = plane * 3 / 2; max = max * 3 / 2;
            break;
    }
    if (plane > 0x7FFFFFFF) return E_INVALIDARG;
    if (FAILED(hr = make(max, align, &b))) return hr;
    b->format = format;
    b->width = (DWORD)w;
    b->height = height;
    b->pitch = (DWORD)pitch;
    b->plane = (DWORD)plane;
    b->bottom_up = !!bottom_up;
    *out = (IMFMediaBuffer *)b;
    return S_OK;
}

VX_EXPORT HRESULT WINAPI vx_MFCreate2DMediaBuffer(DWORD width, DWORD height, DWORD format, BOOL bottom_up, IMFMediaBuffer **out)
{
    VX_TRACE("MFCreate2DMediaBuffer");
    if (!out) return E_POINTER;
    *out = NULL;
    return make_2d(width, height, format, bottom_up, out);
}

VX_EXPORT HRESULT WINAPI vx_MFCreateWICBitmapBuffer(REFIID iid, IUnknown *surface, IMFMediaBuffer **out)
{
    static const GUID iid_bitmap = { 0x00000121, 0xa8f2, 0x4877, { 0xba, 0x0a, 0xfd, 0x2b, 0x66, 0x45, 0xfb, 0x94 } };     /* IWICBitmap */
    IWICBitmap *w;
    buffer *b;
    HRESULT hr;
    VX_TRACE("MFCreateWICBitmapBuffer");
    if (!out) return E_POINTER;
    *out = NULL;
    if (!iid || !surface || !IsEqualGUID(iid, &iid_bitmap)) return E_INVALIDARG;
    if (FAILED(hr = surface->lpVtbl->QueryInterface(surface, &iid_bitmap, (void **)&w))) return hr;
    if (FAILED(hr = make(1, 0, &b))) { w->lpVtbl->Release(w); return hr; }
    b->wic = w;
    if (SUCCEEDED(hr = hold(b)) && SUCCEEDED(hr = b->held->lpVtbl->GetSize(b->held, (UINT *)&b->width, (UINT *)&b->height))) {
        b->width = b->pitch;                        /* bytes in a row: WIC's formats have no colour planes */
        b->plane = b->pitch * b->height;
        if (b->max < b->plane) b->plane = b->max;
    }
    if (b->height && b->plane < (ULONGLONG)b->pitch * b->height) {      /* the last row may end at its last pixel */
        b->width = b->plane - b->pitch * (b->height - 1);
        b->plane = b->width * b->height;
    }
    let_go(b);
    if (FAILED(hr)) { b_release((IMFMediaBuffer *)b); return hr; }
    *out = (IMFMediaBuffer *)b;
    return S_OK;
}

static ULONGLONG whole(DWORD n, DWORD of) { return (ULONGLONG)(n / of + 1) * of; }        /* the next larger one */

/* (32-bit code has no 64-bit division here) */
static ULONGLONG divide(ULONGLONG n, DWORD by, DWORD *rest)
{
    ULONGLONG q = 0, r = 0;
    int i;
    for (i = 63; i >= 0; i--) {
        r = r << 1 | (n >> i & 1);
        if (r >= by) { r -= by; q |= 1ULL << i; }
    }
    if (rest) *rest = (DWORD)r;
    return q;
}

VX_EXPORT HRESULT WINAPI vx_MFCreateMediaBufferFromMediaType(IMFMediaType *type, LONGLONG duration, DWORD min, DWORD align, IMFMediaBuffer **out)
{
    static const GUID audio = { 0x73647561, 0, 0x10, { 0x80, 0, 0, 0xaa, 0, 0x38, 0x9b, 0x71 } },
                      video = { 0x73646976, 0, 0x10, { 0x80, 0, 0, 0xaa, 0, 0x38, 0x9b, 0x71 } },
                      mt_subtype = { 0xf7e34c9a, 0x42e8, 0x4714, { 0xb7, 0x4b, 0xcb, 0x29, 0xd7, 0x2c, 0x35, 0xe5 } },
                      mt_size = { 0x1652c33d, 0xd6b2, 0x4012, { 0xb8, 0x34, 0x72, 0x03, 0x08, 0x49, 0xa3, 0x7d } },
                      mt_stride = { 0x644b4e48, 0x1e02, 0x4516, { 0xb0, 0xeb, 0xc0, 0x1c, 0xa9, 0xd4, 0x9a, 0xc6 } },
                      mt_block = { 0x322de230, 0x9eeb, 0x43bd, { 0xab, 0x7a, 0xff, 0x41, 0x22, 0x51, 0x54, 0x1d } },
                      mt_bytes = { 0x1aab75c8, 0xcfef, 0x451c, { 0xab, 0x95, 0xac, 0x03, 0x4b, 0x8e, 0x17, 0x31 } };
    GUID major, sub, sub1;
    UINT32 block = 0, per_second = 0, stride = 0;
    UINT64 size = 0;
    ULONGLONG n = 0;
    HRESULT hr;
    VX_TRACE("MFCreateMediaBufferFromMediaType");
    if (!out) return E_POINTER;
    *out = NULL;
    if (!type) return E_INVALIDARG;
    if (FAILED(hr = type->lpVtbl->GetMajorType(type, &major))) return hr;
    if (align < 16) align = 16;
    if (IsEqualGUID(&major, &audio)) {
        if (SUCCEEDED(type->lpVtbl->GetUINT32(type, &mt_block, &block)) && block) {
            if (duration > 0 && SUCCEEDED(type->lpVtbl->GetUINT32(type, &mt_bytes, &per_second)) && per_second) {
                DWORD part;
                ULONGLONG seconds = divide(duration, 10000000, &part);
                if (seconds > 0x3FFFFFFF / per_second) return E_INVALIDARG;
                n = seconds * per_second + divide((ULONGLONG)part * per_second, 10000000, NULL);
            }
            if (n > 0x3FFFFFFF || align > 0x100000 || block > 0x100000) return E_INVALIDARG;
            n = whole((DWORD)n + 1, align);
            n = whole((DWORD)n, block);
        }
        return make_plain(n > min ? n : min, align - 1, out);
    }
    if (!IsEqualGUID(&major, &video)) return E_NOTIMPL;
    if (SUCCEEDED(hr = type->lpVtbl->GetGUID(type, &mt_subtype, &sub)) && SUCCEEDED(hr = type->lpVtbl->GetUINT64(type, &mt_size, &size))) {
        BOOL yuv = FALSE;
        if (IsEqualGUID((sub1 = sub, sub1.Data1 = video.Data1, &sub1), &video) && row_bytes(sub.Data1, (DWORD)(size >> 32), &yuv)) {
            if (yuv || FAILED(type->lpVtbl->GetUINT32(type, &mt_stride, &stride))) stride = 0;
            if (SUCCEEDED(hr = make_2d((DWORD)(size >> 32), (DWORD)size, sub.Data1, (LONG)stride < 0, out))) return hr;
        }
    }
    if (!min) return FAILED(hr) ? hr : E_INVALIDARG;
    return make_plain(min, align - 1, out);
}

/* ---- Direct3D 9's names of formats and DXGI's ------------------------------------ */
static const struct { DWORD d9; BYTE dxgi, back; } map[] = {       /* back: only from DXGI's to 9's */
    { D3DFMT_A32B32G32R32F, DXGI_FORMAT_R32G32B32A32_FLOAT }, { D3DFMT_A16B16G16R16F, DXGI_FORMAT_R16G16B16A16_FLOAT },
    { D3DFMT_A16B16G16R16, DXGI_FORMAT_R16G16B16A16_UNORM }, { D3DFMT_Q16W16V16U16, DXGI_FORMAT_R16G16B16A16_SNORM },
    { D3DFMT_G32R32F, DXGI_FORMAT_R32G32_FLOAT }, { D3DFMT_A2B10G10R10, DXGI_FORMAT_R10G10B10A2_UNORM },
    { D3DFMT_Q8W8V8U8, DXGI_FORMAT_R8G8B8A8_SNORM }, { D3DFMT_G16R16F, DXGI_FORMAT_R16G16_FLOAT },
    { D3DFMT_G16R16, DXGI_FORMAT_R16G16_UNORM }, { D3DFMT_V16U16, DXGI_FORMAT_R16G16_SNORM },
    { D3DFMT_D32F_LOCKABLE, DXGI_FORMAT_D32_FLOAT }, { D3DFMT_R32F, DXGI_FORMAT_R32_FLOAT },
    { D3DFMT_D24S8, DXGI_FORMAT_D24_UNORM_S8_UINT }, { D3DFMT_V8U8, DXGI_FORMAT_R8G8_SNORM },
    { D3DFMT_R16F, DXGI_FORMAT_R16_FLOAT }, { D3DFMT_D16_LOCKABLE, DXGI_FORMAT_D16_UNORM, 1 },
    { D3DFMT_L16, DXGI_FORMAT_R16_UNORM }, { D3DFMT_L8, DXGI_FORMAT_R8_UNORM }, { D3DFMT_A8, DXGI_FORMAT_A8_UNORM },
    { D3DFMT_DXT1, DXGI_FORMAT_BC1_UNORM }, { D3DFMT_DXT1, DXGI_FORMAT_BC1_UNORM_SRGB, 1 },
    { D3DFMT_DXT2, DXGI_FORMAT_BC2_UNORM }, { D3DFMT_DXT2, DXGI_FORMAT_BC2_UNORM_SRGB, 1 },
    { D3DFMT_DXT4, DXGI_FORMAT_BC3_UNORM }, { D3DFMT_DXT4, DXGI_FORMAT_BC3_UNORM_SRGB, 1 },
    { D3DFMT_A8R8G8B8, DXGI_FORMAT_B8G8R8A8_UNORM }, { D3DFMT_A8R8G8B8, DXGI_FORMAT_B8G8R8A8_UNORM_SRGB, 1 },
    { D3DFMT_A8R8G8B8, DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, 1 }, { D3DFMT_X8R8G8B8, DXGI_FORMAT_B8G8R8X8_UNORM },
    { D3DFMT_X8R8G8B8, DXGI_FORMAT_B8G8R8X8_UNORM_SRGB, 1 }, { D3DFMT_A8B8G8R8, DXGI_FORMAT_R8G8B8A8_UNORM },
    { CC('A','Y','U','V'), DXGI_FORMAT_AYUV }, { CC('Y','4','1','0'), DXGI_FORMAT_Y410 }, { CC('Y','4','1','6'), DXGI_FORMAT_Y416 },
    { CC('N','V','1','2'), DXGI_FORMAT_NV12 }, { CC('P','0','1','0'), DXGI_FORMAT_P010 }, { CC('P','0','1','6'), DXGI_FORMAT_P016 },
    { CC('4','2','0','O'), DXGI_FORMAT_420_OPAQUE }, { CC('Y','U','Y','2'), DXGI_FORMAT_YUY2 }, { CC('Y','2','1','0'), DXGI_FORMAT_Y210 },
    { CC('Y','2','1','6'), DXGI_FORMAT_Y216 }, { CC('N','V','1','1'), DXGI_FORMAT_NV11 }, { CC('A','I','4','4'), DXGI_FORMAT_AI44 },
    { CC('I','A','4','4'), DXGI_FORMAT_IA44 }, { D3DFMT_P8, DXGI_FORMAT_P8 }, { D3DFMT_A8P8, DXGI_FORMAT_A8P8 },
};

VX_EXPORT DXGI_FORMAT WINAPI vx_MFMapDX9FormatToDXGIFormat(DWORD format)
{
    unsigned i;
    for (i = 0; i < sizeof(map) / sizeof(*map); i++) if (map[i].d9 == format && !map[i].back) return map[i].dxgi;
    return DXGI_FORMAT_UNKNOWN;
}

VX_EXPORT DWORD WINAPI vx_MFMapDXGIFormatToDX9Format(DXGI_FORMAT format)
{
    unsigned i;
    for (i = 0; i < sizeof(map) / sizeof(*map); i++) if (map[i].dxgi == format) return map[i].d9;
    return 0;
}
#endif
