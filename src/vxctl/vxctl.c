/* vxctl.exe - unified command-line management tool for VistaExt.
 *
 *   vxctl status
 *   vxctl enable | disable
 *   vxctl auto on|off
 *   vxctl gpu on|off
 *   vxctl setups on|off
 *   vxctl reports on|off
 *   vxctl version [WIN7|WIN8|WIN81|WIN10|WIN11|REAL|VER:a.b.c[.sp]]
 *   vxctl list
 *   vxctl add <path> [--ver <v>] [--shims <s1,s2>] [--chromium] [--webview2] [--args <...>]
 *   vxctl config <path> [--ver <v>] [--shims <s1,s2>] [--chromium] [--webview2] [--args <...>]
 *   vxctl remove <path>
 *   vxctl logs [main|decisions|programs|events|setup|crashes] [--lines N]
 *   vxctl uses <program or folder> [<list.txt>]
 *   vxctl lacks [<list.txt>]
 *   vxctl reset --yes
 */
#include "../vxpatch/patchlib.h"
#include "../common/console.h"
#include "../common/change.h"
#include "../common/diag.h"
#include "../common/private.h"
#include <shellapi.h>

int vx_runtimes_get(const WCHAR *from_dir, int parts);   /* runtimes.c */
int vx_runtimes_remove(void);
int vx_runtimes_status(void);

static void usage(void)
{
    con_print(
        L"VistaExt command-line manager (vxctl)\r\n\r\n"
        L"Usage:\r\n"
        L"  vxctl status                                Show VistaExt status and settings\r\n"
        L"  vxctl enable | disable                      Turn VistaExt on or off\r\n"
        L"  vxctl auto on|off                           Toggle auto-registration of new apps\r\n"
        L"  vxctl gpu on|off                            Toggle Chromium HW GPU default\r\n"
        L"  vxctl setups on|off                         Toggle version spoofing for installers\r\n"
        L"  vxctl reports on|off                        Toggle automatic error reports\r\n"
        L"  vxctl version [WIN10|WIN11|...|REAL|VER:..] Show or set default Windows version\r\n"
        L"  vxctl list                                  List registered apps and folders\r\n"
        L"  vxctl add <path> [options]                  Register an app or folder\r\n"
        L"  vxctl config <path> [options]               Change profile or shims for an entry\r\n"
        L"  vxctl remove <path>                         Remove an app or folder from VistaExt\r\n"
        L"  vxctl logs [main|decisions|programs|events|setup|crashes] [--lines N]\r\n"
        L"  vxctl private <folder or file>             Take user names, addresses and passwords out of its texts\r\n"
        L"  vxctl uses <program or folder> [<list.txt>] Save everything it uses of Windows, and what is missing\r\n"
        L"  vxctl lacks [<list.txt>]                    Save the functions of newer Windows that VistaExt lacks\r\n"
        L"  vxctl reset --yes                           Reset all settings to defaults\r\n"
        L"  vxctl runtimes get [--from <folder>] [--only vcredist|d3dcompiler] | remove | status\r\n"
        L"                                              Vista: Microsoft's newest Visual C++ runtime and\r\n"
        L"                                              d3dcompiler_47 for the programs VistaExt runs\r\n\r\n"
        L"Options for add / config:\r\n"
        L"  --ver <WIN7|WIN8|WIN81|WIN10|WIN11|REAL|DEFAULT|VER:a.b.c[.sp]>\r\n"
        L"  --shims <GPU,NO_DWRITE,NO_FONTALIAS,NO_TLS,NO_DPI,NO_MITIG,NO_AFUNIX,NO_DXGI|NONE>\r\n"
        L"  --chromium | --no-chromium\r\n"
        L"  --webview2 | --no-webview2\r\n"
        L"  --args \"<extra startup flags>\"\r\n");
}

static BOOL parse_bool(const WCHAR *s, BOOL *out)
{
    if (!vx_wcsicmp(s, L"on") || !vx_wcsicmp(s, L"1") || !vx_wcsicmp(s, L"true") || !vx_wcsicmp(s, L"yes")) {
        *out = TRUE; return TRUE;
    }
    if (!vx_wcsicmp(s, L"off") || !vx_wcsicmp(s, L"0") || !vx_wcsicmp(s, L"false") || !vx_wcsicmp(s, L"no")) {
        *out = FALSE; return TRUE;
    }
    return FALSE;
}

static int apply_global(const WCHAR *pipe_cmd, const WCHAR *cli_arg)
{
    int how = vx_change(NULL, pipe_cmd, cli_arg);
    if (how == CHANGE_DONE) return 0;
    if (how == CHANGE_CANCELLED) { con_print(L"Cancelled.\r\n"); return 4; }
    if (how == CHANGE_RUNNING) { con_print(L"Change is still in progress.\r\n"); return 0; }
    con_print(L"Failed (try running from an Administrator command prompt).\r\n");
    return 1;
}

static DWORD count_values(const WCHAR *subkey)
{
    HKEY k;
    DWORD n = 0;
    if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, subkey, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) {
        RegQueryInfoKeyW(k, NULL, NULL, NULL, NULL, NULL, NULL, &n, NULL, NULL, NULL, NULL);
        RegCloseKey(k);
    }
    return n;
}

static int cmd_status(void)
{
    WCHAR ver[64] = L"REAL", bld[64] = L"unknown";
    HKEY k;
    DWORD t = 0, cb = sizeof(bld) - sizeof(WCHAR);
    vx_global_version(ver, 64);
    if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_ROOT, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) {
        if (RegQueryValueExW(k, L"Build", NULL, &t, (BYTE *)bld, &cb) || t != REG_SZ) vx_wcscpyn(bld, L"unknown", 64);
        else bld[cb / sizeof(WCHAR)] = 0;
        RegCloseKey(k);
    }
    con_print(L"VistaExt Status\r\n");
    con_print(L"  Enabled:            %s\r\n", vx_setting(L"Enabled", 1) ? L"ON" : L"OFF");
    con_print(L"  Build:              %s\r\n", bld);
    con_print(L"  Default version:    %s\r\n", ver[0] ? ver : L"REAL");
    con_print(L"  Auto-registration:  %s\r\n", vx_setting(L"Auto", 1) ? L"ON" : L"OFF");
    con_print(L"  Chromium HW GPU:    %s\r\n", vx_setting(L"EnableGpu", 0) ? L"ON" : L"OFF (software fallback)");
    con_print(L"  Spoof setups:       %s\r\n", vx_setting(L"Setups", 0) ? L"ON" : L"OFF");
    con_print(L"  Error reports:      %s\r\n", vx_setting(L"Reports", 1) ? L"ON" : L"OFF");
    con_print(L"  Restart needed:     %s\r\n", vx_restart_state() > 0 ? L"YES" : L"NO");
    con_print(L"  Registered entries: %u program(s), %u profile rule(s)\r\n",
              (unsigned)count_values(VX_REG_ROOT L"\\Memory"), (unsigned)count_values(VX_REG_LAYERS));
    return 0;
}

static void print_entry(const WCHAR *path, const WCHAR *reg_kind, BOOL is_dir)
{
    vx_meta m;
    WCHAR name[128], added[32], src[24], prof[64], sh[160], layer[600], probe[MAX_PATH + 4];
    vx_layer l;
    if (vx_meta_read(path, &m)) {
        vx_wcscpyn(name, m.name, 128);
        if (m.added[0]) vx_meta_added_local(m.added, added, 32);
        else vx_wcscpyn(added, L"-", 32);
        vx_wcscpyn(src, m.source[0] ? m.source : (reg_kind && reg_kind[0] ? reg_kind : L"auto"), 24);
    } else {
        vx_meta_default_name(path, name, 128);
        vx_wcscpyn(added, L"-", 32);
        if (reg_kind && !vx_wcsicmp(reg_kind, L"user")) vx_wcscpyn(src, L"manual", 24);
        else if (reg_kind && reg_kind[0]) vx_wcscpyn(src, reg_kind, 24);
        else vx_wcscpyn(src, is_dir ? L"manual" : L"auto", 24);
    }
    vx_wcscpyn(probe, path, MAX_PATH);
    if (is_dir) {
        SIZE_T n = vx_wcslen(probe);
        if (n && probe[n - 1] != '\\') vx_wcscatn(probe, L"\\", MAX_PATH + 4);
        vx_wcscatn(probe, L"x", MAX_PATH + 4);
    }
    layer[0] = 0;
    vx_lookup_layer(probe, layer, 600);
    vx_parse_layer(layer, &l);
    if (l.off) vx_wcscpyn(prof, L"OFF", 64);
    else if (l.real) vx_wcscpyn(prof, L"REAL", 64);
    else if (l.ver == &l.custom) wsprintfW(prof, L"%u.%u.%u", l.custom.major, l.custom.minor, l.custom.build);
    else if (l.ver && l.ver->token) vx_wcscpyn(prof, l.ver->token, 64);
    else vx_wcscpyn(prof, L"DEFAULT", 64);
    vx_format_shims(l.shims, sh, 160);
    if (l.webview2) { if (sh[0]) vx_wcscatn(sh, L" ", 160); vx_wcscatn(sh, L"WEBVIEW2", 160); }
    con_print(L"%s  [%s | %s | %s | %s]%s%s\r\n  %s\r\n",
              name, is_dir ? L"folder" : L"app", src, added, prof,
              sh[0] ? L"  shims=" : L"", sh, path);
}

static int cmd_list(void)
{
    HKEY k;
    DWORD idx, n, type, cb;
    WCHAR path[MAX_PATH + 4], val[600];
    int total = 0;
    con_print(L"Registered folders & layer rules:\r\n");
    if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_LAYERS, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) {
        for (idx = 0; ; idx++) {
            LONG er;
            n = MAX_PATH + 4;
            cb = sizeof(val) - sizeof(WCHAR);
            er = RegEnumValueW(k, idx, path, &n, NULL, &type, (BYTE *)val, &cb);
            if (er == ERROR_MORE_DATA) continue;
            if (er != ERROR_SUCCESS) break;                 /* (the end, or the key is gone) */
            if (n < 4 || path[1] != ':' || type != REG_SZ) continue;
            val[cb / sizeof(WCHAR)] = 0;
            print_entry(path, NULL, path[n - 1] == '\\');
            total++;
        }
        RegCloseKey(k);
    }
    con_print(L"\r\nRegistered programs (Memory):\r\n");
    if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_ROOT L"\\Memory", 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) {
        for (idx = 0; ; idx++) {
            LONG er;
            n = MAX_PATH + 4;
            cb = sizeof(val) - sizeof(WCHAR);
            er = RegEnumValueW(k, idx, path, &n, NULL, &type, (BYTE *)val, &cb);
            if (er == ERROR_MORE_DATA) continue;
            if (er != ERROR_SUCCESS) break;                 /* (the end, or the key is gone) */
            if (n < 4 || path[1] != ':' || type != REG_SZ) continue;
            val[cb / sizeof(WCHAR)] = 0;
            if (!vx_wcsicmp(val, L"watch")) continue;
            print_entry(path, val, path[n - 1] == '\\');
            total++;
        }
        RegCloseKey(k);
    }
    if (!total) con_print(L"(none)\r\n");
    return 0;
}

static DWORD parse_shims_csv(const WCHAR *s, BOOL *ok)
{
    DWORD sh = 0;
    *ok = TRUE;
    if (!vx_wcsicmp(s, L"NONE") || !vx_wcsicmp(s, L"-") || !s[0]) return 0;
    while (*s) {
        WCHAR tok[32];
        int i = 0;
        while (*s == ',' || *s == ' ' || *s == ';') s++;
        if (!*s) break;
        while (*s && *s != ',' && *s != ' ' && *s != ';' && i < 31) tok[i++] = *s++;
        tok[i] = 0;
        if (!vx_wcsicmp(tok, L"GPU")) sh |= VX_SHIM_GPU;
        else if (!vx_wcsicmp(tok, L"NO_DWRITE")) sh |= VX_SHIM_NO_DWRITE;
        else if (!vx_wcsicmp(tok, L"NO_FONTALIAS")) sh |= VX_SHIM_NO_FONTALIAS;
        else if (!vx_wcsicmp(tok, L"NO_TLS")) sh |= VX_SHIM_NO_TLS;
        else if (!vx_wcsicmp(tok, L"NO_DPI")) sh |= VX_SHIM_NO_DPI;
        else if (!vx_wcsicmp(tok, L"NO_MITIG")) sh |= VX_SHIM_NO_MITIG;
        else if (!vx_wcsicmp(tok, L"NO_AFUNIX")) sh |= VX_SHIM_NO_AFUNIX;
        else if (!vx_wcsicmp(tok, L"NO_DXGI")) sh |= VX_SHIM_NO_DXGI;
        else { con_print(L"Unknown shim flag: %s\r\n", tok); *ok = FALSE; return 0; }
    }
    return sh;
}

static void cli_log(void *ctx, const WCHAR *line) { con_print(L"  %s\r\n", line); }

static int cmd_add_or_config(int argc, WCHAR **argv, BOOL is_config)
{
    WCHAR full[MAX_PATH], key[MAX_PATH], probe[MAX_PATH + 4], layer[600], extra_args[512];
    vx_layer cur;
    const vx_osver *ver = NULL;
    vx_osver cv;
    WCHAR tok[40], csd[24];
    DWORD a, shims = 0;
    BOOL is_dir, wv2 = FALSE, chromium = FALSE, set_chromium = FALSE, set_args = FALSE;
    int i;
    vxp_stats st = { 0 };
    if (argc < 3) { con_print(L"Missing path.\r\n"); return 2; }
    if (!vx_is_elevated()) { con_print(L"This command needs Administrator rights.\r\n"); return 5; }
    if (!vxp_full_path(argv[2], full) || (a = GetFileAttributesW(full)) == INVALID_FILE_ATTRIBUTES) {
        con_print(L"Path not found: %s\r\n", argv[2]);
        return 2;
    }
    if (vxp_off_limits(full)) { con_print(L"Refusing to modify a protected Windows path.\r\n"); return 2; }
    is_dir = (a & FILE_ATTRIBUTE_DIRECTORY) != 0;
    {
        SIZE_T n = vx_wcslen(full);
        if (is_dir && n > 3 && full[n - 1] == '\\') full[n - 1] = 0;
    }
    vx_wcscpyn(key, full, MAX_PATH);
    if (is_dir) vx_wcscatn(key, L"\\", MAX_PATH);
    vx_wcscpyn(probe, key, MAX_PATH);
    if (is_dir) vx_wcscatn(probe, L"x", MAX_PATH + 4);

    /* Load existing settings (or recommended defaults for `add`). */
    layer[0] = 0;
    if (!is_config) vxp_layer_for_setup(probe, full, layer, 600);
    else if (!vx_lookup_layer(probe, layer, 600)) layer[0] = 0;
    vx_parse_layer(layer, &cur);
    ver = cur.real ? &vx_osver_real : cur.ver;
    if (cur.ver == &cur.custom) { cv = cur.custom; ver = &cv; }
    wv2 = cur.webview2;
    shims = cur.shims;
    vx_wcscpyn(extra_args, cur.args, 512);
    {
        SIZE_T skip = vx_chromium_part(extra_args);
        if (skip) {
            chromium = TRUE;
            if (extra_args[skip] == ' ') skip++;
            memmove(extra_args, extra_args + skip, (vx_wcslen(extra_args + skip) + 1) * sizeof(WCHAR));
        }
    }

    for (i = 3; i < argc; i++) {
        if (!vx_wcsicmp(argv[i], L"--ver") && i + 1 < argc) {
            const WCHAR *v = argv[++i];
            if (!vx_wcsicmp(v, L"DEFAULT")) ver = NULL;
            else if (!vx_wcsicmp(v, L"REAL")) ver = &vx_osver_real;
            else if ((ver = vx_find_osver(v)) != NULL) ;
            else if (vx_parse_custom(v, &cv, tok, 40, csd, 24)) ver = &cv;
            else { con_print(L"Invalid version profile: %s\r\n", v); return 2; }
        } else if (!vx_wcsicmp(argv[i], L"--shims") && i + 1 < argc) {
            BOOL ok = FALSE;
            shims = parse_shims_csv(argv[++i], &ok);
            if (!ok) return 2;
        } else if (!vx_wcsicmp(argv[i], L"--webview2")) wv2 = TRUE;
        else if (!vx_wcsicmp(argv[i], L"--no-webview2")) wv2 = FALSE;
        else if (!vx_wcsicmp(argv[i], L"--chromium")) { chromium = TRUE; set_chromium = TRUE; }
        else if (!vx_wcsicmp(argv[i], L"--no-chromium")) { chromium = FALSE; set_chromium = TRUE; }
        else if (!vx_wcsicmp(argv[i], L"--args") && i + 1 < argc) {
            vx_wcscpyn(extra_args, argv[++i], 512);
            set_args = TRUE;
        } else {
            con_print(L"Unknown option: %s\r\n", argv[i]);
            return 2;
        }
    }
    (void)set_chromium; (void)set_args;

    {
        WCHAR all[600];
        all[0] = 0;
        if (chromium) {
            BOOL hw_gpu = (shims & VX_SHIM_GPU) != 0 || vx_setting(L"EnableGpu", 0) != 0;
            vx_wcscatn(all, hw_gpu ? VX_CHROMIUM_GPU_ARGS : VXP_CHROMIUM_ARGS, 600);
        }
        if (extra_args[0]) { if (all[0]) vx_wcscatn(all, L" ", 600); vx_wcscatn(all, extra_args, 600); }
        vx_make_layer_ex(layer, 600, ver, wv2, shims, all);
    }

    vxp_work_begin(INFINITE);
    {
        DWORD flags = vxp_flags_for_layer(layer) | VXP_USER;
        LONG r;
        if (!is_dir && vxp_folder_needs(full)) flags |= VXP_REGALL;
        if (is_dir) vxp_process_dir(full, flags, cli_log, NULL, &st);
        else vxp_process_file(full, flags, cli_log, NULL, &st);
        r = vx_choose_layer(key, layer);
        if (r) {
            vxp_work_end();
            con_print(L"Failed to save profile (error %u).\r\n", (unsigned)r);
            return 1;
        }
        if (is_dir) vx_meta_write(key, NULL, L"manual", TRUE);
    }
    vxp_work_end();
    con_print(L"Saved [%s]: %s\r\n", key, layer[0] ? layer : L"(default)");
    return st.failed ? 1 : 0;
}

static int cmd_remove(int argc, WCHAR **argv)
{
    WCHAR full[MAX_PATH], key[MAX_PATH];
    DWORD a;
    BOOL is_dir;
    int failed = 0;
    if (argc < 3) { con_print(L"Missing path.\r\n"); return 2; }
    if (!vx_is_elevated()) { con_print(L"This command needs Administrator rights.\r\n"); return 5; }
    if (!vxp_full_path(argv[2], full)) { con_print(L"Invalid path: %s\r\n", argv[2]); return 2; }
    a = GetFileAttributesW(full);
    is_dir = (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) != 0) ||
             (full[0] && full[vx_wcslen(full) - 1] == '\\');
    {
        SIZE_T n = vx_wcslen(full);
        if (is_dir && n > 3 && full[n - 1] == '\\') full[n - 1] = 0;
    }
    vx_wcscpyn(key, full, MAX_PATH);
    if (is_dir) vx_wcscatn(key, L"\\", MAX_PATH);
    vxp_work_begin(INFINITE);
    if (a != INVALID_FILE_ATTRIBUTES) {
        if (is_dir) vxp_restore_dir(full, cli_log, NULL, &failed);
        else if (vxp_restore_file(full, cli_log, NULL) < 0) failed = 1;
    }
    vx_choose_layer(key, L"OFF");
    vx_meta_delete(key);
    vxp_work_end();
    if (failed) con_print(L"Partially removed (%d error(s)).\r\n", failed);
    else con_print(L"Removed: %s\r\n", key);
    return failed ? 1 : 0;
}

static int cmd_logs(int argc, WCHAR **argv)
{
    const WCHAR *which = argc > 2 && argv[2][0] != '-' ? argv[2] : L"main";
    int lines = 60, i;
    WCHAR path[MAX_PATH];
    HANDLE h;
    LARGE_INTEGER sz;
    DWORD to_read, got = 0;
    char *buf;
    for (i = 2; i < argc; i++) {
        if (!vx_wcsicmp(argv[i], L"--lines") && i + 1 < argc) {
            const WCHAR *s = argv[++i];
            int v = 0;
            while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0');
            if (v > 0 && v <= 5000) lines = v;
        }
    }
    path[0] = 0;
    if (!vx_wcsicmp(which, L"crashes")) {
        if (!GetEnvironmentVariableW(L"LOCALAPPDATA", path, MAX_PATH)) return 1;
        vx_wcscatn(path, L"\\VistaExt\\crashes.log", MAX_PATH);
    } else {
        if (!vx_shared_folder(VX_FOLDER_PROGRAMDATA, path)) return 1;
        if (!vx_wcsicmp(which, L"main") || !vx_wcsicmp(which, L"vistaext")) vx_wcscatn(path, L"\\VistaExt\\VistaExt.log", MAX_PATH);
        else if (!vx_wcsicmp(which, L"setup")) vx_wcscatn(path, L"\\VistaExt\\setup.log", MAX_PATH);
        else if (!vx_wcsicmp(which, L"decisions")) vx_wcscatn(path, L"\\VistaExt Diagnostics\\decisions.log", MAX_PATH);
        else if (!vx_wcsicmp(which, L"programs")) vx_wcscatn(path, L"\\VistaExt Diagnostics\\programs.log", MAX_PATH);
        else if (!vx_wcsicmp(which, L"events")) vx_wcscatn(path, L"\\VistaExt Diagnostics\\events.log", MAX_PATH);
        else { con_print(L"Unknown log name: %s\r\n", which); return 2; }
    }
    h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) { con_print(L"Log file not found: %s\r\n", path); return 1; }
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart <= 0) { CloseHandle(h); con_print(L"(empty)\r\n"); return 0; }
    to_read = sz.QuadPart > 65536 ? 65536u : (DWORD)sz.QuadPart;
    if (sz.QuadPart > 65536) {
        LARGE_INTEGER pos;
        pos.QuadPart = sz.QuadPart - to_read;
        SetFilePointerEx(h, pos, NULL, FILE_BEGIN);
    }
    buf = HeapAlloc(GetProcessHeap(), 0, to_read + 1);
    if (!buf) { CloseHandle(h); return 1; }
    if (!ReadFile(h, buf, to_read, &got, NULL)) got = 0;
    CloseHandle(h);
    buf[got] = 0;
    {
        char *p = buf + got;
        int seen = 0;
        while (p > buf) {
            p--;
            if (*p == '\n' && ++seen > lines) { p++; break; }
        }
        if (p == buf && got >= 3 && (BYTE)p[0] == 0xEF && (BYTE)p[1] == 0xBB && (BYTE)p[2] == 0xBF) p += 3;
        {
            int wlen = MultiByteToWideChar(CP_UTF8, 0, p, -1, NULL, 0);
            WCHAR *wb = wlen > 0 ? HeapAlloc(GetProcessHeap(), 0, (SIZE_T)wlen * sizeof(WCHAR)) : NULL;
            if (wb) {
                if (!MultiByteToWideChar(CP_UTF8, 0, p, -1, wb, wlen))
                    MultiByteToWideChar(CP_ACP, 0, p, -1, wb, wlen);
                con_write(wb);
                con_print(L"\r\n");
                HeapFree(GetProcessHeap(), 0, wb);
            }
        }
    }
    HeapFree(GetProcessHeap(), 0, buf);
    return 0;
}

/* where a list goes: as asked, or into the folder this runs in */
static BOOL list_path(const WCHAR *asked, const WCHAR *otherwise, WCHAR *out)
{
    DWORD n = GetFullPathNameW(asked ? asked : otherwise, MAX_PATH, out, NULL);
    return n && n < MAX_PATH - 4;
}

static int cmd_uses(int argc, WCHAR **argv)
{
    WCHAR path[MAX_PATH], out[MAX_PATH];
    vxp_uses u;
    if (argc < 3) { usage(); return 2; }
    if (!vxp_full_path(argv[2], path) || GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) { con_print(L"%s: not found\r\n", argv[2]); return 2; }
    if (!list_path(argc > 3 ? argv[3] : NULL, L"VistaExt - what it uses.txt", out)) { con_print(L"%s: bad path\r\n", argv[3]); return 2; }
    if (!vxp_uses_list(path, out, con_log, NULL, &u)) {
        con_print(!u.files ? L"There is no program in %s\r\n" : L"Could not write the list (for %s). Choose another folder for it.\r\n", path);
        return 2;
    }
    con_print(L"\r\n%d file(s): %d things of Windows used; %d this Windows has, %d VistaExt adds, %d missing (%d needed at start)\r\nSaved: %s (and .csv)\r\n",
              u.files, u.uses, u.windows, u.vistaext, u.missing, u.at_start, out);
    return u.missing ? 1 : 0;
}

static int cmd_lacks(int argc, WCHAR **argv)
{
    WCHAR out[MAX_PATH];
    int n;
    if (!list_path(argc > 2 ? argv[2] : NULL, L"VistaExt - what it lacks.txt", out)) return 2;
    if ((n = vxp_lacks_list(out)) < 0) { con_print(L"The list could not be made: winapi.txt is not beside vxctl, or %s cannot be written.\r\n", out); return 2; }
    con_print(L"%d functions of Windows are missing here, with VistaExt too.\r\nSaved: %s (and .csv)\r\n", n, out);
    return 0;
}

static int cmd_private(int argc, WCHAR **argv)
{
    WCHAR path[MAX_PATH];
    DWORD a;
    int n, failed = 0;
    if (argc < 3) { con_print(L"Usage: vxctl private <folder or file>\r\n"); return 2; }
    if (!vxp_full_path(argv[2], path) || (a = GetFileAttributesW(path)) == INVALID_FILE_ATTRIBUTES) { con_print(L"%s: not found\r\n", argv[2]); return 2; }
    if (a & FILE_ATTRIBUTE_DIRECTORY) n = vx_private_folder(path, &failed);
    else if ((n = vx_private_file(path)) < 0) { n = 0; failed = 1; }
    con_print(L"%d file(s) changed: user names, e-mail addresses, passwords and account numbers taken out. %d could not be changed.\r\n", n, failed);
    return failed ? 1 : 0;
}

int wmain(int argc, WCHAR **argv)
{
    BOOL b;
    if (!argv || argc < 2 || !vx_wcsicmp(argv[1], L"-h") || !vx_wcsicmp(argv[1], L"--help") || !vx_wcsicmp(argv[1], L"/?")) {
        usage();
        return 0;
    }
    if (!vx_wcsicmp(argv[1], L"status")) return cmd_status();
    if (!vx_wcsicmp(argv[1], L"list")) return cmd_list();
    if (!vx_wcsicmp(argv[1], L"enable")) return apply_global(L"ENABLE", L"/enable");
    if (!vx_wcsicmp(argv[1], L"disable")) return apply_global(L"DISABLE", L"/disable");
    if (!vx_wcsicmp(argv[1], L"auto")) {
        if (argc < 3 || !parse_bool(argv[2], &b)) { con_print(L"Usage: vxctl auto on|off\r\n"); return 2; }
        return apply_global(b ? L"AUTO 1" : L"AUTO 0", b ? L"/auto 1" : L"/auto 0");
    }
    if (!vx_wcsicmp(argv[1], L"gpu")) {
        if (argc < 3 || !parse_bool(argv[2], &b)) { con_print(L"Usage: vxctl gpu on|off\r\n"); return 2; }
        return apply_global(b ? L"GPU 1" : L"GPU 0", b ? L"/gpu 1" : L"/gpu 0");
    }
    if (!vx_wcsicmp(argv[1], L"setups")) {
        if (argc < 3 || !parse_bool(argv[2], &b)) { con_print(L"Usage: vxctl setups on|off\r\n"); return 2; }
        return apply_global(b ? L"SETUPS 1" : L"SETUPS 0", b ? L"/setups 1" : L"/setups 0");
    }
    if (!vx_wcsicmp(argv[1], L"reports")) {
        if (argc < 3 || !parse_bool(argv[2], &b)) { con_print(L"Usage: vxctl reports on|off\r\n"); return 2; }
        return apply_global(b ? L"REPORTS 1" : L"REPORTS 0", b ? L"/reports 1" : L"/reports 0");
    }
    if (!vx_wcsicmp(argv[1], L"version")) {
        WCHAR pc[64], ca[64];
        if (argc < 3) {
            WCHAR v[64] = L"REAL";
            vx_global_version(v, 64);
            con_print(L"%s\r\n", v[0] ? v : L"REAL");
            return 0;
        }
        if (vx_wcslen(argv[2]) >= 48) { con_print(L"Invalid version value.\r\n"); return 2; }
        vx_wcscpyn(pc, L"SETVER ", 64); vx_wcscatn(pc, argv[2], 64);
        vx_wcscpyn(ca, L"/setver ", 64); vx_wcscatn(ca, argv[2], 64);
        return apply_global(pc, ca);
    }
    if (!vx_wcsicmp(argv[1], L"private")) return cmd_private(argc, argv);
    if (!vx_wcsicmp(argv[1], L"add")) return cmd_add_or_config(argc, argv, FALSE);
    if (!vx_wcsicmp(argv[1], L"config")) return cmd_add_or_config(argc, argv, TRUE);
    if (!vx_wcsicmp(argv[1], L"remove")) return cmd_remove(argc, argv);
    if (!vx_wcsicmp(argv[1], L"logs")) return cmd_logs(argc, argv);
    if (!vx_wcsicmp(argv[1], L"runtimes") && argc >= 3) {
        if (!vx_wcsicmp(argv[2], L"get")) {
            const WCHAR *from = NULL;
            int j, parts = 0;
            for (j = 3; j + 1 < argc; j += 2) {
                if (!vx_wcsicmp(argv[j], L"--from")) from = argv[j + 1];
                else if (!vx_wcsicmp(argv[j], L"--only") && !vx_wcsicmp(argv[j + 1], L"vcredist")) parts = 1;
                else if (!vx_wcsicmp(argv[j], L"--only") && !vx_wcsicmp(argv[j + 1], L"d3dcompiler")) parts = 2;
                else { usage(); return 2; }
            }
            if (j < argc) { usage(); return 2; }            /* (an option without its value) */
            return vx_runtimes_get(from, parts);
        }
        if (!vx_wcsicmp(argv[2], L"remove")) return vx_runtimes_remove();
        if (!vx_wcsicmp(argv[2], L"status")) return vx_runtimes_status();
    }
    if (!vx_wcsicmp(argv[1], L"uses")) return cmd_uses(argc, argv);
    if (!vx_wcsicmp(argv[1], L"lacks")) return cmd_lacks(argc, argv);
    if (!vx_wcsicmp(argv[1], L"reset")) {
        if (argc < 3 || vx_wcsicmp(argv[2], L"--yes")) {
            con_print(L"Pass --yes to confirm resetting all VistaExt settings and per-app rules to defaults.\r\n");
            return 2;
        }
        return apply_global(L"RESET", L"/reset");
    }
    con_print(L"Unknown command: %s\r\n", argv[1]);
    usage();
    return 2;
}
