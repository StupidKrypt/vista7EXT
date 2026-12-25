/* shared by the files of cabvx.dll. The packers and unpackers return 0, XP_SMALL (what it gives
 * does not fit into <out>) or XP_BAD (this is no data of that kind), and never read or write
 * outside the buffers they are given: packed data comes from files and from the network. */
#ifndef CABVX_INT_H
#define CABVX_INT_H
#include "../common/vx.h"
#include "../common/xpress.h"

/* mszip.c: one block, at most MSZIP_BLOCK bytes: "CK" and Deflate data ([MS-MCI], RFC 1951) */
#define MSZIP_BLOCK 32768u
SIZE_T mszip_work(BOOL pack);                           /* bytes of memory they need */
NTSTATUS mszip_pack(BYTE *out, ULONG nout, const BYTE *in, ULONG nin, ULONG *got, void *work);
/* <before>: the <nbefore> bytes that came out before this block: it may repeat some of them */
NTSTATUS mszip_unpack(BYTE *out, ULONG nout, const BYTE *in, ULONG nin, ULONG *got, void *work, const BYTE *before, ULONG nbefore);

/* lzms.c: one block. The unpacker has to know its exact size. */
SIZE_T lzms_work(BOOL pack, ULONG block);
NTSTATUS lzms_pack(BYTE *out, ULONG nout, const BYTE *in, ULONG nin, ULONG *got, void *work);
NTSTATUS lzms_unpack(BYTE *out, ULONG nout, const BYTE *in, ULONG nin, void *work);
#endif
