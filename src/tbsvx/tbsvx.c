/* tbx.dll - tbs companion for Windows Vista and 7 (the name may not be longer
 * than "tbs"). Added: Tbsi_GetDeviceInfo of Windows 8, which tells the version
 * of the PC's TPM. Vista and 7 only know TPM 1.2, so it is 1.2 if Windows can
 * open it, else Windows' own reason (TBS_E_TPM_NOT_FOUND on a PC without one).
 * Microsoft Learn: Tbsi_GetDeviceInfo, TPM_DEVICE_INFO, TBS return codes;
 * the numbers of TPM_VERSION_12 and _20 are tbs.h's (1 and 2). */
#include "../common/vx.h"

#define TPM_VERSION_12 1

typedef struct { UINT32 version; } TBS_CONTEXT_PARAMS_;

VX_EXPORT UINT32 WINAPI vx_Tbsi_GetDeviceInfo(UINT32 size, PVOID info)
{
    TBS_CONTEXT_PARAMS_ p = { TPM_VERSION_12 };
    PVOID ctx = NULL;
    UINT32 r, *out = info;
    UINT32 (WINAPI *open)(const TBS_CONTEXT_PARAMS_ *, PVOID *) = (void *)vx_native(L"tbs.dll", "Tbsi_Context_Create");
    UINT32 (WINAPI *close)(PVOID) = (void *)vx_native(L"tbs.dll", "Tbsip_Context_Close");
    VX_TRACE("Tbsi_GetDeviceInfo");
    if (!info || size < 4 * sizeof(UINT32)) return (UINT32)TBS_E_BAD_PARAMETER;
    if (!open || !close) return (UINT32)TBS_E_TPM_NOT_FOUND;
    if ((r = open(&p, &ctx))) return r;
    close(ctx);
    out[0] = out[1] = TPM_VERSION_12;                     /* structVersion, tpmVersion */
    out[2] = out[3] = 0;                                  /* (reserved) */
    return 0;
}

BOOL WINAPI DllMainCRTStartup(HINSTANCE h, DWORD r, LPVOID p)
{
    if (r == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(h);
        vx_pin((void *)DllMainCRTStartup);
    }
    return TRUE;
}
