/* dbghvx.dll - dbghelp companion for Windows Vista: four functions of Windows 7's.
 *
 * Crash helpers that programs bring along import them (mgwhelp.dll, in GIMP and
 * others), and then the program does not start. Many programs have a newer
 * dbghelp.dll of their own: that one is used, and this never loaded
 * (companions.h, VX_FEW).
 *
 * dbghelp.h; Microsoft Learn, SymSetContext: the context is set by the
 * instruction's address, and setting the same one again "fails" without an error. */
#include "../common/vx.h"
#include <dbghelp.h>

VX_EXPORT BOOL WINAPI vx_SymSetScopeFromAddr(HANDLE process, ULONG64 address)
{
    IMAGEHLP_STACK_FRAME f;
    VX_TRACE("SymSetScopeFromAddr");
    vx_memset(&f, 0, sizeof(f));
    f.InstructionOffset = address;
    SetLastError(ERROR_SUCCESS);
    return SymSetContext(process, &f, NULL) || GetLastError() == ERROR_SUCCESS;
}

VX_EXPORT BOOL WINAPI vx_SymSetScopeFromIndex(HANDLE process, ULONG64 base, DWORD index)
{
    SYMBOL_INFO s;
    VX_TRACE("SymSetScopeFromIndex");
    vx_memset(&s, 0, sizeof(s));
    s.SizeOfStruct = sizeof(s);
    s.MaxNameLen = 1;
    return SymFromIndex(process, base, index, &s) && vx_SymSetScopeFromAddr(process, s.Address);
}

VX_EXPORT BOOL WINAPI vx_EnumerateLoadedModulesEx(HANDLE process, PENUMLOADED_MODULES_CALLBACK64 cb, PVOID ctx)
{
    VX_TRACE("EnumerateLoadedModulesEx");
    return EnumerateLoadedModules64(process, cb, ctx);
}

VX_EXPORT BOOL WINAPI vx_EnumerateLoadedModulesExW(HANDLE process, PENUMLOADED_MODULES_CALLBACKW64 cb, PVOID ctx)
{
    VX_TRACE("EnumerateLoadedModulesExW");
    return EnumerateLoadedModulesW64(process, cb, ctx);
}
