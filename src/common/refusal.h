/* refusal.h - does a message say "this Windows is too old"? And which
 * Windows does it ask for? The service (vxauto's reports.c: the boxes of
 * programs it follows) and the tray icon (vxtray's messages.c: the boxes of
 * every other program) read them the same way.
 *
 * Setups' own words: "Windows 7 and above is required" (Obsidian), "... no
 * longer works on this computer. To use ... again, update your computer's
 * version of Windows" (Signal), "You must be running Windows 11 to continue",
 * "This app only runs on Windows 10", "Please upgrade to Windows 10", "is not
 * compatible with your version of Windows", "Minimum OS: Windows 10", Inno
 * Setup 5's "This program requires Windows NT version 6.1 or later."
 * Programs that name this Windows: "Windows Vista is not supported".
 *
 * In another language the version's name is all there is to go by: that is
 * a refusal, but not a sure one (the service counts it only if the program
 * also ended with an error). */
#ifndef VX_REFUSAL_H
#define VX_REFUSAL_H

#define VX_ASKS_NEWER 1     /* a newer Windows than this one, none of 10 and 11 named: VistaExt's reported version */

static BOOL vx_refusal_has(const WCHAR *t, const WCHAR *w)
{
    SIZE_T n = vx_wcslen(w);
    for (; *t; t++) if (!vx_wcsnicmp(t, w, n)) return TRUE;
    return FALSE;
}

/* TRUE: it names a Windows as needed or this one as not enough (*sure: and
 * says so in words) */
static BOOL vx_refusal_windows(const WCHAR *t, BOOL *sure)
{
    static const WCHAR *const words[] = { L"requir", L"or later", L"or newer", L"or higher", L"or above", L"and above", L"or greater",
                                          L"at least", L"not support", L"unsupported", L"no longer", L"newer version of Windows",
                                          L"version of Windows", L"must be running", L"must run on", L"must have", L"must be using",
                                          L"need Windows", L"needs Windows", L"only runs on", L"only run on", L"only supported on",
                                          L"only works on", L"runs only on", L"upgrade to Windows", L"update to Windows",
                                          L"update Windows", L"not compatible", L"incompatible", L"minimum", L"designed for Windows",
                                          L"made for Windows", L"too old", L"outdated", L"does not run on", L"doesn't run on",
                                          L"cannot run on", L"can't run on", L"won't run on" };
    static const WCHAR *const names[] = { L"Windows 7", L"Windows 8", L"Windows 10", L"Windows 11", L"Windows10", L"Windows11",
                                          L"Win10", L"Win11", L"Win 10", L"Win 11", L"Windows Vista", L"Windows XP" };
    const WCHAR *c;
    UINT i;
    BOOL named = FALSE;
    *sure = FALSE;
    if (!vx_refusal_has(t, L"Windows")) return FALSE;
    for (i = 0; i < sizeof(names) / sizeof(names[0]); i++) if (vx_refusal_has(t, names[i])) named = TRUE;
    for (c = t; !named && *c; c++)
        if (!vx_wcsnicmp(c, L"Windows version ", 16) && c[16] >= '1' && c[16] <= '9') named = TRUE;
        else if (!vx_wcsnicmp(c, L"Windows NT version ", 19) && c[19] >= '1' && c[19] <= '9') named = TRUE;
    for (i = 0; i < sizeof(words) / sizeof(words[0]) && !*sure; i++)
        if (vx_refusal_has(t, words[i])) *sure = named || vx_refusal_has(t, L"version of Windows");
    return named || *sure;
}

/* Which Windows the words ask for: 10, 11, VX_ASKS_NEWER (a refusal that
 * names neither), or 0 (no sure refusal: "Windows 10" alone is in many an
 * innocent box). "Windows 10 or 11" asks for 10. */
static int vx_refusal_asks(const WCHAR *t)
{
    BOOL sure;
    if (!vx_refusal_windows(t, &sure) || !sure) return 0;
    if (vx_refusal_has(t, L"Windows 10") || vx_refusal_has(t, L"Windows10") || vx_refusal_has(t, L"Win10") || vx_refusal_has(t, L"Win 10"))
        return 10;
    if (vx_refusal_has(t, L"Windows 11") || vx_refusal_has(t, L"Windows11") || vx_refusal_has(t, L"Win11") || vx_refusal_has(t, L"Win 11"))
        return 11;
    return VX_ASKS_NEWER;
}

/* The other way round: it says it is made for older Windows than the one it
 * was told (Multi Theft Auto's setup for Windows 7: "... is designed for old
 * versions of Windows. Please download an alternative version"). It should be
 * told the real one. Not "older versions of Windows are not supported". */
static BOOL vx_refusal_older(const WCHAR *t)
{
    static const WCHAR *const olds[] = { L"old versions of Windows", L"older versions of Windows", L"earlier versions of Windows",
                                         L"previous versions of Windows" };
    static const WCHAR *const made[] = { L"designed for ", L"made for ", L"intended for ", L"meant for ", L"only for ", L"built for " };
    const WCHAR *c;
    UINT i, k;
    for (c = t; *c; c++)
        for (i = 0; i < sizeof(made) / sizeof(made[0]); i++) {
            const WCHAR *e;
            if (vx_wcsnicmp(c, made[i], vx_wcslen(made[i]))) continue;
            for (e = c; *e && *e != '.' && *e != '\n'; e++)                         /* (in the same sentence) */
                for (k = 0; k < sizeof(olds) / sizeof(olds[0]); k++) if (!vx_wcsnicmp(e, olds[k], vx_wcslen(olds[k]))) return TRUE;
        }
    return FALSE;
}

/* An exit code that says it without words: Windows' own ERROR_INSTALL_REJECTED, "not supported on this version of
 * Windows" (qBittorrent 5's setup, run without questions). */
static BOOL vx_code_refuses(DWORD code) { return code == 1654; }

/* The version the crash window proposes: now, count and win10 are places in
 * vx_osvers (now -1: none of those). A program made for Windows 10 is offered
 * nothing older: Chromium stops itself there (Spotify). */
static int vx_next_version(int now, int count, int win10, BOOL made_for_10)
{
    if (made_for_10) return now == win10 && win10 + 1 < count ? win10 + 1 : win10;
    return now > 0 ? now - 1 : win10;
}

/* A program VistaExt runs, told the real Windows version, read it (kernelvx
 * notes that: vx_watch.version_read) and closed: did it close because of it?
 * Only a windowed program that ended within ten seconds, with an error code
 * of its own (not a crash, not ended by someone else), without a message box
 * (its words decide then) and without starting another program (a launcher).
 * Code 0 is no sign: a program that hands over to its own open window ends
 * so. ran: how long it ran, in 100 ns. */
static BOOL vx_closed_over_version(BOOL gui, BOOL read_version, BOOL said_anything, BOOL started_other, ULONGLONG ran, DWORD code)
{
    return gui && read_version && !said_anything && !started_other && ran < 10 * 10000000ULL &&
           code != 0 && code < 0x40000000u && code != 1223 /* ERROR_CANCELLED */;
}

#endif
