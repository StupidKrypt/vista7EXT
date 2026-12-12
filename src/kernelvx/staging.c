/* kernelvx - Windows 10's API-set query and feature staging.
 *
 * IsApiSetImplemented (Windows 10, KernelBase; api-ms-win-core-apiquery-l2-1-0):
 * imported at start by Microsoft's Windows App SDK DLLs (Firefox ships them),
 * VS Code's Copilot module and Epic's D3D12Core.dll, which therefore did not
 * load on Windows 8.1 and older. The answer is VistaExt's one for both API-set
 * queries (src/common/apiquery.c).
 *
 * Feature staging (Windows 10 1607, SHCore; api-ms-win-core-featurestaging-l1-1-0
 * and -l1-1-1): how Windows turns its own features on in stages. The Windows
 * App SDK's CoreMessagingXP.dll imports them. Microsoft Learn documents the
 * signatures, "for infrastructure use only". These Windows stage nothing: every
 * feature is in its default state (FEATURE_ENABLED_STATE_DEFAULT), with no
 * variant; usage and errors are not recorded; a subscription gets a handle and
 * no notification ever comes, because nothing ever changes. */
#include "../common/vx.h"

VX_EXPORT BOOL WINAPI vx_IsApiSetImplemented(PCSTR contract)
{
    VX_TRACE("IsApiSetImplemented");
    WCHAR w[128];
    SIZE_T n;
    if (!contract) return FALSE;
    for (n = 0; contract[n] && n < 127; n++) {
        if ((unsigned char)contract[n] >= 128) return FALSE;
        w[n] = (BYTE)contract[n];
    }
    if (contract[n]) return FALSE;
    return vx_apiset_present(w, n);
}

VX_EXPORT int WINAPI vx_GetFeatureEnabledState(UINT32 feature, int change_time)
{
    VX_TRACE("GetFeatureEnabledState");
    return 0;                                           /* FEATURE_ENABLED_STATE_DEFAULT */
}

VX_EXPORT UINT32 WINAPI vx_GetFeatureVariant(UINT32 feature, int change_time, UINT32 *payload, BOOL *has_notification)
{
    VX_TRACE("GetFeatureVariant");
    if (payload) *payload = 0;
    if (has_notification) *has_notification = FALSE;
    return 0;
}

VX_EXPORT void WINAPI vx_RecordFeatureUsage(UINT32 feature, UINT32 kind, UINT32 addend, PCSTR origin)
{
    VX_TRACE("RecordFeatureUsage");
}

VX_EXPORT void WINAPI vx_RecordFeatureError(UINT32 feature, const void *error)
{
    VX_TRACE("RecordFeatureError");
}

static const char g_subscription = 0;                  /* the one handle every subscription gets */

VX_EXPORT void WINAPI vx_SubscribeFeatureStateChangeNotification(PVOID *subscription, PVOID callback, PVOID context)
{
    VX_TRACE("SubscribeFeatureStateChangeNotification");
    if (subscription) *subscription = (PVOID)&g_subscription;
}

VX_EXPORT void WINAPI vx_UnsubscribeFeatureStateChangeNotification(PVOID subscription)
{
    VX_TRACE("UnsubscribeFeatureStateChangeNotification");
}
