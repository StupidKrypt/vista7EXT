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
- **What a program needs, and what is missing:** right-click its folder and choose **What does it use? (VistaExt)** (on a program: hold Shift; or open VistaExt and click the link under the program's settings). VistaExt looks at every file, starts none, and saves a list where you want it: each function, DLL and class of Windows it uses, whether at start, when needed or by name, what that is for, and who has it: this Windows, VistaExt, or no one. Beside the text lies the same as a table (`.csv`). It says what the files ask for; it cannot see what is packed or encrypted in them, nor COM objects asked for by number.
- **What VistaExt lacks:** the link next to it saves every documented function of Windows that this PC does not have, with VistaExt too. From a command prompt: `vxctl uses <program or folder> [list.txt]` and `vxctl lacks [list.txt]`.
- **The icon next to the clock:** a click shows whether VistaExt is on and has the switch; a right click opens the menu: the Windows version programs are told (Windows 10 at first), error reports, copying them to a USB drive or a folder by itself, the log, "Show this icon when Windows starts".
- **VistaExt in the Start menu:** the same switch (also in Safe Mode), and the settings of a single program or folder.
- **Turning it off** takes it out of Windows without a restart. Programs that are running keep it until they are closed.
- **Safe Mode:** VistaExt does nothing there, and Windows does not need it to start. From a command prompt: `"%ProgramFiles%\VistaExt\vxauto.exe" /disable`.
- **Uninstalling** (Start menu or Programs and Features) removes everything it installed. Your programs stay; those made for newer Windows stop starting.

**When something goes wrong.** When a setup or program VistaExt runs crashes, cannot start or ends with an error, the service saves a report in `%ProgramData%\VistaExt Diagnostics\errors`: what happened in plain words, what to do, the messages it showed, what it asked for in vain, its logs and a crash dump. A tip next to the clock says so. Nothing is ever sent. The menu turns it off. *Save diagnostics* makes a snapshot of the whole PC's state in the same folder; crash dumps can contain what a program had open, so look through it before you pass it on.

## Installing programs with VistaExt

1. **First, Microsoft's updates.** Most current programs need some updates and runtimes that a freshly installed Vista, 7, 8 or 8.1 lacks. The last page of VistaExt's setup lists the ones this PC is missing, with links to Microsoft. You can see the list again later: open VistaExt from the Start menu, click **More options**, then **Missing updates**. Install them in the order shown and restart when asked. The most important ones:
   - the Universal C Runtime (KB2999226, or KB3118401 on 7 and 8.1): without it many programs say "could not start" or "api-ms-win-crt-... is missing";
   - on Vista, the Platform Update (KB971644): browsers, Discord, Spotify and other programs built on Chromium do not start without it;
   - on Vista, Microsoft's newest Visual C++ runtime and shader compiler, which do not install there: VistaExt's setup downloads them from Microsoft for the programs it runs (about 45 MB; you can untick it);
   - on 7 and 8, the shader compiler (KB4019990): without it some windows stay black;
   - on 8.1, the "Update" KB2919355 (with KB2919442 before it), which the list does not name but the other updates need;
   - the Visual C++ runtimes (2005 to 2022, 32-bit and on 64-bit Windows also 64-bit) and .NET Framework.

   [docs/UPDATES.md](docs/UPDATES.md) is the full list for each Windows: what, in which order, and where to download it.
2. **Download the program's setup into your Downloads folder** (or onto the Desktop) and start it as usual. VistaExt looks at it the moment it arrives. A setup on a USB stick, a DVD or another drive is not watched: copy it to Downloads first, or right-click it and choose **Open with VistaExt**.
3. **If the setup says your Windows is too old**, close it. If the icon next to the clock then says **"Start it again"**, do that: VistaExt now tells the setup the newer Windows. If no such tip appears, right-click the setup and choose **Open with VistaExt**.
4. **If the program does not start the first time** right after the setup, start it again. VistaExt sets up a new program a few seconds after its files are written; a start before that fails once.
5. **For an `.msi` package**, double-click it. Do not run it with `msiexec` from a command prompt: then VistaExt does not see it.
6. **An `.msix`, `.appx`, `.msixbundle` or `.appxbundle` package** (Claude's offline installer, for example), double-click too. Windows before 10 does not know these files; VistaExt checks the signature, asks, and installs the program with its Start menu entry. Remove it in *Programs and Features*. Store apps in the narrow sense (not desktop programs) cannot run here, and VistaExt says so.
7. **A program from the Microsoft Store:** open VistaExt from the Start menu and click **Get a Store app**. Type its name or paste a link from apps.microsoft.com. The Store itself does not work here, but for many of its programs their makers offer an ordinary installer; VistaExt finds that one, checks that the download is the published file, and opens it. No Microsoft account is needed. Apps that only the Store has (made for Windows 10 itself, or paid) cannot be installed, and VistaExt says so.
8. **If a program still fails**, look at the tip next to the clock and at the error report it names (in `%ProgramData%\VistaExt Diagnostics\errors`): it says in plain words what was missing and what to do. Then try **Open with VistaExt**, or another Windows version in the program's **Properties**, tab **VistaExt**. Windows 10, the default, works with more programs than Windows 11.

[KNOWN_RISKS.md](KNOWN_RISKS.md) §0 lists the install problems known so far and what to do about each; §7 and §11 list the programs that were tried. Every other program is untested.

## How it works

| Part | What it does |
|---|---|
| **The service** `vxauto` | Watches the folders where programs and setups appear, and looks at what is new: its header, and every function it and the DLLs it loads at start need, against this PC's own DLLs. If something is missing, it registers the program. It leaves alone what belongs to Windows, what runs by itself, games and programs with an anti-cheat system, and what the user undid. In users' folders it works with that user's rights. It also does the switching on and off and writes the error reports. |
| **Registered programs** | Have an entry under *Image File Execution Options*, so that Windows loads `vxload.dll` into them before anything else (Microsoft's Application Verifier works this way). The entry goes by file name; `vxload` then checks the full path. |
| **`vxload.dll`** | Points the program's imports, and those of every DLL that is not Windows' own, at VistaExt's DLLs while they load. In memory only: files and their signatures stay as they are. |
| **The companion DLLs** `kernelvx`, `uservx`, `advapivx`, … | One for each Windows DLL with gaps. They have the functions this Windows lacks and pass everything else on to Windows itself. |
| **`vxapi.dll`** | All API sets (`api-ms-win-…`) in one file. |
| **`vxno.dll`** | Answers "not supported" for functions neither this Windows nor VistaExt has, so that a program that names one still starts. |
| **DLLs Windows does not have** | `combase`, `shcore`, `d3d12`, `dcomp`, Vista's `kernelbase` and `bcryptprimitives`, under names of VistaExt's own, so that only programs it runs find them. |
| **`vxrun.exe`** | Windows refuses to start a program whose header asks for a newer Windows. For such a program it starts `vxrun` (a `Debugger` entry), which starts the real one with everything it was given and ends with its exit code. Programs VistaExt runs start such programs themselves. |
| **The told version** | The same everywhere: `GetVersionEx`, `RtlGetVersion`, `VerifyVersionInfo`, the registry, WMI, the file version of `kernel32`. For all programs together, or for one program or folder. |
| **`secvx.dll`** | Vista has no TLS 1.2. Programs VistaExt runs get it from here (BearSSL); the server's certificate is still checked by Windows. |
| **`msifix`** | Double-clicking an `.msi` goes through it. A package that refuses this Windows is installed from a corrected copy, kept in `ProgramData\VistaExt\Packages` because Windows Installer needs it for repairs. It also installs Windows 10's packages (`.msix`, `.appx`) into `Program Files\VistaExt Apps`: only signed ones, unchanged since, by the publisher they name. |
| **`vxstore.exe`** | "Get a Store app". Asks the Store's public catalog and Microsoft's list of programs (the one its `winget` uses), and downloads from the maker's own address; a file whose SHA-256 is not the published one is deleted. It sends the words you search for and nothing about you or the PC. |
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

## Testing

### On your own PC

Install VistaExt and use your programs. If something fails, the release's
`vx-diagnostics.cmd` (in `VistaExt.zip`, and installed in VistaExt's folder)
collects what is needed for a report.

For an in-depth test on a real Vista, 7, 8 or 8.1 PC, use the **hardware
test kit** (`VistaExtTestKit.zip`): unpack it, right-click `RUN-TESTS.cmd`,
"Run as administrator", and choose how many hours. It tests the VistaExt
installed on the PC (it never installs or removes it and changes none of
your settings): Windows' updates and DLLs, VistaExt's files and service,
test programs that need functions of Windows 8 to 11, the programs you list,
and all of it again and again for hours. At the end a results folder is on
the desktop; zip it and attach it to your report. The kit's `README.txt`
explains it, including nightly runs and several PCs.

### For developers

The test suites (Wine on Linux, virtual machines, the hardware kit's
sources) and the analysis tools are on the
[`testing` branch](https://github.com/StupidKrypt/vista7EXT/tree/testing).
Its `tests/README.md` explains how to run each level.

## Known limits

- **See [KNOWN_RISKS.md](KNOWN_RISKS.md)** for the full list: blind spots, integration conflicts, backward-compatibility and security risks, and what each test does and does not cover.
- **Coverage is what's listed.** It adds several hundred functions. Big frameworks (recent Chromium/Electron, .NET 8+, Qt 6) may need more; `vxpatch /check` and the VistaExt window list what's still missing.
- **Extra start-up options** reach programs that read their command line through `GetCommandLine` in their own code, which includes Chromium, Electron and statically linked programs. Programs built with the shared C runtime (`ucrtbase.dll`, `msvcrt.dll`) get `argv` from the runtime, which reads the command line itself, so they don't see the extra options.
- **Some features are stubbed:** touch, pointer and gesture input; per-monitor DPI (Vista has one DPI); display configuration APIs; Windows Runtime classes (`RoGetActivationFactory` returns "class not registered"); `CreatePseudoConsole`. Programs are told the feature isn't available.
- **Protections this Windows can't give:** a program that asks for one of Windows 10's process protections (`SetProcessMitigationPolicy`, other than DEP) is told that it worked where this Windows does not know the protection, because many programs stop otherwise; the protection is not there, and the program runs with what this Windows has. On Vista, keeping a window out of screen captures (`SetWindowDisplayAffinity`) is refused: a window can always be captured there.
- **WebView2:** Microsoft's newest runtimes need Windows 10. VistaExt can point programs at a Fixed Version runtime, but whether runtime 109 starts on Vista has not been tested, and programs built with a newer WebView2 SDK may insist on a newer runtime. Supplying the runtime is up to you (it isn't redistributed here).
- **Custom actions inside MSI packages:** `msifix` changes the DLLs stored in its own copy of the package; this is verified with Windows Installer on Vista, 7, 8 and 8.1 (the VM suites). Script custom actions are not changed. The program files the package installs are not changed either: the VistaExt service looks at them like any other new program.
- **No program file is changed** (since 1.5), so signatures stay valid. Only the DLLs inside VistaExt's own copy of an `.msi` package are changed, as above.

## License

GPL-2.0-or-later (see `LICENSE.txt`). The API-set name lists come from One-Core-API-Source (GPL-2.0). `secvx.dll` for Vista contains BearSSL by Thomas Pornin (MIT licence, `third_party/bearssl/LICENSE.txt`). What Windows' functions are for (`winapi.txt`) comes from Microsoft's documentation (Creative Commons Attribution 4.0). [THIRD_PARTY.md](THIRD_PARTY.md) has the sources.
