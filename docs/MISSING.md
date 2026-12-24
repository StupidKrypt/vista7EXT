# What VistaExt lacks

Functions of newer Windows that are missing with VistaExt installed, measured on real Windows with `vxctl lacks`, and in how many of the sample programs their name is found. Most programs ask for such a function by name and go on without it.

| Windows | missing, from newer Windows | missing, first Windows not documented |
|---|---|---|
| vista | 1416 | 899 |
| 7 | 785 | 804 |
| 8 | 500 | 693 |
| 8.1 | 438 | 675 |

## A file of a program does not load without it

| Function | DLL | Since | Missing on | Programs |
|---|---|---|---|---|
| `D3DCompile` | d3dcompiler_47.dll | ? | vista | obs, obs33, powershell, sharex, shotcut, ubisoft, wezterm, zoom |
| `D3DCreateBlob` | d3dcompiler_47.dll | ? | vista | obs, obs33 |
| `D3DCompileFromFile` | d3dcompiler_47.dll | ? | vista | vscode, wezterm |
| `D3DReflect` | d3dcompiler_47.dll | ? | vista | vscode, wezterm |
| `QueryContextAttributesExW` | secur32.dll | ? | vista, 7, 8, 8.1 | powershell, sharex |
| `MFTranscodeGetAudioOutputAvailableTypes` | mf.dll | Windows 7 | vista | zoom |
| `MetaDataGetDispenser` | rometadata.dll | Windows 8 | vista, 7 | firefox |
| `MFCreateAggregateSource` | mf.dll | Windows 7 | vista | shotcut |
| `MFCreateTranscodeProfile` | mf.dll | Windows 7 | vista | zoom |
| `MFCreateTranscodeTopology` | mf.dll | Windows 7 | vista | zoom |
| `MFPCreateMediaPlayer` | mfplay.dll | Windows 7 | vista | zoom |
| `COLORS` | strmbase.dll | ? | vista, 7, 8, 8.1 | gitportable |
| `EnclaveGetEnclaveInformation` | vertdll.dll | Windows 10 (16299) | vista, 7, 8, 8.1 | edge-x64 |
| `EnclaveSealData` | vertdll.dll | Windows 10 (16299) | vista, 7, 8, 8.1 | edge-x64 |
| `EnclaveUnsealData` | vertdll.dll | Windows 10 (16299) | vista, 7, 8, 8.1 | edge-x64 |
| `WSManPluginOperationComplete` | wsmsvc.dll | Windows 7 | vista | powershell |

## Used by the sample programs

| Programs | Function | DLL | Since | Missing on | What for |
|---|---|---|---|---|---|
| 3 | `MFTranscodeGetAudioOutputAvailableTypes` | mf.dll | Windows 7 | vista | Video and sound (Media Foundation) |
| 3 | `MetaDataGetDispenser` | rometadata.dll | Windows 8 | vista, 7 | Other |
| 2 | `MFCreateAggregateSource` | mf.dll | Windows 7 | vista | Video and sound (Media Foundation) |
| 2 | `MFCreateTranscodeProfile` | mf.dll | Windows 7 | vista | Video and sound (Media Foundation) |
| 2 | `MFCreateTranscodeTopology` | mf.dll | Windows 7 | vista | Video and sound (Media Foundation) |
| 2 | `MFPCreateMediaPlayer` | mfplay.dll | Windows 7 | vista | Video and sound (Media Foundation) |
| 1 | `EnclaveGetEnclaveInformation` | vertdll.dll | Windows 10 (16299) | vista, 7, 8, 8.1 | Other |
| 1 | `EnclaveSealData` | vertdll.dll | Windows 10 (16299) | vista, 7, 8, 8.1 | Other |
| 1 | `EnclaveUnsealData` | vertdll.dll | Windows 10 (16299) | vista, 7, 8, 8.1 | Other |
| 1 | `WSManPluginOperationComplete` | wsmsvc.dll | Windows 7 | vista | Other |
| 22 | `D3DDisassemble11Trace` | d3d11sdklayers.dll | Windows 8 | vista, 7, 8, 8.1 | Direct3D 11 graphics |
| 21 | `Decompress` | cabinet.dll | Windows 8 | vista, 7 | Other |
| 20 | `GetNetworkConnectivityHint` | iphlpapi.dll | Windows 10 (19041) | vista, 7, 8, 8.1 | Network |
| 20 | `WebSocketReceive` | websocket.dll | Windows 8 | vista, 7 | Web access |
| 20 | `WebSocketSend` | websocket.dll | Windows 8 | vista, 7 | Web access |
| 19 | `DMLCreateDevice1` | directml.dll | Windows 10 (20348) | vista, 7, 8, 8.1 | Machine learning |
| 18 | `AddPackageDependency` | api-ms-win-appmodel-runtime-l1-1-7.dll | Windows 11 | vista, 7, 8, 8.1 | Store apps (packages) |
| 17 | `TryCreatePackageDependency` | api-ms-win-appmodel-runtime-l1-1-7.dll | Windows 11 | vista, 7, 8, 8.1 | Store apps (packages) |
| 15 | `DeletePackageDependency` | api-ms-win-appmodel-runtime-l1-1-7.dll | Windows 11 | vista, 7, 8, 8.1 | Store apps (packages) |
| 15 | `DXGIDisableVBlankVirtualization` | dxgi.dll | Windows 11 | vista, 7, 8, 8.1 | Graphics card and screens (DXGI) |
| 14 | `Compress` | cabinet.dll | Windows 8 | vista, 7 | Other |
| 13 | `DXGIGetDebugInterface` | dxgidebug.dll | Windows 8 | vista, 7, 8, 8.1 | Graphics card and screens (DXGI) |
| 11 | `AtlThunk_AllocateData` | atlthunk.dll | Windows 10 | vista, 7, 8 | Other |
| 11 | `AtlThunk_DataToCode` | atlthunk.dll | Windows 10 | vista, 7, 8 | Other |
| 11 | `AtlThunk_FreeData` | atlthunk.dll | Windows 10 | vista, 7, 8 | Other |
| 11 | `AtlThunk_InitData` | atlthunk.dll | Windows 10 | vista, 7, 8 | Other |
| 9 | `IsDeviceRegisteredWithManagement` | mdmregistration.dll | Windows 8.1 | vista, 7, 8 | Other |
| 8 | `MFCreateCameraControlMonitor` | mfsensorgroup.dll | Windows 11 | vista, 7, 8, 8.1 | Video and sound (Media Foundation) |
| 5 | `SspiFreeAuthIdentity` | sspicli.dll | Windows 7 | vista | Other |
| 4 | `BuildIoRingCancelRequest` | api-ms-win-core-ioring-l1-1-2.dll | Windows 11 | vista, 7, 8, 8.1 | Fast file access (IoRing) |
| 4 | `BuildIoRingReadFile` | api-ms-win-core-ioring-l1-1-2.dll | Windows 11 | vista, 7, 8, 8.1 | Fast file access (IoRing) |
| 4 | `CloseIoRing` | api-ms-win-core-ioring-l1-1-2.dll | Windows 11 | vista, 7, 8, 8.1 | Fast file access (IoRing) |
| 4 | `CreateIoRing` | api-ms-win-core-ioring-l1-1-2.dll | Windows 11 | vista, 7, 8, 8.1 | Fast file access (IoRing) |
| 4 | `GetIoRingInfo` | api-ms-win-core-ioring-l1-1-2.dll | Windows 11 | vista, 7, 8, 8.1 | Fast file access (IoRing) |
| 4 | `PopIoRingCompletion` | api-ms-win-core-ioring-l1-1-2.dll | Windows 11 | vista, 7, 8, 8.1 | Fast file access (IoRing) |
| 4 | `QueryIoRingCapabilities` | api-ms-win-core-ioring-l1-1-2.dll | Windows 11 | vista, 7, 8, 8.1 | Fast file access (IoRing) |
| 4 | `SetIoRingCompletionEvent` | api-ms-win-core-ioring-l1-1-2.dll | Windows 11 | vista, 7, 8, 8.1 | Fast file access (IoRing) |
| 4 | `SubmitIoRing` | api-ms-win-core-ioring-l1-1-2.dll | Windows 11 | vista, 7, 8, 8.1 | Fast file access (IoRing) |
| 4 | `SymAddSourceStreamA` | dbghelp.dll | Windows 10 (20348) | vista | Errors and debugging |
| 4 | `DMLCreateDevice` | directml.dll | Windows 10 | vista, 7, 8, 8.1 | Machine learning |
| 4 | `CreateUmsCompletionList` | kernel32.dll | Windows 7 | vista | Windows' basic functions |
| 4 | `CreateUmsThreadContext` | kernel32.dll | Windows 7 | vista | Windows' basic functions |
| 4 | `DeleteUmsCompletionList` | kernel32.dll | Windows 7 | vista | Windows' basic functions |
| 4 | `DeleteUmsThreadContext` | kernel32.dll | Windows 7 | vista | Windows' basic functions |
| 4 | `DequeueUmsCompletionListItems` | kernel32.dll | Windows 7 | vista | Windows' basic functions |
| 4 | `EnterUmsSchedulingMode` | kernel32.dll | Windows 7 | vista | Windows' basic functions |
| 4 | `ExecuteUmsThread` | kernel32.dll | Windows 7 | vista | Windows' basic functions |
| 4 | `GetCurrentUmsThread` | kernel32.dll | Windows 7 | vista | Windows' basic functions |
| 4 | `GetNextUmsListItem` | kernel32.dll | Windows 7 | vista | Windows' basic functions |
| 4 | `GetUmsCompletionListEvent` | kernel32.dll | Windows 7 | vista | Windows' basic functions |
| 4 | `QueryUmsThreadInformation` | kernel32.dll | Windows 7 | vista | Windows' basic functions |
| 4 | `QueueUserAPC2` | kernel32.dll | Windows 11 | vista, 7, 8, 8.1 | Programs and threads |
| 4 | `SetUmsThreadInformation` | kernel32.dll | Windows 7 | vista | Windows' basic functions |
| 4 | `UmsThreadYield` | kernel32.dll | Windows 7 | vista | Windows' basic functions |
| 4 | `BufferPointerPacketsInteractionContext` | ninput.dll | Windows 8 | vista, 7 | Touch and pen |
| 4 | `CreateInteractionContext` | ninput.dll | Windows 8 | vista, 7 | Touch and pen |
| 4 | `DestroyInteractionContext` | ninput.dll | Windows 8 | vista, 7 | Touch and pen |
| 4 | `ProcessBufferedPacketsInteractionContext` | ninput.dll | Windows 8 | vista, 7 | Touch and pen |
| 4 | `RegisterOutputCallbackInteractionContext` | ninput.dll | Windows 8 | vista, 7 | Touch and pen |
| 4 | `SetInteractionConfigurationInteractionContext` | ninput.dll | Windows 8 | vista, 7 | Touch and pen |
| 4 | `SetPropertyInteractionContext` | ninput.dll | Windows 8 | vista, 7 | Touch and pen |
| 3 | `Wow64GetThreadSelectorEntry` | kernel32.dll | Windows 7 | vista | Windows' basic functions |
| 3 | `MFCreateSensorGroup` | mfsensorgroup.dll | Windows 10 (14393) | vista, 7, 8, 8.1 | Video and sound (Media Foundation) |
| 3 | `SspiEncodeStringsAsAuthIdentity` | sspicli.dll | Windows 7 | vista | Other |
| 3 | `WldpQueryWindowsLockdownMode` | wldp.dll | Windows 10 (17134) | vista, 7, 8, 8.1 | Virus scanner |
| 2 | `AmsiInitialize` | amsi.dll | Windows 10 | vista, 7, 8, 8.1 | Virus scanner |
| 2 | `AmsiScanBuffer` | amsi.dll | Windows 10 | vista, 7, 8, 8.1 | Virus scanner |
| 2 | `GetDeveloperDriveEnablementState` | api-ms-win-core-sysinfo-l1-2-6.dll | Windows 11 | vista, 7, 8, 8.1 | Asking about this PC |
| 2 | `CreateCompressor` | cabinet.dll | Windows 8 | vista, 7 | Other |
| 2 | `CreateDecompressor` | cabinet.dll | Windows 8 | vista, 7 | Other |
| 2 | `GetActivationFactory` | combase.dll | Windows 8 | vista, 7, 8, 8.1 | Windows components (COM, Windows Runtime) |
| 2 | `SspiPromptForCredentialsW` | credui.dll | Windows 7 | vista | Rights and accounts |
| 2 | `ProtectFileToEnterpriseIdentity` | efswrt.dll | Windows 10 | vista, 7, 8, 8.1 | Other |
| 2 | `NetworkIsolationGetEnterpriseIdAsync` | firewallapi.dll | Windows 10 | vista, 7, 8, 8.1 | Network |
| 2 | `NetworkIsolationGetEnterpriseIdClose` | firewallapi.dll | Windows 10 | vista, 7, 8, 8.1 | Network |
| 2 | `CreateFileFromAppW` | kernel32.dll | Windows 10 (17134) | vista, 7, 8, 8.1 | Files and folders |
| 2 | `FindFirstFileExFromAppW` | kernel32.dll | Windows 10 (17134) | vista, 7, 8, 8.1 | Files and folders |
| 2 | `GetFileAttributesExFromAppW` | kernel32.dll | Windows 10 (17134) | vista, 7, 8, 8.1 | Files and folders |
| 2 | `GetPackagePathByFullName2` | kernelbase.dll | Windows 10 | vista, 7, 8, 8.1 | Store apps (packages) |
| 2 | `CreateResourceIndexer` | mrmsupport.dll | Windows 10 | vista, 7, 8, 8.1 | Other |
| 2 | `IndexFilePath` | mrmsupport.dll | Windows 10 | vista, 7, 8, 8.1 | Other |
| 2 | `GetInteractionConfigurationInteractionContext` | ninput.dll | Windows 8 | vista, 7 | Touch and pen |
| 2 | `GetMouseWheelParameterInteractionContext` | ninput.dll | Windows 8 | vista, 7 | Touch and pen |
| 2 | `GetPropertyInteractionContext` | ninput.dll | Windows 8 | vista, 7 | Touch and pen |
| 2 | `GetStateInteractionContext` | ninput.dll | Windows 8 | vista, 7 | Touch and pen |
| 2 | `SetCrossSlideParametersInteractionContext` | ninput.dll | Windows 8 | vista, 7 | Touch and pen |
| 2 | `SetInertiaParameterInteractionContext` | ninput.dll | Windows 8 | vista, 7 | Touch and pen |
| 2 | `SetMouseWheelParameterInteractionContext` | ninput.dll | Windows 8 | vista, 7 | Touch and pen |
| 2 | `SetPivotInteractionContext` | ninput.dll | Windows 8 | vista, 7 | Touch and pen |
| 2 | `RtwqCreateAsyncResult` | rtworkq.dll | Windows 8.1 | vista, 7, 8 | Video and sound (Media Foundation) |
| 2 | `RtwqLockSharedWorkQueue` | rtworkq.dll | Windows 8.1 | vista, 7, 8 | Video and sound (Media Foundation) |
| 2 | `RtwqPutWaitingWorkItem` | rtworkq.dll | Windows 8.1 | vista, 7, 8 | Video and sound (Media Foundation) |
| 2 | `RtwqPutWorkItem` | rtworkq.dll | Windows 8.1 | vista, 7, 8 | Video and sound (Media Foundation) |
| 2 | `RtwqShutdown` | rtworkq.dll | Windows 8.1 | vista, 7, 8 | Video and sound (Media Foundation) |
| 2 | `RtwqStartup` | rtworkq.dll | Windows 8.1 | vista, 7, 8 | Video and sound (Media Foundation) |
| 2 | `RtwqUnlockWorkQueue` | rtworkq.dll | Windows 8.1 | vista, 7, 8 | Video and sound (Media Foundation) |
| 2 | `SHGetItemFromDataObject` | shell32.dll | Windows 7 | vista | Explorer, taskbar and folders |
| 2 | `SrpGetEnterprisePolicy` | srpapi.dll | Windows 10 | vista, 7, 8, 8.1 | Other |
| 2 | `SrpSetTokenEnterpriseId` | srpapi.dll | Windows 10 | vista, 7, 8, 8.1 | Other |
| 2 | `SspiLocalFree` | sspicli.dll | Windows 7 | vista | Other |
| 2 | `Tbsi_Get_TCG_Log_Ex` | tbs.dll | Windows 10 (17134) | vista, 7, 8, 8.1 | Security chip (TPM) |
| 2 | `WebSocketAbortHandle` | websocket.dll | Windows 8 | vista, 7 | Web access |
| 2 | `WebSocketBeginClientHandshake` | websocket.dll | Windows 8 | vista, 7 | Web access |
| 2 | `WebSocketBeginServerHandshake` | websocket.dll | Windows 8 | vista, 7 | Web access |
| 2 | `WebSocketCompleteAction` | websocket.dll | Windows 8 | vista, 7 | Web access |
| 2 | `WebSocketCreateClientHandle` | websocket.dll | Windows 8 | vista, 7 | Web access |
| 2 | `WebSocketCreateServerHandle` | websocket.dll | Windows 8 | vista, 7 | Web access |
| 2 | `WebSocketDeleteHandle` | websocket.dll | Windows 8 | vista, 7 | Web access |
| 2 | `WebSocketEndServerHandshake` | websocket.dll | Windows 8 | vista, 7 | Web access |
| 2 | `WebSocketGetAction` | websocket.dll | Windows 8 | vista, 7 | Web access |
| 2 | `InitializeXamlDiagnosticsEx` | windows.ui.xaml.dll | Windows 10 (15063) | vista, 7, 8, 8.1 | Other |
| 2 | `InternetFreeCookies` | wininet.dll | Windows 8.1 | vista, 8 | Web access |
| 2 | `InternetGetCookieEx2` | wininet.dll | Windows 8.1 | vista, 8 | Web access |
| 2 | `RoGetBufferMarshaler` | wintypes.dll | Windows 8 | vista, 7 | Other |
| 1 | `LsaQueryCAPs` | advapi32.dll | Windows 8 | vista, 7 | Registry, rights and services |
| 1 | `AmsiCloseSession` | amsi.dll | Windows 10 | vista, 7, 8, 8.1 | Virus scanner |
| 1 | `AmsiNotifyOperation` | amsi.dll | Windows 10 | vista, 7, 8, 8.1 | Virus scanner |
| 1 | `AmsiOpenSession` | amsi.dll | Windows 10 | vista, 7, 8, 8.1 | Virus scanner |
| 1 | `AmsiScanString` | amsi.dll | Windows 10 | vista, 7, 8, 8.1 | Virus scanner |
| 1 | `AmsiUninitialize` | amsi.dll | Windows 10 | vista, 7, 8, 8.1 | Virus scanner |
| 1 | `GetIdForPackageDependencyContext` | api-ms-win-appmodel-runtime-l1-1-7.dll | Windows 11 | vista, 7, 8, 8.1 | Store apps (packages) |
| 1 | `GetResolvedPackageFullNameForPackageDependency` | api-ms-win-appmodel-runtime-l1-1-7.dll | Windows 11 | vista, 7, 8, 8.1 | Store apps (packages) |
| 1 | `RemovePackageDependency` | api-ms-win-appmodel-runtime-l1-1-7.dll | Windows 11 | vista, 7, 8, 8.1 | Store apps (packages) |
| 1 | `BCryptDecapsulate` | bcrypt.dll | Windows 11 | vista, 7, 8, 8.1 | Encryption and certificates |
| 1 | `BCryptEncapsulate` | bcrypt.dll | Windows 11 | vista, 7, 8, 8.1 | Encryption and certificates |
| 1 | `DevCloseObjectQuery` | cfgmgr32.dll | Windows 10 (17763) | vista, 7 | Devices and drivers |
| 1 | `DevCreateObjectQuery` | cfgmgr32.dll | Windows 10 (17763) | vista, 7 | Devices and drivers |
| 1 | `SwDeviceClose` | cfgmgr32.dll | Windows 8 | vista, 7 | Devices and drivers |
| 1 | `SwDeviceCreate` | cfgmgr32.dll | Windows 8 | vista, 7 | Devices and drivers |
| 1 | `CfGetSyncRootInfoByPath` | cldapi.dll | Windows 10 (16299) | vista, 7, 8, 8.1 | Cloud files (OneDrive-like folders) |
| 1 | `CoCreateInstanceFromApp` | combase.dll | Windows 8 | vista, 7 | Windows components (COM, Windows Runtime) |
| 1 | `D2D1ComputeMaximumScaleFactor` | d2d1.dll | Windows 8.1 | 8 | Direct2D drawing |
| 1 | `D2D1GetGradientMeshInteriorPointsFromCoonsPatch` | d2d1.dll | Windows 10 | 8, 8.1 | Direct2D drawing |
| 1 | `DnsServiceBrowse` | dnsapi.dll | Windows 10 | vista, 7, 8, 8.1 | Network |
| 1 | `DnsServiceBrowseCancel` | dnsapi.dll | Windows 10 | vista, 7, 8, 8.1 | Network |
| 1 | `DXVAHD_CreateDevice` | dxva2.dll | Windows 7 | vista | Other |
| 1 | `NetworkIsolationSetAppContainerConfig` | firewallapi.dll | Windows 8 | vista, 7 | Network |
| 1 | `NotifyNetworkConnectivityHintChange` | iphlpapi.dll | Windows 10 (19041) | vista, 7, 8, 8.1 | Network |
| 1 | `AddScopedPolicyIDAce` | kernel32.dll | Windows 8 | vista, 7 | Rights and accounts |
| 1 | `CallEnclave` | kernel32.dll | Windows 10 (16299) | vista, 7, 8, 8.1 | Memory |
| 1 | `GetPackageInfo2` | kernel32.dll | Windows 10 | vista, 7, 8, 8.1 | Store apps (packages) |
| 1 | `LoadEnclaveImageW` | kernel32.dll | Windows 10 (16299) | vista, 7, 8, 8.1 | Memory |
| 1 | `GetCurrentPackageInfo2` | kernelbase.dll | Windows 10 | vista, 7, 8, 8.1 | Store apps (packages) |
| 1 | `MFCreate3GPMediaSink` | mf.dll | Windows 7 | vista | Video and sound (Media Foundation) |
| 1 | `MFCreateAC3MediaSink` | mf.dll | Windows 8 | vista, 7 | Video and sound (Media Foundation) |
| 1 | `MFCreateADTSMediaSink` | mf.dll | Windows 8 | vista, 7 | Video and sound (Media Foundation) |
| 1 | `MFCreateASFStreamingMediaSink` | mf.dll | Windows 7 | vista | Video and sound (Media Foundation) |
| 1 | `MFCreateASFStreamingMediaSinkActivate` | mf.dll | Windows 7 | vista | Video and sound (Media Foundation) |
| 1 | `MFCreateFMPEG4MediaSink` | mf.dll | Windows 8 | vista, 7 | Video and sound (Media Foundation) |
| 1 | `MFCreateMP3MediaSink` | mf.dll | Windows 7 | vista | Video and sound (Media Foundation) |
| 1 | `MFCreateMPEG4MediaSink` | mf.dll | Windows 7 | vista | Video and sound (Media Foundation) |
| 1 | `MFCreateMuxSink` | mf.dll | Windows 8 | vista, 7 | Video and sound (Media Foundation) |
| 1 | `MFCreateSampleCopierMFT` | mf.dll | Windows 7 | vista | Video and sound (Media Foundation) |
| 1 | `MFCreateTranscodeSinkActivate` | mf.dll | Windows 7 | vista | Video and sound (Media Foundation) |
| 1 | `MFCreateTranscodeTopologyFromByteStream` | mf.dll | Windows 8 | vista, 7 | Video and sound (Media Foundation) |
| 1 | `MFGetLocalId` | mf.dll | Windows 8 | vista, 7 | Video and sound (Media Foundation) |
| 1 | `MFGetSystemId` | mf.dll | Windows 8 | vista, 7 | Video and sound (Media Foundation) |
| 1 | `MFGetTopoNodeCurrentType` | mf.dll | Windows 7 | vista | Video and sound (Media Foundation) |
| 1 | `MFLoadSignedLibrary` | mf.dll | Windows 8 | vista, 7 | Video and sound (Media Foundation) |
| 1 | `MFBeginRegisterWorkQueueWithMMCSSEx` | mfplat.dll | Windows 8 | vista, 7 | Video and sound (Media Foundation) |
| 1 | `MFCombineSamples` | mfplat.dll | Windows 10 (19041) | vista, 7, 8, 8.1 | Video and sound (Media Foundation) |
| 1 | `MFCreate2DMediaBuffer` | mfplat.dll | Windows 8 | vista, 7 | Video and sound (Media Foundation) |
| 1 | `MFCreateContentDecryptorContext` | mfplat.dll | Windows 10 | vista, 7, 8, 8.1 | Video and sound (Media Foundation) |
| 1 | `MFCreateContentProtectionDevice` | mfplat.dll | Windows 10 | vista, 7, 8, 8.1 | Video and sound (Media Foundation) |
| 1 | `MFCreateMFByteStreamWrapper` | mfplat.dll | Windows 8 | vista, 7 | Video and sound (Media Foundation) |
| 1 | `MFCreateMediaBufferFromMediaType` | mfplat.dll | Windows 8 | vista, 7 | Video and sound (Media Foundation) |
| 1 | `MFCreateMediaExtensionActivate` | mfplat.dll | Windows 8 | vista, 7 | Video and sound (Media Foundation) |
| 1 | `MFCreateMediaTypeFromProperties` | mfplat.dll | Windows 8 | vista, 7 | Video and sound (Media Foundation) |
| 1 | `MFCreateMuxStreamAttributes` | mfplat.dll | Windows 10 (15063) | vista, 7, 8, 8.1 | Video and sound (Media Foundation) |
| 1 | `MFCreateMuxStreamMediaType` | mfplat.dll | Windows 10 (15063) | vista, 7, 8, 8.1 | Video and sound (Media Foundation) |
| 1 | `MFCreateMuxStreamSample` | mfplat.dll | Windows 10 (15063) | vista, 7, 8, 8.1 | Video and sound (Media Foundation) |
| 1 | `MFCreatePropertiesFromMediaType` | mfplat.dll | Windows 8 | vista, 7 | Video and sound (Media Foundation) |
| 1 | `MFCreateStreamOnMFByteStream` | mfplat.dll | Windows 8 | vista, 7 | Video and sound (Media Foundation) |
| 1 | `MFCreateStreamOnMFByteStreamEx` | mfplat.dll | Windows 8 | vista, 7 | Video and sound (Media Foundation) |
| 1 | `MFCreateTrackedSample` | mfplat.dll | Windows 8 | vista, 7 | Video and sound (Media Foundation) |
| 1 | `MFCreateTransformActivate` | mfplat.dll | Windows 7 | vista | Video and sound (Media Foundation) |
| 1 | `MFCreateVideoMediaTypeFromBitMapInfoHeaderEx` | mfplat.dll | Windows 7 | vista | Video and sound (Media Foundation) |
| 1 | `MFCreateVideoSampleAllocatorEx` | mfplat.dll | Windows 8 | vista, 7 | Video and sound (Media Foundation) |
| 1 | `MFCreateWICBitmapBuffer` | mfplat.dll | Windows 8 | vista, 7 | Video and sound (Media Foundation) |
| 1 | `MFGetContentProtectionSystemCLSID` | mfplat.dll | Windows 8 | vista, 7 | Video and sound (Media Foundation) |
| 1 | `MFGetMFTMerit` | mfplat.dll | Windows 7 | vista | Video and sound (Media Foundation) |
| 1 | `MFGetPluginControl` | mfplat.dll | Windows 7 | vista | Video and sound (Media Foundation) |
| 1 | `MFGetWorkQueueMMCSSPriority` | mfplat.dll | Windows 8 | vista, 7 | Video and sound (Media Foundation) |
| 1 | `MFIsContentProtectionDeviceSupported` | mfplat.dll | Windows 10 | vista, 7, 8, 8.1 | Video and sound (Media Foundation) |
| 1 | `MFMapDX9FormatToDXGIFormat` | mfplat.dll | Windows 8 | vista, 7 | Video and sound (Media Foundation) |
| 1 | `MFMapDXGIFormatToDX9Format` | mfplat.dll | Windows 8 | vista, 7 | Video and sound (Media Foundation) |
| 1 | `MFRegisterLocalByteStreamHandler` | mfplat.dll | Windows 8 | vista, 7 | Video and sound (Media Foundation) |
| 1 | `MFRegisterLocalSchemeHandler` | mfplat.dll | Windows 8 | vista, 7 | Video and sound (Media Foundation) |
| 1 | `MFRegisterPlatformWithMMCSS` | mfplat.dll | Windows 8 | vista, 7 | Video and sound (Media Foundation) |
| 1 | `MFSplitSample` | mfplat.dll | Windows 10 (19041) | vista, 7, 8, 8.1 | Video and sound (Media Foundation) |
| 1 | `MFTRegisterLocal` | mfplat.dll | Windows 7 | vista | Video and sound (Media Foundation) |
| 1 | `MFTRegisterLocalByCLSID` | mfplat.dll | Windows 7 | vista | Video and sound (Media Foundation) |
| 1 | `MFTUnregisterLocal` | mfplat.dll | Windows 7 | vista | Video and sound (Media Foundation) |
| 1 | `MFTUnregisterLocalByCLSID` | mfplat.dll | Windows 7 | vista | Video and sound (Media Foundation) |
| 1 | `MFUnregisterPlatformFromMMCSS` | mfplat.dll | Windows 8 | vista, 7 | Video and sound (Media Foundation) |
| 1 | `MFCreateCameraOcclusionStateMonitor` | mfsensorgroup.dll | Windows 11 | vista, 7, 8, 8.1 | Video and sound (Media Foundation) |
| 1 | `MFCreateRelativePanelWatcher` | mfsensorgroup.dll | Windows 10 (19041) | vista, 7, 8, 8.1 | Video and sound (Media Foundation) |
| 1 | `MFCreateSensorProfile` | mfsensorgroup.dll | Windows 10 (17134) | vista, 7, 8, 8.1 | Video and sound (Media Foundation) |
| 1 | `MFCreateSensorProfileCollection` | mfsensorgroup.dll | Windows 10 (15063) | vista, 7, 8, 8.1 | Video and sound (Media Foundation) |
| 1 | `MFCreateVirtualCamera` | mfsensorgroup.dll | Windows 11 | vista, 7, 8, 8.1 | Video and sound (Media Foundation) |
| 1 | `MFIsVirtualCameraTypeSupported` | mfsensorgroup.dll | Windows 11 | vista, 7, 8, 8.1 | Video and sound (Media Foundation) |
| 1 | `MFCreateAVIMediaSink` | mfsrcsnk.dll | Windows 8.1 | vista, 7, 8 | Video and sound (Media Foundation) |
| 1 | `MFCreateWAVEMediaSink` | mfsrcsnk.dll | Windows 8.1 | vista, 7, 8 | Video and sound (Media Foundation) |
| 1 | `MI_Application_InitializeV1` | mi.dll | Windows 8 | vista, 7 | Other |
| 1 | `WcmFreeMemory` | wcmapi.dll | Windows 8 | vista, 7 | Other |
| 1 | `WcmQueryProperty` | wcmapi.dll | Windows 8 | vista, 7 | Other |
| 1 | `SetSocketMediaStreamingMode` | windows.networking.dll | Windows 8 | vista, 7 | Other |
| 1 | `WldpCanExecuteFile` | wldp.dll | Windows 11 | vista, 7, 8, 8.1 | Virus scanner |
| 1 | `WldpGetLockdownPolicy` | wldp.dll | Windows 10 | vista, 7, 8 | Virus scanner |
| 1 | `WldpIsClassInApprovedList` | wldp.dll | Windows 10 | vista, 7, 8 | Virus scanner |
| 1 | `WldpIsDynamicCodePolicyEnabled` | wldp.dll | Windows 10 (17134) | vista, 7, 8, 8.1 | Virus scanner |
| 1 | `WSManCloseCommand` | wsmsvc.dll | Windows 7 | vista | Other |
| 1 | `WSManCloseOperation` | wsmsvc.dll | Windows 7 | vista | Other |
| 1 | `WSManCloseSession` | wsmsvc.dll | Windows 7 | vista | Other |
| 1 | `WSManConnectShell` | wsmsvc.dll | Windows 8 | vista, 7 | Other |
| 1 | `WSManConnectShellCommand` | wsmsvc.dll | Windows 8 | vista, 7 | Other |
| 1 | `WSManCreateShellEx` | wsmsvc.dll | Windows 8 | vista, 7 | Other |
| 1 | `WSManDeinitialize` | wsmsvc.dll | Windows 7 | vista | Other |
| 1 | `WSManDisconnectShell` | wsmsvc.dll | Windows 8 | vista, 7 | Other |
| 1 | `WSManGetErrorMessage` | wsmsvc.dll | Windows 7 | vista | Other |
| 1 | `WSManGetSessionOptionAsDword` | wsmsvc.dll | Windows 7 | vista | Other |
| 1 | `WSManGetSessionOptionAsString` | wsmsvc.dll | Windows 7 | vista | Other |
| 1 | `WSManInitialize` | wsmsvc.dll | Windows 8 | vista | Other |
| 1 | `WSManReconnectShell` | wsmsvc.dll | Windows 8 | vista, 7 | Other |
| 1 | `WSManReconnectShellCommand` | wsmsvc.dll | Windows 8 | vista, 7 | Other |
| 1 | `WSManRunShellCommandEx` | wsmsvc.dll | Windows 8 | vista, 7 | Other |
| 1 | `WSManSetSessionOption` | wsmsvc.dll | Windows 7 | vista | Other |
| 1 | `WSManSignalShell` | wsmsvc.dll | Windows 7 | vista | Other |
| 1 | `WTSEnumerateProcessesExW` | wtsapi32.dll | Windows 7 | vista | Rights and accounts |
| 1 | `WTSFreeMemoryExW` | wtsapi32.dll | Windows 7 | vista | Rights and accounts |
| 39 | `D3DCompile` | d3dcompiler_47.dll | ? | vista | Compiling shaders |
| 24 | `D3DCreateBlob` | d3dcompiler_47.dll | ? | vista | Compiling shaders |
| 23 | `D3DCompileFromFile` | d3dcompiler_47.dll | ? | vista | Compiling shaders |
| 23 | `D3DReflect` | d3dcompiler_47.dll | ? | vista | Compiling shaders |
| 2 | `QueryContextAttributesExW` | secur32.dll | ? | vista, 7, 8, 8.1 | Encryption and certificates |
| 1 | `COLORS` | strmbase.dll | ? | vista, 7, 8, 8.1 | Other |
| 34 | `Process` | inkobjcore.dll | ? | vista, 7, 8, 8.1 | Other |
| 32 | `D3DDisassemble` | d3dcompiler_47.dll | ? | vista | Compiling shaders |
| 25 | `SymAddrIncludeInlineTrace` | dbghelp.dll | ? | vista, 7 | Errors and debugging |
| 25 | `SymFromInlineContextW` | dbghelp.dll | ? | vista, 7 | Errors and debugging |
| 25 | `SymGetLineFromInlineContextW` | dbghelp.dll | ? | vista, 7 | Errors and debugging |
| 25 | `SymQueryInlineTrace` | dbghelp.dll | ? | vista, 7 | Errors and debugging |
| 24 | `WebAuthNAuthenticatorGetAssertion` | webauthn.dll | ? | vista, 7, 8, 8.1 | Signing in with a key (passkeys) |
| 24 | `WebAuthNAuthenticatorMakeCredential` | webauthn.dll | ? | vista, 7, 8, 8.1 | Signing in with a key (passkeys) |
| 24 | `WebAuthNFreeAssertion` | webauthn.dll | ? | vista, 7, 8, 8.1 | Signing in with a key (passkeys) |
| 24 | `WebAuthNFreeCredentialAttestation` | webauthn.dll | ? | vista, 7, 8, 8.1 | Signing in with a key (passkeys) |
| 23 | `D3DPreprocess` | d3dcompiler_47.dll | ? | vista | Compiling shaders |
| 23 | `WebAuthNGetApiVersionNumber` | webauthn.dll | ? | vista, 7, 8, 8.1 | Signing in with a key (passkeys) |
| 23 | `WebAuthNIsUserVerifyingPlatformAuthenticatorAvailable` | webauthn.dll | ? | vista, 7, 8, 8.1 | Signing in with a key (passkeys) |
| 22 | `D3DCompile2` | d3dcompiler_47.dll | ? | vista | Compiling shaders |
| 22 | `D3DCompressShaders` | d3dcompiler_47.dll | ? | vista | Compiling shaders |
| 22 | `D3DCreateFunctionLinkingGraph` | d3dcompiler_47.dll | ? | vista | Compiling shaders |
| 22 | `D3DCreateLinker` | d3dcompiler_47.dll | ? | vista | Compiling shaders |
| 22 | `D3DDecompressShaders` | d3dcompiler_47.dll | ? | vista | Compiling shaders |
| 22 | `D3DDisassemble10Effect` | d3dcompiler_47.dll | ? | vista | Compiling shaders |
| 22 | `D3DDisassembleRegion` | d3dcompiler_47.dll | ? | vista | Compiling shaders |
| 22 | `D3DGetBlobPart` | d3dcompiler_47.dll | ? | vista | Compiling shaders |
| 22 | `D3DGetDebugInfo` | d3dcompiler_47.dll | ? | vista | Compiling shaders |
| 22 | `D3DGetInputAndOutputSignatureBlob` | d3dcompiler_47.dll | ? | vista | Compiling shaders |
| 22 | `D3DGetInputSignatureBlob` | d3dcompiler_47.dll | ? | vista | Compiling shaders |
| 22 | `D3DGetOutputSignatureBlob` | d3dcompiler_47.dll | ? | vista | Compiling shaders |
| 22 | `D3DGetTraceInstructionOffsets` | d3dcompiler_47.dll | ? | vista | Compiling shaders |
| 22 | `D3DLoadModule` | d3dcompiler_47.dll | ? | vista | Compiling shaders |
| 22 | `D3DReadFileToBlob` | d3dcompiler_47.dll | ? | vista | Compiling shaders |
| 22 | `D3DReflectLibrary` | d3dcompiler_47.dll | ? | vista | Compiling shaders |
| 22 | `D3DSetBlobPart` | d3dcompiler_47.dll | ? | vista | Compiling shaders |
| 22 | `D3DStripShader` | d3dcompiler_47.dll | ? | vista | Compiling shaders |
| 22 | `D3DWriteBlobToFile` | d3dcompiler_47.dll | ? | vista | Compiling shaders |
| 22 | `CreateContext` | inkobjcore.dll | ? | vista, 7, 8, 8.1 | Other |
| 22 | `WebAuthNCancelCurrentOperation` | webauthn.dll | ? | vista, 7, 8, 8.1 | Signing in with a key (passkeys) |
| 22 | `WebAuthNFreePlatformCredentialList` | webauthn.dll | ? | vista, 7, 8, 8.1 | Signing in with a key (passkeys) |
| 22 | `WebAuthNGetErrorName` | webauthn.dll | ? | vista, 7, 8, 8.1 | Signing in with a key (passkeys) |
| 22 | `WebAuthNGetPlatformCredentialList` | webauthn.dll | ? | vista, 7, 8, 8.1 | Signing in with a key (passkeys) |
| 20 | `MFCreateSensorActivityMonitor` | mfplat.dll | ? | vista, 7, 8, 8.1 | Video and sound (Media Foundation) |
| 19 | `WebAuthNDeletePlatformCredential` | webauthn.dll | ? | vista, 7, 8, 8.1 | Signing in with a key (passkeys) |
| 9 | `InitializeCache` | fcachdll.dll | ? | vista, 7, 8, 8.1 | Other |
| 8 | `SetFlags` | inkobjcore.dll | ? | vista, 7, 8, 8.1 | Other |
| 6 | `StackWalkEx` | dbghelp.dll | ? | vista, 7 | Errors and debugging |
| 4 | `SymAddSourceStreamW` | dbghelp.dll | ? | vista | Errors and debugging |
| 4 | `SymEnumSourceFileTokens` | dbghelp.dll | ? | vista | Errors and debugging |
| 4 | `SymEnumTypesByName` | dbghelp.dll | ? | vista | Errors and debugging |
| 4 | `SymEnumTypesByNameW` | dbghelp.dll | ? | vista | Errors and debugging |
| 4 | `SymGetOmaps` | dbghelp.dll | ? | vista | Errors and debugging |
| 4 | `CreateWriter` | ext-ms-win-fs-vssapi-l1-1-0.dll | ? | vista, 7, 8, 8.1 | Windows' inner parts |
| 4 | `CreateRecognizer` | inkobjcore.dll | ? | vista, 7, 8, 8.1 | Other |
| 3 | `RtlIsEcCode` | api-ms-win-core-rtlsupport-l1-2-2.dll | ? | vista, 7, 8, 8.1 | Windows' basic functions |
| 3 | `RoReportUnhandledError` | combase.dll | ? | 8 | Windows components (COM, Windows Runtime) |
| 3 | `GetSymLoadError` | dbghelp.dll | ? | vista, 7, 8 | Errors and debugging |
| 3 | `SetSymLoadError` | dbghelp.dll | ? | vista, 7, 8 | Errors and debugging |
| 3 | `SymCompareInlineTrace` | dbghelp.dll | ? | vista, 7 | Errors and debugging |
| 3 | `SymEnumSymbolsEx` | dbghelp.dll | ? | vista, 7 | Errors and debugging |
| 3 | `SymEnumSymbolsExW` | dbghelp.dll | ? | vista, 7 | Errors and debugging |
| 3 | `SymFromInlineContext` | dbghelp.dll | ? | vista, 7 | Errors and debugging |
| 3 | `SymFunctionTableAccess64AccessRoutines` | dbghelp.dll | ? | vista, 7, 8 | Errors and debugging |
| 3 | `SymGetExtendedOption` | dbghelp.dll | ? | vista, 7, 8, 8.1 | Errors and debugging |
| 3 | `SymGetLineFromInlineContext` | dbghelp.dll | ? | vista, 7 | Errors and debugging |
| 3 | `SymGetSourceFileChecksum` | dbghelp.dll | ? | vista, 7, 8, 8.1 | Errors and debugging |
| 3 | `SymGetSourceFileChecksumW` | dbghelp.dll | ? | vista, 7, 8, 8.1 | Errors and debugging |
| 3 | `SymSetExtendedOption` | dbghelp.dll | ? | vista, 7, 8, 8.1 | Errors and debugging |
| 3 | `SymSetScopeFromInlineContext` | dbghelp.dll | ? | vista, 7 | Errors and debugging |
| 3 | `ResetContext` | inkobjcore.dll | ? | vista, 7, 8, 8.1 | Other |
| 2 | `RtlGenRandom` | advapi32.dll | ? | vista, 7, 8, 8.1 | Registry, rights and services |
| 2 | `StackWalk2` | dbghelp.dll | ? | vista, 7, 8, 8.1 | Errors and debugging |
| 2 | `AddStroke` | inkobjcore.dll | ? | vista, 7, 8, 8.1 | Other |
| 2 | `DestroyAlternate` | inkobjcore.dll | ? | vista, 7, 8, 8.1 | Other |
| 2 | `DestroyContext` | inkobjcore.dll | ? | vista, 7, 8, 8.1 | Other |
| 2 | `DestroyRecognizer` | inkobjcore.dll | ? | vista, 7, 8, 8.1 | Other |
| 2 | `EndInkInput` | inkobjcore.dll | ? | vista, 7, 8, 8.1 | Other |
| 2 | `SetEnabledUnicodeRanges` | inkobjcore.dll | ? | vista, 7, 8, 8.1 | Other |
| 2 | `DsGetDcClose` | netapi32.dll | ? | vista, 7, 8, 8.1 | Rights and accounts |
| 2 | `StrCmp` | shlwapi.dll | ? | vista, 7, 8, 8.1 | Explorer, taskbar and folders |
| 2 | `WebAuthNGetCancellationId` | webauthn.dll | ? | vista, 7, 8, 8.1 | Signing in with a key (passkeys) |
| 2 | `XAudio2Create` | windows.media.audio.dll | ? | vista, 7 | Other |
| 2 | `CreateControlInput` | windows.ui.core.dll | ? | vista, 7, 8, 8.1 | Other |
| 2 | `WofIsExternalFile` | wofutil.dll | ? | vista, 7, 8 | Other |
| 2 | `WofSetFileDataLocation` | wofutil.dll | ? | vista, 7, 8 | Other |
| 2 | `WofShouldCompressBinaries` | wofutil.dll | ? | vista, 7, 8, 8.1 | Other |
| 1 | `CloneContext` | inkobjcore.dll | ? | vista, 7, 8, 8.1 | Other |
| 1 | `GetUnicodeRanges` | inkobjcore.dll | ? | vista, 7, 8, 8.1 | Other |
| 1 | `ShutdownTextServices` | msftedit.dll | ? | vista, 7 | Other |
| 1 | `CreateFX` | windows.media.audio.dll | ? | vista, 7, 8, 8.1 | Other |
| 1 | `X3DAudioCalculate` | xaudio2.dll | ? | vista, 7 | Sound |
| 1 | `X3DAudioInitialize` | xaudio2.dll | ? | vista, 7 | Sound |

## By feature: from newer Windows, all of them

- **Other** (564): `AllJoynCloseBusHandle`, `AllJoynConnectToBus`, `AllJoynEnumEvents`, `AllJoynEventSelect`, `AllJoynReceiveFromBus`, `AllJoynSendToBus`, `AreDvdCodecsEnabled`, `AtlThunk_AllocateData`, `AtlThunk_DataToCode`, `AtlThunk_FreeData`, `AtlThunk_InitData`, `CertSelectionGetSerializedBlob`, `CloseCompressor`, `CloseDecompressor`, `Compress`, `CreateCompressor`, `CreateDecompressor`, `CreateResourceIndexer`, `CreateVssExpressWriter`, `CreateVssExpressWriterInternal`, `CryptCloseAsyncHandle`, `CryptCreateAsyncHandle`, `CryptGetAsyncParam`, `CryptXmlAddObject`, `CryptXmlClose`, `CryptXmlCreateReference`, `CryptXmlDigestReference`, `CryptXmlEncode`, `CryptXmlGetAlgorithmInfo`, `CryptXmlGetDocContext`, `CryptXmlGetReference`, `CryptXmlGetSignature`, `CryptXmlGetStatus`, `CryptXmlGetTransforms`, `CryptXmlImportPublicKey`, `CryptXmlOpenToDecode`, `CryptXmlOpenToEncode`, `CryptXmlSetHMACSecret`, `CryptXmlSign`, `CryptXmlVerifySignature`, `DRMGetSignedIssuanceLicenseEx`, `DXVAHD_CreateDevice`, `Decompress`, `DestroyIndexedResults`, `DestroyResourceIndexer`, `DiscoverManagementService`, `DiscoverManagementServiceEx`, `DrtClose`, `DrtContinueSearch`, `DrtCreateDerivedKey`, `DrtCreateDerivedKeySecurityProvider`, `DrtCreateDnsBootstrapResolver`, `DrtCreateIpv6UdpTransport`, `DrtCreateNullSecurityProvider`, `DrtCreatePnrpBootstrapResolver`, `DrtDeleteDerivedKeySecurityProvider`, `DrtDeleteDnsBootstrapResolver`, `DrtDeleteIpv6UdpTransport`, `DrtDeleteNullSecurityProvider`, `DrtDeletePnrpBootstrapResolver`, `DrtEndSearch`, `DrtGetEventData`, `DrtGetEventDataSize`, `DrtGetInstanceName`, `DrtGetInstanceNameSize`, `DrtGetSearchPath`, `DrtGetSearchPathSize`, `DrtGetSearchResult`, `DrtGetSearchResultSize`, `DrtOpen`, `DrtRegisterKey`, `DrtStartSearch`, `DrtUnregisterKey`, `DrtUpdateKey`, `EapHostPeerGetDataToUnplumbCredentials`, `EapHostPeerGetMethodProperties`, `EapPeerGetConfigBlobAndUserBlob`, `EapPeerGetMethodProperties`, `EnclaveCopyIntoEnclave`, `EnclaveCopyOutOfEnclave`, `EnclaveGetAttestationReport`, `EnclaveGetEnclaveInformation`, `EnclaveRestrictContainingProcessAccess`, `EnclaveSealData`, `EnclaveUnsealData`, `EnclaveUsesAttestedKeys`, `EnclaveVerifyAttestationReport`, `FhServiceBlockBackup`, `FhServiceClosePipe`, `FhServiceOpenPipe`, `FhServiceReloadConfiguration`, `FhServiceStartBackup`, `FhServiceStopBackup`, `FhServiceUnblockBackup`, `FreeInterfaceContextTable`, `GetDefaultContentDecryptionModuleFactory`, `GetDeviceManagementConfigInfo`, `GetDeviceRegistrationInfo`, `GetInterfaceContextTableForHostName`, `GetManagementAppHyperlink`, `GetMediaComponentPackageInfo`, `GetMediaExtensionCommunicationFactory`, `GetServerForPMP`, `IndexFilePath`, `InitializeXamlDiagnosticsEx`, `InstantiateComponentFromPackage`, `IsDeviceRegisteredWithManagement`, `IsManagementRegistrationAllowed`, `IsMediaBehaviorEnabled`, `MI_Application_InitializeV1`, `MI_Application_NewClass`, `MI_OperationOptions_GetPromptUserRegularMode`, `MI_OperationOptions_GetResourceUri`, `MI_OperationOptions_SetPromptUserRegularMode`, `MI_OperationOptions_SetResourceUri`, `MappingDoAction`, `MappingFreePropertyBag`, `MappingFreeServices`, `MappingGetServices`, `MappingRecognizeText`, `MetaDataGetDispenser`, `MprAdminConnectionEnumEx`, `MprAdminConnectionGetInfoEx`, `NdfCancelIncident`, `NdfCreateGroupingIncident`, `NdfCreateInboundIncident`, `NdfCreateNetConnectionIncident`, `NdfCreatePnrpIncident`, `NdfDiagnoseIncident`, `NdfGetTraceFile`, `NdfRepairIncident`, `NdrProxyForwardingFunction10`, `NdrProxyForwardingFunction11`, `NdrProxyForwardingFunction12`, `NdrProxyForwardingFunction13`, `NdrProxyForwardingFunction14`, `NdrProxyForwardingFunction15`, `NdrProxyForwardingFunction16`, `NdrProxyForwardingFunction17`, `NdrProxyForwardingFunction18`, `NdrProxyForwardingFunction19`, `NdrProxyForwardingFunction20`, `NdrProxyForwardingFunction21`, `NdrProxyForwardingFunction22`, `NdrProxyForwardingFunction23`, `NdrProxyForwardingFunction24`, `NdrProxyForwardingFunction25`, `NdrProxyForwardingFunction26`, `NdrProxyForwardingFunction27`, `NdrProxyForwardingFunction28`, `NdrProxyForwardingFunction29`, `NdrProxyForwardingFunction3`, `NdrProxyForwardingFunction30`, `NdrProxyForwardingFunction31`, `NdrProxyForwardingFunction32`, `NdrProxyForwardingFunction4`, `NdrProxyForwardingFunction5`, `NdrProxyForwardingFunction6`, `NdrProxyForwardingFunction7`, `NdrProxyForwardingFunction8`, `NdrProxyForwardingFunction9`, `ObjectStublessClient10`, `ObjectStublessClient11`, `ObjectStublessClient12`, `ObjectStublessClient13`, `ObjectStublessClient14`, `ObjectStublessClient15`, `ObjectStublessClient16`, `ObjectStublessClient17`, `ObjectStublessClient18`, `ObjectStublessClient19`, `ObjectStublessClient20`, `ObjectStublessClient21`, `ObjectStublessClient22`, `ObjectStublessClient23`, `ObjectStublessClient24`, `ObjectStublessClient25`, `ObjectStublessClient26`, `ObjectStublessClient27`, `ObjectStublessClient28`, `ObjectStublessClient29`, `ObjectStublessClient3`, `ObjectStublessClient30`, `ObjectStublessClient31`, `ObjectStublessClient32`, `ObjectStublessClient4`, `ObjectStublessClient5`, `ObjectStublessClient6`, `ObjectStublessClient7`, `ObjectStublessClient8`, `ObjectStublessClient9`, `OfflineFilesQueryStatusEx`, `OfflineFilesStart`, `OnDemandGetRoutingHint`, `OnDemandRegisterNotification`, `OnDemandUnRegisterNotification`, `PeerDistClientAddContentInformation`, `PeerDistClientAddData`, `PeerDistClientBlockRead`, `PeerDistClientCancelAsyncOperation`, `PeerDistClientCloseContent`, `PeerDistClientCompleteContentInformation`, `PeerDistClientFlushContent`, `PeerDistClientGetInformationByHandle`, `PeerDistClientOpenContent`, `PeerDistClientStreamRead`, `PeerDistGetStatus`, `PeerDistRegisterForStatusChangeNotification`, `PeerDistServerCancelAsyncOperation`, `PeerDistServerCloseContentInformation`, `PeerDistServerCloseStreamHandle`, `PeerDistServerOpenContentInformation`, `PeerDistServerPublishAddToStream`, `PeerDistServerPublishCompleteStream`, `PeerDistServerPublishStream`, `PeerDistServerRetrieveContentInformation`, `PeerDistServerUnpublish`, `PeerDistShutdown`, `PeerDistStartup`, `PeerDistUnregisterForStatusChangeNotification`, `ProtectFileToEnterpriseIdentity`, `PstAcquirePrivateKey`, `PstGetCertificates`, `PstGetTrustAnchors`, `PstGetUserNameForCertificate`, `PstMapCertificate`, `PstValidate`, `PxeDhcpv6AppendOption`, `PxeDhcpv6AppendOptionRaw`, `PxeDhcpv6CreateRelayRepl`, `PxeDhcpv6GetOptionValue`, `PxeDhcpv6GetVendorOptionValue`, `PxeDhcpv6Initialize`, `PxeDhcpv6IsValid`, `PxeDhcpv6ParseRelayForw`, `PxeGetServerInfoEx`, `QueryCompressorInformation`, `QueryDecompressorInformation`, `RasGetProjectionInfoEx`, `RasUpdateConnection`, `RegisterDeviceWithManagement`, `RegisterDeviceWithManagementUsingAADCredentials`, `RegisterDeviceWithManagementUsingAADDeviceCredentials`, `RegisterLicenseKeyWithExpiration`, `RegisterMediaExtensionPackage`, `RegisterServerForPMP`, `ResetCompressor`, `ResetDecompressor`, `RoCreatePropertySetSerializer`, `RoGetBufferMarshaler`, `RoIsApiContractMajorVersionPresent`, `RoIsApiContractPresent`, `RoParseTypeName`, `SCardAudit`, `SCardGetDeviceTypeIdA`, `SCardGetDeviceTypeIdW`, `SLActivateProduct`, `SLDepositMigrationBlob`, `SLDepositOfflineConfirmationIdEx`, `SLGatherMigrationBlob`, `SLGenerateOfflineInstallationIdEx`, `SLGetApplicationInformation`, `SLGetApplicationPolicy`, `SLGetAuthenticationResult`, `SLGetGenuineInformationEx`, `SLGetReferralInformation`, `SLGetServerStatus`, `SLInstallProofOfPurchaseEx`, `SLIsGenuineLocalEx`, `SLLoadApplicationPolicies`, `SLPersistApplicationPolicies`, `SLPersistRTSPayloadOverride`, `SLQueryLicenseValueFromApp`, `SLReArm`, `SLSetAuthenticationData`, `SLUnloadApplicationPolicies`, `SendSAS`, `SetCompressorInformation`, `SetDecompressorInformation`, `SetDeviceManagementConfigInfo`, `SetManagedExternally`, `SetSocketMediaStreamingMode`, `SrpCloseThreadNetworkContext`, `SrpCreateThreadNetworkContext`, `SrpDisablePermissiveModeFileEncryption`, `SrpDoesPolicyAllowAppExecution`, `SrpEnablePermissiveModeFileEncryption`, `SrpGetEnterpriseIds`, `SrpGetEnterprisePolicy`, `SrpIsTokenService`, `SrpSetTokenEnterpriseId`, `SspiCompareAuthIdentities`, `SspiCopyAuthIdentity`, `SspiDecryptAuthIdentity`, `SspiEncodeAuthIdentityAsStringsA`, `SspiEncodeAuthIdentityAsStringsW`, `SspiEncodeStringsAsAuthIdentity`, `SspiEncryptAuthIdentity`, `SspiExcludePackage`, `SspiFreeAuthIdentity`, `SspiGetTargetHostName`, `SspiIsAuthIdentityEncrypted`, `SspiLocalFree`, `SspiMarshalAuthIdentity`, `SspiPrepareForCredRead`, `SspiPrepareForCredWrite`, `SspiUnmarshalAuthIdentity`, `SspiValidateAuthIdentity`, `SspiZeroAuthIdentity`, `TdhEnumerateProvidersForDecodingSource`, `TdhLoadManifestFromMemory`, `TdhUnloadManifestFromMemory`, `TokenBindingDeleteAllBindings`, `TokenBindingDeleteBinding`, `TokenBindingGenerateBinding`, `TokenBindingGenerateID`, `TokenBindingGenerateMessage`, `TokenBindingGetKeyTypesClient`, `TokenBindingGetKeyTypesServer`, `TokenBindingVerifyMessage`, `UalInstrument`, `UalRegisterProduct`, `UalStart`, `UalStop`, `UnregisterDeviceWithManagement`, `UnregisterServerForPMP`, `ValidateLicenseKeyProtection`, `WSDCreateDeviceHost2`, `WSDCreateDeviceProxy2`, `WSDCreateDiscoveryProvider2`, `WSDCreateDiscoveryPublisher2`, `WSDUriDecode`, `WSDUriEncode`, `WSManCloseCommand`, `WSManCloseOperation`, `WSManCloseSession`, `WSManConnectShell`, `WSManConnectShellCommand`, `WSManCreateShellEx`, `WSManDeinitialize`, `WSManDisconnectShell`, `WSManGetErrorMessage`, `WSManGetSessionOptionAsDword`, `WSManGetSessionOptionAsString`, `WSManInitialize`, `WSManPluginAuthzOperationComplete`, `WSManPluginAuthzQueryQuotaComplete`, `WSManPluginAuthzUserComplete`, `WSManPluginFreeRequestDetails`, `WSManPluginGetOperationParameters`, `WSManPluginOperationComplete`, `WSManPluginReceiveResult`, `WSManPluginReportContext`, `WSManReconnectShell`, `WSManReconnectShellCommand`, `WSManRunShellCommand`, `WSManRunShellCommandEx`, `WSManSetSessionOption`, `WSManSignalShell`, `WcmFreeMemory`, `WcmGetProfileList`, `WcmQueryProperty`, `WcmSetProfileList`, `WcmSetProperty`, `WdsBpParseInitializev6`, `WdsCliFreeStringArray`, `WdsCliGetDriverQueryXml`, `WdsCliObtainDriverPackages`, `WdsCliObtainDriverPackagesEx`, `WlxDisconnectNotify`, `WlxReconnectNotify`, `WsAbandonCall`, `WsAbandonMessage`, `WsAbortChannel`, `WsAbortListener`, `WsAbortServiceHost`, `WsAbortServiceProxy`, `WsAcceptChannel`, `WsAddCustomHeader`, `WsAddErrorString`, `WsAddMappedHeader`, `WsAddressMessage`, `WsAlloc`, `WsAsyncExecute`, `WsCall`, `WsCheckMustUnderstandHeaders`, `WsCloseChannel`, `WsCloseListener`, `WsCloseServiceHost`, `WsCloseServiceProxy`, `WsCombineUrl`, `WsCopyError`, `WsCopyNode`, `WsCreateChannel`, `WsCreateChannelForListener`, `WsCreateError`, `WsCreateFaultFromError`, `WsCreateHeap`, `WsCreateListener`, `WsCreateMessage`, `WsCreateMessageForChannel`, `WsCreateMetadata`, `WsCreateReader`, `WsCreateServiceEndpointFromTemplate`, `WsCreateServiceHost`, `WsCreateServiceProxy`, `WsCreateServiceProxyFromTemplate`, `WsCreateWriter`, `WsCreateXmlBuffer`, `WsCreateXmlSecurityToken`, `WsDateTimeToFileTime`, `WsDecodeUrl`, `WsEncodeUrl`, `WsEndReaderCanonicalization`, `WsEndWriterCanonicalization`, `WsFileTimeToDateTime`, `WsFillBody`, `WsFillReader`, `WsFindAttribute`, `WsFlushBody`, `WsFlushWriter`, `WsFreeChannel`, `WsFreeError`, `WsFreeHeap`, `WsFreeListener`, `WsFreeMessage`, `WsFreeMetadata`, `WsFreeReader`, `WsFreeSecurityToken`, `WsFreeServiceHost`, `WsFreeServiceProxy`, `WsFreeWriter`, `WsGetChannelProperty`, `WsGetCustomHeader`, `WsGetDictionary`, `WsGetErrorProperty`, `WsGetErrorString`, `WsGetFaultErrorDetail`, `WsGetFaultErrorProperty`, `WsGetHeader`, `WsGetHeaderAttributes`, `WsGetHeapProperty`, `WsGetListenerProperty`, `WsGetMappedHeader`, `WsGetMessageProperty`, `WsGetMetadataEndpoints`, `WsGetMetadataProperty`, `WsGetMissingMetadataDocumentAddress`, `WsGetNamespaceFromPrefix`, `WsGetOperationContextProperty`, `WsGetPolicyAlternativeCount`, `WsGetPolicyProperty`, `WsGetPrefixFromNamespace`, `WsGetReaderNode`, `WsGetReaderPosition`, `WsGetReaderProperty`, `WsGetSecurityContextProperty`, `WsGetSecurityTokenProperty`, `WsGetServiceHostProperty`, `WsGetServiceProxyProperty`, `WsGetWriterPosition`, `WsGetWriterProperty`, `WsGetXmlAttribute`, `WsInitializeMessage`, `WsMarkHeaderAsUnderstood`, `WsMatchPolicyAlternative`, `WsMoveReader`, `WsMoveWriter`, `WsOpenChannel`, `WsOpenListener`, `WsOpenServiceHost`, `WsOpenServiceProxy`, `WsPullBytes`, `WsPushBytes`, `WsReadArray`, `WsReadAttribute`, `WsReadBody`, `WsReadBytes`, `WsReadChars`, `WsReadCharsUtf8`, `WsReadElement`, `WsReadEndAttribute`, `WsReadEndElement`, `WsReadEndpointAddressExtension`, `WsReadEnvelopeEnd`, `WsReadEnvelopeStart`, `WsReadMessageEnd`, `WsReadMessageStart`, `WsReadMetadata`, `WsReadNode`, `WsReadQualifiedName`, `WsReadStartAttribute`, `WsReadStartElement`, `WsReadToStartElement`, `WsReadType`, `WsReadValue`, `WsReadXmlBuffer`, `WsReadXmlBufferFromBytes`, `WsReceiveMessage`, `WsRegisterOperationForCancel`, `WsRemoveCustomHeader`, `WsRemoveHeader`, `WsRemoveMappedHeader`, `WsRemoveNode`, `WsRequestReply`, `WsRequestSecurityToken`, `WsResetChannel`, `WsResetError`, `WsResetHeap`, `WsResetListener`, `WsResetMessage`, `WsResetMetadata`, `WsResetServiceHost`, `WsResetServiceProxy`, `WsRevokeSecurityContext`, `WsSendFaultMessageForError`, `WsSendMessage`, `WsSendReplyMessage`, `WsSetChannelProperty`, `WsSetErrorProperty`, `WsSetFaultErrorDetail`, `WsSetFaultErrorProperty`, `WsSetHeader`, `WsSetInput`, `WsSetInputToBuffer`, `WsSetListenerProperty`, `WsSetMessageProperty`, `WsSetOutput`, `WsSetOutputToBuffer`, `WsSetReaderPosition`, `WsSetWriterPosition`, `WsShutdownSessionChannel`, `WsSkipNode`, `WsStartReaderCanonicalization`, `WsStartWriterCanonicalization`, `WsTrimXmlWhitespace`, `WsVerifyXmlNCName`, `WsWriteArray`, `WsWriteAttribute`, `WsWriteBody`, `WsWriteBytes`, `WsWriteChars`, `WsWriteCharsUtf8`, `WsWriteElement`, `WsWriteEndAttribute`, `WsWriteEndCData`, `WsWriteEndElement`, `WsWriteEndStartElement`, `WsWriteEnvelopeEnd`, `WsWriteEnvelopeStart`, `WsWriteMessageEnd`, `WsWriteMessageStart`, `WsWriteNode`, `WsWriteQualifiedName`, `WsWriteStartAttribute`, `WsWriteStartCData`, `WsWriteStartElement`, `WsWriteText`, `WsWriteType`, `WsWriteValue`, `WsWriteXmlBuffer`, `WsWriteXmlBufferToBytes`, `WsWriteXmlnsAttribute`, `WsXmlStringEquals`
- **Network** (142): `CaptureInterfaceHardwareCrossTimestamp`, `DnsFreeProxyName`, `DnsGetProxyInformation`, `DnsServiceBrowse`, `DnsServiceBrowseCancel`, `DnsServiceCopyInstance`, `DnsServiceRegisterCancel`, `DnsServiceResolve`, `DnsServiceResolveCancel`, `DnsValidateServerStatus`, `FreeInterfaceDnsSettings`, `FwpmConnectionCreateEnumHandle0`, `FwpmConnectionDestroyEnumHandle0`, `FwpmConnectionEnum0`, `FwpmConnectionGetById0`, `FwpmConnectionGetSecurityInfo0`, `FwpmConnectionSetSecurityInfo0`, `FwpmConnectionSubscribe0`, `FwpmConnectionSubscriptionsGet0`, `FwpmConnectionUnsubscribe0`, `FwpmDynamicKeywordSubscribe0`, `FwpmDynamicKeywordUnsubscribe0`, `FwpmIPsecTunnelAdd1`, `FwpmIPsecTunnelAdd2`, `FwpmNetEventEnum1`, `FwpmNetEventEnum2`, `FwpmNetEventEnum3`, `FwpmNetEventSubscribe0`, `FwpmNetEventSubscribe1`, `FwpmNetEventSubscribe2`, `FwpmNetEventSubscriptionsGet0`, `FwpmNetEventUnsubscribe0`, `FwpmProviderContextAdd1`, `FwpmProviderContextAdd2`, `FwpmProviderContextEnum1`, `FwpmProviderContextEnum2`, `FwpmProviderContextGetById1`, `FwpmProviderContextGetById2`, `FwpmProviderContextGetByKey1`, `FwpmProviderContextGetByKey2`, `FwpmSystemPortsGet0`, `FwpmSystemPortsSubscribe0`, `FwpmSystemPortsUnsubscribe0`, `FwpmvSwitchEventSubscribe0`, `FwpmvSwitchEventUnsubscribe0`, `FwpmvSwitchEventsGetSecurityInfo0`, `FwpmvSwitchEventsSetSecurityInfo0`, `GetDefaultCompartmentId`, `GetIfEntry2Ex`, `GetInterfaceActiveTimestampCapabilities`, `GetInterfaceDnsSettings`, `GetInterfaceSupportedTimestampCapabilities`, `GetIpNetworkConnectionBandwidthEstimates`, `GetNetworkConnectivityHint`, `GetNetworkConnectivityHintForInterface`, `GetTcpStatisticsEx2`, `GetUdpStatisticsEx2`, `IPsecDospGetSecurityInfo0`, `IPsecDospGetStatistics0`, `IPsecDospSetSecurityInfo0`, `IPsecDospStateCreateEnumHandle0`, `IPsecDospStateDestroyEnumHandle0`, `IPsecDospStateEnum0`, `IPsecGetStatistics1`, `IPsecKeyManagerAddAndRegister0`, `IPsecKeyManagerGetSecurityInfoByKey0`, `IPsecKeyManagerSetSecurityInfoByKey0`, `IPsecKeyManagerUnregisterAndDelete0`, `IPsecKeyManagersGet0`, `IPsecSaContextAddInbound1`, `IPsecSaContextAddOutbound1`, `IPsecSaContextCreate1`, `IPsecSaContextEnum1`, `IPsecSaContextGetById1`, `IPsecSaContextGetSpi1`, `IPsecSaContextSetSpi0`, `IPsecSaContextSubscribe0`, `IPsecSaContextSubscriptionsGet0`, `IPsecSaContextUnsubscribe0`, `IPsecSaContextUpdate0`, `IPsecSaEnum1`, `IkeextGetStatistics1`, `IkeextSaEnum1`, `IkeextSaEnum2`, `IkeextSaGetById1`, `IkeextSaGetById2`, `InetNtop`, `InetPton`, `NetworkIsolationDiagnoseConnectFailureAndGetInfo`, `NetworkIsolationEnumAppContainers`, `NetworkIsolationEnumerateAppContainerRules`, `NetworkIsolationFreeAppContainers`, `NetworkIsolationGetAppContainerConfig`, `NetworkIsolationGetEnterpriseIdAsync`, `NetworkIsolationGetEnterpriseIdClose`, `NetworkIsolationRegisterForAppContainerChanges`, `NetworkIsolationSetAppContainerConfig`, `NetworkIsolationSetupAppContainerBinaries`, `NetworkIsolationUnregisterForAppContainerChanges`, `NotifyNetworkConnectivityHintChange`, `ProcessSocketNotifications`, `RegisterInterfaceTimestampConfigChange`, `SetInterfaceDnsSettings`, `SocketNotificationRetrieveEvents`, `UnregisterInterfaceTimestampConfigChange`, `WFDCancelOpenSession`, `WFDCloseHandle`, `WFDCloseSession`, `WFDOpenHandle`, `WFDOpenLegacySession`, `WFDStartOpenSession`, `WFDUpdateDeviceVisibility`, `WSAGetFailConnectOnIcmpError`, `WSAGetIPUserMtu`, `WSAGetIcmpErrorInfo`, `WSAGetUdpRecvMaxCoalescedSize`, `WSAGetUdpSendMessageSize`, `WSAGetUnicastReceiveSharing`, `WSASetFailConnectOnIcmpError`, `WSASetIPUserMtu`, `WSASetUdpRecvMaxCoalescedSize`, `WSASetUdpSendMessageSize`, `WSASetUnicastReceiveSharing`, `WlanDeviceServiceCommand`, `WlanGetSupportedDeviceServices`, `WlanHostedNetworkForceStart`, `WlanHostedNetworkForceStop`, `WlanHostedNetworkInitSettings`, `WlanHostedNetworkQueryProperty`, `WlanHostedNetworkQuerySecondaryKey`, `WlanHostedNetworkQueryStatus`, `WlanHostedNetworkRefreshSecuritySettings`, `WlanHostedNetworkSetProperty`, `WlanHostedNetworkSetSecondaryKey`, `WlanHostedNetworkStartUsing`, `WlanHostedNetworkStopUsing`, `WlanRegisterDeviceServiceNotification`, `WlanRegisterVirtualStationNotification`, `getipv4sourcefilter`, `getsourcefilter`, `setipv4sourcefilter`, `setsourcefilter`
- **Video and sound (Media Foundation)** (99): `MFBeginRegisterWorkQueueWithMMCSSEx`, `MFCombineSamples`, `MFCreate2DMediaBuffer`, `MFCreate3GPMediaSink`, `MFCreateAC3MediaSink`, `MFCreateADTSMediaSink`, `MFCreateASFStreamingMediaSink`, `MFCreateASFStreamingMediaSinkActivate`, `MFCreateAVIMediaSink`, `MFCreateAggregateSource`, `MFCreateCameraControlMonitor`, `MFCreateCameraOcclusionStateMonitor`, `MFCreateContentDecryptorContext`, `MFCreateContentProtectionDevice`, `MFCreateFMPEG4MediaSink`, `MFCreateMFByteStreamWrapper`, `MFCreateMP3MediaSink`, `MFCreateMPEG4MediaSink`, `MFCreateMediaBufferFromMediaType`, `MFCreateMediaExtensionActivate`, `MFCreateMediaTypeFromProperties`, `MFCreateMuxSink`, `MFCreateMuxStreamAttributes`, `MFCreateMuxStreamMediaType`, `MFCreateMuxStreamSample`, `MFCreatePropertiesFromMediaType`, `MFCreateRelativePanelWatcher`, `MFCreateSampleCopierMFT`, `MFCreateSensorGroup`, `MFCreateSensorProfile`, `MFCreateSensorProfileCollection`, `MFCreateStreamOnMFByteStream`, `MFCreateStreamOnMFByteStreamEx`, `MFCreateTrackedSample`, `MFCreateTranscodeProfile`, `MFCreateTranscodeSinkActivate`, `MFCreateTranscodeTopology`, `MFCreateTranscodeTopologyFromByteStream`, `MFCreateTransformActivate`, `MFCreateVideoMediaTypeFromBitMapInfoHeaderEx`, `MFCreateVideoSampleAllocatorEx`, `MFCreateVirtualCamera`, `MFCreateWAVEMediaSink`, `MFCreateWICBitmapBuffer`, `MFGetContentProtectionSystemCLSID`, `MFGetLocalId`, `MFGetMFTMerit`, `MFGetPluginControl`, `MFGetSystemId`, `MFGetTopoNodeCurrentType`, `MFGetWorkQueueMMCSSPriority`, `MFIsContentProtectionDeviceSupported`, `MFIsVirtualCameraTypeSupported`, `MFLoadSignedLibrary`, `MFMapDX9FormatToDXGIFormat`, `MFMapDXGIFormatToDX9Format`, `MFPCreateMediaPlayer`, `MFRegisterLocalByteStreamHandler`, `MFRegisterLocalSchemeHandler`, `MFRegisterPlatformWithMMCSS`, `MFSplitSample`, `MFTRegisterLocal`, `MFTRegisterLocalByCLSID`, `MFTUnregisterLocal`, `MFTUnregisterLocalByCLSID`, `MFTranscodeGetAudioOutputAvailableTypes`, `MFUnregisterPlatformFromMMCSS`, `RtwqAddPeriodicCallback`, `RtwqAllocateSerialWorkQueue`, `RtwqAllocateWorkQueue`, `RtwqBeginRegisterWorkQueueWithMMCSS`, `RtwqBeginUnregisterWorkQueueWithMMCSS`, `RtwqCancelWorkItem`, `RtwqCreateAsyncResult`, `RtwqEndRegisterWorkQueueWithMMCSS`, `RtwqGetWorkQueueMMCSSClass`, `RtwqGetWorkQueueMMCSSPriority`, `RtwqGetWorkQueueMMCSSTaskId`, `RtwqInvokeCallback`, `RtwqJoinWorkQueue`, `RtwqLockPlatform`, `RtwqLockSharedWorkQueue`, `RtwqLockWorkQueue`, `RtwqPutWaitingWorkItem`, `RtwqPutWorkItem`, `RtwqRegisterPlatformEvents`, `RtwqRegisterPlatformWithMMCSS`, `RtwqRemovePeriodicCallback`, `RtwqScheduleWorkItem`, `RtwqSetDeadline`, `RtwqSetDeadline2`, `RtwqSetLongRunning`, `RtwqShutdown`, `RtwqStartup`, `RtwqUnjoinWorkQueue`, `RtwqUnlockPlatform`, `RtwqUnlockWorkQueue`, `RtwqUnregisterPlatformEvents`, `RtwqUnregisterPlatformFromMMCSS`
- **Fingerprint and face** (52): `WinBioAcquireFocus`, `WinBioAsyncEnumBiometricUnits`, `WinBioAsyncEnumDatabases`, `WinBioAsyncEnumServiceProviders`, `WinBioAsyncMonitorFrameworkChanges`, `WinBioAsyncOpenFramework`, `WinBioAsyncOpenSession`, `WinBioCancel`, `WinBioCaptureSample`, `WinBioCaptureSampleWithCallback`, `WinBioCloseFramework`, `WinBioCloseSession`, `WinBioControlUnit`, `WinBioControlUnitPrivileged`, `WinBioDeleteTemplate`, `WinBioEnrollBegin`, `WinBioEnrollCapture`, `WinBioEnrollCaptureWithCallback`, `WinBioEnrollCommit`, `WinBioEnrollDiscard`, `WinBioEnrollSelect`, `WinBioEnumBiometricUnits`, `WinBioEnumDatabases`, `WinBioEnumEnrollments`, `WinBioEnumServiceProviders`, `WinBioFree`, `WinBioGetCredentialState`, `WinBioGetDomainLogonSetting`, `WinBioGetEnabledSetting`, `WinBioGetEnrolledFactors`, `WinBioGetLogonSetting`, `WinBioGetProperty`, `WinBioIdentify`, `WinBioIdentifyWithCallback`, `WinBioLocateSensor`, `WinBioLocateSensorWithCallback`, `WinBioLockUnit`, `WinBioLogonIdentifiedUser`, `WinBioMonitorPresence`, `WinBioOpenSession`, `WinBioRegisterEventMonitor`, `WinBioReleaseFocus`, `WinBioRemoveAllCredentials`, `WinBioRemoveAllDomainCredentials`, `WinBioRemoveCredential`, `WinBioSetCredential`, `WinBioSetProperty`, `WinBioUnlockUnit`, `WinBioUnregisterEventMonitor`, `WinBioVerify`, `WinBioVerifyWithCallback`, `WinBioWait`
- **Rights and accounts** (50): `AddResourceAttributeAce`, `AddScopedPolicyIDAce`, `AuthzFreeCentralAccessPolicyCache`, `AuthzInitializeCompoundContext`, `AuthzInitializeRemoteResourceManager`, `AuthzInitializeResourceManagerEx`, `AuthzModifyClaims`, `AuthzModifySecurityAttributes`, `AuthzModifySids`, `AuthzRegisterCapChangeNotification`, `AuthzSetAppContainerInformation`, `AuthzUnregisterCapChangeNotification`, `CveEventWrite`, `NetAddServiceAccount`, `NetCreateProvisioningPackage`, `NetEnumerateServiceAccounts`, `NetIsServiceAccount`, `NetProvisionComputerAccount`, `NetQueryServiceAccount`, `NetRemoveServiceAccount`, `NetRequestOfflineDomainJoin`, `NetRequestProvisioningPackageInstall`, `SspiGetCredUIContext`, `SspiIsPromptingNeeded`, `SspiPromptForCredentialsA`, `SspiPromptForCredentialsW`, `SspiUnmarshalCredUIContext`, `SspiUpdateCredentials`, `WTSCreateListenerA`, `WTSCreateListenerW`, `WTSEnableChildSessions`, `WTSEnumerateListenersA`, `WTSEnumerateListenersW`, `WTSEnumerateProcessesExA`, `WTSEnumerateProcessesExW`, `WTSEnumerateSessionsExA`, `WTSEnumerateSessionsExW`, `WTSFreeMemoryExA`, `WTSFreeMemoryExW`, `WTSGetChildSessionId`, `WTSGetListenerSecurityA`, `WTSGetListenerSecurityW`, `WTSIsChildSessionsEnabled`, `WTSOpenServerExA`, `WTSOpenServerExW`, `WTSQueryListenerConfigA`, `WTSQueryListenerConfigW`, `WTSSetListenerSecurityA`, `WTSSetListenerSecurityW`, `WTSSetRenderHint`
- **Devices and drivers** (48): `CM_Delete_Device_Interface_Key_ExA`, `CM_Delete_Device_Interface_Key_ExW`, `CM_Get_Class_Property_ExW`, `CM_Get_Class_Property_Keys_Ex`, `CM_Get_DevNode_Property_ExW`, `CM_Get_DevNode_Property_Keys_Ex`, `CM_Get_Device_Interface_Property_ExW`, `CM_Get_Device_Interface_Property_Keys_ExW`, `CM_Open_Device_Interface_Key_ExA`, `CM_Open_Device_Interface_Key_ExW`, `CM_Set_Class_Property_ExW`, `CM_Set_DevNode_Property_ExW`, `CM_Set_Device_Interface_Property_ExW`, `DevCloseObjectQuery`, `DevCreateObjectQuery`, `DevCreateObjectQueryEx`, `DevCreateObjectQueryFromId`, `DevCreateObjectQueryFromIdEx`, `DevCreateObjectQueryFromIds`, `DevCreateObjectQueryFromIdsEx`, `DevFindProperty`, `DevFreeObjects`, `DevGetObjectPropertiesEx`, `DevGetObjects`, `DevGetObjectsEx`, `DiUninstallDevice`, `DiUninstallDriverA`, `DiUninstallDriverW`, `SwDeviceClose`, `SwDeviceCreate`, `SwDeviceGetLifetime`, `SwDeviceInterfacePropertySet`, `SwDeviceInterfaceRegister`, `SwDeviceInterfaceSetState`, `SwDevicePropertySet`, `SwDeviceSetLifetime`, `SwMemFree`, `WinUsb_GetAdjustedFrameNumber`, `WinUsb_GetCurrentFrameNumber`, `WinUsb_GetCurrentFrameNumberAndQpc`, `WinUsb_ReadIsochPipe`, `WinUsb_ReadIsochPipeAsap`, `WinUsb_RegisterIsochBuffer`, `WinUsb_StartTrackingForTimeSync`, `WinUsb_StopTrackingForTimeSync`, `WinUsb_UnregisterIsochBuffer`, `WinUsb_WriteIsochPipe`, `WinUsb_WriteIsochPipeAsap`
- **Explorer, taskbar and folders** (46): `PSGetImageReferenceForValue`, `PSPropertyBag_Delete`, `PSPropertyBag_ReadBOOL`, `PSPropertyBag_ReadBSTR`, `PSPropertyBag_ReadDWORD`, `PSPropertyBag_ReadGUID`, `PSPropertyBag_ReadInt`, `PSPropertyBag_ReadLONG`, `PSPropertyBag_ReadPOINTL`, `PSPropertyBag_ReadPOINTS`, `PSPropertyBag_ReadPropertyKey`, `PSPropertyBag_ReadRECTL`, `PSPropertyBag_ReadSHORT`, `PSPropertyBag_ReadStr`, `PSPropertyBag_ReadStrAlloc`, `PSPropertyBag_ReadStream`, `PSPropertyBag_ReadType`, `PSPropertyBag_ReadULONGLONG`, `PSPropertyBag_ReadUnknown`, `PSPropertyBag_WriteBOOL`, `PSPropertyBag_WriteBSTR`, `PSPropertyBag_WriteDWORD`, `PSPropertyBag_WriteGUID`, `PSPropertyBag_WriteInt`, `PSPropertyBag_WriteLONG`, `PSPropertyBag_WritePOINTL`, `PSPropertyBag_WritePOINTS`, `PSPropertyBag_WritePropertyKey`, `PSPropertyBag_WriteRECTL`, `PSPropertyBag_WriteSHORT`, `PSPropertyBag_WriteStr`, `PSPropertyBag_WriteStream`, `PSPropertyBag_WriteULONGLONG`, `PSPropertyBag_WriteUnknown`, `PropVariantToWinRTPropertyValue`, `SHAssocEnumHandlersForProtocolByApplication`, `SHGetAssocKeys`, `SHGetItemFromDataObject`, `SHGetItemFromObject`, `SHGlobalCounterDecrement`, `SHGlobalCounterGetValue`, `SHGlobalCounterIncrement`, `SHResolveLibrary`, `SHShowManageLibraryUI`, `StgMakeUniqueName`, `WinRTPropertyValueToPropVariant`
- **Windows components (COM, Windows Runtime)** (36): `CStdAsyncStubBuffer2_Connect`, `CStdAsyncStubBuffer2_Disconnect`, `CStdAsyncStubBuffer2_Release`, `CStdAsyncStubBuffer_AddRef`, `CStdAsyncStubBuffer_Connect`, `CStdAsyncStubBuffer_Disconnect`, `CStdAsyncStubBuffer_Invoke`, `CStdAsyncStubBuffer_QueryInterface`, `CStdAsyncStubBuffer_Release`, `CStdStubBuffer2_Connect`, `CStdStubBuffer2_CountRefs`, `CStdStubBuffer2_Disconnect`, `CStdStubBuffer2_QueryInterface`, `CoAllowUnmarshalerCLSID`, `CoCreateInstanceFromApp`, `CoRegisterDeviceCatalog`, `CoRevokeDeviceCatalog`, `GetActivationFactory`, `HSTRING_UserFree`, `HSTRING_UserFree64`, `HSTRING_UserMarshal`, `HSTRING_UserMarshal64`, `HSTRING_UserSize`, `HSTRING_UserSize64`, `HSTRING_UserUnmarshal`, `HSTRING_UserUnmarshal64`, `OleGetClipboardWithEnterpriseInfo`, `RoClearError`, `RoFreeParameterizedTypeExtra`, `RoGetActivatableClassRegistration`, `RoGetServerActivatableClasses`, `RoParameterizedTypeExtraGetTypeSignature`, `RoResolveRestrictedErrorInfoReference`, `WindowsInspectString`, `WindowsInspectString2`, `WindowsReplaceString`
- **Cloud files (OneDrive-like folders)** (33): `CfCloseHandle`, `CfConnectSyncRoot`, `CfConvertToPlaceholder`, `CfCreatePlaceholders`, `CfDisconnectSyncRoot`, `CfExecute`, `CfGetCorrelationVector`, `CfGetPlaceholderInfo`, `CfGetPlaceholderRangeInfo`, `CfGetPlaceholderStateFromAttributeTag`, `CfGetPlaceholderStateFromFileInfo`, `CfGetPlaceholderStateFromFindData`, `CfGetPlatformInfo`, `CfGetSyncRootInfoByHandle`, `CfGetSyncRootInfoByPath`, `CfGetTransferKey`, `CfGetWin32HandleFromProtectedHandle`, `CfHydratePlaceholder`, `CfOpenFileWithOplock`, `CfQuerySyncProviderStatus`, `CfReferenceProtectedHandle`, `CfRegisterSyncRoot`, `CfReleaseProtectedHandle`, `CfReleaseTransferKey`, `CfReportProviderProgress`, `CfReportSyncStatus`, `CfRevertPlaceholder`, `CfSetCorrelationVector`, `CfSetInSyncState`, `CfSetPinState`, `CfUnregisterSyncRoot`, `CfUpdatePlaceholder`, `CfUpdateSyncProviderStatus`
- **Windows' basic functions** (30): `AddIntegrityLabelToBoundaryDescriptor`, `CeipIsOptedIn`, `CreateUmsCompletionList`, `CreateUmsThreadContext`, `DeleteUmsCompletionList`, `DeleteUmsThreadContext`, `DequeueUmsCompletionListItems`, `DisableThreadProfiling`, `EnableProcessOptionalXStateFeatures`, `EnableThreadProfiling`, `EnterUmsSchedulingMode`, `ExecuteUmsThread`, `GetCommPorts`, `GetCurrentUmsThread`, `GetNextUmsListItem`, `GetSystemWow64Directory2A`, `GetSystemWow64Directory2W`, `GetThreadEnabledXStateFeatures`, `GetUmsCompletionListEvent`, `GetUmsSystemThreadInformation`, `OpenCommPort`, `OperationEnd`, `OperationStart`, `QueryThreadProfiling`, `QueryUmsThreadInformation`, `ReadThreadProfilingData`, `SetUmsThreadInformation`, `UmsThreadYield`, `Wow64GetThreadSelectorEntry`, `Wow64SetThreadDefaultGuestMachine`
- **Web access** (26): `HttpDeclarePush`, `HttpDelegateRequestEx`, `HttpFindUrlGroupId`, `HttpPrepareUrl`, `HttpUpdateServiceConfiguration`, `InternetFreeCookies`, `InternetGetCookieEx2`, `InternetSetCookieEx2`, `WebSocketAbortHandle`, `WebSocketBeginClientHandshake`, `WebSocketBeginServerHandshake`, `WebSocketCompleteAction`, `WebSocketCreateClientHandle`, `WebSocketCreateServerHandle`, `WebSocketDeleteHandle`, `WebSocketEndClientHandshake`, `WebSocketEndServerHandshake`, `WebSocketGetAction`, `WebSocketGetGlobalProperty`, `WebSocketReceive`, `WebSocketSend`, `WinHttpAddRequestHeadersEx`, `WinHttpFreeQueryConnectionGroupResult`, `WinHttpQueryConnectionGroup`, `WinHttpQueryHeadersEx`, `WinHttpReadDataEx`
- **Virtual disks and machines** (26): `AddVirtualDiskParent`, `ApplySnapshotVhdSet`, `AttachVirtualDisk`, `BreakMirrorVirtualDisk`, `CompactVirtualDisk`, `CreateVirtualDisk`, `DeleteSnapshotVhdSet`, `DeleteVirtualDiskMetadata`, `DetachVirtualDisk`, `EnumerateVirtualDiskMetadata`, `ExpandVirtualDisk`, `GetStorageDependencyInformation`, `GetVirtualDiskInformation`, `GetVirtualDiskMetadata`, `GetVirtualDiskOperationProgress`, `GetVirtualDiskPhysicalPath`, `MergeVirtualDisk`, `MirrorVirtualDisk`, `ModifyVhdSet`, `OpenVirtualDisk`, `QueryChangesVirtualDisk`, `RawSCSIVirtualDisk`, `ResizeVirtualDisk`, `SetVirtualDiskInformation`, `SetVirtualDiskMetadata`, `TakeSnapshotVhdSet`
- **Event tracing** (25): `OpenTraceFromBufferStream`, `OpenTraceFromFile`, `OpenTraceFromRealTimeLogger`, `OpenTraceFromRealTimeLoggerWithAllocationOptions`, `ProcessTraceAddBufferToBufferStream`, `ProcessTraceBufferDecrementReference`, `ProcessTraceBufferIncrementReference`, `QueryTraceProcessingHandle`, `TdhAggregatePayloadFilters`, `TdhCleanupPayloadEventFilterDescriptor`, `TdhCloseDecodingHandle`, `TdhCreatePayloadFilter`, `TdhDeletePayloadFilter`, `TdhEnumerateManifestProviderEvents`, `TdhEnumerateProviderFilters`, `TdhFormatProperty`, `TdhGetDecodingParameter`, `TdhGetManifestEventInformation`, `TdhGetWppMessage`, `TdhGetWppProperty`, `TdhLoadManifest`, `TdhLoadManifestFromBinary`, `TdhOpenDecodingHandle`, `TdhSetDecodingParameter`, `TdhUnloadManifest`
- **Touch and pen** (23): `AddPointerInteractionContext`, `BufferPointerPacketsInteractionContext`, `CreateInteractionContext`, `DestroyInteractionContext`, `GetCrossSlideParameterInteractionContext`, `GetInertiaParameterInteractionContext`, `GetInteractionConfigurationInteractionContext`, `GetMouseWheelParameterInteractionContext`, `GetPropertyInteractionContext`, `GetStateInteractionContext`, `ProcessBufferedPacketsInteractionContext`, `ProcessInertiaInteractionContext`, `ProcessPointerFramesInteractionContext`, `RegisterOutputCallbackInteractionContext`, `RemovePointerInteractionContext`, `ResetInteractionContext`, `SetCrossSlideParametersInteractionContext`, `SetInertiaParameterInteractionContext`, `SetInteractionConfigurationInteractionContext`, `SetMouseWheelParameterInteractionContext`, `SetPivotInteractionContext`, `SetPropertyInteractionContext`, `StopInteractionContext`
- **Virus scanner** (20): `AmsiCloseSession`, `AmsiInitialize`, `AmsiNotifyOperation`, `AmsiOpenSession`, `AmsiResultIsMalware`, `AmsiScanBuffer`, `AmsiScanString`, `AmsiUninitialize`, `WldpCanExecuteBuffer`, `WldpCanExecuteFile`, `WldpCanExecuteStream`, `WldpGetApplicationSettingBoolean`, `WldpGetApplicationSettingStringList`, `WldpGetApplicationSettingStringSet`, `WldpGetLockdownPolicy`, `WldpIsClassInApprovedList`, `WldpIsDynamicCodePolicyEnabled`, `WldpQueryDynamicCodeTrust`, `WldpQueryWindowsLockdownMode`, `WldpSetDynamicCodeTrust`
- **Store apps (packages)** (16): `AddPackageDependency`, `AddPackageDependency2`, `DeletePackageDependency`, `GetCurrentPackageInfo2`, `GetCurrentPackagePath2`, `GetIdForPackageDependencyContext`, `GetPackageInfo2`, `GetPackagePathByFullName2`, `GetResolvedPackageFullNameForPackageDependency`, `GetStagedPackageOrigin`, `GetStagedPackagePathByFullName2`, `RemovePackageDependency`, `TryCreatePackageDependency`, `VerifyApplicationUserModelId`, `VerifyPackageId`, `VerifyPackageRelativeApplicationId`
- **Files and folders** (15): `CopyFileFromAppW`, `CreateDirectory2A`, `CreateDirectory2W`, `CreateDirectoryFromAppW`, `CreateFileFromAppW`, `DeleteFile2A`, `DeleteFile2W`, `FindFirstFileExFromAppW`, `GetFileAttributesExFromAppW`, `MoveFileFromAppW`, `RemoveDirectory2A`, `RemoveDirectory2W`, `RemoveDirectoryFromAppW`, `ReplaceFileFromAppW`, `SetFileAttributesFromAppW`
- **Encryption and certificates** (15): `BCryptCreateMultiHash`, `BCryptDecapsulate`, `BCryptEncapsulate`, `BCryptProcessMultiOperations`, `CertFreeCertificateChainList`, `CertSelectCertificateChains`, `CryptExportPublicKeyInfoFromBCryptKeyHandle`, `NCryptGetProtectionDescriptorInfo`, `NCryptQueryProtectionDescriptorName`, `NCryptRegisterProtectionDescriptorName`, `NCryptStreamClose`, `NCryptStreamOpenToProtect`, `NCryptStreamOpenToUnprotect`, `NCryptStreamUpdate`, `SslGetServerIdentity`
- **Bluetooth** (13): `BluetoothGATTAbortReliableWrite`, `BluetoothGATTBeginReliableWrite`, `BluetoothGATTEndReliableWrite`, `BluetoothGATTGetCharacteristicValue`, `BluetoothGATTGetCharacteristics`, `BluetoothGATTGetDescriptorValue`, `BluetoothGATTGetDescriptors`, `BluetoothGATTGetIncludedServices`, `BluetoothGATTGetServices`, `BluetoothGATTRegisterEvent`, `BluetoothGATTSetCharacteristicValue`, `BluetoothGATTSetDescriptorValue`, `BluetoothGATTUnregisterEvent`
- **Talking to other programs** (13): `NdrAsyncClientCall2`, `NdrClientCall4`, `NdrDcomAsyncClientCall2`, `NdrMesProcEncodeDecode4`, `RpcImpersonateClientContainer`, `RpcRevertContainerImpersonation`, `RpcServerInterfaceGroupActivate`, `RpcServerInterfaceGroupClose`, `RpcServerInterfaceGroupCreateA`, `RpcServerInterfaceGroupCreateW`, `RpcServerInterfaceGroupDeactivate`, `RpcServerInterfaceGroupInqBindings`, `RpcServerRegisterIf3`
- **Fast file access (IoRing)** (12): `BuildIoRingCancelRequest`, `BuildIoRingReadFile`, `BuildIoRingRegisterBuffers`, `BuildIoRingRegisterFileHandles`, `CloseIoRing`, `CreateIoRing`, `GetIoRingInfo`, `IsIoRingOpSupported`, `PopIoRingCompletion`, `QueryIoRingCapabilities`, `SetIoRingCompletionEvent`, `SubmitIoRing`
- **Accessibility** (12): `AccNotifyTouchInteraction`, `AccSetRunningUtilityState`, `MagGetFullscreenColorEffect`, `MagGetFullscreenTransform`, `MagGetInputTransform`, `MagSetFullscreenColorEffect`, `MagSetFullscreenTransform`, `MagSetInputTransform`, `MagShowSystemCursor`, `UiaIAccessibleFromProvider`, `UiaProviderForNonClient`, `UiaProviderFromIAccessible`
- **Memory** (9): `AllocateUserPhysicalPages2`, `CallEnclave`, `DeleteEnclave`, `LoadEnclaveImageA`, `LoadEnclaveImageW`, `MapViewOfFile2`, `QueryVirtualMemoryInformation`, `SetProcessValidCallTargets`, `TerminateEnclave`
- **Window composition** (8): `CreatePresentationFactory`, `DECLSPEC_XFGVIRT`, `IIndependentFlipFramePresentStatistics_GetDisplayedTime_Proxy`, `IIndependentFlipFramePresentStatistics_GetDisplayedTime_Stub`, `IIndependentFlipFramePresentStatistics_GetOutputAdapterLUID_Proxy`, `IIndependentFlipFramePresentStatistics_GetOutputAdapterLUID_Stub`, `IIndependentFlipFramePresentStatistics_GetPresentDuration_Proxy`, `IIndependentFlipFramePresentStatistics_GetPresentDuration_Stub`
- **Window frames (Aero, dark mode)** (8): `DwmGetUnmetTabRequirements`, `DwmRenderGesture`, `DwmShowContact`, `DwmTetherContact`, `DwmTransitionOwnedWindow`, `GetThemeAnimationProperty`, `GetThemeAnimationTransform`, `GetThemeTimingFunction`
- **Power and battery** (8): `EFFECTIVE_POWER_MODE_CALLBACK`, `PowerGetUserConfiguredACPowerMode`, `PowerGetUserConfiguredDCPowerMode`, `PowerIsSettingRangeDefined`, `PowerReportThermalEvent`, `PowerSetUserConfiguredACPowerMode`, `PowerSetUserConfiguredDCPowerMode`, `PowerSettingAccessCheckEx`
- **Errors and debugging** (7): `SymAddSourceStreamA`, `WerFreeString`, `WerStoreClose`, `WerStoreGetFirstReportKey`, `WerStoreGetNextReportKey`, `WerStoreOpen`, `WerStoreQueryReportMetadataV2`
- **Programs and threads** (7): `FreeMemoryJobObject`, `GetNumaNodeProcessorMask2`, `QueryIoRateControlInformationJobObject`, `QueryProtectedPolicy`, `QueueUserAPC2`, `SetIoRateControlInformationJobObject`, `SetProtectedPolicy`
- **Registry, rights and services** (7): `AuditQueryGlobalSaclA`, `AuditQueryGlobalSaclW`, `AuditSetGlobalSaclA`, `AuditSetGlobalSaclW`, `LsaGetAppliedCAPIDs`, `LsaLookupSids2`, `LsaQueryCAPs`
- **Installing programs** (6): `MsiEnumClientsExA`, `MsiEnumClientsExW`, `MsiEnumComponentsExA`, `MsiEnumComponentsExW`, `MsiGetComponentPathExA`, `MsiGetComponentPathExW`
- **Services** (5): `GetServiceDirectory`, `GetServiceRegistryStateKey`, `GetSharedServiceDirectory`, `GetSharedServiceRegistryStateKey`, `QueryServiceDynamicInformation`
- **Windows and dialogs** (5): `RegisterPointerInputTargetEx`, `SetAdditionalForegroundBoostProcesses`, `SetProcessRestrictionExemption`, `SetThreadCursorCreationScaling`, `UnregisterPointerInputTargetEx`
- **Asking about this PC** (4): `GetDeveloperDriveEnablementState`, `GetIntegratedDisplaySize`, `InstallELAMCertificateInfo`, `SetSystemTimeAdjustmentPrecise`
- **Windows' inner functions (ntdll)** (4): `RtlEthernetAddressToStringA`, `RtlEthernetAddressToStringW`, `RtlEthernetStringToAddressA`, `RtlEthernetStringToAddressW`
- **Screen scaling (DPI)** (4): `CreateRandomAccessStreamOnFile`, `CreateRandomAccessStreamOverStream`, `GetProcessReference`, `SetProcessReference`
- **Security chip (TPM)** (3): `Tbsi_Get_OwnerAuth`, `Tbsi_Get_TCG_Log_Ex`, `Tbsi_Revoke_Attestation`
- **Date and time** (3): `ConvertAuxiliaryCounterToPerformanceCounter`, `ConvertPerformanceCounterToAuxiliaryCounter`, `QueryAuxiliaryCounterFrequency`
- **Machine learning** (2): `DMLCreateDevice`, `DMLCreateDevice1`
- **Graphics card and screens (DXGI)** (2): `DXGIDisableVBlankVirtualization`, `DXGIGetDebugInterface`
- **Direct2D drawing** (2): `D2D1ComputeMaximumScaleFactor`, `D2D1GetGradientMeshInteriorPointsFromCoonsPatch`
- **Windows' inner parts** (2): `SCardGetReaderDeviceInstanceId`, `SCardGetReaderDeviceInstanceIdW`
- **Languages and text** (2): `ImmDisableLegacyIME`, `LoadStringByReference`
- **Printing** (2): `PTGetPrintDeviceCapabilities`, `PTGetPrintDeviceResources`
- **Direct3D 11 graphics** (1): `D3DDisassemble11Trace`
- **Loading DLLs** (1): `QueryOptionalDelayLoadedAPI`
- **Sound** (1): `sndOpenSound`

Function data: [MicrosoftDocs/sdk-api](https://github.com/MicrosoftDocs/sdk-api), (c) Microsoft Corporation, [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/).
