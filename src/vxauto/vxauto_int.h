/* vxauto_int.h - what the service's files share:
 *   vxauto.c       the command line, the service itself
 *   watch.c        the folders where programs appear, and what waits to be looked at
 *   programs.c     looking at a program and setting it up
 *   places.c       folders: which is "the program", whose is it, what is left alone
 *   signer.c       is a program Microsoft's own?
 *   state.c        settings and lists in the registry
 *   switch.c       VistaExt on and off, its files in Windows' folders
 *   msiservice.c   Windows Installer may make symbolic links
 *   earlier.c      putting right what earlier versions left behind
 *   pipe.c         requests of the tray icon and of programs VistaExt runs
 *   remove.c       removing VistaExt
 *   log.c          VistaExt.log
 *   events.c       Windows' own error reports (its event log), as they come
 *   reports.c      automatic error reports: following programs, deciding
 *   reportfile.c   automatic error reports: what a report contains */
#ifndef VXAUTO_INT_H
#define VXAUTO_INT_H
#include "../vxpatch/patchlib.h"
#include "../common/windir.h"
#include "../common/diag.h"

#define VX_REG_MEMORY_LIST  VX_REG_ROOT L"\\Memory"
/* written by VistaExt up to 1.4: the files it changed, and those it had put
 * back when it was switched off (earlier.c) */
#define VX_REG_PATCHED_LIST VX_REG_ROOT L"\\Patched"
#define VX_REG_REPATCH      VX_REG_ROOT L"\\Repatch"

/* a watched folder. local: in a user's profile (work there as that user);
 * loose: single setup files, not program folders. Each is allocated once and
 * never moves (watchers and queued files keep pointers to it). */
typedef struct {
    WCHAR path[MAX_PATH], profile[MAX_PATH];
    BOOL local, loose;
    volatile LONG dead;       /* no longer watched (removed, or its disk is gone) */
    HANDLE dir, ev;           /* the watcher's: folder handle, completion event */
    OVERLAPPED ov;
    DWORD *buf;
} root;

/* ---- vxauto.c ---- */
#define SVC_NAME L"VistaExtAuto"
extern HANDLE g_stop;                       /* signalled: the service stops */
extern SERVICE_STATUS_HANDLE g_ssh;         /* NULL: run from the command line */
BOOL is_elevated(void);
int install_service(BOOL on);

/* ---- log.c ---- */
extern WCHAR g_logpath[MAX_PATH];
void log_init(const WCHAR *dir);
void logw(const WCHAR *line);               /* a line in VistaExt.log */
void logf(const WCHAR *fmt, ...);           /* (1000 characters at most, like wsprintf) */
void decided(const WCHAR *fmt, ...);        /* and in the diagnostics folder's decisions.log */
void log_cb(void *ctx, const WCHAR *line);  /* logw for patchlib */
void log_close(void);                       /* until the next line */

/* ---- state.c ---- */
BOOL auto_on(void);                         /* new programs are set up by themselves */
BOOL version_told(void);                    /* programs are told another Windows version */
BOOL setups_on(void);                       /* ... setups that run as they are, too */
BOOL stopping(void);
void signed_out(DWORD session);              /* the service heard that a user signed out */
BOOL signed_out_lately(DWORD session);       /* ... of this session, in the last minute */
void lock(void);                            /* one at a time changes something (other processes, too) */
void unlock(void);
void reg_failed(LONG e, const WCHAR *key, const WCHAR *name);
void set_dword(const WCHAR *name, DWORD v); /* HKLM\SOFTWARE\VistaExt */
void set_reports(BOOL on);
void set_setups(BOOL on);
void set_auto(BOOL on);
void set_gpu(BOOL on);
int set_version(const WCHAR *tok);
int reset_defaults(void);
void need_restart(void);
BOOL restart_needed(void);
void status_text(WCHAR *out, SIZE_T cch);
/* a list in the registry (Memory, Patched), as "a\0b\0\0"; NULL: no memory.
 * The caller frees it. */
WCHAR *list_entries(const WCHAR *key);
int list_count(const WCHAR *key);
BOOL memory_data(const WCHAR *path, WCHAR *data, DWORD cch);
BOOL is_setup_registration(const WCHAR *path);

/* ---- places.c ---- */
#define PACKAGES L"VistaExt Apps"            /* in Program Files: what msifix made of .msix packages (msix.c) */
#define MAXROOTS 4096
extern root *g_roots[MAXROOTS];
extern volatile LONG g_nroots;
void find_roots(void);
void find_session_roots(void);
const root *root_of(const WCHAR *dir);
BOOL app_folder(const root *r, const WCHAR *rel, WCHAR *out);
BOOL probe_rel(WCHAR *rel, const WCHAR *pre, const WCHAR *name);
HANDLE user_token(const root *r);
BOOL is_off(const WCHAR *path, BOOL dir);
BOOL is_game_dir(const WCHAR *dir, const WCHAR *name);
BOOL in_game_dir(const WCHAR *dir);
BOOL user_chose(const WCHAR *path);         /* registered by the user (Meta "manual"), or in a folder they registered */
BOOL is_link(const WCHAR *path);
BOOL system_place(const WCHAR *path);
BOOL is_exe_path(const WCHAR *path);
BOOL is_pe_name(const WCHAR *path, SIZE_T len);
const WCHAR *base_name(const WCHAR *path);
void file_dir(const WCHAR *path, WCHAR *dir);
BOOL under(const WCHAR *path, const WCHAR *dir);
void tool_dir(WCHAR *out);                  /* VistaExt's own folder */

/* ---- signer.c ---- */
BOOL by_microsoft(const WCHAR *path);
BOOL microsoft_component(const WCHAR *path);   /* Microsoft's, and a part of Windows or a runtime */
BOOL windows_update_part(const WCHAR *path);

/* ---- programs.c ---- */
/* who is about to start the program: a setup VistaExt runs or watches; a setup
 * it runs, which unpacked a copy or its second half (WiX, Inno); any other
 * program it runs */
enum { FROM_NONE, FROM_SETUP, FROM_ITSELF, FROM_PROGRAM };
/* 1: VistaExt runs it (now, or already), 0: it runs as it is, -1: refused.
 * waited_for: a program waits for the answer (PREPARE) */
int handle_single(const WCHAR *path, const WCHAR *why, int from, BOOL waited_for);
void new_file(const WCHAR *path, const root *r);
/* one program folder; FALSE: try again later */
BOOL make_compatible(const WCHAR *dir, BOOL early, DWORD *saved);
BOOL still_written(const WCHAR *path);
BOOL nsis_uninstaller(const WCHAR *path);
int open_with(HANDLE pipe, const WCHAR *given);
BOOL set_up_by_loader(const WCHAR *path, HANDLE user);       /* one whose own DLL Windows could not load */
BOOL set_up_after_all(const WCHAR *path, HANDLE user, BOOL refused);       /* a watched setup that needs VistaExt */
BOOL tell_real(const WCHAR *path, HANDLE user);     /* it said it is made for older Windows than it was told */
BOOL tell_newer(const WCHAR *path, HANDLE user, int need, BOOL setup);     /* it said it needs Windows 10 or 11 (1: a newer one) */
BOOL said_too_old(const WCHAR *exe, const WCHAR *text, HANDLE user);       /* reports.c: its words refuse this Windows */
BOOL set_up_failed(const WCHAR *path, HANDLE user);           /* a program that could not start: looked at, as its user */

/* ---- watch.c ---- */
extern HANDLE g_work;
void watch_init(void);
void watch_new(HANDLE *th, int *nth, int maxth);
DWORD WINAPI worker(LPVOID unused);          /* the thread that looks at what is queued */
void scan_all(void);
void early_look(BOOL now);
BOOL grow(void **list, int n, int *cap, SIZE_T item, int limit, const WCHAR *what);
/* a setup has ended: the program folders it changed are looked at now, not
 * after 20 quiet seconds, because the user starts the program next */
void folders_due_now(void);
/* is a program of this name in a folder that waits to be looked at (which is done now)? */
BOOL program_waits(const WCHAR *name);

/* ---- switch.c ---- */
BOOL do_switch(BOOL on, BOOL quiet_if_done); /* TRUE: a restart finishes it */
void reconcile(void);                        /* at start: finish a switch that was interrupted */

/* ---- msiservice.c ---- */
void installer_links(BOOL on);               /* Vista, 7: Windows Installer may make symbolic links */
int tidy(void);
WCHAR *installed_list(void);                 /* the files in Windows' folders, as "a\0b\0\0" */
BOOL has_marker(const WCHAR *path);          /* the file is VistaExt's */
void off_name(const WCHAR *path, WCHAR *out);

/* ---- earlier.c ---- */
extern DWORD g_back_wait;
int put_back_earlier(void);
void set_up_put_back(void);
int review(void);
void review_if_due(void);

/* ---- pipe.c ---- */
DWORD WINAPI pipe_server(LPVOID unused);     /* a thread of the service */
BOOL pipe_busy(void);                        /* is a request being served? */
BOOL client_runs_with_vistaext(HANDLE pipe);

/* ---- remove.c ---- */
int remove_all(void);

/* ---- events.c ---- */
DWORD WINAPI event_watch(LPVOID unused);    /* a thread of the service */

/* ---- reports.c ---- */
BOOL reports_on(void);
void reports_clean(void);
void reports_start(void);
void reports_stop(void);
/* a request of the error reports; FALSE: not one */
BOOL reports_request(HANDLE pipe, const WCHAR *req, const WCHAR *arg, WCHAR *rep, SIZE_T cch);
/* Windows' event log said something: about the program <app> ("" for an
 * installation by Windows Installer); path: its full path if VistaExt runs
 * one of that name; cannot_start: it is about a start that failed */
void reports_event(const WCHAR *app, const WCHAR *path, const WCHAR *text, BOOL cannot_start);
#endif
