/* openwith.h - "Open with VistaExt": what the user is told when a program
 * cannot be opened with it. Used by the tray program (vxtray /run, the
 * right-click entry) and VistaExt's window; the codes are patchlib.h's. */
#ifndef VX_OPENWITH_H
#define VX_OPENWITH_H
#include "../vxpatch/patchlib.h"
#include "ui.h"

/* the arguments as they were typed: after this program's name, "/run" and the file */
static const WCHAR *rest_of_line(int skip)
{
    const WCHAR *c = GetCommandLineW();
    while (skip--) {
        BOOL q = FALSE;
        for (; *c && (q || (*c != ' ' && *c != '\t')); c++) if (*c == '"') q = !q;
        while (*c == ' ' || *c == '\t') c++;
    }
    return c;
}

static void openwith_tell(int code, const WCHAR *file)
{
    const WCHAR *point = L"VistaExt could not set this program up", *icon = TD_WARNING_ICON, *why;
    WCHAR t[MAX_PATH + 400];
    switch (code) {
    case VXP_OPEN_NOT_PROGRAM:
        point = L"This is not a program", why = L"VistaExt opens programs (.exe).", icon = TD_INFORMATION_ICON; break;
    case VXP_OPEN_WINDOWS:
        point = L"This program belongs to Windows", why = L"VistaExt does not change those.", icon = TD_INFORMATION_ICON; break;
    case VXP_OPEN_64BIT:
        point = L"This program cannot run on this PC";
        why = L"It is a 64-bit program, and this Windows is 32-bit. VistaExt cannot change that: look for a 32-bit (x86) version of it.";
        break;
    case VXP_OPEN_OFF:
        point = L"VistaExt is off", why = L"Turn it on first: click its icon next to the clock.", icon = TD_INFORMATION_ICON; break;
    case VXP_OPEN_SAME_NAME:
        point = L"Windows has a program of the same name";
        why = L"VistaExt goes by a program's file name and never touches Windows' own programs. Rename this file, then open it with VistaExt again.";
        icon = TD_INFORMATION_ICON; break;
    default:
        why = L"Its settings could not be saved. Restart Windows and try again.\n\nIt now starts without VistaExt.";
    }
    vx_wcscpyn(t, why, MAX_PATH + 400);
    vx_wcscatn(t, L"\n\n", MAX_PATH + 400);
    vx_wcscatn(t, file, MAX_PATH + 400);
    ui_tell(NULL, icon, point, t);
}
#endif
