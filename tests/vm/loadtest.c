/* loadtest <dll>... : loads each DLL the way a program loads a plug-in (Node
 * loads its modules like this) and says what came of it. */
#include "../../src/common/vx.h"
#include "../../src/common/console.h"

int wmain(int argc, WCHAR **argv)
{
    int i, bad = 0;
    LoadLibraryW(L"ffmpeg.dll");
    for (i = 1; i < argc; i++) {
        HMODULE m;
        SetLastError(0);
        m = LoadLibraryExW(argv[i], NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
        con_print(L"load %s: %s, error %u\r\n", argv[i], m ? L"ok" : L"FAILED", m ? 0 : GetLastError());
        if (!m) bad++;
    }
    return bad;
}
