/* places.c - folders: where programs are installed and setups are downloaded to,
 * which folder is "the program", whose it is, and what is left alone. */
#include "vxauto_int.h"
#include "../common/setupkind.h"
#include <shlobj.h>
#include <knownfolders.h>
#include <wtsapi32.h>
#include <userenv.h>

root *g_roots[MAXROOTS];   /* never reallocated: other threads read it while sign-ins add to it */
volatile LONG g_nroots;

/* ---- which folder is "the program" ---------------------------------------- */
static BOOL skip_name(const WCHAR *n, BOOL local)
{
    static const WCHAR *pf[] = { L"Windows Defender", L"Windows Mail", L"Windows Media Player", L"Windows NT",
        L"Windows Photo Viewer", L"Windows Portable Devices", L"Windows Sidebar", L"Windows Journal",
        L"Windows Calendar", L"Windows Collaboration", L"Windows Photo Gallery", L"Internet Explorer",
        L"Common Files", L"MSBuild", L"Reference Assemblies", L"Uninstall Information", L"Microsoft.NET",
        L"Movie Maker", L"DVD Maker", L"Microsoft Games", L"VistaExt", L"Windows Security" };
    static const WCHAR *lo[] = { L"Temp", L"VirtualStore", L"Packages", L"CrashDumps",
        L"Downloaded Installations", L"VistaExt", L"SquirrelTemp" };
    const WCHAR **l = local ? lo : pf;
    int i, c = local ? (int)(sizeof(lo) / sizeof(lo[0])) : (int)(sizeof(pf) / sizeof(pf[0]));
    for (i = 0; i < c; i++) if (!vx_wcsicmp(n, l[i])) return TRUE;
    return FALSE;
}

static BOOL skip_local_microsoft(const WCHAR *sub)
{
    static const WCHAR *ms[] = {
        L"Windows", L"Credentials", L"Vault", L"Internet Explorer", L"Protect",
        L"SystemCertificates", L"Crypto", L"CLRSecurityConfig", L"Media Player",
        L"Feeds", L"Feeds Cache", L"WindowsApps", L"TokenBroker", L"FontCache",
        L"Internet", L"Speech", L"InputPersonalization", L"Device Stage",
        L"CLR_v2.0", L"CLR_v4.0", L"CLR_v4.0_32", L"Windows Mail"
    };
    int i;
    for (i = 0; i < (int)(sizeof(ms) / sizeof(ms[0])); i++)
        if (!vx_wcsicmp(sub, ms[i])) return TRUE;
    return FALSE;
}

/* the program folder for a changed file: <root>\<name>, or under AppData\Local\Programs,
 * AppData\Local\Microsoft or Program Files\VistaExt Apps: <root>\<grp>\<name>. FALSE if skipped. */
BOOL app_folder(const root *r, const WCHAR *rel, WCHAR *out)
{
    WCHAR first[MAX_PATH];
    SIZE_T i = 0, n;
    while (rel[i] && rel[i] != '\\' && i + 1 < MAX_PATH) { first[i] = rel[i]; i++; }
    first[i] = 0;
    if (rel[i] != '\\' || skip_name(first, r->local)) return FALSE;          /* a file in the root itself */
    vx_wcscpyn(out, r->path, MAX_PATH);
    vx_wcscatn(out, L"\\", MAX_PATH);
    if (r->local ? !vx_wcsicmp(first, L"Programs") || !vx_wcsicmp(first, L"Microsoft") : !vx_wcsicmp(first, PACKAGES)) {
        BOOL is_ms = r->local && !vx_wcsicmp(first, L"Microsoft");
        const WCHAR *s = rel + i + 1;
        n = 0;
        while (s[n] && s[n] != '\\' && n + 1 < MAX_PATH) n++;
        if (s[n] != '\\') return FALSE;
        vx_wcscatn(out, first, MAX_PATH);
        vx_wcscatn(out, L"\\", MAX_PATH);
        vx_wcscpyn(first, s, n + 1 < MAX_PATH ? n + 1 : MAX_PATH);
        if (is_ms && skip_local_microsoft(first)) return FALSE;
        /* a package being unpacked, or the one it replaces: msifix renames the folder when it is whole, which an open file would prevent */
        n = vx_wcslen(first);
        if (!r->local && n > 4 && (!vx_wcsicmp(first + n - 4, L".new") || !vx_wcsicmp(first + n - 4, L".old"))) return FALSE;
    }
    vx_wcscatn(out, first, MAX_PATH);
    return TRUE;
}

BOOL is_pe_name(const WCHAR *p, SIZE_T n)
{
    if (n > 4 && (!vx_wcsnicmp(p + n - 4, L".exe", 4) || !vx_wcsnicmp(p + n - 4, L".dll", 4)))
        return TRUE;
    /* Inno Setup unpacks its second-stage installer into Temp\is-XXXXX.tmp\*.tmp */
    if (n > 14 && !vx_wcsnicmp(p + n - 4, L".tmp", 4)) {
        SIZE_T i;
        for (i = 0; i + 8 < n; i++) {
            if ((i == 0 || p[i - 1] == '\\') && !vx_wcsnicmp(p + i, L"is-", 3)) {
                SIZE_T j = i + 3;
                while (j < n && p[j] != '\\') j++;
                if (j > i + 7 && j < n && !vx_wcsnicmp(p + j - 4, L".tmp", 4))
                    return TRUE;
            }
        }
    }
    return FALSE;
}

/* "OFF" saved for this file or folder (or a folder above it) */
BOOL is_off(const WCHAR *path, BOOL dir)
{
    WCHAR p[MAX_PATH + 4], layer[600];
    vx_layer l;
    vx_wcscpyn(p, path, MAX_PATH);
    if (dir) vx_wcscatn(p, L"\\x", MAX_PATH + 4);
    if (!vx_lookup_layer(p, layer, 600)) return FALSE;
    vx_parse_layer(layer, &l);
    return l.off;
}

/* Games are never changed automatically: a game launcher's folder holds its
 * games too (Steam\steamapps), and a changed game file can look like
 * cheating to an anti-cheat system (and get the account banned). The user
 * can still choose to do it in the VistaExt window. */
static BOOL exists_in(const WCHAR *dir, const WCHAR *name)
{
    WCHAR p[MAX_PATH];
    vx_wcscpyn(p, dir, MAX_PATH);
    vx_wcscatn(p, L"\\", MAX_PATH);
    vx_wcscatn(p, name, MAX_PATH);
    return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES;
}

/* Roblox's anti-cheat (Hyperion, the ".byfron" section of RobloxPlayerBeta.exe)
 * is inside the game's own program, so no folder of its own marks it: the
 * game's files do (%LOCALAPPDATA%\Roblox\Versions\version-...\). VistaExt's
 * DLLs in its process would be what Hyperion looks for. (2026-12-05) */
BOOL is_game_dir(const WCHAR *dir, const WCHAR *name)
{
    static const WCHAR *names[] = { L"steamapps", L"SteamLibrary", L"EasyAntiCheat", L"BattlEye", L"EasyAntiCheat_EOS",
        L"GameGuard", L"XIGNCODE" };
    static const WCHAR *marks[] = { L"EasyAntiCheat", L"BattlEye", L"EasyAntiCheat_x64.dll", L"EasyAntiCheat_x86.dll",
        L"BEClient_x64.dll", L"BEClient.dll", L"EasyAntiCheat_EOS_Setup.exe", L"start_protected_game.exe",
        L".egstore" /* a game installed by Epic Games */, L"GameGuard", L"XIGNCODE",
        L"EAAntiCheat.GameServiceLauncher.exe" /* EA's own anti-cheat */,
        L"RobloxPlayerBeta.exe", L"RobloxPlayerBeta.dll", L"RobloxStudioBeta.exe",
        L"netc.dll", L"MTA\\netc.dll" /* Multi Theft Auto and games made from it: its anti-cheat; the starter lies above it */ };
    int i;
    for (i = 0; i < (int)(sizeof(names) / sizeof(names[0])); i++) if (name && !vx_wcsicmp(name, names[i])) return TRUE;
    for (i = 0; i < (int)(sizeof(marks) / sizeof(marks[0])); i++) if (exists_in(dir, marks[i])) return TRUE;
    return FALSE;
}

/* a folder that holds programs of all kinds: an anti-cheat's own folder in it (Easy
 * Anti-Cheat installs into "Program Files (x86)") says nothing about the others */
static BOOL shared_folder(const WCHAR *name, SIZE_T n)
{
    static const WCHAR *const names[] = { L"Program Files", L"Program Files (x86)", L"Common Files", L"ProgramData", L"Users",
        L"AppData", L"Local", L"LocalLow", L"Roaming", L"Programs", L"Downloads", L"Desktop", L"Documents", L"Temp", L"VistaExt Apps" };
    unsigned i;
    for (i = 0; i < sizeof(names) / sizeof(names[0]); i++) if (vx_wcslen(names[i]) == n && !vx_wcsnicmp(name, names[i], n)) return TRUE;
    return FALSE;
}

/* The same for a folder anywhere below a game's: the anti-cheat's files lie in the game's
 * own folder, its programs often in one below (Binaries\Win64). */
BOOL in_game_dir(const WCHAR *dir)
{
    WCHAR p[MAX_PATH], name[MAX_PATH];
    SIZE_T n, e;
    BOOL first = TRUE;
    vx_wcscpyn(p, dir, MAX_PATH);
    n = vx_wcslen(p);
    while (n > 3 && p[n - 1] == '\\') p[--n] = 0;
    while (n > 3) {                                          /* (not the drive itself) */
        for (e = n; n > 0 && p[n - 1] != '\\'; n--) ;
        if (!first && shared_folder(p + n, e - n)) return FALSE;
        vx_wcscpyn(name, p + n, MAX_PATH);
        if (is_game_dir(p, name)) return TRUE;
        first = FALSE;
        if (n) p[--n] = 0;
    }
    return FALSE;
}

/* The user registered this program, or a folder it is in, themselves
 * (VistaExt's window, vxctl add: Meta source "manual"). Their choice counts
 * over what VistaExt would decide alone: a game or anti-cheat folder they
 * registered gets VistaExt like any other. */
BOOL user_chose(const WCHAR *path)
{
    WCHAR p[MAX_PATH + 2];
    vx_meta m;
    SIZE_T n;
    vx_wcscpyn(p, path, MAX_PATH);
    if (vx_meta_read(p, &m) && !vx_wcsicmp(m.source, L"manual")) return TRUE;
    n = vx_wcslen(p);
    if (n > 3 && p[n - 1] != '\\') {                           /* a folder given without its "\" */
        p[n] = '\\'; p[n + 1] = 0;
        if (vx_meta_read(p, &m) && m.is_folder && !vx_wcsicmp(m.source, L"manual")) return TRUE;
        p[n] = 0;
    }
    for (; n > 3; ) {
        while (n > 3 && p[n - 1] != '\\') n--;               /* "C:\a\b\" then "C:\a\" ... */
        if (n <= 3) break;
        p[n] = 0;
        if (vx_meta_read(p, &m) && m.is_folder && !vx_wcsicmp(m.source, L"manual")) return TRUE;
        n--;
    }
    return FALSE;
}

/* ---- users' own folders ----------------------------------------------------
 * A user can write in their AppData\Local, so the service (SYSTEM) must not
 * work there with its own rights: a planted link could make it write a file
 * the user may not change. Files there are read and written as that user,
 * who must be logged on (that is when they install programs anyway). */
const root *root_of(const WCHAR *dir)
{
    int i;
    for (i = 0; i < g_nroots; i++) {
        SIZE_T n = vx_wcslen(g_roots[i]->path);
        if (!vx_wcsnicmp(dir, g_roots[i]->path, n) && dir[n] == '\\') return g_roots[i];
    }
    return NULL;
}

/* the command line (not the service) cannot ask for a signed-in user's token
 * (that needs SYSTEM's privilege): a folder of the user running it is done
 * with that user's own token; another user's is left to the service */
static HANDLE own_token_for(const root *r)
{
    HANDLE t;
    WCHAR prof[MAX_PATH];
    DWORD cch = MAX_PATH;
    SIZE_T plen = vx_wcslen(r->profile);
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY | TOKEN_IMPERSONATE | TOKEN_DUPLICATE, &t)) return NULL;
    if (GetUserProfileDirectoryW(t, prof, &cch) && vx_wcslen(prof) == plen && !vx_wcsnicmp(prof, r->profile, plen)) return t;
    CloseHandle(t);
    return NULL;
}

HANDLE user_token(const root *r)        /* NULL: that user is not logged on */
{
    WTS_SESSION_INFOW *s = NULL;
    DWORD n = 0, i;
    HANDLE tok = NULL;
    SIZE_T plen = vx_wcslen(r->profile);
    if (!plen) return NULL;
    if (!g_ssh) return own_token_for(r);
    if (!WTSEnumerateSessionsW(WTS_CURRENT_SERVER_HANDLE, 0, 1, &s, &n)) return NULL;
    for (i = 0; i < n && !tok; i++) {
        HANDLE t;
        WCHAR prof[MAX_PATH];
        DWORD cch = MAX_PATH;
        if (!WTSQueryUserToken(s[i].SessionId, &t)) continue;
        if (GetUserProfileDirectoryW(t, prof, &cch) && vx_wcslen(prof) == plen && !vx_wcsnicmp(prof, r->profile, plen))
            tok = t;
        else
            CloseHandle(t);
    }
    WTSFreeMemory(s);
    return tok;
}

BOOL is_link(const WCHAR *p)
{
    DWORD a = GetFileAttributesW(p);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_REPARSE_POINT);
}

/* "<pre><name>\x.exe" (a probe path for app_folder), bounded: FALSE if a
 * folder name is too long for it (NTFS allows 255 characters) */
BOOL probe_rel(WCHAR *rel, const WCHAR *pre, const WCHAR *name)
{
    if (vx_wcslen(pre) + vx_wcslen(name) + 7 >= MAX_PATH) return FALSE;
    vx_wcscpyn(rel, pre, MAX_PATH);
    vx_wcscatn(rel, name, MAX_PATH);
    vx_wcscatn(rel, L"\\x.exe", MAX_PATH);
    return TRUE;
}

static void add_root(const WCHAR *p, const WCHAR *profile, BOOL loose)
{
    root *r;
    int i;
    if (!p[0] || GetFileAttributesW(p) == INVALID_FILE_ATTRIBUTES) return;
    for (i = 0; i < g_nroots; i++) if (!g_roots[i]->dead && !vx_wcsicmp(g_roots[i]->path, p)) return;  /* already watched */
    if (g_nroots >= MAXROOTS || !(r = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*r)))) return;
    vx_wcscpyn(r->path, p, MAX_PATH);
    vx_wcscpyn(r->profile, profile ? profile : L"", MAX_PATH);
    r->local = profile != NULL;
    r->loose = loose;
    r->dir = INVALID_HANDLE_VALUE;
    g_roots[g_nroots] = r;
    InterlockedIncrement(&g_nroots);          /* after the entry is complete (a full barrier) */
}

/* a profile's folders: programs installed per user (AppData\Local and
 * \Roaming) and where setups land (Downloads, Desktop). "token": the user is
 * signed in, so their real folders are known (they may be moved elsewhere);
 * otherwise the standard places in the profile. */
static void add_profile(const WCHAR *prof, HANDLE token)
{
    static const struct { const GUID *id; const WCHAR *sub; BOOL loose; } f[] = {
        { &FOLDERID_LocalAppData, L"\\AppData\\Local", FALSE },
        { &FOLDERID_RoamingAppData, L"\\AppData\\Roaming", FALSE },
        { &FOLDERID_Downloads, L"\\Downloads", TRUE },
        { &FOLDERID_Desktop, L"\\Desktop", TRUE },
    };
    unsigned i;
    for (i = 0; i < sizeof(f) / sizeof(f[0]); i++) {
        WCHAR p[MAX_PATH], *kp = NULL;
        p[0] = 0;
        if (token && SUCCEEDED(SHGetKnownFolderPath(f[i].id, 0, token, &kp)) && kp) vx_wcscpyn(p, kp, MAX_PATH);
        if (kp) CoTaskMemFree(kp);
        if (!p[0]) { vx_wcscpyn(p, prof, MAX_PATH); vx_wcscatn(p, f[i].sub, MAX_PATH); }
        add_root(p, prof, f[i].loose);
        if (!i && auto_on() && GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES)
            vxp_expect_squirrel(p);
    }
}

/* Program Files, and every user profile Windows knows (its ProfileList, so a
 * profile folder elsewhere than C:\Users is found too). System accounts
 * (S-1-5-18/19/20) have no programs of their own. */
void find_roots(void)
{
    WCHAR p[MAX_PATH], sid[200];
    HKEY pl;
    DWORD i;
    if (GetEnvironmentVariableW(L"ProgramFiles", p, MAX_PATH)) add_root(p, NULL, FALSE);
    if (GetEnvironmentVariableW(L"ProgramFiles(x86)", p, MAX_PATH)) add_root(p, NULL, FALSE);
    if (GetEnvironmentVariableW(L"ProgramW6432", p, MAX_PATH)) add_root(p, NULL, FALSE);
    if (GetWindowsDirectoryW(p, MAX_PATH)) { vx_wcscatn(p, L"\\Temp", MAX_PATH); add_root(p, NULL, TRUE); }
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\ProfileList", 0,
                      KEY_READ | VX_REG_VIEW, &pl)) return;
    for (i = 0; ; i++) {
        DWORD n = 200, cb, type;
        WCHAR raw[MAX_PATH], prof[MAX_PATH];
        HKEY k;
        if (RegEnumKeyExW(pl, i, sid, &n, NULL, NULL, NULL, NULL)) break;
        if (vx_wcsnicmp(sid, L"S-1-5-21-", 9)) continue;                  /* only real users */
        if (RegOpenKeyExW(pl, sid, 0, KEY_QUERY_VALUE, &k)) continue;
        cb = sizeof(raw) - sizeof(WCHAR);
        if (!RegQueryValueExW(k, L"ProfileImagePath", NULL, &type, (BYTE *)raw, &cb) &&
            (type == REG_EXPAND_SZ || type == REG_SZ)) {
            raw[cb / sizeof(WCHAR)] = 0;
            if (ExpandEnvironmentStringsW(raw, prof, MAX_PATH) && GetFileAttributesW(prof) != INVALID_FILE_ATTRIBUTES)
                add_profile(prof, NULL);
        }
        RegCloseKey(k);
    }
    RegCloseKey(pl);
}

/* every signed-in user: their real folders (moved Downloads, a new profile) */
void find_session_roots(void)
{
    WTS_SESSION_INFOW *ss = NULL;
    DWORD n = 0, i;
    if (!WTSEnumerateSessionsW(WTS_CURRENT_SERVER_HANDLE, 0, 1, &ss, &n)) return;
    for (i = 0; i < n; i++) {
        HANDLE t;
        WCHAR prof[MAX_PATH];
        DWORD cch = MAX_PATH;
        if (!WTSQueryUserToken(ss[i].SessionId, &t)) continue;
        if (GetUserProfileDirectoryW(t, prof, &cch)) add_profile(prof, t);
        CloseHandle(t);
    }
    WTSFreeMemory(ss);
}

void file_dir(const WCHAR *path, WCHAR *dir)
{
    SIZE_T n;
    vx_wcscpyn(dir, path, MAX_PATH);
    n = vx_wcslen(dir);
    while (n && dir[n - 1] != '\\') n--;
    if (n) dir[n - 1] = 0;
}

const WCHAR *base_name(const WCHAR *p)
{
    const WCHAR *b = p;
    for (; *p; p++) if (*p == '\\' || *p == '/') b = p + 1;
    return b;
}

BOOL under(const WCHAR *path, const WCHAR *dir)
{
    SIZE_T n = vx_wcslen(dir);
    return n && !vx_wcsnicmp(path, dir, n) && (path[n] == '\\' || dir[n - 1] == '\\');
}

/* Windows' folder, and VistaExt's own */
BOOL system_place(const WCHAR *path)
{
    WCHAR d[MAX_PATH];
    if (vx_in_windows(path, vx_wcslen(path))) return TRUE;
    tool_dir(d);
    return under(path, d);
}

void tool_dir(WCHAR *out)
{
    WCHAR me[MAX_PATH];
    GetModuleFileNameW(NULL, me, MAX_PATH);
    file_dir(me, out);
}

BOOL is_exe_path(const WCHAR *p)
{
    SIZE_T n = vx_wcslen(p);
    return n > 4 && !vx_wcsicmp(p + n - 4, L".exe");
}
