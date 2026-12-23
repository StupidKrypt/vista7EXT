/* bp.h - the backport checks: every function is taken by name from a DLL, so
 * that the same checks run against Windows' own (where it has the function)
 * and against VistaExt's companion. See bpmain.c. */
#ifndef BP_H
#define BP_H
#include "../../src/common/vx.h"
#include "../../src/common/console.h"
#include <winternl.h>

extern int bp_fails, bp_oks, bp_absent, bp_vx;     /* bp_vx: VistaExt's DLLs are under test */
extern int bp_wine;                                /* Wine: leaves out what it is known not to do */
extern WCHAR bp_tmp[MAX_PATH];                     /* a folder of our own, ends in a backslash */
HMODULE bp_load(const WCHAR *file);
FARPROC bp_get(const WCHAR *dll, const char *name);
void bp_check(BOOL ok, const char *what, int line, ULONG_PTR got);
DWORD bp_os(void);                                 /* 600, 601, 602, 603: the real Windows */

/* FN(k32, CreateFile3, HANDLE, (LPCWSTR, ...)); then if (pCreateFile3) ... */
#define FN(dll, name, ret, params) \
    typedef ret (WINAPI *name##_t_) params; \
    name##_t_ p##name = (name##_t_)(void *)bp_get(dll, #name)
#define OK(c) do { SetLastError(GetLastError()); bp_check(!!(c), #c, __LINE__, GetLastError()); } while (0)
#define EQ(a, b) do { ULONG_PTR a_ = (ULONG_PTR)(a), b_ = (ULONG_PTR)(b); bp_check(a_ == b_, #a " == " #b, __LINE__, a_); } while (0)
/* a call that must fail with this last error */
#define FAILS(call, err) do { ULONG_PTR r_; DWORD e_; SetLastError(0xBEEF); r_ = (ULONG_PTR)(call); e_ = GetLastError(); \
    bp_check(!r_ && e_ == (err), #call " fails with " #err, __LINE__, r_ ? 0xFFFFFFFF : e_); } while (0)
#define INFO(...) con_print(__VA_ARGS__)

#define k32 L"kernel32.dll"
void t_file(void);
void t_mf(void);
void t_memory(void);
void t_thread(void);
void t_system(void);
void t_user(void);
void t_gdi(void);
void t_nt(void);
void t_kern(void);
#endif
