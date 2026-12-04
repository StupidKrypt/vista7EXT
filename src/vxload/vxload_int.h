/* vxload_int.h - what vxload.c shares with its per-Windows parts:
 *   apisets.c                  what vxapi.dll has
 *   os_vista_actctx.c          Vista: "loadFrom" in a program's manifest
 *   os_win7_win8_apisetmap.c   Windows 7 and 8: VistaExt's API sets in the
 *                              process's API-set map (build.sh: win7, win8)
 *   os_win8_maphook.c          Windows 8: imports rewritten as soon as a
 *                              DLL is mapped (build.sh: win8)
 * Everything else in vxload.c is the same for every Windows. ntdll only. */
#ifndef VXLOAD_INT_H
#define VXLOAD_INT_H
#include <windows.h>
#include <winternl.h>

#ifndef NtCurrentProcess
#define NtCurrentProcess() ((HANDLE)(LONG_PTR)-1)
#endif

extern BOOL g_on, g_trace;
extern RTL_SRWLOCK g_rw_lock;             /* one rewrite at a time */

WCHAR lcw(WCHAR c);
void trace(const char *what, const char *a, const char *b);
void trace_hex(const char *what, ULONG v);
void trace_w(const char *what, const WCHAR *w, SIZE_T n);
BOOL env_set(const WCHAR *name);
void poke(void *dst, const void *src, SIZE_T n);
void rewrite(BYTE *base);
BOOL windows_temp_rest(const WCHAR *b, SIZE_T i, SIZE_T n);
LDR_DATA_TABLE_ENTRY *find_module(const WCHAR *name);
BOOL stub_hook(BYTE *nt, const char *name, void *hook, void **real);

/* what System32's vxapi.dll has (apisets.c) */
BOOL api_open(void);                      /* first: FALSE if it is not there */
BOOL api_has(const char *name);           /* a function, or an API set's name (lower case, no ".dll") */
const char *api_set(const char *prefix, ULONG i);

/* the per-Windows parts (called from DllMainCRTStartup) */
void correct_load_from(void);             /* os_vista_actctx.c */
void extend_apiset_map(void);             /* os_win7_win8_apisetmap.c */
void map_hook(void);                      /* os_win8_maphook.c */
#endif
