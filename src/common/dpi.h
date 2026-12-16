/* dpi.h - the system DPI, for VistaExt's DLLs (uservx, shcrvx) and windows.
 *
 * Fixed for a logon session on Vista and 7 (changing it needs a new logon),
 * and asked for on every layout pass: read from a screen DC once. */
#ifndef VX_DPI_H
#define VX_DPI_H
#include "vx.h"

/* System DPI cached with awareness state so toggling SetProcessDPIAware()
 * later in the process lifetime re-queries the true system DPI instead of
 * staying frozen at 96. */
static UINT system_dpi(void)
{
    static volatile LONG cached;
    static volatile LONG cached_aware = -1;
    LONG aware = IsProcessDPIAware() ? 1 : 0;
    LONG d = cached;
    if (!d || cached_aware != aware) {
        HDC dc = GetDC(NULL);
        d = dc ? GetDeviceCaps(dc, LOGPIXELSY) : 0;
        if (dc) ReleaseDC(NULL, dc);
        if (d <= 0) return 96;
        InterlockedExchange(&cached, d);
        InterlockedExchange(&cached_aware, aware);
    }
    return (UINT)d;
}
#endif
