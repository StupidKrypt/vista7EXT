/* a window of Chromium's class, one plain colour */
#include <windows.h>
static LRESULT CALLBACK wp(HWND h, UINT m, WPARAM w, LPARAM l)
{ if (m == WM_PAINT) { PAINTSTRUCT p; RECT r; HBRUSH b = CreateSolidBrush(RGB(200, 160, 20)); BeginPaint(h, &p); GetClientRect(h, &r); FillRect(p.hdc, &r, b); EndPaint(h, &p); return 0; }
  return DefWindowProcW(h, m, w, l); }
void start(void)
{ WNDCLASSW c = {0}; MSG m; c.lpfnWndProc = wp; c.lpszClassName = L"Chrome_WidgetWin_1"; c.hInstance = GetModuleHandleW(NULL); RegisterClassW(&c);
  ShowWindow(CreateWindowW(c.lpszClassName, L"VxChrome", WS_OVERLAPPEDWINDOW, 900, 500, 320, 240, 0, 0, c.hInstance, 0), SW_SHOW);
  while (GetMessageW(&m, 0, 0, 0)) DispatchMessageW(&m); }
