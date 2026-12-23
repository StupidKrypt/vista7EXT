/* Standard handles that are none (src/kernelvx/stdhandles.c). std.exe starts itself:
 * numbers that are not inherited, an event as standard output, good handles, a pipe. */
#include "../../src/common/vx.h"
#include "../../src/common/console.h"
#include "../../src/kernelvx/stdhandles.c"
static int g_bad;
static void ok(BOOL b, const WCHAR *what) { if (!b) g_bad++; con_print(L"  %s  %s\n", b ? L"ok  " : L"FAIL", what); }
static DWORD child(const WCHAR *arg, STARTUPINFOW *si)
{
    WCHAR me[MAX_PATH], line[MAX_PATH + 16];
    PROCESS_INFORMATION pi;
    DWORD code = 999;
    GetModuleFileNameW(NULL, me, MAX_PATH);
    wsprintfW(line, L"\"%s\" %s", me, arg);
    if (!CreateProcessW(me, line, NULL, NULL, TRUE, DETACHED_PROCESS, NULL, NULL, si, &pi)) return 998;
    if (WaitForSingleObject(pi.hProcess, 10000)) return 997;
    GetExitCodeProcess(pi.hProcess, &code);
    return code;
}
/* a bit per standard handle that is there: 1 in, 2 out, 4 error */
static int there(void) { return (GetStdHandle(STD_INPUT_HANDLE) != NULL) | (GetStdHandle(STD_OUTPUT_HANDLE) != NULL) << 1 | (GetStdHandle(STD_ERROR_HANDLE) != NULL) << 2; }
int wmain(int argc, WCHAR **argv)
{
    SECURITY_ATTRIBUTES in = { sizeof(in), NULL, TRUE };
    STARTUPINFOW si = { sizeof(si) }, us = { sizeof(us) };
    HANDLE nul, own, ev, r, w, was[3];
    DWORD n;
    int i;
    if (argc > 1) { std_handles(); return there(); }
    nul = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, 3, &in, OPEN_EXISTING, 0, NULL);
    ev = CreateEventW(&in, TRUE, FALSE, NULL);
    CreatePipe(&r, &w, &in, 0);
    us.dwFlags = STARTF_USESTDHANDLES;
    us.hStdInput = us.hStdOutput = us.hStdError = nul;
    ok(child(L"c", &us) == 7, L"files stay");
    us.hStdOutput = ev;
    ok(child(L"c", &us) == 5, L"an event as standard output is none");
    us.hStdOutput = w; us.hStdInput = r;
    ok(child(L"c", &us) == 7, L"pipes stay");
    for (i = 0; i < 40; i++) CreateEventW(NULL, FALSE, FALSE, NULL);     /* numbers the child does not reach */
    for (i = 0; i < 3; i++) {
        was[i] = GetStdHandle(STD_INPUT_HANDLE - i);
        own = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, 3, NULL, OPEN_EXISTING, 0, NULL);
        SetStdHandle(STD_INPUT_HANDLE - i, own);
    }
    n = child(L"c", &si);
    for (i = 0; i < 3; i++) SetStdHandle(STD_INPUT_HANDLE - i, was[i]);
    ok(n == 0, L"numbers of the parent's own handles are none");
    con_print(L"RESULT: %d passed, %d failed\n", 4 - g_bad, g_bad);
    return g_bad;
}
