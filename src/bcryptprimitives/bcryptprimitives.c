/* bcryptprimitives.dll for Windows Vista, which has none, and the companion of
 * Windows 7's, which lacks ProcessPrng; both are called bcryptprimvx.dll. (Windows
 * 8's has it.) Rust's standard library and Chromium 120+ get random numbers from
 * ProcessPrng. RtlGenRandom (advapi32!SystemFunction036) is the same system CSPRNG,
 * behind CryptGenRandom. */
#include "../common/vx.h"

BOOLEAN WINAPI SystemFunction036(PVOID buf, ULONG len);

VX_EXPORT BOOL WINAPI vx_ProcessPrng(PBYTE buf, SIZE_T len)
{
    VX_TRACE("ProcessPrng");
    while (len) {
        ULONG n = len > 0x10000000 ? 0x10000000 : (ULONG)len;
        if (!SystemFunction036(buf, n)) {
            /* ProcessPrng is documented to never fail; there is no safe
             * fallback for missing randomness, so stop the process. */
            TerminateProcess(GetCurrentProcess(), 0xC0000001);
        }
        buf += n;
        len -= n;
    }
    return TRUE;
}
