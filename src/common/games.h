/* games.h - games protected by an anti-cheat, known by the files that lie in their folders, or by name where the
 * anti-cheat is in the store's client. Only names are looked at: nothing of a game or an anti-cheat is opened.
 * VistaExt never changes or hides from an anti-cheat; this is for telling the person about the risk
 * (src/vxtray/games.c, "Open with VistaExt", VistaExt's window). */
#ifndef VX_GAMES_H
#define VX_GAMES_H
#include "vx.h"

typedef struct { const WCHAR *file, *guard; } vx_guard;

static inline BOOL vx_guard_shared(const WCHAR *name)        /* a folder of programs of all kinds: an anti-cheat in it says nothing */
{
    static const WCHAR *const names[] = { L"Program Files", L"Program Files (x86)", L"Common Files", L"ProgramData", L"Users", L"AppData",
        L"Local", L"LocalLow", L"Roaming", L"Programs", L"Downloads", L"Desktop", L"Documents", L"Temp", L"VistaExt Apps", L"common",
        L"steamapps", L"SteamLibrary", L"Games", L"Epic Games", L"Windows" };
    unsigned i;
    for (i = 0; i < sizeof(names) / sizeof(names[0]); i++) if (!vx_wcsicmp(name, names[i])) return TRUE;
    return FALSE;
}

/* the anti-cheat that protects <exe>, or the programs of the folder <exe> (it ends with "\"); NULL: none known */
static inline const WCHAR *vx_anticheat_of(const WCHAR *exe)
{
    static const vx_guard marks[] = {
        { L"EasyAntiCheat", L"Easy Anti-Cheat" }, { L"EasyAntiCheat_EOS_Setup.exe", L"Easy Anti-Cheat" },
        { L"EasyAntiCheat_x64.dll", L"Easy Anti-Cheat" }, { L"EasyAntiCheat_x86.dll", L"Easy Anti-Cheat" },
        { L"start_protected_game.exe", L"Easy Anti-Cheat" },
        { L"BattlEye", L"BattlEye" }, { L"BEClient_x64.dll", L"BattlEye" }, { L"BEClient.dll", L"BattlEye" },
        { L"EAAntiCheat.GameServiceLauncher.exe", L"EA anti-cheat" }, { L"GameGuard", L"nProtect GameGuard" }, { L"GameGuard.des", L"nProtect GameGuard" },
        { L"XIGNCODE", L"XIGNCODE3" }, { L"pbcl.dll", L"PunkBuster" }, { L"pb\\pbcl.dll", L"PunkBuster" }, { L"RobloxPlayerBeta.dll", L"Hyperion" },
        { L"RobloxPlayerBeta.exe", L"Hyperion" }, { L"MTA\\netc.dll", L"Multi Theft Auto's anti-cheat" }, { L"mhyprot2.sys", L"HoYoverse's anti-cheat" },
        { L"mhyprot3.sys", L"HoYoverse's anti-cheat" }, { L"HoYoKProtect.sys", L"HoYoverse's anti-cheat" },
    };
    static const vx_guard games[] = {
        { L"cs2.exe", L"Valve Anti-Cheat (VAC)" }, { L"csgo.exe", L"Valve Anti-Cheat (VAC)" }, { L"dota2.exe", L"Valve Anti-Cheat (VAC)" },
        { L"tf_win64.exe", L"Valve Anti-Cheat (VAC)" }, { L"left4dead2.exe", L"Valve Anti-Cheat (VAC)" },
        { L"VALORANT.exe", L"Riot Vanguard" }, { L"VALORANT-Win64-Shipping.exe", L"Riot Vanguard" }, { L"LeagueClient.exe", L"Riot Vanguard" },
        { L"League of Legends.exe", L"Riot Vanguard" }, { L"cod.exe", L"Ricochet" }, { L"faceit.exe", L"FACEIT Anti-cheat" },
        { L"FACEITClient.exe", L"FACEIT Anti-cheat" },
    };
    WCHAR p[MAX_PATH + 40], name[MAX_PATH];
    SIZE_T n = vx_wcslen(exe), e;
    unsigned i;
    if (n < 4 || n >= MAX_PATH || exe[1] != ':') return NULL;
    vx_wcscpyn(p, exe, MAX_PATH);
    for (e = n; e && p[e - 1] != '\\'; e--) ;
    for (i = 0; i < sizeof(games) / sizeof(games[0]); i++) if (!vx_wcsicmp(p + e, games[i].file)) return games[i].guard;
    while (e > 3) {                                          /* p[e - 1]: the "\" after a folder; never the drive itself */
        for (n = e - 1; n && p[n - 1] != '\\'; n--) ;
        vx_wcscpyn(name, p + n, e - n);
        if (vx_guard_shared(name)) return NULL;
        for (i = 0; i < sizeof(marks) / sizeof(marks[0]); i++) {
            vx_wcscpyn(p + e, marks[i].file, 40);
            if (GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES) return marks[i].guard;
        }
        p[e = n] = 0;
    }
    return NULL;
}

/* (Include ui.h first.) */
#ifdef VX_ASK_GAMES
/* before one is set up by hand; FALSE: the person thought better of it */
static BOOL vx_ask_game(HWND owner, const WCHAR *path)
{
    const WCHAR *guard = vx_anticheat_of(path);
    WCHAR point[120], text[700];
    TASKDIALOGCONFIG c;
    TASKDIALOG_BUTTON b;
    if (!guard) return TRUE;
    wsprintfW(point, L"This game is protected by %.60s", guard);
    wsprintfW(text, L"With VistaExt its programs run with changed Windows functions. An anti-cheat can take that for cheating: the game may refuse "
                    L"to start, you could be flagged by mistake, or your account banned.\n\n"
                    L"VistaExt does not hide from an anti-cheat. Only do this with an account you can afford to lose.");
    b.nButtonID = 100;
    b.pszButtonText = L"&Set it up anyway";
    ui_task_init(&c, owner, TD_WARNING_ICON, point, text);
    c.cButtons = 1;
    c.pButtons = &b;
    c.dwCommonButtons = TDCBF_CANCEL_BUTTON;
    c.nDefaultButton = IDCANCEL;                             /* (Enter changes nothing) */
    if (!owner) c.pfCallback = vx_on_top;
    return ui_task(&c, NULL) == 100;
}
#endif
#endif
