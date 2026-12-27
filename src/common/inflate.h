/* inflate.h - unpacking Deflate data (inflate.c) */
#ifndef VX_INFLATE_H
#define VX_INFLATE_H
#define VX_INFLATE_CHUNK 65536      /* what a write function is given each time (the last one: the rest) */
enum { VX_INFLATE_OK, VX_INFLATE_DAMAGED, VX_INFLATE_STOPPED };
typedef BOOL (*vx_inflate_read)(void *from, ULONGLONG at, void *d, DWORD n);
typedef BOOL (*vx_inflate_write)(void *to, const BYTE *d, DWORD n);     /* FALSE: stop */
/* <packed> bytes from <at> on, which must become exactly <size> */
int vx_inflate(vx_inflate_read read, void *from, ULONGLONG at, ULONGLONG packed, ULONGLONG size, vx_inflate_write out, void *to);
BOOL vx_inflate_memory(const BYTE *packed, DWORD n, BYTE *out, DWORD size);
#endif
