/* VistaExt patch library: checks a program's imports against this Windows
 * and points the ones that need it at the VistaExt companion DLLs. */
#ifndef PATCHLIB_H
#define PATCHLIB_H
#include "../common/vx.h"

#define VXP_FORCE     0x1   /* load kernelvx even if nothing is missing (needed for
                               the Windows version setting and extra arguments) */
#define VXP_DRYRUN    0x2   /* report only, change nothing */
#define VXP_NOBACKUP  0x4   /* do not keep a .vxorig copy (used for temp files) */
#define VXP_QUIET     0x8   /* only log files that need or got changes */
#define VXP_MEMORY    0x20  /* in-memory mode: the program's imports are redirected while it
                               loads (vxload.dll), its files are not rewritten. One whose header
                               asks for a newer Windows is started by vxrun (only a program called
                               like one of Windows' still has its header lowered on disk) */
#define VXP_REGALL    0x40  /* in-memory mode: register every program file, also one that needs
                               nothing itself (a DLL next to it does) */
#define VXP_SETUP     0x80  /* in-memory mode: registered as a setup program (its new helper
                               programs are told the same version, see vxauto) */
#define VXP_USER      0x100 /* in-memory mode: the user chose this program (right-click, VistaExt's
                               window, vxpatch): never taken back because it would run without */
#define VXP_WATCH     0x200 /* in-memory mode: registered only to watch the programs it starts
                               (a setup that runs by itself): vxload changes nothing of it */
#define VXP_LAYER     0x10  /* a Windows version setting is in effect: version.dll
                               imports go to versvx in every file (programs that
                               read kernel32's file version) */

typedef void (*vxp_log_fn)(void *ctx, const WCHAR *line);

typedef struct {
    int files;        /* PE files looked at */
    int patched;      /* files changed (or that would be, with VXP_DRYRUN) */
    int failed;       /* files that could not be read or written */
    int unsupported;  /* functions still missing after VistaExt */
} vxp_stats;

/* Returns 1 if patched, 0 if nothing to do, -1 on error. */
int  vxp_process_file(const WCHAR *path, DWORD flags, vxp_log_fn log, void *ctx, vxp_stats *st);
/* Every .exe and .dll under dir (recursive). Returns number patched. */
int  vxp_process_dir(const WCHAR *dir, DWORD flags, vxp_log_fn log, void *ctx, vxp_stats *st);
/* Put back the original from <file>.vxorig. Returns 1 if restored, 0 if
 * there was nothing to restore (no backup, or the program was updated or
 * removed since it was patched: then the outdated backup is deleted), -1 if
 * the file could not be replaced (program running?). */
int  vxp_restore_file(const WCHAR *path, vxp_log_fn log, void *ctx);
/* Every .vxorig under dir. Returns the number restored; *failed (optional)
 * gets the number that could not be. */
int  vxp_restore_dir(const WCHAR *dir, vxp_log_fn log, void *ctx, int *failed);
BOOL vxp_has_backup(const WCHAR *path);
/* Restore every file VistaExt has patched on this PC (uninstall). If any of
 * them is in use, none is restored and *failed gets their number; files that
 * still cannot be restored stay listed and are counted in *failed. */
/* One change at a time on this PC: the service (switching, scanning), VistaExt's
 * window and vxpatch all take this before they change programs, so that none
 * is changed while VistaExt is being switched off, or twice at once. FALSE:
 * not free within <ms>. A thread that has it may take it again; every TRUE
 * needs a vxp_work_end. (Without administrator rights there is nothing to
 * wait for: TRUE.) */
BOOL vxp_work_begin(DWORD ms);
void vxp_work_end(void);
/* Windows' own folder or a whole drive: not to be changed */
/* the full path with long names, the one spelling programs are registered
 * under (Temp is often handed out as C:\Users\ADMINI~1\...); out: MAX_PATH */
BOOL vxp_full_path(const WCHAR *path, WCHAR *out);
BOOL vxp_off_limits(const WCHAR *path);
int  vxp_restore_all(vxp_log_fn log, void *ctx, int *failed);

/* Recommended setting (layer string) for a program file or folder: Chromium
 * and Electron programs get "WIN10 ARGS:<VXP_CHROMIUM_ARGS>", programs whose
 * header requires Windows 10 get "WIN10", others "". Returns TRUE if the
 * folder is a Chromium/Electron program. */
/* "=1": Chromium only looks whether the switch is there. Electron's
 * app.enableSandbox(), which Slack and others call, takes the plain form away
 * again (RemoveNoSandboxSwitch, electron_api_app.cc) when Chromium has already
 * started without the sandbox's desktop, and the program crashes; this one stays. */
#define VXP_CHROMIUM_ARGS L"--no-sandbox=1 --disable-gpu --disable-gpu-compositing"
BOOL vxp_recommend(const WCHAR *path, WCHAR *layer, SIZE_T cch);
DWORD vxp_flags_for_layer(const WCHAR *layer);
/* stop / resume impersonating a user on this thread (vxauto) */
HANDLE vxp_unimpersonate(void);
/* in-memory mode: is vxload.dll installed; the mode to use by default
 * (VXP_MEMORY unless HKLM\SOFTWARE\VistaExt\Mode = "file"); is this
 * program registered */
BOOL  vxp_memory_available(void);
DWORD vxp_default_mode(void);
BOOL  vxp_memory_registered(const WCHAR *path);
BOOL  vxp_renew_start(const WCHAR *path, BOOL dry);   /* a registered program's file may be a new one: is
                                                         it started by vxrun now? TRUE: changed, or would be */
BOOL  vxp_is_program(const WCHAR *path);         /* .exe, or the .tmp an Inno Setup setup starts */
BOOL  vxp_same_setup(const WCHAR *a, const WCHAR *b);   /* a setup and the copy or second half it unpacked */
BOOL  vxp_memory_setup(const WCHAR *path);       /* a setup that runs with VistaExt (not one only watched) */
BOOL  vxp_expected(const WCHAR *path);
void  vxp_expect_squirrel(const WCHAR *local_appdata);
BOOL  vxp_folder_needs(const WCHAR *file);
/* Can this program start on this Windows without VistaExt? Its header, and
 * every function it and the DLLs it loads at start (from its own folder)
 * import, not counting imports loaded on demand (delay-loaded: programs
 * check those first) or VistaExt's own files. FALSE: why[] says what is
 * missing. A program that runs by itself is never changed automatically. */
BOOL  vxp_runs_natively(const WCHAR *exe, WCHAR *why, SIZE_T cch);
/* For setups: does it have a sentence ready that says it needs Windows 10 or 11
 * ("Spotify requires Windows 10 or later...")? text[] gets it. */
BOOL  vxp_asks_for_ten(const WCHAR *exe, WCHAR *text, SIZE_T cch);
/* registered for the in-memory mode by the user's choice (VXP_USER) */
BOOL  vxp_user_registered(const WCHAR *path);
/* the mode for this program or folder (file mode for sandboxed Gecko programs) */
DWORD vxp_mode_for(const WCHAR *path);
void vxp_reimpersonate(HANDLE token);
/* Explorer entries and .msi double-click (dir: VistaExt's tool folder, with a
 * trailing backslash); off puts the .msi command found before back */
void vxp_shell_entries(BOOL on, const WCHAR *dir);
/* "Open with VistaExt" (the service, for the tray program's "/run"; and
 * VistaExt's window, as administrator, where that is not possible): sets one
 * program up because the user asked for it, whether or not it seems to need
 * it. setup: it is a setup program. Does not start it. */
enum { VXP_OPEN_READY, VXP_OPEN_FAILED, VXP_OPEN_NOT_PROGRAM, VXP_OPEN_64BIT, VXP_OPEN_WINDOWS, VXP_OPEN_OFF };
int  vxp_open_with(const WCHAR *exe, BOOL setup);
/* a 64-bit program on 32-bit Windows: nothing can make it run */
BOOL vxp_wrong_bits(const WCHAR *path);
/* the on/off switch (HKLM\SOFTWARE\VistaExt "Enabled") */
BOOL vxp_enabled(void);
/* Image File Execution Options for every registered program, on or off */
int  vxp_memory_switch(BOOL on, vxp_log_fn log, void *ctx);
/* Windows has a program of this file name (never registered by name) */
BOOL vxp_windows_name(const WCHAR *name);
/* empty the cache of DLL exports (the service: after each piece of work) */
void vxp_cache_flush(void);
/* a removed program: its registration, backup, list entry and setting */
int  vxp_forget(const WCHAR *path, vxp_log_fn log, void *ctx);
/* every list entry whose file or folder no longer exists */
int  vxp_cleanup_missing(vxp_log_fn log, void *ctx);
/* the patched files, as "a\0b\0\0" (returns how many) */
int  vxp_patched_list(WCHAR *buf, DWORD cch);
void vxp_unlist_patched(const WCHAR *path);

#endif
