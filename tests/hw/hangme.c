/* hangme.c - for vxhang's test: a window whose thread waits for ever for an event, and a thread that works */
#include <windows.h>
static volatile LONG n;
static DWORD WINAPI busy(LPVOID p) { for (;;) n++; }
void mainCRTStartup(void)
{
    MSG m;
    HWND w = CreateWindowExW(0, L"STATIC", L"vx hang test", WS_VISIBLE | WS_OVERLAPPEDWINDOW, 50, 50, 300, 200, NULL, NULL, NULL, NULL);
    while (PeekMessageW(&m, w, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
    CreateThread(NULL, 0, busy, NULL, 0, NULL);
    WaitForSingleObject(CreateEventW(NULL, TRUE, FALSE, NULL), INFINITE);
}
