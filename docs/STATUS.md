# Status

Updated 2026-12-28. Keep this current: a new session starts here.

## Milestone 1: audit (done, except where noted)

| Step | State |
|---|---|
| Read the whole repo | All 12 areas read; 9 checked by a second reader (153 findings, 1 refuted). Graphics, build and history not cross-checked yet. `docs/AUDIT.md` is kept local |
| VMs reachable, recorded, snapshots | Done (table below) |
| Rockstar Games Launcher on Vista: real cause | Found and fixed (below) |
| `docs/PRIOR_ART.md` | First version; open questions listed there |
| `docs/ARCHITECTURE.md` | Decided: refactor, with components; not a rewrite |

## Released: Beta 1.9.2 test 7 (1.9.2), 2026-12-29, on `main`

R.E.P.O. (Unity 6) on Vista, background threads of 32-bit programs on 64-bit Vista and 7, error reporting functions on Vista and 7.
The full suite passed on all eight VMs (3,168 checks), and the special cases. Real programs: all but Alacritty and Python's IDLE
window, both known. The build the owner tried was one fix older (without the background threads).

## Released: Beta 1.9.2 test 6, 2026-12-28, on `main`

The full suite passed on all eight VMs with the released build (3,168 checks), as did the special cases, the `.msi` suite and the
real programs (Alacritty and Python as before). Wine: one check failed once ("Don't warn me again", when the tray icon is ended in the
same instant; corrected after the release). Nothing of it has run on a real PC yet.

| What | State |
|---|---|
| "Get a Store app": search the Microsoft Store and Microsoft's public list of programs, download the maker's own setup, check its published checksum, open it | VLC, Notepad++, ShareX, Firefox, Telegram, Audacity, SumatraPDF and Inkscape install and open on 64-bit Vista, 7, 8 and 8.1 (VMs, pictures). 32-bit Vista: those with a 32-bit version (Notepad++, Firefox, Telegram, SumatraPDF). Apps that only the Store has (UWP, paid) cannot be had |
| A warning when a game with an anti-cheat comes to the front, or is set up by hand | all eight VMs with a made-up game; Multi Theft Auto 1.5.7's setup on Vista |
| Vista refuses downloads with a valid signature | VistaExt asks instead ("Open this program from ...?"); both Vista VMs |
| A program that calls Windows 10 too new and this Windows too old is told one in between, after its second refusal; its other settings stay | both Vista VMs with Multi Theft Auto's setup for 7 to 8.1 (opens at the third start, told Windows 7). Its game, 1.6, stops on Vista at its own "system check": VistaExt's way to attach to programs is named in its log. Not worked around |
| Multi Theft Auto 1.5.7 on Vista | installs and starts, up to the question for the game's folder (VMs). The game itself not tried; nearly all servers run 1.6 now, which 1.5.7 cannot join |

## Released: Beta 1.9.2 test 5, 2026-12-28, on `main`

The full suite passed on all eight VMs with the released build (3,168 checks), as did the Wine and `.msi` suites, the special cases
and the round of real programs. Two programs of that round showed no window, as with test 4: Alacritty (needs OpenGL 3.3) and Python
(the check starts its program without a window). Nothing of it has run on a real PC yet.

| What | State |
|---|---|
| Joplin ended at once with "Unknown flag: --disable-gpu-compositing" (a switch VistaExt gave every Chromium program; test 4 has this) | opens on Vista, 7, 8 and 8.1 x64 (VMs, pictures). With VistaExt's graphics card option on, another switch is still given and Joplin probably refuses that too: not tried |
| A game that crashes in its own anti-cheat (a game made from Multi Theft Auto 1.6, on Vista: `netc.dll`) | not worked around; the report and the crash window now say where it stopped and that only its makers can help. VMs of Vista x64 and 7 x86 |
| Anki on 8.1: starts by itself, then its Qt 6 finds no `icuuc.dll` | opens on 8.1 x64 (VM, picture of its first window; no deck tried). Rule: `python_qt_native` |

## Released: Beta 1.9.2 test 4, 2026-12-27, on `main`

The full suite passed on all eight VMs with the released build (3,168 checks), as did the Wine and `.msi` suites. The round of
real programs (Firefox, Claude, GIMP and others) ran on the build before the last change (TLS client certificates), not on the
released one. Nothing of it has run on a real PC yet.

| What | State |
|---|---|
| Claude's own setup (it hands its `.msix` to Windows' package manager) | installs and opens Claude on Vista, 7, 8 and 8.1 x64 (VMs) |
| `QueryPerformanceCounter` on Vista and 7: 6 microseconds a call, now under 20 ns | VMs of Vista (both) and 7 x64; real PC open (`KNOWN_RISKS.md` 8b) |
| AVX in software: one exception for a loop, not one each round | VMs of Vista; six to nine times faster |
| VistaExt's own copying of memory; unpacking packages | under Wine |
| Setups that ask for Windows 10 are told so before they refuse: LZMA-packed NSIS (qBittorrent), Inno Setup's header (GIMP, VS Code), WiX bundles (Python), Signal | qBittorrent and GIMP open on Vista and 7 x64 (VMs) |
| Zoom: window that did not answer (signature checks inside a DLL load wait for each other on Vista and 7) | opens and answers on Vista x64 (VM); joining a meeting not tried. The test for it: Vista, 7 x64 |
| Anki (.NET start: "CLR error 80004005") on Vista | open |
| Programs packed with UPX (LZMA; Rufus 4.16) | starts on Vista and 7 x64 (VMs); writing a stick not tried. UPX's NRV methods are not read |
| A server that asks for a client certificate: told at once, as SChannel does (Vista: sometimes only a broken connection) | VMs of Vista and 7 |
| Rarely, `QueryPerformanceCounter` stepped back by microseconds when a thread was stopped just while it read the time | corrected; 160 runs under load |

## Released: Beta 1.9.1 (1.9.1), 2026-12-25, on `main`

Published at the owner's word before the eight VMs had run this exact build. The build before the last changes (126ddb5) passed
all eight (3,144 checks); this one passed the Wine and `.msi` suites and the sound, Spotify and paint.net cases in VMs.

Reported 2026-12-25: Security Essentials on Windows 7 took a file ("Wacatac.H!ml") in the middle of an update, and Setup
said that it was done. Setup now compares every file with the original before it changes anything and again afterwards
(`src/setup/payload.c`; exit code 6: nothing changed, 2: not complete), warns first when Defender or Security Essentials
is on (`defender.c`), and leaves them alone. Found on the way: a folder with `vxrun.exe` or `vxrunc.exe` in it (the test
kit, `VistaExt.zip`) copied to the Desktop had Windows start `vxrunc` through `vxrunc` without end (error 122), and no
newly arrived program started for some seconds. 
Spotify "can't play this right now" (reported 2026-12-25, Windows 7): it asks Windows for `IAudioClient3` (Windows 10) and has no other
way. VistaExt now gives `IAudioClient2` and `IAudioClient3` on Vista to 8.1 (`src/common/audioconv.c`); a test program that opens a
stream as Spotify does plays on Vista, 7, 8 and 8.1 x64 (VMs). Playing music with an account: confirmed by the owner on 2026-12-29 with the build after Beta 1.9.2 test 6 (7649a43). The same day it was reported as broken on Windows 7; that PC's reports of 13:21 to 13:24 name VistaExt 1.9.1. Not reproduced, cause not known.
Told Windows 7 or 8.1, Spotify stops itself at start; the crash window no longer offers those to programs built for Windows 10.
Multi Theft Auto: its setup for old Windows refused because it was told Windows 10; a program that says it is made for older Windows
is now told the real version. The game itself is left alone (anti-cheat, `netc.dll`), and 1.6 does not support Vista. Tried on Vista
(both, VMs) with its build for Windows 7 and 8, registered by hand and told the real version: the setup opens when told Windows 7, the
game starts without a crash and then refuses by itself: "a required system check failed" (CL59). Its own protection: it stops there.
`IsProcessorFeaturePresent` answers for SSSE3 to AVX-512 (paint.net's setup: "SSE4.2 support is required"). paint.net 5.2.1 then stops
at `DispatcherQueueController` (Windows 10, CoreMessaging): not there yet.
User and PC names, e-mail addresses, account numbers, passwords and tokens are taken out of every report and log; crash dumps stay on the PC.

Browsers and Electron programs run with their own sandbox on; VistaExt no longer adds `--no-sandbox`.
Results per program: `KNOWN_RISKS.md`. All of it in VMs, nothing on a real PC yet.

| What failed with the sandbox on | Cause |
|---|---|
| Edge on Vista x64 ended after some seconds | It asks `user32` for a private function by number 2665, on Vista `SetRectEmpty` |
| 32-bit Electron on Vista x64 ended (0 of 4 starts, now 4 of 4) | Wrong sign of a background thread's priority, as on 7 x64 |
| WebView2 ended at once (Vista, 7) | Its switches did not reach it; now a setting of its folder |
| WebView2 started by an administrator ended (Vista, 7) | `CreateProcessWithTokenW`: the Secondary Logon service's job, which no child can leave |

Reported from the owner's Vista PC (Beta 1.9, 2026-12-23), reproduced in VMs and fixed here:

| What failed | Cause | State |
|---|---|---|
| Epic's new setup: "WebView2 Runtime installer failed", 0x8007007F | VistaExt left Microsoft's WebView2 setup alone, so the updater it starts was not set up | WebView2's setup works on Vista and 7 (VM); Epic's own setup not run yet |
| Spotify's setup: error 50 | VistaExt's TLS did not say how much of a record was missing when under 5 bytes were there; WinINet broke off. 3 of 4 long downloads failed on Vista, then 0 of 12. Windows 8.0 had it too | fixed (VM); test in `tlslocal` |
| Counter-Strike 2 is silent, in the menu too | likely: its sound (SDL3) asks Windows to convert 44100 Hz, which Vista refuses. Seen with SDL3 in a VM, not with the game | VistaExt converts (`common/audioconv.c`); SDL3 plays in a VM. The laptop's test decides |
| Roblox: "not supported" | RobloxPlayerBeta.exe ends itself after 1.4 s with 0xC00000BB. Its anti-tamper is in that program: left alone | will not be changed |

Reported by a tester, and asked for by the owner (2026-12-25):

| What | Cause | State |
|---|---|---|
| Multi Theft Auto (and "Province", made from it) crashes in `netc.dll`, whatever version it is told | `netc.dll` is its anti-cheat, protected; its makers allow Windows 10 and later, and have a build of their own for 7, 8 and 8.1 ("Maetro") | not worked around; VistaExt leaves such a game alone unless the user registers it |
| ShareX 22.5 (.NET 11): its setup refuses this Windows | Inno Setup's `MinVersion`. The first start is refused, the tray icon reads the box, the second start installs (7, 8, 8.1; on Vista the first start did) | works (VM). A quiet install of VistaExt does not start the tray icon |
| ShareX on 7: "The type initializer for SqliteConnection threw an exception" | `Windows.Storage.ApplicationData` was "not registered", not "no package identity" | fixed (`combase/nopackage.c`) |
| ShareX 21 (Steam's; .NET 9) on Vista: ends after a second, no message | two causes: Vista gives programs GDI+ 1.0, which .NET 9's System.Drawing refuses; and .NET 9 itself stops (0xC0000409) on Vista and 7 when a type initializer's exception passes through the runtime (a plain Windows 7 without VistaExt: the same) | fixed: Windows' own GDI+ 1.1 (`kernelvx/modules.c`), .NET 9's switch for its former exception handling. It then ended after each picture of the screen (no ITaskbarList4 on Vista; .NET makes objects through CoGetClassObject, which VistaExt did not cover): fixed (`olevx/factory.c`). In VMs, Vista and 7 x64: takes pictures, keeps running, starts again. On 8 and 8.1 it stood still without a window: the loader read a pure .NET library's import table wrongly (`vxload/imports.c`): fixed. In Steam's folder VistaExt runs it only after the user adds it |
| Vista x64 (VM): soon after VistaExt is installed, the first .NET program's process stays for up to two minutes after it has done its work | not known; the same with Beta 1.9.2 test 2; writes to the disk stall at that time; not seen again in the same session | open; the program itself is not slowed down |
| Setups that check a `.msix` package's signature (Claude's) | Windows before 10 does not know the form (0x800B0003) | the check: fixed (`wintrvx/appx.c`); installing through Windows' package manager: written after test 3, works (VMs) |
| ShareX on Vista: ended by .NET at its start | Vista does not know plain languages ("en") nor Windows 7's questions about them; .NET needs both | fixed (`kernelvx/locale7.c`); Windows 7's own functions pass the same checks |

The kit's five failures there (GetAddrInfoExW with a timeout; twice a program after its original was put back,
0xC0000139; twice the crash window's restart) do not happen in the VMs: to be looked at.

**The next local build (1.9.1, same evening) broke more on that PC.** Its reports, and what was found:

| What failed | Cause | State |
|---|---|---|
| Steam did not open; its helpers ended by the thousand (0x80000003) | New with the sandbox on: Steam's Chromium asks for random numbers (`bcryptprimitives.dll`) only after its sandbox closed, when no file can be opened any more. Windows 10 has that DLL in every process. Windows 7 is affected too | loaded before the sandbox closes. Vista VM: 2,037 crashes before; now the sign-in window opens |
| Spotify installed, then crashed | the same | Vista VM: its sign-in window opens, no crash |
| Epic's launcher 0.139 | `MFCreateMFByteStreamOnStream` and `DevGetObjectProperties` missing on Vista | both written (Vista VM: 42 checks of the stream pass); the launcher itself not run here (its installer has no public address we found) |
| Browser: some helpers end with 0xC0000005 at once, others live on | not found | not reproduced in Vista VMs (50 starts with 8 pages each, none crashed); reports now name the place inside a sandboxed child; see the first line of the next table |

Found in the VMs before the second local build went out: with Steam open, Vista took over 4 minutes to shut down
(new with the sandbox on: Windows ended Steam's helpers first and Steam started them again). Sandboxed children now
end after their program, as Chrome's own do: 10 s (Beta 1.9: 12 s).

Found while going through that PC's most common errors (2026-12-24), third local build:

| What failed | Cause | State |
|---|---|---|
| Windows moved some of its own DLLs, at some starts `user32.dll` (x64, all Windows) | VistaExt's jump page took the place behind `kernel32` that belonged to another DLL. Windows calls `user32` at its usual place | the page is far away now. `dllplace.cmd`, six starts each: 7, 8 and 8.1 x64 right (7 and 8.1 wrong before). A possible cause of the browser helpers' 0xC0000005, not proven |
| Vista: a browser that a script or launcher starts in the first minute after sign-in ended ("GPU process isn't usable") | Explorer's job for startup programs: helpers could not get a job of their own | they wait until Explorer opens it, up to a minute. `startup.cmd` with Brave: no process left before, whole now. What Windows starts directly was right already (`vxrun`) |
| `gldriverquery.exe` 0xC0000135 (Steam) | Steam's 32-bit helper needs an `SDL3.dll` that Steam ships as 64-bit only | Steam's own mistake, Steam goes on without it; nothing to fix |
| `steamsysinfo.exe` ends with -2 | not looked into; Steam goes on without it | open, harmless as far as seen |
| NVIDIA App setup 0xE6000000 | unknown; that version (11.0.9.603) is no longer at NVIDIA's address | open: needs `C:\ProgramData\NVIDIA Corporation\NVIDIA App\Installer\Logs` from that PC |
| Epic's launcher 20.3.3 (public .msi) on Vista | installs, starts, finds every function; then `D3D11CreateDevice` gives 0x887A0004: the VM's adapter has no feature level 11, and the launcher crashes without a device | VM limit; the laptop's card has feature level 11 |

**What a program uses, and what VistaExt lacks (new, 2026-12-24):** a link in the window, an entry in the right-click menu of folders, `vxctl uses`, `vxctl lacks`: text and table (`src/vxpatch/usage.c`; function data from Microsoft's documentation, `THIRD_PARTY.md`). Run on Vista, 7, 8 and 8.1 x64 (VMs). [MISSING.md](MISSING.md) is the combined list, ranked with 57 real programs (`tools/lacks_rank.py`): of about 2,300 missing functions about 320 have their name in one of them, and 16 keep a file of one from loading. Those 16, in order:

| Function | Who needs it | Plan |
|---|---|---|
| `D3DCompile` and three more (`d3dcompiler_47.dll`, Vista) | OBS, Zoom, PowerShell, ... | there once `vxctl runtimes get` has run (the list was made without it) |
| `MFTranscode...`, `MFCreateTranscode...`, `MFPCreateMediaPlayer` (Vista) | Zoom's `mfAdapter.dll` | next |
| `MFCreateAggregateSource` (Vista) | Shotcut's plugin | next |
| `QueryContextAttributesExW` | MsQuic (PowerShell 7, .NET) | not worth it: MsQuic then needs Windows 10's TLS 1.3 |
| `MetaDataGetDispenser`, `WSManPluginOperationComplete` | Windows App SDK part of Firefox; PowerShell remoting | later |
| `Enclave...`, `COLORS` | Edge's enclave (needs Windows 10's kernel); not a Windows function | no |

`MFPutWaitingWorkItem` (Zoom, Vista and 7) is written: 15 checks, the same behaviour as 8.1's own (VMs).

**Added after the fourth local build (2026-12-24), then run in all eight VMs (2026-12-25, below). Nothing of it on a real PC yet:**

- About 350 functions and eleven DLLs of newer Windows, in four parts (`docs/LAYOUT.md` has the DLLs). Among them XAudio2 2.8/2.9 (games' sound),
  the Compression API, WebSocket, Interaction Context, ATL thunks and work queues.
- A program that imports a function nobody has now starts and gets "not supported" from it (`src/vxno`), instead of Windows' error box.
- A game's own `dxgi.dll`/`d3d11.dll` (DXVK, ReShade) is used. Direct3D 12 is reported only if it can be used.
- Setup puts damaged files right, picks the right build on every PC, and an old build stays out of programs after an upgrade of Windows.
- "Missing updates" knows the 32-bit Visual C++ runtime, one that is too old, and DirectX June 2010.
- Not possible: what needs a Windows 10 kernel, driver or service (enclaves, IoRing, cloud files). Windows 10's notification bubbles are left for later:
  browsers show their own where these are missing, and half of the real ones would be worse.

- `.msix`, `.appx` and bundles (the user's request, 2026-12-24): signature checked, unpacked into `Program Files\VistaExt Apps`, Start menu,
  links, file types, short names, removal. Claude's own package (304 MB) is accepted and unpacked in Wine, every file equal.
  In VMs (Vista, 7, 8 and 8.1 x64) it installs, opens its "Get started" page, stays open five minutes and is removed (29 checks each).
  Nobody has signed in yet. On 32-bit Vista: the test packages only, Claude is 64-bit.

What the VMs found that Wine had passed (2026-12-25), all fixed:

| What failed | Cause |
|---|---|
| A program that imports a function nobody has was still refused (all eight) | Windows ignores a list of names outside the program's image; ours lay outside. `lacking.cmd` |
| Windows 8 and 8.1 x64: at some starts one of Windows' small DLLs was still moved | where Windows puts its DLLs near the end of memory, there is no 1.25 GB above them, and the jump page went back to the place behind `kernel32`. `dllplace.cmd` with 16 starts |
| 8.1: a block of the full 16384 bytes was refused with one cipher (AES-CBC, SHA-384) | VistaExt's TLS buffer was one byte short. `tlslocal.cmd` |
| A package's folder could not be put in place on 7 | VistaExt's own service was reading it meanwhile |
| Work queues, sign-in data, certificates by name, mapped files | small differences from Windows' own answers (6312b67) |

The wait for Vista's startup job held up every program that starts a child with a job of its own in the first minute (both Vista suites: a test program needed over 60 s). Now only a child that Windows refuses waits.

Fourth local build (807e079, installer sha256 3fe4fc02d3390b63...): Wine suite 442 checks, .msi suite, and the full
suite on all eight VMs passed (3,144 checks, none failed). It had first failed there: uninstall left VistaExt's folder
(the new `winapi.txt`), and on 32-bit Windows the lists named functions only 64-bit programs have. Both fixed.
`startup`, `dllplace` (7 x64) and `shutdown` passed on the build before; `sandbox` is still to run before a release.

Real programs with the two builds before it (VMs, 2026-12-24):

| Program | Vista x64 | 7 x64 | 8.1 x64 |
|---|---|---|---|
| Steam, signed in to Windows as a normal account: its sign-in window, no web process crashed | yes | yes | yes |
| Brave: five starts, each shows a page, none crashed | yes | yes | not run |
| Spotify: installs, its window with a page is there, no crash | yes | yes | not run |

`limited.exe` (an imitation of a normal account) ends what it started after 60 seconds: it is no way to judge Steam,
which updates itself for longer (`regress.cmd` no longer does). Two checks of the Wine suite failed once each and in
no repeat, cause not found (a helper's command line; a 50 ms wait): both print what they saw from now on.

A false alarm: Steam's helpers (Chromium 109 there) crashed without fonts on Windows 7 in the test. The test's
`limited.exe` only imitates a normal account's rights; the same Chromium fails with it without VistaExt too. With
Windows signed in as a normal account (`tests/vm/cases/steam-user.cmd`), Steam's sign-in window opens on Vista and 7
(64-bit) and no helper crashes.

Lesson: the VM suite had no real Steam. `tests/vm/cases/regress.cmd` (real programs, counts crashed helpers)
belongs to every release that touches the sandbox, and so do `steam-user.cmd` and `shutdown.cmd`.

An earlier build of this version (before the two fixes above) passed Wine (412 checks), MSI and all eight VMs (3,088).

Open:
- Firefox on Vista x64: some requests get no answer, with and without its sandbox.
- A 30-minute run of each browser.
- The service sets a program folder's helpers up before its main program (Edge: about 9 s); a start in that gap fails with "not a valid Win32 application".
- Epic on 7 and 8.1, Steam's service (below).

## Released: Beta 1.9.2 test 3 (1.9.2), 2026-12-26, on `main`

ShareX 21 on the 64-bit Windows versions, private data taken out of logs and reports, signatures of .msix packages, GDI+ 1.1 on
Vista. The full suite passed on all eight VMs (3,144 checks) and in Wine before the version's name was changed; nothing else
changed after it. Not run: the special cases with real browsers and Steam. Claude's setup does not install yet.

## Released: Beta 1.9.2 test 2 (1.9.2), 2026-12-25, on `main`

The full suite ran on all eight VMs with this build (3,132 checks passed; 12 times the check for the crash window failed
through a mistake in the test, corrected since). On the owner's real Vista PC opencode and the Steam fix work (2026-12-25).
The special cases were not run for this build.

Steam on 64-bit Vista, "Steam Client Service has stopped working": Steam's service of December 2026 imports
`GetLogicalProcessorInformationEx`. VistaExt still leaves it alone by itself (Valve's anti-cheat runs in it); the icon next to
the clock now asks the user, with the risk of a ban named. After yes the folder is registered, told the real Windows version
(`src/common/steamsvc.h`, `vxtray.c` ask_steam). Seen in a VM with the real Steam: the service updates itself and runs, no
new failure (`steam-service.cmd`). Not tried: signing in, playing. 32-bit Vista gets an older Steam that does not fail.

opencode 2.6.7 on 64-bit Vista and 7 (command line and desktop app; VMs only). Each cause, fixed in the shared layer:

| What failed | Cause |
|---|---|
| Hang at "Starting background server" (Vista) | `recv` with MSG_PUSH_IMMEDIATE, which Vista refuses |
| "EINVAL ... rm" (Vista, 7) | file classes 64, 65, 72 of Windows 10 (delete, rename, link) |
| Screen library does not load (Vista) | `RtlReportSilentProcessExit` |
| "Failed to create native clipboard service" (Vista) | a thread with an empty name, refused by Vista |
| Codes printed as text | Windows 10's screen codes: translated now for programs that switch them on (`src/kernelvx/vt.c`) |

Both answered a question to the free model on Vista; the command line also on 7. Limits: sixteen colours, no mouse in the
console, no built-in terminal (pseudo consoles do not exist on these Windows), a program's children print codes as text unless
they switch them on themselves. The desktop app draws without the graphics card (it needs DirectX 12).

## Released: Beta 1.9 (1.9.0), 2026-12-23, on `main`

Wine 371 checks, MSI suite, the full suite on all eight VMs (3,080 checks, none failed).

New since test 8, each with its cause:

| What failed | Cause | State |
|---|---|---|
| Brave's update check | A reset in VistaExt took updaters and services in other folders off its list, and nothing put them back | failed in a Vista VM with test 8, works there with 1.9: updater, both services, the browser |
| Counter-Strike 2 stood still at the logo (Vista) | Each AVX instruction in software asked Windows about the program's memory: 261 us in a program with 41 MB of code, now 2.6 us | measured in a VM; the game itself not tried yet |
| Epic Games Launcher ended at once (Vista) | It runs XGETBV, which Vista refuses with 0xC0000096 | starts in a VM; needs Direct3D 11 to open its window |
| Discord's window ended (Vista) | Its log was written to a handle number of the parent that means something else there | handles checked in a VM; Discord itself to be tried on a real PC |

Steam's service (`Common Files\Steam`) needs a function Vista lacks since Steam's update of December 2026. Valve's
anti-cheat runs in it, so VistaExt does not add that folder by itself: the user decides.

Epic on 7 x64 (VM): installs, starts, updates itself, then ends in `libGLESv2.dll` while it restarts. On 8.1 x64 it
installs; its launcher was not seen starting by itself. Open.

## Released: Beta 1.8 test 7 (1.8.6)

Security fixes, the rich edit fix, numbers of imported functions, Chromium's
switches, asynchronous WinHTTP, uninstalling (see the release's notes). Tested: Wine
255 checks, MSI suite, and the full suite on all eight VMs (3,080 checks, none
failed), 2026-12-22. That was the first VM run since test 2: tests 3 to 6 had been
under Wine only, and uninstalling had been broken since test 3 without anyone seeing it.
**Every release from now on gets the VM suite.**

## Released: Beta 1.8 test 8 (1.8.7), 2026-12-23

Wine 370 checks, MSI suite, the full suite on all eight VMs (3,080 checks, none failed).

All results are from VMs without a real graphics card. No app has yet done the brief's 30 minutes of
use, restart and self-update.

| App | Vista x64 | 7 x64 | 8 x64 | 8.1 x64 |
|---|---|---|---|---|
| OBS Studio 33.0.3: starts, records 20 s, right colours | yes | yes | yes | yes |
| Discord Phoenix 2.0.101989: starts, connects, shows its sign-in with QR code | no (1) | yes | not run | not run |
| Rockstar launcher 1.0.111: reaches its sign-in window | no (2) | yes | not run | yes, added by hand |

1. The VM's software graphics (WARP, level 10.1) have no structured buffers, which Phoenix requires. A
   Direct3D 11 card should have them; to be tried on a real PC. VistaExt does not claim them.
2. Stops at the first HTTPS download, at an AVX instruction inside encrypted code, which
   the AVX emulation leaves alone (anti-tamper): a limit.

Also seen in VMs: Steam up to its sign-in (7), Brave (Vista, 7, 8.1), Firefox (Vista, 7). **Firefox on 8.1 opens and
loads no page, in test 7 as well:** its page processes are missing; next. Regular Discord: not tried through its installer.

New: Direct3D 11, DXGI, Direct2D, DirectWrite and DirectComposition parts; AVX and AVX2 in software for
Vista and 7 without them (slow; no real program tried yet); Windows 7's taskbar interfaces on Vista; HTTPS
of libcurl and Rust programs; Direct Manipulation without gestures; more kernel32, ntdll, user32 and
gdi32 functions. Known limit: www.microsoft.com does not answer libcurl's handshake on Vista and 8.

## Next (milestone 2: core and loader)

1. Programs that need a newer Windows only through delay-loaded functions are not recognised by
   themselves (the Rockstar launcher on 8.1).
2. Sandboxes: Chromium's and Firefox's are switched off. Make the children work, then
   stop that.
3. A log per program (R8), registration by path on 7 and later (R3, R4).
4. 32-bit builds without SSE2 (R9): needs `memcpy` in a file of its own.
5. Cross-check the graphics, build and history findings.

## Rockstar Games Launcher 1.0.111.3202: installer

Run in the VMs on 2026-12-21, VistaExt Beta 1.8 test 6 (`tests/vm/cases/rockstar.cmd`).

- Without VistaExt, Vista and 7 x64: ends at once with 0xC0000139 (entry point
  not found: `TryAcquireSRWLockExclusive`, `K32GetModuleFileNameExW`, `BCryptHash`
  on Vista, `BCryptHash` on 7).
- With VistaExt, in English on Vista: "The Rockstar Games Launcher installer has
  encountered an error" when it opens its Terms of Service. Its log: "Load
  Legal Page", "Failed to create next page. Current page ID: 4".
- **Cause:** Windows' rich edit control. The installer sends `EM_LIMITTEXT` 0
  (65,536 characters) and streams its terms in (77,013 characters in English).
  Msftedit.dll 5.41 (Vista, 7) stops at the limit with 0x80030070; 6.2 and 6.3 (8,
  8.1) raise the limit to the text's length. The installer takes the error as
  fatal. Measured with `tests/vm/richtest.c` on all four: Vista and 7 fail with 9 of the 14
  files, 8 and 8.1 with none.
- **Proof:** in Japanese (37,268 characters) the installer finishes on Vista and 7:
  files, service, shortcut, registry.
- **Fixed** in `uservx` for every program: on Vista and 7, `EM_STREAMIN` into a rich edit
  control raises the limit as Windows 8's does. All 14 files load, and the limit
  afterwards is the one Windows 8 leaves. The installer finishes in English on Vista.
- The launcher starts, finds its service, and then says "failed to initialize!" (Next, 1).
  vc_redist 14.44 refuses Vista (exit code 1); the installer goes on without it.

## Seen on the owner's real Vista PC, 2026-12-29

- Work: R.E.P.O., Epic (up to the library), Counter-Strike 2 with sound, ShareX, Chrome and Brave with their updaters.
- Steam: the service has no failure in the reports since its folder was added on 2026-12-25. What fails: `bin\gldriverquery.exe` at every start
  (SDL2.dll not found; Steam waited 60 s for its message once), `steamerrorreporter64.exe` once beside a game (0xC0000005). Open.
- Firefox: the window's buttons are empty boxes; probably Windows 10's icon font (Segoe MDL2 Assets / Fluent Icons). Open.

## R.E.P.O. (Unity 6000.3)

- Real Windows 7 PC: reaches the menu with Direct3D 11 (five of six starts; with OpenGL it ends by itself).
- Real Vista PC: ended about ten seconds after the start, whatever the driver or the version told: a call through NULL
  in UnityPlayer.dll, `CheckFeatureSupport(D3D11_OPTIONS)` on an `ID3D11Device1` that Direct3D 11.0 does not have.
  `src/d11vx/device1.c` gives Unity one. Checked in the Vista VMs with a stand-in (`tests/unity`),
  and **with the game on the real Vista PC (2026-12-29)**: the menu in all five starts with Direct3D 11.
- OpenGL: the log stops after "Forcing GfxDevice: OpenGL Core", on 7 and Vista. Not looked into.
- Steam games must be added to VistaExt by hand (steamapps is never changed by itself).

## Test machines (QEMU/KVM, `out/vm`)

| VM | Windows | Build | Updates | Graphics |
|---|---|---|---|---|
| vista32, vista64 | Vista Ultimate SP2 | 6003.20708 (Jan 2020) | 17, none missing | Standard VGA, no 3D |
| win7x86, win7x64 | 7 Ultimate SP1 | 7601.24545 (Jan 2020) | 22; KB2729094 missing | Standard VGA, no 3D |
| win8x86, win8x64 | 8 | 9200.24374 (Jul 2023) | 6, none missing | Basic Display Adapter |
| win81x86, win81x64 | 8.1 | 9600.17415 (Nov 2014) | 35; KB4012213 missing | Basic Display Adapter |

- Clean copies of all disks: `out/vm/snapshots/clean-2026-12-21/` (read-only). Every
  run boots a throw-away layer.
- The VMs have no 3D driver: they prove nothing about games, GPU drivers or
  Direct3D speed. The host has one graphics card (RTX 4070 SUPER) and no IOMMU
  groups enabled, so no passthrough without changing the host.
- After a restart of the host the drive must be mounted by hand (password).
- `tests/vm/case.sh <case> <vm>,<vm>` runs a case and keeps the evidence in
  `out/evidence/`.

## Needs the owner

- Signing in to Discord (Phoenix), Steam, Rockstar, when those are tested.
