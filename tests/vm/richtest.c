/* richtest.exe <file.rtf>...: Windows' rich edit control (Msftedit.dll,
 * RICHEDIT50W) as the Rockstar Games Launcher's installer uses it for its terms:
 * create, EM_SETREADONLY, EM_LIMITTEXT 0, EM_STREAMIN of an RTF file. Each step's
 * result; exit code = the number of files that did not load. */
#include "../../src/common/vx.h"
#include "../../src/common/console.h"
#include <richedit.h>

typedef struct { const BYTE *p; DWORD size, pos; DWORD calls; } mem;

static DWORD CALLBACK feed(DWORD_PTR cookie, BYTE *buf, LONG cb, LONG *done)
{
    mem *m = (mem *)cookie;
    DWORD n = m->size - m->pos, i;
    if (n > (DWORD)cb) n = cb;
    for (i = 0; i < n; i++) buf[i] = m->p[m->pos + i];
    m->pos += n;
    m->calls++;
    *done = n;
    return 0;
}

static LRESULT CALLBACK parent_proc(HWND w, UINT m, WPARAM a, LPARAM b) { return DefWindowProcW(w, m, a, b); }

static int one(HWND parent, HINSTANCE inst, const WCHAR *path, int limit_mode)
{
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    DWORD size, got = 0, le;
    BYTE *b;
    HWND e;
    LRESULT ro, chars;
    int limit_now;
    EDITSTREAM es;
    mem m;
    if (f == INVALID_HANDLE_VALUE) { con_print(L"%s: cannot open (%d)\r\n", path, GetLastError()); return 1; }
    size = GetFileSize(f, NULL);
    b = VirtualAlloc(NULL, size + 1, MEM_COMMIT, PAGE_READWRITE);
    ReadFile(f, b, size, &got, NULL);
    CloseHandle(f);
    SetLastError(0);
    e = CreateWindowExW(0, L"RICHEDIT50W", L"", 0x4021000F, 10, 10, 600, 300, parent, (HMENU)100, inst, NULL);
    le = GetLastError();
    if (!e) { con_print(L"%s: CreateWindowEx failed, error %d\r\n", path, le); return 1; }
    ro = SendMessageW(e, EM_SETREADONLY, TRUE, 0);
    SendMessageW(e, EM_SETBKGNDCOLOR, 0, 0x181818);
    SendMessageW(e, EM_SETEVENTMASK, 0, ENM_LINK);
    SendMessageW(e, EM_AUTOURLDETECT, TRUE, 0);
    if (limit_mode == 0) SendMessageW(e, EM_LIMITTEXT, 0, 0);
    if (limit_mode == 1) SendMessageW(e, EM_EXLIMITTEXT, 0, 0x7FFFFFFE);
    m.p = b; m.size = got; m.pos = 0; m.calls = 0;
    es.dwCookie = (DWORD_PTR)&m; es.dwError = 0; es.pfnCallback = feed;
    chars = SendMessageW(e, EM_STREAMIN, SF_RTF, (LPARAM)&es);
    limit_now = (int)SendMessageW(e, EM_GETLIMITTEXT, 0, 0);
    con_print(L"%s limit=%s: window yes, read-only %d, streamed chars %d, error %d, file %d of %d bytes in %d calls, text length %d, limit now %d\r\n",
              path, limit_mode == 0 ? L"0" : limit_mode == 1 ? L"max" : L"default", (int)ro, (int)chars, (int)es.dwError, (int)m.pos, (int)m.size,
              (int)m.calls, GetWindowTextLengthW(e), limit_now);
    DestroyWindow(e);
    VirtualFree(b, 0, MEM_RELEASE);
    if (limit_mode == 1 && limit_now != 0x7FFFFFFE) { con_print(L"%s: the program's own limit was changed\r\n", path); return 1; }
    return ro && chars && !es.dwError ? 0 : 1;
}

int wmain(int argc, WCHAR **argv)
{
    HINSTANCE inst = GetModuleHandleW(NULL);
    HMODULE rich = LoadLibraryW(L"Msftedit.dll");
    WNDCLASSW wc = {0};
    HWND p;
    int i, bad = 0;
    con_print(L"Msftedit.dll %s\r\n", rich ? L"loaded" : L"NOT loaded");
    wc.lpfnWndProc = parent_proc; wc.hInstance = inst; wc.lpszClassName = L"richtest";
    RegisterClassW(&wc);
    p = CreateWindowExW(0, L"richtest", L"richtest", WS_OVERLAPPEDWINDOW, 0, 0, 700, 400, NULL, NULL, inst, NULL);
    for (i = 1; i < argc; i++) {
        bad += one(p, inst, argv[i], 0);
        bad += one(p, inst, argv[i], 1);
        one(p, inst, argv[i], 2);
    }
    con_print(L"RICHTEST %d file(s), %d did not load as the installer loads them\r\n", argc - 1, bad);
    return bad;
}
