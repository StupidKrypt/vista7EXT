/* run.c - "Open with VistaExt" (Explorer's right-click menu on a program):
 *
 *   vxtray /run <program> [its arguments]
 *
 * VistaExt's service sets the program up (registers it, saves the
 * recommended settings unless there are some), then this starts it like a
 * double-click: as the user, without an administrator question of VistaExt's
 * own. Where the service is not there or may not (the user is no
 * administrator; a folder only administrators write to), VistaExt's window
 * does the same as administrator (vxcenter /run). */
#include "vxtray_int.h"
#include "../common/openwith.h"
#include "../common/change.h"
#define VX_ASK_GAMES
#include "../common/games.h"
#include <shellapi.h>

#define ANSWER_MS 120000             /* a whole scan of the programs may be running */

int start_program(const WCHAR *file, const WCHAR *args, const WCHAR *verb)
{
    SHELLEXECUTEINFOW se;
    int asked = verb ? 0 : marked_ask(file);
    if (asked < 0) return 0;
    vx_memset(&se, 0, sizeof(se));
    se.cbSize = sizeof(se);
    se.fMask = SEE_MASK_NOASYNC;               /* (this program ends right after) */
    if (asked) { se.fMask |= SEE_MASK_NOZONECHECKS; AllowSetForegroundWindow(ASFW_ANY); }
    se.lpVerb = verb;
    se.lpFile = file;
    se.lpParameters = args && args[0] ? args : NULL;
    se.nShow = SW_SHOWNORMAL;                  /* in the folder Explorer chose: a shortcut's "Start in" */
    return ShellExecuteExW(&se) || GetLastError() == ERROR_CANCELLED ? 0 : 1;
}

int start_file(void)
{
    int argc = 0;
    WCHAR **argv = CommandLineToArgvW(GetCommandLineW(), &argc), full[MAX_PATH];
    DWORD n;
    if (!argv || argc < 3 || !(n = GetFullPathNameW(argv[2], MAX_PATH, full, NULL)) || n >= MAX_PATH) return 2;
    return start_program(full, rest_of_line(3), NULL);
}

int run_with_vistaext(void)
{
    int argc = 0, code = -1;
    WCHAR **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    WCHAR full[MAX_PATH], req[MAX_PATH + 16], rep[256], win[MAX_PATH], *line;
    const WCHAR *args = rest_of_line(3);
    {
        DWORD n;
        if (!argv || argc < 3 || !(n = GetFullPathNameW(argv[2], MAX_PATH, full, NULL)) || n >= MAX_PATH) return 2;
    }
    if (!vx_ask_game(NULL, full)) return 2;
    vx_wcscpyn(req, L"OPENWITH ", MAX_PATH + 16);
    vx_wcscatn(req, full, MAX_PATH + 16);
    if (vx_pipe_call(req, rep, 256, ANSWER_MS, TRUE) && !vx_wcsnicmp(rep, L"open=", 5) && rep[5] >= '0' && rep[5] <= '9') {
        const WCHAR *p = rep + 5;
        code = 0;
        while (*p >= '0' && *p <= '9') code = code * 10 + (*p++ - '0');
    }
    switch (code) {
    case VXP_OPEN_READY:
        return start_program(full, args, NULL);
    case VXP_OPEN_NOT_PROGRAM: case VXP_OPEN_64BIT: case VXP_OPEN_WINDOWS: case VXP_OPEN_OFF: case VXP_OPEN_SAME_NAME:
        openwith_tell(code, full);
        return 2;
    }
    /* as administrator */
    vx_tool_path(L"vxcenter.exe", win);
    if (!(line = HeapAlloc(GetProcessHeap(), 0, (MAX_PATH + 20 + vx_wcslen(args)) * sizeof(WCHAR)))) return 1;
    wsprintfW(line, L"/run \"%s\" ", full);
    vx_wcscatn(line, args, MAX_PATH + 20 + vx_wcslen(args));
    code = start_program(win, line, L"runas");
    HeapFree(GetProcessHeap(), 0, line);
    return code;
}
