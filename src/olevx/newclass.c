/* newclass.c - classes that Windows 8 has under a second number, on Vista and 7.
 *
 * Since Windows 8 there are two classes for WIC's imaging factory, and two for
 * its PNG decoder. The new ones differ in one thing: the decoder makes a colour
 * context from a picture's gAMA and cHRM chunks. A program built with the SDK of
 * Windows 8 or later asks for the new class wherever its source says
 * CLSID_WICImagingFactory (Microsoft Learn, "What's New in WIC": the name "is
 * #defined to CLSID_WICImagingFactory2"), also when all it wants is the
 * interface every Windows has. Vista does not have that class, nor does 7
 * without KB2670838 (its number is not in their windowscodecs.dll), and few
 * programs try the old one then: the Rockstar Games Launcher 1.0.111 ends with
 * "failed to initialize!". OBS, Edge, Firefox, Thunderbird and Zoom hold the
 * same pair of class and interface.
 *
 * Here the old class answers when Windows says that it has no such class.
 * IWICImagingFactory2 is not among what it answers for: its one function needs
 * Direct2D 1.1, which these Windows lack too. Who asks for it gets Windows'
 * "no such class", which programs that can do without it look for (DirectXTK's
 * WICTextureLoader). */
#include "../common/vx.h"

#if VX_OS < 602
#include <objbase.h>
#include "olevx_int.h"

const CLSID *older_class(REFCLSID clsid, HRESULT hr)
{
    static const struct { CLSID cls, old; } two[] = {
        /* CLSID_WICImagingFactory2, CLSID_WICImagingFactory1 (wincodec.h) */
        { { 0x317d06e8, 0x5f24, 0x433d, { 0xbd, 0xf7, 0x79, 0xce, 0x68, 0xd8, 0xab, 0xc2 } },
          { 0xcacaf262, 0x9370, 0x4615, { 0xa1, 0x3b, 0x9f, 0x55, 0x39, 0xda, 0x4c, 0x0a } } },
        /* CLSID_WICPngDecoder2, CLSID_WICPngDecoder1 */
        { { 0xe018945b, 0xaa86, 0x4008, { 0x9b, 0xd4, 0x67, 0x77, 0xa1, 0xe4, 0x0c, 0x11 } },
          { 0x389ea17b, 0x5078, 0x4cde, { 0xb6, 0xef, 0x25, 0xc1, 0x51, 0x75, 0xc7, 0x51 } } },
    };
    unsigned i;
    if (hr != REGDB_E_CLASSNOTREG || !clsid) return NULL;
    for (i = 0; i < sizeof(two) / sizeof(two[0]); i++)
        if (IsEqualCLSID(clsid, &two[i].cls)) return &two[i].old;
    return NULL;
}
#endif
