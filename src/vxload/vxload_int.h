/* vxload_int.h - what vxload's files share. ntdll only: it is loaded before kernel32.
 *   vxload.c                   the way in; what is done when a DLL is loaded
 *   util.c                     small helpers
 *   registered.c               which programs VistaExt runs
 *   imports.c, apisets.c       the import names, changed in memory; what vxapi.dll has
 *   lacking.c                  imports of functions nobody has go to vxno.dll
 *   verifier.c                 Windows' own verifier, kept out of the way
 *   redirect.c                 a function of Windows goes to VistaExt's
 *   version.c                  the told version in the registry
 *   ieversion.c                the real version for Internet Explorer's DLLs
 *   com.c                      the told version in WMI; setups that ask for Explorer
 *   tls.c                      TLS goes to secvx.dll
 *   start.c                    the programs this one starts; reports
 * and only in some builds (build.sh):
 *   os_vista_actctx.c          Vista: "loadFrom" in a program's manifest; GDI+ 1.1
 *   os_vista_loadlib.c         Vista: LoadLibraryEx after SetDefaultDllDirectories
 *   os_vista_openkeyex.c       Vista: NtOpenKeyEx in ntdll's export table
 *   os_vista_win7_token.c      Vista, 7: token questions from Windows 8
 *   os_win7_win8_apisetmap.c   7, 8: VistaExt's API sets in the process's API-set map
 *   os_win8_maphook.c          8: imports rewritten as soon as a DLL is mapped */
#ifndef VXLOAD_INT_H
#define VXLOAD_INT_H
#include <windows.h>
#include <winternl.h>
#include "../common/windir.h"

#ifndef NtCurrentProcess
#define NtCurrentProcess() ((HANDLE)(LONG_PTR)-1)
#endif
#ifndef STATUS_BUFFER_OVERFLOW
#define STATUS_BUFFER_OVERFLOW ((NTSTATUS)0x80000005L)
#endif
#define VX_NOT_FOUND ((NTSTATUS)0xC0000034L)           /* STATUS_OBJECT_NAME_NOT_FOUND */
#define VX_TOO_SMALL ((NTSTATUS)0xC0000023L)           /* STATUS_BUFFER_TOO_SMALL */

/* vxload.c */
extern BOOL g_on;                         /* VistaExt runs this program */
extern ULONG g_real_build;                /* this Windows' build, from ntdll */
extern USHORT g_real_csd;                 /* its service pack << 8, from the PEB before anything changes it */

/* util.c */
extern BOOL g_trace;
char lc(char c);
BOOL ieq(const char *a, const char *b);                 /* (any case) */
BOOL seq(const char *a, const char *b);
SIZE_T slen(const char *s);
SIZE_T wlen(const WCHAR *s);
BOOL ueq(const UNICODE_STRING *u, const WCHAR *w);      /* (any case) */
void ustr(UNICODE_STRING *u, const WCHAR *s, SIZE_T n);
HANDLE key_open(const WCHAR *path);                     /* to read from; NULL: not there */
BOOL key_dword(HANDLE k, const WCHAR *name, ULONG *v);
BOOL is_file(const UNICODE_STRING *full, const WCHAR *name);   /* a path that ends in this file name (lower case) */
BOOL in_windows(const UNICODE_STRING *full);            /* (no name: TRUE) */
LDR_DATA_TABLE_ENTRY *find_module(const WCHAR *name);   /* (lower case) */
BOOL rva_ok(DWORD img_sz, DWORD rva, DWORD need);       /* imports.c: that much is inside the image */
BOOL only_dotnet(const BYTE *base, const IMAGE_DATA_DIRECTORY *dir, DWORD ndir, DWORD img_sz);
IMAGE_DATA_DIRECTORY *directories(BYTE *base);          /* of a loaded image; NULL: it is none */
BOOL env_set(const WCHAR *name);
BOOL in_program_dir(const char *name);       /* imports.c: is <name> in the .exe's folder? */
BOOL planted(const char *name);              /* imports.c: is there a file there with the name of a DLL of VistaExt's? */
BOOL is_rt_copy(const UNICODE_STRING *full);  /* imports.c: one of the runtime copies (runtimes.h)? */
void *own_function(const WCHAR *dll, const char *name);
void poke(void *dst, const void *src, SIZE_T n);
void trace(const char *what, const char *a, const char *b);
void trace_hex(const char *what, ULONG v);
void trace_w(const char *what, const WCHAR *w, SIZE_T n);

/* registered.c */
extern BOOL g_watch;                      /* registered to watch only ("watch"): nothing of it is changed */
extern BOOL g_setup;                      /* a setup ("setup" or "watch"): so are its helpers */
BOOL registered(void);
BOOL child_registered(const WCHAR *path, SIZE_T n, BOOL ask);
BOOL name_has_runner(void);
extern BOOL g_bystander;                     /* start.c: not a program VistaExt runs; its helpers only pass by vxrun */

/* lacking.c: functions that only vxno.dll has, to say "not supported" */
BOOL lacks(const char *dll, const char *name);                 /* nobody has <name>: neither this Windows' <dll> nor VistaExt */
BOOL split_imports(BYTE *base, DWORD img_sz, BOOL is64, IMAGE_DATA_DIRECTORY *dir, void (*put)(void *dst, const void *src, SIZE_T n));

/* imports.c */
BOOL is_apiset(const char *dll);
void rewrite(BYTE *base);                 /* a DLL that is not in the Windows folder, or the program */

/* apisets.c: the exported names of a DLL file in System32; begins as all 0 */
typedef struct {
    BOOL tried;
    const BYTE *d;                        /* the file; NULL: not there, or damaged */
    SIZE_T size;
    const IMAGE_SECTION_HEADER *sec;
    WORD nsec;
    const DWORD *names;                   /* the names' addresses, sorted by name */
    ULONG n;
    const IMAGE_EXPORT_DIRECTORY *ed;
    DWORD erva, esize;                    /* the export table: an address inside it is a text, "icu.ucnv_open" */
} xfile;
BOOL xfile_open(xfile *x, const char *dll);                    /* (the first time only; FALSE: it is not there) */
BOOL xfile_has(const xfile *x, const char *name);
void xfile_close(xfile *x);
/* the DLL at <dir (count characters, with its "\")><dll>, up to <limit> bytes */
BOOL xfile_open_at(xfile *x, const WCHAR *dir, SIZE_T count, const char *dll, SIZE_T limit);
/* does every name of it only point to one other DLL? out: that one's name with ".dll" (cch characters) */
BOOL xfile_points_to(const xfile *x, char *out, SIZE_T cch);
/* what System32's vxapi.dll has */
BOOL api_open(void);                      /* first: FALSE if it is not there */
BOOL api_has(const char *name);           /* a function, or an API set's name (lower case, no ".dll") */
const char *api_set(const char *prefix, ULONG i);

/* verifier.c */
void quiet_verifier(void);

/* redirect.c */
BOOL stub_hook(const char *name, void *hook, void **real);     /* a system call of ntdll */
DWORD *export_entry(BYTE *base, const char *name, DWORD *size);
void *export_hook(BYTE *base, const char *name, void *hook, void **real);
void import_hook(void *const *real, void *const *hook, unsigned n);
void redirect(BYTE *dll, const char *name, void *hook, void **real);

/* version.c */
BOOL version_told(ULONG *maj, ULONG *min, ULONG *bld);         /* ... and is it another than the real one? */
void version_hook(void);

/* called for DLLs that were loaded, before the program gets them, or unloaded */
void ole32_loaded(BYTE *base, const UNICODE_STRING *full);     /* com.c */
void ole32_gone(BYTE *base);
void secur32_loaded(BYTE *base, const UNICODE_STRING *full);   /* tls.c */
void secur32_gone(BYTE *base);
void real_version_for(BYTE *base, const UNICODE_STRING *full); /* ieversion.c */

/* start.c */
void start_hook(void);                    /* every program this one starts is looked at first */
void reports_begin(void);                 /* "this program runs", to the service */

/* the per-Windows parts */
void correct_load_from(void);             /* os_vista_actctx.c */
void newer_gdiplus(void);
void kernel32_loaded(BYTE *base, const UNICODE_STRING *full);  /* os_vista_loadlib.c */
void list_open_key_ex(void);              /* os_vista_openkeyex.c */
void token_hook(void);                    /* os_vista_win7_token.c */
void extend_apiset_map(void);             /* os_win7_win8_apisetmap.c */
void map_hook(void);                      /* os_win8_maphook.c */
#endif
