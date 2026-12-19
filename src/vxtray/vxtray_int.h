/* vxtray_int.h - shared by the tray program's files:
 *   vxtray.c    the icon, its menu, what they do, tips
 *   flyout.c    the small window a click on the icon opens
 *   version.c   the dialog for a custom Windows version
 *   run.c       vxtray /run: "Open with VistaExt"
 *   messages.c  message boxes of programs VistaExt follows, for the error reports */
#ifndef VXTRAY_INT_H
#define VXTRAY_INT_H
#include "../common/vx.h"

enum { IDM_TOGGLE = 100, IDM_REAL, IDM_CUSTOM, IDM_CENTER, IDM_LOG, IDM_AUTO, IDM_EXIT, IDM_SETUPS, IDM_DIAG, IDM_REPORTS, IDM_OPENREP, IDM_AUTOREG,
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
void watch_messages(void);
#endif
