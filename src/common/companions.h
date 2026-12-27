/* The Windows DLLs VistaExt stands in for, and its companion for each: one
 * list for vxload (imports), libvxpatch (which programs need VistaExt) and kernelvx
 * (GetProcAddress). Each user defines
 *     VX_COMPANION(dll, companion, numbers)
 * and expands VX_COMPANIONS. "numbers": the companion exports the original's
 * export numbers too (tools/gen.py, third_party/winexports/<dll>.ords), so
 * imports by number can be switched. kernelvx can't: it stands in for both
 * kernel32 and kernelbase, whose numbers differ. VX_ON_80: no numbers, and
 * a companion only on Windows 8.0 (vx_companion_here). VX_FEW:
 * only a few functions are added (VX_FEW_ADDED): a DLL is pointed at the
 * companion only if it imports one of them and the program brings no DLL of this
 * name itself (dbghelp); whoever asks with GetProcAddress gets Windows' answer.
 * VX_FEW_ASK: the same, but GetProcAddress finds the added functions too (.NET looks
 * up every function by name).
 * VX_OWN: a program with a dxgi.dll in its folder (DXVK, ReShade) gets that one, and
 * its d3d11.dll as well if both are there: DXVK's two work only with each other.
 * (A d3d11.dll alone, as ENB's, is called by the companion, which asks for the DLL by name.)
 *
 * Per Windows (build.sh: -DVX_OS): Vista has no bcryptprimitives.dll at all;
 * VistaExt has one (VX_NEWDLLS). Windows 7 has one without ProcessPrng, which
 * bcryptprimvx adds. Windows 8's has it.
 *
 * A companion's name is never longer than its DLL's (vxload renames imports
 * in place): dxgi -> dxvx, winhttp -> winhtvx, userenv ->
 * uenvvx, wintrust -> wintrvx, d3d11 -> d11vx, bcrypt -> bcryvx, dwrite -> dwrvx,
 * ncrypt -> ncryvx, gdi32 -> gdivx, tbs -> tbx (Windows 8's gdi32 lacks
 * nothing VistaExt has). These keep no export numbers (no list of them is kept). */
#ifndef VX_COMPANIONS_H
#define VX_COMPANIONS_H

#if VX_OS == 601
#define VX_COMPANION_BCRYPT VX_COMPANION(bcryptprimitives, bcryptprimvx, 1)
#else
#define VX_COMPANION_BCRYPT
#endif

/* Windows 8.0 has a shcore.dll without the DPI functions of 8.1: shcrvx adds
 * them and forwards the rest. Windows 8.1, which runs the same build, has a
 * complete one, and Vista and 7 have none (VX_NEWDLLS). */
#define VX_NUMBERS 1
#define VX_ON_80 2
#define VX_FEW 4
#define VX_ASK 8
#define VX_FEW_ASK 12      /* VX_FEW and VX_ASK */
#define VX_OWN 16
#define vx_companion_here(numbers) (!((numbers) & VX_ON_80) || VX_KUSER_NT_MINOR == 2)
#if VX_OS == 602
#define VX_COMPANION_SHCORE VX_COMPANION(shcore, shcrvx, VX_ON_80) VX_COMPANION(dcomp, dcvx, 0)
#define VX_NEWDLL_SHCORE
#else
#define VX_COMPANION_SHCORE
#define VX_NEWDLL_SHCORE VX_NEWDLL(shcore, shcrvx)
#endif

#if VX_OS < 602
#define VX_COMPANION_GDI VX_COMPANION(gdi32, gdivx, 0) VX_COMPANION(tbs, tbx, 0)
/* Windows 8 always has a Direct3D adapter, if only a software one (d2vx.c) */
#define VX_COMPANION_D2D VX_COMPANION(d2d1, d2vx, VX_NUMBERS)
/* Windows 8's Compression API (src/cabvx) */
#define VX_COMPANION_CABINET VX_COMPANION(cabinet, cabvx, VX_NUMBERS)
#else
#define VX_COMPANION_GDI VX_COMPANION(gdi32, gdivx, 0)
#define VX_COMPANION_D2D
#define VX_COMPANION_CABINET
#endif

/* Windows 8 moved most of ole32 into combase.dll, which programs also reach
 * through the API sets (LoadLibrary("api-ms-win-core-winrt-l1-1-0") is
 * combase): olevx stands in for both. Vista and 7 have none (VX_NEWDLLS). */
#if VX_OS >= 602
#define VX_COMPANION_COMBASE VX_COMPANION(combase, olevx, 0)
#else
#define VX_COMPANION_COMBASE
#endif
/* netapi32 -> netvx (all three: Windows 10's Azure AD join query), and so are
 * iphlpapi (Windows 10's hints on the connection) and secur32 (its
 * QueryContextAttributesEx),
 * uiautomationcore -> uiavx (all three: Windows 10's notification event, which
 * Qt 6 imports; on Vista and 7 also Windows 8's disconnect calls), and on
 * Vista and 7 powrprof -> powrvx and mmdevapi -> mmdvx (Windows 8's), and
 * crypt32 -> cryvx (all three: signatures of packages; on Vista and 7 a newer size).
 * Every name such a companion has that this Windows' DLL lacks must be in
 * VX_FEW_ADDED, or no program is sent to it (tools/fewcheck.py checks).
 * Chromium and Electron programs load these on demand (delay-load), and
 * whoever looks them up with GetProcAddress gets Windows' answer. */
#if VX_OS < 601
#define VX_FEW_NET VX_COMPANION(netapi32, netvx, VX_FEW) VX_COMPANION(iphlpapi, netvx, VX_FEW)
#else           /* (Vista's secur32 goes to svx) */
#define VX_FEW_NET VX_COMPANION(netapi32, netvx, VX_FEW) VX_COMPANION(iphlpapi, netvx, VX_FEW) VX_COMPANION(secur32, netvx, VX_FEW) \
                   VX_COMPANION(sspicli, netvx, VX_FEW)     /* (secur32's real place; .NET's msquic.dll names it) */
#endif
/* what the companions of all three add */
#define VX_FEW_ALL_ADDED "CryptQueryObject", "GetNetworkConnectivityHint", "GetNetworkConnectivityHintForInterface", "NotifyNetworkConnectivityHintChange", \
                         "GetDefaultCompartmentId", "GetIfEntry2Ex", "GetTcpStatisticsEx2", "GetUdpStatisticsEx2", \
                         "QueryContextAttributesExA", "QueryContextAttributesExW", \
                         "NetGetAadJoinInformation", "NetFreeAadJoinInformation", "UiaRaiseNotificationEvent", \
                         "UiaRaiseTextEditTextChangedEvent", "UiaRaiseChangesEvent", "UiaRaiseActiveTextPositionChangedEvent", \
                         "PowerRegisterForEffectivePowerModeNotifications", "PowerUnregisterFromEffectivePowerModeNotifications", \
                         "PowerGetActualOverlayScheme", "PowerGetEffectiveOverlayScheme", "PowerSetActiveOverlayScheme"
#define VX_FEW_SHLW_ADDED "PathFileExistsAndAttributesW", "GUIDFromStringW", "SHRegGetBoolValueFromHKCUHKLM", \
                          "SHRegGetValueFromHKCUHKLM", "SHUnicodeToAnsiCP"
/* dbghelp's of Windows 8 for functions built into others, on Vista and 7 */
#define VX_FEW_DBG_ADDED "SymAddrIncludeInlineTrace", "SymQueryInlineTrace", "SymCompareInlineTrace", "SymFromInlineContext", \
                         "SymFromInlineContextW", "SymGetLineFromInlineContext", "SymGetLineFromInlineContextW", \
                         "SymSetScopeFromInlineContext", "StackWalkEx", "SymEnumSymbolsEx", "SymEnumSymbolsExW"
/* the rest Windows 8 added on both */
#define VX_FEW_WIN8_ADDED "PowerIsSettingRangeDefined", "PowerSettingAccessCheckEx", "HttpPrepareUrl"
#if VX_OS < 601
/* svx (src/svx): Windows 7's functions of small DLLs, one companion for all of them.
 * They have no name in common; what a program does not use is not loaded. */
#define VX_FEW_SVX VX_COMPANION(secur32, svx, VX_FEW_ASK) VX_COMPANION(credui, svx, VX_FEW_ASK) VX_COMPANION(propsys, svx, VX_FEW_ASK) \
                   VX_COMPANION(wtsapi32, svx, VX_FEW_ASK) VX_COMPANION(wsdapi, svx, VX_FEW_ASK) VX_COMPANION(newdev, svx, VX_FEW_ASK) \
                   VX_COMPANION(tdh, svx, VX_FEW_ASK)
#define VX_FEW_SVX_ADDED \
    "DiUninstallDevice", "PSPropertyBag_Delete", "PSPropertyBag_ReadBOOL", "PSPropertyBag_ReadBSTR", \
    "PSPropertyBag_ReadDWORD", "PSPropertyBag_ReadGUID", "PSPropertyBag_ReadInt", "PSPropertyBag_ReadLONG", \
    "PSPropertyBag_ReadPOINTL", "PSPropertyBag_ReadPOINTS", "PSPropertyBag_ReadPropertyKey", "PSPropertyBag_ReadRECTL", \
    "PSPropertyBag_ReadSHORT", "PSPropertyBag_ReadStr", "PSPropertyBag_ReadStrAlloc", "PSPropertyBag_ReadStream", \
    "PSPropertyBag_ReadType", "PSPropertyBag_ReadULONGLONG", "PSPropertyBag_ReadUnknown", "PSPropertyBag_WriteBOOL", \
    "PSPropertyBag_WriteBSTR", "PSPropertyBag_WriteDWORD", "PSPropertyBag_WriteGUID", "PSPropertyBag_WriteInt", \
    "PSPropertyBag_WriteLONG", "PSPropertyBag_WritePOINTL", "PSPropertyBag_WritePOINTS", "PSPropertyBag_WritePropertyKey", \
    "PSPropertyBag_WriteRECTL", "PSPropertyBag_WriteSHORT", "PSPropertyBag_WriteStr", "PSPropertyBag_WriteStream", \
    "PSPropertyBag_WriteULONGLONG", "PSPropertyBag_WriteUnknown", "SspiCompareAuthIdentities", "SspiCopyAuthIdentity", \
    "SspiDecryptAuthIdentity", "SspiDecryptAuthIdentityEx", "SspiEncodeAuthIdentityAsStrings", \
    "SspiEncodeStringsAsAuthIdentity", "SspiEncryptAuthIdentity", "SspiEncryptAuthIdentityEx", "SspiExcludePackage", \
    "SspiFreeAuthIdentity", "SspiGetTargetHostName", "SspiIsAuthIdentityEncrypted", "SspiIsPromptingNeeded", \
    "SspiLocalFree", "SspiMarshalAuthIdentity", "SspiPrepareForCredRead", "SspiPrepareForCredWrite", \
    "SspiPromptForCredentialsA", "SspiPromptForCredentialsW", "SspiUnmarshalAuthIdentity", "SspiValidateAuthIdentity", \
    "SspiZeroAuthIdentity", "TdhFormatProperty", "WSDCreateDeviceHost2", "WSDCreateDeviceProxy2", \
    "WSDCreateDiscoveryProvider2", "WSDCreateDiscoveryPublisher2", "WSDUriDecode", "WSDUriEncode", \
    "WTSEnumerateListenersA", "WTSEnumerateListenersW", "WTSEnumerateProcessesExA", "WTSEnumerateProcessesExW", \
    "WTSEnumerateSessionsExA", "WTSEnumerateSessionsExW", "WTSFreeMemoryExA", "WTSFreeMemoryExW", \
    "WTSGetListenerSecurityA", "WTSGetListenerSecurityW", "WTSOpenServerExA", "WTSOpenServerExW", \
    "WTSQueryListenerConfigA", "WTSQueryListenerConfigW"
#define VX_COMPANIONS_FEW VX_FEW_SVX VX_COMPANION(dbghelp, dbghvx, VX_FEW) VX_COMPANION(httpapi, httpvx, VX_FEW) VX_COMPANION(shlwapi, shlwvx, VX_FEW) \
                          VX_COMPANION(uiautomationcore, uiavx, VX_FEW) VX_COMPANION(powrprof, powrvx, VX_FEW) VX_FEW_NET \
                          VX_COMPANION(mmdevapi, mmdvx, VX_FEW) VX_COMPANION(crypt32, cryvx, VX_FEW_ASK)
#define VX_FEW_ADDED { VX_FEW_DBG_ADDED, VX_FEW_WIN8_ADDED, "SymSetScopeFromAddr", "SymSetScopeFromIndex", "SymEnumTypesByName", "SymEnumTypesByNameW", "EnumerateLoadedModulesEx", "EnumerateLoadedModulesExW", \
                       "SHCreateThreadWithHandle", VX_FEW_SHLW_ADDED, \
                       "UiaDisconnectProvider", "UiaDisconnectAllProviders", \
                       "PowerRegisterSuspendResumeNotification", "PowerUnregisterSuspendResumeNotification", \
                       "PowerSettingRegisterNotification", "PowerSettingUnregisterNotification", "PowerDeterminePlatformRoleEx", \
                       VX_FEW_SVX_ADDED, "ActivateAudioInterfaceAsync", "CertCreateCertificateChainEngine", "CertSelectCertificateChains", "CertFreeCertificateChainList", "CryptExportPublicKeyInfoFromBCryptKeyHandle", VX_FEW_ALL_ADDED }
#elif VX_OS == 601
#define VX_COMPANIONS_FEW VX_COMPANION(dbghelp, dbghvx, VX_FEW) VX_COMPANION(httpapi, httpvx, VX_FEW) VX_COMPANION(shlwapi, shlwvx, VX_FEW) \
                          VX_COMPANION(uiautomationcore, uiavx, VX_FEW) VX_COMPANION(powrprof, powrvx, VX_FEW) VX_FEW_NET \
                          VX_COMPANION(mmdevapi, mmdvx, VX_FEW) VX_COMPANION(crypt32, cryvx, VX_FEW_ASK)
#define VX_FEW_ADDED { VX_FEW_DBG_ADDED, VX_FEW_WIN8_ADDED, VX_FEW_SHLW_ADDED, \
                       "UiaDisconnectProvider", "UiaDisconnectAllProviders", \
                       "PowerRegisterSuspendResumeNotification", "PowerUnregisterSuspendResumeNotification", \
                       "PowerDeterminePlatformRoleEx", "ActivateAudioInterfaceAsync", "CertCreateCertificateChainEngine", VX_FEW_ALL_ADDED }
#else
#define VX_COMPANIONS_FEW VX_COMPANION(uiautomationcore, uiavx, VX_FEW) VX_COMPANION(powrprof, powrvx, VX_FEW) VX_FEW_NET \
                          VX_COMPANION(tbs, tbx, VX_FEW) VX_COMPANION(crypt32, cryvx, VX_FEW_ASK)
#define VX_FEW_ADDED { "Tbsi_Get_TCG_Log_Ex", VX_FEW_ALL_ADDED }
#endif
/* Functions of a companion with few that programs also import by number: the
 * number newer Windows gives them, which means something else on this one
 * (mmdevapi's #17 is MMDeviceGetPolicyConfig on Vista, DllGetClassObject on 7).
 * No program made for them imports those by number. The Compression API's are here for
 * programs that load cabinet.dll on demand and ask by number. */
#if VX_OS < 602
#define VX_CAB_NUMBER(n, name) { "cabinet.dll", n, name, L"cabvx.dll" }        /* free on Vista and 7: theirs end at 24 */
#if VX_OS < 601    /* (wsock32's recv, which Windows 7 has with all its flags: src/ws2vx/ws2vx.c) */
#define VX_RECV_NUMBER { "wsock32.dll", 16, "recv", L"ws2vx.dll" },
#else
#define VX_RECV_NUMBER
#endif
#define VX_FEW_NUMBERS { VX_RECV_NUMBER { "mmdevapi.dll", 17, "ActivateAudioInterfaceAsync", L"mmdvx.dll" }, \
    VX_CAB_NUMBER(30, "CreateCompressor"), VX_CAB_NUMBER(31, "SetCompressorInformation"), VX_CAB_NUMBER(32, "QueryCompressorInformation"), \
    VX_CAB_NUMBER(33, "Compress"), VX_CAB_NUMBER(34, "ResetCompressor"), VX_CAB_NUMBER(35, "CloseCompressor"), \
    VX_CAB_NUMBER(40, "CreateDecompressor"), VX_CAB_NUMBER(41, "SetDecompressorInformation"), VX_CAB_NUMBER(42, "QueryDecompressorInformation"), \
    VX_CAB_NUMBER(43, "Decompress"), VX_CAB_NUMBER(44, "ResetDecompressor"), VX_CAB_NUMBER(45, "CloseDecompressor") }
#endif
#define VX_COMPANIONS \
    VX_COMPANIONS_FEW \
    VX_COMPANION_SHCORE \
    VX_COMPANION(kernel32,   kernelvx, 0) \
    VX_COMPANION(kernelbase, kernelvx, 0) \
    VX_COMPANION(user32,     uservx,   1) \
    VX_COMPANION(advapi32,   advapivx, 1) \
    VX_COMPANION(shell32,    shellvx,  1) \
    VX_COMPANION_BCRYPT \
    VX_COMPANION(ntdll,      ntvx,     1) \
    VX_COMPANION(ws2_32,     ws2vx,    1) \
    VX_COMPANION(cfgmgr32,   cfgmgrvx, 1) \
    VX_COMPANION(ole32,      olevx,    1) \
    VX_COMPANION_COMBASE \
    VX_COMPANION(version,    versvx,   1) \
    VX_COMPANION(msi,        mvx,      1) \
    VX_COMPANION(dwmapi,     dwmvx,    VX_NUMBERS) \
    VX_COMPANION(dxgi,       dxvx,     VX_OWN) \
    VX_COMPANION(d3d11,      d11vx,    VX_OWN) \
    VX_COMPANION(bcrypt,     bcryvx,   0) \
    VX_COMPANION(dwrite,     dwrvx,    0) \
    VX_COMPANION_D2D \
    VX_COMPANION_CABINET \
    VX_COMPANION_GDI \
    VX_COMPANION(dnsapi,     dnsvx,    0) \
    VX_COMPANION(winhttp,    winhtvx,  0) \
    VX_COMPANION(userenv,    uenvvx,   0) \
    VX_COMPANION(wintrust,   wintrvx,  0) \
    VX_COMPANION(ncrypt,     ncryvx,   0) \
    VX_COMPANION(mfplat,     mfpvx,    0) \
    VX_COMPANION(mf,         mx,       0) \
    VX_COMPANION(uxtheme,    uxtvx,    VX_NUMBERS)

/* DLLs Windows does not have (on this build's Windows), which VistaExt
 * provides under names of its own, so that programs VistaExt does not run
 * never see them: a program that looks for "shcore.dll" or "d3d12.dll" to
 * learn what Windows can do must find what Windows has, exactly as without
 * VistaExt. Programs VistaExt runs get them in place of the Windows name -
 * imports (vxload, vxpatch) and LoadLibrary/GetModuleHandle (kernelvx) -
 * only when Windows has no DLL of that name and the program does not ship
 * its own. Same rule as the companions: never a longer name.
 *     VX_NEWDLL(dll, private)                                              */
#if VX_OS < 601
/* (Vista has no kernelbase: kernelvx answers for it, also to LoadLibrary
 * and GetModuleHandle - Chromium looks functions up there by name. Nor
 * sspicli: Windows 7 moved secur32's functions there and left forwarders;
 * on Vista secur32 has them itself, and svx passes them on. Claude's Office 365 sign-in helper,
 * msalruntime.dll, imports GetUserNameExW from sspicli, 2026-12-05.) */
#define VX_NEWDLL_VISTA VX_NEWDLL(bcryptprimitives, bcryptprimvx) VX_NEWDLL(kernelbase, kernelvx) VX_NEWDLL(sspicli, svx) \
    VX_NEWDLL(sechost, svx) /* Windows 7 moved advapi32's service functions there */ \
    VX_NEWDLL(mfplay, mx) /* Windows 7's player: Zoom imports it (src/mx/mx.c) */
#else
#define VX_NEWDLL_VISTA
#endif
#if VX_OS < 602
#define VX_NEWDLL_COMBASE VX_NEWDLL(combase, combvx) VX_NEWDLL(dcomp, dcvx) VX_NEWDLL(xinput1_4, xinpvx) VX_NEWDLL(dpapi, dpvx) \
    VX_NEWDLL(websocket, websockvx) \
    VX_NEWDLL(rometadata, romvx) VX_NEWDLL(ninput, ninvx) VX_NEWDLL(xaudio2_8, xa2vx)
#else
#define VX_NEWDLL_COMBASE
#endif
#define VX_NEWDLLS \
    VX_NEWDLL_VISTA \
    VX_NEWDLL_COMBASE \
    VX_NEWDLL_SHCORE \
    VX_NEWDLL(d3d12,  d3dvx) \
    VX_NEWDLL(dxcore, dxcrvx) \
    VX_NEWDLL(atlthunk, atlvx) VX_NEWDLL(rtworkq, rtwqvx) VX_NEWDLL(mdmregistration, mdmvx) VX_NEWDLL(wldp, wlvx) /* 8.1's */ \
    VX_NEWDLL(coremessaging, olevx) /* Windows 10's CreateDispatcherQueueController (src/olevx/olevx.c) */ \
    VX_NEWDLL(xaudio2_9, xa2vx)     /* Windows 10's XAudio2: games' sound (src/xa2vx/xa2vx.c) */ \
    VX_NEWDLL(dbgcore, dbgcvx)      /* Windows 10's crash dumps: Neovim's own dbghelp.dll passes them on to it (src/dbgcvx/dbgcvx.c) */ \
    VX_NEWDLL(icuuc,  icuvx)        /* Windows 10's ICU: Qt 6.11+ (src/icuuc/icuuc.c) */

#endif
