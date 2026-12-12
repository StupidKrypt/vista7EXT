# VistaExt

Lets programs made for newer Windows run on **Windows Vista SP2**, **7 SP1**, **8** and **8.1**, 32- and 64-bit, and lets you choose which Windows version a program is told. Inspired by [One-Core-API](https://github.com/shorthorn-project/One-Core-API-Binaries) (which does this for XP and 2003 by replacing system files), but the other way round: **VistaExt replaces no file of Windows and changes no file of your programs.**

> Experimental. It is tested in virtual machines, hardly on real PCs. **Read [KNOWN_RISKS.md](KNOWN_RISKS.md) first**: what has been tried, what has not, and what can go wrong.

## Installing

Run **`VistaExtSetup.exe`**. It picks the right files for this Windows, offers a System Restore point (checked), installs, and lists Microsoft's updates many programs need that this PC lacks. Over an installed VistaExt it offers to update, reinstall or uninstall; settings and the programs VistaExt has set up are kept.

`/quiet` asks nothing (`/restorepoint` makes the restore point there too), `/noauto` leaves the service out, `/uninstall` removes VistaExt.

VistaExt is only for Vista SP2, 7 SP1, 8 and 8.1. Do not install it on Windows 10 or 11: its setup warns, but lets you go on. On Vista without SP2 or 7 without SP1 it stops and asks for the service pack first. On Windows 8 and 8.1, Windows makes no new restore point if one was made in the last 24 hours (Microsoft Learn, `SRSetRestorePointW`), and the setup does not say so.

## Using it

Nothing has to be done per program. Download a setup or install a program as usual and open it: if it needs something this Windows lacks, it has been set up by then. A program that runs by itself is left alone.

- **A program does not start:** right-click it (or its shortcut) and choose **Open with VistaExt**.
- **A program's settings:** right-click it (or its shortcut), choose **Properties** and the tab **VistaExt**, next to **Compatibility**: whether VistaExt runs it, the Windows version it is told, and its other settings.
- **The icon next to the clock:** a click shows whether VistaExt is on and has the switch; a right click opens the menu: the Windows version programs are told (Windows 10 at first), error reports, the log, "Show this icon when Windows starts".
- **VistaExt in the Start menu:** the same switch (also in Safe Mode), and the settings of a single program or folder.
- **Turning it off** takes it out of Windows without a restart. Programs that are running keep it until they are closed.
- **Safe Mode:** VistaExt does nothing there, and Windows does not need it to start. From a command prompt: `"%ProgramFiles%\VistaExt\vxauto.exe" /disable`.
- **Uninstalling** (Start menu or Programs and Features) removes everything it installed. Your programs stay; those made for newer Windows stop starting.

**When something goes wrong.** When a setup or program VistaExt runs crashes, cannot start or ends with an error, the service saves a report in `%ProgramData%\VistaExt Diagnostics\errors`: what happened in plain words, what to do, the messages it showed, what it asked for in vain, its logs and a crash dump. A tip next to the clock says so. Nothing is ever sent. The menu turns it off. *Save diagnostics* makes a snapshot of the whole PC's state in the same folder; crash dumps can contain what a program had open, so look through it before you pass it on.

## Installing programs with VistaExt

1. **First, Microsoft's updates.** Most current programs need some updates and runtimes that a freshly installed Vista, 7, 8 or 8.1 lacks. The last page of VistaExt's setup lists the ones this PC is missing, with links to Microsoft. You can see the list again later: open VistaExt from the Start menu, click **More options**, then **Missing updates**. Install them in the order shown and restart when asked. The most important ones:
   - the Universal C Runtime (KB2999226, or KB3118401 on 7 and 8.1): without it many programs say "could not start" or "api-ms-win-crt-... is missing";
   - on Vista, the Platform Update (KB971644): browsers, Discord, Spotify and other programs built on Chromium do not start without it;
   - on 7 and 8, the shader compiler (KB4019990): without it some windows stay black;
   - on 8.1, the "Update" KB2919355 (with KB2919442 before it), which the list does not name but the other updates need;
   - the Visual C++ runtimes (2005 to 2022, 32-bit and on 64-bit Windows also 64-bit) and .NET Framework.

   [docs/UPDATES.md](docs/UPDATES.md) is the full list for each Windows: what, in which order, and where to download it.
2. **Download the program's setup into your Downloads folder** (or onto the Desktop) and start it as usual. VistaExt looks at it the moment it arrives. A setup on a USB stick, a DVD or another drive is not watched: copy it to Downloads first, or right-click it and choose **Open with VistaExt**.
3. **If the setup says your Windows is too old**, close it. If the icon next to the clock then says **"Start it again"**, do that: VistaExt now tells the setup the newer Windows. If no such tip appears, right-click the setup and choose **Open with VistaExt**.
4. **If the program does not start the first time** right after the setup, start it again. VistaExt sets up a new program a few seconds after its files are written; a start before that fails once.
5. **For an `.msi` package**, double-click it. Do not run it with `msiexec` from a command prompt: then VistaExt does not see it.
6. **If a program still fails**, look at the tip next to the clock and at the error report it names (in `%ProgramData%\VistaExt Diagnostics\errors`): it says in plain words what was missing and what to do. Then try **Open with VistaExt**, or another Windows version in the program's **Properties**, tab **VistaExt**. Windows 10, the default, works with more programs than Windows 11.

[KNOWN_RISKS.md](KNOWN_RISKS.md) §0 lists the install problems known so far and what to do about each; §7 and §11 list the programs that were tried. Every other program is untested.

## How it works

| Part | What it does |
|---|---|
| **The service** `vxauto` | Watches the folders where programs and setups appear, and looks at what is new: its header, and every function it and the DLLs it loads at start need, against this PC's own DLLs. If something is missing, it registers the program. It leaves alone what belongs to Windows, what runs by itself, games and programs with an anti-cheat system, and what the user undid. In users' folders it works with that user's rights. It also does the switching on and off and writes the error reports. |
| **Registered programs** | Have an entry under *Image File Execution Options*, so that Windows loads `vxload.dll` into them before anything else (Microsoft's Application Verifier works this way). The entry goes by file name; `vxload` then checks the full path. |
| **`vxload.dll`** | Points the program's imports, and those of every DLL that is not Windows' own, at VistaExt's DLLs while they load. In memory only: files and their signatures stay as they are. |
| **The companion DLLs** `kernelvx`, `uservx`, `advapivx`, … | One for each Windows DLL with gaps. They have the functions this Windows lacks and pass everything else on to Windows itself. |
| **`vxapi.dll`** | All API sets (`api-ms-win-…`) in one file. |
| **DLLs Windows does not have** | `combase`, `shcore`, `d3d12`, `dcomp`, Vista's `kernelbase` and `bcryptprimitives`, under names of VistaExt's own, so that only programs it runs find them. |
| **`vxrun.exe`** | Windows refuses to start a program whose header asks for a newer Windows. For such a program it starts `vxrun` (a `Debugger` entry), which starts the real one with everything it was given and ends with its exit code. Programs VistaExt runs start such programs themselves. |
| **The told version** | The same everywhere: `GetVersionEx`, `RtlGetVersion`, `VerifyVersionInfo`, the registry, WMI, the file version of `kernel32`. For all programs together, or for one program or folder. |
| **`secvx.dll`** | Vista has no TLS 1.2. Programs VistaExt runs get it from here (BearSSL); the server's certificate is still checked by Windows. |
| **`msifix`** | Double-clicking an `.msi` goes through it. A package that refuses this Windows is installed from a corrected copy, kept in `ProgramData\VistaExt\Packages` because Windows Installer needs it for repairs. |
| **The crash window** `vxwatch.exe` | Says in plain words what happened and starts the program again, told another version if you like. |
| **Driver safeguard** | A program told another version may not install a driver that Windows loads while starting. |
| **WebView2** | `vx-webview2-setup.cmd` sets up an extracted *Fixed Version* runtime for programs that need one. |

No Windows process loads VistaExt, and nothing it installs has the name of a DLL Windows could have. [docs/LAYOUT.md](docs/LAYOUT.md) says which file does what and how the builds differ; [docs/REBUILD.md](docs/REBUILD.md) why it is built this way.

## Building (on Linux)

Needs `clang`, `lld`, `llvm-nm`, `llvm-windres`, `llvm-dlltool`, `python3` and Wine's headers and import libraries (`/usr/include/wine`, `/usr/lib/wine/*-windows`). No CRT is linked.

```bash
./build.sh
```

```bash
./package.sh
```

Output: six builds (`out/vista-x64`, `-x86`, `out/win7-…`, `out/win8-…`), and `package.sh` makes the release from them: `out/dist/VistaExtSetup.exe` and `out/dist/VistaExt.zip`.

`tools/gen.py` writes each DLL's `.def`, per build. It turns every compiled `vx_Name` function into the export `Name`. The name lists come from Wine's builds of the DLLs, One-Core-API's API-set specs (`third_party/oca-apisets`), and the real Vista, 7 and 8 DLLs' names and export numbers (`third_party/winexports`). Each build forwards only names its Windows has, and keeps that Windows' export numbers, so programs importing by number get the same function as without VistaExt.

## Tests

### Under Wine

```bash
tests/run_wine.sh
```

```bash
tests/run_msi.sh
```

`run_wine.sh` builds a fake "Vista" system folder (Wine's kernel32/user32 with every VistaExt function removed) and a test program that imports functions of newer Windows. For both architectures it checks that:

- the program fails to load without VistaExt
- with it, all checks pass (Wine has no Application Verifier, so there `vxpatch /rewrite`, kept for this test only, writes the names into the file)
- the Windows 10, 7 and folder-wide 8.1 settings are reported correctly
- the WebView2 runtime folder reaches the program
- `/undo` restores the original

It also runs two tests of single parts, which work alone too: `tests/path/run.sh` compares the `PathCch*` functions with 27,323 recorded answers of Windows 8's own DLL, and `tests/lookup/run.sh` checks the name lookups that don't wait (`GetAddrInfoExW`).

Some checks need a display. `gamescope --backend headless -- tests/run_wine.sh` gives them one that you don't see.

`run_msi.sh` builds a package that requires Windows 8.1, 10 and Installer 5.0, then checks `msifix` as on Vista and as on 7.

Wine is not Vista: its fake "Vista" lacks every function VistaExt wraps, and Wine's `msi.dll` drops replaced streams, so the virtual-machine tests below are the real check.

### On real Windows Vista, 7 and 8 (virtual machines)

**VM commands run only when asked for:** `SKIP_VM_TESTS=false tests/vm/vm.sh test <vm>`. Without it, every command that would boot a VM prints "SKIPPED". `VX_VM_ONLY=reports` tests only the error reports and the right-click menus.

`tests/vm/vm.sh` installs Windows unattended from your own installation disc into a QEMU/KVM virtual machine, once per Windows version. Each test run then boots a throw-away copy with a test CD, and Windows runs the whole cycle by itself: `install.cmd`, the tests, `uninstall.cmd`, then it shuts down. The results are copied back and printed. The VMs have no network, run as a 30-day trial without a product key, and log on as Administrator with a blank password: they are for testing only.

```bash
tests/vm/vm.sh install vista64 <Vista SP2 x64 DVD>.iso "Windows Vista ULTIMATE"
```

```bash
tests/vm/vm.sh test vista64
```

The install takes about 10 minutes with KVM; a test run takes about 3. Use `x86` as a fourth argument for a 32-bit disc. The edition is the image name on the disc (`Windows 7 ULTIMATE`, `Windows Vista BUSINESS`, ...). Needs `qemu-system-x86_64` with KVM, `genisoimage`, `mtools`, `dosfstools` and ImageMagick; run `./build.sh`, `./package.sh` and `tests/run_wine.sh` first. Results are in `out/vm/<name>/results`, including a picture of VistaExt Center (`center.png`). While a VM runs, its screen is on VNC at `127.0.0.1` (the port is printed).

In each VM, `tests/vm/run.cmd` checks, for 64- and 32-bit programs:

- installing: what is added, what is left alone, installing again over it
- the test program: Windows refuses it without VistaExt; with it every check passes, the file is unchanged, and a program of the same name elsewhere is left alone
- programs made for a newer Windows, started in every way (Explorer, a command prompt, a service, each other, with and without full rights)
- the told version everywhere a program can ask; `vxpatch`, its settings, undo
- setups saved to Downloads, the helpers they unpack and start, setups that refuse this Windows, driver packages, Microsoft's own
- the tray icon, the window, the right-click menus (opened and read), the crash window, the error reports
- on and off, also interrupted and in Safe Mode
- `msifix` with Windows Installer itself
- uninstalling, with programs running and with a restart

Results for the build after Beta 1.7 (commit 7e4b52b, 2026-12-12, not released yet): Vista SP2 x86 330/330 and x64 451/451, Windows 7 SP1 x86 328/328 and x64 449/449, Windows 8 x86 321/321 and x64 442/442, Windows 8.1 x86 319/319 and x64 440/440. Results for Beta 1.7 itself (2026-12-12): Vista SP2 x86 327/327 and x64 448/448, Windows 7 SP1 x86 325/325 and x64 446/446, Windows 8 x86 318/318 and x64 439/439, Windows 8.1 x86 316/316 and x64 437/437 ([pictures](docs/screenshots/tests/)). Earlier results (branch `overnight-2026-12-04`, 2026-12-05): Vista SP2 x64 448/448, Vista SP2 x86 327/327, Windows 7 SP1 x64 446/446, Windows 7 SP1 x86 325/325, Windows 8 x64 439/439; uninstalling with a restart and updating from Beta 1.4 pass on Vista x64 (2026-12-04 night build; Windows 7 x64 also). Beta 1.4 (2026-12-03): Vista x64 388/388, Vista x86 286/286, 7 x64 386/386, 7 x86 284/284, 8 x64 381/381, uninstalling on all five, updating from Beta 1.3 on all five and from Beta 1.1 on Vista x86 and 7 x86. That includes the in-memory mode, the crash window, the performance measurements, the global version through every API, the registry and WMI, setups in Downloads and their helpers, the on/off switch and Safe Mode (Windows restarts twice). The 64-bit VMs have Microsoft's C runtime update installed, as users have it.

### Real programs

```bash
tests/vm/vm.sh apps win7x64
```

Boots a VM with network access and a CD made from `out/apps` (programs you downloaded and unpacked yourself; see `tests/vm/apps.cmd` for the layout). It installs Microsoft's C runtime update (and on Vista KB971512) from `out/apps/dl/prereq/*.msu`, restarting once if needed, then installs VistaExt with `VistaExtSetup.exe /quiet`. Each program is started twice: set up with plain `vxpatch` from `C:\Apps`, and copied into Program Files with no step at all, so only the VistaExt service acts. It takes a screenshot after a minute and records whether the program still runs; at the end it uninstalls with `VistaExtSetup.exe /uninstall /quiet` and checks that everything is gone. `VX_APPS="brave discord"` limits the run. Each start goes through `tests/vm/vxdbg.exe`, a small debugger that reports crashes (module + offset), exit codes and debug output, and `VX_TRACE=1` makes VistaExt report each replacement function a program calls and every function it looks up with `GetProcAddress`. `tools/gapscan.py <out.json> <name>=<program folder>` lists what a program's files import that Vista, 7 and 8 lack, and whether VistaExt has it, from copies of the real system folders in `out/apps/sys`.

Microsoft Edge comes as Microsoft's offline MSI for businesses (`MicrosoftEdgeEnterpriseX64.msi` / `X86.msi` from Microsoft's Edge download page). `tools/unpack-omaha-msi.sh <msi> out/apps/x/edge-x64` (and `edge-x86`) unpacks it into the folder layout Edge's own setup installs, without running anything: the MSI holds Edge Update's installer, whose payload is LZMA with 7-Zip's BCJ2 filter (`tools/bcj2dec.c` undoes it), which holds Edge's setup, which holds the browser. `VX_APPS=setups tests/vm/vm.sh apps <vm>` installs VistaExt with its wizard on the VM's keyboard, then runs the real Spotify, Discord and Steam setups from Downloads (from `out/apps/dl`) and uninstalls them from Programs and Features; results in KNOWN_RISKS.md §11. `VX_APPS=edge tests/vm/vm.sh apps <vm>` then starts Edge on its own pages (settings, favorites, history: its WebUI 2.0 interface). In the test VMs only, Edge's policies switch off its first-run pages, sign-in, sync and default-browser question.

### Keeping test VMs ready

```bash
tests/vm/vm.sh prepare win7x64
```

Once per VM: installs Microsoft's updates from `out/apps/dl/prereq` and keeps the disk as `prepared.qcow2`. Every later run starts from it, so no run has to install the updates and restart first (`VX_VM_CLEAN=1` starts from the bare `base.qcow2`). The disk of the last run stays as `run.qcow2` until the next run (`VX_VM_KEEP=0` deletes it), for a look afterwards.

### Performance

`tests/vm/vxbench.c` runs as part of `vm.sh test` (or alone: `VX_VM_ONLY=bench tests/vm/vm.sh test <vm>`). It measures the same operations on plain Windows and with VistaExt: process start, heap, locks, threads, `LoadLibrary`, `GetProcAddress`, shared memory, and VistaExt's own `WaitOnAddress` (next to the earlier design, in the same run) and precise clock. `KNOWN_RISKS.md` §8 has the numbers.

### Video playback

```bash
tests/vm/vm.sh video win7x64
```

Brave and Firefox (from `out/apps`; `VX_VIDEO_APPS="brave firefox edge"` picks others) each open `tests/vm/video.html` with nothing but its URL on the command line. The page comes from `tests/vm/videoserve.py` on the host. It plays a 4K YouTube video through YouTube's public embed API, laid out at 3840x2160 so that YouTube itself picks 2160p if the browser keeps up. It measures the quality played, video seconds per wall-clock second, stalls and the page's own frame rate, and sends the results back. Nothing in it is specific to one browser: any browser, in a VM or on a real PC, can open the same page. The VM records the CPU load, and any crash VistaExt's crash window reports. Results: `out/vm/<name>/results/video`.

The test CD also works on its own, for another VM program or a spare PC: `tests/vm/vm.sh testcd` writes `out/vm/test.iso`; insert it and run `\vxvm\run.cmd` as administrator. It installs and removes VistaExt, and puts the results in a folder on the desktop.

## Known limits

- **See [KNOWN_RISKS.md](KNOWN_RISKS.md)** for the full list: blind spots, integration conflicts, backward-compatibility and security risks, and what each test does and does not cover.
- **Coverage is what's listed.** It adds several hundred functions. Big frameworks (recent Chromium/Electron, .NET 8+, Qt 6) may need more; `vxpatch /check` and the VistaExt window list what's still missing.
- **Extra start-up options** reach programs that read their command line through `GetCommandLine` in their own code, which includes Chromium, Electron and statically linked programs. Programs built with the shared C runtime (`ucrtbase.dll`, `msvcrt.dll`) get `argv` from the runtime, which reads the command line itself, so they don't see the extra options.
- **Some features are stubbed:** touch, pointer and gesture input; per-monitor DPI (Vista has one DPI); display configuration APIs; Windows Runtime classes (`RoGetActivationFactory` returns "class not registered"); `CreatePseudoConsole`. Programs are told the feature isn't available.
- **Protections this Windows can't give are refused, not faked:** process mitigation policies other than DEP (`SetProcessMitigationPolicy` fails with `ERROR_NOT_SUPPORTED`), and on Vista keeping a window out of screen captures (`SetWindowDisplayAffinity`). A program must not believe it is protected when it is not; one that insists on the protection stops, as it would on this Windows without VistaExt.
- **WebView2:** Microsoft's newest runtimes need Windows 10. VistaExt can point programs at a Fixed Version runtime, but whether runtime 109 starts on Vista has not been tested, and programs built with a newer WebView2 SDK may insist on a newer runtime. Supplying the runtime is up to you (it isn't redistributed here).
- **Custom actions inside MSI packages:** `msifix` changes the DLLs stored in its own copy of the package; this is verified with Windows Installer on Vista, 7, 8 and 8.1 (the VM suites). Script custom actions are not changed. The program files the package installs are not changed either: the VistaExt service looks at them like any other new program.
- **No program file is changed** (since 1.5), so signatures stay valid. Only the DLLs inside VistaExt's own copy of an `.msi` package are changed, as above.

## License

GPL-2.0-or-later (see `LICENSE.txt`). The API-set name lists come from One-Core-API-Source (GPL-2.0). `secvx.dll` for Vista contains BearSSL by Thomas Pornin (MIT licence, `third_party/bearssl/LICENSE.txt`).
