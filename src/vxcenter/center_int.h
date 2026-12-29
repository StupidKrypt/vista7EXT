/* center_int.h - shared by the files of VistaExt's window:
 *   vxcenter.c  the command line: /register, /unregister, /run, or the window
 *   window.c    the window
 *   store.c     its "Get a Store app"
 *   jobs.c      checking a program, setting it up, undoing that */
#ifndef CENTER_INT_H
#define CENTER_INT_H
#include "../vxpatch/patchlib.h"

enum { OP_CHECK, OP_APPLY, OP_UNDO, OP_USES, OP_LACKS };      /* (the last two: a list to save, usage.c) */

typedef struct {
    int op;
    BOOL isdir;
    WCHAR path[MAX_PATH], key[MAX_PATH], layer[600];
    vxp_stats st;
    int restored, failed;
    WCHAR out[MAX_PATH];    /* OP_USES, OP_LACKS: the list */
    vxp_uses uses;
    int lacks;              /* (-1: the list could not be made) */
    BOOL cancelled;         /* the user said no to the administrator question */
} job;

void job_do(job *j, vxp_log_fn log, void *ctx);         /* here and now */
void job_as_admin(job *j, HWND wnd);                    /* by this program, run as administrator (waits) */
BOOL job_message(const COPYDATASTRUCT *cd, vxp_log_fn log, void *ctx);     /* what that one sends */
int  job_child(void);                                   /* "vxcenter /job ..." */

enum { OPEN_PATH, OPEN_USES, OPEN_STORE };             /* a program; asking at once where to save what it uses; "Get a Store app" */
int  center_window(const WCHAR *path, int open, int show);
void store_window(HWND owner, const WCHAR *words);
BOOL read_shortcut(const WCHAR *lnk, WCHAR *target, WCHAR *args, int cargs, WCHAR *dir);
BOOL ends_with_i(const WCHAR *s, const WCHAR *end);
#endif
