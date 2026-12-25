/* romvx.dll - rometadata.dll for Windows Vista and 7 (8 has one).
 *
 * Its one function gives a reader for .NET and Windows Runtime metadata (.winmd files).
 * Windows 8 took it out of the .NET Framework into a DLL of its own; before, mscoree.dll
 * has the same function (MetaDataGetDispenser, Microsoft Learn), and both of these
 * Windows come with a .NET Framework that has the reader. */
#include "../common/vx.h"

VX_EXPORT HRESULT WINAPI vx_MetaDataGetDispenser(REFGUID cls, REFGUID iid, PVOID *out)
{
    HRESULT (WINAPI *f)(REFGUID, REFGUID, PVOID *) = (void *)vx_native(L"mscoree.dll", "MetaDataGetDispenser");
    VX_TRACE("MetaDataGetDispenser");
    if (!out) return E_INVALIDARG;
    *out = NULL;
    return f ? f(cls, iid, out) : CLASS_E_CLASSNOTAVAILABLE;
}
