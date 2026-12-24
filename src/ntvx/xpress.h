#ifndef NTVX_XPRESS_H
#define NTVX_XPRESS_H
NTSTATUS xpress_unpack(BYTE *out, ULONG nout, const BYTE *in, ULONG nin, ULONG *got);
NTSTATUS xpress_huff_unpack(BYTE *out, ULONG nout, const BYTE *in, ULONG nin, ULONG *got);
#endif
