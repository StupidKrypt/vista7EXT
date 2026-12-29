# VistaExt: blind spots, conflicts and risks

This document says where VistaExt rests on assumptions that have not been proven, what it can break, and what has and has not been tested. Read it before you install VistaExt on a PC you depend on.

**In short:** VistaExt works by giving programs functions this Windows does not have, and by telling them they run on a newer Windows. Both are effective, but both are guesses about how a program will behave. Each real program tried so far has found at least one wrong guess. Treat every new program as untested until you have seen it run.

---

## 0. Installing programs: known problems and what you can do

What can go wrong when you install a program with VistaExt, and what to try. This describes Beta 1.7 and the fixes made after it (commit 7e4b52b, not released yet); where the two differ, it says so. "Read in the code" means nobody has seen it happen in a test yet. The README has the step-by-step guide ("Installing programs with VistaExt").

| Problem | What you can do |
|---|---|
| **A setup says your Windows is too old** ("requires Windows 10", "no longer works on this computer"). Many setups run on this Windows by themselves; VistaExt then only watches them and does not lie to them about the version. When such a setup refuses, VistaExt notices, sets it up, and the icon next to the clock says **"Start it again"**. | Close the setup and start it again. This needs the tray icon and "Automatic error reports" turned on (both are on after installing). |
| **Firefox's and Thunderbird's installers said "requires Microsoft Windows 10 or newer"** at the first start (up to 1.9.2 test 3): they are compressed, so VistaExt could not see beforehand that they refuse. | Fixed after 1.9.2 test 3: Mozilla's installers are told Windows 10 from the first start. Before: close the message and start the installer again. |
| **"Start it again" does not appear.** VistaExt recognises a refusal by English words that name Windows ("Windows 10", "version of Windows") or by a setup that opens a "requirements" web page. In Beta 1.7, Inno Setup's own message ("This program requires Windows version 6.1 or later") did not match; since the fixes after 1.7 it does (`refuses_windows` in `src/vxauto/reports.c`; not tested in a VM). In Beta 1.7, setups signed by Microsoft were never told another version; since the fixes after 1.7 only Microsoft's updates, runtimes (Visual C++, .NET, DirectX, WebView2) and driver packages see the real version, and Microsoft's application setups (VS Code) get "Start it again" like any other (§10). | Right-click the setup and choose **Open with VistaExt**. Or right-click the VistaExt icon next to the clock, **Windows version told to programs**, tick **Tell setup programs too**, and start the setup again; untick it when you are done. |
| **Silent installs of Inno Setup setups** (`/VERYSILENT`) can stop and ask whether to install for everyone or only for you (GIMP 3). | Add `/ALLUSERS` (or `/CURRENTUSER`): GIMP 3 then installed on Vista. |
| **The program does not start the first time**, right after its setup ends, or a setup you double-click within 2 seconds of the download fails. VistaExt looks at a new program a few seconds after the last file is written (§3, §10). | Start it again. The icon next to the clock says so when it noticed. |
| **A setup on a USB stick, a DVD, a network share or another drive** is not watched. | Copy it to your Downloads folder first, or right-click it and choose **Open with VistaExt**. The same for a program folder outside Program Files and your user folder (a portable program in `C:\Games`, for example). |
| **An `.msi` package refuses this Windows.** A double-click goes through VistaExt's `msifix`, which makes a corrected copy. A package started with `msiexec /i` from a command prompt, a batch file or a program VistaExt does not run is installed unchanged and can refuse (read in the code). | Double-click the `.msi`. In a script use `"%ProgramFiles%\VistaExt\msifix.exe" /install <package>.msi`. |
| **An `.msix` or `.appx` package** (new after the fourth build of 1.9.1). It is installed like an ordinary desktop program, without the "package identity" of Windows 10. So these do not work: a service that belongs to the package (Claude's "Cowork" needs one, and Hyper-V), Explorer entries of the package, a registry of its own (`Registry.dat`), files it expects to see in Windows' own folders (`VFS`), and updating itself: there it may do nothing. Store apps, packages for ARM and packages without a signature are refused. In VMs with 64-bit Vista, 7, 8 and 8.1 Claude's own package installs, opens its first page, runs five minutes and is removed again; signing in to Claude, and any real PC, are not tested. | To update, download the newer package and open it: it takes the old one's place. If VistaExt says that it does not know who issued the signer's certificate, Windows' root certificates are old ([docs/UPDATES.md](docs/UPDATES.md)). |
| **A setup `.exe` that installs an `.msi` itself** (WiX "Burn" bundles and others) and runs on this Windows by itself: VistaExt only watches it, so its package is checked against the real Windows and can fail with error 1603 or 0x80070643 (read in the code). Packages that hide their version check elsewhere than the usual place can still refuse after `msifix`. | Right-click the setup, **Open with VistaExt** (not tested for this case). |
| **A program's setup needs a runtime Microsoft no longer makes for this Windows**: .NET Framework 4.8 refuses Windows 8 (tried in the VMs) and is not made for Vista (4.6 is the last, Microsoft Learn). The program's setup then fails or rolls back, and VistaExt does not say why. (The newest Visual C++ runtime refuses Vista, too; there VistaExt answers in its place and gets the runtime for the programs it runs, which needs an internet connection. Not run on a real Vista yet.) | Install the last runtime for your Windows first ([docs/UPDATES.md](docs/UPDATES.md), "Runtimes"), then the program. Whether the program then works with the older runtime depends on the program. |
| **"... could not start", "MSVCP140.dll was not found", or a black window.** The program needs a Microsoft update or runtime this PC lacks. | Open VistaExt's window, **More options**, **Missing updates**, and install what it lists, in that order. The full list per Windows is [docs/UPDATES.md](docs/UPDATES.md). |
| **Windows 8.1 without the "Update" KB2919355:** the missing-updates list does not name it, but the updates it does name need it (read in `src/common/prereq.h`). | Install KB2919442, then KB2919355 first ([docs/UPDATES.md](docs/UPDATES.md), "Windows 8.1"). |
| **A link in the missing-updates list does not open.** Some of them are `https` addresses; Internet Explorer on Vista, and on 7 and 8 without TLS 1.2 turned on, may not open them (read in the code, not tried). | Copy the address into another browser (Firefox, Supermium), or open it on another PC and copy the file over. |
| **64-bit only programs on 32-bit Windows** (Spotify's setup, for example). | Nothing: VistaExt does not run 64-bit programs on 32-bit Windows. |
| **A setup that checks the version in a helper it unpacks** (the NVIDIA app: its log names its own Windows version check, 6.1 against 10.0, on a real Windows 7 PC). In Beta 1.7 the helper saw the real Windows. Since the fixes after 1.7, a setup that is told the version passes it on to a helper it has just unpacked (`src/vxauto/pipe.c`; the suite checks it with a test setup). | Not tested with NVIDIA's own setup. If it still refuses: "Tell setup programs too" (above), then start it again. |
| **Brave's online setup ends with `0x80040809`** ("no update available") on Windows 7, Beta 1.7 and earlier. Google-style online setups (they carry the tag `Gact2.0Omaha`) were not told the chosen version, and Brave's server offers nothing for Windows 7. | Fixed after 1.7: such setups are told the version. Brave's online setup installs and runs on 7 and 8.1 (64-bit VMs, 2026-12-12). With Beta 1.7: use Brave's offline setup (`BraveBrowserStandaloneSetup.exe`), which installed on Vista, 7 and 8 (§11). |
| **A program that ran by itself is set up anyway** (Beta 1.7). It counted a program that imports from `winspool.drv` (printing; for example GeForce Experience's `libcef.dll`) as "cannot start by itself", because it looked for `winspool.drv.dll`. A name missing from a program's own DLL (Steam's `tier0` during an update) counted the same way, and ARM64 helpers in a setup's folder (Brave's) were set up on x86 and x64 PCs. **Fixed after 1.7** (the suite checks the `winspool.drv` case). | With Beta 1.7, if such a program misbehaves: right-click it, **Properties**, tab **VistaExt**, and untick that VistaExt runs it. |
| **Edge's offline `.msi` on Vista and 7: fixed (2026-12-20, after Beta 1.8 test 2), installs when it is opened as a user opens it** (double-click, or a setup's `msiexec`, which go through msifix). Its built-in updater, which `msiexec` runs during the install, had two problems: it looks up `OOBEComplete` in kernel32 by name and stopped with `0x8007007F` (kernelvx has it now), and then asked `GetTokenInformation(GetCurrentProcessToken(), ...)`: Windows 8's token pseudo-handles (-4, -5, -6) are inline in the SDK, Vista and 7 call them invalid, and it stopped with `0x80070006`. vxload now answers token questions about them on Vista and 7. Edge 157 x64 installed in the Vista and 7 x64 VMs; whether it then runs well was not checked in that run. A plain `msiexec /i` from a command prompt skips msifix, so its updater is not patched and it still fails: open the package instead, or run `msifix /install` on it. Microsoft's last Edge for 7 was 109. | Edge's `.msi` installed on Windows 8 (§11). |
| **Chrome on Windows 7** (its `.msi`, installed after the fixes after 1.7): its first-run page shows cards without text. Not looked into. | Not known. |
| **System Restore point on Windows 8 and 8.1:** Windows makes no new restore point if one was made in the last 24 hours (Microsoft Learn, `SRSetRestorePointW`, Remarks), and VistaExt's setup does not tell you. | Check in System Protection whether the restore point you rely on is there. |
| **The icon next to the clock comes back** although you unticked "Show VistaExt's icon" on the last page of the setup. That box only stops it from starting now (read in the code). | Right-click the icon, untick **Show this icon when Windows starts**. |
| **Uninstalling says to restart, but nothing was removed**, when an antivirus took away `vxauto.exe` (read in the code: `uninstall.cmd` stops with "Nothing has been removed"). | Install VistaExt again over it, then uninstall. |
| **Windows 10 or 11.** VistaExt is not for them. Its setup warns, but offers "Install anyway". | Do not install it there. |

Every program not named in §7 and §11 is untested. A program that worked with "Windows 10" chosen can fail with "Windows 11" chosen (§11, "Windows 11 chosen: automatic installs"): when in doubt, keep the default, Windows 10.

---

## 1. What has been verified, and how

| Claim | Evidence | Not covered |
|---|---|---|
| The DLLs, vxpatch, version settings, WebView2 folder, msifix and uninstall work on Vista SP2, 7 SP1, 8 and 8.1 (x86 and x64) | The build after Beta 1.7 (commit 7e4b52b, 2026-12-12, all passed): Vista x86 330/330, Vista x64 451/451, 7 x86 328/328, 7 x64 449/449, 8 x86 321/321, 8 x64 442/442, 8.1 x86 319/319, 8.1 x64 440/440. Beta 1.7 itself (2026-12-12), all with updates except 8.1: Vista x86 327/327, Vista x64 448/448, 7 x86 325/325, 7 x64 446/446, 8 x86 318/318, 8 x64 439/439, 8.1 x86 316/316, 8.1 x64 437/437. Earlier: test suite in VMs (branch `overnight-2026-12-04`, 2026-12-05): Vista x64 448/448, Vista x86 327/327, 7 x64 446/446, 7 x86 325/325, 8 x64 439/439 (Beta 1.4: 388, 286, 386, 284, 381); uninstalling with a restart passes on all five, updating from Beta 1.1 on Vista x86 and 7 x86 (file mode, in-memory mode, crash window). Also Wine (file mode only: Wine has no Application Verifier). | Windows 8.1 was tested without its last updates (KB5022352 not tested yet). Real programs and their setups (§7, §11) ran only on 64-bit Windows: Vista, 7 and 8, and on 8.1 x64 only Brave's and VS Code's setups and two Qt 6 programs (Flameshot, Prism Launcher). **None on 32-bit Windows.** Real hardware: one Windows 7 PC, with Beta 1.6. Not tested with antivirus, or on non-English Windows. |
| `VistaExtSetup.exe /quiet`, its Programs and Features entry, the automatic-mode service and `/uninstall` | VM program run (see section 7); the wizard was used with the keyboard in the setups run (§11) | UAC prompts (the test VMs sign in as the built-in Administrator). Uninstalling VistaExt itself from Programs and Features by hand. |
| Automatic mode makes a program copied into Program Files work with no user step | VM program run (see section 7); real setups in §11 (MSI, Inno Setup, NSIS, Squirrel) | 32-bit Windows and 8.1; program updates; several users; logged-off users |
| Chromium/Electron programs (Brave, Discord) | VM program run (see section 7) | GPU drivers (the VM has none for Direct3D 11), sign-in, video, sandbox |
| `.msi` double-click → msifix | Unit test of msifix and the Epic Games package | The double-click flow itself (Explorer → msifix GUI mode) |

## 2. Assumptions that turned out wrong (so similar ones are likely)

These were found by running real programs. They show the *kind* of failure to expect from programs that have not been tried.

1. **"Telling a program it runs on Windows 10 is harmless."** It is not. The program then skips its own workarounds for older Windows. Chromium names its shared-memory sections only on Windows < 8.1, because older Windows ignores the access list of unnamed sections. Told "Windows 10", it skipped that and crashed in its own safety check (Brave, Discord). Fixed in `kernelvx` by naming such sections. **Every other "if older than Windows X" workaround inside a program is skipped the same way.** VistaExt cannot know them all.
   The same happened again one layer further. Told "Windows 10", Chromium asks `CreateProcess` for Windows 10-only attributes (job list `0x2000D`, component filter `0x2001A`). Windows 7 refused them, the GPU process never started, and Brave and Discord quit with "GPU process isn't usable". Fixed: `kernelvx` leaves out attributes this Windows lacks and reduces the mitigation mask to Windows 7's. **The child processes then run without those extra restrictions**, which is a security trade-off. After both fixes, Brave runs on Windows 7.
2. **"If the imports resolve, the program starts."** Not true. Brave checked kernel32's *file version* as well (fixed with `versvx`). Epic Games shipped its own copy of an API-set DLL that Windows 7 couldn't use. A DLL unloaded while VistaExt code was still in use (fixed by pinning).
3. **"An MSI's version checks are in `LaunchCondition`."** Epic Games reads the build number from the registry into its own property. msifix now handles that pattern, but other private patterns will exist.
4. **"Patching as SYSTEM is safe because only admins write to Program Files."** The VistaExt service also watches every user's `AppData\Local`, which the user controls. A planted hard link could have made the SYSTEM service overwrite a file the user may not change, which is a privilege escalation. Fixed: the service now works there as that user, and vxpatch refuses hard-linked files and backups. The parser that reads those files still runs inside the SYSTEM process (see section 6).
5. **"It passed the test suite on Vista, so the tools work on Vista."** They had a latent crash. The tools are built without stack probes, so any function with a stack frame over 4 KB can skip Windows' stack guard page. Whether that crashes depends on how much stack an earlier call happened to touch. The suite passed. Then, on the same Vista VM:
   - `vxpatch` crashed silently;
   - the setup crashed (0xC0000005);
   - the automatic-mode service died at start.

   The service's watcher thread did the same on Windows 7, so the service never saw a change. Fixed: the programs now commit 256 KB of stack up front. The build also refuses any DLL with a frame of 4 KB or more, since DLLs run on other programs' threads. **Passing tests did not show this; only a different sequence of calls did.**
6. **"If it builds and passes under Wine, it loads on Vista."** The build uses Wine's import libraries, which place some functions where Windows 8+ has them. The security fix made the tools bind `OpenThreadToken` to kernel32. Vista only has it in advapi32, so `vxpatch`, `msifix` and `vxauto` stopped loading on Vista, while the Wine tests and Windows 7 passed. Caught only by the Vista VMs. The build now checks every program's imports against the real Vista and 7 export lists (`tools/vistacheck.py`).
7. **"A program folder in Program Files is one program."** `Program Files (x86)\Steam` contains every installed Steam game. Fixed: the VistaExt service now skips game libraries and folders with an anti-cheat system. *This change is in the tested build, but no game or anti-cheat folder was part of any test.*

## 3. Blind spots

- **"Any modern program" is not achievable by this design.** VistaExt implements about 290 functions (Windows 10 has tens of thousands). A program that needs a function it lacks still fails, whether at start-up (missing import) or later (a stub says "not supported" and the program doesn't cope). Frameworks with known large gaps:
  - Qt 6
  - .NET 8+ (since 1.9.1 a self-contained .NET 11 program, ShareX 22.5, installs, takes pictures of the screen and starts again on Vista, 7, 8 and 8.1 x64, in VMs only; its recording, uploads, text recognition and other languages than English were not tried; no other .NET 8+ program was)
  - WinUI / Windows App SDK
  - anything UWP or WinRT
  - DirectX 12
  - Direct3D 11.1+ features
  - per-monitor DPI
  - modern touch input
- **Vista needs Microsoft updates first.** Without KB971512/KB971644 (Direct3D 11, DirectWrite, Direct2D) Chromium and Electron cannot start. Without KB2999226/KB3118401 (Universal C Runtime), many programs, including Firefox, can't start. VistaExt does not ship these; setup only warns.
- **No GPU in testing.** Chromium runs with `--disable-gpu` under the Chromium setting. Whether a real Direct3D 11 driver on Vista/7 works with current Chromium is unknown. Epic Games needs a D3D11 adapter and stopped there in the VM.
- **DirectComposition on Vista and 7 (`src/dcomp/tree.c`, `src/dxvx/compchain.c`).** VistaExt's own: a device of version 1 whose visual tree shows one swap chain made with `CreateSwapChainForComposition` in a window, which is what gpui (Discord's Phoenix client, Zed) and Qt 6's see-through windows use. Each picture is copied into an ordinary swap chain of the window. *Checked under Wine with the pixels read back, also with Microsoft's own Direct3D 11 and DXGI files of Windows 7's Platform Update.* **Not run on a real Vista or 7 yet**, and with DXGI 1.1 (Vista, 7 without the update) not at all: Wine cannot run a swap chain of those. Limits: transforms, effects, animations, surfaces, and more than one picture in a window are refused (`DXGI_ERROR_UNSUPPORTED`); what the program paints into the window itself covers the picture until the next one; transparency needs the composed desktop with transparent window frames; an `_SRGB` view of the buffer is not possible. Chromium wants version 3, which no Windows before 10 has: it gets `E_ACCESSDENIED` and, with the GPU on, `--disable-direct-composition`.
- **Network security is the operating system's, except on Vista.** Programs that use Windows' TLS (WinHTTP, WinINet, SChannel) need TLS 1.2. On 7 and 8 VistaExt turns it on for the programs it runs; others need KB3140245 and a registry setting. Old root certificates cause the same symptoms. Chromium and Firefox bring their own TLS, but still use Windows' certificate store (Chromium) or their own (Firefox).
- **TLS 1.2 on Vista is VistaExt's own (`secvx.dll`), for the programs it runs only.** No update gives Vista's WinHTTP and WinINet TLS 1.2 with AES-GCM, the only thing many servers accept. `secvx` answers the SChannel calls of such a program with BearSSL (Thomas Pornin's library, MIT licence, `third_party/bearssl`). The server's certificate is still checked by Windows, with its certificate store and the program's own rules; expired, wrong-name, self-signed and untrusted ones are refused as before (tested).
  - It is security code in VistaExt's hands now: when BearSSL publishes a fix, VistaExt has to be updated too. `VX_NO_TLS=1` (environment variable) leaves Windows' own TLS in place.
  - It does TLS 1.0 to 1.2, not 1.3. It sends no client certificate (a server that insists on one refuses), resumes sessions only within the program that made them, and offers the protocol names (ALPN) the program gives it. A program that allows only TLS 1.3 is told that this does not work.
  - Windows' own programs (Internet Explorer, Windows Update) are not changed and still cannot open such sites.
- **Signatures on Vista.** Vista's `wintrust` hashes program files with SHA-1 and older only, so every file signed since 2016 "did not verify", and programs that check themselves stopped (Spotify). For the programs VistaExt runs, `wintrvx` computes the SHA-256 (384, 512) file hash; who signed, and whether Windows trusts them, is still Windows' own check. Changed files are refused exactly as on Windows 7 (six ways of changing one compared).
- **Jobs within jobs.** Before Windows 8 a process can be in one job only. A second one that restricts nothing is said to have worked (`AssignProcessToJobObject`, Vista and 7): a child then may outlive the program that started it. One that restricts (a sandbox) still fails.
- **Watched folders only.** The VistaExt service watches:
  - `Program Files`
  - `Program Files (x86)`
  - each user's `AppData\Local` and `AppData\Roaming` (programs installed per user)
  - each user's Downloads and Desktop, for setup programs only (single files, not folders)

  It finds the profiles in Windows' profile list (so a profile outside `C:\Users` is found), and a signed-in user's real folders (a Downloads folder moved to another drive, for example). A user who signs in for the first time after the service started is watched from that sign-in. Programs elsewhere are not watched and need the right-click entry. Examples:
  - other drives
  - `C:\Games`
  - portable apps on the Desktop or in Downloads
  - `ProgramData`
- **Missed changes.** If Windows' change notification overflows (thousands of files at once), the service checks every program folder in that place that was created or changed in the last hour. An update deep inside an older folder that doesn't change the folder's own time can still be missed until the next change or `vxauto /scan`.
- **Patching takes time, and a program started before it finishes fails.** On Windows 7 Brave was done about 15 s after the copy. On Vista, with the disk busy, it took over 8 minutes (`chrome.dll` alone is 280 MB and was read whole, more than once). Files are now mapped instead of read, so only the parts VistaExt looks at come from the disk: checking a 200 MB program took 6–13 s instead of 18–46 s on the slow test PC (§8c), using 14–17 MB of memory instead of 220 MB. Brave itself has not been re-measured on Vista.
- **The first start right after an installation or update can fail.** A program an installer starts itself is looked at before it starts. One started through Explorer (the last page of Steam's setup and others) is not seen: VistaExt sets up new programs that certainly need it 3 seconds after the last file was written, the rest after 20 seconds or when the setup has ended. Started sooner, the first start fails, the program is set up at once, and the tray icon says to start it again.
- **Programs in a logged-off user's AppData** are retried for about 10 minutes and then left until the next change.
- **Extra start-up options** (the `ARGS:` setting, the Chromium option) do not reach programs that use the shared C runtime's `argv`.
- **Only English Windows was tested.** Paths with non-ASCII characters and long paths (> 260 characters) are not handled specially.

- **Microsoft's newest Visual C++ runtime and `d3dcompiler_47.dll` on Vista (`vxctl runtimes`, since Beta 1.8 test 3; design: `docs/superpowers/specs/2026-12-20-microsoft-runtimes-design.md`).** VistaExt downloads Microsoft's own files from Microsoft (checked by SHA-256) and puts copies under its own names (`mscpvx.dll`, `vcrt1vx.dll`, `d3dcvx.dll`...) in System32 and SysWOW64 for the programs it runs; Windows' own runtime is not touched. *Checked under Wine only (mechanics):* fetching, unpacking the Visual C++ setups, placing and removing the copies, programs' imports going to them, and recognising programs that need them. **Not run on a real Vista yet.** The shader compiler part (KB4019990) needs Windows' `msdelta.dll`, which Wine does not have: that part is untested. Setup fetches them (a box on its first page; `/noruntimes` leaves them out), and **More options**, **Missing updates** offers them later. A setup that brings Microsoft's newest Visual C++ package along gets the same instead of that package, which refuses Vista. Programs VistaExt does not run have no use of them. That programs built with Visual C++ 14.40 or newer need `msvcp140.dll` 14.40 or newer comes from Microsoft's STL changelog, not from a test.
- **Programs that close because this Windows is too old (after Beta 1.8 test 3).** VistaExt tells such a program the Windows version it reports (or Windows 10 if none is set) from then on, in three cases: (1) a program it runs shows a box like "Windows Vista is not supported" or "requires Windows 7 or later" and ends; (2) any other program shows such a box and closes within two minutes (the tray icon reads that box on the user's desktop; other programs' boxes go no further than the tray icon unless they are such a refusal); (3) a windowed program it runs, told the real version, reads it (`GetVersion`, `GetVersionEx`, or a failed `VerifyVersionInfo` check) and ends within ten seconds with an error code, without a box and without starting anything. A program that ends with code 0, crashes, reads the version only through `RtlGetVersion` or the registry, or shows its message in a language other than English, is not caught by (3) or (1)/(2). A program the user set to the real version, Windows' own programs, and games and anti-cheat folders the user did not register are left alone. *Checked under Wine:* the words, the rule for (3), and what the service sets. **The tray and the service's ended-program path were not run in a VM.** A wrong guess makes a program be told a newer Windows; the VistaExt window undoes it.

## 4. Integration conflicts

| With | What can happen | What VistaExt does |
|---|---|---|
| **Code signatures** | None any more: no program file is changed (since 1.5). Only the DLLs inside VistaExt's own copy of an `.msi` package are. | Files that 1.4 and earlier changed are put back by the update; one that is running, when it is closed; one on a drive that is not plugged in, when it is there again. |
| **`Debugger` entries** (Image File Execution Options) | A program whose header asks for a newer Windows is started through `vxrun.exe`. Task Manager shows both, as two processes. If someone ends `vxrun`, the program itself goes on, but who started it thinks it has ended. Security software may dislike such entries: malware uses them as well. `CreateProcess` of a program that needs administrator rights shows the UAC question, where Windows would give the caller error 740. | Only programs with such a header get the entry. Programs VistaExt runs start others directly, without it. |
| **Anti-cheat and DRM** | Redirected functions in a game's process can be treated as cheating (account bans). | The service skips game libraries and anti-cheat folders, unless you registered the folder (or the program) yourself: since Beta 1.8 test 3 your choice counts there too, also for programs that arrive in it later. "Open with VistaExt" still works on them. Don't register an online game's folder: its anti-cheat can ban the account. |
| **VistaExt itself beside an anti-cheat** | Even a game VistaExt leaves alone runs on a Windows with VistaExt's service, files and settings. An anti-cheat may take that for cheating; nobody outside its makers knows. | A warning when a game with a known anti-cheat comes to the front (by the names of files in its folder, or the game's name), and before such a game is set up by hand. A game it does not know gets no warning. VistaExt hides nothing from an anti-cheat. |
| **Vista refuses signed downloads** | Vista's check of downloaded files refuses many programs with a valid, newer signature: nothing happens, or the file is gone. Seen on Vista without VistaExt too (VMs; not checked on a real PC). | "Open with VistaExt" and "Get a Store app" check the signature with Windows themselves, name its publisher and ask before they open the file. A double-click goes past VistaExt and still fails. Files without a signature get Windows' own question, as before. |
| **Antivirus** | A DLL that Windows loads first into other programs, and redirected functions, look like an attack. Antivirus may quarantine VistaExt's files or stop programs. | Reported by a user (2026-12-25): Windows Defender removed a file during an update as "Wacatac.H!ml" (a machine learning guess), and Setup said that it was done. Setup now warns before it starts when Defender's real-time protection is on, compares every file with the original before and after installing, and says so when one is missing. A file taken away later than a few seconds after the installation is not noticed: run the setup again. Setup never turns protection off by itself. |
| **Windows Installer patches and cached packages** | msifix installs a *modified* package with the same package code. Later `.msp` patches, repairs that fall back to the original source, or a "different package with the same code" check can fail. | The fixed copy is kept in `ProgramData\VistaExt\Packages`, so repairs use it. Updates via `.msp` are untested. |
| **`.msi` file association** | VistaExt changes what double-clicking an `.msi` does, so every package goes through msifix (now a windowed program: no console window). A package msifix doesn't change installs as usual. | The previous command is saved and restored when VistaExt is switched off or uninstalled. If another program changes the association while VistaExt is installed, VistaExt puts *its* saved value back. |
| **DLLs Windows lacks** (`combase`, `shcore`, `d3d12`, Vista's `kernelbase` and `bcryptprimitives`, the `api-ms-win-*` API sets) | **Fixed in 1.3.** Up to 1.2 VistaExt put them into System32 under their Windows names, where **every** program found them, also those VistaExt does not run: a browser that runs on Vista by itself (Supermium) then loaded VistaExt's `bcryptprimitives.dll` in its sandboxed tab processes, whose `ProcessPrng` ends the process when `RtlGenRandom` fails there - every tab crashed. And any program that loaded `kernelvx` through one of them was told the global Windows version. Since 1.3 they have names of VistaExt's own (`combvx`, `shcrvx`, `d3dvx`, `bcryptprimvx`, `vxs-ms-*`/`vxe-ms-*`; Vista has no `kernelbase` of VistaExt's at all, `kernelvx` stands in for it). Programs VistaExt runs get them in place of the Windows name - imports (`vxload`, `vxpatch`) and `LoadLibrary`/`GetModuleHandle` (`kernelvx`), always asking Windows first; other programs find exactly what Windows has (VM test: a probe program's view before and after installing is compared). An update removes the earlier version's files. `kernelvx` also leaves a process VistaExt does not run unchanged even if it gets loaded there. **Windows' own DLLs inside a program VistaExt runs** take the newer Windows' paths when the program is told a newer version, and then load API sets this Windows lacks (Windows 7's shell, told Windows 10, loads `api-ms-win-core-url-l1-1-0` and refuses to start programs without it - found in the VMs after the rename). On Windows 7 and 8, `vxload` therefore gives each program it runs its own copy of Windows' API-set map (`PEB->ApiSetMap`) with an entry for each API set Windows lacks and VistaExt has, pointing at VistaExt's `vxs-ms-*` copy: Windows' entries are never overridden, no file is shadowed, and the programs it starts get Windows' map. (A `PATH` entry was tried first and dropped: children started by Windows' own code, such as a browser opened from a link, inherited it.) Vista has no API-set map, and its own DLLs use no API sets. Windows 7 and 8 RTM both use the map's version 2 (checked in their `apisetschema.dll`: 35 and 356 sets); 8.1 uses version 4 (checked: 501 sets on x86, 502 on x64), extended the same way since 1.7. Non-API-set names (`combase`, `shcore`, `d3d12`) are not offered to Windows' own DLLs this way. | Verified in the VMs; see `probe.exe` in `tests/vm` (`/ldr`, `/child`). |
| **`d3d12.dll`** (Direct3D 12, which no Windows before 10 has; VistaExt's is `d3dvx.dll`, given only to programs VistaExt runs) | Programs that import it directly (Qt 6's rendering layer: OBS) can now start. Every function says "not supported" (`D3D12CreateDevice` returns `DXGI_ERROR_UNSUPPORTED`), as on a PC whose graphics driver has no Direct3D 12, and such programs use Direct3D 11. A program that only checks whether `d3d12.dll` loads, and then assumes Direct3D 12 works, would be misled. | A program's own `d3d12.dll` (Direct3D 12 on Windows 7 for some games) is found first and not affected. Its export numbers come from Wine's copy and agree with what Qt imports; not compared with a Windows 10 copy. |
| **Microsoft's C runtime update (KB2999226/KB3118401)** | It installs some `api-ms-win-core-*` DLLs with the same names as VistaExt's. | VistaExt never overwrites a file without its marker. If the update replaces VistaExt's copy, Windows' copy wins, and uninstall keeps it. Tested in the VM program run on 7 and Vista. |
| **The version setting (PEB)** | It changes what *Windows' own DLLs inside that program* see too (C runtime, .NET, comctl32, Direct3D...). They may take newer code paths. | Every program VistaExt runs is now told the global version (Windows 10 by default), not only Chromium programs; "this Windows' own version" in the tray menu, or per program in the VistaExt window, turns it off. Programs VistaExt does not run are never told anything. |
| **`GetProcAddress`** | In a patched program, looking up a newer function by name now finds VistaExt's version. A program that used to fall back cleanly when the function was missing now uses a stub. | By design (otherwise many programs fail). It is the main backward-compatibility risk, see below. |
| **Undo vs. the service** | Undo puts the originals back and saves "OFF" for that program, so the service leaves it alone. Applying in the VistaExt window replaces "OFF". | |

### Notifications delivered through a hidden window

Windows 8 offers power-setting, suspend/resume and device notifications as callbacks (`PowerSettingRegisterNotification`, `RegisterSuspendResumeNotification`, `CM_Register_Notification`). Vista and 7 deliver the same events only to windows. So the first callback registration of each kind gives the program **one hidden window on a thread of VistaExt's**, which receives what Windows sends and calls the program's callbacks on that thread (Windows 8 calls them on a thread of its own, too). Before November 2026 these registrations succeeded and never called back.

- Windows sends a power setting's current value right after it is registered, so the first callback comes at once, as on Windows 8.
- Unregistering runs on the window's thread: once it returns, no callback of that registration is running or still to come.
- Registering from inside a DLL's `DllMain` waits for that thread to start and can deadlock. Windows' own function does not have this limit.
- Device-instance notifications (`CM_NOTIFY_FILTER_TYPE_DEVICEINSTANCE`) have no counterpart on Vista or 7: that filter fails with `CR_CALL_NOT_IMPLEMENTED`. Device interfaces and device handles work.
- Windows 7's `powrprof.dll` has `PowerSettingRegisterNotification` (undocumented there) but refuses the callback form. Windows' function is asked first; VistaExt's window takes only what Windows refused.
- Suspend and resume reach a top-level window directly (Windows broadcasts them). A message-only or child window registered for them gets them passed on by VistaExt.

### Power requests on Vista

`PowerSetRequest` and `PowerClearRequest` are counted per request and type, and one helper thread holds the combined state for the process (Vista's `SetThreadExecutionState` belongs to the calling thread and is a single state). A request whose handle is closed without being cleared stays in force until that handle value is used again for a new request, or the process ends; Windows 7 ends it at once.

### Windows 8: process protections for child processes

Measured in the VMs with `tests/vm/mitigtest` (no VistaExt involved): Windows 7 refuses any mitigation-policy mask that is not 4 bytes in `UpdateProcThreadAttribute` itself (error 24) and knows DEP, ATL thunks and SEHOP. **Windows 8 (build 9200) accepts any 8-byte mask there and checks it only in `CreateProcess`**, which fails with `ERROR_INVALID_PARAMETER` for a policy it does not know: it accepts bits 0-2 and the 2-bit fields at bits 8-32, and refuses every field from bit 36 on (8.1's dynamic-code and CFG policies, Windows 10's) - the same for 64- and 32-bit processes. Up to Beta 1.3 VistaExt reduced the mask only when `UpdateProcThreadAttribute` failed, which on Windows 8 it never does, so a program told Windows 10 that asks for Windows 10's protections could not start any child. Now the Windows 8 build passes Windows a copy reduced to the measured fields (lenient case only: programs run without sandbox, as before). 8.1 accepts every Windows 8 field too (the 8.1 VMs start such children), but its own additions are then left out (not measured).

### Windows 8 x86 and 8.1: what was found when they were first tested (2026-12-11)

- **32-bit Windows 8 (updated) and 8.1**: their `ntdll` system-call stubs call their own `sysenter` (`mov eax,N / call $+8 / ret n / mov edx,esp / sysenter / ret`), a form `vxload`'s stub check did not know. Every hook on such a stub was left out ("unknown code, left alone"): the registry's version answers, the rewriting of a DLL's imports as soon as it is mapped, starting programs whose header asks for a newer Windows. On 8.1 x86 the suite failed 31 checks. Fixed in `redirect.c` (read from 8.1's `System32\ntdll.dll`); 64-bit 8.1 and 32-bit programs on 64-bit 8.1 have the known shapes.
- **Windows 8.1's API-set map is version 4** (checked in its `apisetschema.dll`, x86 and x64: 501 and 502 sets; layout in `os_win7_win8_apisetmap.c`). Up to 1.6 it was left alone, so Windows' own DLLs in a program told a newer Windows could not find the API sets 8.1 lacks. `vxload` now extends it as it does version 2 on 7 and 8.
- **8.1 does not start a program whose header asks for 6.3 or later unless it has a security cookie** in its load configuration: its process ends while starting, with `STATUS_INVALID_IMAGE_FORMAT` (0xC000007B), even with no VistaExt (mingw-w64 bug 968; seen in the 8.1 VMs). Programs made with Microsoft's compiler have one; programs made with other tools often not (VistaExt's own test programs had none). For a program whose header asks for a newer Windows and that has no cookie, VistaExt now gives the new process 6.2 in its own copy of the version (its PEB and its header in memory; the file stays as it is), and `vxpatch` writes 6.2 into such a program inside an installer. **Not done:** a 32-bit program starting a 64-bit one of that kind (no cookie, newer header) on 64-bit 8.1: a 32-bit process cannot change the 64-bit one's memory that way (`vx_fix_child` in `src/common/startproc.h` only reaches its own bitness), so that start should still fail. Not tested: the 8.1 x64 suite's check "32-bit: a 64-bit helper whose header asks for Windows 10 ... runs with VistaExt" passes, but its helper (`probe10.exe`) has a cookie since 1.7 (`tests/vm/loadcfg.c`), so it does not test this case. A 64-bit helper made with Microsoft's compiler (Discord's, Squirrel's) is not affected.
- **8.1's manifest cap**: Windows 8.1 tells a program without its manifest that it is 6.2.9200 (Microsoft Learn, GetVersionEx). A program set to this Windows' own version ("REAL") sees that, as without VistaExt.
- **8.1's own process protections** (dynamic code, CFG) are still not measured: the Windows 8 build passes Windows 8's fields only.

### Diagnostics

- **Where:** `%ProgramData%\VistaExt Diagnostics`, with a protected access list (SYSTEM and Administrators write, Users read). The service writes there as SYSTEM, so the folder must not be one users can write to: a planted hard link or junction would make the service write elsewhere. A folder of that name that exists already is taken over (owner Administrators, protected list); a junction of that name is removed; a log file there that is a link or has several names is not written to. If the folder cannot be secured (a user's own access list denies administrators), nothing is written there.
- **What:** the logs name programs and paths; the snapshot adds Windows' error log and crash dumps, which can contain what a program had in memory. Nothing is sent anywhere: the user copies the folder.
- **What is taken out** (`src/common/secrets.h`, `private.c`; everything VistaExt writes goes through it): the names of the users and of the PC, e-mail addresses, account names and numbers (Steam's, Windows' SIDs), passwords, tokens and sign-in codes. Logs of setups that VistaExt copies are cleaned after copying; what older versions wrote is cleaned once, when the service first starts. `vxctl private <folder>` cleans any other folder.
  - It recognizes such things by their form and their name ("token=", "C:\Users\..."). A secret without either stays, and so do file names a user chose. A user name that is a common word is only taken out of paths.
  - Crash dumps are memory and cannot be cleaned: they stay on the PC (not copied to a USB drive or folder).
- **Crash logs of programs VistaExt runs** are written by the crash window as that user, into the user's own `%LOCALAPPDATA%\VistaExt`; the snapshot (as administrator) copies every user's.
- **Copying to a USB drive or folder** (`src/vxtray/copydiag.c`; off by default, chosen per user after a warning; crash dumps are not copied): done by the tray icon as the signed-in user, so only while the icon runs, and only files that user can read. The drive is known by its volume's serial number; another drive gets nothing. Files are added or updated, never deleted, so the drive can fill up.
- **Automatic error reports** (`src/vxauto/reports.c`; on by default, the tray icon's menu turns them off):
  - A program says that it runs; only one registered for VistaExt is believed. The service opens it and waits for its end, so nothing polls.
  - **The program waits** for the service when it starts (at most 2 s, normally under a millisecond) and, when nothing caught an exception, for its dump (at most 30 s). An exception the program itself handles costs nothing.
  - The filter is put in front of kernel32's with ntdll's `RtlSetUnhandledExceptionFilter`, which Microsoft doesn't document. All six system DLL sets (Vista, 7, 8) have it and it is tested on each. A program that ends itself after a crash of its own handler's (Chromium's crashpad) never gets there: then there is a report, but no dump. A crash in one of VistaExt's own DLLs is the exception: its dump is asked for at once, before the program's handler can end it. (Beta 1.8 test 1 had dropped this, and the VM runs of 2026-12-19 found no dump on any of the eight VMs. It was put back for test 2, and the VM run of 2026-12-20 found the dump and its stack on all eight, x86 and x64, the 32-bit systems included, where Beta 1.7 had failed.)
  - A dump holds the program's stacks and what they point to: perhaps a document's text or a password. Reports can be read only by that user and administrators.
  - **Message boxes** are read by the tray icon, only those of programs that are followed, only captions, texts and buttons, never fields. The texts of Windows' newer "task dialogs" are asked for as a screen reader does (`oleacc.dll`). If the icon is hidden, they are missing in the report.
  - At most 3 reports an hour for the same program and code.
- **Event log watching** needs the Windows Event Log service; if it cannot subscribe, the service says so in its log and works on without it.

## 5. Backward-compatibility risks (things that worked before VistaExt)

1. **Programs that run by themselves are left alone (since 1.3).** Up to 1.2 the service set up a whole program folder as soon as *any* file in it lacked something - also a DLL loaded on demand (delay-loaded imports, which programs check first) or an optional part made for newer Windows - and gave it the recommended settings (Chromium: no sandbox, no GPU, told Windows 10). A program that ran fine without VistaExt could break. Now a program is set up only if it **cannot start on this Windows by itself** (`vxp_runs_natively`: its header, and every function it and the DLLs it loads at start from its own folder import, checked against Windows' own DLLs and API sets, not VistaExt's files). Programs next to it that run by themselves stay as they are. An update looks again at what earlier versions set up (`vxauto /review`) and puts back every program that runs by itself, except those the user chose (right-click, the VistaExt window, `vxpatch`). Each decision is written to `decisions.log` in the diagnostics folder. A program that starts by itself but loads a DLL needing VistaExt later (with `LoadLibrary`) is not detected: use "Open with VistaExt" for it.
2. **The version DLL is switched in every file of a program with a version setting.** `versvx` changes the file version of kernel32, kernelbase and ntdll only. It does nothing for other files, but it is still a different DLL in that program.
3. **System-wide new DLLs**: none since 1.3 (see the table above).
4. **After uninstalling**, programs made for newer Windows stop starting, as they need VistaExt. Files that 1.4 and earlier changed are put back, except those the program has updated since (the new version stays), and copies of a folder made after it was changed (nothing recorded them): they and their `.vxorig` files stay.
5. **Going back to 1.4** from a later version: 1.4 changes files again.

## 6. Security

- **The VistaExt service runs as LocalSystem.** It reads and parses executables from places users can write. In users' own folders, files are now read and written as that user. Program Files folders with weak permissions (some installers leave them writable by everyone) are still handled as SYSTEM. Hard-linked files are refused there. A link swapped in at exactly the right moment (a race) is not fully excluded.
- **The PE parser was not fuzzed.** A malformed executable that crashes or corrupts the parser does so inside a SYSTEM process. To remove that risk, do the parsing in a separate process with the user's rights.
- **Named shared memory:** the shared-memory fix gives sections random 128-bit names with an empty access list. Other processes can't open them, and a name already taken is never reused.

## 7. Last real-program run (VMs, with network)

Windows 7 SP1 x64 and Vista SP2 x64. Fresh installs plus Microsoft's C runtime update (KB3118401), and on Vista also KB971512 (Direct3D 11/DirectWrite). VistaExt was installed with `VistaExtSetup.exe /quiet`.

"Auto" means: the program was copied into Program Files and the test did nothing else. The automatic-mode service had to notice it, choose settings and patch it. "Plain" means `vxpatch` without settings, from a folder the service doesn't watch.

| Program | Windows 7 | Vista | Notes |
|---|---|---|---|
| **Brave** (Chromium) | auto: **runs**, new-tab page shown. Plain: stops at the Windows-version check. | auto: **runs**, new-tab page shown. Plain: same as 7. | Runs with `--no-sandbox --disable-gpu`; no sandbox means less security. Browsing, sign-in, video and extensions were not tested. |
| **Discord** (Electron) | see section 11: the full app, installed by its own setup | see section 11 | Earlier runs copied only the app folder. |
| **Firefox** | window opens, **no page loads** | window opens, **no page loads** | Its sandboxed child processes can't start (§8b). The earlier "runs" only checked the process. **Since 2026-12-05 pages load, with Firefox's sandbox off** (see "Windows 11 retest"). |
| **Epic Games Launcher** | installs from the msifix package; the service patches 99 files; the launcher doesn't stay running | installs; patched; crashes at start | Earlier diagnosis: no Direct3D 11 adapter in the VM (no GPU). Not re-diagnosed with the final build. |
| **Steam** | see section 11 | see section 11 | |
| **Setup / uninstall** | `/quiet` install, Programs and Features entry, service, `/uninstall /quiet` removes everything | same | The wizard was used later (§11). |

Firefox, Epic and Steam were last run on the build *before* the final two changes (process attributes, service disk priority). Brave and Discord were run on the final build. The basic suites were rerun on the final build (see the README for the totals).

## 8. In-memory mode (since 1.5 the only one) and the crash window

**What it fixes.**
- Program files are not changed (since 1.5 also not those whose header asks for Windows 10: `vxrun`).
- Signatures stay valid, and updaters and repairs put back files that need nothing.
- Undo is a registry change. Programs on read-only media can run (setups on a CD).

**Verified in the VMs (Vista and 7, x86 and x64):**
- A program and its DLLs, both those loaded at start and those loaded later with LoadLibrary, have their imports redirected with the files unchanged.
- A program of the same name elsewhere is left alone.
- API-set imports go to VistaExt's copy, and `/undo` removes everything.
- The crash window appears, shows the program's fatal message, and "Restart with this setting" restarts the program told Windows 10.

**Real programs in memory mode (Windows 7 x64 and Vista x64, final build):**
- Brave runs (7–8 processes, no crashes), and Discord's Electron shell runs.
- Firefox's window opens, but it loads no page (its child processes can't start; found by the video test, see §8b). **Since 2026-12-05 pages load, with Firefox's sandbox off** (see "Windows 11 retest").
- Steam's bootstrapper runs. Epic still stops for lack of a GPU, as it did in file mode.
- All of these were made to work by the VistaExt service alone, without rewriting the files' imports.
- Uninstalling first stops any waiting crash windows. Otherwise their open file kept the VistaExt folder from being removed, which the suite caught.

**Found by those runs:**
- **A wrong conclusion of mine, corrected:** Firefox's content processes crashed and its window stayed blank. I first blamed the verifier and made Gecko programs fall back to file mode. Testing both modes showed the real cause: my fix for Brave's child processes, which reported Windows 10-only process attributes as applied when they weren't. Firefox's sandbox relies on them, and its children stopped when they found them missing. That handling now applies only to processes running with `--no-sandbox` (what VistaExt gives Chromium/Electron programs). The fallback was removed. (Later found with the video test: Firefox then opens its window in both modes but still loads no page, see §8b.) **Other programs that sandbox their children without that switch get Windows 7's own behaviour, which means no Windows 10-only hardening.**
- **Anything else that writes `GlobalFlag` for the same program name switches VistaExt off.** That includes gflags, debugging tools and other compatibility tools. The test harness did exactly this (to get loader diagnostics) and silently turned memory mode off for every program it started.

**Its own risks, not verified:**
- **Application Verifier is switched on for the program, and it was expensive. Measured, then fixed.** `GlobalFlag 0x100` makes Windows load its own `verifier.dll` before `vxload.dll`. `VerifierFlags = 0x80000000` (the value VxKex uses) turns its *checks* off, but **not its hooks**: `verifier.dll` still routed about a hundred functions through itself (heap, critical sections, waits, TLS, files, registry). Measured with `tests/vm/vxbench.c` on Windows 7 x64:

  | | plain Windows | in-memory, before | in-memory, now |
  |---|---|---|---|
  | HeapAlloc + HeapFree | 22 ns | 777 ns | 23 ns |
  | critical section enter + leave | 3 ns | 18 ns | 3 ns |
  | process start + exit | 2.4 ms | 6.7 ms | 4.2 ms |

  Vista x64 and both 32-bit systems showed the same: heap operations 5–35× slower before, the same as plain Windows now. **The fix:** when `vxload.dll` starts, it finds the provider descriptor `verifier.dll` handed to Windows and empties its hook lists, before Windows applies them. It only does this when the descriptor is found exactly once and looks as expected, and only when `VerifierFlags` is VistaExt's own 0x80000000, so a real verifier session someone set up is left alone. If it can't recognise the structures, it changes nothing: the program then runs at the old, slow speed but still works. If `verifier.dll` added the page-heap flag on its own, that flag is removed too. `VX_KEEP_VERIFIER=1` turns the fix off for comparison. **Risk:** this depends on the layout of `verifier.dll`'s descriptor, which is undocumented. It was checked on Vista SP2 and 7 SP1 (x86 and x64). A Windows update to `verifier.dll` could make the check fail, which is safe, just slow again. Programs that look for a debugger or verifier (some games, DRM, anti-cheat) may still react to `verifier.dll` being loaded.
- **Image File Execution Options go by file name.** Registering `setup.exe` or `launcher.exe` switches on the verifier for *every* program of that name. vxload then does nothing in the others, but `verifier.dll` is still loaded into them. Another tool's IFEO values for the same name are kept and put back on undo.
- **Only processes of a registered program are covered.** A program's DLL loaded into another process (a shell extension in Explorer, a plug-in of another program) is not redirected there.
- **When the redirect happens:** the in-memory rewrite relies on Windows announcing each DLL before resolving its imports. That holds on the tested Vista SP2 and 7 SP1 builds. A later update to ntdll could change it.

**Crash window:**
- It appears only for windowed programs, and only for a program's main process. A process started by the same program (the helpers of any multi-process program: browser renderers, Electron helpers, Firefox content processes, ...) is skipped; this used to be decided by Chromium's and Firefox's own command-line switches and is now one generic rule. A program that restarts itself (the new instance is started by the old one) gets no crash window after that restart.
- The summary shows the program's own last words if it formatted them on the stack before stopping: any ANSI or UTF-16 text near the stack containing "fatal", "check failed", "assert", "panic", "unhandled", "abort" or "terminate" (Chromium, C/C++ asserts, Rust, .NET-style messages). Programs that write their reason only to a log file show just the error code and module.
- It turns off Windows Error Reporting's "has stopped working" box for those programs, so no crash report goes to Microsoft.
- It can't help when Windows refuses to start the program at all (a missing DLL or function), because the program never runs. Windows shows its own message then.
- The version picked there is saved per user (HKCU) and takes priority over the setting for all users, until somebody applies a setting in the VistaExt window: that one then counts for the signed-in users too. Uninstalling VistaExt can't remove the HKCU entries of users who are not signed in; they're harmless leftovers.
- `VX_WATCH_TEST_CHOICE` is a test hook: when set, the window answers itself without showing.

## 8b. Performance and stability pass (measured with `tests/vm/vxbench.c` and real 4K video)

**Rewritten, with the reason:**
- **`verifier.dll`'s hooks are switched off in in-memory mode** (see §8): heap calls had been up to 35× slower than plain Windows; now equal.
- **`WaitOnAddress` / `WakeByAddress*`.** Rust's standard library builds its locks, condition variables and thread parking on these, and Firefox has a lot of Rust. The old version had one condition variable per hash bucket, so every wake woke *all* waiters of the bucket, and `WakeByAddressSingle` woke more than one. Now each waiter sleeps on its own record: a wake wakes exactly the ones asked for, and a wake with nobody waiting takes no lock at all. Tested: one of two sleepers wakes on `WakeByAddressSingle`, the other on `WakeByAddressAll` (Wine and all four VMs). Measured against the old design in the same run (`vxbench`, 2 virtual CPUs):
  - ping-pong between two threads: faster on Vista x86 in every run (76–338 ns against 174–828 ns), mixed on Windows 7 x86;
  - a Rust-style mutex: the same within a few ns;
  - one address with 8 sleepers, each release waking one: the new design is often *slower* there, about 17 µs per release on Vista x86, against 1.5–156 µs for the old one, varying from run to run. That is the cost of waking exactly one thread per release, which is what Windows 8 does. The old design woke all eight, which happened to drain a queue faster in this test. Programs written for Windows 8 expect the one-thread behaviour.
- **`GetSystemTimePreciseAsFileTime`** used to return the normal clock, which moves in 15.6 ms steps. Where the performance counter is cheap, it now interpolates between ticks, giving about 11 µs resolution, and stays within a tick of the system clock. Where the counter is slow (HPET or ACPI timers, and the test VMs at about 6 µs per read), it keeps the old cheap behaviour, because programs call this in tight loops. It decides once per process.
- **`GetProcAddress`** asked the loader (which takes its lock) for every module beyond the 16th, and looked every name up in two DLLs. Now the module's name comes from its own export table (no lock), and only names VistaExt implements itself get a second lookup.
- **`vxload`** opened and mapped VistaExt's copy of an API set from disk for *every* DLL that imports it. Now each copy is mapped once per process and searched by binary search.
- **The crash recorder** ran `GetModuleHandleEx` and `GetModuleFileName` (the loader lock) on every first-chance exception, including those programs handle themselves on purpose (Java, .NET, WebAssembly). That could deadlock if the exception came while another thread held the loader lock. It now uses `VirtualQuery` and the mapped file name, no lock and little stack, one thread at a time.
- **`GetDpiForWindow` and friends** created and released a screen DC on every call (Chromium asks on every layout). The system DPI is now read once per process; it can't change during a logon on Vista/7.
- **Shared-memory names** (`CreateFileMapping` with a DACL) called the system's random generator, a device call, every time. Now it is called once per process, with a counter.

**Added after 1.9.2 test 3 (VMs only so far):**
- **`QueryPerformanceCounter` from the processor on Vista and 7** (`src/kernelvx/qpc.c`). These Windows ask a timer on the mainboard through the kernel; measured in the VMs 6.1 to 6.3 microseconds a call, now 17 to 19 ns. Modern programs read this counter all the time, because it costs that little on Windows 10. The processor's counter only carries the time on between two readings of Windows' own (about every 10 ms).
  - Within 2.3 microseconds of Windows' own counter in the VMs, never backwards there. Not measured on a real PC yet: a VM's timers are slower than most real ones, so the gain is smaller there.
  - Windows' own is kept where the processor has no counter of constant rate, on PCs with several sockets, and where the call is fast already. After sleep, or when the rates do not agree, it learns the rate again.
  - `VX_NO_FAST_COUNTER=1` in a program's environment switches it off.
- **Copying and filling memory in VistaExt's own code**: 16 bytes at a time instead of `rep movsb` (under Wine: 16 bytes 36 ns, now 1; 1 MB 258 microseconds, now 77). It is VistaExt's own copying, not that of programs.

**Bugs found by the new tests:**
- **`vxpatch /auto <folder>` saved garbage options** (`ARGS:::::...`) for Chromium/Electron folders. A pointer into a local variable outlived it. So in file mode Brave got no `--no-sandbox` and stopped with "GPU process isn't usable". Fixed, and `run.cmd` now checks the saved setting. The VistaExt service was not affected (separate code).
- The crash window used Chromium's and Firefox's own switches to skip helper processes. It now uses one generic rule (a process started by the same program is a helper), and its summary picks up common fatal messages of any runtime (ANSI or UTF-16). See the crash-window notes in §8.
- Every crash the window reports is now also written to `%LOCALAPPDATA%\VistaExt\crashes.log`.
- **VistaExt's API-set DLLs in System32 don't help where Microsoft's C runtime update put its own.** KB3118401 (which VistaExt needs) installs its own `api-ms-win-core-synch-l1-2-0.dll`, among others. It forwards `WaitOnAddress`, `WakeByAddress*` and the synchronization barrier to `kernel32`, which Vista/7 doesn't have. VistaExt never replaces a Windows file, so a program that imports these through that API-set name and hasn't been made compatible crashes at start (an access violation in the VMs). Every earlier suite run started from a VM *without* that update, so the tests never saw this. Programs handled by the VistaExt service or `vxpatch` are not affected: their import goes to VistaExt's copy in memory, or to `kernelvx` on disk, and the suite checks both. The suite now records whether Windows' own copy was there first and expects that behaviour. Rust programs (Rust ≥ 1.78 imports `WaitOnAddress` this way) need the VistaExt service or `vxpatch` on Vista/7.

**4K video (YouTube "Big Buck Bunny 60fps 4K", 180 s, browser-independent test page, 8 virtual CPUs, no GPU):**

| | Windows 7 x64 | Vista x64 |
|---|---|---|
| Brave, in-memory mode | 2160p, speed 1.00, 0 stalls, page 60 fps, CPU ~20% | 2160p, speed 1.00, 0 stalls, page 60 fps, CPU ~23% |
| Brave, file mode | 2160p, speed 1.00, 0 stalls, page 60 fps, CPU ~23% | 2160p, speed 1.00, 0 stalls, page 60 fps, CPU ~21% |
| Firefox (both modes) | **window opens, no page loads** | **window opens, no page loads** |

"Speed" is video seconds per wall-clock second. YouTube chose 2160p itself (the player is laid out at 3840×2160) after starting at 1080p, and never stepped down. No crashes. The page can't see dropped frames inside YouTube's player (it's another site); stalls, speed and the page's own frame rate are what any page can measure.

**Firefox does not work under VistaExt yet; this corrects my earlier "Firefox runs".** **Since 2026-12-05 pages load, with Firefox's sandbox off** (see "Windows 11 retest"). Its window opens, but it never loads a page. Firefox runs every page, and its GPU, network and utility work, in sandboxed child processes, and none of them start. Its own error output (now captured by the test) says why. Told it runs on Windows 10, Firefox asks for Windows 10-only protections for its children, and Windows rejects the child process: `ERROR_INVALID_PARAMETER` on Vista, `ERROR_NOT_SUPPORTED` on Windows 7. Earlier tests only checked that a `firefox.exe` process was running, which it is.
- With `VX_LENIENT_CHILDREN=1` (VistaExt leaves out the protections this Windows lacks, as it does for `--no-sandbox` programs), Windows 7 starts the children (3–8 processes), but they then end abnormally ("IPC close with reason=AbnormalShutdown"). Firefox's crash reporter doesn't work there, so no reason was recorded. On Vista the children still fail to start, at a later step of the same launch.
- On Windows 7, Firefox in file mode also crashed twice at the same place, `ole32.dll+0xa936`. That is Windows' COM code starting an outgoing call on a thread without a COM context. Firefox imports `CoIncrementMTAUsage` and `RoGetAgileReference` from VistaExt's `combase.dll`, so VistaExt's versions are suspects, but this isn't confirmed.
- Not tried yet: telling Firefox the real Windows version (it may then choose Windows 7-compatible protections, if its code still has them), and finding why the children end on Windows 7.

**Not covered:** real GPUs (the VMs have none, so decoding is in software); dropped-frame counts inside the player; 32-bit browsers; other video sites.

## 8c. Slow-PC pass (measured with `tests/vm/perf.cmd`)

The test PC: one processor, 1 GB of memory, a disk limited to 20 MB/s and 100 operations per second (`tests/vm/vm.sh perf <vm>`). Each figure is from the same VM image before and after; two rounds each, on all four builds. Run-to-run noise was about ±20% for anything involving the disk or starting programs.

| | before | after |
|---|---|---|
| Service, private memory | 10.3–12.3 MB | 3.5–4.6 MB |
| Service, threads | 13–17 | 5–8 |
| Service, wake-ups in 10 idle minutes | about 600 (once a second) | 0–14 |
| Tray icon, wake-ups in 10 idle minutes | about 200 (every 3 s) | 0 |
| Checking a 200 MB program (`vxpatch /check`) | 18–46 s, 220 MB in memory | 6–13 s, 14–17 MB |
| Looking at a 200 MB unsigned setup (`vxauto /prepare`) | 16–36 s | 3–17 s (one read of the file for Windows' catalog check) |
| `vxauto /scan` of Program Files | 130–260 ms | 6–71 ms |
| A program VistaExt runs, start to end | 4.0–5.5 ms (plain Windows: 2.2–3.1 ms) | unchanged |
| Install (`install.cmd`) | 38–76 s | unchanged (within noise) |

**What changed:**
- The service waits for something to happen (a file change, a sign-in, a setting) instead of looking every second; one thread watches up to 63 folders, with 64 KB buffers instead of 512 KB.
- The tray icon waits for VistaExt's settings to change instead of reading them every 3 seconds, and makes changes in a second thread (its window keeps answering).
- Program files are mapped, not read: only the parts looked at come from the disk.
- A program's own signature is read from its signature block (a few KB); Windows' `CryptQueryObject` on the file read all of it.
- The API-set DLLs carry only the imports they use (5 KB instead of 6 KB each); the setup is 14.3 MB instead of 16.0 MB.

**Kept, with the reason:**
- **The crash window is one small process per windowed program VistaExt runs** (0.7–1.4 MB private each). One shared watcher would save that, but it would be one more thing that must be running, and a program's watcher must outlive the program.
- **`CreateFileMapping` with an access list costs about 15 µs** instead of under 1 µs: VistaExt names such sections so that Vista/7 apply the list (see the comment in `kernelvx/memory.c`). There is no cheaper way on Vista/7.
- **The service starts with Windows, not delayed.** A delayed start was tried: it broke the switch and setup handling for the first two minutes after signing in, while the service's own start costs 10–70 ms.
- **A 200 MB unsigned setup is still read once** for the check against Windows' catalogs (Microsoft's own files can be signed only there).

**Conflicts found with the runtimes and updates of `deps.cmd` installed** (both older than this pass; found by its test runs):
- **.NET's optimizer got crash windows.** After .NET 4.8 is installed, Windows runs `mscorsvw.exe` (it compiles .NET code in the background). It got `kernelvx.dll` loaded through VistaExt's API-set DLLs in the system folder, and `kernelvx` started a crash watcher for it, as for any windowed program. Fixed: the watcher is started only for programs VistaExt runs (their own imports name VistaExt's DLLs, or `vxload` is in the process).
- **Windows Search's filter host keeps VistaExt's files in use** (see "New system DLLs" in §4): uninstalling then needs a restart, and says so.
- **A delayed service start broke the first minutes after signing in** (see above): reverted before release.

## 8d. AVX in software

Windows before 7 SP1 never lets a program use AVX, whatever the processor; a program that uses it without asking ended with 0xC000001D. In the programs VistaExt runs, these instructions (AVX, AVX2, FMA, F16C) are now done in software, one exception at a time (`src/kernelvx/avxemu.c`).

- **Slow:** 2 to 5 microseconds for each exception, then about 0.05 to 0.1 for each instruction (VMs). Since 1.9.2 test 4 the ordinary instructions between AVX ones are done too (`src/kernelvx/avxplain.h`), so that a loop costs one exception and not one each round: a loop over numbers (load, multiply and add, store) took 1.56 microseconds a round and now takes 0.26 (Vista x64), 2.07 and now 0.23 (32-bit programs there). With AVX in Windows it would be a few nanoseconds: a program that uses AVX all the time is still slow.
- The ordinary instructions are the common ones of whole numbers. At any other (SSE, `LOCK`, string instructions, segment registers), at one whose memory is not there, and at a jump out of the module, the processor goes on by itself.
- CPUID and `IsProcessorFeaturePresent` still say that there is no AVX. A program that finds out by trying an instruction will believe there is.
- **Never in protected programs:** an anti-cheat in the process or beside the program, or code that is encrypted or packed in its file. The Rockstar Games Launcher is one: on Vista it runs up to its first download and ends there.
- Passed on as before: AVX-512, and calculations of a program that asks for floating-point exceptions.
- Compared with one processor only (AMD Zen 3). Intel's `VRCPPS` and `VRSQRTPS` come from the processor in use, as with SSE.
- `VX_NO_AVXEMU=1` in the environment switches it off.

## 10. Tray icon, on/off switch, setup programs

**How safe it is for Windows itself.** Nothing of VistaExt's takes part in starting Windows:
- No Windows process loads its DLLs. The in-memory loader is registered only by program name, and never under a name Windows has a program of (checked in the Windows folder, System32, SysWOW64, wbem, oobe, sysprep, and Windows' programs in Program Files).
- The service is not one Windows depends on.
- In Safe Mode the loader does nothing.
- If VistaExt's files are missing or broken, only programs registered for it fail to start.

So a crash or a damaged install of VistaExt cannot keep Windows from starting. Two things can still harm Windows: what *programs* do because they are told another version (below), and VistaExt's files in System32 that unpatched programs can see (section 4).

**Setup programs that run by themselves are watched.** Many setups run on Vista/7 but unpack and start a helper that does not (Discord's setup runs on Vista with KB2533623; the `Update.exe` it unpacks into AppData and starts at once needs Windows 7's functions). Beta 1.3 left such a setup completely alone, so its helper started without VistaExt ("The procedure entry point TryAcquireSRWLockExclusive could not be located"). Now a recognised setup (or a new helper of one) that runs by itself is registered **only to watch** (`Memory` value data `watch`): `vxload` rewrites nothing in it, tells it no version and loads no `kernelvx`; it only hooks `NtCreateUserProcess` (every process start ends there, also those made by Windows' own DLLs) and asks the service about each program right before it starts. A helper that cannot run by itself is set up, one that can is watched the same way. A setup VistaExt never saw (run from a USB stick, or downloaded before VistaExt was installed) is not watched: right-click it, "Open with VistaExt". Since Beta 1.7 this works on 32-bit Windows 8 and 8.1 too (the hook was left out there before, see "Windows 8 x86 and 8.1" in §4); their suites pass the watched-setup checks.

**"Runs by itself" is judged from the program file at start (same family as the Discord error).** What the service can see before a program starts is its header, its import tables and the DLLs those load at start. Three ways a program can still need VistaExt later, and what VistaExt does about each:
- *It starts another program that needs VistaExt* (a setup's helper): setups are watched (above). Other programs' new `.exe` files in Program Files and AppData are seen by the folder watch when written; one started within a moment of being written can start before the service has looked at it.
- *Its main code is a DLL it loads by name* (`firefox.exe` → `xul.dll`, `brave.exe`/`chrome.exe` → `<version>\chrome.dll`, `msedge.exe` → `msedge.dll`): that DLL is judged too. Evidence it is the main code: its name is written in the program file (not in an import table), it is in the program's folder or one folder below, it is the largest such DLL and larger than the program file. Optional DLLs Chromium programs name (`dxcompiler.dll`, `vulkan-1.dll`, `d3dcompiler_47.dll`) are smaller and never count, so a native browser (Supermium) is not changed for them. 1.3's review may have put such programs back; the 1.3.1 review (rules 3) clears `AutoScanned`, so every program folder is looked at again once.
- *It calls a function Windows lacks only later* (a delay-loaded import it does not check, a DLL it loads on demand): cannot be seen beforehand. When it fails, Windows logs it (Application Error 0xC0000135/0xC0000139/0xC06D007E/0xC06D007F, or an "Application Popup" naming a DLL): the service writes it to `decisions.log` and the tray icon shows a tip to use "Open with VistaExt". It does not register the program on its own: the event does not say whether VistaExt has what is missing. On Vista the Application Error event has no full path, so the tip names the program only.
- Elevated helpers started with ShellExecute "runas" are created by Windows' AppInfo service, not by the setup, so a watched setup cannot ask about them first (a program that asks for elevation in its manifest is asked about: Windows tries CreateProcess first).

**1.2's setup registrations.** 1.2 told every recognised setup another version by default. The 1.3.1 review turns those that run by themselves into watch-only registrations while "Tell setup programs too" is off (1.3's review removed them instead).

**Setup programs told another version.** Off by default since 1.3 (a setup that runs by itself must not change because VistaExt is on). When turned on in the tray menu ("Windows version told to programs", then "Tell setup programs too"), a setup program you download is told the chosen version even if it would run without VistaExt (that is what makes Spotify's setup install on Windows 7). Such a setup may then install files made for that newer Windows. VistaExt limits this:
- **Excluded:** Microsoft's updates and runtimes (Visual C++, .NET, DirectX, WebView2: `microsoft_component` in `src/vxauto/signer.c`) and driver packages see the real version. (In Beta 1.7 and earlier every setup signed by Microsoft did; since the fixes after 1.7 Microsoft's application setups, such as VS Code's, are treated like anyone's.) The tray says so when you turn the rule on: "(except Microsoft's runtimes and updates, and driver packages)". A driver package is recognised by "driver" in its name or description, so one that doesn't say so is not recognised.
- **Boot drivers refused:** a program told another version may not create or reconfigure a driver Windows loads while starting. This applies only to calls through the program's own `CreateService`/`ChangeServiceConfig`. Not covered:
  - a helper such as `sc.exe` (it sees the real version, since it is Windows' own);
  - writing the service's registry keys directly;
  - `SetupAPI` from inside the setup's process.
- **Running it again:** a setup that was refused a boot driver gets the real version the next time.

With the rule off (the default), only setups that cannot run at all without VistaExt are changed.

**Recognising setups is a guess.** It goes by name (`setup`, `install`, `update`, `upgrade`, `bootstrap`), version information, or an installer engine in the manifest (NSIS, Inno Setup, InstallShield, Squirrel, WiX). A setup with none of these runs as it is and may refuse this Windows. A program that isn't a setup but has such a name (an "updater" tool) is told the version too.

**Where setups are noticed.** In Downloads and Desktop of each user, in their Temp folder, and in Internet Explorer's download cache, 2 s after the file was written:
- **Too quick:** a setup double-clicked within those 2 s fails the first time.
- **Other places:** setups on a USB stick, a network share, another drive or a DVD are not noticed. Copy them to Downloads first, or use the right-click entry "Open with VistaExt".
- **Helpers of setups:** handled before they start, when the setup starts them with `CreateProcess` or `ShellExecute` through its own imports. Not when Windows' own DLLs start them for it (for example through COM or a scheduled task).
- **Helpers of a told setup:** they are told the version too, if their file was written in the last hour (so it is part of the install). An older program the setup starts, such as a browser to show a web page, is not.

**One version everywhere, with gaps.** The registry values are answered in the in-memory mode only (the default). Not covered:
- enumerating the values (`RegEnumValue`);
- reading them in another process;
- `SystemInfo`-style tools.

WMI is answered for synchronous queries from the program, and for those Windows' own DLLs make for it in the in-memory mode. Not for asynchronous queries, or for objects passed to another thread's apartment. In file mode, `RtlGetNtVersionNumbers`, the registry and WMI agree only when the program's own imports were switched for another reason. `KUSER_SHARED_DATA` (read directly by a few anti-cheat and copy-protection systems) always shows the real version.

**The switch.**
- **Off is not instant for running programs:** they keep what they loaded until they are closed, but programs they start from then on start without VistaExt (a browser's new tab process, for example, fails). A changed program that is running is put back as soon as it is closed; until then it still needs VistaExt's DLLs, which are already moved aside, so if it is restarted before the service has put it back it fails like on Windows without VistaExt.
- **Something keeps a file open:** a system file that can't be moved (antivirus holding it) is moved at the next restart, and the tray icon says so.
- **Programs registered while off:** the list is kept, and they are switched on with the rest.

**Who may switch.** The service accepts changes (on/off, the version, the setup rule) from members of Administrators, also while UAC runs their programs without administrator rights, so the tray icon needs no UAC prompt for them. Any program running as an administrator can therefore switch VistaExt off or change the version without a prompt. A standard user gets a UAC prompt (the tray icon starts `vxauto.exe` with administrator rights).

**UAC prompts were not tested.** The test VMs log on as the built-in Administrator, which Windows never prompts. VistaExt's registration works the same whether a setup is started elevated or not (Windows reads it when the program starts), but the prompt itself was not seen in a test.

**In-memory redirection inside programs.** In programs VistaExt runs (and only there, in memory; files on disk are not changed), `vxload` changes two Windows functions:
- **`NtQueryValueKey` in ntdll:** the first 5 bytes of its code become a jump to VistaExt's function, which runs a copy of the original. Windows' DLLs keep their own pointers to ntdll's functions, so redirecting only import and export entries reached nothing (tested). The code is changed only if it is exactly one of the known Vista/7 system-call stubs (x64, x86, 32-bit on 64-bit); otherwise it is left alone and only the registry values stay real.
- **`CoCreateInstance(Ex)` and `CoSetProxyBlanket` in ole32:** through its export table and the import tables of DLLs already loaded.

Windows' verifier was meant to apply such hooks for VistaExt, but it applied none on Vista or 7. A program that checks its own ntdll code for changes (some anti-cheat and copy-protection systems) will see the jump; such folders are left alone by the VistaExt service.

## 11. Real setup programs (VMs with network, 64-bit, 2026-12-03)

VistaExt was installed with its own wizard, driven on the VM's keyboard. Then SpotifySetup.exe, DiscordSetup.exe and SteamSetup.exe were saved to Downloads and started the way a double-click does, the program was closed and started again from its shortcut, and uninstalled from Programs and Features. The VMs had Microsoft's updates from the list in the VistaExt window (on 7 also .NET 4.8; its TLS 1.2 settings were taken away again, as on a PC without them). Windows 8 was as it comes, without any update.

| Setup | Windows 7 SP1 x64 and Windows 8 x64 | Vista SP2 x64 |
|---|---|---|
| **Spotify** (64-bit only) | **Installs and runs**, also from its shortcut, up to the log-in page. Its setup would start by itself and refuse ("requires Windows 10 or later"); VistaExt finds that sentence in it and sets it up before its first start. | Its setup passes its "requires Windows 10" check, then "Automatic download failed (error code 57)": no TLS 1.2 in Vista's WinINet. |
| **Discord** (Squirrel, Electron) | **Installs and runs**, also from its shortcut, up to the log-in page; uninstalls. | Installs, makes its shortcuts and starts; then its updater cannot reach Discord's server (TLS, see section 3), so it stays at "Update failed". Uninstalls. |
| **Steam** (NSIS) | **Installs and runs**, also from its shortcut; uninstalls. | Installs, starts and uninstalls; its own update cannot be downloaded (TLS), and without it there is no Steam. |

Not tested: logging in, playing music or video, voice, games, real graphics drivers, these three on 32-bit Windows, and Windows 8.1.

**Electron programs** (30.5.1 with Chromium 124, 37.2.0 with Chromium 138; 64-bit), copied into Program Files and started, show their page on Vista, 7 and 8.

**Uninstalling while those setups were still open** left VistaExt's DLLs in System32: a running program had them loaded. Fixed after this run: the uninstaller now has Windows delete such files at the next restart and says so (Windows' own mechanism for files in use).

### After Beta 1.7: setups as a normal user starts them (2026-12-12, commit 7e4b52b, not released yet)

Live 64-bit VMs with Windows 10 chosen (the default). Each setup was saved to Downloads and started by double-click or with its silent switch; where VistaExt offered "Start it again", the test started it again.

| Setup | Vista SP2 x64 | 7 SP1 x64 | 8.1 x64 |
|---|---|---|---|
| Brave, online setup (`BraveBrowserSetup.exe`) | not tried | **installs and runs** (before the fix: `0x80040809`) | **installs and runs** |
| VS Code, user setup (Inno Setup, signed by Microsoft) | not tried | refuses, "Start it again", **installs** | refuses, "Start it again", **installs** |
| Discord | **installs and starts** (its `Update.exe` is now set up) | not tried | not tried |
| Obsidian 1.15.1 | refuses, "Start it again", its setup wizard opens; the test did not go through the wizard, so the installed program was not seen | not tried | not tried |
| GIMP 3.0.6 | **installs** with `/VERYSILENT /NORESTART /ALLUSERS` (without `/ALLUSERS` Inno Setup asks who to install for, and the silent install did not finish) | not tried | not tried |
| Chrome (`.msi`) | not tried | **installs**; its first-run page shows cards without text (not looked into) | not tried |
| Edge 157 (`.msi`, x64) | not tried | **was not installed** ("There is a problem with this Windows Installer package", `0x8007007F`, then `0x80070006`); **installs since the fixes of 2026-12-20** (`OOBEComplete`, token pseudo-handles; through msifix, in the Vista and 7 x64 VMs) | not tried |

Not tried after these fixes: NVIDIA's app setup (the fix that passes the told version to a freshly unpacked helper is checked only with the suite's test setup), Inno Setup 5's refusal text (recognised in the code; no real setup tried), 32-bit Windows, Windows 8.

### Night of 2026-12-04 (current setups, branch `overnight-2026-12-04`)

Live VMs, 64-bit, with network. "Offered" means that the setup or program refused this Windows or could not start, and VistaExt set it up and showed "Start it again". Every row is what was seen on the screen, up to the first page; nobody logged in. Most of these ran on builds from earlier that night; the last build ran the test suites, not all of these programs again.

| Program | Vista SP2 | 7 SP1 | 8 |
|---|---|---|---|
| Spotify | login page | login page | login page |
| Discord | login page | login page | installed, page not looked at |
| Steam | sign-in | sign-in | sign-in |
| Slack 4.53 | sign-in | sign-in | sign-in |
| Signal 8.36 | offered, installed, starts; **"Failed to connect to server"** | linking page | linking page |
| Obsidian 1.15.1 | not tested properly | start page | start page |
| VS Code (copied to C:\Apps) | offered, welcome page | offered, welcome page | **refused**; Windows 8's box names no path, so nothing is offered |
| Zoom 7.2 | not tested | **hangs at start, every time** (below) | start page, after one failed start |
| Telegram (portable) | not tested | start page | start page |
| GIMP 3.0.6 | **setup ends with code 1** | offered, installed; GIMP itself not started | setup needs KB2999226 |
| Battle.net | setup's language page | same | same |
| EA app | setup opens, **ends with INST-3-0** | setup opens | setup opens |
| Epic Games | not tested | installs; **launcher ends with code 3** | installs, updates itself, **crashes** |
| Chrome 158 (.msi) | **its updater stops itself** | **failed**; the two missing functions were added afterwards, not tried again | **failed**, cause not known |
| Firefox 161 | not tested | refers to Mozilla's requirements page | installs, **does not start** (2026-12-05 with Windows 11 chosen: installs on Vista too, and loads pages on all three) |
| LocalSend | not tested | **no window** | **no window** |
| Ubisoft Connect | not tested | not tested | **refuses this Windows** |
| OBS, Brave | refused from C:\Apps before "offered" existed; not tried again | same | same |

- **Zoom on Windows 7** checks the signature of each DLL from a loader notification. Windows 7's `bcrypt.dll` calls `GetProcAddress` under its own lock whenever an algorithm is opened, so two threads wait for each other. Only changing Windows' DLL in memory or switching off Zoom's check would avoid it; neither was done.
- **Epic Games on Windows 8**: its HTTPS requests failed because SChannel does not know `SCH_CREDENTIALS`. That is fixed, and the launcher still crashes at the same place. These VMs have no 3D graphics, which may be the reason; it was not proven.
- **"Start it again" has limits.** It needs error reports and the tray icon switched on. It recognises refusals by their English text or by an exit code; Inno Setup's own refusal ("requires Windows version 6.1 or later") was not among them in Beta 1.7; it is since the fixes after 1.7 (not tested with a real setup). On Windows 8 a program in a folder VistaExt does not watch is not noticed. What to do then: §0.

### Vista again, 2026-12-04 in the evening (branch `overnight-2026-12-04`, after the rebuild)

The same live VM (Vista SP2 x64) with the rebuilt VistaExt. These rows take the place of the Vista column above.

| Program | Seen on Vista SP2 x64 |
|---|---|
| Chrome 158 | installs and runs, opens a web page (up to Beta 1.9 without its sandbox; see "The sandbox of Chromium programs") |
| Telegram | its setup installs it; start page |
| LocalSend | its window; Windows Firewall asks as usual |
| GIMP 3.0.6 | installs and runs **on a processor without AVX** (the VM set to an older processor model). On a processor with AVX2 it **crashes at start**: its library babl looks whether the processor has AVX2, not whether Windows supports it, and no Windows before 7 SP1 does. VistaExt could not help there then; `src/kernelvx/avxemu.c` now does such instructions in software (GIMP not tried again yet). No log of this run was kept, and the silent installs of the next day did not install GIMP on Vista, 7 or 8 ("Windows 11 chosen: automatic installs" below). |
| EA app | installs and starts; its window was **not seen**: it draws with OpenGL 2.0 only, which the VM's graphics do not have (its own message says so). To be tried on a real PC. |
| Signal 8.36 | the cause of "Failed to connect to server" was fixed (a flag of `WSASocket`) |

Not tried again on Vista: Obsidian, Zoom, Epic Games, OBS, Brave, Firefox, Ubisoft Connect, Battle.net beyond its language page.

On Vista and 7 VistaExt adds one privilege, "create symbolic links", to the list of Windows Installer's own service while it is switched on (the EA app's package makes links; Windows 8's list has it). It is taken away again when VistaExt is switched off or removed.

### "Windows 11 breaks most apps", and the Properties tab (2026-12-05)

**What broke:** with Windows 11 chosen in the tray menu, Chromium and Electron programs stopped at once on Vista and 7 (VS Code after 0.2 s, no crash window: Chromium's own checks). Told Windows 10 they ran. Telegram (Qt 6), LocalSend (Flutter), Firefox and GIMP ran the same with 10 and 11 on Vista, 7 and 8; GIMP's crash on Vista (`gimp-3.exe+0xa8283`) is the same with 10. Chromium told Windows 11 takes three of Windows 8's ways of drawing, one after the other (found under the debugger, with a temporary log in `uservx`):

| Step | What Chromium asks for | On Vista | Now |
|---|---|---|---|
| its main window | `WS_EX_NOREDIRECTIONBITMAP` (0x00200000) | `CreateWindowEx` fails, error 87 | `uservx` leaves the style out (Vista and 7) |
| the GPU process's window inside it | a **layered child** window (`WS_EX_LAYERED` with `WS_CHILD`; Microsoft Learn, "Extended Window Styles": before Windows 8 only top-level windows) | fails, error 87 | `uservx` leaves `WS_EX_LAYERED` out on child windows |
| drawing | DXGI 1.2's factory (`IDXGIFactory2`) | Vista has none (7 only with its Platform Update); Chromium stops at its check | **programs with the Chromium setting are told Windows 10 when the global choice is 11** (Vista and 7; `vx_effective_layer`). A version set for the program itself is kept. |

VS Code then runs on Vista and 7 with Windows 11 chosen (pictures `w11-vista-vscode-fixed.png`, `w11-win7-vscode-fixed.png`). Not done: Windows 8's DXGI 1.2 on Vista (too large for what it gains). Programs other than Chromium's that draw the Windows 11 way are not known yet.

**Properties → VistaExt (new):** a tab beside Windows' Compatibility tab, for programs and their shortcuts (`src/vxprop`, a property sheet handler: Microsoft Learn, "How to Register and Implement a Property Sheet Handler for a File Type"). Windows' own Compatibility tab has no documented way to add to it. The tab shows whether VistaExt runs the program, the version it is told and the other settings; OK/Apply runs `vxcenter /job` as administrator (Windows asks), as VistaExt's window does. It loads nothing of VistaExt into Explorer. Tested on 8 (change the version, untick, tick again) and Vista (programs, shortcuts). **A test artefact, not a fault:** Explorer processes started by the test helper `pcdesk run` never load the tab; Explorer started at sign-in or from `cmd` does (checked with a logging copy of the DLL). 64-bit Windows registers the 64-bit tab only, so 32-bit programs' Open dialogs do not show it.

**Dropping a program into VistaExt's window:** the tray icon the installer starts runs as administrator, and so did the window it opened; Windows does not pass a drop from Explorer (which runs without) to it. The window now lets the three messages of a drop in (`ChangeWindowMessageFilterEx`, on Vista `ChangeWindowMessageFilter`; Microsoft Learn). Not tested with UAC on: the test VMs sign in as the built-in Administrator, where nothing is blocked.

### Windows 11 retest (2026-12-05, branch `overnight-2026-12-04`)

Asked for: Windows 11 chosen for the whole PC, then programs installed and started on Vista, 7 and 8 (Brave and Firefox had broken). Found and fixed:

| What | Seen | Now |
|---|---|---|
| **Firefox's pages** | its tab, GPU and media processes are sandboxed with protections Vista, 7 and 8 lack, and never started (above) | **Up to Beta 1.9** (since then its sandbox stays on: "Firefox's sandbox" below): `kernelvx` set Firefox's own switches `MOZ_DISABLE_CONTENT_SANDBOX`, `MOZ_DISABLE_GPU_SANDBOX` and those of its RDD, utility, GMP and VR processes (read by release builds too, `SandboxSettings.cpp`) for a program with `xul.dll` beside it, unless they are set already. Pages load on Vista, 7 and 8; Firefox shows a bar about it. **A security trade-off**: Firefox's pages then run with the user's rights, as in a browser without a sandbox. The crash of Windows 7 at `ole32.dll+0xa936` was not seen again, but that is not proof it is gone. |
| **Firefox's setup on Vista** | refuses with an empty message box and opens Mozilla's page through Internet Explorer (DDE), so no address was seen | a watched setup whose message box has no words and that then opens only a browser counts as a refusal; "Start it again" installs it |
| **Brave's first start** | crashed in its GPU process: the early look at a new program skipped the Chromium setting of its folder | the early look saves it as the full look does; Brave's own setup installs it and it runs on all three |
| **Chromium's registry watch** | `RegNotifyChangeKeyValue` with `REG_NOTIFY_THREAD_AGNOSTIC` (Windows 8 and later, Microsoft Learn) fails on Vista and 7; EA's app logged its DNS watch failing | `advapivx` makes the call on a thread of its own that lasts, which is what the flag asks for. Wine test added. |
| **Error reports that were none** | Chromium setups ending with codes that mean success (e.g. 73) were reported; so were programs ending `0xC0000142` while Windows signed out or shut down; a report could include another program's log of the same name | the success codes count as success; sign-out and shutdown ends are ignored; logs are matched by full path |

Also found by reading VistaExt's windows again (the UI audit): in VistaExt's window, Apply with a path typed into the box saved the previous program's settings for it; unticking a setting a program's folder also has changed nothing (now saved as `DEFAULT`, "nothing of its own"); the Properties tab said nothing when the administrator question was declined; the setup wizard could not be closed when the restore point failed and the user chose not to install; the tray could start a second change while one ran.

**A program started the moment it arrives** (a browser's "Open" when the download is done, a double-click right after copying) ran before VistaExt had looked at it: the service looks at a new file in Downloads or on the Desktop once nobody has written to it for 2 s. Reproduced on Vista: exit `0xC0000139` (entry point not found), set up only after that failure. **Fixed:** from the first sight of the file, its name gets the Image File Execution Options entry "Debugger" that has `vxrun` start it, which VistaExt already uses for programs whose header asks for a newer Windows. A start then goes to `vxrun`, which has the service look at the program first and starts it after. The service takes that request from VistaExt's own `vxrun` only for paths on its list of arriving files (`HKLM\SOFTWARE\VistaExt\Arriving`), so nobody can make it look at anything it would not look at 2 s later anyway. The look ends the arrival, as do switching VistaExt off, removing it, and the service's start and stop. Tested on Vista, 7 and 8: a program that needs VistaExt, Steam's setup (watched), a program that runs by itself, and as a standard user. **Limit:** `vxrun` comes in a windowed and a console form, chosen from the header. A console program started within milliseconds of the start of its copy (a script that copies and runs it at once) can get the windowed form: it then runs with VistaExt, but output redirected to a file is lost.

### Firefox's sandbox (2026-12-22)

VistaExt no longer switches off the sandbox of Firefox and other Gecko programs (Thunderbird); up to Beta 1.9 it did on Vista and 7. On 8 and 8.1 the switches had been missing since Beta 1.8 test 1, so its pages did not load there. What stopped the sandboxed processes:

- **Firefox believed it had Windows 10's "win32k lockdown"** (all four Windows). It asks "Windows 10, build 16299 or later?", was told 22H2, and gave its tabs a user interface that never starts. On Windows 8 the same step puts Firefox's code where VistaExt's loader has to be. Such questions about a build of Windows 10 are now answered to Gecko programs as the first Windows 10 (build 10240), which Firefox still supports; it then leaves these things out by itself. Firefox still sees and shows the chosen version. Its look and a few functions are those of the first Windows 10, also with Windows 11 chosen.
- **Vista's `ntdll` has no `NtOpenKeyEx`**, and Firefox ends itself when it cannot find it there. In a program VistaExt runs, `ntdll`'s list of functions now has the name.
- **Vista takes at most three attributes for a new process**; the sandbox asks for four.

What these Windows have of the sandbox is on: the restricted token, the low integrity level, the job, the separate desktop. Windows 10's extra protections are not there, as in Firefox 115 on Windows 7 and Firefox 52 on Vista.

**Tested:** the answers and the table under Wine for all six builds; Firefox 160 itself draws a page there with each build's DLLs and its sandbox on, and did not before. `ntdll`'s table with Vista SP2's real file. **On real Windows:** see the table in the next section. 32-bit Firefox on 64-bit Vista or 7 should still fail: the sandbox does not know these Windows' 32-bit system calls. Mozilla offers the 64-bit one there.

### The sandbox of Chromium programs (2026-12-23)

Up to Beta 1.9 VistaExt started Chrome, Edge, Brave, Electron and CEF programs with `--no-sandbox=1`. It no longer does. Settings saved by older versions are read without it; a `--no-sandbox` that the user wrote stays.

**Tested in the VMs only**, with a page that uses scripts, workers, pictures, fonts, video, WebGL and a frame of another site, and with the page process seen in the sandbox:

| Program | Where | Result |
|---|---|---|
| Edge 157, Electron 37 (32-bit) | all four 32-bit Windows | everything |
| Chrome 158, Edge 157, Brave, Electron 37 (64- and 32-bit) | Vista, 7, 8, 8.1 x64 | everything |
| WebView2 157 (x64), a small test program | Vista, 7, 8.1 x64; started by an administrator and by a normal user | everything |
| Firefox 160 (x64) | Vista, 7, 8, 8.1 x64 | everything but sound (the VMs have no sound card); the same on 8 with its sandbox off. On Vista one to three more checks got no answer in time, other ones in each run, as often with its sandbox off (seven runs compared): not the sandbox; the cause is open |
| Discord, installed by its own setup | Vista, 7, 8.1 x64 | up to its sign-in window, and again after a restart |

**Discord switches the sandbox off for its own window** (`sandbox: false` in its code, on every Windows); its graphics and sound processes are in theirs. VistaExt does not change that. Not tested: 32-bit Firefox, 32-bit WebView2 programs, a real graphics card, any real PC.

What stopped the sandboxed processes, each cured for every program and not for one:

- **8.1: "only DLLs signed by Microsoft".** Chromium asks for this from a page process's start, which keeps `vxload.dll` out: the process ended with 0xC0000142. A child that VistaExt runs is started without it. **This protection is lost on 8.1**: a running process cannot turn it on there (error 87). It keeps foreign DLLs out of a process that is already taken over; 8.0 and older never had it. Children that VistaExt does not run get it as asked.
- **Vista: no letters in pages.** Its DirectWrite asks for the font cache service and fails when the sandbox forbids even that. In a sandboxed process it is now told "access denied" one step later, where it goes on without the service.
- **64-bit 7, 32-bit programs:** a missing API set was reported as "access denied" once the sandbox was closed.
- **Edge: no page process at all** (all eight Windows). Edge also wants an AppContainer for them (`RendererAppContainer`, off in Chromium), which Chromium can make on Windows 10 1809 and later only. VistaExt adds `--disable-features=RendererAppContainer`; Edge's pages are then closed in as Chrome's.

- **Vista: sometimes a page that never came** (12 of 36 starts, 32-bit). VistaExt's own watching thread was the first to run in the closed sandbox, and the program's start then waited for ever. There is no such thread in a sandboxed process any more; what it did is done before the program starts.
- **32-bit Chromium on 64-bit Vista and 7 ended itself:** Windows gives a background thread's priority with the wrong sign there.
- **Edge on Vista x64 ended after some seconds:** it asks `user32` for a private function of Windows 10 by its number, 2665, which on Vista is `SetRectEmpty`. A program told Windows 10 no longer gets a named function for such a number.
- **Vista and 7: Steam did not open, Spotify ended itself** (found on a real Vista PC with a local build of 1.9.1, never in a release). Their Chromium (CEF) asks for random numbers, `bcryptprimitives.dll`, only after the sandbox is closed; Windows 10 has it in every process, here it could not be loaded any more. It is now loaded, and the random device opened, before. Steam's helpers on Vista x64 (VM): 2,037 ended themselves before, none now; both programs show their sign-in window. Signed in: not tested.
- **Not solved: on that same PC some of Brave's helpers ended at once with 0xC0000005** while others of the same kind went on. Not seen in a Vista VM (50 starts with eight pages each). The error report now gives the place in a sandboxed process too.
- **Sound on Vista at a rate of the program's own:** Vista's WASAPI refuses the conversion newer Windows does (`AUTOCONVERTPCM`), so SDL 2 and 3 programs could be silent. VistaExt converts playback now (Vista x64, also a 32-bit program; VM with a USB sound card). Recording with that flag still fails as before.
- **Disk use while nothing happens:** measured in VMs, the service and the tray icon read and wrote nothing in 3 idle minutes (Vista x64). While a program makes about 65 files a second in `AppData\Local`, the service looks up names (about 5 a file) but reads and writes next to nothing.
- **Microsoft's WebView2 setup on Vista and 7** ended with 0x8007007F, and with it setups that bring it along (the new Epic Games Launcher setup, on a real Vista PC): VistaExt left it alone as a part of Windows, so the updater it unpacks was not looked at. It now installs the current runtime (159), which passes the same page test (Vista and 7 x64, VMs). Epic's own setup has not been run with this yet.
- **WebView2 on Vista and 7:** its switches (no graphics card) did not reach it, so the runtime ended itself; they are now a setting of its folder, as for every Chromium. Started by an administrator, it starts its browser through Windows' Secondary Logon service, whose job no child can leave on Vista and 7, so no sandboxed process started. `CreateProcessWithTokenW` now starts a program for the same user itself, never with more rights than the token has (measured with `tests/vm/seclogon`). A program started so gets the starting program's environment, not one made from the user's profile.

**What is on:** the restricted token, the lowest ("untrusted") integrity level, the job, the separate desktop: read from the running page processes (`tests/vm/sbxlist.c`). **What is not there** compared with Windows 10: win32k lockdown on Vista and 7 (8 and 8.1 have it), the AppContainer, the signature rule, child-process policy and the other protections that came with Windows 10. Chromium also leaves out closing a few leftover handles, because `verifier.dll` is loaded (`HandleCloserAgent::CloseHandles`); VistaExt comes in through it. Chrome 109, the last for Windows 7, had no win32k lockdown on 7 either.

**Memory looks larger than it is.** On Vista, 7 and 8 each process shows 200 to 450 MB of "private" memory (8.1: 17 to 100 MB): those Windows charge the tables of address space that is only reserved.

### Windows 11 chosen: automatic installs (2026-12-05, not repeated since)

After the fixes above, a script installed each program on the live 64-bit VMs with Windows 11 chosen for the whole PC: the setup saved to Downloads and started with its silent switch (`.msi` packages through `msifix /install`, as a double-click does; the first round started them with `msiexec /i`), then the program started and, after up to 90 seconds, counted in the task list. Nobody watched or clicked. These are the build of 2026-12-05; Beta 1.6 and 1.7 were not run against these setups.

| Program | Vista SP2 x64 | 7 SP1 x64 | 8 x64 |
|---|---|---|---|
| Brave (its setup) | runs | runs | runs |
| Chrome 158 (`.msi`) | **not installed** (twice) | **not installed** | runs |
| Edge 157 (`.msi`, x64) | **not installed** (twice) | **not installed** (twice; an error report for `setup.exe`) | runs |
| Firefox 161 | runs | runs | installed; **not running** after the minute, an error report for `firefox.exe` |
| Steam | runs | runs | runs |
| Slack | runs | runs (error reports for `slack.exe` first) | installed; **not running**, error reports for `slack.exe` |
| Obsidian | refused (see the note below) | runs | installed; **not running**, an error report for `Obsidian.exe` |
| Zoom | installed; **not running**, an error report for `Zoom.exe` | runs | installed; **not running** |
| Epic Games (`.msi`) | **not installed** | **not installed** | **not installed** |
| Ubisoft Connect | runs | runs (an error report for `UplayService.exe`) | runs (the same report) |
| GIMP 3.0.6 | **not installed** | **not installed** (an error report for its setup's `.tmp`) | **not installed** (an error report for its setup) |
| SuperTuxKart 1.5 | runs | **not installed**, no error report | runs |
| Telegram (copied folder) | runs | runs | runs |
| LocalSend (copied folder) | **not running** (an error report) | **not running** | **not running** |
| VS Code (copied folder) | runs | runs | **not running** |
| OBS (copied folder) | **not running** | **not running** | **not running** |

How to read it:
- Signal, Obsidian on Vista and GIMP refuse first and need "Start it again", which the script cannot click, so "refused" or "not installed" is expected there and says nothing about a second start. Discord and Spotify are left out: the script could not check where they install (it saw error reports for `Discord.exe` and `Spotify.exe` on 7 and 8, and for Discord's `Update.exe` on Vista).
- The first Windows 8 round stopped answering after Edge; its rows were run again and these are the second round's.
- **The error reports were not read**: they stayed on the VMs. So the causes of the bold rows are **not known**. Where a program is "not running" it may also have ended by itself in a normal way (a program that hands over to another process); this was not checked.
- The pictures the script took are of no use: other windows covered the setups.
- With Windows 10 chosen, Chrome's `.msi` installed and ran on Vista (above, the evening of 2026-12-04). Edge's `.msi` was not tried with Windows 10 on Vista or 7, nor its 32-bit package anywhere.

**What a user can do:** keep the default, Windows 10, unless a program asks for 11. If a program fails with Windows 11 chosen, set it to Windows 10 in its Properties, tab VistaExt.

### Windows 8 again, the night of 2026-12-04 (branch `overnight-2026-12-04`)

The live Windows 8 x64 VM with the rebuilt VistaExt. These rows take the place of the Windows 8 column above where they differ.

| Program | Seen on Windows 8 x64 |
|---|---|
| Chrome 158 (.msi) | installs and runs (three causes fixed: the header of 10.0 was no longer lowered, the rewritten updater got no told version, and its `updater.exe` could not be started) |
| LocalSend | needs two Microsoft updates this VM lacked, and VistaExt now names both: the Universal C Runtime (KB2999226: "could not start") and the shader compiler `d3dcompiler_47.dll` (KB4019990: its window stayed **black**, because its renderer could not compile its shaders). With both: its window, drawn. |
| Firefox 161 | its setup refuses Windows 8 with an **empty** message box and opens Mozilla's requirements page. VistaExt now takes that page as a refusal, offers "Start it again", and the setup installs. Firefox's window opens; **pages do not load** (below). **Since 2026-12-05 pages load, with Firefox's sandbox off** (see "Windows 11 retest"). |

- **A setup that refuses this Windows without words.** Firefox's message box is empty, so the words VistaExt looks for are not there. A watched setup that opens a web page with "requirements" in its address and then ends with an error now counts as a refusal, in any language. Opening a web page no longer counts as "it went on after its message".
- **Self-extracting setups.** Firefox's `FirefoxSetup.exe` is a 7-Zip archive that unpacks `setup.exe` into `Temp\7zS<number>\` and starts it. That one refused, but setting up the unpacked copy is useless (a new folder every time), and a told setup passed the version only to a copy of the same name. A setup started straight from such a folder is now taken for the second half of the archive that unpacked it, as WiX's and Inno Setup's copies already were.
- **Firefox's own check on Windows 8.** Told Windows 10, Firefox asks which protections Windows has, in Windows 10's form of two numbers. Windows 8 refuses that form, and Firefox stopped itself at once (`process_mitigations.cc`). VistaExt now gives Windows 8's own answer and "none" for the second number, so Firefox starts and opens its window.
- **Firefox's pages (solved since: "Firefox's sandbox" above; this is how it was).** Its tabs, GPU and media work run in sandboxed processes, and on Windows 8 none of them start. Told Windows 10, its sandbox asks for process attributes and protections that only 8.1 and 10 have (its log: code 17, error 50). As an experiment only, I left them out and reported them as set. The processes then started, but crashed at once: Firefox's parent patches the child's `ntdll` before the child runs, and VistaExt's loader in the child then finds unknown code where it must hook on Windows 8 (`NtMapViewOfSection`). The experiment was taken out again. Making it work would mean weakening Firefox's sandbox and teaching two code patchers to share one function. Not done: Firefox loads no pages on Windows 8, as before on Vista and 7. **Since 2026-12-05 pages load, with Firefox's sandbox off** (see "Windows 11 retest"). **2026-12-22:** VistaExt's loader now puts its own jump in front of the sandbox's (`redirect.c`), for Chromium's and Firefox's forms of it; the sandbox still sees every DLL. Tested under Wine only (`tests/sandbox`), not yet on Windows 8 or 8.1.
- With LocalSend running, the VM's SSH answered very slowly; closing LocalSend fixed that at once. Possibly its search for other devices floods the VM's simple virtual network. Not checked.

### A real Windows 7 x64 PC with Beta 1.6 (2026-12-11)

A fresh Windows 7 SP1 install on real hardware, set up by its user with VistaExt 1.6. What its own diagnostics folder recorded, read afterwards from the disk:

| Program | What happened | Done about it |
|---|---|---|
| Claude Code (`claude.exe`, a Bun program) | could not start: it imports `RtlWaitOnAddress`, `RtlWakeAddressAll` and `RtlWakeAddressSingle` (Windows 8) from `ntdll` itself, and `ntvx.dll` lacked them | `ntvx.dll` has them since 1.7 (Vista and 7); they go to `kernelvx`'s `WaitOnAddress`, so a waiter through one form is woken through the other (Wine test) |
| Steam's web helper, GeForce Experience | some 80 "failures" with code `0xC000026B` within one second, and one "crash" of the web helper ("GPU process isn't usable") | `0xC000026B` means "the window station is shutting down": they were stopped by the user signing out. Such an end, and an error of a program in the same session within 5 s of one, is no longer reported |
| Claude's desktop app setup | refuses: "MSIX signature is not valid (`0x800B0003`)". It installs an MSIX package, which only Windows 10 can check and install | **fixed in 1.9.2 test 4**: Claude's setup installs it with VistaExt on 64-bit Vista to 8.1 (VMs) |
| Brave's setup | its updater (Google's Omaha) ends with `0x80040809`, `GOOPDATE_E_NO_UPDATE_RESPONSE` ([Omaha's `error.h`](https://github.com/google/omaha/blob/main/omaha/base/error.h)): the server offered nothing to install. Probably because it was told Windows 7 (Chromium dropped 7), but this is not measured. VistaExt only watches the updater (a setup that runs by itself), and the version told to the setup is not passed on to it | **fixed after 1.7** (7e4b52b): Omaha's online setups (tag `Gact2.0Omaha`) are told the chosen version; Brave's online setup installs and runs on 7 and 8.1 in the VMs (§11, "After Beta 1.7") |
| NVIDIA app setup | ends with `0xE4000001` after its own check (its log: the Windows version check of its unpacked `setup.exe`) | after 1.7, a told setup passes the version on to a helper it just unpacked; **not tested with NVIDIA's setup** |
| Discord, 7-Zip, Steam's setup | ran | |

### What 60 programs import that VistaExt still lacks (2026-12-11)

Import tables of 60 current programs (`tools/gapscan.py`), checked against
the system DLLs of Vista, 7, 8 and 8.1 and against what VistaExt supplies;
Windows 10 and 11 (LTSC 2021, 2024) say where a missing function lives.
Added from it: Windows 10's API-set query and feature staging (kernelvx,
ntvx), Qt 6's `UiaRaiseNotificationEvent` (uiavx) and ICU converter imports
(`icuuc`, without converters), and every function programs import through an
API set that this Windows or VistaExt has elsewhere
(`third_party/apiset-imports.txt`, read by `gen.py apisets`).

Not added, because each needs a Windows 10 component, not a few functions:

| Program files | What they import | Why not |
|---|---|---|
| Windows App SDK DLLs shipped with Firefox and Thunderbird (`Microsoft.UI.*`, `CoreMessagingXP.dll`, `Microsoft.WindowsAppRuntime.dll`) | WinRT error propagation, package identity, pointer input, `ResolveDelayLoadedAPI`, DPI contexts | The Windows App SDK needs Windows 10 1809. The browsers load these only for Windows 11 features |
| `D3D12Core.dll` (Epic, Unity games) | Direct3D 12's kernel side | Its imports are all there; still nothing to run it on without `d3d12.dll` (VistaExt's says "unsupported") |
| VS Code Copilot's `runtime.node` | `PssCaptureSnapshot` and friends, `DeriveCapabilitySidsFromName` | Process snapshots (8.1) and app capabilities (10): the Copilot module fails to load, the editor runs |
| DuckStation's program | `VirtualAlloc2`, `MapViewOfFile3`, `UnmapViewOfFile2` | Memory placeholders (10 1803) need kernel support |
| Chromium's media code (`chrome.dll`, `msedge.dll`) | `MFCreateDXGIDeviceManager` and others (Vista, 7) | Delay-loaded, so only a call fails, not the start; whether Chromium avoids that call on 7 is *not checked* |

GDI+ functions show up as missing on Vista and 7 in the scan only because
those keep `gdiplus.dll` in WinSxS, not System32: not a gap.

### Qt 6 programs built on msvcrt.dll: fixed in code, not yet tested

Qt 6.8 and later list fonts with DirectWrite calls that only Windows 10 has.
Without them every letter is drawn as a box. For a Qt 6 program, VistaExt sets
`QT_QPA_PLATFORM=windows:fontengine=gdi` so that Qt lists fonts with GDI
instead (`src/kernelvx/main.c`). The VM pictures show Prism Launcher's text
readable on 7 and 8.1.

Programs built with Microsoft's compiler, or with MinGW on the Universal CRT,
read the variable after VistaExt sets it. A Qt built on the old `msvcrt.dll`
(MSYS2's mingw64 packages, MXE) does not. msvcrt copies the environment when
it starts, before VistaExt's kernelvx does. Qt's `qgetenv` reads that copy.
Such a program still shows boxes, unless the user starts it with
`-platform windows:fontengine=gdi`. No such program was tested.

**2026-12-19:** `vxload` now sets the variable itself, in `set_up()`
(`qt6_font_env`), before any DLL of the program has started, so msvcrt's copy
has it too. kernelvx's step stays as a fallback; both leave alone a value
that names a font engine already. Built, but **not yet run on real Windows**:
vxload only runs there (Wine has no Application Verifier).

### TLS for programs told Windows 10, on 7 and 8

Such programs may describe the TLS they want with `SCH_CREDENTIALS` (Windows 10 1809). SChannel of 7 and 8 answers `SEC_E_UNKNOWN_CREDENTIALS`, and none of their connections work. `secvx.dll` there rewrites it as `SCHANNEL_CRED`, leaves out the ALPN offer (Windows 8.1 and later have it) and answers "none agreed on" when asked. The encryption stays Windows' own. What the new structure can say and the old cannot is lost: which cipher suites to switch off. A program that asks for TLS 1.3 only is refused, as before. `VX_NO_TLS=1` turns it off.

### Functions added on 2026-12-19, and what they do here

Chosen from what Windows 10's kernel32, ntdll, user32 and others export that
Vista lacks (`out/apps/sys`), not only from the scanned programs. Each is
checked by `tests/vxtest.c` (`test_newer_apis`) under Wine, all builds; **none
was run in a VM yet.**

| Functions | Behaviour on Vista/7/8 |
|---|---|
| `SystemTimeToTzSpecificLocalTimeEx`, `TzSpecificLocalTimeToSystemTimeEx` (7) | Vista's `GetTimeZoneInformationForYear` gives the zone's rules for that year; the conversion is Windows' own |
| `IsValidNLSVersion` (7) | Compares the major sort version (and a custom sort's GUID) with `GetNLSVersionEx` |
| `GetDiskSpaceInformationA/W` (10) | From `GetDiskFreeSpace(Ex)`; pools and reserves are 0 |
| `ReadDirectoryChangesExW` (10) | Plain records are `ReadDirectoryChangesW`'s; extended records are refused (`ERROR_NOT_SUPPORTED`), so the program asks for plain ones |
| `IsWow64GuestMachineSupported` (10), `GetNumaAvailableMemoryNodeEx`, `GetProcessorSystemCycleTime` (7), `IsNativeVhdBoot` (8) | Real answers (x86 under x64 only; group 0; never a VHD boot). On 8 and 8.1, `IsNativeVhdBoot` is Windows' own, and in a 32-bit program on 64-bit Windows it fails with error 87 (seen in the VMs, 2026-12-20); VistaExt leaves it so |
| `Get/SetFirmwareEnvironmentVariableExA/W` (8) | Vista's `NtQuery/SetSystemEnvironmentValueEx`; on a BIOS PC `ERROR_INVALID_FUNCTION`, as on 8 |
| `IsProcessCritical` (8.1), `WaitForDebugEventEx` (10) | `ProcessBreakOnTermination`; `WaitForDebugEvent` (debug text stays ANSI) |
| `SetProcessDynamicEHContinuationTargets`, `SetProcessDynamicEnforcedCetCompatibleRanges` (10) | Accepted and marked processed: nothing is enforced on these Windows |
| Enclaves: `IsEnclaveTypeSupported`, `CreateEnclave`, `LoadEnclaveData`, `InitializeEnclave` (10) | "Not supported" |
| `GetPackageId`, `PackageFullNameFromId`, `PackageNameAndPublisherIdFromFamilyName` (8), `Format/ParseApplicationUserModelId` (8.1) | Syntax only; no package is ever installed |
| `Query/SetThreadpoolStackInformation` (7) | Query gives what was set, else the program's header sizes. **Vista's pool keeps using the header's sizes**: a pool asked for larger stacks does not get them |
| `PssWalkMarker*` position functions (8.1) | The marker is always at the start (snapshots here have nothing to walk) |
| `DnsHostnameToComputerNameExW`, `SetComputerNameEx2W`, `LocalFileTimeToLocalSystemTime`, `LocalSystemTimeToLocalFileTime` | The older functions they extend |
| `OOBEComplete` (10) | From `HKLM\SYSTEM\Setup` (`SystemSetupInProgress`, `OOBEInProgress`): Edge Update looks it up |
| Token pseudo-handles `GetCurrentProcessToken()` (-4), `GetCurrentThreadToken()` (-5), `GetCurrentThreadEffectiveToken()` (-6) (8; inline, nothing imported) | Vista, 7: vxload's `NtQueryInformationToken` opens the real token for the question (query only, as on 8). Other uses of them still fail, as an attempt to change or duplicate them does on 8 |
| ntdll: `RtlConvertDeviceFamilyInfoToString` (10) | "Windows.Desktop", "Unknown", as `RtlGetDeviceFamilyInfoEnum` says |
| ntdll: `RtlIsZeroMemory`, `Rtl/NtGetCurrentProcessorNumberEx`, `RtlIsCurrentProcess/Thread`, `RtlGetNtSystemRoot`, `RtlGetSuiteMask`, `RtlIsProcessorFeaturePresent`, `RtlAreLongPathsEnabled` (always FALSE), `NtFlushBuffersFileEx` (always a full flush), UTF-8 strings (`RtlInitUTF8String(Ex)`, `RtlUnicodeStringToUTF8String`, `RtlUTF8StringToUnicodeString`, `RtlFreeUTF8String`) | |
| user32: `GetDialogDpiChangeBehavior`, `GetDialogControlDpiChangeBehavior` (always default), `GetPointerTouchInfoHistory` (no pointers), `GetUnpredictedMessagePos` (`GetMessagePos`) | |

**Names in another DLL than VistaExt had them in** (`CROSS` in `tools/gen.py`):
a program importing `advapi32!EnumDynamicTimeZoneInformation` (its documented
DLL), `kernel32!CheckTokenMembershipEx`, `powrprof!PowerDeterminePlatformRoleEx`
(Zoom), `mfplat!MFCreateSourceResolver` (Vista) or `ole32!CoRegisterActivationFilter`
did not load, although VistaExt had the function in another of its DLLs. Each
companion now forwards such a name to VistaExt's DLL that has it, only on a
build whose Windows lacks it.

**Still missing, on purpose:** `QueryContextAttributesExW` and the
`Sspi*AuthIdentity` functions (PowerShell, ShareX, Edge) would need a
`secur32` companion between programs and secvx's TLS hooks; WinINet's
Windows 10 cookie and cache functions (Edge only); InteractionContext
(`ninput.dll`), `bcp47langs.dll`, CoreMessaging and Windows 10's full
`icu.dll` (whole components).

### The Compression API on Vista and 7 (2026-12-24)

`cabvx.dll` gives `cabinet.dll`'s 12 functions of Windows 8 (`CreateCompressor`, `Compress`, `Decompress`...) with
MSZIP, Xpress, Xpress Huffman and LZMS, and ntdll's `RtlCompressBuffer` formats 3 and 4. **VistaExt's code has not run on
real Vista or 7 yet.** Under Wine it unpacks what real Windows 8.1 packed (848 records, up to several MB, 64- and 32-bit),
and Microsoft's own 8.1 DLLs, also under Wine, unpack what it packs.

- What it packs is not the same bytes as Windows makes, only valid data of the same format. LZMS "delta" repeats (tables
  of numbers) are read but never written, so such data gets less small.
- A program that passes NULL for the data gets error 87; Windows 8 crashes there. Damaged MSZIP data is refused where
  Windows 8 sometimes gives out wrong bytes without an error.
- Programs that import these functions **by number only** are left as they are by `vxpatch /rewrite`: `GetProcAddress` by
  number works.

- Per-path IFEO filtering (`UseFilter`, Windows 7 and later) would stop the verifier being switched on for other programs of the same name. It wasn't used because Vista doesn't support it.

## Changes from the code audit (2026-11-24)

- **Programs called setup.exe can be set up now.** Vista, 7 and 8 all have
  System32\oobe\Setup.exe, which made VistaExt refuse every program of that
  name (Brave's, Chrome's and Edge's real installers: Brave's updater then
  reports 0x80040C01). Programs in oobe and sysprep, which run only while
  Windows itself is set up, no longer count. If setup.exe is registered,
  Windows' own oobe\Setup.exe also gets vxload, which acts only for the exact
  paths registered.
- **Every program start of a program VistaExt runs is looked at first**
  (vxload's NtCreateUserProcess hook), not only those made through
  CreateProcess: also ShellExecute inside Windows' DLLs, COM, and starts with
  long or unquoted command lines. An elevated start through "Run as
  administrator" is made by Windows' AppInfo service; shellvx asks for it
  before.
- **The pipe to VistaExt's service is checked by every client**: its owner
  must be SYSTEM, or nothing is sent. The service only takes PREPARE from
  programs VistaExt runs (or an administrator).
- **LOAD_LIBRARY_SEARCH_* on Vista and 7 without KB2533623** now searches
  exactly the folders a program names. A program that relied on the old,
  looser search (falling back to the current folder and PATH) may now get
  "module not found" where Windows 8 would give it too.
- **AddDllDirectory on Vista/7 without KB2533623** still also adds the
  folder to PATH (so DLLs there find their own dependencies), which child
  processes inherit.

## Windows 10's screen codes in the command window (1.9.2, `src/kernelvx/vt.c`)

Vista to 8.1. A program that switches ENABLE_VIRTUAL_TERMINAL_PROCESSING on gets it, and what it writes is translated.
Checked in VMs (Vista, 7, 8.1) and with opencode, also on a real Vista PC. Limits: sixteen colours, no mouse, only the
program that switched it on (not its children), no pseudo consoles. A program that had its own way for old Windows now
uses the codes instead.

## opencode: "Managed service port ... is already in use by another process" (Vista, 2026-12-26)

Reported once on a real Vista PC; not reproduced in VMs, and not caused by a port VistaExt keeps open. An opencode server that is still
running from before has it. Way out: end `opencode.exe`, `opencode-cli.exe` and `bun.exe` in Task Manager (or restart the PC), then
"Restart" in opencode. If it comes back: `netstat -ano | find "28894"` and `tasklist` show whose it is.
