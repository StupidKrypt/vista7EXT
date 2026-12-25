/* msi: MsiEnumClientsEx, MsiEnumComponentsEx, MsiGetComponentPathEx (Windows Installer 5). Four programs that do not exist
 * are entered in the registry, as the installer would, and taken out again; the answers
 * expected are those of Windows 7's own msi.dll for the same entries. */
#include "bp.h"
#include <msi.h>
#include <sddl.h>
#define ms L"msi.dll"
#define INST L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Installer\\"

static const WCHAR *const G[4] = { L"{A1111111-56DE-4111-1111-111111111111}", L"{A2222222-56DE-4222-2222-222222222222}", L"{A3333333-56DE-4333-3333-333333333333}", L"{A4444444-56DE-4444-4444-444444444444}" };
static const WCHAR *const CG[3] = { L"{0A0B0C0D-1234-5678-9ABC-DEF012345601}", L"{0A0B0C0D-1234-5678-9ABC-DEF012345602}", L"{0A0B0C0D-1234-5678-9ABC-DEF012345603}" };
static const WCHAR *const other = L"S-1-5-21-1-2-3-1234";
static WCHAR g_me[200], g_pg[4][33], g_cg[3][33];
typedef UINT (WINAPI *clients_t)(PCWSTR, PCWSTR, DWORD, DWORD, WCHAR *, DWORD *, WCHAR *, DWORD *);
typedef UINT (WINAPI *comps_t)(PCWSTR, DWORD, DWORD, WCHAR *, DWORD *, WCHAR *, DWORD *);
typedef int (WINAPI *path_t)(PCWSTR, PCWSTR, PCWSTR, DWORD, WCHAR *, DWORD *);

static void pack(const WCHAR *g, WCHAR *o)
{
    static const BYTE m[32] = { 8, 7, 6, 5, 4, 3, 2, 1, 13, 12, 11, 10, 18, 17, 16, 15, 21, 20, 23, 22, 26, 25, 28, 27, 30, 29, 32, 31, 34, 33, 36, 35 };
    int i;
    for (i = 0; i < 32; i++) o[i] = g[m[i]];
    o[32] = 0;
}
/* one entry made (value: a key path) or, afterwards, taken out */
static BOOL entry(BOOL make, HKEY root, const WCHAR *key, const WCHAR *name, const WCHAR *value)
{
    HKEY k;
    LONG r;
    if (!make) {
        LONG (WINAPI *del)(HKEY, PCWSTR, REGSAM, DWORD) = (void *)GetProcAddress(GetModuleHandleW(L"advapi32.dll"), "RegDeleteKeyExW");
        return !del(root, key, KEY_WOW64_64KEY, 0);
    }
    if ((r = RegCreateKeyExW(root, key, 0, NULL, 0, KEY_ALL_ACCESS | KEY_WOW64_64KEY, NULL, &k, NULL))) return FALSE;
    if (name) r = RegSetValueExW(k, name, 0, REG_SZ, (const BYTE *)value, (vx_wcslen(value) + 1) * 2);
    RegCloseKey(k);
    return !r;
}
/* program 0: the machine's, 1: this user's, 2: this user's, managed, 3: another user's */
static BOOL entries(BOOL make)
{
    static const struct { int c, p; const WCHAR *path; } t[] = { { 0, 0, L"C?\\windows\\win.ini" }, { 0, 1, L"C?\\windows\\win.ini" }, { 0, 2, L"C?\\windows\\win.ini" }, { 0, 3, L"C?\\windows\\win.ini" },
        { 1, 0, L"C:\\nothing\\here.dll" }, { 1, 1, L"02:\\SOFTWARE\\Microsoft\\" }, { 1, 2, L"02:\\SOFTWARE\\NoSuchKey\\" }, { 2, 0, L"" }, { 2, 1, L"C:\\windows\\" }, { 2, 2, L"22:\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\ProgramFilesDir" } };
    WCHAR b[400];
    const WCHAR *sid;
    unsigned i;
    BOOL ok = TRUE;
    wsprintfW(b, L"SOFTWARE\\Classes\\Installer\\Products\\%s", g_pg[0]); ok &= entry(make, HKEY_LOCAL_MACHINE, b, NULL, NULL);
    wsprintfW(b, L"Software\\Microsoft\\Installer\\Products\\%s", g_pg[1]); ok &= entry(make, HKEY_CURRENT_USER, b, NULL, NULL);
    wsprintfW(b, INST L"Managed\\%s\\Installer\\Products\\%s", g_me, g_pg[2]); ok &= entry(make, HKEY_LOCAL_MACHINE, b, NULL, NULL);
    for (i = 0; i < 4 + sizeof(t) / sizeof(*t); i++) {
        int p = i < 4 ? (int)i : t[i - 4].p;
        sid = p == 0 ? L"S-1-5-18" : p == 3 ? other : g_me;
        if (i < 4) { wsprintfW(b, INST L"UserData\\%s\\Products\\%s\\InstallProperties", sid, g_pg[p]); ok &= entry(make, HKEY_LOCAL_MACHINE, b, L"DisplayName", L"vx test"); if (!make) { b[vx_wcslen(b) - 18] = 0; entry(FALSE, HKEY_LOCAL_MACHINE, b, NULL, NULL); } }
        else { wsprintfW(b, INST L"UserData\\%s\\Components\\%s", sid, g_cg[t[i - 4].c]); ok &= entry(make, HKEY_LOCAL_MACHINE, b, g_pg[p], t[i - 4].path) || !make; }
    }
    if (!make) {
        static const WCHAR *const sub[] = { L"\\Products", L"\\Components", L"" };
        for (i = 0; i < 3; i++) { wsprintfW(b, INST L"UserData\\%s%s", other, sub[i]); entry(FALSE, HKEY_LOCAL_MACHINE, b, NULL, NULL); }
        for (i = 0; i < 2; i++) { wsprintfW(b, INST L"UserData\\%s%s", g_me, sub[i]); entry(FALSE, HKEY_LOCAL_MACHINE, b, NULL, NULL); }      /* (fails where the user has programs) */
        for (i = 0; i < 3; i++) { static const WCHAR *const m[] = { L"\\Installer\\Products", L"\\Installer", L"" }; wsprintfW(b, INST L"Managed\\%s%s", g_me, m[i]); entry(FALSE, HKEY_LOCAL_MACHINE, b, NULL, NULL); }
    }
    return ok;
}

static WCHAR g_seen[300];
static WCHAR number(const WCHAR *g, const WCHAR *const *of, int n) { int i; for (i = 0; i < n; i++) if (!vx_wcsicmp(g, of[i])) return (WCHAR)('0' + i); return '?'; }
/* "2a": program (or component) 2, managed (a), unmanaged (b), of another user (c), the machine's (d); then the end */
static const WCHAR *list(clients_t f, comps_t f2, const WCHAR *sid, DWORD ctx)
{
    DWORD i, at = 0;
    UINT r;
    int again = 0;                      /* (see NEW below) */
    for (i = 0; i < 200000; i++) {
        WCHAR g[39] = { 0 }, s[200] = L"-", n;
        DWORD c = 99, len = 200;
        if ((r = f ? f(CG[0], sid, ctx, i, g, &c, s, &len) : f2(sid, ctx, i, g, &c, s, &len))) { if (!bp_vx && !i && !again++ && r == ERROR_INVALID_PARAMETER) { i--; continue; } break; }
        n = f ? number(g, G, 4) : number(g, CG, 3);
        if (n == '?' || at > 200) continue;             /* (what is really installed here) */
        if (len != vx_wcslen(s) || (c == 4) != !len) n = '!';
        g_seen[at++] = n;
        g_seen[at++] = c == 1 ? 'a' : c == 4 ? 'd' : !vx_wcscmp(s, other) ? 'c' : 'b';
    }
    wsprintfW(g_seen + at, L" %u", i == 200000 ? 0 : r);
    return g_seen;
}
static void seen(int line, const WCHAR *got, const WCHAR *want)
{
    if (vx_wcscmp(got, want)) INFO(L"  line %d: '%s', not '%s'\r\n", line, got, want);
    bp_check(!vx_wcscmp(got, want), "the right list", line, 0);
}
/* Windows' own keeps where it was: the first call of another list can fail, and the second is right */
#define NEW(call) ({ UINT r_ = call; if (!bp_vx && r_ == ERROR_INVALID_PARAMETER) r_ = call; r_; })
#define SEEN(call, want) seen(__LINE__, call, want)

void t_msi(void)
{
    FN(ms, MsiEnumClientsExW, UINT, (PCWSTR, PCWSTR, DWORD, DWORD, WCHAR *, DWORD *, WCHAR *, DWORD *));
    FN(ms, MsiEnumComponentsExW, UINT, (PCWSTR, DWORD, DWORD, WCHAR *, DWORD *, WCHAR *, DWORD *));
    FN(ms, MsiGetComponentPathExW, int, (PCWSTR, PCWSTR, PCWSTR, DWORD, WCHAR *, DWORD *));
    FN(ms, MsiEnumClientsExA, UINT, (PCSTR, PCSTR, DWORD, DWORD, char *, DWORD *, char *, DWORD *));
    FN(ms, MsiEnumComponentsExA, UINT, (PCSTR, DWORD, DWORD, char *, DWORD *, char *, DWORD *));
    FN(ms, MsiGetComponentPathExA, int, (PCSTR, PCSTR, PCSTR, DWORD, char *, DWORD *));
    static const struct { int p, c; const WCHAR *sid; DWORD ctx; int st; const WCHAR *path; } t[] = {
        { 0, 0, NULL, 4, INSTALLSTATE_LOCAL, L"C:\\windows\\win.ini" }, { 0, 0, NULL, 7, INSTALLSTATE_LOCAL, L"C:\\windows\\win.ini" }, { 0, 0, NULL, 3, INSTALLSTATE_UNKNOWN, NULL }, { 0, 1, NULL, 4, INSTALLSTATE_ABSENT, L"C:\\nothing\\here.dll" }, { 0, 2, NULL, 4, INSTALLSTATE_NOTUSED, L"" },
        { 1, 0, NULL, 2, INSTALLSTATE_LOCAL, L"C:\\windows\\win.ini" }, { 1, 0, NULL, 1, INSTALLSTATE_UNKNOWN, NULL }, { 1, 0, NULL, 4, INSTALLSTATE_UNKNOWN, NULL }, { 1, 1, g_me, 3, INSTALLSTATE_LOCAL, L"02:\\SOFTWARE\\Microsoft\\" }, { 1, 2, L"S-1-1-0", 2, INSTALLSTATE_LOCAL, L"C:\\windows\\" },
        { 2, 0, g_me, 1, INSTALLSTATE_LOCAL, L"C:\\windows\\win.ini" }, { 2, 0, NULL, 2, INSTALLSTATE_UNKNOWN, NULL }, { 2, 1, NULL, 7, INSTALLSTATE_ABSENT, L"02:\\SOFTWARE\\NoSuchKey\\" }, { 2, 2, NULL, 1, INSTALLSTATE_LOCAL, L"22:\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\ProgramFilesDir" },
        { 3, 0, NULL, 7, INSTALLSTATE_UNKNOWN, NULL }, { 3, 0, other, 2, INSTALLSTATE_LOCAL, L"C:\\windows\\win.ini" }, { 3, 0, L"S-1-1-0", 7, INSTALLSTATE_LOCAL, L"C:\\windows\\win.ini" }, { 3, 1, other, 7, INSTALLSTATE_UNKNOWN, NULL },
        { 0, 0, g_me, 4, INSTALLSTATE_INVALIDARG, NULL }, { 0, 0, NULL, 8, INSTALLSTATE_INVALIDARG, NULL }, { 0, 0, L"rubbish", 7, INSTALLSTATE_UNKNOWN, NULL } };
    BYTE u[200];
    WCHAR g[39], s[200], win[MAX_PATH];
    char ga[39], sa[200], ca[39], pa[39];
    HANDLE tok;
    WCHAR *str;
    DWORD n = sizeof(u), i, c;
    if (!pMsiEnumClientsExW || !pMsiEnumComponentsExW || !pMsiGetComponentPathExW || !pMsiEnumClientsExA || !pMsiEnumComponentsExA || !pMsiGetComponentPathExA || (bp_vx && !bp_vista_only()) || (bp_wine && (bp_vx ? !bp_vista_only() : bp_builtin(ms)))) return;
    for (i = 0; i < 4; i++) pack(G[i], g_pg[i]);
    for (i = 0; i < 3; i++) pack(CG[i], g_cg[i]);
    OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok); GetTokenInformation(tok, TokenUser, u, sizeof(u), &n); CloseHandle(tok);
    ConvertSidToStringSidW(((TOKEN_USER *)u)->User.Sid, &str); vx_wcscpyn(g_me, str, 200); LocalFree(str);
    /* wrong inputs */
    EQ(pMsiEnumClientsExW(L"xyz", NULL, 7, 0, g, &c, NULL, NULL), ERROR_INVALID_PARAMETER); EQ(pMsiEnumClientsExW(NULL, NULL, 7, 0, g, &c, NULL, NULL), ERROR_INVALID_PARAMETER);
    EQ(pMsiEnumClientsExW(CG[0], NULL, 7, 0, g, &c, s, NULL), ERROR_INVALID_PARAMETER); EQ(pMsiEnumClientsExW(CG[0], g_me, 4, 0, g, &c, NULL, NULL), ERROR_INVALID_PARAMETER); EQ(pMsiEnumComponentsExW(L"rubbish", 7, 0, g, &c, NULL, NULL), ERROR_INVALID_PARAMETER);
    EQ(pMsiEnumComponentsExW(NULL, 8, 0, g, &c, NULL, NULL), ERROR_INVALID_PARAMETER); if (bp_vx) EQ(pMsiEnumComponentsExW(NULL, 0, 0, g, &c, NULL, NULL), ERROR_NO_MORE_ITEMS); EQ(pMsiEnumClientsExW(G[0], NULL, 7, 0, g, &c, NULL, NULL), ERROR_NO_MORE_ITEMS);
    EQ(pMsiGetComponentPathExW(NULL, CG[0], NULL, 4, NULL, NULL), INSTALLSTATE_INVALIDARG); EQ(pMsiGetComponentPathExW(G[0], L"q", NULL, 4, NULL, NULL), INSTALLSTATE_INVALIDARG);
    if (bp_vx) EQ(pMsiEnumClientsExW(CG[0], L"S-1-5-18", 2, 0, g, &c, NULL, NULL), ERROR_INVALID_PARAMETER);        /* (as Microsoft Learn has it; Windows 7 lists) */
    if (!entries(TRUE)) { INFO(L"  not an administrator: no entries, no lists\r\n"); entries(FALSE); return; }
    SEEN(list(pMsiEnumClientsExW, NULL, NULL, 1), L"2a 259"); SEEN(list(pMsiEnumClientsExW, NULL, NULL, 2), L"1b 259"); SEEN(list(pMsiEnumClientsExW, NULL, NULL, 4), L"0d 259"); SEEN(list(pMsiEnumClientsExW, NULL, NULL, 7), L"2a1b0d 259"); SEEN(list(pMsiEnumClientsExW, NULL, g_me, 3), L"2a1b 259");
    { const WCHAR *l = list(pMsiEnumClientsExW, NULL, L"s-1-1-0", 7); OK(!vx_wcscmp(l, L"2a1b3c0d 259") || !vx_wcscmp(l, L"2a3c1b0d 259")); }       /* (users in any order) */
    SEEN(list(pMsiEnumClientsExW, NULL, other, 7), L"3c0d 259"); SEEN(list(pMsiEnumClientsExW, NULL, L"S-1-5-21-9-9-9-9", 7), L" 87");
    list(NULL, pMsiEnumComponentsExW, NULL, 1); SEEN(g_seen, L"0a1a2a 259"); SEEN(list(NULL, pMsiEnumComponentsExW, NULL, 2), L"0b1b2b 259"); SEEN(list(NULL, pMsiEnumComponentsExW, other, 3), L"0c 259"); SEEN(list(NULL, pMsiEnumComponentsExW, NULL, 7), L"0a1a2a0b1b2b0d1d2d 259");
    n = 3; EQ(NEW(pMsiEnumClientsExW(CG[0], g_me, 3, 0, g, &c, s, &n)), ERROR_MORE_DATA); EQ(n, vx_wcslen(g_me)); OK(!s[0]); EQ(number(g, G, 4), '2');
    EQ(pMsiEnumClientsExW(CG[0], g_me, 3, 0, g, &c, s, &n), ERROR_MORE_DATA); n++; EQ(pMsiEnumClientsExW(CG[0], g_me, 3, 0, NULL, NULL, s, &n), ERROR_SUCCESS); OK(!vx_wcscmp(s, g_me)); EQ(n, vx_wcslen(g_me));
    GetWindowsDirectoryW(win, MAX_PATH);
    for (i = 0; i < sizeof(t) / sizeof(*t); i++) {
        int st;
        n = 200; s[0] = '-'; s[1] = 0;
        if (vx_wcsicmp(win, L"C:\\windows") && t[i].path && t[i].path[0] == 'C') continue;
        st = pMsiGetComponentPathExW(G[t[i].p], CG[t[i].c], t[i].sid, t[i].ctx, s, &n);
        if (st != t[i].st) INFO(L"  path %u: %d, not %d\r\n", i, st, t[i].st);
        EQ(st, t[i].st); if (t[i].path) { OK(!vx_wcsicmp(s, t[i].path)); EQ(n, vx_wcslen(t[i].path)); }
    }
    n = 5; vx_wcscpyn(s, L"zz", 5); EQ(pMsiGetComponentPathExW(G[0], CG[0], NULL, 4, s, &n), INSTALLSTATE_MOREDATA); EQ(n, 18); OK(!vx_wcscmp(s, L"zz")); EQ(pMsiGetComponentPathExW(G[0], CG[0], NULL, 4, s, &n), INSTALLSTATE_MOREDATA);
    n++; EQ(pMsiGetComponentPathExW(G[0], CG[0], NULL, 4, s, &n), INSTALLSTATE_LOCAL); EQ(pMsiGetComponentPathExW(G[0], CG[0], NULL, 4, NULL, NULL), INSTALLSTATE_LOCAL); EQ(pMsiGetComponentPathExW(G[0], CG[0], NULL, 4, s, NULL), INSTALLSTATE_INVALIDARG);
    /* the forms for the program's own character set */
    WideCharToMultiByte(CP_ACP, 0, CG[0], -1, ca, 39, NULL, NULL); WideCharToMultiByte(CP_ACP, 0, G[0], -1, pa, 39, NULL, NULL);
    n = 200; EQ(NEW(pMsiEnumClientsExA(ca, NULL, 4, 0, ga, &c, sa, &n)), ERROR_SUCCESS); OK(!vx_strcmp(ga, pa)); EQ(c, 4); EQ(n, 0); EQ(sa[0], 0); EQ(pMsiEnumClientsExA(ca, NULL, 4, 1, ga, &c, sa, &n), ERROR_NO_MORE_ITEMS);
    n = 200; EQ(NEW(pMsiEnumComponentsExA(NULL, 1, 0, ga, &c, sa, &n)), ERROR_SUCCESS); EQ(c, 1); EQ(n, vx_wcslen(g_me)); EQ(ga[0], '{'); EQ(lstrlenA(sa), n); EQ(lstrlenA(ga), 38);
    n = 200; EQ(pMsiGetComponentPathExA(pa, ca, NULL, 4, sa, &n), INSTALLSTATE_LOCAL); EQ(n, 18); EQ(lstrlenA(sa), 18); n = 18; EQ(pMsiGetComponentPathExA(pa, ca, NULL, 4, sa, &n), INSTALLSTATE_MOREDATA); if (bp_vx) EQ(n, 18);
    entries(FALSE);
    if (!bp_vx) pMsiEnumClientsExW(CG[0], NULL, 7, 0, g, &c, NULL, NULL);
    SEEN(list(pMsiEnumClientsExW, NULL, NULL, 7), L" 259");
}
