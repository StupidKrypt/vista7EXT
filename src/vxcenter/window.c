/* window.c - VistaExt's management window ("VistaExt" in the Start menu):
 *  - VistaExt on/off for the whole PC, auto-registration on/off, default
 *    Windows version, Chromium HW GPU default, and Reset to defaults,
 *  - Registered apps & folders list (name, path, date added, source, version
 *    profile, shims) with Add App / Add Folder / Remove / Refresh,
 *  - Per-app / per-folder configuration: target Windows version profile,
 *    individual shim toggles, WebView2, Chromium mode, start-up arguments,
 *  - "More options & Logs": live viewer for VistaExt's logs, missing updates,
 *    error reports, and diagnostics snapshot.
 *
 * Made like a Control Panel page (Microsoft Learn, "Control Panels", "Layout"):
 * a white area with main instructions, a grey bar with the buttons, native
 * fonts/colours/visual style via ui.h. Runs without administrator rights;
 * actions that modify HKLM ask via UAC or delegate to the VistaExt service. */
#include "center_int.h"
#include "../common/userrun.h"
#include "../common/change.h"
#include "../common/diag.h"
#include "../common/ui.h"
#define VX_ASK_GAMES
#include "../common/games.h"
#include "../common/prereq.h"
#include <shobjidl.h>
#include <shellapi.h>

enum {
    IDC_PATH = 100, IDC_BROWSE, IDC_FOLDER, IDC_VER, IDC_WV2, IDC_CHROMIUM, IDC_ARGS,
    IDC_CHECK, IDC_APPLY, IDC_UNDO, IDC_RUN, IDC_CLOSE, IDC_LOG, IDC_STATUS,
    IDC_ONOFF, IDC_ONTITLE, IDC_ONTEXT, IDC_MORE, IDC_LINKS, IDC_LISTS, IDC_HEADING,
    /* Global controls */
    IDC_AUTO, IDC_GLOBAL_GPU, IDC_GLOBAL_VER, IDC_RESET,
    /* Registered apps & folders list */
    IDC_LISTHEAD, IDC_LIST, IDC_LIST_ADDAPP, IDC_LIST_ADDDIR, IDC_LIST_REMOVE, IDC_LIST_REFRESH,
    /* Per-app shim toggles */
    IDC_SHIM_GPU, IDC_SHIM_NO_DWRITE, IDC_SHIM_NO_FONTALIAS, IDC_SHIM_NO_TLS,
    IDC_SHIM_NO_DPI, IDC_SHIM_NO_MITIG, IDC_SHIM_NO_AFUNIX, IDC_SHIM_NO_DXGI,
    /* Log viewer */
    IDC_LOGPICK, IDC_LOGREFRESH,
    IDC_UPDATES, IDC_STORE
};

#define WM_VX_DONE     (WM_APP + 1)     /* a job finished: lp = job */
#define WM_VX_SWITCHED (WM_APP + 2)     /* a global change finished: wp = CHANGE_..., lp = cmd tag */
#define WM_VX_UPDATES  (WM_APP + 3)     /* the update check finished: lp = upd_result */

enum { CHG_SWITCH = 1, CHG_AUTO, CHG_GPU, CHG_VER, CHG_RESET };

#define WIN_W  690
#define MARGIN 18
#define COL2   134
#define BTN_H  23
#define BAR_H  45
#define RIGHT  (WIN_W - MARGIN)

static HWND g_wnd, g_log, g_bar, g_list;
static HWND g_focus;
static ui_look g_look;
static volatile LONG g_busy;
static BOOL g_admin, g_more, g_isdir, g_loading;
static WCHAR g_path[MAX_PATH];
static WCHAR g_custom[40];
static WCHAR g_loaded[MAX_PATH];

static HWND item(int id) { return GetDlgItem(g_wnd, id); }
static BOOL is_on(void) { return vx_setting(L"Enabled", 1) != 0; }
static void update_controls(void);
static void show_more(BOOL on);
static void refresh_list(void);
static void load_selected_log(void);

/* ---- what happened, with its icon ------------------------------------------ */
enum { ST_PLAIN, ST_INFO, ST_WARN, ST_BUSY };
static HICON g_sticon;
static int g_status_y;

static void status(int kind, const WCHAR *s)
{
    RECT r;
    if (g_sticon) { DestroyIcon(g_sticon); g_sticon = NULL; }
    if (kind == ST_INFO || kind == ST_WARN) {
        SHSTOCKICONINFO si;
        si.cbSize = sizeof(si);
        if (SUCCEEDED(SHGetStockIconInfo(kind == ST_INFO ? SIID_INFO : SIID_WARNING,
                                         SHGSI_ICON | SHGSI_SMALLICON, &si)))
            g_sticon = si.hIcon;
    }
    {
        int x = g_sticon ? MARGIN + 22 : MARGIN;
        ui_move(item(IDC_STATUS), x, g_status_y, RIGHT - x, 36);
        ui_move(g_bar, x, g_status_y + 18, RIGHT - x, 12);
    }
    SetWindowTextW(item(IDC_STATUS), s);
    ShowWindow(g_bar, kind == ST_BUSY ? SW_SHOW : SW_HIDE);
    SendMessageW(g_bar, PBM_SETMARQUEE, kind == ST_BUSY, 30);
    SetRect(&r, 0, ui_px(g_status_y), ui_px(44), ui_px(g_status_y + 20));
    InvalidateRect(g_wnd, &r, TRUE);
    NotifyWinEvent(EVENT_OBJECT_NAMECHANGE, item(IDC_STATUS), OBJID_WINDOW, 0);
}

static void log_line(void *ctx, const WCHAR *line)
{
    int n;
    /* Only append live job output when "Job output" (index 0) is selected. */
    if (SendMessageW(item(IDC_LOGPICK), CB_GETCURSEL, 0, 0) != 0)
        SendMessageW(item(IDC_LOGPICK), CB_SETCURSEL, 0, 0);
    n = GetWindowTextLengthW(g_log);
    SendMessageW(g_log, EM_SETSEL, n, n);
    SendMessageW(g_log, EM_REPLACESEL, FALSE, (LPARAM)line);
    SendMessageW(g_log, EM_REPLACESEL, FALSE, (LPARAM)L"\r\n");
}

/* ---- settings <-> controls ------------------------------------------------ */
static void settings_key_path(WCHAR *out)
{
    vx_wcscpyn(out, g_path, MAX_PATH);
    if (g_isdir) {
        SIZE_T n = vx_wcslen(out);
        if (n && out[n - 1] != '\\') vx_wcscatn(out, L"\\", MAX_PATH);
    }
}

static const struct { int id; DWORD bit; } g_shim_boxes[] = {
    { IDC_SHIM_GPU,          VX_SHIM_GPU },
    { IDC_SHIM_NO_DWRITE,    VX_SHIM_NO_DWRITE },
    { IDC_SHIM_NO_FONTALIAS, VX_SHIM_NO_FONTALIAS },
    { IDC_SHIM_NO_TLS,       VX_SHIM_NO_TLS },
    { IDC_SHIM_NO_DPI,       VX_SHIM_NO_DPI },
    { IDC_SHIM_NO_MITIG,     VX_SHIM_NO_MITIG },
    { IDC_SHIM_NO_AFUNIX,    VX_SHIM_NO_AFUNIX },
    { IDC_SHIM_NO_DXGI,      VX_SHIM_NO_DXGI },
};

static void load_settings(void)
{
    WCHAR key[MAX_PATH], probe[MAX_PATH + 4], layer[600] = L"";
    vx_layer l;
    int i, sel = 0;
    unsigned k;
    g_loading = TRUE;
    settings_key_path(key);
    vx_wcscpyn(probe, key, MAX_PATH);
    if (g_isdir) vx_wcscatn(probe, L"x", MAX_PATH + 4);
    vxp_layer_for_setup(probe, g_path, layer, 600);
    vx_parse_layer(layer, &l);
    vx_wcscpyn(g_loaded, g_path, MAX_PATH);
    {
        HWND cb = item(IDC_VER);
        while (SendMessageW(cb, CB_GETCOUNT, 0, 0) > vx_osver_count + 2)
            SendMessageW(cb, CB_DELETESTRING, vx_osver_count + 2, 0);
        g_custom[0] = 0;
        if (l.real) sel = 1;
        for (i = 0; i < vx_osver_count; i++) if (l.ver == &vx_osvers[i]) sel = i + 2;
        if (l.ver == &l.custom) {
            WCHAR t[80];
            vx_wcscpyn(g_custom, l.customtok, 40);
            wsprintfW(t, L"Its own: %u.%u.%u", l.custom.major, l.custom.minor, l.custom.build);
            SendMessageW(cb, CB_ADDSTRING, 0, (LPARAM)t);
            sel = vx_osver_count + 2;
        }
        SendMessageW(cb, CB_SETCURSEL, sel, 0);
    }
    CheckDlgButton(g_wnd, IDC_WV2, l.webview2 ? BST_CHECKED : BST_UNCHECKED);
    for (k = 0; k < sizeof(g_shim_boxes) / sizeof(g_shim_boxes[0]); k++)
        CheckDlgButton(g_wnd, g_shim_boxes[k].id, (l.shims & g_shim_boxes[k].bit) ? BST_CHECKED : BST_UNCHECKED);
    {   /* Split off either Chromium preset (software or HW-GPU) so it shows as the checkbox. */
        WCHAR *a = l.args;
        SIZE_T n = vx_chromium_part(a);
        BOOL chromium = n != 0;
        a += n;
        CheckDlgButton(g_wnd, IDC_CHROMIUM, chromium ? BST_CHECKED : BST_UNCHECKED);
        if (chromium) while (*a == ' ') a++;
        SetWindowTextW(item(IDC_ARGS), a);
    }
    g_loading = FALSE;
}

static void read_controls(WCHAR *layer, SIZE_T cch)
{
    WCHAR args[512], all[600], tok[40], csd[24];
    vx_osver cv;
    const vx_osver *v = NULL;
    DWORD shims = 0;
    unsigned k;
    int sel = (int)SendMessageW(item(IDC_VER), CB_GETCURSEL, 0, 0);
    for (k = 0; k < sizeof(g_shim_boxes) / sizeof(g_shim_boxes[0]); k++)
        if (IsDlgButtonChecked(g_wnd, g_shim_boxes[k].id) == BST_CHECKED) shims |= g_shim_boxes[k].bit;
    GetWindowTextW(item(IDC_ARGS), args, 512);
    all[0] = 0;
    if (IsDlgButtonChecked(g_wnd, IDC_CHROMIUM) == BST_CHECKED) {
        BOOL hw_gpu = (shims & VX_SHIM_GPU) != 0 || vx_setting(L"EnableGpu", 0) != 0;
        vx_wcscatn(all, hw_gpu ? VX_CHROMIUM_GPU_ARGS : VXP_CHROMIUM_ARGS, 600);
    }
    if (args[0]) { if (all[0]) vx_wcscatn(all, L" ", 600); vx_wcscatn(all, args, 600); }
    if (sel == 1) v = &vx_osver_real;
    else if (sel >= 2 && sel < vx_osver_count + 2) v = &vx_osvers[sel - 2];
    else if (sel == vx_osver_count + 2 && g_custom[0] && vx_parse_custom(g_custom, &cv, tok, 40, csd, 24)) v = &cv;
    vx_make_layer_ex(layer, cch, v, IsDlgButtonChecked(g_wnd, IDC_WV2) == BST_CHECKED, shims, all);
}

static BOOL take_path_ex(BOOL allow_missing)
{
    WCHAR raw[MAX_PATH];
    DWORD a;
    SIZE_T n;
    GetWindowTextW(item(IDC_PATH), raw, MAX_PATH);
    n = vx_wcslen(raw);
    /* Strip surrounding quotes safely: move (n - 1) WCHARs including NUL, never past raw[n]. */
    if (n > 1 && raw[0] == '"' && raw[n - 1] == '"') {
        raw[n - 1] = 0;
        memmove(raw, raw + 1, (n - 1) * sizeof(WCHAR));
    }
    if (!raw[0]) { status(ST_WARN, L"Choose a program or folder first: select one above, click Browse, or drop it here."); return FALSE; }
    if (!vxp_full_path(raw, g_path)) {
        status(ST_WARN, L"There is no such program or folder. Click Browse to find it.");
        return FALSE;
    }
    a = GetFileAttributesW(g_path);
    if (a == INVALID_FILE_ATTRIBUTES) {
        if (!allow_missing) {
            status(ST_WARN, L"There is no such program or folder. Click Browse to find it.");
            return FALSE;
        }
        n = vx_wcslen(g_path);
        g_isdir = n > 0 && g_path[n - 1] == '\\';
        if (g_isdir && n > 3) g_path[n - 1] = 0;
        update_controls();
        return TRUE;
    }
    g_isdir = (a & FILE_ATTRIBUTE_DIRECTORY) != 0;
    n = vx_wcslen(g_path);
    if (g_isdir && n > 3 && g_path[n - 1] == '\\') g_path[n - 1] = 0;
    update_controls();
    if (!g_isdir && !allow_missing && vxp_wrong_bits(g_path)) {
        status(ST_WARN, L"This is a 64-bit or ARM program that cannot run on this Windows architecture.");
        return FALSE;
    }
    return TRUE;
}

static BOOL take_path(void) { return take_path_ex(FALSE); }

/* ---- Registered apps & folders ListView ----------------------------------- */
static void format_profile(const vx_layer *l, WCHAR *out, SIZE_T cch)
{
    if (l->off) vx_wcscpyn(out, L"Excluded", cch);
    else if (l->real) vx_wcscpyn(out, L"Real OS", cch);
    else if (l->ver == &l->custom) wsprintfW(out, L"%u.%u.%u", l->custom.major, l->custom.minor, l->custom.build);
    else if (l->ver && l->ver->label) vx_wcscpyn(out, l->ver->label, cch);
    else vx_wcscpyn(out, L"Default", cch);
}

static void format_opts(const vx_layer *l, WCHAR *out, SIZE_T cch)
{
    WCHAR sh[160];
    out[0] = 0;
    vx_format_shims(l->shims, sh, 160);
    if (sh[0]) vx_wcscatn(out, sh, cch);
    if (l->webview2) { if (out[0]) vx_wcscatn(out, L" ", cch); vx_wcscatn(out, L"WV2", cch); }
    if (l->args[0]) {
        if (vx_chromium_part(l->args)) {
            if (out[0]) vx_wcscatn(out, L" ", cch);
            vx_wcscatn(out, L"Chromium", cch);
        } else {
            if (out[0]) vx_wcscatn(out, L" ", cch);
            vx_wcscatn(out, L"+Args", cch);
        }
    }
    if (!out[0]) vx_wcscpyn(out, L"-", cch);
}

static void add_list_row(const WCHAR *path, const WCHAR *reg_kind, BOOL is_folder)
{
    vx_meta m;
    WCHAR name[128], added[32], src[24], prof[64], opts[200], layer[600], probe[MAX_PATH + 4];
    vx_layer l;
    LVITEMW it;
    int row;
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
        else vx_wcscpyn(src, is_folder ? L"manual" : L"auto", 24);
    }
    if (src[0] >= 'a' && src[0] <= 'z') src[0] -= 32;
    /* "YYYY-MM-DD HH:MM:SS" -> "YYYY-MM-DD HH:MM" for a compact column */
    if (vx_wcslen(added) >= 16) added[16] = 0;

    vx_wcscpyn(probe, path, MAX_PATH);
    if (is_folder) {
        SIZE_T n = vx_wcslen(probe);
        if (n && probe[n - 1] != '\\') vx_wcscatn(probe, L"\\", MAX_PATH + 4);
        vx_wcscatn(probe, L"x", MAX_PATH + 4);
    }
    layer[0] = 0;
    vx_lookup_layer(probe, layer, 600);
    vx_parse_layer(layer, &l);
    format_profile(&l, prof, 64);
    format_opts(&l, opts, 200);

    vx_memset(&it, 0, sizeof(it));
    it.mask = LVIF_TEXT;
    it.iItem = (int)SendMessageW(g_list, LVM_GETITEMCOUNT, 0, 0);
    it.pszText = name;
    row = (int)SendMessageW(g_list, LVM_INSERTITEMW, 0, (LPARAM)&it);
    if (row < 0) return;

    it.iItem = row;
    it.iSubItem = 1; it.pszText = (WCHAR *)path;  SendMessageW(g_list, LVM_SETITEMTEXTW, row, (LPARAM)&it);
    it.iSubItem = 2; it.pszText = added;          SendMessageW(g_list, LVM_SETITEMTEXTW, row, (LPARAM)&it);
    it.iSubItem = 3; it.pszText = src;            SendMessageW(g_list, LVM_SETITEMTEXTW, row, (LPARAM)&it);
    it.iSubItem = 4; it.pszText = prof;           SendMessageW(g_list, LVM_SETITEMTEXTW, row, (LPARAM)&it);
    it.iSubItem = 5; it.pszText = opts;           SendMessageW(g_list, LVM_SETITEMTEXTW, row, (LPARAM)&it);
}

static BOOL list_has_path(const WCHAR *path)
{
    int i, n = (int)SendMessageW(g_list, LVM_GETITEMCOUNT, 0, 0);
    WCHAR cur[MAX_PATH];
    LVITEMW it;
    for (i = 0; i < n; i++) {
        vx_memset(&it, 0, sizeof(it));
        it.iSubItem = 1;
        it.pszText = cur;
        it.cchTextMax = MAX_PATH;
        cur[0] = 0;
        SendMessageW(g_list, LVM_GETITEMTEXTW, i, (LPARAM)&it);
        if (!vx_wcsicmp(cur, path)) return TRUE;
    }
    return FALSE;
}

/* Sorting: by the column whose header was clicked last (Name when the window
 * opens), A to Z; a second click on the same header reverses it. Empty cells
 * and "-" (no date) come last either way; equal cells go by name, then path.
 * The arrow on the header shows the column and the direction. */
static int g_sort_col;
static BOOL g_sort_desc;

static void cell(int row, int col, WCHAR *out, int cch)
{
    LVITEMW it;
    vx_memset(&it, 0, sizeof(it));
    it.mask = LVIF_TEXT;
    it.iItem = row;
    it.iSubItem = col;
    it.pszText = out;
    it.cchTextMax = cch;
    out[0] = 0;
    SendMessageW(g_list, LVM_GETITEMW, 0, (LPARAM)&it);   /* (only LVM_GETITEM while sorting) */
}

static int CALLBACK sort_compare(LPARAM a, LPARAM b, LPARAM unused)
{
    static const int then[] = { 0, 1 };
    WCHAR x[MAX_PATH], y[MAX_PATH];
    BOOL ex, ey;
    int r;
    unsigned i;
    (void)unused;
    cell((int)a, g_sort_col, x, MAX_PATH);
    cell((int)b, g_sort_col, y, MAX_PATH);
    ex = !x[0] || !vx_wcscmp(x, L"-");
    ey = !y[0] || !vx_wcscmp(y, L"-");
    if (ex != ey) return ex ? 1 : -1;
    r = ex ? 0 : lstrcmpiW(x, y);
    if (r) return g_sort_desc ? -r : r;
    for (i = 0; i < sizeof(then) / sizeof(then[0]); i++) {
        if (then[i] == g_sort_col) continue;
        cell((int)a, then[i], x, MAX_PATH);
        cell((int)b, then[i], y, MAX_PATH);
        if ((r = lstrcmpiW(x, y))) return r;
    }
    return 0;
}

static void sort_list(void)
{
    HWND hd = (HWND)SendMessageW(g_list, LVM_GETHEADER, 0, 0);
    int i, n = hd ? (int)SendMessageW(hd, HDM_GETITEMCOUNT, 0, 0) : 0, sel;
    SendMessageW(g_list, LVM_SORTITEMSEX, 0, (LPARAM)sort_compare);
    for (i = 0; i < n; i++) {
        HDITEMW h;
        vx_memset(&h, 0, sizeof(h));
        h.mask = HDI_FORMAT;
        SendMessageW(hd, HDM_GETITEMW, i, (LPARAM)&h);
        h.fmt &= ~(HDF_SORTUP | HDF_SORTDOWN);
        if (i == g_sort_col) h.fmt |= g_sort_desc ? HDF_SORTDOWN : HDF_SORTUP;
        SendMessageW(hd, HDM_SETITEMW, i, (LPARAM)&h);
    }
    sel = (int)SendMessageW(g_list, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_SELECTED);
    if (sel >= 0) SendMessageW(g_list, LVM_ENSUREVISIBLE, sel, FALSE);
}

/* VistaExt's own programs that it runs itself, for their TLS (vxupd, vxstore): not the user's to remove */
static BOOL own_program(const WCHAR *path)
{
    WCHAR own[MAX_PATH];
    int n;
    vx_tool_path(L"", own);
    n = (int)vx_wcslen(own);
    return n > 3 && !vx_wcsnicmp(path, own, n) && path[n];
}

static void refresh_list(void)
{
    HKEY k;
    DWORD idx, n, type, cb;
    WCHAR path[MAX_PATH + 4], val[600], was[MAX_PATH] = L"";
    int sel, top;
    if (!g_list) return;
    sel = (int)SendMessageW(g_list, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_SELECTED);
    top = (int)SendMessageW(g_list, LVM_GETTOPINDEX, 0, 0);
    if (sel >= 0) cell(sel, 1, was, MAX_PATH);
    SendMessageW(g_list, WM_SETREDRAW, FALSE, 0);
    SendMessageW(g_list, LVM_DELETEALLITEMS, 0, 0);

    /* 1. Registered folders & explicit app overrides in Layers */
    if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_LAYERS, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) {
        for (idx = 0; ; idx++) {
            LONG er;
            n = MAX_PATH + 4;
            cb = sizeof(val) - sizeof(WCHAR);
            er = RegEnumValueW(k, idx, path, &n, NULL, &type, (BYTE *)val, &cb);
            if (er == ERROR_NO_MORE_ITEMS) break;
            if (er != ERROR_SUCCESS) continue;
            if (n < 4 || path[1] != ':' || type != REG_SZ || own_program(path)) continue;
            val[cb / sizeof(WCHAR)] = 0;
            {
                BOOL is_dir = (path[n - 1] == '\\');
                if (is_dir || !list_has_path(path))
                    add_list_row(path, NULL, is_dir);
            }
        }
        RegCloseKey(k);
    }

    /* 2. Registered programs in Memory (skip transient watch-only entries) */
    if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, VX_REG_ROOT L"\\Memory", 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) {
        for (idx = 0; ; idx++) {
            LONG er;
            n = MAX_PATH + 4;
            cb = sizeof(val) - sizeof(WCHAR);
            er = RegEnumValueW(k, idx, path, &n, NULL, &type, (BYTE *)val, &cb);
            if (er == ERROR_NO_MORE_ITEMS) break;
            if (er != ERROR_SUCCESS) continue;
            if (n < 4 || path[1] != ':' || type != REG_SZ || own_program(path)) continue;
            val[cb / sizeof(WCHAR)] = 0;
            if (!vx_wcsicmp(val, L"watch")) continue;
            if (!list_has_path(path))
                add_list_row(path, val, path[n - 1] == '\\');
        }
        RegCloseKey(k);
    }

    sort_list();
    /* the same row is chosen, and the list stands where it stood */
    {
        int i, n2 = (int)SendMessageW(g_list, LVM_GETITEMCOUNT, 0, 0);
        LVITEMW it;
        if (top > 0 && top < n2) {
            SendMessageW(g_list, LVM_ENSUREVISIBLE, n2 - 1, FALSE);
            SendMessageW(g_list, LVM_ENSUREVISIBLE, top, FALSE);
        }
        for (i = 0; was[0] && i < n2; i++) {
            cell(i, 1, path, MAX_PATH);
            if (vx_wcsicmp(path, was)) continue;
            vx_memset(&it, 0, sizeof(it));
            it.state = it.stateMask = LVIS_SELECTED | LVIS_FOCUSED;
            SendMessageW(g_list, LVM_SETITEMSTATE, i, (LPARAM)&it);
            break;
        }
    }
    SendMessageW(g_list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(g_list, NULL, TRUE);
}

/* ---- jobs, on a worker thread ------------------------------------------------ */
static DWORD WINAPI worker(LPVOID p)
{
    job *j = p;
    if (j->op == OP_CHECK || j->op == OP_USES || j->op == OP_LACKS || g_admin) job_do(j, log_line, NULL);
    else job_as_admin(j, g_wnd);
    if (!PostMessageW(g_wnd, WM_VX_DONE, 0, (LPARAM)j)) HeapFree(GetProcessHeap(), 0, j);
    return 0;
}

static void update_controls(void)
{
    static const int settings[] = {
        IDC_VER, IDC_WV2, IDC_CHROMIUM, IDC_ARGS, IDC_CHECK, IDC_APPLY, IDC_UNDO,
        IDC_SHIM_GPU, IDC_SHIM_NO_DWRITE, IDC_SHIM_NO_FONTALIAS, IDC_SHIM_NO_TLS,
        IDC_SHIM_NO_DPI, IDC_SHIM_NO_MITIG, IDC_SHIM_NO_AFUNIX, IDC_SHIM_NO_DXGI,
        IDC_LIST_ADDAPP, IDC_LIST_ADDDIR, IDC_LIST_REMOVE, IDC_GLOBAL_VER, IDC_AUTO, IDC_GLOBAL_GPU
    };
    static const int always[] = { IDC_PATH, IDC_BROWSE, IDC_FOLDER, IDC_ONOFF, IDC_RESET, IDC_LIST_REFRESH };
    BOOL idle = !g_busy, usable = idle && is_on();
    unsigned i;
    for (i = 0; i < sizeof(settings) / sizeof(settings[0]); i++)
        if (item(settings[i])) EnableWindow(item(settings[i]), usable);
    for (i = 0; i < sizeof(always) / sizeof(always[0]); i++)
        if (item(always[i])) EnableWindow(item(always[i]), idle);
    EnableWindow(item(IDC_RUN), idle && g_path[0] && !g_isdir);
}

static void set_busy(BOOL on)
{
    static HWND focus;
    if (on) focus = GetFocus();
    g_busy = on;
    update_controls();
    if (on) SetFocus(item(IDC_CLOSE));
    else if (focus && IsWindowEnabled(focus) && GetFocus() == item(IDC_CLOSE)) SetFocus(focus);
}

static BOOL start_thread(LPTHREAD_START_ROUTINE f, void *p)
{
    HANDLE t = CreateThread(NULL, 0, f, p, 0, NULL);
    if (t) { CloseHandle(t); return TRUE; }
    set_busy(FALSE);
    status(ST_WARN, L"Windows could not start this. Close some programs and try again.");
    return FALSE;
}

static void start_job(int op)
{
    job *j;
    if (g_busy || !take_path_ex(op == OP_UNDO)) return;
    if (!is_on()) { status(ST_INFO, L"VistaExt is off. Turn it on to set up programs."); return; }
    if (op == OP_APPLY && vxp_off_limits(g_path)) {
        status(ST_WARN, L"VistaExt does not change Windows' own folder or a whole drive. Choose the program's own folder.");
        return;
    }
    if (op == OP_APPLY && vx_wcsicmp(g_path, g_loaded)) {
        load_settings();
        status(ST_INFO, L"These are this program's settings. Adjust them if needed, then click Apply again.");
        return;
    }
    if (op == OP_APPLY && !vxp_memory_registered(g_path) && !vx_ask_game(g_wnd, g_path)) return;
    if (!(j = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*j)))) return;
    j->op = op;
    j->isdir = g_isdir;
    vx_wcscpyn(j->path, g_path, MAX_PATH);
    settings_key_path(j->key);
    if (op == OP_APPLY) read_controls(j->layer, 600);
    SendMessageW(item(IDC_LOGPICK), CB_SETCURSEL, 0, 0);
    SetWindowTextW(g_log, L"");
    status(ST_BUSY, op == OP_CHECK ? L"Looking at the program..."
                  : op == OP_APPLY ? L"Setting the program up..."
                                   : L"Removing VistaExt settings for this entry...");
    set_busy(TRUE);
    if (!start_thread(worker, j)) HeapFree(GetProcessHeap(), 0, j);
}

/* ---- lists to save: what a program uses, what VistaExt lacks (vxpatch/usage.c) ---- */
static BOOL ask_where(const WCHAR *name, WCHAR *out)
{
    static const COMDLG_FILTERSPEC types[] = { { L"Text, with a table (.csv) beside it", L"*.txt" } };
    IFileSaveDialog *d;
    IShellItem *it;
    WCHAR *p;
    DWORD opt;
    BOOL ok = FALSE;
    if (FAILED(CoCreateInstance(&CLSID_FileSaveDialog, NULL, CLSCTX_INPROC_SERVER, &IID_IFileSaveDialog, (void **)&d))) return FALSE;
    d->lpVtbl->GetOptions(d, &opt);
    d->lpVtbl->SetOptions(d, opt | FOS_FORCEFILESYSTEM);
    d->lpVtbl->SetTitle(d, L"Save the list");
    d->lpVtbl->SetFileTypes(d, 1, types);
    d->lpVtbl->SetDefaultExtension(d, L"txt");
    d->lpVtbl->SetFileName(d, name);
    if (SUCCEEDED(d->lpVtbl->Show(d, g_wnd)) && SUCCEEDED(d->lpVtbl->GetResult(d, &it))) {
        if (SUCCEEDED(it->lpVtbl->GetDisplayName(it, SIGDN_FILESYSPATH, &p))) {
            if ((ok = vx_wcslen(p) < MAX_PATH - 4)) vx_wcscpyn(out, p, MAX_PATH);
            CoTaskMemFree(p);
        }
        it->lpVtbl->Release(it);
    }
    d->lpVtbl->Release(d);
    return ok;
}

static void start_list(int op)
{
    WCHAR name[MAX_PATH + 40], out[MAX_PATH];
    const WCHAR *p, *last;
    job *j;
    if (g_busy) return;
    if (op == OP_USES) {
        if (!take_path()) return;
        for (p = last = g_path; *p; p++) if (*p == '\\' && p[1]) last = p + 1;
        wsprintfW(name, L"What %s uses.txt", last[1] == ':' ? L"this drive" : last);
    } else vx_wcscpyn(name, L"What VistaExt lacks.txt", MAX_PATH);
    if (!ask_where(name, out)) return;
    if (!(j = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*j)))) return;
    j->op = op;
    j->isdir = g_isdir;
    if (op == OP_USES) vx_wcscpyn(j->path, g_path, MAX_PATH);
    vx_wcscpyn(j->out, out, MAX_PATH);
    SendMessageW(item(IDC_LOGPICK), CB_SETCURSEL, 0, 0);
    SetWindowTextW(g_log, L"");
    status(ST_BUSY, op == OP_USES ? L"Looking at every file. A big program takes a minute..." : L"Looking for every function of Windows...");
    set_busy(TRUE);
    if (!start_thread(worker, j)) HeapFree(GetProcessHeap(), 0, j);
}

static void list_done(const job *j)
{
    WCHAR s[300];
    if (j->failed) {
        status(ST_WARN, j->op == OP_USES && !j->uses.files ? L"There is no program in this folder."
                      : j->op == OP_LACKS ? L"The list could not be made. Choose another folder for it; if that does not help, install VistaExt again."
                                          : L"The list could not be saved there. Choose another folder for it.");
        return;
    }
    if (j->op == OP_USES)
        wsprintfW(s, L"Saved. %d files use %d things of Windows; %d are missing, %d of them needed at start.",
                  j->uses.files, j->uses.uses, j->uses.missing, j->uses.at_start);
    else wsprintfW(s, L"Saved. %d functions of Windows are missing here, with VistaExt too.", j->lacks);
    status(j->op == OP_USES && j->uses.at_start ? ST_WARN : ST_INFO, s);
    ShellExecuteW(g_wnd, NULL, j->out, NULL, NULL, SW_SHOWNORMAL);
}

static void say_result(const job *j)
{
    WCHAR s[300];
    const vxp_stats *st = &j->st;
    BOOL dry = j->op == OP_CHECK;
    if (j->op == OP_UNDO) {
        if (j->failed) wsprintfW(s, L"Some files could not be put back. Close the program, then click Remove again.");
        else vx_wcscpyn(s, L"Removed: this program runs without VistaExt now.", 300);
        status(j->failed ? ST_WARN : ST_INFO, s);
    } else if (st->failed)
        status(ST_WARN, dry ? L"A part of the program could not be read. Close it, then click Check again."
                            : L"The program could not be set up completely. Close it, then click Apply again.");
    else if (st->unsupported) {
        wsprintfW(s, L"This program needs %d function(s) VistaExt does not have. See details below.", st->unsupported);
        status(ST_WARN, s);
    } else if (dry)
        status(st->patched ? ST_INFO : ST_PLAIN, st->patched ? L"This program needs VistaExt. Click Apply to set it up."
                                                             : L"This program should run as it is. Click Apply only if it does not.");
    else status(ST_INFO, g_isdir ? L"Saved. Programs in this folder now use these VistaExt settings."
                                 : L"Saved. Click Run to launch the program with these settings.");
    if ((st->failed || st->unsupported) && !g_more) show_more(TRUE);
}

static void job_done(job *j)
{
    set_busy(FALSE);
    if (j->op == OP_USES || j->op == OP_LACKS) list_done(j);
    else if (j->cancelled) status(ST_PLAIN, L"Nothing was changed.");
    else {
        say_result(j);
        if (j->op != OP_CHECK) {
            refresh_list();
            if (j->op == OP_UNDO) load_settings();
        }
    }
    HeapFree(GetProcessHeap(), 0, j);
}

/* ---- choosing the program --------------------------------------------------- */
static void use_path_ex(const WCHAR *p, BOOL auto_check)
{
    SetWindowTextW(item(IDC_PATH), p);
    if (take_path()) {
        load_settings();
        if (auto_check) {
            if (is_on()) start_job(OP_CHECK);
            else status(ST_INFO, L"VistaExt is off. Turn it on to set up programs.");
        } else {
            status(ST_PLAIN, L"Loaded settings for selection. Change profile or shims and click Apply.");
        }
    }
}

static void use_path(const WCHAR *p) { use_path_ex(p, TRUE); }

static void browse(BOOL folder)
{
    static const COMDLG_FILTERSPEC types[] = { { L"Programs", L"*.exe" }, { L"All files", L"*.*" } };
    IFileOpenDialog *d;
    IShellItem *it;
    WCHAR *p;
    DWORD opt;
    if (FAILED(CoCreateInstance(&CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER, &IID_IFileOpenDialog, (void **)&d))) return;
    d->lpVtbl->GetOptions(d, &opt);
    d->lpVtbl->SetOptions(d, opt | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST | (folder ? FOS_PICKFOLDERS : 0));
    d->lpVtbl->SetTitle(d, folder ? L"Choose a program folder" : L"Choose a program");
    if (!folder) d->lpVtbl->SetFileTypes(d, 2, types);
    if (SUCCEEDED(d->lpVtbl->Show(d, g_wnd)) && SUCCEEDED(d->lpVtbl->GetResult(d, &it))) {
        if (SUCCEEDED(it->lpVtbl->GetDisplayName(it, SIGDN_FILESYSPATH, &p))) {
            use_path(p);
            CoTaskMemFree(p);
        }
        it->lpVtbl->Release(it);
    }
    d->lpVtbl->Release(d);
}

static void let_drops_in(HWND w)
{
    static const UINT msgs[] = { WM_DROPFILES, WM_COPYDATA, 0x0049 };
    HMODULE u = GetModuleHandleW(L"user32.dll");
    BOOL (WINAPI *ex)(HWND, UINT, DWORD, void *) = (BOOL (WINAPI *)(HWND, UINT, DWORD, void *))(void *)GetProcAddress(u, "ChangeWindowMessageFilterEx");
    BOOL (WINAPI *all)(UINT, DWORD) = (BOOL (WINAPI *)(UINT, DWORD))(void *)GetProcAddress(u, "ChangeWindowMessageFilter");
    unsigned i;
    for (i = 0; i < sizeof(msgs) / sizeof(msgs[0]); i++) {
        if (ex) ex(w, msgs[i], 1, NULL);
        else if (all) all(msgs[i], 1);
    }
}

static void dropped(HDROP h)
{
    WCHAR f[MAX_PATH], t[MAX_PATH], args[8], dir[MAX_PATH];
    if (!g_busy && DragQueryFileW(h, 0, f, MAX_PATH))
        use_path(ends_with_i(f, L".lnk") && read_shortcut(f, t, args, 8, dir) ? t : f);
    DragFinish(h);
}

static void run_program(void)
{
    WCHAR dir[MAX_PATH];
    SIZE_T n;
    if (g_busy || !take_path() || g_isdir) return;
    vx_wcscpyn(dir, g_path, MAX_PATH);
    n = vx_wcslen(dir);
    while (n && dir[n - 1] != '\\') n--;
    if (n > 3) n--;
    dir[n] = 0;
    if (!g_admin || !vx_run_as_user(g_path, NULL, dir)) ShellExecuteW(g_wnd, NULL, g_path, NULL, dir, SW_SHOWNORMAL);
}

/* ---- Global settings (Enable, Auto, Global Version, Global GPU, Reset) ---- */
typedef struct { int tag; WCHAR pipe_cmd[64]; WCHAR cli_arg[64]; } global_chg;

static WCHAR g_custom_global_ver[48];
static int g_ver_set = -1;               /* the list's row that is in force */
enum { TIMER_VER = 77, IDC_VER_SETTLED = 0x7F01 };
static void CALLBACK ver_settled(HWND w, UINT m, UINT_PTR id, DWORD t)
{
    (void)m; (void)t;
    if (SendMessageW(item(IDC_GLOBAL_VER), CB_GETDROPPEDSTATE, 0, 0)) return;      /* (still open: again in a moment) */
    KillTimer(w, id);
    SendMessageW(w, WM_COMMAND, IDC_VER_SETTLED, 0);
}

static void sync_global_controls(void)
{
    WCHAR gv[64];
    HWND cb = item(IDC_GLOBAL_VER);
    int i, sel = 0, cnt;
    g_loading = TRUE;
    CheckDlgButton(g_wnd, IDC_AUTO, vx_setting(L"Auto", 1) ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(g_wnd, IDC_GLOBAL_GPU, vx_setting(L"EnableGpu", 0) ? BST_CHECKED : BST_UNCHECKED);
    cnt = (int)SendMessageW(cb, CB_GETCOUNT, 0, 0);
    while (cnt > vx_osver_count + 1) {
        SendMessageW(cb, CB_DELETESTRING, (WPARAM)(cnt - 1), 0);
        cnt--;
    }
    g_custom_global_ver[0] = 0;
    gv[0] = 0;
    if (!vx_global_version(gv, 64) || !vx_wcsicmp(gv, L"REAL")) sel = 0;
    else {
        sel = -1;
        for (i = 0; i < vx_osver_count; i++)
            if (!vx_wcsicmp(gv, vx_osvers[i].token)) { sel = i + 1; break; }
        if (sel < 0) {
            vx_wcscpyn(g_custom_global_ver, gv, 48);
            sel = (int)SendMessageW(cb, CB_ADDSTRING, 0, (LPARAM)gv);
        }
    }
    SendMessageW(cb, CB_SETCURSEL, sel >= 0 ? sel : 0, 0);
    g_ver_set = sel >= 0 ? sel : 0;
    g_loading = FALSE;
}

static void show_onoff(void)
{
    BOOL on = is_on();
    RECT r;
    WCHAR t[200];
    vx_wcscpyn(t, on ? L"Programs made for newer versions of Windows can run on this PC."
                     : L"Windows works as it does without VistaExt.", 200);
    if (vx_restart_state() > 0) vx_wcscatn(t, L" Restart Windows to finish the last change.", 200);
    SetWindowTextW(item(IDC_ONTITLE), on ? L"VistaExt is on" : L"VistaExt is off");
    SetWindowTextW(item(IDC_ONTEXT), t);
    SetWindowTextW(item(IDC_ONOFF), on ? L"&Turn off" : L"&Turn on");
    sync_global_controls();
    SetRect(&r, 0, 0, ui_px(64), ui_px(64));
    InvalidateRect(g_wnd, &r, TRUE);
    update_controls();
}

static DWORD WINAPI change_worker(LPVOID p)
{
    global_chg *c = p;
    int how = vx_change(g_wnd, c->pipe_cmd, c->cli_arg);
    int tag = c->tag;
    HeapFree(GetProcessHeap(), 0, c);
    PostMessageW(g_wnd, WM_VX_SWITCHED, (WPARAM)how, (LPARAM)tag);
    return 0;
}

static void run_global_change(int tag, const WCHAR *pipe_cmd, const WCHAR *cli_arg, const WCHAR *busy_msg)
{
    global_chg *c;
    if (g_busy) return;
    if (!(c = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*c)))) return;
    c->tag = tag;
    vx_wcscpyn(c->pipe_cmd, pipe_cmd, 64);
    vx_wcscpyn(c->cli_arg, cli_arg, 64);
    status(ST_BUSY, busy_msg);
    set_busy(TRUE);
    if (!start_thread(change_worker, c)) HeapFree(GetProcessHeap(), 0, c);
}

static void run_switch(void)
{
    BOOL on = is_on();
    if (g_busy) return;
    if (on && !ui_ask(g_wnd, NULL, L"Turn VistaExt off?",
                      L"Windows then works as it does without VistaExt: programs that need it do not start until you "
                      L"turn it on again. Your settings are kept.", L"&Turn off")) return;
    run_global_change(CHG_SWITCH, on ? L"DISABLE" : L"ENABLE", on ? L"/disable" : L"/enable",
                      on ? L"Turning VistaExt off..." : L"Turning VistaExt on...");
}

static void switched(int how, int tag)
{
    set_busy(FALSE);
    show_onoff();
    if (how == CHANGE_CANCELLED) { status(ST_PLAIN, L"Nothing was changed."); return; }
    if (how == CHANGE_RUNNING) { status(ST_INFO, L"This takes longer than usual and is still being done."); return; }
    if (how == CHANGE_FAILED) {
        status(ST_WARN, L"Could not apply the change. Run as administrator or check VistaExt.log.");
        return;
    }
    if (tag == CHG_RESET) {
        refresh_list();
        if (g_path[0]) load_settings();
        status(ST_INFO, L"VistaExt settings have been reset to defaults.");
    } else if (tag == CHG_AUTO) {
        status(ST_INFO, vx_setting(L"Auto", 1) ? L"Auto-registration of newly installed apps is now ON."
                                               : L"Auto-registration of newly installed apps is now OFF.");
    } else if (tag == CHG_GPU) {
        status(ST_INFO, vx_setting(L"EnableGpu", 0) ? L"Chromium hardware GPU acceleration default is now ON."
                                                    : L"Chromium hardware GPU acceleration default is now OFF (software fallback).");
    } else if (tag == CHG_VER) {
        status(ST_INFO, L"Default Windows version updated for programs using the global profile.");
    } else if (vx_restart_state() > 0) {
        status(ST_WARN, L"Some files were in use. Restart Windows to finish.");
    } else {
        status(ST_INFO, is_on() ? L"VistaExt is on." : L"VistaExt is off. Running programs keep it until closed.");
    }
}

/* ---- Log viewer ----------------------------------------------------------- */
static const struct { const WCHAR *label; const WCHAR *rel; BOOL local; } g_logs[] = {
    { L"Job output (this window)",   NULL,                                     FALSE },
    { L"VistaExt.log (main)",        L"\\VistaExt\\VistaExt.log",              FALSE },
    { L"decisions.log (auto-reg)",   L"\\VistaExt Diagnostics\\decisions.log", FALSE },
    { L"programs.log (runs)",        L"\\VistaExt Diagnostics\\programs.log",  FALSE },
    { L"events.log (errors)",        L"\\VistaExt Diagnostics\\events.log",    FALSE },
    { L"setup.log (installer)",      L"\\VistaExt\\setup.log",                 FALSE },
    { L"crashes.log (user crashes)", L"\\VistaExt\\crashes.log",               TRUE  },
};

static BOOL log_file_path(int idx, WCHAR *out)
{
    out[0] = 0;
    if (idx <= 0 || idx >= (int)(sizeof(g_logs) / sizeof(g_logs[0]))) return FALSE;
    if (g_logs[idx].local) {
        if (!GetEnvironmentVariableW(L"LOCALAPPDATA", out, MAX_PATH)) return FALSE;
    } else {
        if (!vx_shared_folder(VX_FOLDER_PROGRAMDATA, out)) return FALSE;
    }
    vx_wcscatn(out, g_logs[idx].rel, MAX_PATH);
    return TRUE;
}

/* Read tail (up to 64 KB) of a UTF-8/ANSI log file into g_log. */
static void load_selected_log(void)
{
    int idx = (int)SendMessageW(item(IDC_LOGPICK), CB_GETCURSEL, 0, 0);
    WCHAR path[MAX_PATH];
    HANDLE h;
    LARGE_INTEGER sz;
    DWORD to_read, got = 0;
    char *raw;
    WCHAR *wbuf;
    int wlen;
    if (idx <= 0) return;
    if (!log_file_path(idx, path)) { SetWindowTextW(g_log, L"(Log path unavailable)"); return; }
    h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        WCHAR m[MAX_PATH + 48];
        wsprintfW(m, L"(Log file does not exist yet: %s)", path);
        SetWindowTextW(g_log, m);
        return;
    }
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart <= 0) {
        CloseHandle(h);
        SetWindowTextW(g_log, L"(Log file is empty)");
        return;
    }
    to_read = sz.QuadPart > 65536 ? 65536u : (DWORD)sz.QuadPart;
    if (sz.QuadPart > 65536) {
        LARGE_INTEGER pos;
        pos.QuadPart = sz.QuadPart - to_read;
        SetFilePointerEx(h, pos, NULL, FILE_BEGIN);
    }
    raw = HeapAlloc(GetProcessHeap(), 0, to_read + 1);
    if (!raw) { CloseHandle(h); return; }
    if (!ReadFile(h, raw, to_read, &got, NULL)) got = 0;
    CloseHandle(h);
    raw[got] = 0;
    {
        const char *start = raw;
        if (got >= 3 && (BYTE)raw[0] == 0xEF && (BYTE)raw[1] == 0xBB && (BYTE)raw[2] == 0xBF) start += 3;
        wlen = MultiByteToWideChar(CP_UTF8, 0, start, -1, NULL, 0);
        if (wlen <= 0) wlen = MultiByteToWideChar(CP_ACP, 0, start, -1, NULL, 0);
        wbuf = wlen > 0 ? HeapAlloc(GetProcessHeap(), 0, (SIZE_T)wlen * sizeof(WCHAR)) : NULL;
        if (wbuf) {
            if (!MultiByteToWideChar(CP_UTF8, 0, start, -1, wbuf, wlen))
                MultiByteToWideChar(CP_ACP, 0, start, -1, wbuf, wlen);
            SetWindowTextW(g_log, wbuf);
            /* Scroll to bottom so the newest entries are immediately visible. */
            SendMessageW(g_log, EM_SETSEL, wlen - 1, wlen - 1);
            SendMessageW(g_log, EM_SCROLLCARET, 0, 0);
            HeapFree(GetProcessHeap(), 0, wbuf);
        }
    }
    HeapFree(GetProcessHeap(), 0, raw);
}

/* ---- help --------------------------------------------------------------------- */
static void show_updates(void)
{
    static WCHAR list[PREREQ_CCH];
    int n = prereq_list(list, PREREQ_CCH, TRUE);
    if (!n) {
        ui_tell(g_wnd, TD_INFORMATION_ICON, L"No updates are missing", L"This PC has the Microsoft updates VistaExt looks for.");
        return;
    }
    vx_wcscatn(list, L"\n\n" PREREQ_WHERE, PREREQ_CCH);
    ui_tell_links(g_wnd, TD_INFORMATION_ICON, n == 1 ? L"This PC lacks an update that many programs need"
                                               : L"This PC lacks updates that many programs need", list);
}

static void open_in_shared(const WCHAR *sub, const WCHAR *with, const WCHAR *none, const WCHAR *why)
{
    WCHAR f[MAX_PATH], arg[MAX_PATH + 4], exe[MAX_PATH];
    if (!vx_shared_folder(VX_FOLDER_PROGRAMDATA, f)) return;
    vx_wcscatn(f, sub, MAX_PATH);
    if (GetFileAttributesW(f) == INVALID_FILE_ATTRIBUTES) { ui_tell(g_wnd, TD_INFORMATION_ICON, none, why); return; }
    if (!with) { ShellExecuteW(g_wnd, L"open", f, NULL, NULL, SW_SHOWNORMAL); return; }
    wsprintfW(arg, L"\"%s\"", f);
    GetSystemDirectoryW(exe, MAX_PATH);
    vx_wcscatn(exe, with, MAX_PATH);
    if (!g_admin || !vx_run_as_user(exe, arg, NULL)) ShellExecuteW(g_wnd, NULL, exe, arg, NULL, SW_SHOWNORMAL);
}

static void open_current_log_notepad(void)
{
    int idx = (int)SendMessageW(item(IDC_LOGPICK), CB_GETCURSEL, 0, 0);
    WCHAR path[MAX_PATH], arg[MAX_PATH + 4], exe[MAX_PATH];
    if (idx <= 0) idx = 1;
    if (!log_file_path(idx, path) || GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) {
        ui_tell(g_wnd, TD_INFORMATION_ICON, L"The log is empty", L"No entries have been written to this log yet.");
        return;
    }
    wsprintfW(arg, L"\"%s\"", path);
    GetSystemDirectoryW(exe, MAX_PATH);
    vx_wcscatn(exe, L"\\notepad.exe", MAX_PATH);
    if (!g_admin || !vx_run_as_user(exe, arg, NULL)) ShellExecuteW(g_wnd, NULL, exe, arg, NULL, SW_SHOWNORMAL);
}

static void save_diagnostics(void)
{
    WCHAR script[MAX_PATH], sys[MAX_PATH], args[MAX_PATH + 20];
    vx_tool_path(L"vx-diagnostics.cmd", script);
    if (GetFileAttributesW(script) == INVALID_FILE_ATTRIBUTES) {
        ui_tell(g_wnd, TD_WARNING_ICON, L"The diagnostics cannot be saved", L"vx-diagnostics.cmd is missing. Reinstall VistaExt.");
        return;
    }
    GetSystemDirectoryW(sys, MAX_PATH);
    vx_wcscatn(sys, L"\\cmd.exe", MAX_PATH);
    wsprintfW(args, L"/c \"\"%s\"\"", script);
    if ((INT_PTR)ShellExecuteW(g_wnd, L"runas", sys, args, NULL, SW_SHOWNORMAL) > 32)
        status(ST_INFO, L"Saving diagnostics: see the command window. Its folder opens when done.");
}

/* ---- Check for updates ---------------------------------------------------------
 * vxupd.exe asks GitHub for VistaExt's releases (src/vxupd/vxupd.c says how).
 * On Vista it can only reach GitHub with VistaExt's TLS 1.2 (secvx.dll), so
 * VistaExt runs it there: it is registered like a program opened with
 * VistaExt, once. The answer comes on a thread of its own; the window stays
 * usable. */
#define RELEASES_PAGE L"https://github.com/StupidKrypt/vista7EXT/releases"
typedef struct { DWORD code; WCHAR this_[128], name[128], url[300], date[40]; } upd_result;
static volatile LONG g_checking;

static void upd_field(const char *out, const char *key, WCHAR *dst, int cap)
{
    const char *p = out;
    size_t kl = 0;
    while (key[kl]) kl++;
    dst[0] = 0;
    for (; *p; p++) {
        const char *e;
        int i;
        size_t k;
        if (p != out && p[-1] != '\n') continue;
        for (k = 0; k < kl && p[k] == key[k]; k++) ;
        if (k < kl || p[kl] != ' ') continue;
        for (e = p + kl + 1; *e && *e != '\r' && *e != '\n'; e++) ;
        i = MultiByteToWideChar(CP_UTF8, 0, p + kl + 1, (int)(e - p - kl - 1), dst, cap - 1);
        dst[i > 0 ? i : 0] = 0;
        return;
    }
}

#define NOT_STARTED 0xFFFF                       /* upd_result.code: vxupd.exe is not there, or may not run */

static DWORD WINAPI update_thread(void *arg)
{
    upd_result *r = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*r));
    WCHAR exe[MAX_PATH], cmd[MAX_PATH + 4];
    char out[4096];
    DWORD got = 0, n;
    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    HANDLE rd = NULL, wr = NULL;
    (void)arg;
    if (!r) { InterlockedExchange(&g_checking, 0); return 0; }
    r->code = 3;                                                 /* (vxupd.exe could not be started) */
    vx_tool_path(L"vxupd.exe", exe);
    if (GetFileAttributesW(exe) != INVALID_FILE_ATTRIBUTES && !vxp_memory_registered(exe)) vxp_open_with(exe, FALSE);
    wsprintfW(cmd, L"\"%s\"", exe);
    if (CreatePipe(&rd, &wr, &sa, 0)) {
        SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
        vx_memset(&si, 0, sizeof(si));
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdOutput = si.hStdError = wr;
        si.hStdInput = NULL;
        if (CreateProcessW(exe, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
            CloseHandle(wr);
            wr = NULL;
            /* (what it prints is far less than a pipe holds: it never waits for a reader) */
            if (WaitForSingleObject(pi.hProcess, 90000) != WAIT_OBJECT_0) { TerminateProcess(pi.hProcess, 2); WaitForSingleObject(pi.hProcess, 5000); }
            while (got < sizeof(out) - 1 && PeekNamedPipe(rd, NULL, 0, NULL, &n, NULL) && n &&
                   ReadFile(rd, out + got, (DWORD)(sizeof(out) - 1 - got), &n, NULL) && n) got += n;
            if (!GetExitCodeProcess(pi.hProcess, &r->code)) r->code = 2;
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        } else r->code = NOT_STARTED;
    }
    if (wr) CloseHandle(wr);
    if (rd) CloseHandle(rd);
    out[got] = 0;
    upd_field(out, "THIS", r->this_, 128);
    upd_field(out, "NAME", r->name, 128);
    upd_field(out, "URL", r->url, 300);
    upd_field(out, "DATE", r->date, 40);
    if (!r->date[10] || r->date[10] == 'T') r->date[10] = 0;     /* the day: "2026-12-20" */
    if (!PostMessageW(g_wnd, WM_VX_UPDATES, 0, (LPARAM)r)) { HeapFree(GetProcessHeap(), 0, r); InterlockedExchange(&g_checking, 0); }
    return 0;
}

static void check_updates(void)
{
    HANDLE t;
    if (InterlockedExchange(&g_checking, 1)) return;
    EnableWindow(item(IDC_UPDATES), FALSE);
    status(ST_BUSY, L"Checking for a newer VistaExt...");
    if (!(t = CreateThread(NULL, 0, update_thread, NULL, 0, NULL))) {
        InterlockedExchange(&g_checking, 0);
        EnableWindow(item(IDC_UPDATES), TRUE);
        status(ST_WARN, L"The update check could not be started.");
        return;
    }
    CloseHandle(t);
}

static void updates_done(upd_result *r)
{
    static WCHAR m[1200];
    const WCHAR *page = r->url[0] ? r->url : RELEASES_PAGE;
    InterlockedExchange(&g_checking, 0);
    EnableWindow(item(IDC_UPDATES), TRUE);
    status(ST_PLAIN, L"");
    if (r->code == 0) {
        wsprintfW(m, L"This is %s, the newest release.", r->this_[0] ? r->this_ : L"VistaExt");
        ui_tell(g_wnd, TD_INFORMATION_ICON, L"VistaExt is up to date", m);
    } else if (r->code == 10) {
        wsprintfW(m, L"%s is out%s%s. You have %s.\n\n<a href=\"%s\">Open its download page</a>. Its setup offers Update "
                     L"and keeps your settings.", r->name, r->date[0] ? L" since " : L"", r->date, r->this_, page);
        ui_tell_links(g_wnd, TD_INFORMATION_ICON, L"A newer VistaExt is available", m);
    } else if (r->code == 11) {
        wsprintfW(m, L"This build (%s) is not one of the published releases. The newest published one is %s%s%s.\n\n"
                     L"<a href=\"%s\">Open its download page</a>", r->this_, r->name, r->date[0] ? L", from " : L"", r->date, page);
        ui_tell_links(g_wnd, TD_INFORMATION_ICON, L"VistaExt's releases", m);
    } else if (r->code == NOT_STARTED) {
        wsprintfW(m, L"VistaExt's own program for it, vxupd.exe, could not be started. An antivirus program may have removed or "
                     L"blocked it: installing VistaExt again puts it back.\n\n<a href=\"%s\">Open the releases page</a>", RELEASES_PAGE);
        ui_tell_links(g_wnd, TD_WARNING_ICON, L"The update check could not be started", m);
    } else {
        wsprintfW(m, L"VistaExt could not read the list of releases from GitHub. Check that this PC is online, then try "
                     L"again, or <a href=\"%s\">open the releases page</a>.", RELEASES_PAGE);
        ui_tell_links(g_wnd, TD_WARNING_ICON, L"The update check did not get an answer", m);
    }
    HeapFree(GetProcessHeap(), 0, r);
}

static void link_clicked(const WCHAR *id)
{
    if (!vx_wcsicmp(id, L"updates")) show_updates();
    else if (!vx_wcsicmp(id, L"reports"))
        open_in_shared(L"\\VistaExt Diagnostics\\errors", NULL, L"There are no error reports",
                       vx_setting(L"Reports", 1) ? L"Nothing VistaExt runs has gone wrong yet."
                                                 : L"Error reports are turned off in the tray menu.");
    else if (!vx_wcsicmp(id, L"log")) open_current_log_notepad();
    else if (!vx_wcsicmp(id, L"diag")) save_diagnostics();
    else if (!vx_wcsicmp(id, L"check")) start_job(OP_CHECK);
    else if (!vx_wcsicmp(id, L"uses")) start_list(OP_USES);
    else if (!vx_wcsicmp(id, L"lacks")) start_list(OP_LACKS);
}

static void ensure_tray(void)
{
    WCHAR exe[MAX_PATH];
    if (FindWindowW(L"VistaExtTray", NULL)) return;
    vx_tool_path(L"vxtray.exe", exe);
    if (GetFileAttributesW(exe) == INVALID_FILE_ATTRIBUTES) return;
    if (!g_admin || !vx_run_as_user(exe, NULL, NULL)) ShellExecuteW(NULL, NULL, exe, NULL, NULL, SW_SHOWNORMAL);
}

/* ---- the window ------------------------------------------------------------------ */
static HWND g_extra[20];
static int g_nextra, g_short, g_tall;
static BOOL g_building_extra;

static HWND add(const WCHAR *cls, const WCHAR *text, DWORD style, int x, int y, int w, int h, int id, DWORD ex)
{
    HWND c = ui_add(g_wnd, cls, text, (g_building_extra ? 0 : WS_VISIBLE) | style, ex, x, y, w, h, id, g_look.font);
    if (g_building_extra && g_nextra < (int)(sizeof(g_extra) / sizeof(g_extra[0]))) g_extra[g_nextra++] = c;
    return c;
}

static HWND button(const WCHAR *text, DWORD style, int x, int y, int w, int id, BOOL shield)
{
    HWND b = add(L"BUTTON", text, WS_TABSTOP | style, x, y, w, BTN_H, id, 0);
    if (shield && !g_admin) SendMessageW(b, BCM_SETSHIELD, 0, TRUE);
    return b;
}

static int build_switch(int y)
{
    HWND gver;
    int i;
    SendMessageW(add(L"STATIC", L"", SS_NOPREFIX, MARGIN + 42, y - 3, 360, 22, IDC_ONTITLE, 0), WM_SETFONT, (WPARAM)g_look.head, 0);
    add(L"STATIC", L"", SS_NOPREFIX, MARGIN + 42, y + 21, 390, 28, IDC_ONTEXT, 0);
    button(L"", 0, RIGHT - 94, y + 2, 94, IDC_ONOFF, TRUE);
    y += 52;
    /* Global control strip */
    add(L"BUTTON", L"Auto-re&gister new apps", WS_TABSTOP | BS_AUTOCHECKBOX, MARGIN, y + 3, 152, 17, IDC_AUTO, 0);
    add(L"BUTTON", L"Chromium &GPU default", WS_TABSTOP | BS_AUTOCHECKBOX, MARGIN + 158, y + 3, 142, 17, IDC_GLOBAL_GPU, 0);
    add(L"STATIC", L"Default OS:", 0, MARGIN + 306, y + 4, 62, 16, -1, 0);
    gver = add(WC_COMBOBOXW, L"", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, MARGIN + 370, y, 162, 220, IDC_GLOBAL_VER, 0);
    SendMessageW(gver, CB_ADDSTRING, 0, (LPARAM)L"This PC's real version");
    for (i = 0; i < vx_osver_count; i++) SendMessageW(gver, CB_ADDSTRING, 0, (LPARAM)vx_osvers[i].label);
    button(L"Rese&t...", 0, RIGHT - 82, y, 82, IDC_RESET, TRUE);
    return y + 32;
}

static int g_rule1_x, g_rule1_y;
static int g_rule2_x, g_rule2_y;
#define LIST_HEADING L"Registered apps and folders"
#define PROG_HEADING L"Selected app or folder settings"

static int build_list(int y)
{
    static const struct { const WCHAR *title; int w; } cols[] = {
        { L"Name",    115 },
        { L"Path",    215 },
        { L"Added",    96 },
        { L"Source",   58 },
        { L"Profile",  86 },
        { L"Shims",    80 },
    };
    unsigned i;
    g_rule1_x = MARGIN + ui_text_width(LIST_HEADING, g_look.font) + 8;
    add(L"STATIC", LIST_HEADING, SS_NOPREFIX, MARGIN, y, g_rule1_x - MARGIN - 8, 16, IDC_LISTHEAD, 0);
    g_rule1_y = y + 8;
    y += 20;
    g_list = add(WC_LISTVIEWW, L"", WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
                 MARGIN, y, RIGHT - MARGIN, 128, IDC_LIST, WS_EX_CLIENTEDGE);
    SendMessageW(g_list, LVM_SETEXTENDEDLISTVIEWSTYLE, 0, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_DOUBLEBUFFER);
    for (i = 0; i < sizeof(cols) / sizeof(cols[0]); i++) {
        LVCOLUMNW col;
        vx_memset(&col, 0, sizeof(col));
        col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
        col.cx = ui_px(cols[i].w);
        col.pszText = (WCHAR *)cols[i].title;
        col.iSubItem = (int)i;
        SendMessageW(g_list, LVM_INSERTCOLUMNW, i, (LPARAM)&col);
    }
    y += 133;
    button(L"Add &App...", 0, MARGIN, y, 88, IDC_LIST_ADDAPP, FALSE);
    button(L"Add F&older...", 0, MARGIN + 94, y, 92, IDC_LIST_ADDDIR, FALSE);
    button(L"R&emove", 0, MARGIN + 192, y, 88, IDC_LIST_REMOVE, TRUE);
    button(L"Get a Store app...", 0, RIGHT - 210, y, 126, IDC_STORE, FALSE);
    button(L"Re&fresh", 0, RIGHT - 78, y, 78, IDC_LIST_REFRESH, FALSE);
    return y + 32;
}

static int build_program(int y)
{
    HWND ver;
    int i;
    g_rule2_x = MARGIN + ui_text_width(PROG_HEADING, g_look.font) + 8;
    add(L"STATIC", PROG_HEADING, SS_NOPREFIX, MARGIN, y, g_rule2_x - MARGIN - 8, 16, IDC_HEADING, 0);
    g_rule2_y = y + 8;
    y += 22;
    add(L"STATIC", L"&Program / folder:", 0, MARGIN, y + 4, COL2 - MARGIN - 6, 16, -1, 0);
    add(L"EDIT", g_path, WS_TABSTOP | ES_AUTOHSCROLL, COL2, y, RIGHT - COL2 - 178, 22, IDC_PATH, WS_EX_CLIENTEDGE);
    button(L"&Browse...", 0, RIGHT - 172, y, 82, IDC_BROWSE, FALSE);
    button(L"Fol&der...", 0, RIGHT - 84, y, 84, IDC_FOLDER, FALSE);
    y += 27;
    add(L"STATIC", L"&Version profile:", 0, MARGIN, y + 4, COL2 - MARGIN - 6, 16, -1, 0);
    ver = add(WC_COMBOBOXW, L"", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, COL2, y, 240, 260, IDC_VER, 0);
    SendMessageW(ver, CB_ADDSTRING, 0, (LPARAM)L"Global default (recommended)");
    SendMessageW(ver, CB_ADDSTRING, 0, (LPARAM)L"This PC's real version");
    for (i = 0; i < vx_osver_count; i++) SendMessageW(ver, CB_ADDSTRING, 0, (LPARAM)vx_osvers[i].label);
    SendMessageW(ver, CB_SETCURSEL, 0, 0);
    add(L"BUTTON", L"&Chromium mode", WS_TABSTOP | BS_AUTOCHECKBOX, COL2 + 250, y + 3, 114, 17, IDC_CHROMIUM, 0);
    add(L"BUTTON", L"&WebView2", WS_TABSTOP | BS_AUTOCHECKBOX, COL2 + 370, y + 3, 86, 17, IDC_WV2, 0);
    y += 28;
    /* Per-app shim override checkboxes (2 compact rows of 4) */
    add(L"STATIC", L"Per-app shims:", 0, MARGIN, y + 2, COL2 - MARGIN - 6, 16, -1, 0);
    add(L"BUTTON", L"HW GPU",       WS_TABSTOP | BS_AUTOCHECKBOX, COL2,       y, 118, 17, IDC_SHIM_GPU, 0);
    add(L"BUTTON", L"No DWrite",    WS_TABSTOP | BS_AUTOCHECKBOX, COL2 + 124, y, 118, 17, IDC_SHIM_NO_DWRITE, 0);
    add(L"BUTTON", L"No FontAlias", WS_TABSTOP | BS_AUTOCHECKBOX, COL2 + 248, y, 128, 17, IDC_SHIM_NO_FONTALIAS, 0);
    add(L"BUTTON", L"No TLS shim",  WS_TABSTOP | BS_AUTOCHECKBOX, COL2 + 382, y, 128, 17, IDC_SHIM_NO_TLS, 0);
    y += 20;
    add(L"BUTTON", L"No DPI shim",  WS_TABSTOP | BS_AUTOCHECKBOX, COL2,       y, 118, 17, IDC_SHIM_NO_DPI, 0);
    add(L"BUTTON", L"No Mitig",     WS_TABSTOP | BS_AUTOCHECKBOX, COL2 + 124, y, 118, 17, IDC_SHIM_NO_MITIG, 0);
    add(L"BUTTON", L"No AF_UNIX",   WS_TABSTOP | BS_AUTOCHECKBOX, COL2 + 248, y, 128, 17, IDC_SHIM_NO_AFUNIX, 0);
    add(L"BUTTON", L"No DXGI wrap", WS_TABSTOP | BS_AUTOCHECKBOX, COL2 + 382, y, 128, 17, IDC_SHIM_NO_DXGI, 0);
    y += 24;
    add(L"STATIC", L"&Start-up args:", 0, MARGIN, y + 4, COL2 - MARGIN - 6, 16, -1, 0);
    add(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, COL2, y, RIGHT - COL2, 22, IDC_ARGS, WS_EX_CLIENTEDGE);
    y += 28;
    add(L"STATIC", L"Save a list:", 0, MARGIN, y, COL2 - MARGIN - 6, 16, -1, 0);
    add(WC_LINK, L"<a id=\"uses\">What this program or folder uses, and what is missing</a>      <a id=\"lacks\">What VistaExt lacks</a>",
        WS_TABSTOP, COL2, y, RIGHT - COL2, 17, IDC_LISTS, 0);
    y += 24;
    g_status_y = y;
    add(L"STATIC", L"", SS_NOPREFIX, MARGIN + 22, y, RIGHT - MARGIN - 22, 36, IDC_STATUS, 0);
    g_bar = add(PROGRESS_CLASSW, L"", PBS_MARQUEE, MARGIN + 22, y + 18, RIGHT - MARGIN - 22, 12, -1, 0);
    ShowWindow(g_bar, SW_HIDE);
    return y + 40;
}

static int build_more(int y)
{
    HWND lp;
    unsigned i;
    int room = ui_room(g_wnd) - (y + 66 + BAR_H), logh = 120;
    if (room < logh) logh = room > 56 ? room : 56;
    add(L"STATIC", L"View log:", 0, MARGIN, y + 4, 62, 16, -1, 0);
    lp = add(WC_COMBOBOXW, L"", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, MARGIN + 66, y, 230, 220, IDC_LOGPICK, 0);
    for (i = 0; i < sizeof(g_logs) / sizeof(g_logs[0]); i++)
        SendMessageW(lp, CB_ADDSTRING, 0, (LPARAM)g_logs[i].label);
    SendMessageW(lp, CB_SETCURSEL, 0, 0);
    button(L"Reload &log", 0, MARGIN + 304, y, 86, IDC_LOGREFRESH, FALSE);
    y += 28;
    g_log = add(L"EDIT", L"", WS_TABSTOP | WS_VSCROLL | WS_HSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | ES_AUTOHSCROLL,
                MARGIN, y, RIGHT - MARGIN, logh, IDC_LOG, WS_EX_CLIENTEDGE);
    SendMessageW(g_log, EM_SETLIMITTEXT, 0, 0);
    y += logh + 8;
    add(WC_LINK, L"<a id=\"check\">Check again</a>      <a id=\"updates\">Missing updates</a>      <a id=\"reports\">Error reports</a>"
                 L"      <a id=\"log\">Open in Notepad</a>      <a id=\"diag\">Save diagnostics</a>",
        WS_TABSTOP, MARGIN, y, RIGHT - MARGIN, 17, IDC_LINKS, 0);
    return y + 24;
}

static const struct { int id, x, w; } g_bottom[] = {
    { IDC_MORE, MARGIN, 146 },
    { IDC_UPDATES, MARGIN + 152, 130 },
    { IDC_APPLY, RIGHT - 340, 80 },
    { IDC_RUN,   RIGHT - 253, 80 },
    { IDC_UNDO,  RIGHT - 166, 80 },
    { IDC_CLOSE, RIGHT - 79,  79 },
};

static void place_buttons(void)
{
    unsigned i;
    int y = (g_more ? g_tall : g_short) + (BAR_H - BTN_H) / 2 + 1;
    for (i = 0; i < sizeof(g_bottom) / sizeof(g_bottom[0]); i++)
        ui_move(item(g_bottom[i].id), g_bottom[i].x, y, g_bottom[i].w, BTN_H);
}

static void show_more(BOOL on)
{
    int i;
    RECT a, w;
    g_more = on;
    SetWindowTextW(item(IDC_MORE), on ? L"Hide &logs" : L"Logs && &diagnostics");
    place_buttons();
    GetWindowRect(g_wnd, &w);
    ui_work_area(&a);
    ui_fit_and_center(g_wnd, WIN_W, (on ? g_tall : g_short) + BAR_H);
    if (IsWindowVisible(g_wnd)) {
        RECT n;
        GetWindowRect(g_wnd, &n);
        if (w.top + (n.bottom - n.top) > a.bottom) w.top = a.bottom - (n.bottom - n.top);
        if (w.top < a.top) w.top = a.top;
        SetWindowPos(g_wnd, NULL, w.left, w.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    for (i = 0; i < g_nextra; i++) ShowWindow(g_extra[i], on ? SW_SHOW : SW_HIDE);
    InvalidateRect(g_wnd, NULL, TRUE);
}

static void build_ui(void)
{
    int y = build_switch(14);
    y = build_list(y);
    g_short = build_program(y);
    g_building_extra = TRUE;
    g_tall = build_more(g_short);
    g_building_extra = FALSE;
    button(L"Logs && &diagnostics", 0, 0, 0, 0, IDC_MORE, FALSE);
    button(L"Check for &updates", 0, 0, 0, 0, IDC_UPDATES, FALSE);
    button(L"&Apply", BS_DEFPUSHBUTTON, 0, 0, 0, IDC_APPLY, TRUE);
    button(L"&Run", 0, 0, 0, 0, IDC_RUN, FALSE);
    button(L"U&ndo", 0, 0, 0, 0, IDC_UNDO, TRUE);
    button(L"Close", 0, 0, 0, 0, IDC_CLOSE, FALSE);
    place_buttons();
    show_onoff();
    refresh_list();
}

static void paint(HDC dc)
{
    RECT r;
    ui_paint_panels(g_wnd, dc, &g_look, ui_px(g_more ? g_tall : g_short));
    ui_draw_icon(dc, is_on() ? 1 : 2, MARGIN, 14, 32);
    if (g_sticon) DrawIconEx(dc, ui_px(MARGIN), ui_px(g_status_y), g_sticon, 0, 0, 0, NULL, DI_NORMAL);
    SetRect(&r, ui_px(g_rule1_x), ui_px(g_rule1_y), ui_px(RIGHT), ui_px(g_rule1_y) + 1);
    FillRect(dc, &r, GetSysColorBrush(COLOR_3DLIGHT));
    SetRect(&r, ui_px(g_rule2_x), ui_px(g_rule2_y), ui_px(RIGHT), ui_px(g_rule2_y) + 1);
    FillRect(dc, &r, GetSysColorBrush(COLOR_3DLIGHT));
}

static BOOL select_from_list(void)
{
    int row = (int)SendMessageW(g_list, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_SELECTED);
    WCHAR p[MAX_PATH];
    LVITEMW it;
    if (row < 0) return FALSE;
    vx_memset(&it, 0, sizeof(it));
    it.iSubItem = 1;
    it.pszText = p;
    it.cchTextMax = MAX_PATH;
    p[0] = 0;
    SendMessageW(g_list, LVM_GETITEMTEXTW, row, (LPARAM)&it);
    if (!p[0]) return FALSE;
    SetWindowTextW(item(IDC_PATH), p);
    if (take_path_ex(TRUE)) {
        load_settings();
        status(ST_PLAIN, L"Loaded settings for selection. Change profile or shims and click Apply.");
    }
    return TRUE;
}

static LRESULT on_notify(const NMHDR *n)
{
    if (n->code == NM_CUSTOMDRAW && n->idFrom == IDC_MORE)
        return ui_draw_expando((NMCUSTOMDRAW *)n, &g_look, g_more, GetSysColorBrush(COLOR_BTNFACE));
    if (n->idFrom == IDC_LIST && n->code == LVN_ITEMCHANGED) {
        const NMLISTVIEW *lv = (const NMLISTVIEW *)n;
        if ((lv->uNewState & LVIS_SELECTED) && !(lv->uOldState & LVIS_SELECTED) && !g_busy)
            select_from_list();
    }
    if (n->idFrom == IDC_LIST && n->code == LVN_COLUMNCLICK) {
        int col = ((const NMLISTVIEW *)n)->iSubItem;
        g_sort_desc = col == g_sort_col ? !g_sort_desc : FALSE;
        g_sort_col = col;
        sort_list();
    }
    if ((n->code == NM_CLICK || n->code == NM_RETURN) && (n->idFrom == IDC_LINKS || n->idFrom == IDC_LISTS) && !g_busy)
        link_clicked(((const NMLINK *)n)->item.szID);
    return 0;
}

static LRESULT on_command(int id, int code)
{
    if (g_loading) return 0;
    switch (id) {
    case IDC_BROWSE: case IDC_LIST_ADDAPP: browse(FALSE); break;
    case IDC_FOLDER: case IDC_LIST_ADDDIR: browse(TRUE); break;
    case IDC_LIST_REFRESH: refresh_list(); status(ST_PLAIN, L"Refreshed registered apps list."); break;
    case IDC_LIST_REMOVE:
        if (!select_from_list()) {
            status(ST_WARN, L"Select an app or folder from the list first.");
            break;
        }
        /* fall through to undo/remove confirmation */
    case IDC_UNDO:
        if (!g_busy && take_path_ex(TRUE) &&
            ui_ask(g_wnd, NULL, L"Remove VistaExt settings for this entry?",
                   L"The program runs without VistaExt again and VistaExt leaves it alone from now on.", L"&Remove"))
            start_job(OP_UNDO);
        break;
    case IDOK: case IDC_APPLY: start_job(OP_APPLY); break;
    case IDC_RUN: run_program(); break;
    case IDC_ONOFF: run_switch(); break;
    case IDC_AUTO:
        if (code == BN_CLICKED) {
            BOOL on = IsDlgButtonChecked(g_wnd, IDC_AUTO) == BST_CHECKED;
            run_global_change(CHG_AUTO, on ? L"AUTO 1" : L"AUTO 0", on ? L"/auto 1" : L"/auto 0",
                              L"Updating auto-registration setting...");
        }
        break;
    case IDC_GLOBAL_GPU:
        if (code == BN_CLICKED) {
            BOOL on = IsDlgButtonChecked(g_wnd, IDC_GLOBAL_GPU) == BST_CHECKED;
            run_global_change(CHG_GPU, on ? L"GPU 1" : L"GPU 0", on ? L"/gpu 1" : L"/gpu 0",
                              L"Updating Chromium GPU setting...");
        }
        break;
    case IDC_GLOBAL_VER:
        /* Applied when the choice is made, not at each step on the way there: the arrow keys and the wheel move
         * through the closed list too, and every version they pass would be set for the whole PC. */
        if (code == CBN_SELCHANGE) SetTimer(g_wnd, TIMER_VER, 1200, ver_settled);
        else if (code == CBN_CLOSEUP || code == CBN_KILLFOCUS) SetTimer(g_wnd, TIMER_VER, 10, ver_settled);   /* (CBN_SELCHANGE may come after it) */
        break;
    case IDC_VER_SETTLED:
        if (SendMessageW(item(IDC_GLOBAL_VER), CB_GETCURSEL, 0, 0) != g_ver_set && !g_busy) {
            int sel = (int)SendMessageW(item(IDC_GLOBAL_VER), CB_GETCURSEL, 0, 0);
            const WCHAR *tok = (sel >= 1 && sel <= vx_osver_count) ? vx_osvers[sel - 1].token
                             : (sel > vx_osver_count && g_custom_global_ver[0]) ? g_custom_global_ver
                             : L"REAL";
            WCHAR pc[64], ca[64];
            g_ver_set = sel;
            vx_wcscpyn(pc, L"SETVER ", 64); vx_wcscatn(pc, tok, 64);
            vx_wcscpyn(ca, L"/setver ", 64); vx_wcscatn(ca, tok, 64);
            run_global_change(CHG_VER, pc, ca, L"Updating default Windows version...");
        }
        break;
    case IDC_RESET:
        if (!g_busy && ui_ask(g_wnd, TD_WARNING_ICON, L"Reset all VistaExt settings to defaults?",
                              L"This resets the global Windows version to Windows 10, turns auto-registration on, "
                              L"resets Chromium GPU to software fallback, and removes all per-app custom profiles and shims.",
                              L"&Reset to defaults")) {
            run_global_change(CHG_RESET, L"RESET", L"/reset", L"Resetting VistaExt to defaults...");
        }
        break;
    case IDC_LOGPICK:
        if (code == CBN_SELCHANGE) load_selected_log();
        break;
    case IDC_LOGREFRESH:
        load_selected_log();
        break;
    case IDC_MORE: show_more(!g_more); break;
    case IDC_UPDATES: check_updates(); break;
    case IDC_STORE: if (!g_busy) { store_window(g_wnd, NULL); refresh_list(); } break;
    case IDC_CLOSE: case IDCANCEL: SendMessageW(g_wnd, WM_CLOSE, 0, 0); break;
    }
    return 0;
}

static LRESULT CALLBACK wndproc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_COMMAND: return on_command(LOWORD(wp), HIWORD(wp));
    case WM_NOTIFY: return on_notify((const NMHDR *)lp);
    case WM_ERASEBKGND: paint((HDC)wp); return 1;
    case WM_CTLCOLORSTATIC:
        if ((HWND)lp == item(IDC_ONTITLE) || (HWND)lp == item(IDC_HEADING) || (HWND)lp == item(IDC_LISTHEAD))
            SetTextColor((HDC)wp, g_look.headcol);
        else SetTextColor((HDC)wp, GetSysColor(COLOR_WINDOWTEXT));
        SetBkColor((HDC)wp, GetSysColor(COLOR_WINDOW));
        return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
    case WM_CTLCOLORBTN: {
        int id = GetDlgCtrlID((HWND)lp);
        BOOL bar = (id == IDC_MORE || id == IDC_UPDATES || id == IDC_APPLY || id == IDC_RUN || id == IDC_UNDO || id == IDC_CLOSE);
        return (LRESULT)GetSysColorBrush(bar ? COLOR_BTNFACE : COLOR_WINDOW);
    }
    case WM_THEMECHANGED: case WM_SYSCOLORCHANGE:
        ui_look_load(h, &g_look);
        SendMessageW(item(IDC_ONTITLE), WM_SETFONT, (WPARAM)g_look.head, TRUE);
        InvalidateRect(h, NULL, TRUE);
        break;
    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE) {
            HWND f = GetFocus();
            if (f && IsChild(h, f)) g_focus = f;
        } else if (!g_busy) {
            show_onoff();
        }
        break;
    case WM_SETFOCUS:
        if (g_focus && IsWindowEnabled(g_focus) && IsWindowVisible(g_focus)) SetFocus(g_focus);
        else SetFocus(GetNextDlgTabItem(h, NULL, FALSE));
        return 0;
    case WM_DROPFILES: dropped((HDROP)wp); return 0;
    case WM_COPYDATA: return job_message((const COPYDATASTRUCT *)lp, log_line, NULL);
    case WM_VX_DONE: job_done((job *)lp); return 0;
    case WM_VX_SWITCHED: switched((int)wp, (int)lp); return 0;
    case WM_VX_UPDATES: updates_done((upd_result *)lp); return 0;
    case WM_CLOSE:
        if (g_busy) { MessageBeep(MB_ICONWARNING); return 0; }
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        if (g_sticon) { DestroyIcon(g_sticon); g_sticon = NULL; }
        ui_look_free(&g_look);
        if (g_look.font) { DeleteObject(g_look.font); g_look.font = NULL; }
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static void first_status(void)
{
    static WCHAR list[PREREQ_CCH];
    WCHAR m[160];
    int n = is_on() ? prereq_missing(list, PREREQ_CCH) : 0;
    if (n) {
        wsprintfW(m, n == 1 ? L"This PC lacks an update that many programs need. Click Logs & diagnostics -> Missing updates."
                            : L"This PC lacks %d updates that many programs need. Click Logs & diagnostics -> Missing updates.", n);
        status(ST_INFO, m);
    } else status(ST_PLAIN, L"Select a registered app above to edit its profile/shims, or click Add App / Add Folder.");
}

int center_window(const WCHAR *path, int open, int show)
{
    INITCOMMONCONTROLSEX icc = {
        sizeof(icc), ICC_STANDARD_CLASSES | ICC_PROGRESS_CLASS | ICC_LINK_CLASS | ICC_LISTVIEW_CLASSES
    };
    HINSTANCE inst = GetModuleHandleW(NULL);
    WNDCLASSEXW wc;
    InitCommonControlsEx(&icc);
    g_admin = vx_is_elevated();
    vx_memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = wndproc;
    wc.hInstance = inst;
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.hIconSm = LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                            GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED);
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.lpszClassName = L"VistaExtCenter";
    RegisterClassExW(&wc);
    g_wnd = CreateWindowExW(WS_EX_CONTROLPARENT | WS_EX_ACCEPTFILES, wc.lpszClassName, L"VistaExt",
                            WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN,
                            0, 0, 0, 0, NULL, NULL, inst, NULL);
    if (!g_wnd) return 1;
    if (g_admin) let_drops_in(g_wnd);
    ui_look_load(g_wnd, &g_look);
    build_ui();
    ui_fit_and_center(g_wnd, WIN_W, g_short + BAR_H);
    ensure_tray();
    first_status();
    g_focus = g_list;
    ui_cues(g_wnd);
    ShowWindow(g_wnd, show);
    UpdateWindow(g_wnd);
    if (open == OPEN_STORE) { store_window(g_wnd, path); refresh_list(); }
    else if (path && path[0] && open == OPEN_USES) { use_path_ex(path, FALSE); start_list(OP_USES); }
    else if (path && path[0]) use_path(path);
    ui_run(g_wnd);
    return 0;
}
