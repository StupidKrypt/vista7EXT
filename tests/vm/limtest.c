/* limtest.exe: what Msftedit's RICHEDIT50W makes of its text limit when it is set
 * while there is text (for uservx's stream_in). */
#include "../../src/common/vx.h"
#include "../../src/common/console.h"
#include <richedit.h>
static DWORD CALLBACK feed(DWORD_PTR c, BYTE *b, LONG cb, LONG *done)
{
    static const char t[] = "{\\rtf1 abcd}";
    DWORD *pos = (DWORD *)c, i, n = sizeof(t) - 1 - *pos;
    if (n > (DWORD)cb) n = cb;
    for (i = 0; i < n; i++) b[i] = t[*pos + i];
    *pos += n; *done = n;
    return 0;
}
static HWND make(BOOL ro)
{
    HWND e = CreateWindowExW(0, L"RICHEDIT50W", L"", WS_POPUP | ES_MULTILINE, 0, 0, 300, 200, NULL, NULL, GetModuleHandleW(NULL), NULL);
    if (ro) SendMessageW(e, EM_SETREADONLY, TRUE, 0);
    return e;
}
static void fill(HWND e) { DWORD pos = 0; EDITSTREAM es = { (DWORD_PTR)&pos, 0, feed }; SendMessageW(e, EM_STREAMIN, SF_RTF, (LPARAM)&es); }
#define LIM(e) (int)SendMessageW(e, EM_GETLIMITTEXT, 0, 0)
int wmain(int argc, WCHAR **argv)
{
    static const int up[] = { 65536, 200000, 0x10000000, 0x7FFFFFFE }, down[] = { 100, 32767, 65536, 100000, 0x7FFFFFFE };
    int ro, i, k;
    LoadLibraryW(L"Msftedit.dll");
    for (ro = 0; ro < 2; ro++) for (i = 0; i < 4; i++) for (k = 0; k < 5; k++) {
        HWND e = make(ro);
        struct { DWORD flags; UINT cp; } gl = { 0x0A, 1200 };
        int a, b, c, d, n;
        SendMessageW(e, EM_EXLIMITTEXT, 0, up[i]); a = LIM(e);
        fill(e); b = LIM(e);
        n = (int)SendMessageW(e, EM_GETTEXTLENGTHEX, (WPARAM)&gl, 0); c = LIM(e);
        SendMessageW(e, EM_EXLIMITTEXT, 0, down[k]); d = LIM(e);
        con_print(L"read-only %d: up to %d, filled %d, length asked %d (%d), then set to %d: %d%s\r\n", ro, a, b, c, n, down[k], d, d == down[k] ? L"" : L"   <-- differs");
        DestroyWindow(e);
    }
    return 0;
}
