/* dpvx.dll - stands in for Windows 8+'s dpapi.dll on Windows Vista and 7.
 *
 * Windows 8 split DPAPI (CryptProtectData, CryptUnprotectData, CryptProtectMemory,
 * CryptUnprotectMemory) out of crypt32.dll into dpapi.dll (keeping forwarders
 * in crypt32). Vista and 7 have all four natively in crypt32.dll; this small
 * private DLL delegates directly to crypt32.dll so modern binaries statically
 * importing dpapi.dll load cleanly. */
#include "../common/vx.h"
#include <wincrypt.h>

#if VX_OS < 602
VX_EXPORT BOOL WINAPI vx_CryptProtectData(DATA_BLOB *in, LPCWSTR desc, DATA_BLOB *ent, PVOID res,
                                          CRYPTPROTECT_PROMPTSTRUCT *prompt, DWORD flags, DATA_BLOB *out)
{
    return CryptProtectData(in, desc, ent, res, prompt, flags, out);
}

VX_EXPORT BOOL WINAPI vx_CryptUnprotectData(DATA_BLOB *in, LPWSTR *desc, DATA_BLOB *ent, PVOID res,
                                            CRYPTPROTECT_PROMPTSTRUCT *prompt, DWORD flags, DATA_BLOB *out)
{
    return CryptUnprotectData(in, desc, ent, res, prompt, flags, out);
}

VX_EXPORT BOOL WINAPI vx_CryptProtectMemory(LPVOID data, DWORD cb, DWORD flags)
{
    return CryptProtectMemory(data, cb, flags);
}

VX_EXPORT BOOL WINAPI vx_CryptUnprotectMemory(LPVOID data, DWORD cb, DWORD flags)
{
    return CryptUnprotectMemory(data, cb, flags);
}

VX_EXPORT BOOL WINAPI vx_CryptProtectDataNoUI(DATA_BLOB *in, LPCWSTR desc, DATA_BLOB *ent, PVOID res,
                                              CRYPTPROTECT_PROMPTSTRUCT *prompt, DWORD flags,
                                              const BYTE *pw, DWORD cb_pw, DATA_BLOB *out)
{
    if (pw && cb_pw) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
    return CryptProtectData(in, desc, ent, res, prompt, flags | CRYPTPROTECT_UI_FORBIDDEN, out);
}

VX_EXPORT BOOL WINAPI vx_CryptUnprotectDataNoUI(DATA_BLOB *in, LPWSTR *desc, DATA_BLOB *ent, PVOID res,
                                                CRYPTPROTECT_PROMPTSTRUCT *prompt, DWORD flags,
                                                const BYTE *pw, DWORD cb_pw, DATA_BLOB *out)
{
    if (pw && cb_pw) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
    return CryptUnprotectData(in, desc, ent, res, prompt, flags | CRYPTPROTECT_UI_FORBIDDEN, out);
}

VX_EXPORT BOOL WINAPI vx_CryptUpdateProtectedState(PSID old_sid, LPCWSTR pw, DWORD flags,
                                                   DWORD *failed, DWORD *succeeded)
{
    typedef BOOL (WINAPI *upd_fn)(PSID, LPCWSTR, DWORD, DWORD *, DWORD *);
    static upd_fn volatile p_upd;
    static volatile LONG init;
    if (!init) {
        p_upd = (upd_fn)(void *)vx_native(L"crypt32.dll", "CryptUpdateProtectedState");
        InterlockedExchange(&init, 1);
    }
    if (p_upd) return p_upd(old_sid, pw, flags, failed, succeeded);
    if (failed) *failed = 0;
    if (succeeded) *succeeded = 0;
    SetLastError(ERROR_NOT_SUPPORTED);
    return FALSE;
}
#endif
