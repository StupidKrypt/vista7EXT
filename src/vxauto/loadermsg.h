/* loadermsg.h - reading the loader's "can't start" box (vxauto's events.c;
 * a header of its own so that tests/runtimes/loadermsg.c can check it). */
#ifndef VX_LOADERMSG_H
#define VX_LOADERMSG_H
#include "../common/runtimes.h"

/* Windows' loader told the user that a DLL or a function is missing: is it
 * something VistaExt adds? The text is in the user's language, the names in it
 * are not. A DLL that is there (in Windows, or named with its path: Windows 8
 * names the one that asked) lacks a function; one that is not there counts if
 * VistaExt has it (dcomp.dll), or, on Vista, if it is one of Microsoft's
 * runtime DLLs and VistaExt's copy of it is there (runtimes.h). A program's
 * own missing DLL is its setup's business. */
static BOOL loader_needs_us_in(const WCHAR *t, const WCHAR *sysdir)
{
    static const WCHAR *const ours[] = {
#define VX_NEWDLL(dll, priv) L"" #dll L".dll",
        VX_NEWDLLS
#undef VX_NEWDLL
    };
    const WCHAR *s;
    for (s = t; *s; s++) {
        WCHAR name[MAX_PATH], full[MAX_PATH];
        const WCHAR *b = s;
        SIZE_T n, i;
        if (s[0] != '.' || (s[1] | 32) != 'd' || (s[2] | 32) != 'l' || (s[3] | 32) != 'l') continue;
        while (b > t && s - b < 200 && b[-1] > ' ' && b[-1] != '\\' && b[-1] != '"' && b[-1] != '\'' && b[-1] != 0x201C &&
               b[-1] != 0x201E && b[-1] != 0xAB) b--;
        n = s + 4 - b;
        if (n < 5 || n > 100) continue;
        if (b > t && b[-1] == '\\') return TRUE;             /* with its path */
        vx_memcpy(name, b, n * sizeof(WCHAR));
        name[n] = 0;
        for (i = 0; i < sizeof(ours) / sizeof(ours[0]); i++) if (!vx_wcsicmp(name, ours[i])) return TRUE;
#ifdef VX_RTDLLS
        {
            static const WCHAR *const rt[][2] = {
#define VX_RTDLL(dll, priv, x64only) { L"" #dll L".dll", L"" #priv L".dll" },
                VX_RTDLLS
#undef VX_RTDLL
            };
            for (i = 0; i < sizeof(rt) / sizeof(rt[0]); i++) {
                if (vx_wcsicmp(name, rt[i][0]) || !sysdir[0] || vx_wcslen(sysdir) >= MAX_PATH - 20) continue;
                vx_wcscpyn(full, sysdir, MAX_PATH);
                vx_wcscatn(full, L"\\", MAX_PATH);
                vx_wcscatn(full, rt[i][1], MAX_PATH);
                if (GetFileAttributesW(full) != INVALID_FILE_ATTRIBUTES) return TRUE;
            }
        }
#endif
        vx_wcscpyn(full, sysdir, MAX_PATH);
        if (full[0] && vx_wcslen(full) < MAX_PATH - 110) {
            vx_wcscatn(full, L"\\", MAX_PATH);
            vx_wcscatn(full, name, MAX_PATH);
            if (GetFileAttributesW(full) != INVALID_FILE_ATTRIBUTES) return TRUE;
        }
    }
    return FALSE;
}

static BOOL loader_needs_us(const WCHAR *t)
{
    WCHAR sys[MAX_PATH];
    if (!GetSystemDirectoryW(sys, MAX_PATH)) sys[0] = 0;
    return loader_needs_us_in(t, sys);
}

#endif
