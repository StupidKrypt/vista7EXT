/* reports.h - shared by reports.c and reportfile.c */
#ifndef VX_REPORTS_H
#define VX_REPORTS_H
#include "vxauto_int.h"
#include "../common/crashcodes.h"

/* a program that is followed */
typedef struct proc {
    struct proc *next, *parent;     /* parent: the followed program that started it, if any */
    DWORD pid, session;
    HANDLE h, wait, token;
    const vx_watch *block;          /* what kernelvx notes in it (shared memory; the program can write it) */
    ULONGLONG started, ended_at;    /* FILETIMEs (UTC) */
    DWORD tend;                     /* GetTickCount when it ended */
    DWORD tcrash;                   /* and when its crash had been looked at */
    volatile LONG ended;
    int users;                      /* threads working with it outside the lock */
    WCHAR kind;                     /* w watched only, s setup, m run, c child of one, i a package (.msi) */
    BOOL gui, is64;
    BOOL noted;                     /* its start is in programs.log */
    BOOL judged;                    /* its end has been looked at: nothing changes any more */
    BOOL over;                      /* it crashed as often as reports are made for it already */
    BOOL crashed;                   /* it said it was crashing */
    BOOL again;                     /* it needed VistaExt, which it was not run with: it is now */
    BOOL window;                    /* VistaExt's crash window is shown for it */
    DWORD code;                     /* exit code */
    WCHAR exe[MAX_PATH];
    WCHAR dir[MAX_PATH];            /* its report */
    WCHAR log[MAX_PATH];            /* its own log file, where it is known (a package) */
    WCHAR cmd[900];
    WCHAR said[2000];               /* message boxes it showed */
    BOOL refused;                   /* one of them says that it does not want this Windows */
    BOOL wordless;                  /* one of them had a caption and buttons, and no words */
} proc;

#define IS_SETUP(p) ((p)->kind == 's' || (p)->kind == 'w' || (p)->kind == 'i')

/* why there is a report */
enum { WHY_NONE, WHY_CRASH, WHY_NO_START, WHY_SETUP, WHY_EARLY };

HANDLE starting_token(const proc *p);       /* one a helper program can start with (the caller closes it) */

/* a text that grows */
typedef struct { WCHAR *p; SIZE_T n, cap; } text;
void t_add(text *t, const WCHAR *s);
void t_command(text *t, const WCHAR *cmd);
void t_f(text *t, const WCHAR *fmt, ...);   /* (1000 characters at most) */
void t_free(text *t);

ULONGLONG now_ft(void);
void time_text(ULONGLONG ft, WCHAR *out /* 24 */, const WCHAR *form);

/* ---- reportfile.c ---- */
BOOL report_folder(proc *p);                /* makes p->dir (FALSE: cannot) */
void report_dump(proc *p, DWORD tid, ULONG_PTR ep);
/* tree: the process tree as text; events: Windows' own words; short: one
 * sentence for the balloon */
void report_write(proc *p, int why, const WCHAR *tree, const WCHAR *events, WCHAR *sentence, SIZE_T cch);
void report_drop(proc *p);                  /* it was none after all */
void report_append(const WCHAR *dir, const WCHAR *text);
void report_tidy(void);                     /* the oldest go */
void pe_kind(const WCHAR *exe, BOOL *gui, BOOL *is64);
#endif
