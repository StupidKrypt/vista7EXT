# VistaExt Master Rewrite, Backport & Bugfix Plan

> Status: **Completed — Phases 0–7 Built, Verified & Pushed** (2026-12-16 on branch `overnight-2026-12-04`)  
> Scope: Full-stack reliability, graphics/GPU acceleration, DirectWrite/font fixes, Chromium/Electron/Discord blank-window & invisible-text fixes, kernel/NTDLL/networking/TLS/crypto/WinRT backports, loader/service/patcher/MSI hardening, and build/packaging optimization.

---

## Executive Summary of Codebase Audit

A full line-by-line audit of all ~36,250 lines of C in `src/`, build/codegen tooling (`build.sh`, `package.sh`, `tools/*`), installer scripts (`installer/*`, `webview2/*`), docs (`KNOWN_RISKS.md`, `AUDIT.md`, `PERF_AUDIT.md`, `REVIEW.md`), and real-machine diagnostic logs (`Diagnostics/`) identified the root causes behind VistaExt's main failure modes and performance bottlenecks:

1. **Chromium / Chrome Installer Invisible Text (`dwrvx`, `gdivx`, `prereq.h`)**
   - `dwrvx.c` exposes `IDWriteFactory3` to Skia/Chromium, causing Skia to commit unconditionally to `IDWriteFactory3` methods that currently return `E_NOTIMPL`: `CreateGlyphRunAnalysis` (slot 31), `GetSystemFontCollection` (slot 38), `GetSystemFontSet`/`CreateFontSetBuilder`/`CreateFontCollectionFromFontSet` (slots 35–37), `CreateCustomRenderingParams` (slots 25/29/32), and `CreateFontFaceReference` (slots 33–34). On Win8/8.1, `dwrvx` also clobbers working native `IDWriteFactory1/2` slots.
   - `gdivx` and `dwrvx` have no font family aliasing (`Segoe UI Variable`, `Segoe Fluent Icons`, `Segoe MDL2 Assets`, `Segoe UI Emoji`, `Aptos`, `Cascadia Code`, `Bahnschrift`, etc.).
   - `prereq.h` fails to check Windows 7 Platform Update (`KB2670838`), Win7 Emoji update (`KB2729094`), Win8.1 Update (`KB2919355`), VC++ 2015–2022 Redistributable, and accepts `d3dcompiler_43.dll` on Vista when ANGLE/Flutter require `d3dcompiler_47.dll`.

2. **Blank/Black/White Windows & Hardware GPU Acceleration Blockers (`dxvx`, `d11vx`, `dcomp`, `d3d12`, `uservx`, `dwmvx`, `gdivx`)**
   - `dxvx.c` only wraps `CreateDXGIFactory2` as a passthrough without DXGI 1.2–1.6 COM interfaces (`FLIP_DISCARD`/`FLIP_SEQUENTIAL` -> `DISCARD`/`SEQUENTIAL` downgrade, `FRAME_LATENCY_WAITABLE_OBJECT` semaphore emulation, `Present1`, `GetCurrentBackBufferIndex`, `EnumAdapterByLuid`/`EnumAdapterByGpuPreference`, `QueryVideoMemoryInfo`, tearing support checks).
   - `d11vx.c` does not filter `D3D_FEATURE_LEVEL_11_1`/`12_*` on D3D11.0/11.1 runtimes, lacks `ID3D11Multithread` forwarding to `ID3D10Multithread` on `ID3D11DeviceContext`, lacks `ID3D11DeviceContext1`/`ID3D11Device1` shared-handle fallback, and lacks `ID3D11Device5::CreateFence` emulation.
   - `dcomp` is omitted on Windows 8.0 (`DCompositionCreateDevice2/3` and `DCompositionCreateSurfaceHandle` missing), and Vista/7 lack an optional D3D11 presentation bridge for `CreateSwapChainForComposition`.
   - `d3d12.c:30` has a critical 4-vs-3 parameter ABI bug in `D3D12SerializeVersionedRootSignature` causing stack corruption on x86 and wild-pointer AVs on x64.
   - `uservx.c` wraps `CreateWindowEx` to strip `WS_EX_NOREDIRECTIONBITMAP`/`WS_EX_LAYERED` on child windows, but misses `SetWindowLong(Ptr)`, has a `SendMessageW` AB-BA deadlock in `forward_to_window`, a NULL-deref in `CalculatePopupWindowPosition`, broken DPI state tracking, and missing `SetWindowCompositionAttribute`.

3. **Loader, Patcher, Service, MSI & Setup Issues (`vxload`, `vxrun`, `vxpatch`, `vxauto`, `msifix`, `setup`)**
   - `vxpatch/native.c` skips absent `VX_NEWDLLS` (`shcore`, `combase`, `dcomp`, `d3d12`, `icuuc`, `sspicli`) and ignores delay-loaded imports; `windows_apiset_has` leaks handles and runs 64-bit `LoadLibraryExW` for 32-bit binaries.
   - `vxload` has missing `KEY_WOW64_64KEY` in `key_open()` (breaking 32-bit reporting on 64-bit Windows), non-atomic byte-by-byte `poke()` without synchronization or ACG-safe page protection, missing Win8.0 native x86 syscall stub pattern, broken WMI hooking on Win8/8.1 (`ole32` forwarders to `combase`), double-rewriting & `SEC_IMAGE_NO_EXECUTE` mutation in `os_win8_maphook.c`, and empty-host shadowing in `os_win7_win8_apisetmap.c`.
   - `vxauto` pipe SDDL blocks sandboxed Chromium child processes (`S:(ML;;NW;;;LW)` missing), WER Level 4 events are filtered out in `events.c`, `reports.c` skips impersonation in `judge()`, and `watch.c` misses `C:\Windows\Temp` & Win8.1 `INetCache\`.
   - `msifix.c` misses `<`/`<=` Type 19 custom actions and has an `MSI_NULL_INTEGER` 2 GB allocation bug.

4. **Kernel, NTDLL, Security, Networking, WinRT & ICU Gaps**
   - `tools/gen.py`: `TARGET_MAP` omits `version->versvx`, `gdi32/d3dkmt->gdivx`, `powrprof->powrvx`, `dwmapi->dwmvx`; `WRAPPED` omits `Set/GetProcessInformation`, `GetThreadInformation`, `CreateFileMappingFromApp`, `GetFileVersionInfoExA`; `keep_ordinals()` drops ordinals removed by `forward_fixes`.
   - `dnsvx.c` and `advapivx.c` clobber native Win8/8.1 functions (`DnsQueryEx`, `EventSetInformation`, `TraceQueryInformation`).
   - `secvx.c` has thread-safety UAF races in `ctx_attr`, a hostname-verification bypass (>259 chars), `tls_encrypt` buffer-desync on alerts, no ALPN wired up to BearSSL, and no session resumption.
   - `ws2vx.c` lacks `AF_UNIX` emulation and a `WSAPoll` non-blocking `connect()` hang fix (triggered whenever apps see spoofed Win10).
   - `kernelvx` & `ntvx`: `GetOverlappedResultEx` pending loop bugs, `DiscardVirtualMemory` boundary-page corruption, `take_jobs()` sandbox bypass on reused attribute lists, `GetSystemTimePreciseAsFileTime` backward jumps, `GetModuleHandleW` calling `LoadLibraryExW`, `VerifyVersionInfo` separate build comparison, missing `VirtualAlloc2`/`MapViewOfFile3` placeholders, `CreateWaitableTimerExW`, `SetFileInformationByHandle` (`FileDispositionInfoEx`/`FileRenameInfoEx`), `SetConsoleMode` VT flags, `NtWaitForAlertByThreadId`/`NtCreateWaitCompletionPacket`.
   - `bcryvx` lacks `BCRYPT_HASH_REUSABLE_FLAG` and `HKDF`/`CHACHA20_POLY1305`; `combase` leaks 1 thread/1 MB per `CoIncrementMTAUsage` call and has a `.rdata` write-AV in `WindowsPreallocateStringBuffer(0)`; `icuuc` returns stub errors instead of using Windows NLS code pages.

5. **Build & Packaging Bloat**
   - Unstripped DWARF `.debug_*` and COFF symbol tables add **7.0 MB (36.6%)** dead weight across the 6 builds; `build.sh` runs all 6 targets serially with ~165 redundant Python forks; `uninstall.cmd` uses `sc stop VistaExt` instead of `VistaExtAuto`.

---

## Implementation Phases

- [x] **Phase 0**: Salvage uncommitted fixes from `.claude/worktrees/agent-*` (`PackageIdFromFullName`/`PackageFamilyNameFromFullName`, Edge 157 Omaha custom action fix, Win8.1 32-to-64 child & cookie-less DLL lowering, `AnalyticsInfo`, `versvx` `StringFileInfo`, `NtEnumerateValueKey`, `tell_newer`, Win8.0 BearSSL TLS 1.2), remove stray `-h` file, fix `tools/gapscan.py` CLI parsing, prune stale worktrees, and add `REWRITE_PLAN.md`.
- [x] **Phase 1**: Build system, codegen (`gen.py`, `apiset.py`, `overlaps.py`, `vistacheck.py`), and installer/script fixes (`uninstall.cmd`, `install.cmd`, `vx-diagnostics.cmd`, `vx-webview2-setup.cmd`, `package.sh`, `mkpayload.py`).
- [x] **Phase 2**: DirectWrite (`dwrvx`) full `IDWriteFactory1`–`5` & font-set/in-memory-loader rewrite + font family aliasing (`dwrvx`, `gdivx`) + prerequisite updates (`prereq.h`).
- [x] **Phase 3**: GPU & graphics stack rewrite (`dxvx` DXGI 1.2–1.6, `d11vx` D3D11.1–11.4 + feature-level capping + `ID3D11Multithread`, `dcomp` Win8.0 + D3D11 bridge, `d3d12` ABI fix, `dwmvx`, `gdivx`, `uservx`, `shcore`, `uiavx`).
- [x] **Phase 4**: Loader (`vxload`), launcher (`vxrun`), patcher (`vxpatch`), service (`vxauto`), MSI (`msifix`/`mvx`), setup & UX tools hardening.
- [x] **Phase 5**: Kernel (`kernelvx`), NTDLL (`ntvx`), `powrvx`, `cfgmgrvx`, `versvx`, `dbghvx` bugfixes, hot-path optimizations & Win10/11 APIs.
- [x] **Phase 6**: Security, TLS (`secvx`), Winsock (`ws2vx` `WSAPoll` + `AF_UNIX`), `dnsvx`, `winhtvx`, crypto (`bcryvx`), `advapivx`, `wintrvx`, COM/WinRT (`combase`, `olevx`), `shellvx`, `uenvvx`, and NLS-backed `icuuc`.
- [x] **Phase 7**: New high-demand companion/private DLLs (`mfpvx` for `mfplat.dll`, `mx` for `mf.dll`, `uxtvx` for `uxtheme.dll`, `dxcrvx` for `dxcore.dll`, `xinpvx` for `xinput1_4.dll`) & expanded Win10/11 API-set contracts (`tools/gen.py`), plus final full-matrix build/overlaps/packaging verification.

---

## Further Work / Longer-Term Roadmap (Outside Immediate Scope or Requiring External Assets)

These items are documented for future milestones after the current code rewrites are verified by in-depth testing:

1. **TLS 1.3 Engine Replacement (`secvx`)**: Replacing BearSSL with **mbedTLS 3.6 LTS** (or boringssl/rustls-ffi) compiled freestanding for Vista, Win7, and Win8/8.1 to deliver native TLS 1.3, RSA-PSS, X25519, and ChaCha20-Poly1305 across all downlevel Windows versions, plus automatic root-CA bundle supplementation on unpatched Vista.
2. **D3D12 Translation Layer (`d3d12`)**: Bundling or integrating a tested `vkd3d-proton` (for Vulkan 1.1+ drivers on Win7/8) or `D3D12On7` delegation profile for games/engines that have no D3D11 fallback.
3. **Full Win32 ConPTY (`CreatePseudoConsole`) Bridge**: Implementing a hidden offscreen console screen-buffer + VT100/ANSI stream translator in `kernelvx` + `vxload` so interactive terminals (`node-pty`, Claude Code, Windows Terminal clients) work seamlessly without `--no-conpty` flags.
4. **Full ICU4C (`icu.dll`, `icuin.dll`)**: Building a trimmed ICU4C library (`-DU_DISABLE_RENAMING=1`) if future Win10+ apps require `ucol_*`/`udat_*`/`ubrk_*`/`unorm2_*` beyond NLS `ucnv_*` converters.
5. **Win7+ IFEO `UseFilter` Migration**: Using `FilterFullPath` + `UseFilter=1` on Windows 7/8/8.1 so generic basenames (`setup.exe`, `launcher.exe`) no longer load `vxload.dll` into unrelated Windows tools like `System32\oobe\Setup.exe`.
6. **Out-of-Process Unprivileged PE Scanner**: Moving `vxpatch` PE parsing out of `vxauto.exe` (LocalSystem) into a low-privilege worker process with SEH guards around memory-mapped file reads, plus libFuzzer harness coverage for `pefile.c`/`exports.c`/`imports.c`.
7. **Installer Payload Compression**: Adding `LZNT1` (`ntdll!RtlDecompressBuffer`) or `miniz` compression to `mkpayload.py` and `vxsetup.c` to shrink `VistaExtSetup.exe` from ~13 MB (stripped) down to ~4–5 MB.
8. **Hardware GPU & 32-Bit Real-App Validation Matrix**: After all bugfixes and rewrites are complete, run the full Wine suite (`tests/run_wine.sh`, `tests/run_msi.sh`), QEMU VM test suite (`vista64/32`, `win7x64/32`, `win8x64/32`, `win81x64/32`), real-app suite (Chrome, Edge, Brave, Firefox, Discord, Spotify, Steam, VS Code, OBS, Qt 6, .NET 8, Python 3.12), and bare-metal GPU validation.
