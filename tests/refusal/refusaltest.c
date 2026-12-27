/* refusaltest - which words say "this Windows is too old" (src/common/refusal.h).
 * vx_refusal_asks: 10 or 11 (that Windows named), VX_ASKS_NEWER (a newer one
 * than this, none of those named: VistaExt's reported version), 0 (not a
 * refusal). Exit 0 if every case matches. */
#include <windows.h>
#include "../../src/common/vx.h"
#include "../../src/common/console.h"
#include "../../src/common/refusal.h"
#include "../../src/common/secrets.h"

int wmain(int argc, WCHAR **argv)
{
    static const struct { const WCHAR *t; int want; } cases[] = {
        { L"Windows Vista is not supported.", VX_ASKS_NEWER },
        { L"This application does not support Windows Vista. Please upgrade.", VX_ASKS_NEWER },
        { L"This program requires Windows 7 or later.", VX_ASKS_NEWER },
        { L"Requires Windows 8.1 or newer", VX_ASKS_NEWER },
        { L"This version of Windows is not supported.", VX_ASKS_NEWER },
        { L"Your operating system is too old. Windows 7 SP1 or later is required.", VX_ASKS_NEWER },
        { L"This program requires Windows NT version 6.1 or later.", VX_ASKS_NEWER },
        { L"You must be running Windows 11 to continue", 11 },
        { L"This app only runs on Windows 10", 10 },
        { L"Discord requires Windows 10 or later.", 10 },
        { L"Could not open the file C:\\Windows\\notes.txt.", 0 },
        { L"Windows Update failed. Try again later.", 0 },
        { L"Do you want to save changes before closing?", 0 },
        { L"Windows Defender is turned off.", 0 },
    };
    /* vx_closed_over_version: a program VistaExt runs, told the real
     * version, read it and closed soon after with an error and not a word */
#define S(n) ((ULONGLONG)(n) * 10000000ULL)
    static const struct { const WCHAR *what; BOOL gui, read, said, other; ULONGLONG ran; DWORD code; BOOL want; } quits[] = {
        { L"read the version, closed after 1 s with code 1",      TRUE,  TRUE,  FALSE, FALSE, S(1),  1,          TRUE  },
        { L"read the version, closed after 9 s with code 5",      TRUE,  TRUE,  FALSE, FALSE, S(9),  5,          TRUE  },
        { L"did not read the version",                            TRUE,  FALSE, FALSE, FALSE, S(1),  1,          FALSE },
        { L"a console program",                                   FALSE, TRUE,  FALSE, FALSE, S(1),  1,          FALSE },
        { L"ended with code 0 (handed over to its open window)",  TRUE,  TRUE,  FALSE, FALSE, S(1),  0,          FALSE },
        { L"crashed",                                             TRUE,  TRUE,  FALSE, FALSE, S(1),  0xC0000005, FALSE },
        { L"was ended by someone else",                           TRUE,  TRUE,  FALSE, FALSE, S(1),  0x40010004, FALSE },
        { L"ran for a minute",                                    TRUE,  TRUE,  FALSE, FALSE, S(60), 1,          FALSE },
        { L"said something (the box decides)",                    TRUE,  TRUE,  TRUE,  FALSE, S(1),  1,          FALSE },
        { L"started another program (a launcher)",               TRUE,  TRUE,  FALSE, TRUE,  S(1),  1,          FALSE },
    };
    /* vx_refusal_older: it is made for older Windows than it was told */
    static const struct { const WCHAR *t; BOOL want; } olds[] = {
        { L"The version of MTA:SA you've downloaded is designed for old versions of Windows.  Please download an alternative version from www.multitheftauto.com.", TRUE },
        { L"This package is only for older versions of Windows.", TRUE },
        { L"This installer is intended for Windows 7 and earlier versions of Windows.", TRUE },
        { L"The version of MTA:SA you've downloaded does not support Windows 7, 8 or 8.1.", FALSE },
        { L"Older versions of Windows are not supported.", FALSE },
        { L"This program does not run on older versions of Windows.", FALSE },
        { L"This app is designed for Windows 10. It does not support older versions of Windows.", FALSE },
        { L"This program requires Windows 7 or later.", FALSE },
        { L"Remove older versions of the program first?", FALSE },
    };
    /* vx_next_version: what the crash window proposes (VISTA 7 8 8.1 10 11) */
    static const struct { int now; BOOL ten; int want; } picks[] = {
        { 4, FALSE, 3 }, { 5, FALSE, 4 }, { 1, FALSE, 0 }, { 0, FALSE, 4 }, { -1, FALSE, 4 },
        { 4, TRUE, 5 }, { 5, TRUE, 4 }, { 3, TRUE, 4 }, { 1, TRUE, 4 }, { -1, TRUE, 4 },
    };
    /* vx_mask_secrets: reports are sent to others */
    static const struct { const WCHAR *t, *want; } masks[] = {
        { L"\"C:\\g.exe\" -AUTH_LOGIN=unused -AUTH_PASSWORD=75ed9cda79bf -AUTH_TYPE=exchangecode", L"\"C:\\g.exe\" -AUTH_LOGIN=*** -AUTH_PASSWORD=*** -AUTH_TYPE=exchangecode" },
        { L"a.exe --access-token abc.def /x", L"a.exe --access-token *** /x" },
        { L"a.exe --token=\"a b c\" -y", L"a.exe --token=*** -y" },
        { L"a.exe /password:geheim", L"a.exe /password:***" },
        { L"a.exe \"--api_key=12 34\" z", L"a.exe \"--api_key=***\" z" },
        { L"a.exe https://x.org/cb?code=1&access_token=abc&state=2", L"a.exe https://x.org/cb?code=*&access_token=***&state=2" },
        { L"C:\\password manager\\tokenizer.exe --tokenizer --no-password -x", L"C:\\password manager\\tokenizer.exe --tokenizer --no-password -x" },
        { L"chrome.exe --type=gpu-process --lang=en-US", L"chrome.exe --type=gpu-process --lang=en-US" },
        { L"a.exe --token", L"a.exe --token" },
        { L"a.exe --token=", L"a.exe --token=" },
        /* who the user is: names, addresses and numbers of accounts */
        { L"g.exe -epicusername=SomePlayer -epicuserid=0123abcd -epiclocale=en", L"g.exe -epicusername=*** -epicuserid=*** -epiclocale=en" },
        { L"steam.exe -login some_user hunter2 -silent", L"steam.exe -login *** *** -silent" },
        { L"w.exe \"-steamid=76561190000000001\" \"-steampid=42\"", L"w.exe \"-steamid=***\" \"-steampid=42\"" },
        { L"found account 76561190000000001 twice", L"found account *** twice" },
        { L"mail to jane.doe+x@example.co.uk now", L"mail to *** now" },
        { L"icon@2x.png and react@18.2.0", L"icon@2x.png and react@18.2.0" },
        { L"C:\\Users\\Jane Doe\\AppData\\a.log", L"C:\\Users\\***\\AppData\\a.log" },
        { L"file:///C:/Users/jane/x and \"C:\\\\Users\\\\jane\\\\x\"", L"file:///C:/Users/***/x and \"C:\\\\Users\\\\***\\\\x\"" },
        { L"C:\\Users\\JANE~1\\x D:\\Documents and Settings\\jane\\y", L"C:\\Users\\***\\x D:\\Documents and Settings\\***\\y" },
        { L"C:\\Users\\Public\\x C:\\Users\\All Users\\y", L"C:\\Users\\Public\\x C:\\Users\\All Users\\y" },
        { L"profile C:\\Users\\jane", L"profile C:\\Users\\***" },
        { L"C:\\Users\\Al\\x", L"C:\\Users\\**\\x" },
        { L"{\"access_token\": \"abc.def\", \"n\":1}", L"{\"access_token\": \"***\", \"n\":1}" },
        { L"Authorization: Bearer abc.def-g", L"Authorization: Bearer ***" },
        /* the ways logs and settings write them */
        { L"password = geheim x", L"password = *** x" },
        { L"password = \"a b\" x", L"password = *** x" },
        { L"a.exe --token = abc", L"a.exe --token = ***" },
        { L"Password: geheim\nnext", L"Password: ***\nnext" },
        { L"token:abcd", L"token:***" },
        { L"{\"password\" : \"geheim\"}", L"{\"password\" : \"***\"}" },
        { L"{'password': 'it is', 'n': 'x'}", L"{'password': '***', 'n': 'x'}" },
        { L"<password>geheim</password><n>x</n>", L"<password>***</password><n>x</n>" },
        { L"Authorization: Basic dXNlcjpw\r\nHost: x", L"Authorization: Basic ***\r\nHost: x" },
        { L"proxy-authorization: abcdef", L"proxy-authorization: ***" },
        { L"{\"Authorization\": \"Basic dXNl\"}", L"{\"Authorization\": \"***\"}" },
        { L"Login: failed; if (token == null) std::token::x <token> y", L"Login: failed; if (token == null) std::token::x <token> y" },
        { L"password: ", L"password: " },
        { L"System.Private.CoreLib, PublicKeyToken=7cec85d7bea7798e", L"System.Private.CoreLib, PublicKeyToken=7cec85d7bea7798e" },
        { L"owner S-1-5-21-111-222-333-1001 and S-1-5-18", L"owner S-1-5-21-***-1001 and S-1-5-18" },
        /* this PC's own names, wherever they stand (the test calls them "Janedoe" and "LAPTOP-J1") */
        { L"LAPTOP-J1\\Janedoe ran janedoe.exe; hello JANEDOE, not janedoex", L"***\\*** ran janedoe.exe; hello ***, not janedoex" },
    };
    static const WCHAR *const own[] = { L"Janedoe", L"LAPTOP-J1" };
    unsigned i;
    int bad = 0;
    (void)argc; (void)argv;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        int got = vx_refusal_asks(cases[i].t);
        con_print(L"%s %d (want %d): %s\r\n", got == cases[i].want ? L"ok  " : L"BAD ", got, cases[i].want, cases[i].t);
        bad += got != cases[i].want;
    }
    if (!vx_code_refuses(1654) || vx_code_refuses(0) || vx_code_refuses(1) || vx_code_refuses(1602) || vx_code_refuses(1603) || vx_code_refuses(3010)) {
        con_print(L"BAD: the exit code of a refusal\r\n"); bad++;
    }
    for (i = 0; i < sizeof(quits) / sizeof(quits[0]); i++) {
        BOOL got = vx_closed_over_version(quits[i].gui, quits[i].read, quits[i].said, quits[i].other, quits[i].ran, quits[i].code);
        con_print(L"%s closed over the version: %d (want %d): %s\r\n", !got == !quits[i].want ? L"ok  " : L"BAD ", got, quits[i].want, quits[i].what);
        bad += !got != !quits[i].want;
    }
    for (i = 0; i < sizeof(olds) / sizeof(olds[0]); i++) {
        BOOL got = vx_refusal_older(olds[i].t);
        con_print(L"%s for older Windows: %d (want %d): %s\r\n", !got == !olds[i].want ? L"ok  " : L"BAD ", got, olds[i].want, olds[i].t);
        bad += !got != !olds[i].want;
    }
    for (i = 0; i < sizeof(picks) / sizeof(picks[0]); i++) {
        int got = vx_next_version(picks[i].now, 6, 4, picks[i].ten);
        con_print(L"%s crash window proposes %d (want %d): told %d%s\r\n", got == picks[i].want ? L"ok  " : L"BAD ", got, picks[i].want, picks[i].now, picks[i].ten ? L", made for Windows 10" : L"");
        bad += got != picks[i].want;
    }
    for (i = 0; i < sizeof(masks) / sizeof(masks[0]); i++) {
        WCHAR b[400];
        BOOL ok;
        vx_wcscpyn(b, masks[i].t, 400);
        vx_mask_private(b, own, 2);
        ok = !lstrcmpW(b, masks[i].want);
        vx_mask_private(b, own, 2);                                  /* (again: nothing more happens) */
        ok = ok && !lstrcmpW(b, masks[i].want);
        con_print(L"%s masked: %s\r\n", ok ? L"ok  " : L"BAD ", b);
        bad += !ok;
    }
    return bad ? 1 : 0;
}
