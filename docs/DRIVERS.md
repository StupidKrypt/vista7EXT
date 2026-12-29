# Driver Support on Windows Vista, 7, and 8/8.1

VistaExt is strictly a **user-mode** compatibility layer. It ships **zero kernel-mode drivers** (`.sys`) and never modifies boot-critical registry hives or Windows kernel binaries, so it cannot leave a system unbootable.

This document clearly separates what VistaExt does (and can safely extend) in **user mode** from what requires **kernel-mode** drivers, and explains the exact **x64 driver-signing rules** on Vista, Windows 7, and Windows 8/8.1.

---

## 1. User-Mode Driver & Hardware Compatibility (Shipped in VistaExt)

Many modern applications and hardware utilities fail on Vista/7/8 not because a kernel driver is missing, but because modern **user-mode device enumeration, graphics, input, and setup APIs** are missing. VistaExt provides safe user-mode implementations for these:

| Component | Target OS | What It Enables |
|---|---|---|
| `cfgmgrvx.dll` (`cfgmgr32.dll` companion) | Vista, 7 | Backports `CM_Register_Notification` / `CM_Unregister_Notification` (bridging to `RegisterDeviceNotificationW` via hidden notification window) and `CM_Get_Device_Interface_List_SizeW`/`CM_Get_Device_Interface_ListW` modern wrappers. Enables USB/HID/audio hot-plug in Chromium WebUSB/WebHID/WebBluetooth, Discord audio hot-swap, Steam Input, and modern peripheral apps. |
| `dxcrvx.dll` (`dxcore.dll` private DLL) | Vista, 7, 8 | Implements `DXCoreCreateAdapterFactory`, `IDXCoreAdapterFactory`, `IDXCoreAdapterList`, `IDXCoreAdapter` over DXGI 1.x + WDDM level reporting (WDDM 1.0/1.1 on Vista, 1.1 on Win7, 1.2 on Win8, 1.3 on Win8.1). Lets Chromium, Vulkan/OpenCL loaders, and modern GPUs enumerate adapters without crashing. |
| `d11vx.dll` + `dxvx.dll` (`d3d11.dll` / `dxgi.dll`) | Vista, 7, 8 | Windows' own Direct3D 11 device and DXGI objects, with the newer DXGI interfaces (`IDXGIFactory2`-`6`, `IDXGISwapChain1`-`4`) added to the same objects. Feature levels and creation flags this Windows does not know are left out; flip-model, waitable and composition swap chains become the nearest thing it has. Nothing is claimed that Windows or the driver cannot do (no `ID3D11Device1`-`5`, HDR or tearing beyond Windows' own). **A PC without a graphics driver**: Vista and 7 list no adapter at all; there programs get the software one (WARP), as on Windows 8 and later. A working driver is never replaced by it (`VX_WARP_FALLBACK=0`: never software; `=1`: whenever the card's device fails). Unity 6 uses `ID3D11Device1` without looking whether it got one; where Direct3D is 11.0, `UnityPlayer.dll` (and only it) gets one that passes every call to the real device and claims nothing of 11.1. |
| `xinpvx.dll` (`xinput1_4.dll` private DLL) | Vista, 7 | Bridges modern `xinput1_4.dll` imports (Steam, games, Chromium Gamepad API) to native `xinput1_3.dll` / `xinput9_1_0.dll` + battery/audio stubs. |
| `advapivx.dll` + `vxauto`: drivers for newer Windows | Vista, 7, 8 | A driver made for Windows 10 can stop an older Windows from starting. Two things help: the service leaves setups alone that have the word "driver" in their name or description, and a program VistaExt runs cannot register a driver that starts with Windows and does not fit it. **That is not complete:** driver setups of other names, and drivers installed by Windows' own tools (`pnputil`, `.inf` files), are not checked. Install only drivers made for your Windows. |
| `powrvx.dll` (`powrprof.dll` companion) | Vista, 7, 8 | Modern power notification (`PowerRegisterSuspendResumeNotification`) and Win10+ overlay scheme queries (`PowerGetActualOverlayScheme`, `PowerGetEffectiveOverlayScheme`) used by Chromium power monitor and laptop utilities. |
| `mmdvx.dll` (`mmdevapi.dll` companion) | Vista, 7 | Windows 8's `ActivateAudioInterfaceAsync`: an audio device opened by its path (the default speakers or microphone, or one device), answered on another thread. Discord's `discord_media_core.dll` imports it. |

### Future Safe User-Mode Extensions (Possible Without Kernel Risk)
- **UMDF (User-Mode Driver Framework) / WinUSB wrappers**: Apps talking to custom USB/HID devices via `winusb.dll` or `hid.dll` can be extended purely in user mode if newer `WinUsb_*` or `HidD_*` functions are needed.
- **Direct3D 12 -> Vulkan / D3D11 translation**: `d3d12.dll` (`src/d3d12/d3d12.c`) passes calls on to another `d3d12.dll` named in the variable `VX_D3D12_BACKEND` (vkd3d-proton's, for example; not tried on real hardware yet) for GPUs with Vulkan-capable drivers (NVIDIA Kepler+, AMD GCN+, Intel Skylake+ on Win7/8).
- **WIA / Media Foundation / WASAPI audio**: Additional user-mode `mfplat.dll` (`mfpvx.dll`) MFT and WASAPI device-topology helpers can be added safely in user mode.

---

## 2. Kernel-Mode Drivers (Out of Scope for VistaExt — Reference Guide)

True support for **newer hardware classes** that require kernel-mode drivers cannot be done from user mode:

| Hardware Class | Why Kernel Mode Is Needed | Community / Official Options on Vista / 7 / 8 |
|---|---|---|
| **NVMe SSDs** | Storage miniport (`storport.sys`) required during early boot | Win7: Official Microsoft hotfix `KB2990941` + `KB3087873` (or community backported `stornvme.sys` / vendor NVMe drivers like Samsung/Intel/Micron Win7 drivers). Win8/8.1: built-in `stornvme.sys`. Vista: requires community-backported `storport`/`stornvme` (high boot risk). |
| **USB 3.0 / 3.1 / 3.2 (xHCI)** | Kernel PCI/USB host controller driver (`usbxhci.sys`, `ucx01000.sys`) | Win8/8.1: built-in `usbxhci.sys`. Win7: vendor xHCI drivers (Intel/AMD/ASMedia/Renesas) or backported Win8 USB3 stack. Vista: no inbox xHCI; requires third-party/backported stack. |
| **Modern GPUs (WDDM 2.0+)** | Kernel display miniport (`dxgkrnl.sys` + vendor `.sys`) | Last official drivers: NVIDIA R470 (Win7/8), R368 (Vista); AMD Adrenalin 22.6.1 (Win7/8), Catalyst 13.12 (Vista). Newer WDDM 2.x/3.x kernel drivers depend on Win10 `dxgkrnl.sys` interfaces that do not exist on NT 6.0–6.3. |
| **Modern Wi-Fi 6/6E & 2.5G/10G NICs** | NDIS 6.50+ / NetAdapterCx kernel miniport | Vista supports NDIS 6.0/6.1, Win7 supports NDIS 6.20, Win8/8.1 supports NDIS 6.30. Drivers compiled for NDIS 6.40+ or NetAdapterCx (`netadaptercx.sys`) cannot load without kernel shims or NDIS 6.20/6.30 vendor builds (e.g. Realtek/Intel Win7/8 INF packages). |
| **Modern Chipsets / ACPI / PCIe** | `acpi.sys` / `pci.sys` kernel bus drivers | Some modern UEFI/ACPI 6.x motherboards fail with `STOP 0xA5` (`ACPI_BIOS_ERROR`) on Vista/7 due to newer AML opcodes; only a patched `acpi.sys` or BIOS/UEFI CSM compatibility mode resolves this. |

**Why VistaExt does NOT ship kernel-mode shims or patched `.sys` files:**
1. A mismatch in `ntoskrnl.exe` / `hal.dll` / `dxgkrnl.sys` / `acpi.sys` causes an immediate bugcheck (BSOD) before Windows reaches Safe Mode.
2. Microsoft's PatchGuard (Kernel Patch Protection, KPP) on 64-bit Vista/7/8 intentionally bugchecks (`STOP 0x109 CRITICAL_STRUCTURE_CORRUPTION`) if core kernel structures or system modules are hooked at runtime.
3. Unsigned or improperly cross-signed `.sys` drivers are blocked at boot on x64 systems (see Section 3).

---

## 3. x64 Kernel-Mode Driver Signing Requirements (KMCS)

On **32-bit (x86)** Vista, Windows 7, and Windows 8/8.1, kernel-mode code signing is not strictly enforced at boot (a warning dialog is shown during INF installation).

On **64-bit (x64)** editions, **Kernel-Mode Code Signing (KMCS)** is strictly enforced by the Windows loader (`winload.exe` / `ci.dll`):

### Windows Vista x64 (SP2)
- **Default enforcement**: All `.sys` drivers must be signed with a certificate chaining to a **Microsoft Cross-Certificate** (SHA-1 by default).
- **SHA-2 support**: Vista SP2 RTM only understands **SHA-1** signatures. To load modern SHA-256 signed drivers (such as official drivers signed after 2016), the user must install the Server 2008 / Vista SHA-2 updates (`KB4474419` / `KB4039648` equivalent where applicable) or use SHA-1 dual-signed drivers.
- **Loading self-signed / community backported drivers**:
  1. Either press **F8** at boot and select **"Disable Driver Signature Enforcement"** (temporary, one boot only), **or**
  2. Enable Test Signing Mode permanently (administrator command prompt):
     ```cmd
     bcdedit /set testsigning on
     ```
     and install the driver's test root certificate into `Local Machine -> Trusted Root Certification Authorities` and `Trusted Publishers` (`certmgr.msc` / `certutil -addstore`).

### Windows 7 x64 (SP1)
- **Default enforcement**: KMCS requires a Microsoft cross-signed Authenticode signature.
- **SHA-2 support**: Required updates **`KB4474419`** (SHA-2 code signing support) and **`KB4490628`** (Servicing Stack Update) MUST be installed before loading SHA-256 signed drivers (including almost all 2019+ hardware drivers and Microsoft's own security updates).
- **Boot-time unsigned / test-signed drivers**:
  - Temporary: **F8** -> **"Disable Driver Signature Enforcement"**.
  - Persistent test-signed: `bcdedit /set testsigning on` + trust the test root cert (displays the "Test Mode" watermark in the bottom-right corner; some anti-cheat systems refuse to run while Test Mode is active).

### Windows 8 / 8.1 x64
- **Default enforcement**: Same KMCS cross-signing rules as Windows 7 (SHA-256 is supported natively out of the box), **PLUS UEFI Secure Boot** on UEFI systems.
- **Secure Boot restriction**: When **UEFI Secure Boot** is enabled in firmware, Windows **blocks** `bcdedit /set testsigning on` (`The value is protected by Secure Boot policy and cannot be modified or deleted`) and blocks unsigned boot drivers.
- **What the user must do to run test-signed / community drivers on Win8/8.1 x64**:
  1. Temporary (one boot): Hold **Shift** while clicking **Restart** -> *Troubleshoot -> Advanced options -> Startup Settings -> Restart -> Press 7 ("Disable driver signature enforcement")*.
  2. Persistent test-signed: Disable **Secure Boot** in UEFI/BIOS firmware settings first, then run `bcdedit /set testsigning on` from an elevated Command Prompt and install the test certificate into Local Machine Trusted Root + Trusted Publishers.

> **Important warning for users**: Before installing any third-party or backported kernel driver (`.sys`), always create a **System Restore point** and keep a bootable Windows installation USB/DVD handy so you can revert via WinRE (`dism /Image:C:\ /Remove-Driver` or System Restore) if a kernel driver causes a boot failure.
