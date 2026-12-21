# Microsoft's newest runtimes for Vista, fetched from Microsoft

Status: design, 2026-12-20. Agreed in conversation: fetch from Microsoft, keep the files in VistaExt's own place, leave the runtime in System32 as it is.

## Why

Programs built with current Visual Studio fail on Vista with "vcruntime140_1.dll was not found" and similar, or crash later. OBS 31 is one: all 71 of its files that use the C++ runtime were built with Visual Studio 17.10 or later (linker 14.40+), and it brings no runtime of its own. Discord's new Rust client ("Phoenix") stops at "d3dcompiler_47.dll was not found".

On Vista the newest Visual C++ runtime Microsoft's setup accepts is VS 2017's 14.16 (docs/UPDATES.md, tested in the VMs). It lacks `vcruntime140_1.dll` (64-bit), `msvcp140_atomic_wait.dll`, `msvcp140_codecvt_ids.dll` and `vcruntime140_threads.dll`. Programs built with 17.10 or later also need `msvcp140.dll` 14.40 or newer: Microsoft changed `std::mutex` in 17.10, and such programs can crash on an older one (Microsoft STL changelog for 17.10; *to confirm in the VM with OBS*). Vista has no `d3dcompiler_47.dll` at all; Microsoft made it for 7 (KB4019990) and 8.1 and later.

## Goals

- On Vista, programs VistaExt runs get Visual C++ 14.44.35211 (VS 2022's final runtime) and `d3dcompiler_47.dll`, without the user installing anything by hand.
- VistaExt's scan (`vxauto`) counts these files as something VistaExt supplies, so a program that needs them is set up automatically.
- The files come from Microsoft's servers, on the user's PC. VistaExt's own download and setup contain no Microsoft file (VISTA_PORT_SCOPE.md: "Never ship Microsoft binaries").

## Non-goals

- Windows 7, 8 and 8.1: Microsoft's own 14.44 setup and KB4019990 install there; the missing-updates list keeps pointing at them.
- Programs VistaExt does not run. They keep System32's runtime.
- MFC, C++ AMP (`vcamp140`) and the other parts of the "Additional" runtime beyond the files listed below.

## Anti-goals (a failure even if it "works")

- Any change to System32's `msvcp140.dll`, `vcruntime140.dll` or other files of Microsoft's runtime setups. A 14.44 `msvcp140.dll` there would fail to load for every program on the PC: it needs `TryAcquireSRWLockExclusive`, which Vista's kernel32 lacks, and VistaExt only redirects DLLs outside the Windows folder.
- A downloaded file used without checking it is exactly the expected one.
- VistaExt's setup failing or stopping because the PC is offline.

## What the newest runtime needs on Vista (measured)

Import scan of 14.44.35211 against Vista SP2 with its updates (`out/apps/sys/vista64-deps`):

| File | On plain Vista |
|---|---|
| vcruntime140, vcruntime140_1, vcruntime140_threads, msvcp140_1, msvcp140_2, msvcp140_atomic_wait, msvcp140_codecvt_ids, vcomp140 | load as they are |
| msvcp140 | needs `TryAcquireSRWLockExclusive` |
| concrt140 | needs `Get/SetThreadGroupAffinity`, `GetLogicalProcessorInformationEx`, `GetCurrentProcessorNumberEx` |
| vccorlib140 | needs WinRT (combase) and `CoGetApartmentType` |

VistaExt's companions already have every one of these (kernelvx, olevx, combase). The export lists of msvcp140, vcruntime140, concrt140, msvcp140_1 and _2 are the same in 14.16 and 14.44.

`d3dcompiler_47.dll` 6.3.9600.18611 from KB4019990 for Windows 7 imports nothing Vista lacks (msvcrt, advapi32, kernel32, rpcrt4).

## Approaches considered

1. **Newest runtime in System32, VistaExt redirecting it there.** Every program on the PC would load the 14.44 `msvcp140.dll` and fail on Vista without VistaExt. Rejected (anti-goal).
2. **Vista-safe pieces in System32 only** (vcruntime140_1 and the other files that load as they are). This fixes "file not found" for every program, but leaves the 17.10 `std::mutex` crash, and puts Microsoft's names into System32 next to an older runtime. Rejected: it fixes the message, not the program.
3. **The newest runtime under VistaExt's own names, given to the programs VistaExt runs (chosen).** This is how VistaExt already supplies DLLs Windows lacks (`combase`, `shcore`, `d3d12`: `VX_NEWDLLS` in `src/common/companions.h`). Programs VistaExt does not run are not affected.

abbodi1406's all-in-one repack was looked at: its last Vista-compatible version installs 14.32, older than 14.40, and bundling it would ship Microsoft's files.

## Design

### Files and names (Vista builds only)

The setup puts copies under VistaExt's own names into System32 (SysWOW64 for 32-bit on 64-bit Vista), next to VistaExt's other DLLs. A new name is never longer than the original (vxload renames imports in place):

| Microsoft's name | VistaExt's copy |
|---|---|
| vcruntime140.dll | vcrtvx.dll |
| vcruntime140_1.dll | vcrt1vx.dll (64-bit only: Microsoft has no 32-bit one) |
| vcruntime140_threads.dll | vcrtthvx.dll |
| msvcp140.dll | mscpvx.dll |
| msvcp140_1.dll | mscp1vx.dll |
| msvcp140_2.dll | mscp2vx.dll |
| msvcp140_atomic_wait.dll | mscpawvx.dll |
| msvcp140_codecvt_ids.dll | mscpcvvx.dll |
| concrt140.dll | concrtvx.dll |
| vccorlib140.dll | vccorvx.dll |
| vcomp140.dll | vcompvx.dll |
| d3dcompiler_47.dll | d3dcvx.dll |

The builder may choose other names under the same rules: VistaExt's own (not a name any Windows has), unique, not longer than the original.

### Where the files come from

| What | Address (plain HTTP) | SHA-256 |
|---|---|---|
| VC_redist.x64.exe 14.44.35211 | http://download.visualstudio.microsoft.com/download/pr/ced55bd0-7b56-4221-832d-ba87f2f40e8c/CC0FF0EB1DC3F5188AE6300FAEF32BF5BEEBA4BDD6E8E445A9184072096B713B/VC_redist.x64.exe | cc0ff0eb1dc3f5188ae6300faef32bf5beeba4bdd6e8e445a9184072096b713b |
| VC_redist.x86.exe 14.44.35211 | http://download.visualstudio.microsoft.com/download/pr/ced55bd0-7b56-4221-832d-ba87f2f40e8c/0C09F2611660441084CE0DF425C51C11E147E6447963C3690F97E0B25C55ED64/VC_redist.x86.exe | 0c09f2611660441084ce0df425c51c11e147e6447963c3690f97e0b25c55ed64 |
| KB4019990 for 7, x64 | http://catalog.s.download.windowsupdate.com/c/msdownload/update/software/updt/2017/05/windows6.1-kb4019990-x64_35cc310e81ef23439ba0ec1f11d7b71dd34adfe5.msu | 4ee562192cf21716f3c38cac3c2b17ef73b76708001d8a075d31df0996f0c6b3 |
| KB4019990 for 7, x86 | http://catalog.s.download.windowsupdate.com/c/msdownload/update/software/updt/2017/05/windows6.1-kb4019990-x86_1365fb557d5e5917cbf59b507eac066ad89ea3f7.msu | 62101125e4619575a55a4ff63d049debd33e04b485b6616058862c525050e210 |

All four answered over plain HTTP on 2026-12-20, so Vista's own WinHTTP can fetch them without TLS 1.2. 14.44.35211 is VS 2022's final runtime and KB4019990 is from 2017: neither changes, so the hashes are fixed in VistaExt's code. A file whose hash differs is thrown away. The x64 PC needs both VC_redist files and both KB files (64-bit and 32-bit programs); a 32-bit PC needs only the x86 ones.

### Unpacking (on the PC, with Windows' own DLLs)

- **VC_redist.exe** is a WiX Burn bundle. Its attached container is a cabinet appended to the .exe (find it by its `MSCF` header; its length is in the header). Inside are MSI files and cabinets. The "Minimum" and "Additional" runtime cabinets hold the DLLs as `<name>.dll_amd64` / `<name>.dll_x86`. Vista's `cabinet.dll` (FDI) extracts them. (Verified on Linux with cabextract: the x64 bundle's `a12` and `a13`, the x86 bundle's `a10` and `a11`. The builder should find them by content, not by these names.)
- **KB4019990's .msu** is a cabinet holding `Windows6.1-KB4019990-<arch>.cab`, which holds the payload files `0` and `1` (named in `_manifest_.cix.xml`) and their component manifests. The payload is delta-compressed (`PA30`) with no base file. Vista's `msdelta.dll` (`ApplyDeltaB` with an empty source) expands it. The x64 package holds both the 64-bit (`amd64_...`) and the 32-bit (`x86_...`) `d3dcompiler_47.dll`.
- After unpacking, check each DLL: a PE file of the expected machine type, with the expected file version (14.44.35211.0 for the runtime, 6.3.9600.18611 for d3dcompiler_47).

### When it happens

- **VistaExt's setup on Vista**: a new step after the files are installed, "Get Microsoft's newest Visual C++ runtime and shader compiler for the programs VistaExt runs (about 45 MB)". It is checked by default. Offline, or after an error, the setup carries on and says so on its last page. `/quiet` does it too. `/noruntimes` leaves it out.
- **Later**: VistaExt's window, **More options**, **Missing updates**, gets an entry for it while it is missing, with a button that does the same.
- Downloads go to `%ProgramData%\VistaExt\Downloads` and are deleted after unpacking.
- **Uninstall** removes the copies. **Update/reinstall** keeps them if they are already there and correct.

### vxload: giving them to programs

- The copies are `VX_NEWDLL` entries on Vista: an import of `msvcp140.dll` becomes `mscpvx.dll`, and so on, when VistaExt's copy is there. Unlike the other new DLLs, this applies even though Windows has a `msvcp140.dll` in System32. It does not apply when the program's own folder has its own copy, because the program's own copy wins, as it does without VistaExt.
- `in_windows` must not exclude these copies: they live in System32, but vxload rewrites their imports like those of a program's DLL. They import each other (`msvcp140_atomic_wait` imports `MSVCP140.dll`) and need kernelvx's functions.
- `LoadLibrary("d3dcompiler_47.dll")` and `LoadLibrary("vcruntime140_1.dll")` at run time get the same mapping as imports, the way VistaExt's other new DLLs are handled at run time.
- If the copies are missing (the user skipped the download), nothing changes compared with today.

### vxauto: recognising programs that need them

- A missing `vcruntime140_1.dll`, `msvcp140_atomic_wait.dll`, `msvcp140_codecvt_ids.dll`, `vcruntime140_threads.dll` or `d3dcompiler_47.dll` counts as filled by VistaExt when its copy is there, so such a program is registered.
- A program or DLL of its folder that imports `msvcp140.dll` and was linked by linker 14.40 or later (optional header `MajorLinkerVersion` 14, `MinorLinkerVersion` >= 40) counts as needing VistaExt when System32's `msvcp140.dll` is older than 14.40 and VistaExt's copy is there.
- The error reports (`src/vxauto/reportfile.c`) stop telling Vista users to install a Visual C++ runtime for these files when VistaExt's copy is there.

### Tests

- **Wine suite**: the unpacking code against the real downloaded files (fetched once into `out/test`, checked by hash; the test is skipped with a note when offline). Then vxload's mapping, through `vxpatch /rewrite` as for the other new DLLs.
- **VMs (vista32, vista64)**: install VistaExt with the download, then run a test program built here that imports `vcruntime140_1.dll` and `msvcp140_atomic_wait.dll`. Then OBS 31's folder: record how far it gets. It is expected to stop at something else (`CreateDXGIFactory2`, `d3d12.dll`, `DnsQueryEx` are on the list in out/gaps/RANKED.md). The VMs have no network, so there the files come from the test CD into `Downloads`, and the setup uses them when their hash is right.

## Left to the builder

- The exact names of the copies (rules above).
- How the setup step looks, within the wizard's existing style.
- Whether the download runs in the setup process or in `vxctl`, as long as offline or failure never stops the install.
- How vxauto reads `msvcp140.dll`'s version.

## Calls made without asking (check these)

- Vista only; 7, 8 and 8.1 keep Microsoft's own setups.
- Plain HTTP with fixed SHA-256 hashes instead of HTTPS (Vista's WinHTTP has no TLS 1.2 by default).
- d3dcompiler_47 comes from the Windows 7 update KB4019990 and is included in the same step.
- On by default in the setup, with a switch to leave it out.
- Copies in System32 under VistaExt's names (as VistaExt's other DLLs), not in Program Files.
