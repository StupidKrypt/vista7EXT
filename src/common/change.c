/* change.c - changing VistaExt's settings (see change.h).
 *
 * The service makes the change for an administrator without a question. It is
 * not there in Safe Mode or where VistaExt was installed without it, and a
 * standard user may not ask it: then vxauto.exe does it, as administrator
 * (Windows asks). */
#include "change.h"
#include "diag.h"
#include <shellapi.h>
#include <objbase.h>

/* (putting back what an earlier VistaExt changed can take minutes) */
#define CHANGE_TIMEOUT 600000

void vx_tool_path(const WCHAR *file, WCHAR *out)
{
    SIZE_T n;
    GetModuleFileNameW(NULL, out, MAX_PATH);
    n = vx_wcslen(out);
    while (n && out[n - 1] != '\\') n--;
    out[n] = 0;
    vx_wcscatn(out, file, MAX_PATH);
}

BOOL vx_is_elevated(void)
{
    TOKEN_ELEVATION e = { 0 };
    DWORD n = 0;
    HANDLE t;
    BOOL ok = OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t);
    if (!ok) return FALSE;
    ok = GetTokenInformation(t, TokenElevation, &e, sizeof(e), &n) && e.TokenIsElevated;
    CloseHandle(t);
    return ok;
}

int vx_run_elevated(HWND owner, const WCHAR *exe, const WCHAR *args, DWORD timeout, DWORD *code)
{
    SHELLEXECUTEINFOW se;
    WCHAR path[MAX_PATH];
    DWORD wait;
    vx_tool_path(exe, path);
    vx_memset(&se, 0, sizeof(se));
    se.cbSize = sizeof(se);
    se.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI;
    se.hwnd = owner;
    se.lpVerb = L"runas";
    se.lpFile = path;
    se.lpParameters = args;
    se.nShow = SW_HIDE;
    *code = 1;
    HRESULT hr_co = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);       /* (ShellExecuteEx may need it) */
    if (!ShellExecuteExW(&se)) {
        DWORD e = GetLastError();
        if (SUCCEEDED(hr_co)) CoUninitialize();
        return e == ERROR_CANCELLED ? CHANGE_CANCELLED : CHANGE_FAILED;
    }
    if (SUCCEEDED(hr_co)) CoUninitialize();
    if (!se.hProcess) return CHANGE_FAILED;
    wait = WaitForSingleObject(se.hProcess, timeout);
    GetExitCodeProcess(se.hProcess, code);
    CloseHandle(se.hProcess);
    return wait == WAIT_OBJECT_0 ? CHANGE_DONE : CHANGE_RUNNING;
}

int vx_change(HWND owner, const WCHAR *req, const WCHAR *args)
{
    WCHAR rep[512];
    DWORD code;
    int how;
    if (vx_pipe_call(req, rep, 512, CHANGE_TIMEOUT, FALSE) && vx_wcsnicmp(rep, L"error=", 6)) return CHANGE_DONE;
    how = vx_run_elevated(owner, L"vxauto.exe", args, CHANGE_TIMEOUT, &code);
    return how == CHANGE_DONE && code != 0 && code != 3 /* done, Windows must restart */ ? CHANGE_FAILED : how;
}
