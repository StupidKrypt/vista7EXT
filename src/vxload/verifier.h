/* verifier.h - what a verifier provider gives Windows (vxload's own, and that of
 * Windows' verifier.dll). Not in any header of Microsoft's; the same on Vista, 7 and 8. */
#ifndef VX_VERIFIER_H
#define VX_VERIFIER_H
typedef struct { const char *name; PVOID old_addr, new_addr; } vrf_thunk;
typedef struct { PWCHAR name; ULONG flags; PVOID addr; vrf_thunk *thunks; } vrf_dll;
typedef struct {
    ULONG Length;
    vrf_dll *ProviderDlls;
    PVOID ProviderDllLoadCallback;
    PVOID ProviderDllUnloadCallback;
    PWSTR VerifierImage;
    ULONG VerifierFlags;
    ULONG VerifierDebug;
    PVOID RtlpGetStackTraceAddress;
    PVOID RtlpDebugPageHeapCreate;
    PVOID RtlpDebugPageHeapDestroy;
    PVOID ProviderNtdllHeapFreeCallback;
} vrf_provider;
#endif
