# How VistaExt is put together

What each part does, which file has it, and how the builds for the Windows versions differ. Why it is built this way: [REBUILD.md](REBUILD.md).

## Six builds from one source tree

| Build | Output | Installed on |
|---|---|---|
| Vista x64, x86 | `out/vista-x64`, `out/vista-x86` | Vista SP2 |
| Windows 7 x64, x86 | `out/win7-x64`, `out/win7-x86` | 7 SP1 |
| Windows 8 x64, x86 | `out/win8-x64`, `out/win8-x86` | 8 and 8.1 |

64-bit Windows gets both builds of its version: the x64 one in `System32`, the x86 one in `SysWOW64` for its 32-bit programs.

- `build.sh` compiles each with `-DVX_OS=600`, `601` or `602`. Code for functions a newer Windows has is guarded with `#if VX_OS < 601` (Vista only), `< 602` (Vista and 7) or `>= 602` (8).
- `tools/gen.py` writes the export tables: a function this Windows has is forwarded to Windows' own, by name and by number (`third_party/winexports` has the real lists). No wrapper and no check at run time. The exception is what an update can add (KB2533623: `VX_NATIVE_UPDATE` in `src/common/vx.h`).
- **One installer has all six.** `install.cmd` is the only place that chooses. Identical files are stored once (`tools/mkpayload.py`). The choice is in `HKLM\SOFTWARE\VistaExt`, `Build`.
- The processor differs in little: places in the process's own data (`src/common/ntinternals.h`), `System32`/`SysWOW64`/`Sysnative`, the registry view, and `__stdcall` names in the export tables.

## How a program gets VistaExt

1. **The service** (`vxauto`) sees a program being installed, downloaded or started for the first time, and asks `libvxpatch` whether it needs something this Windows lacks. If so it registers the program. No file of the program is changed.
2. **Registered** means: `HKLM\SOFTWARE\VistaExt\Memory` has its full path, and *Image File Execution Options* for its name make Windows load `vxload.dll` into it first (as an Application Verifier provider). A program whose header asks for a newer Windows also gets a `Debugger` entry, so that Windows starts `vxrun` in its place, which starts the real one.
3. **`vxload.dll`** runs before any import is resolved. It checks the full path, then points the imports at VistaExt's DLLs, in memory only: `kernel32.dll` → `kernelvx.dll` and so on (`src/common/companions.h` is the one list), and every API set → `vxapi.dll`.
4. **The companion DLLs** have what this Windows lacks and pass everything else on to Windows.

Nothing VistaExt installs has the name of a DLL Windows could have, so a program it does not run finds exactly what Windows has.

## The files

| Folder | What | Divided into |
|---|---|---|
| `vxauto` | the service, and its command line | `vxauto.c` the command line and the service itself · `watch.c` the folders where programs appear · `programs.c` looking at one and setting it up · `places.c` which folder is "the program" · `signer.c` is it Microsoft's own? · `switch.c` on and off · `pipe.c` requests · `msiservice.c` Vista and 7: Windows Installer may make symbolic links · `state.c` settings · `earlier.c` what earlier versions left · `remove.c` uninstalling · `events.c`, `reports.c`, `reportfile.c` the error reports · `log.c` |
| `vxpatch` | `libvxpatch`: does a program need VistaExt? Also `vxpatch.exe`, its command line | `pefile.c` · `exports.c` what this PC's DLLs have · `imports.c` what a program needs · `native.c` does it run by itself? · `register.c` · `putback.c` undo, and files 1.4 and earlier changed · `folders.c` · `recommend.c` · `explorer.c` the right-click entries |
| `vxload` | loaded into each program first; uses only `ntdll` | `vxload.c` · `registered.c` · `imports.c`, `apisets.c` · `redirect.c` (hooks on ntdll's system-call stubs; the 32-bit form of 8 and 8.1 since 1.7) · `version.c`, `ieversion.c` the told version · `com.c` · `tls.c` · `start.c` programs it starts · `verifier.c` · `os_*.c` for single Windows versions |
| `vxrun` | starts a program whose header asks for a newer Windows (`vxrunc.exe`: console programs) | with `src/common/startproc.h`, which `vxload` uses too (on 8.1 it also gives a new process without a security cookie the version 6.2 in its memory: `vx_fix_child`) |
| `kernelvx` | `kernel32` and `kernelbase` | `main.c` the start · `version.c` · `modules.c` loading DLLs, `GetProcAddress` · `process.c` · `watch.c` crashes · `avxemu.c` AVX in software; and the missing functions by subject: `absent.c`, `file.c`, `handle.c`, `locale.c`, `memory.c`, `path.c`, `pool.c`, `power.c`, `synch.c`, `sysinfo.c`, `thread.c`, `threadinfo.c`, `vmem.c`, `xstate.c` |
| `uservx`, `advapivx`, `shellvx`, `ntvx`, `ws2vx`, `cfgmgrvx`, `olevx`, `versvx`, `dxvx`, `d11vx`, `bcryvx`, `dwrvx`, `d2vx`, `gdivx`, `tbsvx`, `dnsvx`, `winhtvx`, `uenvvx`, `wintrvx`, `ncryvx`, `cryvx` | a companion for one DLL of Windows each | `winhtvx/ws*.c`: WebSockets over WinHTTP for Vista and 7 (`wsnet.c` connection and TLS, `wsreq.c` request and answer, `wsock.c` the socket), `winhtvx/exhead.c` headers and data in Windows 11's form · `dnsvx/mdns.c` services on the local network (mDNS), `mdnswire.h` its messages · `ntvx/ntwait.c`: wait completion packets; `uservx/displayconfig.c`: Windows 7's display settings on Vista; `gdivx/kmtnew.c`: the newer D3DKMT functions. `olevx/wmi.c`: the told version in WMI; `olevx/newclass.c`: classes Windows 8 has under a second number; `olevx/taskbar.c`: Windows 7's taskbar interfaces on Vista; `olevx/dmanip.c`: Direct Manipulation, without gestures, on Vista and 7. `cryvx`: certificate engines asked for in Windows 8's size. `d2vx`: Direct2D without a 3D driver. `dwrvx`: `dwrvx.c` factories, `fontset.c` faces, families, collections, `sets.c` font sets, `format.c` text formats and fallbacks, `render.c` modes and grayscale, `late.c` interfaces on Windows' own objects, `sfnt.c` font tables |
| `mvx` | `msi`: a package that a setup installs itself goes through `msifix /prepare` | |
| `dbghvx`, `dwmvx` | Vista (`dbghvx`: 7 too): a few functions for `dbghelp` and `dwmapi`, only for DLLs that import them | |
| `svx` | Vista: Windows 7's functions of `secur32` (and `sspicli`), `credui`, `propsys`, `wtsapi32`, `wsdapi`, `newdev`, `tdh` and `sechost`, one companion for these small DLLs. Only for DLLs that import them, and for whoever asks `GetProcAddress` | `sspi.c`, `credui.c`, `propbag.c`, `wts.c`, `tdh.c`, `small.c` (the others) |
| `uiavx`, `powrvx`, `netvx` | Vista and 7: Windows 8's UI Automation disconnect calls and powrprof suspend/resume notifications; Vista, 7, 8 and 8.1: Windows 10's hints on the connection and other functions of iphlpapi (`netvx/ipnet.c`), `QueryContextAttributesEx` of secur32 (`netvx/secctx.c`, on Vista in `svx`), `NetGetAadJoinInformation` and `UiaRaiseNotificationEvent` (Qt 6's qwindows.dll). Only for DLLs that import them (Chromium and Electron load them on demand) | |
| `cabvx` | Vista and 7: Windows 8's Compression API (`cabinet`: `CreateCompressor`, `Compress`, `Decompress`...), with data that goes both ways between it and Windows 8 and later. Only for programs that import or look up these functions | `cabvx.c` the functions and the container · `mszip.c` · `lzms.c` · Xpress and Xpress Huffman are `src/common/xpress.c`, which `ntvx` uses too (`RtlCompressBuffer`, `RtlDecompressBufferEx`) |
| `mmdvx` | Vista and 7: Windows 8's `ActivateAudioInterfaceAsync` (mmdevapi), which Discord's voice and video part (`discord_media_core.dll`) imports. Only for DLLs that import it | |
| `icuuc` (as `icuvx`) | Windows 10's ICU converters, which Qt 6.11+ imports in Qt6Core.dll. No converters: Qt keeps to its own encodings, as a Qt built without ICU. Only for programs VistaExt runs that ship no icuuc.dll | |
| `secvx` | TLS 1.2 with current ciphers (BearSSL; it has no TLS 1.3) for programs VistaExt runs, on Vista, 7, 8 and 8.1 | `secvx.c`, `newcred.c`, `tls.c`, `certs.c` |
| `websocket` (as `websockvx`) | Vista and 7: Windows 8's `websocket.dll`, the WebSocket protocol without a network | `websockvx.c` · `wsframe.h` frames, masks, UTF-8 and the handshake's hash, shared with `winhtvx` |
| `xaudio2_9`, `xaudio2_8` (both as `xa2vx`) | XAudio2, the sound of many games: 2.9 is Windows 10's, 2.8 Windows 8's (there Windows' own is used). No xWMA or XMA2 sounds: they need Microsoft's decoders | `xa2vx.c` the interfaces, around FAudio (`third_party/faudio`) · `device.c` the sound card: rate, channels, a device that goes away · `faudio_port.h`, `div64.c` what FAudio needs of a C library |
| `httpvx` | Vista, 7: `HttpPrepareUrl` for `httpapi` | |
| `ninvx` | `ninput.dll` (Interaction Context, Windows 8) for Vista and 7: tap, hold, drag, manipulation with inertia, cross-slide from what a program says its pointers do | |
| `atlvx`, `rtwqvx`, `mdmvx`, `wlvx`, `romvx` | DLLs of Windows 8.1 (8) that Vista, 7 and 8 lack: `atlthunk` (ATL's window procedures), `rtworkq` (work queues, over `mfpvx`), `mdmregistration` and `wldp` (no management, no lockdown policy: the true answers), `rometadata` (Vista, 7: .NET's metadata reader) | |
| `combase`, `shcore`, `d3d12`, `dcomp`, `bcryptprimitives` | DLLs Windows lacks, installed as `combvx`, `shcrvx`, `d3dvx`, `dcvx`, `bcryptprimvx` | `combase/uisettings.c`: Windows 10's `UISettings` class (the system colours Qt 6.9+ reads), also built into `olevx` for 8 and 8.1 · `dcomp/tree.c` (Vista, 7): DirectComposition's device, targets and visuals, with `dxvx/compchain.c`, the swap chains they show |
| `vxapi` | `vxapi.dll`: all API sets in one file (made by `gen.py`) | |
| `vxno` | `vxno.dll`: "not supported" for functions this Windows lacks and VistaExt has no code for. Only for imports, so that Windows starts the program (`vxload/lacking.c`); `GetProcAddress` still says they are not there | `lacking.txt` the functions and how each says it (`tools/lacking.py`) · `vxno.c` the answers · the entry points are made by `gen.py lacking` |
| `vxtray` | the icon in the notification area | `vxtray.c` icon and menu · `flyout.c` the small window · `version.c` the custom version · `messages.c` message boxes, for the reports · `marked.c` Vista's question about downloaded, signed programs · `games.c` the warning about games with an anti-cheat (known by `src/common/games.h`) · `run.c` "Open with VistaExt" |
| `vxcenter` | VistaExt's window | `vxcenter.c` the command line · `window.c` · `jobs.c` what it does as administrator |
| `vxprop` | its tab in a program's Properties (in Explorer: reads the settings, changes them with `vxcenter /job`) | `vxprop.c` · `vxprop.rc` the page |
| `vxwatch` | the crash window | `vxwatch.c`, `dump.c` |
| `msifix` | Windows Installer packages made for newer Windows; `msix.c`, `msixsign.c`, `zip.c`: Windows 10's packages (`.msix`, `.appx`, bundles) | |
| `vxstore` | "Get a Store app" (`docs/superpowers/specs/2026-12-28-store-apps-design.md`): asks the Store's catalog and winget's list, picks the installer, downloads and checks it; its window is `src/vxcenter/store.c` | |
| `setup` | `VistaExtSetup.exe`, one 32-bit program for all builds | `vxsetup.c`, `wizard.c` |
| `common` | one copy of everything shared, as `libvxcommon.a` | |

Every function a DLL adds is called `vx_<Name>` in the source; `gen.py` exports it as `<Name>`. Helpers must not be called that (the build stops).

(One that is called `__cdecl`, as X3DAudio's and ICU's are: `vxc_<Name>`.)

## Different per Windows

| | Vista | 7 | 8, 8.1 |
|---|---|---|---|
| `kernelbase` | none; `kernelvx` answers for it | Windows' own, `kernelvx` in front | same as 7 |
| `bcryptprimitives` | `bcryptprimvx` | `bcryptprimvx` adds `ProcessPrng` | Windows' own |
| `shcore` | `shcrvx` | `shcrvx` | 8.0: `shcrvx` adds the DPI functions; 8.1: Windows' own |
| `combase` | `combvx` | `combvx` | Windows' own, `olevx` in front (it adds `UISettings`) |
| TLS | `secvx` | Windows' own | Windows' own |
| API sets | no Windows support at all: imports and `LoadLibrary` are answered by VistaExt | also in the process's own API-set map (`os_win7_win8_apisetmap.c`) | same as 7 (8.1: the map's version 4) |
| imports are rewritten | when Windows tells about the DLL | same | as soon as it is mapped (`os_win8_maphook.c`): 8 tells too late |
| `msifix` | lowers packages to Windows Installer 4.5 | 5.0 | 5.0 |

## Settings

All in `HKLM\SOFTWARE\VistaExt`, always the 64-bit view (`VX_REG_VIEW`): `Enabled`, `Version` (what programs are told), `Setups`, `Reports`, `Build`; `Layers` (settings of single programs and folders), `Memory` (registered programs: "" by the service, `user` by the user, `setup`, `watch`). `Patched` and `Repatch` are read only to put back what 1.4 and earlier changed.
