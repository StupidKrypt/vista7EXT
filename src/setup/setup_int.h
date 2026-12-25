/* setup_int.h - shared by the files of the setup program:
 *   vxsetup.c  the command line, and what installing and removing do
 *   wizard.c   the windows: the wizard, and the questions of the uninstall
 *   vxsetup.rc the wizard's pages */
#ifndef SETUP_INT_H
#define SETUP_INT_H
#include "../common/vx.h"
#include "../common/thisversion.h"
#include "resource.h"

#define VX_WIDE2(s) L##s
#define VX_WIDE(s)  VX_WIDE2(s)
#define VX_THIS_VERSION VX_WIDE(VX_VERSION)

/* what is being done, in words, for the window (NULL: nobody looks) */
typedef void (*say_fn)(HWND wnd, const WCHAR *what);
/* the restore point failed: go on without it? (NULL: yes) */
typedef BOOL (*rp_failed_fn)(HWND wnd, const WCHAR *why, BOOL uninstall);
typedef struct { HWND wnd; say_fn say; rp_failed_fn rp_failed; } ui_calls;

/* what payload_check found */
typedef struct {
    int checked;             /* files looked at */
    int bad;                 /* not as they should be (-1: could not look), of which */
    int gone, differ;        /* missing or blocked; another content */
    WCHAR names[1200];       /* the first four, one per line */
} payload_result;
BOOL payload_whole(void);                        /* this setup file is the one that was published */
BOOL payload_extract(const WCHAR *dest);
BOOL payload_self(payload_result *r);            /* FALSE: this setup file is gone or blocked */
void payload_check(const WCHAR *dir, payload_result *r);   /* the unpacked files; NULL: the installed ones */
void log_add(const char *line);                  /* a line for setup.log */

const WCHAR *defender_on(void);                  /* Microsoft's antivirus program, if it is watching files */

typedef struct {
    BOOL noauto, rp;         /* without the service; with a restore point */
    BOOL runtimes;           /* get Microsoft's newest runtimes too (runtimes_wanted) */
    BOOL rt_failed;          /* that did not work: no internet connection, usually */
    DWORD code;              /* install.cmd's exit code (0: done, 1: nothing changed, 2: some files
                              * could not be replaced); 4: given up at the restore point;
                              * 5: unpacking failed, nothing changed; 6: an unpacked file was taken
                              * away (an antivirus program), nothing changed; 9009: install.cmd not started */
    WCHAR line[300];         /* its summary line */
    int inuse;               /* files in use, replaced: the old copies go at the restart */
    BOOL noservice;          /* the service could not be set up or started */
    BOOL off;                /* VistaExt was switched off before this update, and stays off */
    BOOL rp_made;
    payload_result check;    /* of the last look */
} install_job;
void install_run(install_job *j, const ui_calls *ui);
BOOL runtimes_wanted(void);                      /* Vista, and they are not there yet */
BOOL install_changed(const install_job *j);      /* did it change anything? */

typedef struct {
    BOOL rp;
    int nprogs;              /* programs that need VistaExt, */
    WCHAR progs[1500];       /* their names */
    DWORD code;              /* 0: removed, 4: given up at the restore point */
    BOOL running;            /* not removed: a program it changed is running */
    int later;               /* files deleted when Windows restarts */
    BOOL rp_made;
} uninstall_job;
void uninstall_run(uninstall_job *j, const ui_calls *ui);

void vx_folder(WCHAR *out /* MAX_PATH */);        /* VistaExt's */
extern WCHAR g_log[MAX_PATH];                    /* setup.log */
extern BOOL g_existing;                          /* VistaExt is installed already */
extern WCHAR g_oldver[64];                       /* its version ("" if unknown) */
extern int g_cmp;                                /* it against this one: <0 older, 0 the same, >0 newer */

/* the windows */
int  wizard(BOOL noauto, BOOL runtimes, BOOL *uninstall, BOOL *rp); /* the exit code (4: cancelled); or the user chose Uninstall */
int  uninstall_window(uninstall_job *j);         /* asks, removes, tells; the exit code */
void setup_tell(const WCHAR *icon, const WCHAR *point, const WCHAR *text);
BOOL setup_ask(const WCHAR *point, const WCHAR *text, const WCHAR *yes);
void start_tray(void);
void request_restart(HWND parent);
#endif
