/* wizard.c - the setup's windows.
 *
 * Installing: Windows' own wizard (a property sheet with PSH_AEROWIZARD), so
 * it looks and works like the ones of Vista, 7 and 8: one page with what there
 * is to know and the Install button, the progress, the result ("Wizards",
 * Microsoft Learn: few pages, a commit button that says what it does, no
 * welcome and no thank-you). The pages are in vxsetup.rc.
 * Removing: task dialogs: the question, the progress, the result. */
#include "setup_int.h"
#include "../common/userrun.h"
#include "../common/ui.h"
#include "../common/prereq.h"
#include <prsht.h>
#include <shellapi.h>
#include <objbase.h>

/* (Vista's; not in every prsht.h) */
#ifndef PSM_SETNEXTTEXTW
#define PSM_SETNEXTTEXTW   (WM_USER + 137)
#define PSM_SHOWWIZBUTTONS (WM_USER + 138)
#endif
#ifndef PSM_SETBUTTONTEXTW
#define PSM_SETBUTTONTEXTW (WM_USER + 140)
#endif
#define WIZ_CANCEL 0x10                     /* PSWIZB_CANCEL */

#define WM_DONE (WM_APP + 1)                /* the worker is finished */
#define TITLE L"VistaExt Setup"

void setup_tell(const WCHAR *icon, const WCHAR *point, const WCHAR *text)
{
    TASKDIALOGCONFIG c;
    ui_task_init(&c, NULL, icon, point, text);
    c.pszWindowTitle = TITLE;
    c.dwCommonButtons = TDCBF_CLOSE_BUTTON;
    ui_task(&c, NULL);
}

BOOL setup_ask(const WCHAR *point, const WCHAR *text, const WCHAR *yes)
{
    return ui_ask(NULL, TD_WARNING_ICON, point, text, yes);
}

/* the tray icon runs as the signed-in user (the setup is an administrator) */
void start_tray(void)
{
    WCHAR exe[MAX_PATH];
    vx_folder(exe);
    vx_wcscatn(exe, L"\\vxtray.exe", MAX_PATH);
    if (!vx_run_as_user(exe, NULL, NULL)) ShellExecuteW(NULL, NULL, exe, NULL, NULL, SW_SHOWNORMAL);
}

/* Optional restart requested by the user: acquire SE_SHUTDOWN_NAME properly
 * (checking GetLastError() == ERROR_SUCCESS since AdjustTokenPrivileges returns
 * TRUE with ERROR_NOT_ALL_ASSIGNED if the privilege is absent) and reboot
 * gracefully with a planned installation reason. Never forces a restart if
 * acquiring the privilege or initiating reboot fails. */
void request_restart(HWND parent)
{
    HANDLE tok = NULL;
    TOKEN_PRIVILEGES tp;
    BOOL priv_ok = FALSE, reboot_ok = FALSE;
    const DWORD reason = 0x00040000u /* SHTDN_REASON_MAJOR_APPLICATION */
                       | 0x00000002u /* SHTDN_REASON_MINOR_INSTALLATION */
                       | 0x80000000u /* SHTDN_REASON_FLAG_PLANNED */;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &tok)) {
        vx_memset(&tp, 0, sizeof(tp));
        tp.PrivilegeCount = 1;
        tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        if (LookupPrivilegeValueW(NULL, SE_SHUTDOWN_NAME, &tp.Privileges[0].Luid)) {
            SetLastError(0);
            if (AdjustTokenPrivileges(tok, FALSE, &tp, 0, NULL, NULL) && GetLastError() == ERROR_SUCCESS)
                priv_ok = TRUE;
        }
        CloseHandle(tok);
    }
    if (priv_ok) {
        reboot_ok = ExitWindowsEx(EWX_REBOOT, reason);
        if (!reboot_ok)
            reboot_ok = InitiateSystemShutdownExW(NULL, NULL, 0, FALSE, TRUE, reason);
    }
    if (!reboot_ok) {
        WCHAR msg[256];
        wsprintfW(msg, L"VistaExt could not restart Windows automatically (error %u).\n\n"
                       L"Please restart your computer manually from the Start menu when convenient.",
                  (unsigned)GetLastError());
        ui_tell(parent, TD_WARNING_ICON, L"Please restart your computer manually", msg);
    }
}

static BOOL rp_failed(HWND wnd, const WCHAR *why, BOOL uninstall)
{
    return ui_ask(wnd, TD_WARNING_ICON, L"The restore point could not be created", why,
                  uninstall ? L"&Uninstall without it" : L"&Install without it");
}

/* ---- the wizard ------------------------------------------------------------------- */
static install_job g_job;
static const WCHAR *g_defender;                   /* it was on, and the user was told to turn it off */
static BOOL g_done, g_remove, g_remove_rp = TRUE, g_runtimes = TRUE;
static WCHAR g_missing[PREREQ_CCH];               /* the Microsoft updates this Windows lacks */

static void buttons(HWND page, DWORD which) { SendMessageW(GetParent(page), PSM_SETWIZBUTTONS, 0, (LPARAM)which); }
static void show_buttons(HWND page, DWORD which, DWORD of) { PostMessageW(GetParent(page), PSM_SHOWWIZBUTTONS, which, (LPARAM)of); }
/* While files are being put in place or taken away, Windows is asked not to end (it shows the reason; the user can still
 * insist). On the window of the wizard, or of the progress box: Windows asks top-level windows only. */
static WNDPROC g_hold_was;
static const WCHAR *g_hold_why;
static LRESULT CALLBACK hold_proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_QUERYENDSESSION && g_hold_why) return FALSE;
    return CallWindowProcW(g_hold_was, w, m, wp, lp);
}
static void hold_shutdown(HWND top, const WCHAR *why)          /* why NULL: no longer */
{
    if (!g_hold_was) g_hold_was = (WNDPROC)SetWindowLongPtrW(top, GWLP_WNDPROC, (LONG_PTR)hold_proc);
    g_hold_why = why;
    if (why) ShutdownBlockReasonCreate(top, why);
    else ShutdownBlockReasonDestroy(top);
}

static void go_to(HWND page, int id) { PostMessageW(GetParent(page), PSM_SETCURSELID, 0, id); }
static BOOL answer(HWND page, LRESULT r) { SetWindowLongPtrW(page, DWLP_MSGRESULT, r); return TRUE; }

static void title(HWND page, const WCHAR *t)
{
    LRESULT i = SendMessageW(GetParent(page), PSM_HWNDTOINDEX, (WPARAM)page, 0);
    if (i >= 0) SendMessageW(GetParent(page), PSM_SETHEADERTITLEW, (WPARAM)i, (LPARAM)t);
}

/* "Back up your files": Windows' "Backup and Restore (Center)" */
static void open_backup(HWND wnd)
{
    WCHAR p[MAX_PATH];
    GetSystemDirectoryW(p, MAX_PATH);
    vx_wcscatn(p, L"\\sdclt.exe", MAX_PATH);
    if ((INT_PTR)ShellExecuteW(wnd, NULL, p, NULL, NULL, SW_SHOWNORMAL) <= 32)
        ui_tell(wnd, TD_INFORMATION_ICON, L"Windows Backup could not be opened", L"Look for \"Backup\" or \"File History\" in Control Panel.");
}

static void show_missing(HWND wnd)
{
    static WCHAR t[6400];
    vx_wcscpyn(t, g_missing, 6400);
    vx_wcscatn(t, L"\n\n" PREREQ_WHERE L"\n\nVistaExt's window shows this list again (More options).", 6400);
    ui_tell_links(wnd, TD_INFORMATION_ICON, L"What this PC lacks from Microsoft", t);
}

/* The line with the link to the list, on the first page (so the updates can
 * be installed before VistaExt: its setup can stay open meanwhile) and on
 * the last one. before: what the line says there. */
static void fill_updates(HWND h, BOOL before)
{
    WCHAR t[300];
    int n = prereq_list(g_missing, PREREQ_CCH, TRUE);
    if (n) {
        if (before)
            wsprintfW(t, n == 1 ? L"This PC lacks something from Microsoft that many programs need. It is best set right first. "
                                  L"<a>Show it</a>"
                                : L"This PC lacks %d updates from Microsoft that many programs need. They are best installed "
                                  L"first. <a>Show them</a>", n);
        else
            wsprintfW(t, n == 1 ? L"Many programs also need an update from Microsoft that this PC lacks. <a>Show it</a>"
                                : L"Many programs also need %d updates from Microsoft that this PC lacks. <a>Show them</a>", n);
        SetDlgItemTextW(h, IDC_UPDATES, t);
    }
    ShowWindow(GetDlgItem(h, IDC_UPDATES), n ? SW_SHOW : SW_HIDE);
}

/* Defender on: what it does to VistaExt, before anything is installed. FALSE: not now */
static BOOL defender_told(HWND h)
{
    WCHAR point[120], t[1200];
    const WCHAR *av = defender_on();
    if (!av) return TRUE;
    g_defender = av;
    wsprintfW(point, L"Turn off real-time protection in %s first", av);
    wsprintfW(t, L"%s is on. It can take VistaExt for malware and remove files while they are being installed. The name it shows, "
                 L"\"Wacatac.H!ml\", is a guess by machine learning, not a known virus.\n\n"
                 L"1. Go on only if this setup file came from github.com/StupidKrypt/vista7EXT.\n"
                 L"2. Open %s and turn off real-time protection. Setup does not do this for you.\n"
                 L"3. Come back here and choose Continue.\n"
                 L"4. Turn it on again as soon as Setup has finished.\n\n"
                 L"A later scan can still report VistaExt's files. You can allow them there.", av, av);
    return ui_ask(GetParent(h), TD_WARNING_ICON, point, t, L"&Continue");
}

static void set_start_buttons(HWND page)
{
    buttons(page, IsDlgButtonChecked(page, IDC_AGREE) == BST_CHECKED ? PSWIZB_NEXT : 0);
}

static void init_rp_box(HWND h)
{
    DWORD maj = 0, min = 0;
    vx_real_version(&maj, &min);
    if (maj == 6 && min >= 2)
        SetDlgItemTextW(h, IDC_RP, L"Create a System &Restore point first (skipped if one exists within 24h)");
    CheckDlgButton(h, IDC_RP, BST_CHECKED);
    /* Vista only, and only while they are missing */
    ShowWindow(GetDlgItem(h, IDC_RUNTIMES), runtimes_wanted() ? SW_SHOW : SW_HIDE);
    CheckDlgButton(h, IDC_RUNTIMES, g_runtimes ? BST_CHECKED : BST_UNCHECKED);
}

static INT_PTR CALLBACK start_page(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    const NMHDR *n = (const NMHDR *)lp;
    switch (m) {
    case WM_INITDIALOG: init_rp_box(h); fill_updates(h, TRUE); return TRUE;
    case WM_COMMAND: if (LOWORD(wp) == IDC_AGREE) set_start_buttons(h); return TRUE;
    case WM_NOTIFY:
        if (n->code == PSN_SETACTIVE) {
            SendMessageW(GetParent(h), PSM_SETNEXTTEXTW, 0, (LPARAM)L"&Install");
            set_start_buttons(h);
        } else if (n->code == PSN_WIZNEXT) {
            if (!defender_told(h)) return answer(h, -1);
            g_job.rp = IsDlgButtonChecked(h, IDC_RP) == BST_CHECKED;
            g_job.runtimes = IsDlgButtonChecked(h, IDC_RUNTIMES) == BST_CHECKED;
            return answer(h, IDD_PROGRESS);
        } else if (n->idFrom == IDC_UPDATES && (n->code == NM_CLICK || n->code == NM_RETURN)) {
            show_missing(h);
            fill_updates(h, TRUE);          /* (one may have been installed meanwhile) */
        } else if (n->idFrom == IDC_BACKUP && (n->code == NM_CLICK || n->code == NM_RETURN)) open_backup(h);
        break;
    }
    return FALSE;
}

static void fill_existing(HWND h)
{
    WCHAR t[300];
    const WCHAR *what, *note;
    if (g_cmp < 0) {
        wsprintfW(t, L"Version %s is installed on this PC.", g_oldver[0] ? g_oldver : L"1.0");
        what = L"&Update VistaExt to " VX_THIS_VERSION;
        note = L"Your settings and the programs VistaExt made compatible are kept.";
    } else if (g_cmp == 0) {
        vx_wcscpyn(t, L"Version " VX_THIS_VERSION L" is installed on this PC. This setup has the same one.", 300);
        what = L"&Reinstall VistaExt " VX_THIS_VERSION;
        note = L"Puts back files that are missing or damaged. Your settings are kept.";
    } else {
        wsprintfW(t, L"A newer version (%s) is installed on this PC. Keep it unless you have a reason to go back.", g_oldver);
        what = L"&Go back to VistaExt " VX_THIS_VERSION;
        note = L"Settings made for the newer version may do nothing in this one.";
    }
    SetDlgItemTextW(h, IDC_TEXT, t);
    SetDlgItemTextW(h, IDC_UPDATE, what);
    SendDlgItemMessageW(h, IDC_UPDATE, BCM_SETNOTE, 0, (LPARAM)note);
    SetDlgItemTextW(h, IDC_REMOVE, L"U&ninstall VistaExt");
    SendDlgItemMessageW(h, IDC_REMOVE, BCM_SETNOTE, 0, (LPARAM)L"Your programs stay. Those made for newer Windows no longer start.");
    init_rp_box(h);
}

static INT_PTR CALLBACK existing_page(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_INITDIALOG: fill_existing(h); fill_updates(h, TRUE); return TRUE;
    case WM_COMMAND:
        if (LOWORD(wp) == IDC_UPDATE) {
            if (!defender_told(h)) return TRUE;
            g_job.rp = IsDlgButtonChecked(h, IDC_RP) == BST_CHECKED;
            g_job.runtimes = IsDlgButtonChecked(h, IDC_RUNTIMES) == BST_CHECKED;
            go_to(h, IDD_PROGRESS);
        } else if (LOWORD(wp) == IDC_REMOVE) {
            g_remove_rp = IsDlgButtonChecked(h, IDC_RP) == BST_CHECKED;
            g_remove = TRUE;                /* after this window: its own question */
            PostMessageW(GetParent(h), PSM_PRESSBUTTON, PSBTN_CANCEL, 0);
        }
        return TRUE;
    case WM_NOTIFY:
        if (((const NMHDR *)lp)->code == PSN_SETACTIVE) {
            buttons(h, 0);
            show_buttons(h, 0, PSWIZB_NEXT);          /* the two links lead on */
        } else if (((const NMHDR *)lp)->idFrom == IDC_UPDATES &&
                   (((const NMHDR *)lp)->code == NM_CLICK || ((const NMHDR *)lp)->code == NM_RETURN)) {
            show_missing(h);
            fill_updates(h, TRUE);
        }
        break;
    }
    return FALSE;
}

static void say_on_page(HWND page, const WCHAR *what) { SetDlgItemTextW(page, IDC_STATUS, what); }

static DWORD WINAPI install_thread(LPVOID p)
{
    ui_calls ui = { (HWND)p, say_on_page, rp_failed };
    HRESULT com = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    install_run(&g_job, &ui);
    if (SUCCEEDED(com)) CoUninitialize();
    PostMessageW((HWND)p, WM_DONE, 0, 0);
    return 0;
}

static INT_PTR CALLBACK progress_page(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    static BOOL started;
    HANDLE t;
    switch (m) {
    case WM_NOTIFY:
        /* not in the middle; once it is done, yes: without a restore point the
         * user may say "don't install", and the wizard then closes itself */
        if (((const NMHDR *)lp)->code == PSN_QUERYCANCEL) return answer(h, !g_done);
        if (((const NMHDR *)lp)->code != PSN_SETACTIVE || started) break;
        started = TRUE;
        buttons(h, 0);
        show_buttons(h, 0, PSWIZB_NEXT | WIZ_CANCEL);
        title(h, g_existing ? L"Updating VistaExt" : L"Installing VistaExt");
        SendDlgItemMessageW(h, IDC_BAR, PBM_SETMARQUEE, TRUE, 30);
        hold_shutdown(GetParent(h), L"VistaExt is being installed. This takes a moment.");
        if ((t = CreateThread(NULL, 0, install_thread, h, 0, NULL))) CloseHandle(t);
        else { g_job.code = 9009; PostMessageW(h, WM_DONE, 0, 0); }
        break;
    case WM_DONE:
        g_done = TRUE;
        hold_shutdown(GetParent(h), NULL);
        if (g_job.code == 4) PostMessageW(GetParent(h), PSM_PRESSBUTTON, PSBTN_CANCEL, 0);
        else go_to(h, IDD_DONE);
        started = g_job.code != 4;
        return TRUE;
    }
    return FALSE;
}

/* the files payload_check missed */
static void missing_files(WCHAR *t, SIZE_T cch)
{
    WCHAR more[40];
    vx_wcscatn(t, g_job.check.names, cch);
    if (g_job.check.bad > 4) {
        wsprintfW(more, L"and %d more\n", g_job.check.bad - 4);
        vx_wcscatn(t, more, cch);
    }
}

static const WCHAR *failed_text(WCHAR *t, SIZE_T cch)
{
    static const WCHAR av[] = L"\nThis is usually an antivirus program such as Windows Defender. Look in its history: it says what it did "
                              L"and why. If you trust this setup file, restore and allow the files there. Then run this setup again.";
    if (g_job.code == 6) {
        vx_wcscpyn(t, g_existing ? L"Files were removed or blocked while Setup was unpacking them. Your earlier version was not changed.\n\n"
                                 : L"Files were removed or blocked while Setup was unpacking them. Nothing was installed.\n\n", cch);
        missing_files(t, cch);
        vx_wcscatn(t, av, cch);
        return g_existing ? L"VistaExt was not updated" : L"VistaExt was not installed";
    }
    if (install_changed(&g_job) && g_job.check.gone > 0) {
        vx_wcscpyn(t, L"Setup checked the installed files. These are missing or blocked:\n\n", cch);
        missing_files(t, cch);
        vx_wcscatn(t, av, cch);
        vx_wcscatn(t, L"\n\nUntil then, programs that use VistaExt may not start.", cch);
        return L"VistaExt is not completely installed";
    }
    if (install_changed(&g_job)) {
        vx_wcscpyn(t, L"Some files could not be replaced: a running program or a virus scanner holds them, or the disk is full. "
                      L"Until they are, VistaExt may not work correctly.\n\nRestart Windows and run this setup again.\n\n", cch);
        vx_wcscatn(t, g_job.line, cch);
        vx_wcscatn(t, L"\nDetails: ", cch);
        vx_wcscatn(t, g_log, cch);
        return L"VistaExt is only partly installed";
    }
    if (g_job.code == 5)
        vx_wcscpyn(t, L"Setup could not unpack its files. Nothing was changed.\n\nCheck that the disk with Windows has free space. "
                      L"If it has, this setup file is damaged: download it again.", cch);
    else {
        vx_wcscpyn(t, L"Setup stopped before it changed anything.\n\nRestart Windows and run this setup again. If it stops again, "
                      L"the reason is in this file:\n", cch);
        vx_wcscatn(t, g_log, cch);
    }
    return L"VistaExt was not installed";
}

static const WCHAR *installed_text(WCHAR *t, SIZE_T cch)
{
    vx_wcscpyn(t, g_existing ? L"Your settings and the programs VistaExt made compatible are kept."
                             : L"Programs made for newer Windows that you install or download from now on are set up by themselves: "
                               L"just open them.\n\nFor anything else, open VistaExt in the Start menu or next to the clock.", cch);
    if (g_job.inuse)
        vx_wcscatn(t, L"\n\nRestart Windows to finish: running programs still use files of the old version.", cch);
    if (g_job.off)
        vx_wcscatn(t, L"\n\nVistaExt is turned off, as it was before. Turn it on in VistaExt (Start menu).", cch);
    if (g_job.noservice)
        vx_wcscatn(t, L"\n\nVistaExt's service did not start. Restart Windows. If new programs are still not set up after that, run "
                      L"this setup again and choose Reinstall.", cch);
    if (g_job.rt_failed)
        vx_wcscatn(t, L"\n\nMicrosoft's newest runtimes could not be fetched (is there an internet connection?). Get them later with "
                      L"the link below.", cch);
    return g_existing ? L"VistaExt is updated" : L"VistaExt is installed";
}

static void fill_done(HWND h)
{
    static WCHAR t[2400];
    BOOL ok = !g_job.code;
    if (!ok) {                                       /* (nothing else on the page: the text gets all of it) */
        RECT r = { 0, 0, 290, 138 };
        MapDialogRect(h, &r);
        SetWindowPos(GetDlgItem(h, IDC_TEXT), NULL, 0, 0, r.right, r.bottom, SWP_NOMOVE | SWP_NOZORDER);
    }
    title(h, ok ? installed_text(t, 2400) : failed_text(t, 2400));
    if (g_defender && !defender_on()) {
        vx_wcscatn(t, L"\n\nNow turn real-time protection on again in ", 2400);
        vx_wcscatn(t, g_defender, 2400);
        vx_wcscatn(t, L".", 2400);
    }
    SetDlgItemTextW(h, IDC_TEXT, t);
    if (ok) fill_updates(h, FALSE);
    else ShowWindow(GetDlgItem(h, IDC_UPDATES), SW_HIDE);
    ShowWindow(GetDlgItem(h, IDC_TRAY), ok ? SW_SHOW : SW_HIDE);
    CheckDlgButton(h, IDC_TRAY, ok ? BST_CHECKED : BST_UNCHECKED);
    ShowWindow(GetDlgItem(h, IDC_RESTART), ok ? SW_SHOW : SW_HIDE);
    if (ok) {
        SetDlgItemTextW(h, IDC_RESTART, (g_job.inuse || g_job.noservice)
                        ? L"&Restart your computer now (recommended)"
                        : L"&Restart your computer now");
    }
    CheckDlgButton(h, IDC_RESTART, BST_UNCHECKED); /* always optional, never forced */
}

static INT_PTR CALLBACK done_page(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    const NMHDR *n = (const NMHDR *)lp;
    if (m != WM_NOTIFY) return FALSE;
    if (n->code == PSN_SETACTIVE) {
        fill_done(h);
        buttons(h, PSWIZB_FINISH);
        show_buttons(h, PSWIZB_FINISH, PSWIZB_FINISH | PSWIZB_NEXT | WIZ_CANCEL);
        PostMessageW(GetParent(h), PSM_SETBUTTONTEXTW, PSWIZB_FINISH, (LPARAM)L"&Close");
    } else if (n->code == PSN_WIZFINISH) {
        if (!g_job.code) {
            BOOL on = IsDlgButtonChecked(h, IDC_TRAY) == BST_CHECKED;
            BOOL reboot = IsDlgButtonChecked(h, IDC_RESTART) == BST_CHECKED;
            HKEY k;
            DWORD v = on ? 1 : 0;
            if (!RegCreateKeyExW(HKEY_CURRENT_USER, L"SOFTWARE\\VistaExt\\Tray", 0, NULL, 0, KEY_SET_VALUE, NULL, &k, NULL)) {
                RegSetValueExW(k, L"Autostart", 0, REG_DWORD, (const BYTE *)&v, sizeof(v));
                RegCloseKey(k);
            }
            if (reboot) request_restart(GetParent(h));
            else if (on) start_tray();
        }
    } else if (n->idFrom == IDC_UPDATES && (n->code == NM_CLICK || n->code == NM_RETURN)) show_missing(h);
    return FALSE;
}

static void add_page(PROPSHEETHEADERW *sh, HPROPSHEETPAGE *pages, int id, DLGPROC proc, const WCHAR *head)
{
    PROPSHEETPAGEW p;
    vx_memset(&p, 0, sizeof(p));
    p.dwSize = sizeof(p);
    p.dwFlags = PSP_USEHEADERTITLE | PSP_USETITLE;
    p.hInstance = GetModuleHandleW(NULL);
    p.pszTemplate = MAKEINTRESOURCEW(id);
    p.pszTitle = TITLE;
    p.pfnDlgProc = proc;
    p.pszHeaderTitle = head;
    if ((pages[sh->nPages] = CreatePropertySheetPageW(&p))) sh->nPages++;
}

int wizard(BOOL noauto, BOOL runtimes, BOOL *uninstall, BOOL *rp)
{
    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_STANDARD_CLASSES | ICC_PROGRESS_CLASS | ICC_LINK_CLASS };
    PROPSHEETHEADERW sh;
    HPROPSHEETPAGE pages[3];
    DWORD maj = 0, min = 0;
    InitCommonControlsEx(&icc);
    g_job.noauto = noauto;
    g_runtimes = runtimes;
    g_remove = FALSE;
    g_remove_rp = TRUE;
    vx_memset(&sh, 0, sizeof(sh));
    sh.dwSize = sizeof(sh);
    sh.dwFlags = PSH_WIZARD | PSH_AEROWIZARD | PSH_USEICONID;
    sh.hInstance = GetModuleHandleW(NULL);
    vx_real_version(&maj, &min);
    sh.pszIcon = MAKEINTRESOURCEW(maj == 6 && min >= 2 ? 2 : 1);
    sh.pszCaption = TITLE;
    sh.phpage = pages;
    if (g_existing) add_page(&sh, pages, IDD_EXISTING, existing_page, L"VistaExt is already installed");
    else add_page(&sh, pages, IDD_START, start_page, L"Install VistaExt");
    add_page(&sh, pages, IDD_PROGRESS, progress_page, L"Installing VistaExt");
    add_page(&sh, pages, IDD_DONE, done_page, L"VistaExt is installed");
    if (PropertySheetW(&sh) < 0) return 1;
    *uninstall = g_remove;
    if (rp) *rp = g_remove_rp;
    return g_done ? (int)g_job.code : 4;
}

/* ---- removing ------------------------------------------------------------------------ */
static BOOL ask_uninstall(const uninstall_job *j)
{
    TASKDIALOGCONFIG c;
    TASKDIALOG_BUTTON b = { 100, L"&Uninstall" };
    ui_task_init(&c, NULL, TD_WARNING_ICON, L"Uninstall VistaExt?",
                 j->rp ? L"Programs it changed are put back as they were, and its settings are removed. Windows makes a restore point first.\n\n"
                         L"Your programs stay on this PC. Those that need VistaExt will no longer start. Close them before you continue."
                       : L"Programs it changed are put back as they were, and its settings are removed.\n\n"
                         L"Your programs stay on this PC. Those that need VistaExt will no longer start. Close them before you continue.");
    c.pszWindowTitle = L"Uninstall VistaExt";
    c.cButtons = 1;
    c.pButtons = &b;
    c.nDefaultButton = IDCANCEL;
    c.dwCommonButtons = TDCBF_CANCEL_BUTTON;
    if (j->nprogs) {
        c.pszExpandedInformation = j->progs + 1;             /* (it starts with a line break) */
        c.pszCollapsedControlText = L"Show the programs that use it";
        c.pszExpandedControlText = L"Hide the programs that use it";
    }
    return ui_task(&c, NULL) == 100;
}

/* SendMessageW (synchronous): callers may pass stack-allocated text buffers */
static void say_in_dialog(HWND dlg, const WCHAR *what) { SendMessageW(dlg, TDM_SET_ELEMENT_TEXT, TDE_CONTENT, (LPARAM)what); }

typedef struct { uninstall_job *j; HWND dlg; BOOL done; LONG refs; } removal;

static void removal_release(removal *r)
{
    if (InterlockedDecrement(&r->refs) == 0) HeapFree(GetProcessHeap(), 0, r);
}

static DWORD WINAPI uninstall_thread(LPVOID p)
{
    removal *r = p;
    ui_calls ui = { r->dlg, say_in_dialog, rp_failed };
    HRESULT com = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    uninstall_run(r->j, &ui);
    if (SUCCEEDED(com)) CoUninitialize();
    r->done = TRUE;
    PostMessageW(r->dlg, TDM_ENABLE_BUTTON, IDCANCEL, TRUE);
    PostMessageW(r->dlg, TDM_CLICK_BUTTON, IDCANCEL, 0);
    removal_release(r);
    return 0;
}

static HRESULT CALLBACK removal_proc(HWND dlg, UINT m, WPARAM wp, LPARAM lp, LONG_PTR data)
{
    removal *r = (removal *)data;
    HANDLE t;
    if (m == TDN_CREATED) {
        r->dlg = dlg;
        SendMessageW(dlg, TDM_SET_PROGRESS_BAR_MARQUEE, TRUE, 30);
        SendMessageW(dlg, TDM_ENABLE_BUTTON, IDCANCEL, FALSE);
        InterlockedIncrement(&r->refs);
        hold_shutdown(dlg, L"VistaExt is being removed. This takes a moment.");
        if ((t = CreateThread(NULL, 0, uninstall_thread, r, 0, NULL))) CloseHandle(t);
        else uninstall_thread(r);
    } else if (m == TDN_DESTROYED) hold_shutdown(dlg, NULL);
    else if (m == TDN_BUTTON_CLICKED && !r->done) return S_FALSE;        /* not in the middle */
    return S_OK;
}

static void tell_uninstalled(const uninstall_job *j)
{
    static WCHAR t[1200];
    TASKDIALOGCONFIG c;
    BOOL reboot = FALSE;
    if (j->code) {
        wsprintfW(t, j->running ? L"Programs it changed are running. Close them, or restart Windows, and uninstall VistaExt again.\n\n"
                                  L"Until then it is turned off.\n\nDetails: %s"
                                : L"Putting the changed programs back did not finish. Restart Windows and uninstall VistaExt again.\n\n"
                                  L"Until then it is turned off.\n\nDetails: %s", g_log);
        ui_task_init(&c, NULL, TD_WARNING_ICON, L"VistaExt was not removed", t);
    } else {
        vx_wcscpyn(t, j->nprogs ? L"The programs you installed are still there. Those made for newer Windows no longer start: remove "
                                  L"them in Programs and Features if you do not need them."
                                : L"Windows is as it was without it.", 1200);
        if (j->later) vx_wcscatn(t, L"\n\nRestart Windows to finish: running programs still use some of its files.", 1200);
        vx_wcscatn(t, L"\n\nThe folder with the error reports (VistaExt Diagnostics, in ProgramData) is kept. Delete it when you no "
                      L"longer need it.", 1200);
        ui_task_init(&c, NULL, TD_INFORMATION_ICON, L"VistaExt was removed", t);
        c.pszVerificationText = j->later ? L"Restart your computer now (recommended)" : L"Restart your computer now";
    }
    c.pszWindowTitle = L"Uninstall VistaExt";
    c.dwCommonButtons = TDCBF_CLOSE_BUTTON;
    ui_task(&c, !j->code ? &reboot : NULL);
    if (!j->code && reboot) request_restart(NULL);
}

int uninstall_window(uninstall_job *j)
{
    TASKDIALOGCONFIG c;
    removal *r;
    BOOL done;
    if (!ask_uninstall(j)) return 4;
    if (!(r = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*r)))) {
        uninstall_run(j, NULL);
        if (j->code != 4) tell_uninstalled(j);
        return (int)j->code;
    }
    r->j = j;
    r->refs = 1;
    ui_task_init(&c, NULL, NULL, L"Removing VistaExt", L"Starting...");
    c.pszWindowTitle = L"Uninstall VistaExt";
    c.dwFlags = TDF_SHOW_MARQUEE_PROGRESS_BAR | TDF_CAN_BE_MINIMIZED;
    c.dwCommonButtons = TDCBF_CANCEL_BUTTON;
    c.pfCallback = removal_proc;
    c.lpCallbackData = (LONG_PTR)r;
    ui_task(&c, NULL);
    done = r->done;
    removal_release(r);
    if (!done) uninstall_run(j, NULL);                     /* (the window could not be shown) */
    if (j->code != 4) tell_uninstalled(j);
    return (int)j->code;
}
