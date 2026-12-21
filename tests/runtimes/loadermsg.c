/* loadermsg - vxauto's reading of the loader's "can't start" box
 * (src/vxauto/loadermsg.h). Prints one line per case and exits 0 if all
 * match. loadermsg <system folder> 1|0: the folder has the runtime copies
 * (1) or not (0). */
#include <windows.h>
#include "../../src/common/vx.h"
#include "../../src/common/companions.h"
#include "../../src/common/console.h"
#include "../../src/vxauto/loadermsg.h"

int wmain(int argc, WCHAR **argv)
{
    BOOL copies = argc > 2 && argv[2][0] == '1';
    static const struct { const WCHAR *text; int with, without; } cases[] = {
        { L"The program can't start because vcruntime140_1.dll is missing from your computer.", 1, 0 },
        { L"This application has failed to start because MSVCP140_ATOMIC_WAIT.dll was not found.", 1, 0 },
        { L"This application has failed to start because d3dcompiler_47.dll was not found.", 1, 0 },
        { L"The program can't start because someprogramdll.dll is missing from your computer.", 0, 0 },
        { L"The program can't start because dcomp.dll is missing from your computer.", 1, 1 },
    };
    unsigned i;
    int bad = 0;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        int want = copies ? cases[i].with : cases[i].without, got = argc > 2 && loader_needs_us_in(cases[i].text, argv[1]) ? 1 : 0;
        con_print(L"%s %d (want %d): %s\r\n", got == want ? L"ok  " : L"BAD ", got, want, cases[i].text);
        bad += got != want;
    }
    return bad ? 1 : 0;
}
