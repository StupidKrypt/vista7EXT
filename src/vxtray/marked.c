/* marked.c - Vista: opening a downloaded, signed program.
 *
 * A browser (and vxstore) marks what it downloads (the stream Zone.Identifier), and Windows asks before such a file is
 * started. Vista's check refuses signed files outright (IAttachmentExecute: INET_E_SECURITY_PROBLEM; ShellExecuteEx:
 * ERROR_CANCELLED, no word to the user, and the file may be deleted), although its WinVerifyTrust finds the signature
 * good. Seen on Vista SP2 without VistaExt.
 *
 * So VistaExt puts the question itself, naming the signer, and only then has the program started without Vista's
 * (SEE_MASK_NOZONECHECKS). Only if WinVerifyTrust, asked about the whole file and its certificates, says yes: anything
 * unsigned, changed or revoked goes Vista's way. The mark stays on the file, no setting is changed, and Windows'
 * question for administrator rights comes as always. */
#include "vxtray_int.h"
#include "../common/ui.h"
#include <wincrypt.h>
#include <wintrust.h>
#include <softpub.h>

#if VX_OS == 600
static BOOL downloaded(const WCHAR *file)
{
    WCHAR p[MAX_PATH + 20];
    char t[512];
    DWORD got = 0, i;
    HANDLE f;
    vx_wcscpyn(p, file, MAX_PATH + 20);
    vx_wcscatn(p, L":Zone.Identifier", MAX_PATH + 20);
    f = CreateFileW(p, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return FALSE;
    ReadFile(f, t, sizeof(t) - 1, &got, NULL);
    CloseHandle(f);
    t[got] = 0;
    for (i = 0; i + 7 < got; i++)
        if (CompareStringA(LOCALE_INVARIANT, NORM_IGNORECASE, t + i, 7, "ZoneId=", 7) == CSTR_EQUAL) return t[i + 7] == '3' || t[i + 7] == '4';
    return FALSE;
}

/* is the signature good, and whose is it? (hashes the whole file) */
static BOOL good_signature(const WCHAR *file, WCHAR *who, DWORD cch)
{
    static const GUID verify = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    GUID action = verify;
    WINTRUST_FILE_INFO fi;
    WINTRUST_DATA d;
    CRYPT_PROVIDER_DATA *p;
    CRYPT_PROVIDER_SGNR *s;
    BOOL ok = FALSE;
    vx_memset(&fi, 0, sizeof(fi));
    fi.cbStruct = sizeof(fi);
    fi.pcwszFilePath = file;
    vx_memset(&d, 0, sizeof(d));
    d.cbStruct = sizeof(d);
    d.dwUIChoice = WTD_UI_NONE;
    d.fdwRevocationChecks = WTD_REVOKE_WHOLECHAIN;
    d.dwUnionChoice = WTD_CHOICE_FILE;
    d.pFile = &fi;
    d.dwStateAction = WTD_STATEACTION_VERIFY;
    who[0] = 0;
    if (WinVerifyTrust((HWND)INVALID_HANDLE_VALUE, &action, &d) == ERROR_SUCCESS && (p = WTHelperProvDataFromStateData(d.hWVTStateData)) &&
        (s = WTHelperGetProvSignerFromChain(p, 0, FALSE, 0)) && s->csCertChain && s->pasCertChain[0].pCert)
        ok = CertGetNameStringW(s->pasCertChain[0].pCert, CERT_NAME_SIMPLE_DISPLAY_TYPE, 0, NULL, who, cch) > 1;
    d.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust((HWND)INVALID_HANDLE_VALUE, &action, &d);
    return ok;
}

int marked_ask(const WCHAR *file)
{
    WCHAR who[200], point[300], text[MAX_PATH + 300];
    TASKDIALOGCONFIG c;
    TASKDIALOG_BUTTON b;
    if (!downloaded(file) || !good_signature(file, who, 200)) return 0;
    wsprintfW(point, L"Open this program from %.180s?", who);
    wsprintfW(text, L"%.259s\n\nIt was downloaded from the Internet. Its signature is valid: it comes from the publisher named above and was not "
                    L"changed since. Only open programs from publishers you trust.", file);
    b.nButtonID = 100;
    b.pszButtonText = L"&Open";
    ui_task_init(&c, NULL, TD_WARNING_ICON, point, text);
    c.cButtons = 1;
    c.pButtons = &b;
    c.dwCommonButtons = TDCBF_CANCEL_BUTTON;
    c.nDefaultButton = IDCANCEL;
    c.pfCallback = vx_on_top;
    return ui_task(&c, NULL) == 100 ? 1 : -1;
}
#else
int marked_ask(const WCHAR *file) { (void)file; return 0; }         /* 7 and newer ask properly */
#endif
