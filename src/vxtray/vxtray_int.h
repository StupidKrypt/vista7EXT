/* vxtray_int.h - shared by the tray program's files:
 *   vxtray.c    the icon, its menu, what they do, tips
 *   flyout.c    the small window a click on the icon opens
 *   version.c   the dialog for a custom Windows version
 *   run.c       vxtray /run: "Open with VistaExt"
 *   copydiag.c  "Copy diagnostics automatically": to a USB drive or a folder
 *   games.c     the warning when a game with an anti-cheat comes to the front
 *   marked.c    Vista: the question about a downloaded, signed program
 *   messages.c  message boxes of programs VistaExt follows, for the error reports */
#ifndef VXTRAY_INT_H
#define VXTRAY_INT_H
#include "../common/vx.h"

enum { IDM_TOGGLE = 100, IDM_REAL, IDM_CUSTOM, IDM_CENTER, IDM_LOG, IDM_AUTO, IDM_EXIT, IDM_SETUPS, IDM_DIAG, IDM_REPORTS, IDM_OPENREP, IDM_AUTOREG,
       IDM_COPYOFF, IDM_COPYDIR, IDM_COPYNOW, IDM_COPYGONE, IDM_COPYDRV = 150 /* + index of the drive */,
       IDM_VER0 = 200 /* + index into vx_osvers */ };

typedef struct {
    BOOL on, restart;           /* VistaExt is on; Windows must restart to finish a change */
    BOOL busy;                  /* a change is being made */
    DWORD waiting;              /* switched off while changed programs ran: put back once closed */
    WCHAR ver[40], label[80];   /* the version programs are told: its token, and in words */
} tray_state;

/* what is chosen in the flyout comes to <owner> as WM_COMMAND, IDM_... */
void flyout_toggle(HWND owner, const tray_state *s, const RECT *icon);
void flyout_update(const tray_state *s);
void flyout_close(void);
BOOL flyout_message(MSG *m);                                      /* its keyboard; TRUE: done */

BOOL custom_version(HWND owner, const WCHAR *now, WCHAR *tok /* 40 */);      /* FALSE: cancelled */
int  run_with_vistaext(void);
int  start_program(const WCHAR *file, const WCHAR *args, const WCHAR *verb);      /* like a double-click; 0: started */
int  marked_ask(const WCHAR *file);         /* marked.c: 1 the user said open it, -1 no, 0 leave the question to Windows */
int  start_file(void);                      /* vxtray /start <file> [arguments]: only that */
void watch_messages(void);
void game_front(HWND w);

/* copydiag.c */
#define ID_COPY   2                                               /* the icon window's timer for it */
#define WM_COPIED (WM_APP + 3)                                    /* a copy ended: lp for copy_done */
enum { COPY_NEW = 1, COPY_ARRIVED, COPY_NOW };                    /* why: something new, the drive came, the user asked */
void copy_init(HWND owner);
HMENU copy_menu(void);
BOOL copy_command(int cmd);                                       /* TRUE: it was one of that menu's */
HANDLE copy_watch(void);                                          /* to wait for (NULL: nothing); signalled: copy_changed */
void copy_changed(void);
void copy_arrived(void);
void copy_timer(void);
BOOL copy_done(LPARAM lp, WCHAR *text, DWORD cch, BOOL *bad);     /* TRUE: text is to be shown */
#endif
