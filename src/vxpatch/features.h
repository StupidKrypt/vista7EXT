/* features.h - what a function is for, in words for a person: by its header first (from
 * third_party/winapi), then by its DLL. A name ending in '*' is the start of one; the first that fits counts. */
#ifndef FEATURES_H
#define FEATURES_H
static const struct { const char *name, *area; } g_area_header[] = {
    { "fileapi*", "Files and folders" }, { "winioctl.h", "Files and folders" }, { "ioapiset.h", "Files and folders" },
    { "fileextd.h", "Files and folders" }, { "winefs.h", "Files and folders" },
    { "processthreadsapi.h", "Programs and threads" }, { "threadpool*", "Programs and threads" }, { "jobapi*", "Programs and threads" },
    { "tlhelp32.h", "Programs and threads" }, { "psapi.h", "Programs and threads" }, { "processtopologyapi.h", "Programs and threads" },
    { "systemtopologyapi.h", "Programs and threads" }, { "avrt.h", "Programs and threads" },
    { "synchapi.h", "Waiting and locks" }, { "interlockedapi.h", "Waiting and locks" },
    { "memoryapi.h", "Memory" }, { "heapapi.h", "Memory" }, { "enclaveapi.h", "Memory" },
    { "libloaderapi*", "Loading DLLs" }, { "delayloadhandler.h", "Loading DLLs" },
    { "sysinfoapi.h", "Asking about this PC" }, { "versionhelpers.h", "Asking about this PC" }, { "timezoneapi.h", "Date and time" },
    { "profileapi.h", "Date and time" }, { "realtimeapiset.h", "Date and time" },
    { "consoleapi*", "Command prompt" }, { "wincon*", "Command prompt" },
    { "winnls.h", "Languages and text" }, { "stringapiset.h", "Languages and text" }, { "icu.h", "Languages and text" },
    { "winreg.h", "Registry" }, { "securitybaseapi.h", "Rights and accounts" }, { "aclapi.h", "Rights and accounts" },
    { "sddl.h", "Rights and accounts" }, { "winsvc.h", "Services" }, { "evntrace.h", "Event tracing" }, { "evntprov.h", "Event tracing" },
    { "evntcons.h", "Event tracing" }, { "winevt.h", "Event tracing" }, { "errhandlingapi.h", "Errors and debugging" }, { "debugapi.h", "Errors and debugging" },
    { "werapi.h", "Errors and debugging" }, { "minidumpapiset.h", "Errors and debugging" }, { "namedpipeapi.h", "Talking to other programs" },
    { "appmodel.h", "Store apps (packages)" }, { "appxpackaging.h", "Store apps (packages)" }, { "ioringapi.h", "Fast file access (IoRing)" },
    { "winbase.h", "Windows' basic functions" }, { "touch*", "Touch and pen" }, { "wingdi.h", "Drawing and fonts" }, { "shellscalingapi.h", "Screen scaling (DPI)" },
};
static const struct { const char *name, *area; } g_area_dll[] = {
    { "d3d12*", "Direct3D 12 graphics" }, { "d3d11*", "Direct3D 11 graphics" }, { "d3d10*", "Direct3D 10 graphics" }, { "d3d9*", "Direct3D 9 graphics" },
    { "dxgi*", "Graphics card and screens (DXGI)" }, { "dxcore*", "Graphics card and screens (DXGI)" }, { "d3dcompiler*", "Compiling shaders" },
    { "dxcompiler*", "Compiling shaders" }, { "d3dx*", "Compiling shaders" }, { "d2d1*", "Direct2D drawing" }, { "dwrite*", "Text drawing (DirectWrite)" }, { "dcomp*", "Window composition" },
    { "dwmapi*", "Window frames (Aero, dark mode)" }, { "uxtheme*", "Window frames (Aero, dark mode)" }, { "opengl32*", "OpenGL graphics" }, { "vulkan*", "Vulkan graphics" },
    { "gdi*", "Drawing and fonts" }, { "usp10*", "Drawing and fonts" }, { "windowscodecs*", "Pictures" },
    { "mf*", "Video and sound (Media Foundation)" }, { "evr*", "Video and sound (Media Foundation)" }, { "rtworkq*", "Video and sound (Media Foundation)" },
    { "xaudio2*", "Sound" }, { "winmm*", "Sound" }, { "mmdevapi*", "Sound" }, { "dsound*", "Sound" }, { "avrt*", "Sound" }, { "audioses*", "Sound" },
    { "xinput*", "Game controllers" }, { "gameinput*", "Game controllers" }, { "dinput*", "Game controllers" }, { "hid*", "Game controllers" },
    { "ninput*", "Touch and pen" }, { "directml*", "Machine learning" }, { "windows.ai*", "Machine learning" },
    { "ws2_32*", "Network" }, { "mswsock*", "Network" }, { "iphlpapi*", "Network" }, { "dnsapi*", "Network" }, { "wlanapi*", "Network" }, { "fwpuclnt*", "Network" },
    { "firewallapi*", "Network" }, { "winhttp*", "Web access" }, { "wininet*", "Web access" }, { "urlmon*", "Web access" }, { "httpapi*", "Web access" }, { "websocket*", "Web access" },
    { "webview2*", "Web pages inside the program" },
    { "bcrypt*", "Encryption and certificates" }, { "ncrypt*", "Encryption and certificates" }, { "crypt32*", "Encryption and certificates" }, { "secur32*", "Encryption and certificates" },
    { "wintrust*", "Encryption and certificates" }, { "schannel*", "Encryption and certificates" }, { "tbs*", "Security chip (TPM)" },
    { "winbio*", "Fingerprint and face" }, { "webauthn*", "Signing in with a key (passkeys)" }, { "advapi32*", "Registry, rights and services" }, { "sechost*", "Registry, rights and services" },
    { "userenv*", "Rights and accounts" }, { "netapi32*", "Rights and accounts" }, { "authz*", "Rights and accounts" }, { "wtsapi32*", "Rights and accounts" }, { "credui*", "Rights and accounts" },
    { "amsi*", "Virus scanner" }, { "wldp*", "Virus scanner" }, { "cldapi*", "Cloud files (OneDrive-like folders)" }, { "projectedfslib*", "Cloud files (OneDrive-like folders)" },
    { "virtdisk*", "Virtual disks and machines" }, { "winhv*", "Virtual disks and machines" }, { "computecore*", "Virtual disks and machines" },
    { "setupapi*", "Devices and drivers" }, { "cfgmgr32*", "Devices and drivers" }, { "newdev*", "Devices and drivers" }, { "winusb*", "Devices and drivers" }, { "bluetooth*", "Bluetooth" }, { "bthprops*", "Bluetooth" },
    { "msi*", "Installing programs" }, { "powrprof*", "Power and battery" }, { "shcore*", "Screen scaling (DPI)" }, { "magnification*", "Accessibility" }, { "uiautomation*", "Accessibility" }, { "oleacc*", "Accessibility" },
    { "shell32*", "Explorer, taskbar and folders" }, { "shlwapi*", "Explorer, taskbar and folders" }, { "propsys*", "Explorer, taskbar and folders" }, { "comdlg32*", "Windows and dialogs" }, { "comctl32*", "Windows and dialogs" }, { "user32*", "Windows and dialogs" },
    { "imm32*", "Languages and text" }, { "winspool*", "Printing" }, { "xpsprint*", "Printing" }, { "prntvpt*", "Printing" }, { "combase*", "Windows components (COM, Windows Runtime)" },
    { "ole32*", "Windows components (COM, Windows Runtime)" }, { "oleaut32*", "Windows components (COM, Windows Runtime)" }, { "runtimeobject*", "Windows components (COM, Windows Runtime)" }, { "rpcrt4*", "Talking to other programs" },
    { "api-ms-win-core-winrt*", "Windows components (COM, Windows Runtime)" }, { "api-ms-win-core-com*", "Windows components (COM, Windows Runtime)" },
    { "api-ms-win-crt-*", "C and C++ runtime" }, { "ucrtbase*", "C and C++ runtime" }, { "vcruntime*", "C and C++ runtime" }, { "msvc*", "C and C++ runtime" }, { "concrt*", "C and C++ runtime" }, { "mfc*", "C and C++ runtime" }, { "vcomp*", "C and C++ runtime" },
    { "mscoree*", ".NET" }, { "dbghelp*", "Errors and debugging" }, { "wer*", "Errors and debugging" }, { "tdh*", "Event tracing" }, { "wevtapi*", "Event tracing" }, { "pdh*", "Asking about this PC" }, { "version*", "Asking about this PC" },
    { "psapi*", "Programs and threads" }, { "ntdll*", "Windows' inner functions (ntdll)" }, { "kernel32*", "Windows' basic functions" }, { "kernelbase*", "Windows' basic functions" }, { "api-ms-win-core-*", "Windows' basic functions" }, { "api-ms-win-devices-*", "Devices and drivers" }, { "ext-ms-*", "Windows' inner parts" }, { "api-ms-win-security-*", "Rights and accounts" }, { "api-ms-win-shcore-*", "Explorer, taskbar and folders" },
};
/* the start of a Windows Runtime class's name */
static const struct { const char *name, *area; } g_area_class[] = {
    { "Windows.UI.Notifications.", "Notifications" }, { "Windows.Media.Speech", "Speech" }, { "Windows.Media.", "Video and sound (media keys, camera)" }, { "Windows.Devices.Bluetooth.", "Bluetooth" }, { "Windows.Devices.", "Devices and drivers" },
    { "Windows.Gaming.", "Game controllers" }, { "Windows.Graphics.Capture.", "Recording the screen" }, { "Windows.Graphics.", "Screens and pictures" }, { "Windows.Networking.", "Network" }, { "Windows.Web.", "Web access" },
    { "Windows.Security.", "Signing in and encryption" }, { "Windows.Storage.", "Files and folders" }, { "Windows.ApplicationModel.", "Store apps (packages)" }, { "Windows.Management.", "Store apps (packages)" }, { "Windows.UI.Xaml.", "Modern windows (XAML)" },
    { "Windows.UI.Composition.", "Window composition" }, { "Windows.UI.ViewManagement.", "Colours and tablet mode" }, { "Windows.UI.", "Modern windows (XAML)" }, { "Windows.System.", "Asking about this PC" }, { "Windows.Globalization.", "Languages and text" },
    { "Windows.AI.", "Machine learning" }, { "Windows.Services.", "Microsoft's online services" }, { "Windows.Data.", "Reading XML, JSON and PDF" }, { "Windows.Foundation.", "Windows components (COM, Windows Runtime)" }, { "Windows.Perception.", "Virtual reality" },
};
/* the Windows Runtime classes VistaExt has (src/combase; tests/uses checks that it is so) */
static const char *const g_our_classes[] = {
    "Windows.Foundation.Metadata.ApiInformation", "Windows.Data.Json.JsonObject", "Windows.System.Profile.AnalyticsInfo", "Windows.UI.ViewManagement.UISettings",
    "Windows.UI.ViewManagement.AccessibilitySettings", "Windows.UI.ViewManagement.UIViewSettings", "Windows.System.UserProfile.GlobalizationPreferences",
    "Windows.Graphics.Capture.GraphicsCaptureSession", "Windows.Security.Credentials.KeyCredentialManager",
};
/* what kind of program it is: by a DLL it uses, or a file in its folder */
static const struct { const char *name, *kind; } g_kind[] = {
    { "libcef.dll", "Chromium inside (CEF)" }, { "chrome_elf.dll", "a Chromium browser" }, { "chrome.dll", "a Chromium browser" }, { "msedge.dll", "a Chromium browser" }, { "app.asar", "an Electron program (Chromium and Node.js)" }, { "webview2loader.dll", "web pages through WebView2" },
    { "xul.dll", "a Firefox-like program (Gecko)" }, { "qt6core.dll", "made with Qt 6" }, { "qt5core.dll", "made with Qt 5" }, { "unityplayer.dll", "a Unity game" }, { "gameassembly.dll", "a Unity game (IL2CPP)" },
    { "hostfxr.dll", ".NET (new)" }, { "coreclr.dll", ".NET (new)" }, { "mscoree.dll", ".NET Framework or .NET" }, { "jvm.dll", "Java" }, { "python3.dll", "Python" }, { "node.dll", "Node.js" }, { "flutter_windows.dll", "made with Flutter" },
    { "wxbase*", "made with wxWidgets" }, { "gtk-*", "made with GTK" }, { "sdl2.dll", "made with SDL 2" }, { "sdl3.dll", "made with SDL 3" }, { "steam_api*", "a Steam game" }, { "eossdk-*", "uses Epic Online Services" },
    { "microsoft.ui.xaml.dll", "Windows App SDK (WinUI 3)" }, { "microsoft.windowsappruntime*", "Windows App SDK (WinUI 3)" }, { "easyanticheat*", "has an anti-cheat (Easy Anti-Cheat): VistaExt leaves it alone" }, { "netc.dll", "has an anti-cheat (Multi Theft Auto): VistaExt leaves it alone" }, { "beclient*", "has an anti-cheat (BattlEye): VistaExt leaves it alone" },
};
#endif
