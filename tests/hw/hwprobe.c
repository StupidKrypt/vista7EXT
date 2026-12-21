/* hwprobe - a program for tests/hw/run.sh to watch: "stay" opens a window and
 * runs until it is closed, "exit3" ends with code 3, "crash" crashes. */
#include <windows.h>

static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_DESTROY) PostQuitMessage(0);
    return DefWindowProcW(w, m, wp, lp);
}

void start(void)
{
    const WCHAR *c = GetCommandLineW();
    WNDCLASSW wc = { 0 };
    MSG msg;
    if (*c == '"') { for (c++; *c && *c != '"'; c++) ; if (*c) c++; }
    else while (*c && *c != ' ') c++;
    while (*c == ' ') c++;
    if (c[0] == 'e') ExitProcess(3);
    if (c[0] == 'c') *(volatile int *)0 = 1;
    wc.lpfnWndProc = proc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.lpszClassName = L"hwprobe";
    RegisterClassW(&wc);
    ShowWindow(CreateWindowW(L"hwprobe", L"hwprobe window", WS_OVERLAPPEDWINDOW, 0, 0, 200, 100, NULL, NULL, wc.hInstance, NULL), SW_SHOWNOACTIVATE);
    while (GetMessageW(&msg, NULL, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    ExitProcess(0);
}
