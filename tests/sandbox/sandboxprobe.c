/* sandboxprobe.dll (sandboxtest.c): needs a function of Windows 10 1607 from kernel32 */
#include <windows.h>
__declspec(dllimport) HRESULT WINAPI SetThreadDescription(HANDLE, PCWSTR);
__declspec(dllexport) HRESULT WINAPI probe(void) { return SetThreadDescription((HANDLE)(LONG_PTR)-2 /* this thread */, L"probe"); }
BOOL WINAPI DllMainCRTStartup(HINSTANCE i, DWORD r, LPVOID p) { (void)i; (void)r; (void)p; return TRUE; }
