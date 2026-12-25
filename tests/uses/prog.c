/* A program for tests/uses/run.sh: it needs functions at its start and on demand, looks others up by name,
 * and names a Windows Runtime class and a DLL. It is only looked at, never started. */
#include <windows.h>
__declspec(dllimport) void WINAPI VxTestNoSuchFunction(void);                    /* no Windows has it */
__declspec(dllimport) BOOL WINAPI SetThreadErrorMode(DWORD, LPDWORD);              /* 7: VistaExt's on Vista */
__declspec(dllimport) BOOL WINAPI CallEnclave(void *, void *, BOOL, void **);    /* 10: vxno.dll's */
const char g_named[] = "GetDpiForWindow\0ClosePseudoConsole\0SetThreadDescription\0NotAWindowsFunction\0Sleep";
const WCHAR g_class[] = L"Windows.UI.Notifications.ToastNotificationManager";
const WCHAR g_ours[] = L"Windows.UI.ViewManagement.UISettings";
const WCHAR g_dll[] = L"cldapi.dll";
void start(void)
{
    volatile const void *keep[4] = { g_named, g_class, g_ours, g_dll };
    (void)keep;
    SetThreadErrorMode(1, NULL);
    VxTestNoSuchFunction();
    CallEnclave(NULL, NULL, FALSE, NULL);
    ExitProcess(GetTickCount());
}
