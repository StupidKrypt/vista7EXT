/* anticheat.h - whether a program stopped inside its game's own anti-cheat.
 * VistaExt never changes one or hides from it, so the advice for other crashes
 * (tell it another Windows version) would only waste the person's time. */
#ifndef VX_ANTICHEAT_H
#define VX_ANTICHEAT_H
#include "vx.h"

/* the file beside the program, or in the folder MTA below it */
static inline BOOL vx_beside(const WCHAR *exe, const WCHAR *name)
{
    WCHAR p[MAX_PATH];
    SIZE_T n = vx_wcslen(exe);
    if (n >= MAX_PATH) return FALSE;
    vx_wcscpyn(p, exe, MAX_PATH);
    while (n && p[n - 1] != '\\') n--;
    p[n] = 0;
    vx_wcscatn(p, name, MAX_PATH);
    return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES;
}

/* where: "module+0x...", as the crash was noted; name gets the module when it is one */
static inline BOOL vx_in_anticheat(const WCHAR *where, const WCHAR *exe, WCHAR name[64])
{
    static const WCHAR *const files[] = { L"EasyAntiCheat_x64.dll", L"EasyAntiCheat_x86.dll", L"BEClient_x64.dll", L"BEClient.dll" };
    SIZE_T i;
    for (i = 0; i < 63 && where[i] && where[i] != '+'; i++) name[i] = where[i];
    name[i] = 0;
    if (where[i] != '+') return FALSE;
    /* Multi Theft Auto and games made from it (any program could call a file of its own netc.dll) */
    if (!vx_wcsicmp(name, L"netc.dll")) return vx_beside(exe, L"MTA\\netc.dll") || vx_beside(exe, L"netc.dll");
    for (i = 0; i < sizeof(files) / sizeof(files[0]); i++) if (!vx_wcsicmp(name, files[i])) return TRUE;
    return FALSE;
}
#endif
