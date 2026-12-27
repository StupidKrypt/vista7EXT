/* refuses.exe <file>...: does VistaExt see beforehand that this setup will refuse this Windows (vxp_asks_for_ten)? */
#include "../../src/vxpatch/patchlib.h"
#include "../../src/common/console.h"
int wmain(int argc, WCHAR **argv)
{
    WCHAR says[200];
    int i;
    for (i = 1; i < argc; i++) {
        const WCHAR *n = argv[i], *p;
        BOOL yes = vxp_asks_for_ten(argv[i], says, 200);
        for (p = n; *p; p++) if (*p == '\\') n = p + 1;
        con_print(L"%s|%s|%s\r\n", n, yes ? L"yes" : L"no", says);
    }
    return 0;
}
