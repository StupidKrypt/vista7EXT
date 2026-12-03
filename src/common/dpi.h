/* dpi.h - the system DPI, for VistaExt's DLLs (uservx, shcrvx) and windows.
 *
 * Fixed for a logon session on Vista and 7 (changing it needs a new logon),
 * and asked for on every layout pass: read from a screen DC once. */
#ifndef VX_DPI_H
#define VX_DPI_H
#include "vx.h"

static UINT system_dpi(void)
{
    static volatile LONG cached;
    LONG d = cached;
    if (!d) {
        HDC dc = GetDC(NULL);
        d = dc ? GetDeviceCaps(dc, LOGPIXELSY) : 0;
        if (dc) ReleaseDC(NULL, dc);
        if (d <= 0) return 96;
        InterlockedExchange(&cached, d);
    }
    return (UINT)d;
}
#endif
