/* refusaltest - which words say "this Windows is too old" (src/common/refusal.h).
 * vx_refusal_asks: 10 or 11 (that Windows named), VX_ASKS_NEWER (a newer one
 * than this, none of those named: VistaExt's reported version), 0 (not a
 * refusal). Exit 0 if every case matches. */
#include <windows.h>
#include "../../src/common/vx.h"
#include "../../src/common/console.h"
#include "../../src/common/refusal.h"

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
    unsigned i;
    int bad = 0;
    (void)argc; (void)argv;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        int got = vx_refusal_asks(cases[i].t);
        con_print(L"%s %d (want %d): %s\r\n", got == cases[i].want ? L"ok  " : L"BAD ", got, cases[i].want, cases[i].t);
        bad += got != cases[i].want;
    }
    for (i = 0; i < sizeof(quits) / sizeof(quits[0]); i++) {
        BOOL got = vx_closed_over_version(quits[i].gui, quits[i].read, quits[i].said, quits[i].other, quits[i].ran, quits[i].code);
        con_print(L"%s closed over the version: %d (want %d): %s\r\n", !got == !quits[i].want ? L"ok  " : L"BAD ", got, quits[i].want, quits[i].what);
        bad += !got != !quits[i].want;
    }
    return bad ? 1 : 0;
}
