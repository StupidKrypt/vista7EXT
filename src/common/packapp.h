/* packapp.h - the program behind a package's name ("Claude_pzs8sxrjxfjjc!Claude", as in shell:AppsFolder\...), for the
 * packages that msifix installed (it writes the list, src/msifix/msix.c list_package). Windows before 8 has no such
 * folder, 8 and 8.1 do not know these programs in theirs. */
#ifndef VX_PACKAPP_H
#define VX_PACKAPP_H
#include "vx.h"

static BOOL package_app(const WCHAR *name, WCHAR *exe /* MAX_PATH */)
{
    WCHAR key[160], family[120], dir[MAX_PATH], *apps, *p;
    const WCHAR *bar = NULL, *app = NULL;
    DWORD t, n;
    HKEY k;
    BOOL ok = FALSE;
    SIZE_T i, len = vx_wcslen(name);
    for (i = 0; i < len; i++) { if (name[i] == '_' && !app) bar = name + i; if (name[i] == '!' && !app) app = name + i + 1; if (name[i] == '\\' || name[i] == '/') return FALSE; }
    if (!bar || !app || !*app || bar - name > 60 || app - name > 100) return FALSE;
    vx_wcscpyn(key, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\VistaExt.", 160);
    i = vx_wcslen(key);
    vx_memcpy(key + i, name, (SIZE_T)(bar - name) * sizeof(WCHAR));
    key[i + (SIZE_T)(bar - name)] = 0;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, key, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) return FALSE;
    n = sizeof(family) - 2;
    if (!RegQueryValueExW(k, L"PackageFamily", NULL, &t, (BYTE *)family, &n) && t == REG_SZ) {
        family[n / sizeof(WCHAR)] = 0;
        n = sizeof(dir) - 2;
        ok = vx_wcslen(family) == (SIZE_T)(app - 1 - name) && !vx_wcsnicmp(family, name, (SIZE_T)(app - 1 - name)) &&
             !RegQueryValueExW(k, L"InstallLocation", NULL, &t, (BYTE *)dir, &n) && t == REG_SZ;
        dir[ok ? n / sizeof(WCHAR) : 0] = 0;
    }
    if (ok) {
        ok = FALSE; n = 0;
        if (!RegQueryValueExW(k, L"PackageApps", NULL, &t, NULL, &n) && t == REG_MULTI_SZ && n && n < 1 << 20 &&
            (apps = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n + 4))) {
            if (!RegQueryValueExW(k, L"PackageApps", NULL, &t, (BYTE *)apps, &n))
                for (len = vx_wcslen(app), p = apps; *p && !ok; p += vx_wcslen(p) + 1)
                    if (!vx_wcsnicmp(p, app, len) && p[len] == '=' && vx_wcslen(dir) + vx_wcslen(p + len) < MAX_PATH) {
                        wsprintfW(exe, L"%s\\%s", dir, p + len + 1);
                        ok = TRUE;
                    }
            HeapFree(GetProcessHeap(), 0, apps);
        }
    }
    RegCloseKey(k);
    return ok && GetFileAttributesW(exe) != INVALID_FILE_ATTRIBUTES;
}

/* the same for a command line or a file name with "shell:AppsFolder\<name>" in it; *from: where that begins */
static BOOL package_text(const WCHAR *text, const WCHAR **from, WCHAR *exe /* MAX_PATH */)
{
    static const WCHAR folder[] = L"shell:AppsFolder\\";
    WCHAR name[200];
    SIZE_T n = 0;
    for (; text && *text; text++) {
        if ((*text != 's' && *text != 'S') || vx_wcsnicmp(text, folder, 17)) continue;
        *from = text;
        for (text += 17; text[n] && text[n] != '"' && text[n] != ' ' && n < 199; n++) name[n] = text[n];
        name[n] = 0;
        return package_app(name, exe);
    }
    return FALSE;
}
#endif
