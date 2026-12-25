/* components.c - msi: Windows Installer 5's MsiEnumClientsEx, MsiEnumComponentsEx and MsiGetComponentPathEx,
 * for Vista's 4.0 and 4.5 (Microsoft Learn, msi.h).
 *
 * The older installer writes down the same: HKLM\...\Installer\UserData\<user>\Components\<component> has
 * one value per program, the key path. All of the machine is the user S-1-5-18; a program of one user is
 * "managed" if an administrator allowed it (Installer\Managed\<user>). This only reads. Order, errors and
 * lengths are as Windows 7's own gives them for the same entries. */
#include "../common/vx.h"
#include <msi.h>
#include <sddl.h>

#if VX_OS < 601
#define INSTALLER L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Installer\\"
#define SYSTEM_SID L"S-1-5-18"
#define SID_MAX 190                     /* characters of the longest SID, with its end */
enum { MANAGED = 1, UNMANAGED = 2, MACHINE = 4 };

/* {12345678-...} as the installer writes it in names: every group backwards */
static const BYTE g_order[32] = { 8, 7, 6, 5, 4, 3, 2, 1, 13, 12, 11, 10, 18, 17, 16, 15, 21, 20, 23, 22, 26, 25, 28, 27, 30, 29, 32, 31, 34, 33, 36, 35 };
static BOOL pack(const WCHAR *guid, WCHAR *out /* 33 */)
{
    int i;
    if (!guid || vx_wcslen(guid) != 38 || guid[0] != '{' || guid[37] != '}' || guid[9] != '-' || guid[14] != '-' || guid[19] != '-' || guid[24] != '-') return FALSE;
    for (i = 0; i < 32; i++) {
        WCHAR c = guid[g_order[i]];
        if (c >= 'a' && c <= 'f') c -= 32;
        if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F'))) return FALSE;
        out[i] = c;
    }
    out[32] = 0;
    return TRUE;
}
static void unpack(const WCHAR *packed, WCHAR *guid /* 39 */)
{
    int i;
    vx_wcscpyn(guid, L"{00000000-0000-0000-0000-000000000000}", 39);
    for (i = 0; i < 32; i++) guid[g_order[i]] = packed[i];
}

static HKEY key(const WCHAR *a, const WCHAR *b, const WCHAR *c, const WCHAR *d)
{
    WCHAR p[400];
    HKEY k;
    vx_wcscpyn(p, INSTALLER, ARRAYSIZE(p));
    vx_wcscatn(p, a, ARRAYSIZE(p)); vx_wcscatn(p, b, ARRAYSIZE(p)); vx_wcscatn(p, c, ARRAYSIZE(p)); vx_wcscatn(p, d, ARRAYSIZE(p));
    return RegOpenKeyExW(HKEY_LOCAL_MACHINE, p, 0, KEY_READ | KEY_WOW64_64KEY, &k) ? NULL : k;
}

static BOOL is_managed(const WCHAR *sid, const WCHAR *product)
{
    HKEY k = key(L"Managed\\", sid, L"\\Installer\\Products\\", product);
    if (k) RegCloseKey(k);
    return k != NULL;
}

/* ---- whose programs ---- */
typedef struct { DWORD ctx; BOOL all; WCHAR sid[SID_MAX]; } scope;

static BOOL my_sid(WCHAR *out)
{
    BYTE b[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE];
    HANDLE t;
    DWORD n;
    WCHAR *s;
    BOOL ok;
    if (!OpenThreadToken(GetCurrentThread(), TOKEN_QUERY, TRUE, &t) && !OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t)) return FALSE;
    ok = GetTokenInformation(t, TokenUser, b, sizeof(b), &n) && ConvertSidToStringSidW(((TOKEN_USER *)b)->User.Sid, &s);
    CloseHandle(t);
    if (!ok) return FALSE;
    vx_wcscpyn(out, s, SID_MAX);
    LocalFree(s);
    return TRUE;
}

static BOOL administrator(void)
{
    BYTE sid[SECURITY_MAX_SID_SIZE];
    DWORD n = sizeof(sid);
    BOOL in = FALSE;
    return CreateWellKnownSid(WinBuiltinAdministratorsSid, NULL, sid, &n) && CheckTokenMembership(NULL, sid, &in) && in;
}

static UINT whose(const WCHAR *user, DWORD ctx, scope *s)
{
    WCHAR me[SID_MAX];
    PSID sid;
    HKEY k;
    if (ctx & ~7u) return ERROR_INVALID_PARAMETER;
    vx_memset(s, 0, sizeof(*s));
    s->ctx = ctx;
    if (!my_sid(me)) return ERROR_FUNCTION_FAILED;
    if (!user) { vx_wcscpyn(s->sid, me, SID_MAX); return ERROR_SUCCESS; }
    if (ctx == MACHINE || vx_wcslen(user) >= SID_MAX || !vx_wcsicmp(user, SYSTEM_SID) || !ConvertStringSidToSidW(user, &sid)) return ERROR_INVALID_PARAMETER;
    LocalFree(sid);
    vx_wcscpyn(s->sid, user, SID_MAX);
    s->all = !vx_wcsicmp(user, L"S-1-1-0");
    if (!ctx || !vx_wcsicmp(user, me)) return ERROR_SUCCESS;
    if (!administrator()) return ERROR_ACCESS_DENIED;
    if (!s->all) {
        if (!(k = key(L"UserData\\", user, L"", L""))) return ERROR_INVALID_PARAMETER;       /* nobody here */
        RegCloseKey(k);
    }
    return ERROR_SUCCESS;
}

/* The places to look in, one after the other: managed, unmanaged (each for all the users asked for), machine.
 * FALSE: no more. */
static BOOL place(const scope *s, DWORD n, DWORD *ctx, WCHAR *sid)
{
    DWORD c, i, users = 1;
    HKEY k = NULL;
    BOOL ok = FALSE;
    if (s->all && (k = key(L"UserData", L"", L"", L"")) && RegQueryInfoKeyW(k, NULL, NULL, NULL, &users, NULL, NULL, NULL, NULL, NULL, NULL, NULL)) users = 0;
    if (s->all && !k) users = 0;
    for (c = MANAGED; c <= UNMANAGED && !ok; c <<= 1) if (s->ctx & c) for (i = 0; i < users && !ok; i++) {
        if (!s->all) vx_wcscpyn(sid, s->sid, SID_MAX);
        else {
            DWORD len = SID_MAX;
            if (RegEnumKeyExW(k, i, sid, &len, NULL, NULL, NULL, NULL) || !vx_wcsicmp(sid, SYSTEM_SID)) continue;
        }
        if (n--) continue;
        *ctx = c;
        ok = TRUE;
    }
    if (k) RegCloseKey(k);
    if (ok) return TRUE;
    if (n || !(s->ctx & MACHINE)) return FALSE;
    *ctx = MACHINE;
    vx_wcscpyn(sid, SYSTEM_SID, SID_MAX);
    return TRUE;
}

/* the i-th program that has the component, of those in this context */
static BOOL client(HKEY comp, const WCHAR *sid, DWORD ctx, DWORD *at, WCHAR *product /* 33 */)
{
    WCHAR name[40];
    DWORD n;
    LONG r;
    for (;; ) {
        n = ARRAYSIZE(name);
        r = RegEnumValueW(comp, (*at)++, name, &n, NULL, NULL, NULL, NULL);
        if (r == ERROR_MORE_DATA) continue;
        if (r) return FALSE;
        if (n != 32 || (ctx != MACHINE && is_managed(sid, name) != (ctx == MANAGED))) continue;
        vx_wcscpyn(product, name, 33);
        return TRUE;
    }
}

/* ---- where an enumeration stands: the next call goes on from there instead of counting anew ---- */
typedef struct { scope s; WCHAR comp[33]; DWORD next, place, at; } cursor;
static cursor g_cur[2];
static SRWLOCK g_lock = SRWLOCK_INIT;

static cursor *resume(int which, const scope *s, const WCHAR *comp, DWORD index, cursor *c)
{
    AcquireSRWLockShared(&g_lock);
    *c = g_cur[which];
    ReleaseSRWLockShared(&g_lock);
    if (!index || c->next != index || c->s.ctx != s->ctx || vx_wcsicmp(c->s.sid, s->sid) || vx_wcscmp(c->comp, comp)) {
        vx_memset(c, 0, sizeof(*c));
        c->s = *s;
        vx_wcscpyn(c->comp, comp, 33);
    }
    return c;
}

static UINT answer(int which, cursor *c, DWORD ctx, const WCHAR *sid, const WCHAR *packed, WCHAR *guid, MSIINSTALLCONTEXT *pctx, WCHAR *out, DWORD *len)
{
    DWORD n = ctx == MACHINE ? 0 : (DWORD)vx_wcslen(sid), room = len ? *len : 0;
    if (guid) unpack(packed, guid);
    if (pctx) *pctx = (MSIINSTALLCONTEXT)ctx;
    if (len) *len = n;
    if (len && room <= n) { if (out && room) *out = 0; return ERROR_MORE_DATA; }
    if (out) vx_wcscpyn(out, n ? sid : L"", n + 1);
    AcquireSRWLockExclusive(&g_lock);
    g_cur[which] = *c;
    ReleaseSRWLockExclusive(&g_lock);
    return ERROR_SUCCESS;
}

VX_EXPORT UINT WINAPI vx_MsiEnumClientsExW(PCWSTR component, PCWSTR user, DWORD context, DWORD index, WCHAR *product, MSIINSTALLCONTEXT *pctx, WCHAR *sid, DWORD *len)
{
    WCHAR comp[33], who[SID_MAX], found[33];
    scope s;
    cursor c;
    DWORD ctx;
    HKEY k;
    UINT r;
    BOOL ok;
    VX_TRACE("MsiEnumClientsEx");
    if (!pack(component, comp) || (sid && !len)) return ERROR_INVALID_PARAMETER;
    if ((r = whose(user, context, &s))) return r;
    for (resume(0, &s, comp, index, &c); place(&s, c.place, &ctx, who); c.place++, c.at = 0) {
        if (!(k = key(L"UserData\\", who, L"\\Components\\", comp))) continue;
        while ((ok = client(k, who, ctx, &c.at, found)) && c.next++ != index) ;
        RegCloseKey(k);
        if (ok) return answer(0, &c, ctx, who, found, product, pctx, sid, len);
    }
    return ERROR_NO_MORE_ITEMS;
}

VX_EXPORT UINT WINAPI vx_MsiEnumComponentsExW(PCWSTR user, DWORD context, DWORD index, WCHAR *component, MSIINSTALLCONTEXT *pctx, WCHAR *sid, DWORD *len)
{
    WCHAR who[SID_MAX], found[33], name[40];
    scope s;
    cursor c;
    DWORD ctx, n, at;
    HKEY all, k;
    UINT r;
    LONG e;
    VX_TRACE("MsiEnumComponentsEx");
    if (sid && !len) return ERROR_INVALID_PARAMETER;
    if ((r = whose(user, context, &s))) return r;
    for (resume(1, &s, L"", index, &c); place(&s, c.place, &ctx, who); c.place++, c.at = 0) {
        if (!(all = key(L"UserData\\", who, L"\\Components", L""))) continue;
        for (;; ) {
            n = ARRAYSIZE(name);
            e = RegEnumKeyExW(all, c.at++, name, &n, NULL, NULL, NULL, NULL);
            if (e && e != ERROR_MORE_DATA) break;
            if (e || n != 32) continue;
            if (ctx != MACHINE) {       /* once for each kind of program that has it */
                BOOL ok;
                if (RegOpenKeyExW(all, name, 0, KEY_READ | KEY_WOW64_64KEY, &k)) continue;
                at = 0;
                ok = client(k, who, ctx, &at, found);
                RegCloseKey(k);
                if (!ok) continue;
            }
            if (c.next++ != index) continue;
            RegCloseKey(all);
            return answer(1, &c, ctx, who, name, component, pctx, sid, len);
        }
        RegCloseKey(all);
    }
    return ERROR_NO_MORE_ITEMS;
}

/* ---- MsiGetComponentPathEx ---- */
/* "02:\key\" or "02:\key\value"; 20 more: the 64-bit half of the registry */
static BOOL in_registry(const WCHAR *path, const WCHAR *sid, DWORD ctx)
{
    static const HKEY roots[] = { HKEY_CLASSES_ROOT, HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE, HKEY_USERS };
    DWORD root = path[1] - '0', n, i;
    REGSAM view = path[0] >= '2' ? KEY_WOW64_64KEY : KEY_WOW64_32KEY;
    WCHAR *p, me[SID_MAX];
    const WCHAR *value = NULL;
    HKEY k, from;
    BOOL ok = FALSE;
    if (root > 3 || path[3] != '\\') return FALSE;
    from = roots[root];
    n = (DWORD)vx_wcslen(path + 4);
    if (!(p = LocalAlloc(LPTR, (n + SID_MAX + 2) * sizeof(WCHAR)))) return FALSE;
    if (root == 1 && ctx != MACHINE && my_sid(me) && vx_wcsicmp(me, sid)) {        /* another user's */
        from = HKEY_USERS;
        vx_wcscpyn(p, sid, SID_MAX);
        vx_wcscatn(p, L"\\", SID_MAX + 1);
    }
    vx_wcscatn(p, path + 4, n + SID_MAX + 2);
    n = (DWORD)vx_wcslen(p);
    if (n && p[n - 1] == '\\') p[n - 1] = 0;
    else {
        for (i = n; i && p[i - 1] != '\\'; i--) ;
        value = p + i;
        if (i) p[i - 1] = 0;
    }
    if (!RegOpenKeyExW(from, value == p ? NULL : p, 0, KEY_QUERY_VALUE | view, &k)) {
        ok = !value || !RegQueryValueExW(k, value, NULL, NULL, NULL, NULL);
        RegCloseKey(k);
    }
    LocalFree(p);
    return ok;
}

static BOOL on_disk(const WCHAR *path)
{
    DWORD a;
#ifndef _WIN64
    void *old;
    BOOL off = Wow64DisableWow64FsRedirection(&old);        /* the installer means System32 when it says so */
#endif
    a = GetFileAttributesW(path);
#ifndef _WIN64
    if (off) Wow64RevertWow64FsRedirection(old);
#endif
    return a != INVALID_FILE_ATTRIBUTES;
}

static BOOL digit(WCHAR c) { return c >= '0' && c <= '9'; }

VX_EXPORT INSTALLSTATE WINAPI vx_MsiGetComponentPathExW(PCWSTR product, PCWSTR component, PCWSTR user, MSIINSTALLCONTEXT context, WCHAR *out, DWORD *len)
{
    WCHAR prod[33], comp[33], who[SID_MAX], me[SID_MAX], *v = NULL;
    scope s;
    DWORD i, ctx, n, type, room = len ? *len : 0;
    INSTALLSTATE st = INSTALLSTATE_UNKNOWN;
    HKEY k;
    VX_TRACE("MsiGetComponentPathEx");
    if (!pack(product, prod) || !pack(component, comp) || (out && !len) || ((DWORD)context & ~7u) ||
        (user && (context == MSIINSTALLCONTEXT_MACHINE || !vx_wcsicmp(user, SYSTEM_SID)))) {
        if (out && room) *out = 0;
        return INSTALLSTATE_INVALIDARG;
    }
    if (whose(user, context, &s)) s.ctx = 0;            /* a user that is not here: nothing known */
    for (i = 0; !v && place(&s, i, &ctx, who); i++) {
        if (ctx != MACHINE && is_managed(who, prod) != (ctx == MANAGED)) continue;
        if (!(k = key(L"UserData\\", who, L"\\Components\\", comp))) continue;
        if (!RegQueryValueExW(k, prod, NULL, &type, NULL, &n) && (type == REG_SZ || type == REG_MULTI_SZ) && (v = LocalAlloc(LPTR, n + 2 * sizeof(WCHAR))) &&
            RegQueryValueExW(k, prod, NULL, &type, (BYTE *)v, &n)) { LocalFree(v); v = NULL; }
        RegCloseKey(k);
        if (v) break;
    }
    if (!v) { if (out && room) *out = 0; return st; }
    if (!v[0]) st = INSTALLSTATE_NOTUSED;
    else if (digit(v[0]) && digit(v[1]) && v[2] == ':') st = in_registry(v, who, ctx) ? INSTALLSTATE_LOCAL : INSTALLSTATE_ABSENT;
    else if (digit(v[0]) && digit(v[1])) {              /* run from where it was installed from: the older function knows the way there */
        LocalFree(v);
        if (user && !(my_sid(me) && !vx_wcsicmp(me, who))) return INSTALLSTATE_SOURCEABSENT;
        return MsiGetComponentPathW(product, component, out, len);
    } else {
        if (v[1] == '?') v[1] = ':';                    /* (a shared file is marked so) */
        st = on_disk(v) ? INSTALLSTATE_LOCAL : INSTALLSTATE_ABSENT;
    }
    n = (DWORD)vx_wcslen(v);
    if (len) {
        *len = n;
        if (room <= n) st = INSTALLSTATE_MOREDATA;
        else if (out) vx_wcscpyn(out, v, n + 1);
    }
    LocalFree(v);
    return st;
}

/* ---- the same with the program's own character set ---- */
static BOOL wide(const char *a, WCHAR *w, int n)
{
    w[0] = 0;
    return !a || MultiByteToWideChar(CP_ACP, 0, a, -1, w, n);
}
static void narrow(const WCHAR *w, char *a) { do *a++ = (char)*w; while (*w++); }       /* GUIDs and SIDs */

VX_EXPORT UINT WINAPI vx_MsiEnumClientsExA(PCSTR component, PCSTR user, DWORD context, DWORD index, char *product, MSIINSTALLCONTEXT *pctx, char *sid, DWORD *len)
{
    WCHAR c[64], u[SID_MAX], p[39], s[SID_MAX];
    UINT r;
    if (!component || !wide(component, c, 64) || !wide(user, u, SID_MAX) || (sid && !len)) return ERROR_INVALID_PARAMETER;
    if (len && *len > SID_MAX) *len = SID_MAX;
    r = vx_MsiEnumClientsExW(c, user ? u : NULL, context, index, p, pctx, sid ? s : NULL, len);
    if (product && (!r || r == ERROR_MORE_DATA)) narrow(p, product);
    if (sid && !r) narrow(s, sid);
    return r;
}

VX_EXPORT UINT WINAPI vx_MsiEnumComponentsExA(PCSTR user, DWORD context, DWORD index, char *component, MSIINSTALLCONTEXT *pctx, char *sid, DWORD *len)
{
    WCHAR u[SID_MAX], p[39], s[SID_MAX];
    UINT r;
    if (!wide(user, u, SID_MAX) || (sid && !len)) return ERROR_INVALID_PARAMETER;
    if (len && *len > SID_MAX) *len = SID_MAX;
    r = vx_MsiEnumComponentsExW(user ? u : NULL, context, index, p, pctx, sid ? s : NULL, len);
    if (component && (!r || r == ERROR_MORE_DATA)) narrow(p, component);
    if (sid && !r) narrow(s, sid);
    return r;
}

VX_EXPORT INSTALLSTATE WINAPI vx_MsiGetComponentPathExA(PCSTR product, PCSTR component, PCSTR user, MSIINSTALLCONTEXT context, char *out, DWORD *len)
{
    WCHAR p[64], c[64], u[SID_MAX], *w;
    DWORD n = 32768, room = len ? *len : 0, need;
    INSTALLSTATE st;
    if (!product || !component || !wide(product, p, 64) || !wide(component, c, 64) || !wide(user, u, SID_MAX) || (out && !len)) return INSTALLSTATE_INVALIDARG;
    if (!(w = LocalAlloc(LPTR, n * sizeof(WCHAR)))) return INSTALLSTATE_UNKNOWN;
    st = vx_MsiGetComponentPathExW(p, c, user ? u : NULL, context, w, &n);
    if (len && st != INSTALLSTATE_INVALIDARG && st != INSTALLSTATE_UNKNOWN) {
        need = WideCharToMultiByte(CP_ACP, 0, w, -1, NULL, 0, NULL, NULL);
        *len = need - 1;
        if (room < need) st = INSTALLSTATE_MOREDATA;
        else if (out) WideCharToMultiByte(CP_ACP, 0, w, -1, out, room, NULL, NULL);
    } else if (out && room) *out = 0;
    LocalFree(w);
    return st;
}
#endif
