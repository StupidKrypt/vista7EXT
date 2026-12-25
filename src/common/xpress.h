/* xpress.h - packing and unpacking Xpress data ([MS-XCA]), for Vista and 7: ntvx (RtlCompressBuffer,
 * RtlDecompressBufferEx) and cabvx (the Compression API) */
#ifndef VX_XPRESS_H
#define VX_XPRESS_H
#include <winternl.h>
#define XP_BAD   ((NTSTATUS)0xC0000242L)        /* STATUS_BAD_COMPRESSION_BUFFER */
#define XP_SMALL ((NTSTATUS)0xC0000023L)        /* STATUS_BUFFER_TOO_SMALL: <out> is */
NTSTATUS xpress_unpack(BYTE *out, ULONG nout, const BYTE *in, ULONG nin, ULONG *got);
NTSTATUS xpress_huff_unpack(BYTE *out, ULONG nout, const BYTE *in, ULONG nin, ULONG *got);
/* <hard>: look longer for repeats. <work>: so many bytes, on a multiple of 4 */
NTSTATUS xpress_pack(BYTE *out, ULONG nout, const BYTE *in, ULONG nin, ULONG *got, BOOL hard, void *work);
NTSTATUS xpress_huff_pack(BYTE *out, ULONG nout, const BYTE *in, ULONG nin, ULONG *got, BOOL hard, void *work);
#define XPRESS_WORK      (((1u << 15) + 8192) * 4)
#define XPRESS_HUFF_WORK (((1u << 15) + 65536 + 65537 + 512 * 5) * 4 + 512 * 3)
#endif
