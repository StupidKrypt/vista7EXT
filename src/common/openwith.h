/* openwith.h - "Open with VistaExt": what the user is told when a program
 * cannot be opened with it. Used by the tray program (vxtray /run, the
 * right-click entry) and VistaExt's window; the codes are patchlib.h's. */
#ifndef VX_OPENWITH_H
#define VX_OPENWITH_H
#include "../vxpatch/patchlib.h"

#define OPENWITH_TEXT (MAX_PATH + 400)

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

static void openwith_text(int code, const WCHAR *file, WCHAR *out /* OPENWITH_TEXT */)
{
    const WCHAR *t = L"VistaExt could not set this program up. It is probably running, or on a CD or a write-protected disk.\n\n"
                     L"Close it, or copy it to this PC, and try again. It now starts without VistaExt.";
    switch (code) {
    case VXP_OPEN_NOT_PROGRAM: t = L"This is not a program (.exe), so VistaExt cannot open it."; break;
    case VXP_OPEN_WINDOWS: t = L"This program belongs to Windows. VistaExt does not change those."; break;
    case VXP_OPEN_64BIT:
        t = L"This is a 64-bit program, and this Windows is 32-bit: it cannot run here, also not with VistaExt.\n\n"
            L"Look for a 32-bit (x86) version of it.";
        break;
    case VXP_OPEN_OFF: t = L"VistaExt is off. Turn it on first: click its icon next to the clock, \"Turn VistaExt on\"."; break;
    }
    vx_wcscpyn(out, file, MAX_PATH);
    vx_wcscatn(out, L"\n\n", OPENWITH_TEXT);
    vx_wcscatn(out, t, OPENWITH_TEXT);
}
#endif
