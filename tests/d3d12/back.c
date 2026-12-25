/* stands in for a Direct3D 12 made by others: D3D12CreateDevice answers ANSWER (0x887A0004: this PC's card cannot) */
#include <windows.h>
#ifndef NONE
__declspec(dllexport) HRESULT WINAPI D3D12CreateDevice(IUnknown *a, int level, REFIID iid, void **dev) { if (dev) *dev = NULL; return (HRESULT)ANSWER; }
#endif
BOOL WINAPI start(HINSTANCE h, DWORD r, LPVOID p) { return TRUE; }
