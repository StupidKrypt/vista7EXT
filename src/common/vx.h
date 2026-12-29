/* VistaExt - shared definitions.
 * Every exported API implementation is named vx_<Name>; tools/gen.py maps
 * vx_<Name> to the public export <Name> when it writes the .def files. */
#ifndef VX_H
#define VX_H

#define WIN32_LEAN_AND_MEAN
#ifndef UNICODE
#define UNICODE
#define _UNICODE
#endif
#define _WIN32_WINNT 0x0A00
#define WINVER 0x0A00
#include <windows.h>

/* the same without user32 (format.c) */
int WINAPI vx_wvsprintfW(WCHAR *out, const WCHAR *fmt, va_list ap);
int WINAPIV vx_wsprintfW(WCHAR *out, const WCHAR *fmt, ...);
int WINAPIV vx_wsprintfA(char *out, const char *fmt, ...);
#undef wvsprintfW
#define wvsprintfW vx_wvsprintfW
#define wsprintfW vx_wsprintfW
#define wsprintfA vx_wsprintfA

#define VX_EXPORT /* marker only, export list comes from the .def */

/* Registry layout (always the 64-bit view, see VX_REG_VIEW). */
#define VX_REG_ROOT      L"SOFTWARE\\VistaExt"
#define VX_REG_LAYERS    L"SOFTWARE\\VistaExt\\Layers"
#define VX_REG_TOONEW    L"SOFTWARE\\VistaExt\\TooNew"      /* by path: "<version it called too new>|<its setting since>" */
#define VX_REG_TOOOLD    L"SOFTWARE\\VistaExt\\TooOld"      /* by path (REG_DWORD 1): it called this Windows' own version too old */
#define VX_REG_META      L"SOFTWARE\\VistaExt\\Meta"
#define VX_REG_WEBVIEW2  L"SOFTWARE\\VistaExt\\WebView2"
#define VX_REG_VIEW      KEY_WOW64_64KEY

/* Per-app shim override flags stored as tokens in Layers ("NO_TLS", "GPU", ...). */
#define VX_SHIM_GPU          0x0001u /* enable HW GPU for Chromium (omit --disable-gpu*) */
#define VX_SHIM_NO_DWRITE    0x0002u /* disable DirectWrite wrapper extensions */
#define VX_SHIM_NO_FONTALIAS 0x0004u /* disable modern font family aliasing */
#define VX_SHIM_NO_TLS       0x0008u /* disable BearSSL/secvx TLS interception */
#define VX_SHIM_NO_DPI       0x0010u /* disable per-monitor DPI shims */
#define VX_SHIM_NO_MITIG     0x0020u /* disable process mitigation policy relaxation */
#define VX_SHIM_NO_AFUNIX    0x0040u /* disable Winsock AF_UNIX loopback emulation */
#define VX_SHIM_NO_DXGI      0x0080u /* disable DXGI/D3D11 wrapper shims */

/* Windows versions a program can be told it is running on. */
typedef struct {
    const WCHAR *token;    /* layer token stored in the registry, e.g. L"WIN10" */
    const WCHAR *label;    /* text shown in the VistaExt window */
    DWORD major, minor, build;
    WORD  spmajor;         /* service pack */
    const WCHAR *csd;      /* e.g. L"Service Pack 1" */
} vx_osver;

extern const vx_osver vx_osvers[];
extern const int vx_osver_count;
/* "REAL": stored for a program that must see the real version even when a
 * global version is set (vx_make_layer writes it, vx_parse_layer sets .real) */
extern const vx_osver vx_osver_real;

/* Settings for the current process, read once at load. */
typedef struct {
    BOOL  off;             /* "OFF": the user undid VistaExt here; the service leaves it alone */
    BOOL  real;            /* "REAL": this program is told the real version, whatever the global setting */
    const vx_osver *ver;   /* NULL = report the real version */
    BOOL  webview2;        /* point WebView2 at the VistaExt runtime */
    DWORD shims;           /* VX_SHIM_* per-app feature/shim toggles */
    WCHAR args[512];       /* extra command line arguments to append */
    vx_osver custom;       /* "VER:10.0.26100[.sp]": a version given by number (ver points here) */
    WCHAR customtok[40], customcsd[24];
} vx_layer;

/* Cached per-process shim override flags (safe to call from any companion DLL). */
DWORD vx_process_shims(void);
static inline BOOL vx_shim_off(DWORD flag) { return (vx_process_shims() & flag) != 0; }

/* Persistent metadata for each registered app or folder (HKLM\SOFTWARE\VistaExt\Meta). */
typedef struct {
    WCHAR name[128];
    WCHAR added[32];       /* UTC "YYYY-MM-DD HH:MM:SS" */
    WCHAR source[16];      /* "auto", "manual", "setup", "watch" */
    BOOL  is_folder;
} vx_meta;
LONG vx_meta_write(const WCHAR *path, const WCHAR *name, const WCHAR *source, BOOL is_folder);
BOOL vx_meta_read(const WCHAR *path, vx_meta *out);
void vx_meta_delete(const WCHAR *path);
void vx_meta_default_name(const WCHAR *path, WCHAR *out, SIZE_T cch);
/* "Added" is kept in UTC ("YYYY-MM-DD hh:mm:ss"): the same in this PC's local
 * time, for showing (anything else is copied as it is) */
void vx_meta_added_local(const WCHAR *utc, WCHAR *out, SIZE_T cch);

/* Parse a layer string such as L"WIN10 WEBVIEW2 ARGS:--no-sandbox". */
void vx_parse_layer(const WCHAR *s, vx_layer *out);
/* Look up the layer for an exe path: exact path first, then each parent
 * folder registered with a trailing backslash. Returns FALSE if none. */
BOOL vx_lookup_layer(const WCHAR *exepath, WCHAR *buf, DWORD cch);
/* Removes what the crash window saved for <path> ("told Windows 10 from now
 * on"), for every signed-in user. Their own setting comes before the one for
 * everybody, so without this a choice made in VistaExt's window or with
 * vxpatch would do nothing. Needs administrator rights for other users. */
void vx_forget_user_layers(const WCHAR *path);
/* what the user chose in VistaExt's window or with vxpatch: saved for
 * everybody (vx_set_layer), and what the crash window saved is removed */
LONG vx_choose_layer(const WCHAR *path, const WCHAR *layer);
/* The Windows version every program VistaExt runs is told, unless it has
 * its own setting: HKLM\SOFTWARE\VistaExt "Version" (a token such as
 * L"WIN10", L"VER:10.0.26100", or L"REAL"). FALSE if none is set. */
#define VX_REG_GLOBALVER L"Version"
BOOL vx_global_version(WCHAR *buf, DWORD cch);
/* a DWORD setting under HKLM\SOFTWARE\VistaExt ("Enabled", "Auto", "Setups"); def when unset */
DWORD vx_setting(const WCHAR *name, DWORD def);
/* append a number in decimal (the DLLs do not load user32 for wsprintf) */
void vx_cat_num(WCHAR *out, SIZE_T cch, ULONG_PTR v);
/* "RestartNeeded": 1 asked for since Windows started, -1 asked for before
 * (Windows has restarted since: done), 0 never */
int vx_restart_state(void);
/* The Chromium setting: start-up options Chromium and Electron programs get.
 * VX_CHROMIUM_GPU_ARGS is the setting of a program that may use the graphics
 * card: it needs no option, so this one is only a mark, which kernelvx does
 * not hand on. (With either, kernelvx switches Edge's RendererAppContainer off: main.c.) Their sandbox stays on: up to 1.8.6 both began with
 * --no-sandbox=1, and settings saved then are read as these
 * (vx_parse_layer). A --no-sandbox that the user wrote is the user's. Up to 1.9.2 test 4
 * --disable-gpu-compositing came with --disable-gpu; Chromium draws without the card
 * after the first alone (gpu_data_manager_impl_private.cc, IsGpuCompositingDisabled), and a
 * program that reads its switches itself may end at one it does not know (Joplin). */
#define VX_CHROMIUM_ARGS     L"--disable-gpu"
#define VX_CHROMIUM_GPU_ARGS L"--vistaext-gpu"
/* A WebView2 runtime (vxpatch /wv2runtime) has the same setting for its folder. Up to 1.9.0
 * its switches were "BrowserArguments" (handed on in an environment variable that the
 * runtime does not always read) and began with --no-sandbox: kernelvx reads that one
 * without it. A value that the user wrote is the user's. */
#define VX_WV2_NOSANDBOX L"--no-sandbox "
#define VX_WV2_ARGS      L"--disable-gpu --disable-features=RendererCodeIntegrity"
/* how many characters at the start of <args> are the Chromium setting (0: it is not there) */
SIZE_T vx_chromium_part(const WCHAR *args);
/* The program's own setting, with the global version filled in when it has
 * none (and is not "REAL"); on Vista and 7 a program with the Chromium setting
 * is told Windows 10 when the global version is 11 (common.c says why). FALSE if
 * neither applies. */
void vx_real_path(const WCHAR *path, WCHAR *out /* MAX_PATH */);    /* realpath.c: no short names, no links */
BOOL vx_effective_layer(const WCHAR *exepath, vx_layer *out);
/* copy a parsed layer (ver may point into the source's own custom field) */
void vx_copy_layer(vx_layer *to, const vx_layer *from);

/* Tools: store a layer for an exe path or a folder path ending in '\'.
 * An empty layer deletes the setting. Returns a Win32 error code. */
LONG vx_set_layer(const WCHAR *path, const WCHAR *layer);
/* A program's own setting that says "nothing": no version of its own, no
 * options, whatever its folder has (saving "" would delete the program's own
 * value, and its folder's would count again). Older versions skip it as a
 * word they do not know: the same meaning. */
#define VX_LAYER_NOTHING L"DEFAULT"
void vx_make_layer(WCHAR *out, SIZE_T cch, const vx_osver *ver, BOOL webview2, const WCHAR *args);
void vx_make_layer_ex(WCHAR *out, SIZE_T cch, const vx_osver *ver, BOOL webview2, DWORD shims, const WCHAR *args);
void vx_format_shims(DWORD shims, WCHAR *out, SIZE_T cch);
const vx_osver *vx_find_osver(const WCHAR *token);
/* "VER:a.b.c[.sp]" -> custom version; FALSE if malformed or out of range
 * (major 5-99, minor 0-99, build 0-65535, service pack 0-9) */
BOOL vx_parse_custom(const WCHAR *s, vx_osver *v, WCHAR *tok, SIZE_T ctok, WCHAR *csd, SIZE_T ccsd);
/* Windows 10/11 release name for a build ("22H2"), or NULL */
const WCHAR *vx_release_name(DWORD build, const WCHAR **releaseid);

/* What kernelvx notes about the program while it runs (kernelvx/watch.c), in
 * a shared block: the crash window (vxwatch.exe) and the automatic error
 * reports (vxauto/reports.c) read it after the program has ended. */
#define VX_WATCH_MAGIC 0x32575856u                 /* "VXW2" */
#define VX_MISSING 24
#define VX_MISSING_TEXT 96
typedef struct {
    DWORD magic;
    volatile LONG code;    /* last serious exception seen */
    WCHAR where[128];      /* module+offset of it */
    WCHAR message[400];    /* the program's own last words, if found (Chromium's FATAL lines) */
    WCHAR exe[MAX_PATH];
    WCHAR cwd[MAX_PATH];
    WCHAR cmdline[4096];
    BYTE bytes[16];        /* the instruction it happened at (nbytes of them) */
    DWORD nbytes;
    DWORD nmissing;        /* functions and DLLs the program asked for in vain: how many, */
    WCHAR missing[VX_MISSING][VX_MISSING_TEXT];    /* and the last ones (a ring) */
    volatile LONG version_read;    /* it asked for the Windows version while told the real one (kernelvx/version.c) */
} vx_watch;
/* HKCU: programs whose crash window the user turned off (value = exe path) */
#define VX_REG_NOCRASHWND L"SOFTWARE\\VistaExt\\NoCrashWindow"

/* Which Windows this build is for. build.sh builds every component once per
 * Windows: -DVX_OS=600 (Vista SP2), 601 (Windows 7 SP1) or 602 (Windows 8,
 * also installed on 8.1), each for x86 and x64. Test tools that belong to
 * none leave it at 0. Code for functions a newer Windows has is guarded with
 * "#if VX_OS < 601" (Windows 7 and later have it) and so on; the generator
 * forwards such names to Windows on those builds (tools/gen.py). */
#ifndef VX_OS
#define VX_OS 0
#endif

/* Every function a companion implements is one its Windows lacks: the Windows 7
 * and 8 builds leave out what their Windows already has (their .def forwards those
 * names to Windows instead, tools/gen.py), so nothing has to ask at run time whether
 * Windows has the function. Except for functions that a Windows *update* can add
 * (KB2533623: AddDllDirectory & co. on Vista and 7): VX_NATIVE_UPDATE uses Windows'
 * own when it is there. */
FARPROC vx_native(const WCHAR *module, const char *name);
/* apiquery.c: is this API set here (Windows' map with a host, or VistaExt's vxapi)? */
BOOL vx_apiset_present(const WCHAR *name, SIZE_T len);
/* The pointer is stored before the "looked up" flag (both volatile, so the
 * compiler keeps that order; x86/x64 keep it in hardware), so no thread can
 * see the flag without the pointer and mix the two implementations. */
#define VX_NATIVE_UPDATE(mod, name, rettype, params, args) \
    do { static rettype (WINAPI * volatile p_) params; static volatile LONG st_; \
         if (!st_) { p_ = (rettype (WINAPI *) params)(void *)vx_native(mod, #name); st_ = 1; } \
         if (p_) return p_ args; VX_TRACE(#name); } while (0)
#define VX_NATIVE_UPDATE_VOID(mod, name, params, args) \
    do { static void (WINAPI * volatile p_) params; static volatile LONG st_; \
         if (!st_) { p_ = (void (WINAPI *) params)(void *)vx_native(mod, #name); st_ = 1; } \
         if (p_) { p_ args; return; } VX_TRACE(#name); } while (0)

/* Diagnosing programs: with the environment variable VX_TRACE=1, the first
 * calls of each VistaExt replacement are reported with OutputDebugString
 * (seen by a debugger, DebugView or tests/vm/vxdbg). */
extern int vx_tracing;
void vx_trace_init(void);
void vx_trace(const char *what);
#define VX_TRACE(what) \
    do { static volatile LONG tc_; \
         if (vx_tracing != 0 && tc_ < 3 && InterlockedIncrement(&tc_) <= 3) vx_trace(what); } while (0)
#define K32 L"kernel32.dll"
#define U32 L"user32.dll"

/* Keep this DLL loaded until the process ends, as Windows' own DLLs are in
 * practice: programs take a function's address from shcore/combase and free
 * the DLL, which leaves a dangling pointer if it was the last reference (on
 * Vista/7 these DLLs are VistaExt's, and nothing else holds them). */
void vx_pin(void *addr_in_dll);

/* A hidden window on its own thread for notifications Vista/7 deliver only
 * to windows (src/common/notifywnd.c). Fill in cls, proc, module, toplevel;
 * vx_notify_window starts it once and returns it (NULL if it cannot be).
 * Work for the window's thread goes through vx_send (SendMessageW), which
 * serializes it with the window's own messages. user32 is loaded on demand. */
typedef struct {
    const WCHAR *cls;
    WNDPROC proc;
    HINSTANCE module;
    BOOL toplevel;
    HWND hwnd;
    volatile LONG state;
} vx_notifywnd;
HWND vx_notify_window(vx_notifywnd *w);
FARPROC vx_user32(const char *name);
LRESULT vx_defproc(HWND h, UINT msg, WPARAM wp, LPARAM lp);
LRESULT vx_send(HWND h, UINT msg, WPARAM wp, LPARAM lp);

/* Ask VistaExt's service (\\.\pipe\VistaExt, src/common/pipeclient.c): only a
 * pipe owned by SYSTEM is written to; the whole exchange takes at most
 * timeout_ms; impersonate: the service may act as the caller (else it can
 * only identify it). FALSE: no answer (rep is then empty). */
BOOL vx_pipe_call(const WCHAR *req, WCHAR *rep, DWORD cch, DWORD timeout_ms, BOOL impersonate);

/* Real Windows version, unaffected by the version a program is told. */
void vx_real_version(DWORD *major, DWORD *minor);

/* tiny CRT replacements (no CRT is linked) */
void  *vx_memset(void *d, int c, SIZE_T n);
void  *vx_memcpy(void *d, const void *s, SIZE_T n);
int    vx_wcsicmp(const WCHAR *a, const WCHAR *b);
int    vx_wcsnicmp(const WCHAR *a, const WCHAR *b, SIZE_T n);
SIZE_T vx_wcslen(const WCHAR *s);
SIZE_T vx_strlen(const char *s);
void   vx_wcscpyn(WCHAR *d, const WCHAR *s, SIZE_T cch);
void   vx_wcscatn(WCHAR *d, const WCHAR *s, SIZE_T cch);
void   vx_strcpyn(char *d, const char *s, SIZE_T cb);
int    vx_strcmp(const char *a, const char *b);
int    vx_wcscmp(const WCHAR *a, const WCHAR *b);
int    vx_stricmp(const char *a, const char *b);

#include "ntinternals.h"

#endif
