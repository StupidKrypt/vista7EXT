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
    if (len && !buf) return FALSE;
    while (len) {
        ULONG n = len > 0x10000000 ? 0x10000000 : (ULONG)len;
        if (!SystemFunction036(buf, n)) {
            /* Inside Chromium/Electron sandboxed children, SystemFunction036 may fail
             * trying to open \Device\KsecDD; fall back to BCryptGenRandom before aborting. */
            typedef LONG (WINAPI *bgr_fn)(PVOID, PUCHAR, ULONG, ULONG);
            static bgr_fn volatile p_bgr;
            static volatile LONG checked;
            if (!checked) {
                p_bgr = (bgr_fn)(void *)vx_native(L"bcrypt.dll", "BCryptGenRandom");
                InterlockedExchange(&checked, 1);
            }
            if (!p_bgr || p_bgr(NULL, buf, n, 2 /* BCRYPT_USE_SYSTEM_PREFERRED_RNG */) < 0)
                TerminateProcess(GetCurrentProcess(), 0xC0000001);
        }
        buf += n;
        len -= n;
    }
    return TRUE;
}
