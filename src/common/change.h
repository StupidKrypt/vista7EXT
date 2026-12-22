/* change.h - changing VistaExt's settings from a window or the tray icon. */
#ifndef VX_CHANGE_H
#define VX_CHANGE_H
#include "vx.h"
enum { CHANGE_FAILED, CHANGE_DONE, CHANGE_CANCELLED /* the user said no to the administrator question */, CHANGE_RUNNING };
void vx_tool_path(const WCHAR *file, WCHAR *out /* MAX_PATH */);       /* a file next to this program */
BOOL vx_is_elevated(void);
/* starts a program of VistaExt's as administrator and waits for it */
int  vx_run_elevated(HWND owner, const WCHAR *exe, const WCHAR *args, DWORD timeout, DWORD *code);
/* <req> to the service ("DISABLE"); if it is not there or refuses,
 * "vxauto <args>" ("/disable") as administrator. Can take minutes. */
int  vx_change(HWND owner, const WCHAR *req, const WCHAR *args);
/* instead of settings, with OP_APPLY: what VistaExt recommends for the program */
#define LAYER_RECOMMENDED L"RECOMMENDED"
#endif
