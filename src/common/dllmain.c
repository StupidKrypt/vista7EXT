/* dllmain.c - the start of a companion DLL that has nothing to do there but to
 * stay loaded: programs keep the addresses of its functions. From the library, so
 * only a DLL without a DllMainCRTStartup of its own gets it. */
#include "vx.h"

BOOL WINAPI DllMainCRTStartup(HINSTANCE h, DWORD reason, LPVOID reserved)
{
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(h);
        vx_trace_init();
        vx_pin((void *)DllMainCRTStartup);
    }
    return TRUE;
}
