/* recommend.c - the settings a program needs: the Windows version it is told, and
 * extra arguments for Chromium. known.h: programs of which it is known. */
#include "patch_int.h"
#include "../common/setupkind.h"
#include "known.h"

const WCHAR *vxp_known(const WCHAR *path)
{
    static const struct { const WCHAR *file, *layer; } known[] = {
#define VX_KNOWN(f, l) { f, l },
        VX_KNOWN_PROGRAMS
#undef VX_KNOWN
    };
    const WCHAR *b = path + vx_wcslen(path);
    unsigned i;
    while (b > path && b[-1] != '\\' && b[-1] != '/') b--;
    for (i = 0; i < sizeof(known) / sizeof(known[0]); i++) if (!vx_wcsicmp(b, known[i].file)) return known[i].layer;
    return NULL;
}

static BOOL exists_in(const WCHAR *dir, const WCHAR *name)
{
    WCHAR p[MAX_PATH];
    vx_wcscpyn(p, dir, MAX_PATH);
    vx_wcscatn(p, L"\\", MAX_PATH);
    vx_wcscatn(p, name, MAX_PATH);
    return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES;
}

/* Chromium/Electron: V8's and ICU's data files, which every Chromium build
 * ships whatever the browser renames (Edge: msedge_elf.dll), or
 * chrome_elf.dll, Chromium's resource packs or an Electron app.asar - in the
 * folder or one level below (versioned folders) */
static BOOL chromium_in(const WCHAR *dir, int depth)
{
    WCHAR pat[MAX_PATH], sub[MAX_PATH];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    BOOL found = FALSE;
    if ((exists_in(dir, L"icudtl.dat") &&
         (exists_in(dir, L"v8_context_snapshot.bin") || exists_in(dir, L"snapshot_blob.bin"))) ||
        exists_in(dir, L"chrome_elf.dll") || exists_in(dir, L"msedge_elf.dll") ||
        exists_in(dir, L"libcef.dll") || exists_in(dir, L"resources\\app.asar") ||
        (exists_in(dir, L"chrome_100_percent.pak") && exists_in(dir, L"libEGL.dll")))
        return TRUE;
    if (depth >= 1) return FALSE;
    vx_wcscpyn(pat, dir, MAX_PATH);
    vx_wcscatn(pat, L"\\*", MAX_PATH);
    if ((h = FindFirstFileW(pat, &fd)) == INVALID_HANDLE_VALUE) return FALSE;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) || fd.cFileName[0] == '.') continue;
        vx_wcscpyn(sub, dir, MAX_PATH);
        vx_wcscatn(sub, L"\\", MAX_PATH);
        vx_wcscatn(sub, fd.cFileName, MAX_PATH);
        found = chromium_in(sub, depth + 1);
    } while (!found && FindNextFileW(h, &fd));
    FindClose(h);
    return found;
}

/* the oldest Windows it says it runs on (its header's subsystem version), 0x601: Windows 7 */
static DWORD oldest_windows(const WCHAR *file)
{
    DWORD size, v = 0;
    BYTE *d = read_file(file, &size);
    pe p;
    if (!d) return 0;
    if (pe_open(&p, d, size)) v = *(WORD *)(d + p.opt + 48) << 8 | (*(WORD *)(d + p.opt + 50) & 0xFF);
    release_file(d);
    return v;
}

/* A program made to run from Windows 7, 8 or 8.1 on gets along without what
 * newer ones have - if it is told so. Told "Windows 10" it uses that, some of
 * which VistaExt has not got: Telegram's media controls (WinRT) stopped it.
 * Not setups: the header is their engine's, what they put on the PC may need
 * more. NULL: the global setting is right for it (or older still). */
static const vx_osver *as_old_as(DWORD v, const WCHAR *file)
{
    WCHAR g[64];
    vx_layer l;
    int i;
    if (v < 0x601 || v > 0x603 || !vx_global_version(g, 64)) return NULL;
    vx_parse_layer(g, &l);
    if (!l.ver || (l.ver->major << 8 | l.ver->minor) <= v || is_setup(file)) return NULL;
    for (i = 0; i < vx_osver_count; i++)
        if ((vx_osvers[i].major << 8 | vx_osvers[i].minor) == v) return &vx_osvers[i];
    return NULL;
}

static const WCHAR *chromium_args(void)
{
    WCHAR e[8], sys[MAX_PATH];
    BOOL gpu = vx_setting(L"EnableGpu", 0) != 0;
    if (!gpu && GetEnvironmentVariableW(L"VX_GPU", e, 8) && e[0] == '1') gpu = TRUE;
    if (gpu) {
        UINT n = GetSystemDirectoryW(sys, MAX_PATH);
        if (n && n < MAX_PATH - 24) {
            /* Windows' own, or Microsoft's as VistaExt's copy (runtimes.h) */
            vx_wcscpyn(sys + n, L"\\d3dcompiler_47.dll", MAX_PATH - n);
            if (GetFileAttributesW(sys) != INVALID_FILE_ATTRIBUTES) return VX_CHROMIUM_GPU_ARGS;
            vx_wcscpyn(sys + n, L"\\d3dcvx.dll", MAX_PATH - n);
            if (GetFileAttributesW(sys) != INVALID_FILE_ATTRIBUTES) return VX_CHROMIUM_GPU_ARGS;
        }
    }
    return VXP_CHROMIUM_ARGS;
}

BOOL vxp_recommend(const WCHAR *path, WCHAR *layer, SIZE_T cch)
{
    WCHAR dir[MAX_PATH], pat[MAX_PATH];
    DWORD a = GetFileAttributesW(path);
    SIZE_T n;
    BOOL win10 = FALSE;
    DWORD v = 0;
    const vx_osver *old;
    layer[0] = 0;
    if (a == INVALID_FILE_ATTRIBUTES) return FALSE;
    if (!(a & FILE_ATTRIBUTE_DIRECTORY) && vxp_known(path)) { vx_wcscpyn(layer, vxp_known(path), cch); return FALSE; }
    vx_wcscpyn(dir, path, MAX_PATH);
    if (!(a & FILE_ATTRIBUTE_DIRECTORY)) {
        n = vx_wcslen(dir);
        while (n && dir[n - 1] != '\\') n--;
        if (n) dir[n - 1] = 0;
        v = oldest_windows(path);
        win10 = v >= 0xA00;
    } else {
        WIN32_FIND_DATAW fd;
        HANDLE h;
        vx_wcscpyn(pat, dir, MAX_PATH);
        vx_wcscatn(pat, L"\\*.exe", MAX_PATH);
        if ((h = FindFirstFileW(pat, &fd)) != INVALID_HANDLE_VALUE) {
            do {
                WCHAR f[MAX_PATH];
                vx_wcscpyn(f, dir, MAX_PATH);
                vx_wcscatn(f, L"\\", MAX_PATH);
                vx_wcscatn(f, fd.cFileName, MAX_PATH);
                win10 = oldest_windows(f) >= 0xA00;
            } while (!win10 && FindNextFileW(h, &fd));
            FindClose(h);
        }
    }
    /* the Windows version itself comes from the global setting (tray icon),
     * which is Windows 10 unless the user chose another; only a program
     * whose header asks for Windows 10 and finds no global setting gets it,
     * and one made for an older Windows that one */
    if ((!(a & FILE_ATTRIBUTE_DIRECTORY) ? !is_setup(path) : TRUE) && chromium_in(dir, 0)) {
        WCHAR g[64];
        vx_make_layer(layer, cch, vx_global_version(g, 64) ? NULL : vx_find_osver(L"WIN10"), FALSE, chromium_args());
        return TRUE;
    }
    if (win10) {
        WCHAR g[64];
        if (!vx_global_version(g, 64)) vx_make_layer(layer, cch, vx_find_osver(L"WIN10"), FALSE, NULL);
    } else if ((old = as_old_as(v, path))) vx_make_layer(layer, cch, old, FALSE, NULL);
    return FALSE;
}

void vxp_layer_for_setup(const WCHAR *key, const WCHAR *path, WCHAR *layer, SIZE_T cch)
{
    vx_layer l;
    layer[0] = 0;
    if (vx_lookup_layer(key, layer, cch)) {
        vx_parse_layer(layer, &l);
        if (!l.off) return;
        layer[0] = 0;
    }
    vxp_recommend(path, layer, cch);
}

/* the patch flags a setting needs: VistaExt must be loaded to tell a version
 * (its own, or the global one) or add arguments, and version.dll imports go
 * to versvx when a version is told */
DWORD vxp_flags_for_layer(const WCHAR *layer)
{
    vx_layer l, g;
    WCHAR gv[64];
    DWORD f = 0;
    vx_parse_layer(layer, &l);
    if (layer && layer[0] && vx_wcsicmp(layer, VX_LAYER_NOTHING)) f |= VXP_FORCE;   /* ("nothing": as "") */
    if (l.ver) f |= VXP_LAYER;
    if (!l.ver && !l.real && vx_global_version(gv, 64)) {
        vx_parse_layer(gv, &g);
        if (g.ver) f |= VXP_FORCE | VXP_LAYER;
    }
    return f;
}
