/* msix.h - .msix, .appx and their bundles: Windows 10's packages (msix.c, msixsign.c, zip.c). */
#ifndef MSIX_H
#define MSIX_H
#include "../vxpatch/patchlib.h"
#include "../common/inflate.h"

/* ---- the file itself (zip.c) ------------------------------------------------------- */
typedef struct { ULONGLONG at, packed, size; SIZE_T name; DWORD method; } zip_entry;
typedef struct {
    HANDLE file;
    ULONGLONG base, size;       /* a package inside a bundle begins at base */
    zip_entry *e;
    DWORD n;
    WCHAR *names;
} zip;
enum { ZIP_OK = VX_INFLATE_OK, ZIP_DAMAGED = VX_INFLATE_DAMAGED, ZIP_STOPPED = VX_INFLATE_STOPPED };
#define ZIP_CHUNK VX_INFLATE_CHUNK         /* what an out function is given each time (the last one: the rest): a block of the block map */
typedef BOOL (*zip_out)(void *ctx, const BYTE *d, DWORD n);
BOOL zip_open(zip *z, HANDLE file, ULONGLONG base, ULONGLONG size);
const WCHAR *zip_name(const zip *z, DWORD i);               /* with backslashes, %20 and such undone */
int  zip_find(const zip *z, const WCHAR *name);             /* -1: not there, or there twice */
int  zip_read(const zip *z, DWORD i, zip_out out, void *ctx);
BYTE *zip_load(const zip *z, const WCHAR *name, DWORD max, DWORD *n);   /* to be freed with HeapFree */
BOOL zip_place(const zip *z, DWORD i, ULONGLONG *at);       /* where the data of a file that is not packed begins */

/* ---- who made it (msixsign.c) ------------------------------------------------------ */
enum { SIGNED_WELL, SIGNED_EXPIRED, SIGNED_UNKNOWN, SIGNED_REVOKED, SIGNED_BADLY };
#define SHA256_SIZE 32
BOOL msix_hash(const BYTE *d, DWORD n, BYTE *hash /* SHA256_SIZE */);
int  msix_signature(const BYTE *p7x, DWORD n, const BYTE *map_hash, const BYTE *types_hash, WCHAR *subject, SIZE_T csubject,
                    WCHAR *who, SIZE_T cwho);
BOOL msix_same_name(const WCHAR *a, const WCHAR *b);        /* two spellings of one X.500 name */

/* ---- installing (msix.c) ----------------------------------------------------------- */
int  package_main(int argc, WCHAR **argv, BOOL console);    /* msifix /package, /removepackage */
BOOL is_package_name(const WCHAR *path);                    /* .msix, .msixbundle, .appx, .appxbundle */

void say(const WCHAR *fmt, ...);
#endif
