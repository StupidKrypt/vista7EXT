/* vxapi.dll - every API set ("api-ms-win-core-synch-l1-2-0.dll") in one DLL.
 *
 * An API set is a name for a group of functions; the DLL that has them differs
 * from Windows to Windows. Windows 7 and later know their own sets, Vista none
 * at all, and newer programs use sets none of the three has. For a program
 * VistaExt runs, every set's name leads here: vxload points its imports here,
 * kernelvx answers LoadLibrary. On Windows 7 and later an API set is also just
 * another name for a DLL with far more functions than the set has.
 *
 * The exports are generated (tools/gen.py apisets): each function of each set
 * VistaExt knows, forwarded to the companion or Windows DLL that has it, and
 * each set's own name, so that this file is also the list of the sets. */
#include "../common/vx.h"

const char vx_apiset = 0;               /* what the names of the sets stand for */

BOOL WINAPI DllMainCRTStartup(HINSTANCE h, DWORD reason, LPVOID reserved)
{
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(h);
        vx_pin((void *)DllMainCRTStartup);
    }
    return TRUE;
}
