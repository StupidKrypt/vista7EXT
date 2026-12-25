/* explorer.c - VistaExt in Explorer: its right-click entries, double-clicking an .msi,
 * and "Open with VistaExt". */
#include "patch_int.h"
#include <shlobj.h>

/* ---- Explorer entries and .msi double-click --------------------------------
 * One entry in a right-click menu, never more:
 *   a program     "Open with VistaExt" ("VistaExt settings..." only with Shift
 *                 held: Windows' "Extended" entries)
 *   a shortcut    the same one, and nothing is registered for it: Windows adds
 *                 a program's own entries to the menu of its shortcuts (Microsoft
 *                 Learn, IContextMenu::QueryContextMenu, CMF_VERBSONLY). Up to
 *                 1.3.1 there was one for shortcuts too, so it was there twice.
 *   a folder      "VistaExt settings..."
 *   (Properties  a page "VistaExt" for programs and their shortcuts: src/vxprop)
 *   an .msi file  nothing: its own "Install" (and a double-click) goes through
 *                 msifix; a package that needs no change is installed as it is.
 *   an .msix or .appx file (and bundles)  opened with msifix, which installs what Windows 10
 *                 would; Windows before 10 does not know these files. One that another
 *                 program opens already stays with that.
 * The .msi command found before is kept (MsiOpenCommand) and put back when the
 * entries are removed. Used by vxcenter (/register, /unregister) and by the
 * on/off switch (vxauto). */
#define MSI_OPEN L"SOFTWARE\\Classes\\Msi.Package\\shell\\Open\\command"

static BOOL contains_i(const WCHAR *h, const WCHAR *n)
{
    SIZE_T ln = vx_wcslen(n);
    for (; *h; h++) if (!vx_wcsnicmp(h, n, ln)) return TRUE;
    return FALSE;
}

/* (Windows' own .msi command is "%SystemRoot%\System32\msiexec.exe" ..., which
 * only a REG_EXPAND_SZ value expands) */
static void set_sz(const WCHAR *sub, const WCHAR *name, const WCHAR *val)
{
    HKEY k;
    DWORD type = contains_i(val, L"%SystemRoot%") || contains_i(val, L"%windir%") ? REG_EXPAND_SZ : REG_SZ;
    if (!RegCreateKeyExW(HKEY_LOCAL_MACHINE, sub, 0, NULL, 0, KEY_SET_VALUE | VX_REG_VIEW, NULL, &k, NULL)) {
        RegSetValueExW(k, name, 0, type, (const BYTE *)val, (DWORD)((vx_wcslen(val) + 1) * sizeof(WCHAR)));
        RegCloseKey(k);
    }
}

static BOOL get_sz(const WCHAR *sub, const WCHAR *name, WCHAR *out, DWORD cch)
{
    HKEY k;
    DWORD cb = (cch - 1) * sizeof(WCHAR), type;
    LONG r;
    out[0] = 0;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, sub, 0, KEY_QUERY_VALUE | VX_REG_VIEW, &k)) return FALSE;
    r = RegQueryValueExW(k, name, NULL, &type, (BYTE *)out, &cb);
    RegCloseKey(k);
    if (r || (type != REG_SZ && type != REG_EXPAND_SZ)) { out[0] = 0; return FALSE; }
    out[cb / sizeof(WCHAR)] = 0;
    return TRUE;
}

/* One entry: the text, and <exe in dir> <args> as its command. With an icon
 * it is the main one, shown without Shift. */
static void add_entry(const WCHAR *key, const WCHAR *text, const WCHAR *dir, const WCHAR *exe, const WCHAR *args, BOOL icon,
                      BOOL only_with_shift)
{
    WCHAR sub[200], v[MAX_PATH * 2];
    set_sz(key, NULL, text);
    if (icon) { wsprintfW(v, L"\"%s%s\",0", dir, exe); set_sz(key, L"Icon", v); }
    if (only_with_shift) set_sz(key, L"Extended", L"");
    wsprintfW(sub, L"%s\\command", key);
    wsprintfW(v, L"\"%s%s\" %s", dir, exe, args);
    set_sz(sub, NULL, v);
}

/* VistaExt's page in a program's Properties (src/vxprop): a property sheet handler
 * for programs and shortcuts (Microsoft Learn, "How to Register and Implement a
 * Property Sheet Handler for a File Type"), and on the list of approved ones, which
 * Windows checks where a policy asks it to. 64-bit Windows: Explorer is 64-bit,
 * and the page is there (not in 32-bit programs' "Open" boxes). */
#define PROP_CLSID L"{F8A888D0-2EAB-4191-83F4-40D4C8D4C1DE}"
#define APPROVED L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Shell Extensions\\Approved"

static void property_page(BOOL on, const WCHAR *dir)
{
    static const WCHAR *const handlers[] = {
        L"SOFTWARE\\Classes\\exefile\\shellex\\PropertySheetHandlers\\VistaExt",
        L"SOFTWARE\\Classes\\lnkfile\\shellex\\PropertySheetHandlers\\VistaExt",
    };
    WCHAR dll[MAX_PATH];
    HKEY k;
    unsigned i, n;
    RegDeleteKeyW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Classes\\CLSID\\" PROP_CLSID L"\\InprocServer32");
    RegDeleteKeyW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Classes\\CLSID\\" PROP_CLSID);
    for (i = 0; i < sizeof(handlers) / sizeof(handlers[0]); i++) RegDeleteKeyW(HKEY_LOCAL_MACHINE, handlers[i]);
    if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, APPROVED, 0, KEY_SET_VALUE | VX_REG_VIEW, &k)) {
        RegDeleteValueW(k, PROP_CLSID);
        RegCloseKey(k);
    }
    if (on) {
        /* (installed with the other DLLs, into the system folder: of this
         * program's bits, which are Windows' own) */
        n = GetSystemDirectoryW(dll, MAX_PATH - 12);
        vx_wcscpyn(dll + n, L"\\vxprop.dll", 12);
        if (n && n < MAX_PATH - 12 && GetFileAttributesW(dll) != INVALID_FILE_ATTRIBUTES) {
            set_sz(L"SOFTWARE\\Classes\\CLSID\\" PROP_CLSID, NULL, L"VistaExt");
            set_sz(L"SOFTWARE\\Classes\\CLSID\\" PROP_CLSID, L"Tools", dir);      /* (the page starts vxcenter from there) */
            set_sz(L"SOFTWARE\\Classes\\CLSID\\" PROP_CLSID L"\\InprocServer32", NULL, dll);
            set_sz(L"SOFTWARE\\Classes\\CLSID\\" PROP_CLSID L"\\InprocServer32", L"ThreadingModel", L"Apartment");
            for (i = 0; i < sizeof(handlers) / sizeof(handlers[0]); i++) set_sz(handlers[i], NULL, PROP_CLSID);
            set_sz(APPROVED, PROP_CLSID, L"VistaExt");
        }
    }
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, NULL, NULL);   /* (Microsoft Learn, "Registering Shell Extension Handlers") */
}

#define CLASSES L"SOFTWARE\\Classes\\"
#define PACKAGE L"VistaExt.Package"

/* Windows 10's packages (src/msifix/msix.c) */
static void package_files(BOOL on, const WCHAR *dir)
{
    static const WCHAR *const types[] = { CLASSES L".msix", CLASSES L".msixbundle", CLASSES L".appx", CLASSES L".appxbundle" };
    static const WCHAR *const keys[] = { CLASSES PACKAGE L"\\shell\\open\\command", CLASSES PACKAGE L"\\shell\\open", CLASSES PACKAGE L"\\shell",
                                         CLASSES PACKAGE L"\\DefaultIcon", CLASSES PACKAGE };
    WCHAR v[MAX_PATH * 2];
    HKEY k;
    unsigned i;
    for (i = 0; i < sizeof(keys) / sizeof(keys[0]) && !on; i++) RegDeleteKeyW(HKEY_LOCAL_MACHINE, keys[i]);
    if (on) {
        set_sz(keys[4], NULL, L"Program package");
        wsprintfW(v, L"\"%smsifix.exe\",0", dir);
        set_sz(keys[3], NULL, v);
        wsprintfW(v, L"\"%smsifix.exe\" /package \"%%1\"", dir);
        set_sz(keys[0], NULL, v);
    }
    for (i = 0; i < sizeof(types) / sizeof(types[0]); i++) {
        BOOL theirs = get_sz(types[i], NULL, v, MAX_PATH) && v[0] && vx_wcsicmp(v, PACKAGE);
        if (theirs) continue;
        if (on) set_sz(types[i], NULL, PACKAGE);
        else if (v[0] && !RegOpenKeyExW(HKEY_LOCAL_MACHINE, types[i], 0, KEY_SET_VALUE | VX_REG_VIEW, &k)) {
            RegDeleteValueW(k, NULL);
            RegCloseKey(k);
        }
    }
}

void vxp_shell_entries(BOOL on, const WCHAR *dir)
{
    static const WCHAR *const keys[] = {
        CLASSES L"exefile\\shell\\VistaExtRun",
        CLASSES L"exefile\\shell\\VistaExt",
        CLASSES L"Directory\\shell\\VistaExt",
        CLASSES L"Directory\\shell\\VistaExtUses",
        CLASSES L"exefile\\shell\\VistaExtUses",
        CLASSES L"lnkfile\\shell\\VistaExtRun",            /* up to 1.3.1 */
        CLASSES L"Msi.Package\\shell\\VistaExtInstall",    /* up to 1.3.1 */
    };
    WCHAR cmd[MAX_PATH * 2], sub[200], prev[MAX_PATH * 2];
    unsigned i;
    /* always from the start: nothing of an earlier version's entries stays */
    for (i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
        wsprintfW(sub, L"%s\\command", keys[i]);
        RegDeleteKeyW(HKEY_LOCAL_MACHINE, sub);
        RegDeleteKeyW(HKEY_LOCAL_MACHINE, keys[i]);
    }
    if (on) {
        /* vxtray: not as administrator, so there is no question to answer; the
         * service does the work (a program's own arguments: a shortcut's) */
        add_entry(keys[0], L"Open with VistaExt", dir, L"vxtray.exe", L"/run \"%1\" %*", TRUE, FALSE);
        add_entry(keys[1], L"VistaExt settings...", dir, L"vxcenter.exe", L"\"%1\"", FALSE, TRUE);
        add_entry(keys[2], L"VistaExt settings...", dir, L"vxcenter.exe", L"\"%1\"", FALSE, FALSE);
        add_entry(keys[3], L"What does it use? (VistaExt)", dir, L"vxcenter.exe", L"/uses \"%1\"", FALSE, FALSE);
        add_entry(keys[4], L"What does it use? (VistaExt)", dir, L"vxcenter.exe", L"/uses \"%1\"", FALSE, TRUE);
        if (get_sz(MSI_OPEN, NULL, prev, MAX_PATH * 2) && !contains_i(prev, L"msifix.exe"))
            set_sz(VX_REG_ROOT, L"MsiOpenCommand", prev);
        wsprintfW(cmd, L"\"%smsifix.exe\" /install \"%%1\" /with %%*", dir);     /* (msiexec's own: /i "%1" %*) */
        set_sz(MSI_OPEN, NULL, cmd);
    } else if (get_sz(VX_REG_ROOT, L"MsiOpenCommand", prev, MAX_PATH * 2) && prev[0] &&
               get_sz(MSI_OPEN, NULL, cmd, MAX_PATH * 2) && contains_i(cmd, L"msifix.exe"))
        set_sz(MSI_OPEN, NULL, prev);                   /* .msi double-click: its own command again */
    package_files(on, dir);
    property_page(on, dir);
}

/* ---- "Open with VistaExt" ---------------------------------------------------- */
/* a 64-bit program on 32-bit Windows: nothing can make it run */
/* the processor a program is made for (its header's Machine), 0: not a program */
static WORD pe_machine(const WCHAR *path)
{
    HANDLE h;
    DWORD got, pe;
    BYTE b[4];
    WORD machine = 0;
    h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    if (SetFilePointer(h, 0x3C, NULL, FILE_BEGIN) == 0x3C && ReadFile(h, &pe, 4, &got, NULL) && got == 4 && pe < 0x10000000 &&
        SetFilePointer(h, (LONG)pe, NULL, FILE_BEGIN) == pe && ReadFile(h, b, 4, &got, NULL) && got == 4 &&
        b[0] == 'P' && b[1] == 'E' && !b[2] && !b[3])
        if (!ReadFile(h, &machine, 2, &got, NULL) || got != 2) machine = 0;
    CloseHandle(h);
    return machine;
}

BOOL vxp_wrong_bits(const WCHAR *path)
{
    WORD machine = pe_machine(path);
    if (machine == 0xAA64 /* ARM64 */ || machine == 0x01C4 /* ARMNT */ || machine == 0xA641 /* ARM64EC */)
        return TRUE;
    if (sizeof(void *) == 8) return FALSE;                  /* (VistaExt's tools are 32-bit only on 32-bit Windows) */
    return machine == 0x8664 /* x64 */;
}

/* made for ARM: no Windows VistaExt runs on can start it (Brave's updater
 * brings ARM64 helpers along, which were set up for nothing) */
BOOL vxp_for_arm(const WCHAR *path)
{
    WORD machine = pe_machine(path);
    return machine == 0xAA64 || machine == 0x01C4 /* ARMNT */ || machine == 0xA641 /* ARM64EC */;
}

int vxp_open_with(const WCHAR *exe, BOOL setup)
{
    WCHAR layer[600];
    vxp_stats st = { 0 };
    DWORD flags, a = GetFileAttributesW(exe);
    vx_layer l;
    BOOL saved;
    int r;
    if (a == INVALID_FILE_ATTRIBUTES || (a & FILE_ATTRIBUTE_DIRECTORY) || !ends_with(exe, L".exe")) return VXP_OPEN_NOT_PROGRAM;
    if (vxp_wrong_bits(exe)) return VXP_OPEN_64BIT;
    if (!vxp_enabled()) return VXP_OPEN_OFF;
    if (vxp_off_limits(exe)) return VXP_OPEN_WINDOWS;
    if (vxp_windows_name(file_part(exe))) return VXP_OPEN_SAME_NAME;
    /* its own setting, or its folder's; "undone" does not count any more: the
     * user has just asked for VistaExt */
    if ((saved = vx_lookup_layer(exe, layer, 600))) {
        vx_parse_layer(layer, &l);
        saved = !l.off;
    }
    if (!saved) vxp_recommend(exe, layer, 600);
    flags = vxp_flags_for_layer(layer) | VXP_USER | VXP_QUIET | VXP_REGALL;
    /* a setup that refuses this Windows: the helpers it starts are told the
     * version too */
    if (setup) flags |= VXP_SETUP;
    vxp_work_begin(INFINITE);
    r = vxp_process_file(exe, flags, NULL, NULL, &st);
    if (r >= 0 && !saved) {
        HANDLE imp = vxp_unimpersonate();           /* the service: the setting is everybody's */
        r = vx_set_layer(exe, layer) ? -1 : r;
        if (r >= 0) vx_forget_user_layers(exe);
        vxp_reimpersonate(imp);
    }
    vxp_work_end();
    return r < 0 ? VXP_OPEN_FAILED : VXP_OPEN_READY;
}
