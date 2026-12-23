/* gdivx - the D3DKMT functions of newer graphics kernels (Windows 7's to 11's).
 *
 * gdi32 only hands these to the kernel's graphics part (dxgkrnl), so what an
 * old kernel does not know cannot be added: shared resources behind NT
 * handles, keyed mutexes, hardware queues, GPU virtual addresses. Direct3D
 * layers import them all the same (DXVK 2.7 a dozen of them, to share
 * textures) and work without: they have to be there, and they say
 * STATUS_NOT_SUPPORTED. Nothing here pretends to be a newer driver.
 * The few that are an older function with something added are passed on.
 *
 * Number of arguments: one structure each (Microsoft Learn, d3dkmthk.h); for
 * x86 checked against the "ret" of Windows 10's and 11's win32u.dll. Where
 * Windows has a function itself, its own is used (tools/gen.py leaves these
 * out; the Windows 8 build looks once more, as 8.1 has some that 8 lacks). */
#include "../common/vx.h"

#define NOT_SUPPORTED ((LONG)0xC00000BBL)      /* STATUS_NOT_SUPPORTED */
#define BAD_PARAMETER ((LONG)0xC000000DL)

typedef LONG (WINAPI *kmt1)(void *);

#if VX_OS >= 602
static LONG newer(const char *name, void *arg)
{
    kmt1 own = (kmt1)(void *)vx_native(L"gdi32.dll", name);
    return own ? own(arg) : NOT_SUPPORTED;
}
#define REFUSED(name) \
    VX_EXPORT LONG WINAPI vx_D3DKMT##name(void *arg) { VX_TRACE("D3DKMT" #name ": this kernel's own, or none"); return newer("D3DKMT" #name, arg); }
#else
#define REFUSED(name) \
    VX_EXPORT LONG WINAPI vx_D3DKMT##name(void *arg) { VX_TRACE("D3DKMT" #name ": not in this kernel"); (void)arg; return NOT_SUPPORTED; }
#endif

/* Windows 7 */
REFUSED(AcquireKeyedMutex) REFUSED(CheckSharedResourceAccess) REFUSED(CheckVidPnExclusiveOwnership)
REFUSED(ConfigureSharedResource) REFUSED(CreateAllocation2) REFUSED(CreateKeyedMutex) REFUSED(CreateSynchronizationObject2)
REFUSED(DestroyKeyedMutex) REFUSED(GetOverlayState) REFUSED(OpenKeyedMutex) REFUSED(OpenResource2) REFUSED(OpenSynchronizationObject)
REFUSED(ReleaseKeyedMutex) REFUSED(SignalSynchronizationObject2) REFUSED(WaitForSynchronizationObject2)
/* Windows 8 */
REFUSED(AcquireKeyedMutex2) REFUSED(CreateKeyedMutex2) REFUSED(CreateOutputDupl) REFUSED(DestroyOutputDupl)
REFUSED(GetContextInProcessSchedulingPriority) REFUSED(GetSharedResourceAdapterLuid) REFUSED(OfferAllocations) REFUSED(OpenKeyedMutex2)
REFUSED(OpenNtHandleFromName) REFUSED(OpenResourceFromNtHandle) REFUSED(OpenSyncObjectFromNtHandle) REFUSED(OutputDuplGetFrameInfo)
REFUSED(OutputDuplGetMetaData) REFUSED(OutputDuplGetPointerShapeData) REFUSED(OutputDuplPresent) REFUSED(OutputDuplReleaseFrame)
REFUSED(PinDirectFlipResources) REFUSED(QueryRemoteVidPnSourceFromGdiDisplayName) REFUSED(QueryResourceInfoFromNtHandle)
REFUSED(ReclaimAllocations) REFUSED(ReleaseKeyedMutex2) REFUSED(SetContextInProcessSchedulingPriority) REFUSED(SetStereoEnabled)
REFUSED(UnpinDirectFlipResources)
/* Windows 8.1 */
REFUSED(CacheHybridQueryValue) REFUSED(CheckMultiPlaneOverlaySupport) REFUSED(GetCachedHybridQueryValue) REFUSED(PresentMultiPlaneOverlay)
/* Windows 10 and 11 */
REFUSED(AbandonSwapChain) REFUSED(AcquireSwapChain) REFUSED(AddSurfaceToSwapChain) REFUSED(AdjustFullscreenGamma)
REFUSED(ChangeVideoMemoryReservation) REFUSED(CheckMultiPlaneOverlaySupport2) REFUSED(CheckMultiPlaneOverlaySupport3)
REFUSED(CreateBundleObject) REFUSED(CreateContextVirtual) REFUSED(CreateHwContext) REFUSED(CreateHwQueue) REFUSED(CreateNativeFence)
REFUSED(CreatePagingQueue) REFUSED(CreateProtectedSession) REFUSED(CreateSwapChain) REFUSED(DestroyHwContext) REFUSED(DestroyHwQueue)
REFUSED(DestroyPagingQueue) REFUSED(DestroyProtectedSession) REFUSED(Evict) REFUSED(ExtractBundleObject) REFUSED(FlushHeapTransitions)
REFUSED(FreeGpuVirtualAddress) REFUSED(GetAllocationPriority) REFUSED(GetDWMVerticalBlankEvent) REFUSED(GetMemoryBudgetTarget)
REFUSED(GetPostCompositionCaps) REFUSED(GetProcessDeviceRemovalSupport) REFUSED(GetProcessSchedulingPriorityBand)
REFUSED(GetResourcePresentPrivateDriverData) REFUSED(GetSetSwapChainMetadata) REFUSED(GetYieldPercentage) REFUSED(InvalidateCache)
REFUSED(Lock2) REFUSED(MakeResident) REFUSED(MapGpuVirtualAddress) REFUSED(MarkDeviceAsError) REFUSED(OpenBundleObjectNtHandleFromName)
REFUSED(OpenKeyedMutexFromNtHandle) REFUSED(OpenNativeFenceFromNtHandle) REFUSED(OpenProtectedSessionFromNtHandle) REFUSED(OpenSwapChain)
REFUSED(OpenSyncObjectFromNtHandle2) REFUSED(OpenSyncObjectNtHandleFromName) REFUSED(PresentMultiPlaneOverlay2)
REFUSED(PresentMultiPlaneOverlay3) REFUSED(PresentRedirected) REFUSED(QueryClockCalibration) REFUSED(QueryFSEBlock)
REFUSED(QueryProcessOfferInfo) REFUSED(QueryProtectedSessionInfoFromNtHandle) REFUSED(QueryProtectedSessionStatus)
REFUSED(QueryVidPnExclusiveOwnership) REFUSED(QueryVideoMemoryInfo) REFUSED(ReclaimAllocations2) REFUSED(RegisterTrimNotification)
REFUSED(ReleaseSwapChain) REFUSED(RemoveSurfaceFromSwapChain) REFUSED(ReserveGpuVirtualAddress) REFUSED(SetFSEBlock)
REFUSED(SetHwProtectionTeardownRecovery) REFUSED(SetMemoryBudgetTarget) REFUSED(SetMonitorColorSpaceTransform)
REFUSED(SetProcessDeviceRemovalSupport) REFUSED(SetProcessSchedulingPriorityBand) REFUSED(SetStablePowerState)
REFUSED(SetSyncRefreshCountWaitTarget) REFUSED(SetVidPnSourceHwProtection) REFUSED(SetYieldPercentage)
REFUSED(SignalSynchronizationObjectFromCpu) REFUSED(SignalSynchronizationObjectFromGpu) REFUSED(SignalSynchronizationObjectFromGpu2)
REFUSED(SubmitCommand) REFUSED(SubmitCommandToHwQueue) REFUSED(SubmitPresentBltToHwQueue) REFUSED(SubmitPresentToHwQueue)
REFUSED(SubmitSignalSyncObjectsToHwQueue) REFUSED(SubmitWaitForSyncObjectsToHwQueue) REFUSED(TrimProcessCommitment)
REFUSED(UnOrderedPresentSwapChain) REFUSED(Unlock2) REFUSED(UnregisterTrimNotification) REFUSED(UpdateAllocationProperty)
REFUSED(UpdateGpuVirtualAddress) REFUSED(WaitForSynchronizationObjectFromCpu) REFUSED(WaitForSynchronizationObjectFromGpu)

/* the ones with more than one argument */
#if VX_OS < 601
VX_EXPORT LONG WINAPI vx_D3DKMTGetPresentQueueEvent(UINT adapter, HANDLE *event)
{
    VX_TRACE("D3DKMTGetPresentQueueEvent: not in this kernel");
    if (event) *event = NULL;
    return NOT_SUPPORTED;
}
#endif
#if VX_OS < 602
VX_EXPORT LONG WINAPI vx_D3DKMTShareObjects(UINT n, const UINT *objects, void *attributes, DWORD access, HANDLE *nt)
{
    VX_TRACE("D3DKMTShareObjects: not in this kernel");
    if (nt) *nt = NULL;
    return NOT_SUPPORTED;
}
#endif

/* Windows' own older function (in no import library here); all take one pointer */
static LONG windows(const char *name, const void *arg)
{
    LONG (WINAPI *f)(const void *) = (LONG (WINAPI *)(const void *))(void *)GetProcAddress(GetModuleHandleW(L"gdi32.dll"), name);
    return f ? f(arg) : NOT_SUPPORTED;
}

/* ---- an older function with something added ------------------------------------ */
#if VX_OS < 602
/* D3DKMTWaitForVerticalBlankEvent2 (Windows 8): also wakes for other objects */
typedef struct { UINT hAdapter, hDevice, VidPnSourceId; } vblank;
typedef struct { UINT hAdapter, hDevice, VidPnSourceId, NumObjects; HANDLE ObjectHandleArray[8]; } vblank2;

VX_EXPORT LONG WINAPI vx_D3DKMTWaitForVerticalBlankEvent2(const vblank2 *w)
{
    vblank v;
    VX_TRACE("D3DKMTWaitForVerticalBlankEvent2");
    if (!w || w->NumObjects > 8) return BAD_PARAMETER;
    if (w->NumObjects) return NOT_SUPPORTED;
    v.hAdapter = w->hAdapter;
    v.hDevice = w->hDevice;
    v.VidPnSourceId = w->VidPnSourceId;
    return windows("D3DKMTWaitForVerticalBlankEvent", &v);
}

/* D3DKMTSetVidPnSourceOwner1 (Windows 8): with flags; none of them exists here */
typedef struct { UINT hDevice; const void *pType; const UINT *pVidPnSourceId; UINT VidPnSourceCount; } owner0;
typedef struct { owner0 Version0; UINT Flags; } owner1;

VX_EXPORT LONG WINAPI vx_D3DKMTSetVidPnSourceOwner1(const owner1 *o)
{
    VX_TRACE("D3DKMTSetVidPnSourceOwner1");
    if (!o) return BAD_PARAMETER;
    if (o->Flags) return NOT_SUPPORTED;
    return windows("D3DKMTSetVidPnSourceOwner", &o->Version0);
}
#endif

/* D3DKMTDestroyAllocation2 (Windows 10): with flags about when; "at once, when
 * nothing uses it" is what the older one does */
typedef struct { UINT hDevice, hResource; const UINT *phAllocationList; UINT AllocationCount; } destroy1;
typedef struct { UINT hDevice, hResource; const UINT *phAllocationList; UINT AllocationCount, Flags; } destroy2;

VX_EXPORT LONG WINAPI vx_D3DKMTDestroyAllocation2(const destroy2 *d)
{
    destroy1 o;
    VX_TRACE("D3DKMTDestroyAllocation2");
    if (!d) return BAD_PARAMETER;
    if (d->Flags & ~3u) return NOT_SUPPORTED;       /* AssumeNotInUse, SynchronousDestroy: hints */
    o.hDevice = d->hDevice;
    o.hResource = d->hResource;
    o.phAllocationList = d->phAllocationList;
    o.AllocationCount = d->AllocationCount;
    return windows("D3DKMTDestroyAllocation", &o);
}

/* D3DKMTEnumAdapters3 (Windows 11): EnumAdapters2 that can also list cards that
 * only compute or only display; these Windows know neither kind. */
typedef struct { ULONGLONG Filter; ULONG NumAdapters; void *pAdapters; } enum3;
typedef struct { ULONG NumAdapters; void *pAdapters; } enum2;
LONG WINAPI vx_D3DKMTEnumAdapters2(enum2 *);

VX_EXPORT LONG WINAPI vx_D3DKMTEnumAdapters3(enum3 *e)
{
    enum2 o;
    LONG st;
    VX_TRACE("D3DKMTEnumAdapters3");
    if (!e) return BAD_PARAMETER;
    o.NumAdapters = e->NumAdapters;
    o.pAdapters = e->pAdapters;
    st = vx_D3DKMTEnumAdapters2(&o);
    e->NumAdapters = o.NumAdapters;
    return st;
}
