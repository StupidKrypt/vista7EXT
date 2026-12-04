/* vxauto_int.h - what the service's files share:
 *   vxauto.c       the service: new programs, setups, the switch, the pipe
 *   events.c       Windows' own error reports (its event log), as they come
 *   reports.c      automatic error reports: following programs, deciding
 *   reportfile.c   automatic error reports: what a report contains */
#ifndef VXAUTO_INT_H
#define VXAUTO_INT_H
#include "../vxpatch/patchlib.h"
#include "../common/diag.h"

/* ---- vxauto.c ---- */
extern HANDLE g_stop;                       /* signalled: the service stops */
void logw(const WCHAR *line);               /* a line in VistaExt.log */
void logf(const WCHAR *fmt, ...);           /* (1000 characters at most, like wsprintf) */
void decided(const WCHAR *fmt, ...);        /* and in the diagnostics folder's decisions.log */
extern WCHAR g_logpath[MAX_PATH];
const WCHAR *base_name(const WCHAR *path);
void file_dir(const WCHAR *path, WCHAR *dir);
BOOL under(const WCHAR *path, const WCHAR *dir);
void tool_dir(WCHAR *out);                  /* VistaExt's own folder */
void set_dword(const WCHAR *name, DWORD v); /* HKLM\SOFTWARE\VistaExt */
/* a list in the registry (Memory, Patched), as "a\0b\0\0"; NULL: no memory.
 * The caller frees it. */
WCHAR *list_entries(const WCHAR *key);
BOOL client_runs_with_vistaext(HANDLE pipe);
/* a setup has ended: the program folders it changed are looked at now, not
 * after 20 quiet seconds, because the user starts the program next */
void folders_due_now(void);
/* is a program of this name in a folder that waits to be looked at (which is done now)? */
BOOL program_waits(const WCHAR *name);
BOOL set_up_by_loader(const WCHAR *path, HANDLE user);       /* one whose own DLL Windows could not load */
BOOL set_up_after_all(const WCHAR *path, HANDLE user, BOOL refused);       /* a watched setup that needs VistaExt */
BOOL set_up_failed(const WCHAR *path, HANDLE user);           /* a program that could not start: looked at, as its user */
#define VX_REG_PATCHED_LIST VX_REG_ROOT L"\\Patched"
#define VX_REG_MEMORY_LIST  VX_REG_ROOT L"\\Memory"

/* ---- events.c ---- */
DWORD WINAPI event_watch(LPVOID unused);    /* a thread of the service */

/* ---- reports.c ---- */
BOOL reports_on(void);
void reports_start(void);
void reports_stop(void);
/* a request of the error reports; FALSE: not one */
BOOL reports_request(HANDLE pipe, const WCHAR *req, const WCHAR *arg, WCHAR *rep, SIZE_T cch);
/* Windows' event log said something: about the program <app> ("" for an
 * installation by Windows Installer); path: its full path if VistaExt runs
 * one of that name; cannot_start: it is about a start that failed */
void reports_event(const WCHAR *app, const WCHAR *path, const WCHAR *text, BOOL cannot_start);
#endif
