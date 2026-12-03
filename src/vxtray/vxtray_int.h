/* vxtray_int.h - shared by the tray program's files:
 *   vxtray.c    the icon and its menu
 *   run.c       vxtray /run: "Open with VistaExt"
 *   messages.c  message boxes of programs VistaExt follows, for the error reports */
#ifndef VXTRAY_INT_H
#define VXTRAY_INT_H
#include "../common/vx.h"
void tool_path(const WCHAR *exe, WCHAR *out /* MAX_PATH */);      /* a file in VistaExt's folder */
int  run_with_vistaext(void);
void watch_messages(void);
#endif
