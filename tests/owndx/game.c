/* imports what a Direct3D 11 game does; never run */
#include <windows.h>
__declspec(dllimport) long __stdcall CreateDXGIFactory1(void *, void **);
__declspec(dllimport) long __stdcall D3D11CreateDevice(void *, int, void *, unsigned, void *, unsigned, unsigned, void *, void *, void *);
void __stdcall start(void) { void *p; ExitProcess(CreateDXGIFactory1(0, &p) + D3D11CreateDevice(0, 0, 0, 0, 0, 0, 0, 0, 0, 0)); }
