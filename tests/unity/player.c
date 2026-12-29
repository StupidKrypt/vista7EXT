/* UnityPlayer.dll of the test: asks for ID3D11Device1 the way Unity 6 does - from inside a DLL of this name. */
#define COBJMACROS
#include <windows.h>
#include <initguid.h>
#include <d3d11_1.h>
static volatile LONG g_calls;
__declspec(dllexport) HRESULT ask(ID3D11Device *d, ID3D11Device1 **out) { *out = NULL; HRESULT hr = ID3D11Device_QueryInterface(d, &IID_ID3D11Device1, (void **)out); g_calls++; return hr; }   /* (a real call, not a jump) */
BOOL WINAPI DllMainCRTStartup(HINSTANCE h, DWORD r, LPVOID p) { return TRUE; }
