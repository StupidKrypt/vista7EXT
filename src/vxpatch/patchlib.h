/* patchlib.h - the library behind vxpatch, the service, VistaExt's window and
 * msifix: which programs need VistaExt, and setting them up. A program is only
 * registered; its file stays as it is. Where each part is: patch_int.h. */
#ifndef PATCHLIB_H
#define PATCHLIB_H
#include "../common/vx.h"

typedef void (*vxp_log_fn)(void *ctx, const WCHAR *line);

/* ---- looking at programs and setting them up (imports.c, folders.c) ------------- */
#define VXP_FORCE     0x1   /* load kernelvx even if nothing is missing (needed for
                               the Windows version setting and extra arguments) */
#define VXP_DRYRUN    0x2   /* report only, change nothing */
#define VXP_REWRITE   0x4   /* write the switched imports into the file itself, without a copy: only for
                               files nobody starts (msifix, the tests under Wine) */
#define VXP_QUIET     0x8   /* only log files that need or got changes */
#define VXP_LAYER     0x10  /* a Windows version setting is in effect: version.dll
                               imports go to versvx in every file (programs that
                               read kernel32's file version) */
#define VXP_REGALL    0x40  /* register every program file, also one that needs
                               nothing itself (a DLL next to it does) */
/* what a registration says: one of these, or none (the service did it by itself) */
#define VXP_SETUP     0x80  /* a setup program: its new helper programs are told the same version */
#define VXP_USER      0x100 /* the user chose this program (right-click, VistaExt's
                               window, vxpatch): never taken back because it would run without */
#define VXP_WATCH     0x200 /* only the programs it starts are watched (a setup that
                               runs by itself): vxload changes nothing of it */

typedef struct {
    int files;        /* PE files looked at */
    int patched;      /* programs set up (with VXP_DRYRUN: files that need VistaExt) */
    int failed;       /* files that could not be read, programs that could not be set up */
    int unsupported;  /* functions still missing after VistaExt */
} vxp_stats;

/* 1: set up (or would be), 0: nothing to do, -1: error */
int  vxp_process_file(const WCHAR *path, DWORD flags, vxp_log_fn log, void *ctx, vxp_stats *st);
/* every .exe and .dll in dir and below: how many of them (as above) */
int  vxp_process_dir(const WCHAR *dir, DWORD flags, vxp_log_fn log, void *ctx, vxp_stats *st);
/* does anything in the folder of this program, or below, need VistaExt? */
BOOL vxp_folder_needs(const WCHAR *file);
/* empty the cache of DLL exports (the service: after each piece of work) */
void vxp_cache_flush(void);

/* ---- does it run without VistaExt? (native.c) ------------------------------------ */
/* Its header, and every function that it and the DLLs it loads at start (from
 * its own folder) import, not counting imports loaded on demand (programs check
 * those first) or VistaExt's own files. FALSE: why[] says what is missing. A
 * program that runs by itself is never set up automatically. */
BOOL vxp_runs_natively(const WCHAR *exe, WCHAR *why, SIZE_T cch);
/* For setups: does it have a sentence ready that says it needs Windows 10 or 11
 * ("Spotify requires Windows 10 or later...")? text[] gets it. */
BOOL vxp_asks_for_ten(const WCHAR *exe, WCHAR *text, SIZE_T cch);
BOOL vxp_mozilla_setup(const WCHAR *exe);    /* Firefox's, Thunderbird's: refuses everything before Windows 10 */
BOOL vxp_omaha_setup(const WCHAR *exe);      /* Omaha's online setup (Brave's): its server goes by the version */

/* ---- lists to save (usage.c) ------------------------------------------------------- */
/* Everything that a program, or each program and DLL in a folder and below, uses of
 * Windows: how, what for, and who has it: Windows, VistaExt, nobody. As text in
 * <out>, and as a table beside it (.csv). Only reads. step: told each file's name. */
typedef struct { int files, uses, windows, vistaext, missing, at_start; } vxp_uses;
BOOL vxp_uses_list(const WCHAR *path, const WCHAR *out, vxp_log_fn step, void *ctx, vxp_uses *u);
/* every documented function of Windows that this Windows lacks with VistaExt, too: how many, or -1 */
int  vxp_lacks_list(const WCHAR *out);

/* ---- the settings a program needs (recommend.c) ---------------------------------- */
/* Chromium and Electron programs are given these arguments (no graphics card). */
#define VXP_CHROMIUM_ARGS VX_CHROMIUM_ARGS                  /* (vx.h) */
/* The setting (layer string) for a program or a folder; "": none needed.
 * TRUE: it is a Chromium or Electron program. */
BOOL vxp_recommend(const WCHAR *path, WCHAR *layer, SIZE_T cch);
/* the setting of a program of the list in known.h (by its file name), or NULL */
const WCHAR *vxp_known(const WCHAR *path);
/* the flags above that a setting needs */
DWORD vxp_flags_for_layer(const WCHAR *layer);

/* ---- the registered programs (register.c) ---------------------------------------- */
/* One change at a time on this PC: the service (switching, scanning), VistaExt's
 * window and vxpatch all take this before they change programs, so that none
 * is changed while VistaExt is being switched off, or twice at once. FALSE:
 * not free within <ms>. A thread that has it may take it again; every TRUE
 * needs a vxp_work_end. (Without administrator rights there is nothing to
 * wait for: TRUE.) */
BOOL vxp_work_begin(DWORD ms);
void vxp_work_end(void);

BOOL vxp_enabled(void);                          /* the on/off switch (HKLM\SOFTWARE\VistaExt "Enabled") */
BOOL vxp_memory_available(void);                 /* vxload.dll is installed */
BOOL vxp_memory_registered(const WCHAR *path);
BOOL vxp_memory_setup(const WCHAR *path);        /* ... as a setup that runs with VistaExt (not only watched) */
BOOL vxp_user_registered(const WCHAR *path);     /* ... by the user's choice (VXP_USER) */
/* A registered program's file may be another one now: vxrun starts it if its
 * header needs that. TRUE: that is new. */
BOOL vxp_renew_start(const WCHAR *path);
/* A new program in Downloads or on the Desktop, until the service has looked
 * at it: a start goes through vxrun, which has it looked at first (register.c) */
void vxp_arrive(const WCHAR *path, BOOL on);
BOOL vxp_arriving(const WCHAR *path);
void vxp_sweep(void);        /* entries of VistaExt's that nothing lists any more */
void vxp_arrivals_end(void);
void vxp_redists(BOOL on);                      /* Vista: vxrun answers for Microsoft's newest Visual C++ setups */
BOOL vxp_is_runner(const WCHAR *image);          /* VistaExt's vxrun.exe or vxrunc.exe */
/* what Windows is told about every registered program, on or off */
int  vxp_memory_switch(BOOL on, vxp_log_fn log, void *ctx);

BOOL vxp_windows_name(const WCHAR *name);        /* Windows has a program of this file name: never registered */
BOOL vxp_is_program(const WCHAR *path);          /* .exe, or the .tmp an Inno Setup setup starts */
BOOL vxp_same_setup(const WCHAR *a, const WCHAR *b);   /* a setup and the copy or second half it unpacked */
/* Squirrel's Update.exe: registered to be watched before it is there */
BOOL vxp_expected(const WCHAR *path);
void vxp_expect_squirrel(const WCHAR *local_appdata);

/* ---- undoing it (putback.c, folders.c) ------------------------------------------- */
/* The program is no longer set up, and a file that an earlier version changed is
 * put back. 1: undone, 0: there was nothing, -1: it could not be. */
int  vxp_restore_file(const WCHAR *path, vxp_log_fn log, void *ctx);
/* VistaExt up to 1.4 changed files and kept the original as <file>.vxorig. Puts
 * that back: 1. 0: there was none, or the program was updated or removed since
 * (then the outdated original is deleted); -1: the file cannot be replaced now
 * (the program runs). */
int  vxp_original_back(const WCHAR *path, vxp_log_fn log, void *ctx);
void vxp_unlist_patched(const WCHAR *path);      /* off the list of such files */
/* everything in dir and below; *failed (may be NULL): how many could not be */
int  vxp_restore_dir(const WCHAR *dir, vxp_log_fn log, void *ctx, int *failed);
/* Everything on this PC (uninstall). If any changed file is in use, nothing is
 * undone and *failed is their number. */
int  vxp_restore_all(vxp_log_fn log, void *ctx, int *failed);
/* a program that was removed: its registration, original, list entry, setting */
int  vxp_forget(const WCHAR *path, vxp_log_fn log, void *ctx);
/* what a program is to run with when it is set up now: its saved setting (key: as
 * vx_lookup_layer wants it), or, without one or after "undo", the recommended one */
void vxp_layer_for_setup(const WCHAR *key, const WCHAR *path, WCHAR *layer, SIZE_T cch);
/* ... every one whose file or folder no longer exists */
int  vxp_cleanup_missing(vxp_log_fn log, void *ctx);

/* ---- VistaExt in Explorer (explorer.c) ------------------------------------------- */
/* The right-click entries and .msi double-click (dir: VistaExt's tool folder, with
 * a trailing backslash); off puts the .msi command found before back. */
void vxp_shell_entries(BOOL on, const WCHAR *dir);
/* "Open with VistaExt" (the service, for the tray program's "/run"; and
 * VistaExt's window, as administrator, where that is not possible): sets one
 * program up because the user asked for it, whether or not it seems to need
 * it. setup: it is a setup program. Does not start it. */
enum { VXP_OPEN_READY, VXP_OPEN_FAILED, VXP_OPEN_NOT_PROGRAM, VXP_OPEN_64BIT, VXP_OPEN_WINDOWS, VXP_OPEN_OFF,
       VXP_OPEN_SAME_NAME };
int  vxp_open_with(const WCHAR *exe, BOOL setup);
BOOL vxp_for_arm(const WCHAR *path);            /* made for ARM: never runs here */
BOOL vxp_wrong_bits(const WCHAR *path);          /* a 64-bit program on 32-bit Windows: nothing can make it run */

/* ---- paths and rights (pefile.c) -------------------------------------------------- */
/* the full path with long names, the one spelling programs are registered
 * under (Temp is often handed out as C:\Users\ADMINI~1\...); out: MAX_PATH */
BOOL vxp_full_path(const WCHAR *path, WCHAR *out);
BOOL vxp_off_limits(const WCHAR *path);          /* Windows' own folder or a whole drive: not to be changed */
/* stop / resume impersonating a user on this thread (the service) */
HANDLE vxp_unimpersonate(void);
void vxp_reimpersonate(HANDLE token);

#endif
