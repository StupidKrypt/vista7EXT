/* listsorttest <vxcenter.exe>
 * The list "Registered apps & folders" in VistaExt's window (src/vxcenter/window.c)
 * is sorted by name when the window opens, and a click on a column's header
 * sorts it by that column; a second click on the same header reverses it.
 *
 * Writes four entries into HKLM\SOFTWARE\VistaExt (Memory, Layers, Meta),
 * starts the window hidden, reads the list from the other process, clicks the
 * headers (posted mouse messages), and removes the entries again. Run it in a
 * test prefix of its own (tests/listsort/run.sh): it changes HKLM. */
#include "../../src/common/vx.h"
#include "../../src/common/console.h"
#include <commctrl.h>

#define ROWS 4
static const WCHAR *const k_mem[] = { L"C:\\b\\alpha.exe", L"C:\\a\\Charlie.exe", L"C:\\c\\bravo.exe" };
static const WCHAR *const k_meta[][2] = {               /* path, "Name|added|source|kind" */
    { L"C:\\b\\alpha.exe",   L"alpha|2026-03-01 10:00:00|auto|app" },
    { L"C:\\a\\Charlie.exe", L"Charlie|2025-12-31 23:59:00|auto|app" },
};
static const WCHAR k_dir[] = L"C:\\d\\Folder\\";        /* a folder, Layers only: name "Folder" */

static void reg_set(const WCHAR *key, const WCHAR *name, const WCHAR *val)
{
    HKEY k;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, key, 0, NULL, 0, KEY_SET_VALUE | VX_REG_VIEW, NULL, &k, NULL)) return;
    if (val) RegSetValueExW(k, name, 0, REG_SZ, (const BYTE *)val, (DWORD)((vx_wcslen(val) + 1) * sizeof(WCHAR)));
    else RegDeleteValueW(k, name);
    RegCloseKey(k);
}

static WCHAR g_own[MAX_PATH];                           /* VistaExt's own vxupd.exe, registered for Vista's TLS: never in the list */

static void entries(BOOL add)
{
    unsigned i;
    if (g_own[0]) reg_set(VX_REG_ROOT L"\\Memory", g_own, add ? L"open" : NULL);
    for (i = 0; i < 3; i++) reg_set(VX_REG_ROOT L"\\Memory", k_mem[i], add ? L"auto" : NULL);
    for (i = 0; i < 2; i++) reg_set(VX_REG_ROOT L"\\Meta", k_meta[i][0], add ? k_meta[i][1] : NULL);
    reg_set(VX_REG_LAYERS, k_dir, add ? L"WIN7" : NULL);
}

static HWND g_lv;
static BOOL CALLBACK find_list(HWND h, LPARAM lp)
{
    WCHAR cls[64];
    (void)lp;
    GetClassNameW(h, cls, 64);
    if (!vx_wcsicmp(cls, WC_LISTVIEWW)) { g_lv = h; return FALSE; }
    return TRUE;
}

/* one column of the list, read from the other process: out[row] */
static int read_col(HANDLE proc, int col, WCHAR out[ROWS][MAX_PATH])
{
    struct { LVITEMW it; WCHAR text[MAX_PATH]; } loc, *rem;
    int n = (int)SendMessageW(g_lv, LVM_GETITEMCOUNT, 0, 0), r;
    SIZE_T got;
    if (n != ROWS) return n;
    rem = VirtualAllocEx(proc, NULL, sizeof(loc), MEM_COMMIT, PAGE_READWRITE);
    if (!rem) return -1;
    for (r = 0; r < n; r++) {
        vx_memset(&loc, 0, sizeof(loc));
        loc.it.iSubItem = col;
        loc.it.pszText = rem->text;
        loc.it.cchTextMax = MAX_PATH;
        WriteProcessMemory(proc, rem, &loc, sizeof(loc), &got);
        SendMessageW(g_lv, LVM_GETITEMTEXTW, r, (LPARAM)rem);
        ReadProcessMemory(proc, rem, &loc, sizeof(loc), &got);
        loc.text[MAX_PATH - 1] = 0;
        vx_wcscpyn(out[r], loc.text, MAX_PATH);
    }
    VirtualFreeEx(proc, rem, 0, MEM_RELEASE);
    return n;
}

/* a click on the header of column col */
static void click_header(HANDLE proc, int col)
{
    HWND hd = (HWND)SendMessageW(g_lv, LVM_GETHEADER, 0, 0);
    RECT loc, *rem = VirtualAllocEx(proc, NULL, sizeof(RECT), MEM_COMMIT, PAGE_READWRITE);
    SIZE_T got;
    LPARAM at;
    if (!rem) return;
    SendMessageW(hd, HDM_GETITEMRECT, col, (LPARAM)rem);
    ReadProcessMemory(proc, rem, &loc, sizeof(loc), &got);
    VirtualFreeEx(proc, rem, 0, MEM_RELEASE);
    at = MAKELPARAM((loc.left + loc.right) / 2, (loc.top + loc.bottom) / 2);
    SendMessageW(hd, WM_LBUTTONDOWN, MK_LBUTTON, at);
    SendMessageW(hd, WM_LBUTTONUP, 0, at);
    Sleep(300);
}

static int g_fail;
/* the list's column col must be exactly want[0..ROWS-1] */
static void expect(HANDLE proc, const WCHAR *what, int col, const WCHAR *const want[ROWS])
{
    WCHAR got[ROWS][MAX_PATH];
    int n = read_col(proc, col, got), r;
    BOOL ok = n == ROWS;
    for (r = 0; ok && r < ROWS; r++) if (vx_wcsicmp(got[r], want[r])) ok = FALSE;
    con_print(L"%s: %s\r\n", ok ? L"PASS" : L"FAIL", what);
    if (!ok) {
        g_fail++;
        if (n != ROWS) con_print(L"   the list has %d rows, wanted %d\r\n", n, ROWS);
        else for (r = 0; r < ROWS; r++) con_print(L"   row %d: \"%s\", wanted \"%s\"\r\n", r, got[r], want[r]);
    }
}

/* vxctl list shows the same local time, with seconds */
static void vxctl_list_check(const WCHAR *vxctl)
{
    static char out[65536];
    WCHAR cmd[600];
    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    HANDLE rd, wr;
    DWORD got, all = 0;
    BOOL ok = FALSE;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    vx_memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = si.hStdError = wr;
    wsprintfW(cmd, L"\"%s\" list", vxctl);
    if (CreateProcessW(NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        CloseHandle(wr);
        while (all < sizeof(out) - 1 && ReadFile(rd, out + all, sizeof(out) - 1 - all, &got, NULL) && got) all += got;
        out[all] = 0;
        WaitForSingleObject(pi.hProcess, 10000);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    } else CloseHandle(wr);
    CloseHandle(rd);
    {
        const char *want = "2026-03-01 05:00:00", *p;
        for (p = out; *p && !ok; p++) {
            const char *a = p, *b = want;
            while (*b && *a == *b) a++, b++;
            if (!*b) ok = TRUE;
        }
    }
    con_print(L"%s: vxctl list shows Added in local time\r\n", ok ? L"PASS" : L"FAIL");
    if (!ok) { g_fail++; con_print(L"   its output (%u bytes) has no \"2026-03-01 05:00:00\"\r\n", (unsigned)all); }
}

int wmain(int argc, WCHAR **argv)
{
    static const WCHAR *const by_name[ROWS]    = { L"alpha", L"bravo.exe", L"Charlie", L"Folder" };
    static const WCHAR *const by_name_rev[ROWS] = { L"Folder", L"Charlie", L"bravo.exe", L"alpha" };
    static const WCHAR *const by_path[ROWS]    = { L"Charlie", L"alpha", L"bravo.exe", L"Folder" };
    /* oldest first; entries without a date ("-") last */
    static const WCHAR *const by_added[ROWS]   = { L"Charlie", L"alpha", L"bravo.exe", L"Folder" };
    WCHAR cmd[600];
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    HWND w = NULL;
    DWORD pid;
    int i;
    if (argc < 2) return 2;
    vx_wcscpyn(g_own, argv[1], MAX_PATH);
    for (i = (int)vx_wcslen(g_own); i && g_own[i - 1] != '\\'; ) g_own[--i] = 0;
    vx_wcscatn(g_own, L"vxupd.exe", MAX_PATH);
    entries(TRUE);
    vx_memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    wsprintfW(cmd, L"\"%s\"", argv[1]);
    if (!CreateProcessW(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) { con_print(L"FAIL: vxcenter does not start\r\n"); entries(FALSE); return 1; }
    WaitForInputIdle(pi.hProcess, 10000);
    for (i = 0; i < 100; i++) {
        while ((w = FindWindowExW(NULL, w, L"VistaExtCenter", NULL)))
            if (GetWindowThreadProcessId(w, &pid) && pid == pi.dwProcessId) break;
        if (w) break;
        Sleep(100);
    }
    if (w) EnumChildWindows(w, find_list, 0);
    if (!g_lv) { con_print(L"FAIL: the window or its list was not found\r\n"); g_fail++; goto done; }
    Sleep(500);

    expect(pi.hProcess, L"sorted by name when the window opens", 0, by_name);
    click_header(pi.hProcess, 0);
    expect(pi.hProcess, L"a click on Name again: by name, Z to A", 0, by_name_rev);
    click_header(pi.hProcess, 1);
    expect(pi.hProcess, L"a click on Path: by path", 0, by_path);
    click_header(pi.hProcess, 2);
    expect(pi.hProcess, L"a click on Added: oldest first, no date last", 0, by_added);
    click_header(pi.hProcess, 0);
    expect(pi.hProcess, L"a click on Name: by name, A to Z", 0, by_name);
    /* Refresh keeps the order chosen */
    click_header(pi.hProcess, 0);
    {
        HWND b = NULL;
        WCHAR t[40];
        while ((b = FindWindowExW(w, b, L"Button", NULL))) {
            GetWindowTextW(b, t, 40);
            if (!vx_wcsicmp(t, L"Re&fresh")) { SendMessageW(w, WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(b), BN_CLICKED), (LPARAM)b); break; }
        }
        if (!b) { con_print(L"FAIL: no Refresh button\r\n"); g_fail++; }
    }
    Sleep(300);
    expect(pi.hProcess, L"Refresh keeps Z to A by name", 0, by_name_rev);
    /* "Added" is kept in UTC and shown in local time (run.sh sets New York:
     * UTC-5 in winter); rows are Z to A by name now */
    {
        static const WCHAR *const added_local[ROWS] = { L"-", L"2025-12-31 18:59", L"-", L"2026-03-01 05:00" };
        expect(pi.hProcess, L"Added is shown in local time", 2, added_local);
    }

done:
    if (w) PostMessageW(w, WM_CLOSE, 0, 0);
    if (WaitForSingleObject(pi.hProcess, 5000)) TerminateProcess(pi.hProcess, 1);
    if (argc > 2) vxctl_list_check(argv[2]);
    entries(FALSE);
    con_print(g_fail ? L"%d list sorting check(s) failed\r\n" : L"all list sorting checks passed\r\n", g_fail);
    return g_fail ? 1 : 0;
}
