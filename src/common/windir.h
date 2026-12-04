/* windir.h - is a file one of Windows' own? One answer for the loader, the
 * service and the DLLs (each had its own once, and they differed).
 * Header only, no imports: vxload uses it before kernel32 is loaded. */
#ifndef VX_WINDIR_H
#define VX_WINDIR_H
#include "ntinternals.h"

static __inline WCHAR vx_low(WCHAR c) { return c >= 'A' && c <= 'Z' ? (WCHAR)(c + 32) : c; }

/* "\??\C:\..." and "\\?\C:\..." are C:\...: how many characters to leave out */
static __inline SIZE_T vx_nt_prefix(const WCHAR *p, SIZE_T n)
{
    return n > 4 && p[0] == '\\' && (p[1] == '?' || p[1] == '\\') && p[2] == '?' && p[3] == '\\' ? 4 : 0;
}

/* What follows the Windows folder's name, "\Temp\...": the Temp folder of
 * programs that run as SYSTEM (installers for every user unpack their helpers
 * there), so not Windows' own. */
static __inline BOOL vx_windows_temp_rest(const WCHAR *p, SIZE_T n)
{
    static const WCHAR t[] = L"\\temp\\";
    SIZE_T i;
    for (i = 0; i < 6; i++) if (i >= n || vx_low(p[i]) != t[i]) return FALSE;
    return TRUE;
}

/* a full path of n characters: in the Windows folder, not in its Temp folder?
 * (The folder's name is the one in KUSER_SHARED_DATA, the same for every user
 * and program; GetWindowsDirectory can give a user's own on a terminal server.) */
static __inline BOOL vx_in_windows(const WCHAR *p, SIZE_T n)
{
    const WCHAR *root = VX_KUSER_SYSTEM_ROOT;
    SIZE_T i, pre = vx_nt_prefix(p, n);
    p += pre;
    n -= pre;
    for (i = 0; root[i]; i++) if (i >= n || vx_low(p[i]) != vx_low(root[i])) return FALSE;
    return i && i < n && p[i] == '\\' && !vx_windows_temp_rest(p + i, n - i);
}
#endif
