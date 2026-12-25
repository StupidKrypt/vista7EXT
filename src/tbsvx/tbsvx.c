/* tbx.dll - tbs companion for Windows Vista, 7 and 8 (the name may not be longer
 * than "tbs"). Added: Tbsi_GetDeviceInfo of Windows 8, which tells the version
 * of the PC's TPM. Vista and 7 only know TPM 1.2, so it is 1.2 if Windows can
 * open it, else Windows' own reason (TBS_E_TPM_NOT_FOUND on a PC without one).
 * Microsoft Learn: Tbsi_GetDeviceInfo, TPM_DEVICE_INFO, TBS return codes;
 * the numbers of TPM_VERSION_12 and _20 are tbs.h's (1 and 2). */
#include "../common/vx.h"

#define TPM_VERSION_12 1

typedef struct { UINT32 version; } TBS_CONTEXT_PARAMS_;

#if VX_OS < 602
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
#endif

/* Tbsi_Get_TCG_Log_Ex (Windows 10): the log of what was started, by kind. These Windows
 * give one, of the current session (Tbsi_Get_TCG_Log). After a clean start that is also the
 * log of the last clean start, but nothing says whether the PC was hibernated since: only
 * the current one is given, for the others the answer is that there is no such log. */
VX_EXPORT UINT32 WINAPI vx_Tbsi_Get_TCG_Log_Ex(UINT32 kind, BYTE *out, UINT32 *size)
{
    TBS_CONTEXT_PARAMS_ p = { TPM_VERSION_12 };
    struct { UINT32 version, flags; } p2 = { 2, 6 };          /* TBS_CONTEXT_PARAMS2: a TPM 1.2 or 2.0 (Windows 8) */
    PVOID ctx = NULL;
    UINT32 r;
    UINT32 (WINAPI *open)(const void *, PVOID *) = (void *)vx_native(L"tbs.dll", "Tbsi_Context_Create");
    UINT32 (WINAPI *close)(PVOID) = (void *)vx_native(L"tbs.dll", "Tbsip_Context_Close");
    UINT32 (WINAPI *log)(PVOID, BYTE *, UINT32 *) = (void *)vx_native(L"tbs.dll", "Tbsi_Get_TCG_Log");
    VX_TRACE("Tbsi_Get_TCG_Log_Ex");
    if (!size) return 0x80284003;                             /* TBS_E_INVALID_OUTPUT_POINTER */
    if (kind > 3) return (UINT32)TBS_E_BAD_PARAMETER;
    if (kind) return 0x80284011;                              /* TBS_E_NO_EVENT_LOG */
    if (!open || !close || !log) return (UINT32)TBS_E_TPM_NOT_FOUND;
    if ((r = open(&p, &ctx)) && (VX_OS < 602 || open(&p2, &ctx))) return r;
    r = log(ctx, out, size);
    close(ctx);
    return r;
}
