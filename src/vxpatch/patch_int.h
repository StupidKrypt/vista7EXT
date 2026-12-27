/* patch_int.h - what the patch library's files share; patchlib.h is what others use:
 *   pefile.c      reading program files, small helpers
 *   exports.c     what the DLLs on this PC export
 *   imports.c     does a program need VistaExt?
 *   native.c      does it run on this Windows by itself?
 *   register.c    the programs VistaExt runs, and what Windows is told about them
 *   putback.c     undo, and files that earlier versions changed
 *   folders.c     whole folders, programs that were removed
 *   recommend.c   the settings a program needs
 *   usage.c       what a program uses, and what VistaExt lacks, as lists
 *   explorer.c    right-click entries, "Open with VistaExt" */
#ifndef PATCH_INT_H
#define PATCH_INT_H
#include "patchlib.h"

#define VX_REG_PATCHED VX_REG_ROOT L"\\Patched"       /* the files VistaExt up to 1.4 changed (putback.c) */
#define VX_REG_MEMORY  VX_REG_ROOT L"\\Memory"        /* the programs VistaExt runs (register.c) */
#define VX_REG_ARRIVING VX_REG_ROOT L"\\Arriving"     /* new programs in Downloads or on the Desktop, until looked at (register.c) */

/* ---- pefile.c ---- */
typedef struct { vxp_log_fn fn; void *ctx; } logger;
void vxlog(logger *l, const WCHAR *fmt, ...);
typedef struct {
    BYTE *d;
    DWORD size;
    BOOL is64;
    ULONGLONG base;
    DWORD nt;                  /* offset of "PE\0\0" */
    IMAGE_SECTION_HEADER *sec;
    WORD nsec;
    IMAGE_DATA_DIRECTORY *dir;
    DWORD ndir;
    DWORD checksum_off;
    DWORD opt;                 /* offset of the optional header */
} pe;
BYTE *read_file(const WCHAR *path, DWORD *size);     /* to look at; release_file */
void release_file(BYTE *d);
BYTE *own_copy(BYTE *d, DWORD size);
BOOL write_file(const WCHAR *path, BYTE *d, DWORD size);
BOOL pe_open(pe *p, BYTE *d, DWORD size);
DWORD rva2off(pe *p, DWORD rva);
const char *pe_str(pe *p, DWORD rva);
DWORD pe_checksum(BYTE *d, DWORD size, DWORD csoff);
DWORD unprotect(const WCHAR *path);                 /* takes "read-only" off; the old attributes, or 0 */
BOOL file_exists(const WCHAR *p);
const WCHAR *file_part(const WCHAR *p);
void join(WCHAR *out, const WCHAR *dir, const char *name);
BOOL ends_with(const WCHAR *s, const WCHAR *suf);
BOOL starts_i(const char *s, const char *pre);
int scmp(const char *a, const char *b);
void *xalloc(SIZE_T n);
void xfree(void *p);

/* ---- exports.c ---- */
/* what one DLL exports */
typedef struct {
    WCHAR path[MAX_PATH];
    BOOL found;
    DWORD n;
    char **names;   /* sorted */
    char **fwd;     /* forwarder target "DLL.Function", or NULL if implemented */
    DWORD ordbase, nords;
    BYTE *ords;     /* ords[i]: ordinal ordbase+i is exported */
    BOOL vistaext;  /* one of VistaExt's own DLLs (has the ownership marker) */
    ULONGLONG stamp;/* the file's size and last-write time when read: a changed file is read again */
    DWORD gen;      /* the look that last checked stamp: once per look */
} expset;
/* one look at a program at a time in this process; a thread that has it may
 * take it again */
void pl_lock(void);
void pl_unlock(void);
void cache_trim(void);                              /* a look begins: changed DLLs are read again */
expset *get_exports(const WCHAR *path);
int lookup(expset *e, const char *name);
int find(expset *e, const char *name);
BOOL is_apiset(const char *n);
BOOL is_known(const char *n);                       /* a "known DLL": always Windows' own */
BOOL in_windows_dir(const WCHAR *p);
void sys_dir(BOOL image64, WCHAR *out);             /* System32 for a program of that bitness */

/* ---- imports.c ---- */
typedef struct {
    pe *p;
    logger *log;
    const WCHAR *sysdir, *appdir;
    DWORD flags;
    BOOL changed;
    int unsupported;
    BOOL header_done;
    const WCHAR *path;
    BOOL survey;        /* first pass: only find out which DLLs need a companion */
    BOOL all;           /* last pass of a rewritten program: every DLL that has one */
    ULONGLONG need;     /* bit per g_map entry: some import table of it needs one */
    BOOL windows_only;  /* "does it run without VistaExt?": VistaExt's own files count as absent */
    BOOL rt_need;       /* Vista's Visual C++ runtime lacks something it imports: it gets VistaExt's copies (runtimes.h) */
} job;
#define MAXNAMES 4096
extern const char *g_names[MAXNAMES];
expset *locate(job *j, const char *dll);
BOOL resolves(job *j, const char *dll, const char *name, int depth);
int windows_apiset_has(const WCHAR *sysdir, const char *dll, const char *name);
/* who has <dll>!<name> for this program ("#12": by number; NULL: the DLL itself)? */
/* native.c */
BOOL upx_lacks(job *j, BOOL helped, WCHAR *why, SIZE_T cch);
enum { FROM_WINDOWS, FROM_VISTAEXT, FROM_ITSELF, FROM_RUNTIME, FROM_NOBODY,
       FROM_NO /* nobody, but vxno.dll says so when it is called: the program starts */ };
int where_from(job *j, const char *dll, const char *name);
const char *known_function(job *j, const char *name);
BOOL says_no(job *j, const char *name);
int where_quick(job *j, const char *dll, const char *name);
DWORD thunk_names(pe *p, DWORD rva, const char **names, DWORD max, DWORD *ordinals);

/* ---- register.c ---- */
#define NAMED_MAX 256
int named_in(const BYTE *d, DWORD size, WCHAR (*out)[64]);      /* the DLL names written in a file (native.c) */
BOOL too_new(const pe *p);                          /* its header asks for a newer Windows */
const WCHAR *mem_kind(DWORD flags);
BOOL mem_outranks(const WCHAR *path, const WCHAR *kind);
void mem_repair(const WCHAR *path);
void mem_register_as(const WCHAR *path, BOOL on, const WCHAR *data);
int mem_unregister_under(const WCHAR *prefix, BOOL folder, vxp_log_fn fn, void *ctx, int *left);

/* ---- putback.c ---- */
void backup_name(const WCHAR *path, WCHAR *out);    /* out: MAX_PATH + 8 */
BOOL delete_backup(const WCHAR *path);              /* <path>.vxorig, if VistaExt made it and it is really there */

/* ---- folders.c ---- */
typedef int (*walk_fn)(const WCHAR *path, void *arg);
int walk(const WCHAR *dir, walk_fn fn, void *arg, int depth);
BOOL is_under(const WCHAR *name, const WCHAR *prefix, BOOL folder);
#endif
