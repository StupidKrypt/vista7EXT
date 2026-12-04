/* setupkind.h - is this program a setup, or a driver package? By its name, its
 * version information and its installer engine, like Windows' own installer
 * detection. Used by the service (what it does with setups: vxauto.c) and by
 * "Open with VistaExt" (vxcenter.c). Needs version.dll. */
#ifndef VX_SETUPKIND_H
#define VX_SETUPKIND_H
#include "vx.h"

static const WCHAR *setup_base_name(const WCHAR *p)
{
    const WCHAR *b = p;
    for (; *p; p++) if (*p == '\\' || *p == '/') b = p + 1;
    return b;
}

static BOOL contains_ci(const WCHAR *s, const WCHAR *w)
{
    SIZE_T n = vx_wcslen(w);
    for (; s && *s; s++) if (!vx_wcsnicmp(s, w, n)) return TRUE;
    return FALSE;
}

/* the version information strings that describe a file */
static BOOL version_strings_have(const WCHAR *path, const WCHAR **words, int nw)
{
    static const WCHAR *fields[] = { L"FileDescription", L"ProductName", L"InternalName", L"OriginalFilename" };
    DWORD h, size = GetFileVersionInfoSizeW(path, &h);
    BYTE *d;
    struct { WORD lang, cp; } *tr;
    UINT n, f, i;
    BOOL r = FALSE;
    if (!size || size > 1 << 20 || !(d = HeapAlloc(GetProcessHeap(), 0, size))) return FALSE;
    if (GetFileVersionInfoW(path, 0, size, d) && VerQueryValueW(d, L"\\VarFileInfo\\Translation", (void **)&tr, &n) && n >= 4) {
        for (f = 0; f < 4 && !r; f++) {
            WCHAR q[80], *v;
            UINT vl;
            wsprintfW(q, L"\\StringFileInfo\\%04x%04x\\%s", tr->lang, tr->cp, fields[f]);
            if (VerQueryValueW(d, q, (void **)&v, &vl) && vl)
                for (i = 0; i < (UINT)nw && !r; i++) r = contains_ci(v, words[i]);
        }
    }
    HeapFree(GetProcessHeap(), 0, d);
    return r;
}

/* the program's manifest has one of these words (installer engines name themselves there) */
static BOOL manifest_has(const WCHAR *path, const char *const *marks, int nm)
{
    HMODULE m = LoadLibraryExW(path, NULL, LOAD_LIBRARY_AS_DATAFILE);
    HRSRC r;
    BOOL found = FALSE;
    if (!m) return FALSE;
    if ((r = FindResourceW(m, MAKEINTRESOURCEW(1), MAKEINTRESOURCEW(24)))) {
        DWORD n = SizeofResource(m, r), i;
        int j;
        const char *t = LockResource(LoadResource(m, r));
        for (j = 0; t && j < nm && !found; j++) {
            SIZE_T ml = vx_strlen(marks[j]);
            for (i = 0; i + ml <= n && !found; i++) {
                SIZE_T k = 0;
                while (k < ml && (t[i + k] | 32) == (marks[j][k] | 32)) k++;
                found = k == ml;
            }
        }
    }
    FreeLibrary(m);
    return found;
}

static BOOL engine_manifest(const WCHAR *path)
{
    static const char *const marks[] = { "Nullsoft", "JR.Inno.Setup", "InstallShield", "Squirrel", "WixBundle", "setup" };
    return manifest_has(path, marks, sizeof(marks) / sizeof(marks[0]));
}

static BOOL is_setup(const WCHAR *path)
{
    static const WCHAR *words[] = { L"setup", L"install", L"instal", L"update", L"upgrade", L"bootstrap" };
    const WCHAR *b = setup_base_name(path);
    int i;
    for (i = 0; i < 6; i++) if (contains_ci(b, words[i])) return TRUE;
    return version_strings_have(path, words, 6) || engine_manifest(path);
}

static BOOL looks_like_driver(const WCHAR *path)
{
    static const WCHAR *words[] = { L"driver" };
    return contains_ci(setup_base_name(path), L"driver") || version_strings_have(path, words, 1);
}
#endif
