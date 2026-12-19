/* version.c - "Custom version": the Windows version programs are told, given
 * as numbers (the dialog is in vxtray.rc). */
#include "vxtray_int.h"
#include "resource.h"
#include "../common/ui.h"

static const struct { int id; DWORD min, max; const WCHAR *what; } g_field[4] = {
    { IDC_MAJOR, 5, 99, L"Type a number from 5 to 99. Windows 10 and 11 are 10." },
    { IDC_MINOR, 0, 99, L"Type a number from 0 to 99. Windows 10 and 11 have 0." },
    { IDC_BUILD, 0, 65535, L"Type a number from 0 to 65535. Windows 10 22H2 is 19045." },
    { IDC_SP, 0, 9, L"Type a number from 0 to 9. Newer Windows have no service packs: 0." },
};

/* the numbers the dialog starts with: the version in use, else Windows 10 */
static void fill(HWND dlg, const WCHAR *now)
{
    const vx_osver *v = vx_find_osver(now);
    vx_osver own;
    WCHAR tok[40], csd[24];
    if (!v || v == &vx_osver_real) v = vx_parse_custom(now, &own, tok, 40, csd, 24) ? &own : vx_find_osver(L"WIN10");
    SetDlgItemInt(dlg, IDC_MAJOR, v->major, FALSE);
    SetDlgItemInt(dlg, IDC_MINOR, v->minor, FALSE);
    SetDlgItemInt(dlg, IDC_BUILD, v->build, FALSE);
    SetDlgItemInt(dlg, IDC_SP, v->spmajor, FALSE);
}

/* the numbers as a token; a wrong one gets a tip where it stands */
static BOOL take(HWND dlg, WCHAR *tok)
{
    DWORD n[4];
    WCHAR typed[64], csd[24];
    vx_osver v;
    int i;
    for (i = 0; i < 4; i++) {
        BOOL ok;
        n[i] = GetDlgItemInt(dlg, g_field[i].id, &ok, FALSE);
        if (!ok || n[i] < g_field[i].min || n[i] > g_field[i].max) {
            HWND e = GetDlgItem(dlg, g_field[i].id);
            EDITBALLOONTIP t = { sizeof(t), L"This number is not possible", g_field[i].what, TTI_ERROR };
            SetFocus(e);
            SendMessageW(e, EM_SETSEL, 0, -1);
            SendMessageW(e, EM_SHOWBALLOONTIP, 0, (LPARAM)&t);
            return FALSE;
        }
    }
    wsprintfW(typed, L"VER:%u.%u.%u.%u", n[0], n[1], n[2], n[3]);
    return vx_parse_custom(typed, &v, tok, 40, csd, 24);
}

typedef struct { const WCHAR *now; WCHAR *tok; } ctx;

static INT_PTR CALLBACK proc(HWND dlg, UINT m, WPARAM wp, LPARAM lp)
{
    int i;
    switch (m) {
    case WM_INITDIALOG:
        SetWindowLongPtrW(dlg, DWLP_USER, lp);
        for (i = 0; i < 4; i++) SendDlgItemMessageW(dlg, g_field[i].id, EM_SETLIMITTEXT, i == 2 ? 5 : i == 3 ? 1 : 2, 0);
        fill(dlg, ((ctx *)lp)->now);
        SetForegroundWindow(dlg);
        SetFocus(GetDlgItem(dlg, IDC_BUILD));
        SendDlgItemMessageW(dlg, IDC_BUILD, EM_SETSEL, 0, -1);
        return FALSE;                       /* (the focus is set) */
    case WM_COMMAND:
        if (LOWORD(wp) == IDCANCEL) EndDialog(dlg, 0);
        else if (LOWORD(wp) == IDOK && take(dlg, ((ctx *)GetWindowLongPtrW(dlg, DWLP_USER))->tok)) EndDialog(dlg, 1);
        return TRUE;
    }
    return FALSE;
}

BOOL custom_version(HWND owner, const WCHAR *now, WCHAR *tok)
{
    ctx c;
    c.now = now;
    c.tok = tok;
    return DialogBoxParamW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(IDD_VERSION), owner, proc, (LPARAM)&c) == 1;
}
