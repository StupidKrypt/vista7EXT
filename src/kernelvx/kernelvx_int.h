/* kernelvx_int.h - what kernelvx's files share:
 *   main.c       the start: is this a program VistaExt runs, and with which settings?
 *   version.c    the Windows version it is told
 *   modules.c    GetProcAddress and loading DLLs: what Windows lacks comes from VistaExt
 *   process.c    starting processes
 *   watch.c      what is known about the program when it goes wrong
 * and the functions these Windows lack, or have with less in them:
 *   vt.c (Windows 10's screen codes), absent.c (app packages, pseudo consoles), file.c, handle.c, locale.c, memory.c, vmem.c,
 *   path.c, pool.c, power.c, synch.c, sysinfo.c, thread.c, threadinfo.c, xstate.c */
#ifndef KERNELVX_INT_H
#define KERNELVX_INT_H
#include "../common/vx.h"

extern vx_layer g_layer;                    /* the program's settings (main.c) */
extern BOOL g_gecko;                       /* a Gecko program: Firefox, Thunderbird (main.c) */
void apply_version(void);                /* version.c: g_layer's, for every DLL of the process */
BOOL own_dll(const char *name);          /* modules.c: the name of one that imports are pointed at */
void init_errmode(void);                 /* thread.c */
void vt_end(void);                       /* vt.c: the console as it was */
BOOL in_sandbox(void);                   /* main.c: a sandboxed child, which will lose its rights after its start */

/* watch.c */
void start_watch(const WCHAR *exe);
void avx_start(void);         /* avxemu.c */
void dotnet_exceptions(void);     /* modules.c */
void std_handles(void);       /* stdhandles.c */
void note_missing(HMODULE h, const char *name);      /* asked for, and not there */
void note_version_read(void);       /* watch.c: it read the real Windows version */
void note_missing_dll(const WCHAR *name);
void child_begin(void);                  /* around starting a process: it must not get the error mode VistaExt set */
void child_end(void);
#endif
