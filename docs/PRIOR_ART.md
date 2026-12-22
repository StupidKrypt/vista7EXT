# Prior art: who has done this before, and what VistaExt can take from it

Looked up 2026-12-21/22 from each project's own repository (licence file, last
commit, releases), unless a line says otherwise. **Bold** in the last column is
the decision. Open questions are at the end; nothing here is from memory
without saying so.

Licence rule: VistaExt is GPL-2.0-or-later. MIT, Zlib, BSD, Apache-2.0 (as GPL
version 3) and LGPL code can go in with its notices. **No licence file means no
copying**, however public the source is.

## API layers

| Project | Licence | Last activity | How it works | For VistaExt |
|---|---|---|---|---|
| [YY-Thunks](https://github.com/Chuyu-Team/YY-Thunks) | MIT | 607cba1, 2026-12-21; v1.2.4-Beta.3 | Object files linked into a program at build time; each missing function has a fallback. 723 entries in its thunk list | **Reuse code** for functions VistaExt lacks; compare its behaviour with ours |
| [VC-LTL5](https://github.com/Chuyu-Team/VC-LTL5) | EPL-2.0 (not GPL-2 compatible without the secondary-licence clause) | 2025-12-12, v5.3.1 | Replaces the C runtime at build time | Learn from only |
| [Wine](https://gitlab.winehq.org/wine/wine) | LGPL-2.1-or-later | 8233e7e, 2026-12-21; 12.0-rc | Reimplements Windows' DLLs, many built as PE files | **Reuse code** (as VistaExt already does for headers and import libraries); its `dlls/*/tests` are the best existing conformance tests for real Windows |
| [Wine-Staging](https://github.com/wine-staging/wine-staging) | LGPL (file to check per patch) | 12.0-rc3, 2026-12-19 | Patches on Wine | Learn from |
| [ReactOS](https://github.com/reactos/reactos) | GPL-2.0 | 2f40c31, 2026-12-21; 0.4.16 | A whole Windows-like system | Reuse single functions |
| [One-Core-API source](https://github.com/shorthorn-project/One-Core-API-Source) | GPL-2.0 | 9eb3c31, 2026-05-29; 4.6.0 | Wrapper DLLs that **replace** XP/2003's system files | Already used: the API-set lists. Not the method (replaces system files) |
| [One-Core-API binaries](https://github.com/shorthorn-project/One-Core-API-Binaries) | no licence file | 4.0.10, 2026-08-15 | Builds, with Microsoft files among them | **Do not use** |
| [VxKex](https://github.com/i486/VxKex) (i486's continuation) | **no licence file, nothing in the README** | c8cc15d, 2026-12-04; 1.2.3.2383 | Like VistaExt: an Application Verifier provider per program, extended DLLs, import rewriting; Windows 7 only | **Learn from only.** Its author's repository is gone |
| [VxKex NEXT](https://github.com/YuZhouRen86/VxKex-NEXT) | **no licence file** | 182066d, 2026-12-19; 1.2.4.2487 | Fork of the above with more APIs; also 8 and 8.1 | **Learn from only** |
| [WXR](https://github.com/timedevice/wxr) (Windows eXtended Runtime) | MIT | 87db71f, 2026-12-21; 0.5.0 | Runs UWP, WinUI 3 and GDK programs on 7 SP1 x64, **with Windows 10's own files from the user's ISO**, on top of VxKex | Reuse its own code where it activates WinRT classes; its approach needs 450 MB of the user's own Windows 10 files and VxKex |
| Vista Extended Kernel (win32) | no source found | - | Replaces Vista's kernel32, ntdll and others with patched Microsoft files | **Do not use.** Proof that current programs can run on Vista once the functions exist |
| [winevdm](https://github.com/otya128/winevdm) | GPL-2.0 | b88d7f8, 2026-10-24 | Wine's 16-bit part on 64-bit Windows | Shows Wine DLLs running as private DLLs on real Windows |

VistaExt's own way in (an Application Verifier provider, registered per
program; nothing of Windows replaced) is the one VxKex arrived at too. No
project does this for Vista, and only the VxKex forks for 8 and 8.1.

## Direct3D

| Project | Licence | Last activity | Needs | For VistaExt |
|---|---|---|---|---|
| [DXVK](https://github.com/doitsujin/dxvk) | Zlib | 104cf5c, 2026-12-20; v3.2.1 | **3.x: Vulkan 1.4. 2.x: Vulkan 1.3 (2.7 also `VK_KHR_maintenance5`). 1.x: Vulkan 1.1** | **Use as a component**, the release that fits the driver |
| [DXVK-Sarek](https://github.com/pythonlover02/dxvk-sarek) | Zlib | 7c76eed, 2026-12-13; v1.15.0 | Vulkan 1.1 or 1.2; D3D3 to 11; prints what the driver lacks | **Use as a component** for older drivers: the maintained 1.x |
| [D7VK](https://github.com/WinterSnowfall/d7vk) | Zlib | 73b8daf, 2026-12-17; v2.5 | Vulkan 1.4 | Not needed: Windows' own ddraw works there |
| [Proton-Sarek](https://github.com/pythonlover02/Proton-Sarek) | mixed | archived 2026-03-26 | Linux | No |
| [vkd3d-proton](https://github.com/HansKristian-Work/vkd3d-proton) | LGPL-2.1 | f5210c1, 2026-12-16; v3.2 | Vulkan 1.3, `VK_EXT_robustness2`, `VK_KHR_push_descriptor`, `VK_EXT_image_view_min_lod`; NVIDIA 595 series recommended | Component for 7/8 **only where such a driver exists**. Its README: "Do not expect games running on Windows 7 or 8.1 to magically make use of vkd3d-proton" |
| [D3D12On7](https://www.nuget.org/packages/Microsoft.Direct3D.D3D12On7) (Microsoft) | not read yet | 1.1.0, 2019-11-20, SHA-2 signed | 7 SP1; the game ships it and must be written for it (own present path) | Windows 7 only, not a general D3D12 |
| [Mesa for Windows](https://github.com/pal1000/mesa-dist-win) | MIT (Mesa) | f26f614, 2026-12-18; 26.3.2 | - | lavapipe/llvmpipe as the software fallback. Which build still runs on 7/8/Vista: open |
| [SwiftShader](https://github.com/google/swiftshader) | Apache-2.0 | 8c473a1, 2026-12-17 | - | Chromium ships it: software rendering for those programs |
| [ANGLE](https://github.com/google/angle) | BSD-3-Clause (LICENSE read as "other" by GitHub) | 7602970, 2026-12-22 | D3D11 or Vulkan | Every Chromium program brings its own |

**Which DXVK can load where** (every import of the 64-bit release DLLs against the
real Vista SP2, 7 SP1 and 8 export lists; says nothing about the driver):

| Release | Vista | 7 | 8 |
|---|---|---|---|
| 0.96 to 1.10.3, 2.0 | all imports there | all there | all there |
| 2.1 to 2.7.1 | lacks 3 (`QueryDisplayConfig`, `GetDisplayConfigBufferSizes`, `DisplayConfigGetDeviceInfo`) | all there | all there |
| 3.0 to 3.2.1 | lacks 13 (`gdi32` `D3DKMT*`: shared resources) | lacks 6 | all there |

So the DLLs are not the obstacle: **the installed driver's Vulkan version is.**

## Drivers

- **[WDDM2Win7](https://w7revived.chefkiss.dev)** (W7Revived/ChefKiss, November
  2026): Windows 10's WDDM 2.x display parts on 7 SP1, with modified vendor
  drivers. Reported by
  [TechPowerUp](https://www.techpowerup.com/355041/windows-7-gets-unofficial-directx-12-support-for-modern-gpus),
  [Tom's Hardware](https://www.tomshardware.com/software/windows/17-year-old-windows-7-gets-unofficial-directx-12-and-vulkan-1-4-support-enthusiasts-bring-nvidia-rtx-50-amd-rx-9000-and-intel-arc-gpus-to-the-aging-os)
  and others from the authors' screenshots; no broad testing found. Prebuilt
  packages only, no source, no licence. An
  [independent guide](https://github.com/VetTV-Studios/wddm2-win7-gl552vw)
  says it replaces core graphics files, needs patched or unsigned drivers, and
  that changing the resolution afterwards breaks Aero.
  **The user installs it separately; VistaExt detects it and uses what it gives.**
- Vista never enables AVX. NVIDIA's `nvwgf2umx.dll` 10.18.13.6519 uses it and
  crashes there, in Internet Explorer too (seen on the owner's PC).

## Old Windows and Chromium

- **[Supermium](https://github.com/win32ss/supermium)**: 0a915db, 2026-11-25;
  release v150-r350. The repository holds **patches without a licence file**
  (Chromium itself is BSD). Learn from only.
- **[Legcord](https://github.com/Legcord/Legcord)**: OSL-3.0, not GPL-compatible.
  **[AeroCord](https://github.com/repojun/AeroCord)**: no licence file.
  Both are other clients for Discord; VistaExt runs the official one.
- **[r3dfox](https://github.com/Eclipse-Community/r3dfox)**: Firefox for 7 and
  older, v153.7.0. MPL-2.0 (Firefox's; file not read).

## TLS

Handshakes made on 2026-12-21 with OpenSSL against 53 hosts of Rockstar,
Steam, Discord, Google, Brave, Spotify, OBS, Roblox, NVIDIA, Microsoft:

- **All 50 hosts with a usable answer accept TLS 1.2** with ECDHE and AES-GCM. (Two
  names did not resolve; one Microsoft host failed certificate checking here.)
- **Rockstar's launcher, sign-in, download and patch hosts refuse TLS 1.3.**

So TLS 1.3 is not what stops any target program today; `secvx`'s TLS 1.2 is
enough on Vista for programs that use Windows' TLS. For when that changes:

| Library | Licence | Notes |
|---|---|---|
| Mbed TLS 3.6 / 4.1 LTS | Apache-2.0 **or GPL-2.0-or-later** | TLS 1.3 client; 3.6 until March 2027, 4.1 until March 2029. **First choice** |
| wolfSSL | GPL-3.0 with an exception list | not for a GPL-2-or-later program without becoming GPL-3 |
| rustls-ffi | Apache-2.0, MIT or ISC | needs Rust's standard library on Vista |
| BoringSSL, AWS-LC | Apache-2.0 (AWS-LC also ISC) | C++ and newer Windows functions |
| BearSSL (in use) | MIT | no TLS 1.3 |

## Installers and runtimes

- [abbodi1406/vcredist](https://github.com/abbodi1406/vcredist): Unlicense for its
  scripts; the files inside are Microsoft's. v0.107.0 (VC++ 14.52). Learn from
  its detection rules; fetch the files from Microsoft.
- [Legacy Update](https://github.com/LegacyUpdate/LegacyUpdate): Apache-2.0,
  0681179, 2026-12-03; v1.14.1.0. Brings Windows Update back on old Windows;
  its list of needed updates is a good check of ours.
- Microsoft's VC++ 14.29 (VS 2019) setup still accepts Vista; 14.44 refuses
  Vista; 14.50 and later refuse 7 and 8.0 too (read from the setups' own
  conditions).

## Open

1. Newest official NVIDIA, AMD and Intel driver per Windows, with its Vulkan and
   Direct3D level: decides which DXVK release can work where.
2. D3D12On7's licence text; whether a game that does not ship it can use it.
3. Which Mesa builds run on 7, 8 and Vista.
4. "wrap" wrapper DLLs for 7/8: not found under that name.
5. Wine's tests and Wine's PE DLLs on real Vista/7/8: build and try.
6. VxKex: ask its maintainers for a licence? (The owner's decision.)
