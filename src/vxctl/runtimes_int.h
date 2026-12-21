/* runtimes_int.h - the parts of `vxctl runtimes` (runtimes.c, rtfetch.c,
 * rtunpack.c). The tables are in ../common/runtimes.h. */
#ifndef VX_RUNTIMES_INT_H
#define VX_RUNTIMES_INT_H
#include "../common/vx.h"
#include "../common/runtimes.h"
#include <wincrypt.h>

/* a file's bytes in memory */
typedef struct { BYTE *d; SIZE_T n, cap; } rt_buf;
BOOL rt_read_file(const WCHAR *path, rt_buf *b);
BOOL rt_write_file(const WCHAR *path, const BYTE *d, SIZE_T n);
BOOL rt_buf_put(rt_buf *b, const void *d, SIZE_T n);
void rt_buf_free(rt_buf *b);

/* rtfetch.c */
BOOL rt_download(const WCHAR *url, const WCHAR *dest);
BOOL rt_hash_hex(ALG_ID alg, const BYTE *d, SIZE_T n, char *hex /* 65 */);
BOOL rt_sha256_ok(const WCHAR *path, const char *want);

/* rtunpack.c: Microsoft's files out of the downloads, under Microsoft's names
 * (msvcp140.dll, d3dcompiler_47.dll), into the given folders. */
BOOL rt_unpack_vcredist(const WCHAR *exe, const WCHAR *outdir);
BOOL rt_unpack_kb(const WCHAR *msu, const WCHAR *outdir_x64 /* or NULL */, const WCHAR *outdir_x86 /* or NULL */);
/* a PE file of this machine (IMAGE_FILE_MACHINE_AMD64 / _I386) with this
 * file version (VS_FIXEDFILEINFO dwFileVersionMS/LS)? */
BOOL rt_pe_is(const WCHAR *path, WORD machine, DWORD ms, DWORD ls);

#endif
