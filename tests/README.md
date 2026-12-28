# Testing VistaExt

This folder lives on the **`testing`** branch only. The main branch holds
VistaExt itself; this branch is the main branch plus every test, the test
VMs' scripts, the hardware test kit and the analysis tools. It is brought up
to date with each change (`tests/sync-testing-branch.sh`).

There are four levels. Each finds what the one before cannot:

| Level | Where | How long | What it proves |
|---|---|---|---|
| 1. Wine suite | Linux, no Windows | 20–30 min | the mechanics: imports rewritten, functions answer, files placed, the service's decisions |
| 2. VM suite | QEMU/KVM, your own Windows discs | 3–10 min per VM | real Vista/7/8/8.1 loaders, services, Safe Mode, setups, about 450 checks per VM |
| 3. Hardware kit | a real PC with VistaExt installed | 1 hour to days | real drivers, GPUs, updates, your installed programs, leaks over hours |
| 4. Real programs | VMs or PCs, with network | as long as it takes | OBS, Discord, browsers... start and work |

Wine passes some things real Windows fails (Wine has functions Vista lacks,
and reports Windows 10 unless told `winecfg -v vista`). A change is done when
level 1 passes; it is *verified* only by level 2 or 3.

## What you need (Linux host)

`clang`, `lld`, `llvm-dlltool`, `llvm-windres`, Wine with its development
headers (`/usr/include/wine`, `/usr/lib/wine/*-windows`), `python3`,
`gamescope` (a display nobody sees), `zip`, `genisoimage`; for VMs
`qemu-system-x86_64` with KVM, ImageMagick (`magick`) for screenshots.
Build first: `./build.sh && ./package.sh`.

## 1. The Wine suite

```
gamescope --backend headless -- tests/run_wine.sh     # everything, ~160 checks
gamescope --backend headless -- tests/run_msi.sh      # .msi installs through msifix
tests/run_vxload.sh                                    # vxload's start, every build
```

`run_wine.sh` builds a fake "Vista" system folder (Wine's DLLs with every
VistaExt function removed) and runs `tests/vxtest.c` against it, then every
feature test. Each feature has its own folder and works alone, for example:

- `tests/refusal/run.sh`: programs that say "this Windows is too old"
- `tests/runtimes/run.sh`: Microsoft's newest runtimes for Vista (`vxctl runtimes`)
- `tests/update/run.sh`: the Check for updates button
- `tests/games/run.sh`: the warning about games with an anti-cheat, with made-up games: which are known, the warning, "Close the game", "Don't warn me again"
- `tests/store/run.sh`: "Get a Store app" (vxstore.exe and the window) against a small Store catalog and winget list, good and damaged (`server.py`)
- `tests/userfolder/run.sh`: user-registered folders override exclusions
- `tests/d2d/run.sh`: Direct2D without a 3D driver, its newer functions, WIC's newer class (VM case `d2d.cmd`)
- `tests/avx/run.sh`: AVX in software against this PC's processor, which needs AVX2, FMA and F16C (VM case `avx.cmd`)
- `tests/listsort/run.sh`, `tests/lookup/run.sh`, `tests/path/run.sh`
- `tests/sxs/run.sh`: `vxpatch /check` finds DLLs in side-by-side assemblies
  (Windows' WinSxS, a program's own version folder) and still reports one
  that is nowhere
- `tests/cpufeat/run.sh`: what an error report says about the processor: a
  processor with AVX on Vista (which cannot use it) is not "a processor
  without AVX"
- `tests/hw/run.sh`: the hardware kit's helper; that it imports nothing a
  plain Vista lacks (`tests/hw/vistaimports.py`: it runs without VistaExt);
  that the kit's batch files put no path into a `( )` block as `%VAR%`
  (`tests/hw/cmdblocks.py`: a folder "VistaExtTestKit (1)" closed the window
  at once); `RUN-TESTS.cmd` run from such a folder; the kit stopping with a
  message when its helper cannot run
- `tests/package/run.sh`: every file for System32/SysWOW64 carries the
  `VistaExt-owned-file` marker (without it an update leaves the old file)
- `tests/install/run.sh`: the real `install.cmd` and `uninstall.cmd` in a
  throwaway Wine prefix that reports Vista SP2. Wine's `fc` and `findstr`
  cannot do what they need (under Wine every update would remove all files),
  so the test puts small stand-ins (`fc.c`, `findstr.c`) next to a copy of
  the release folder

Rules for new tests: write the test first and watch it fail; after it
passes, break the code on purpose once (a "mutation") and make sure the test
catches it; a test whose program fails to compile must FAIL, never run an old
binary.

Some parts have a script of their own, called by `run_wine.sh` and quick to run alone:

| Script | Checks |
|---|---|
| `tests/msix/run.sh` | `.msix`/`.appx` packages and bundles, good, damaged and hostile (made by `make.py`); `VX_MSIX=<file>` adds a real one; `mutate.sh`: deliberate faults |
| `tests/xaudio2/run.sh` | XAudio2 on a sound device in the test's own memory (nothing is heard) |
| `tests/backport/run.sh [section...]` | the functions added from newer Windows; `bpmain.c` lists the sections |
| `tests/lacking/run.sh` | a program that imports a function nobody has starts, and is told "not supported" |
| `tests/ownicu/run.sh` | A program's own `icuuc.dll` is used, unless it is Windows 10's, which only points to `icu.dll` |
| `tests/d3d12/run.sh`, `tests/owndx/run.sh` | Direct3D 12 is not claimed without one that works; a game's own graphics DLLs are used |
| `tests/runtimes/prereq.sh` | the "Missing updates" list |
| `tests/avx/run.sh` | AVX in software |
| `tests/avx` loops (`plain.h`) | the ordinary instructions between AVX ones |
| `tests/clock/run.sh` | the fast counter against a made-up timer: steps, sleep, several threads |
| `tests/tls/run.sh` | `src/secvx/tls.c` against a server in the same process: closed by the server, no TLS, order of ciphers, sessions |
| `tests/copy/run.sh` | copying and filling memory: every length and alignment, overlaps |
| `tests/msix/unpack.sh` | unpacking against zlib, damaged data |
| `tests/deploy/run.sh` | Windows' package manager, `Uri`, a package's signature, starting by a package's name |

Under `gamescope --backend headless --` none of them shows a window.

## 2. The VM suite

`tests/vm/vm.sh` installs Windows from your own discs into QEMU/KVM once per
version, keeps an updated image, and boots a throw-away copy for every run.
VM commands only run with `SKIP_VM_TESTS=false`.

```
SKIP_VM_TESTS=false tests/vm/vm.sh install vista64 <Vista SP2 x64>.iso "Windows Vista ULTIMATE"
SKIP_VM_TESTS=false tests/vm/vm.sh prepare vista64     # Microsoft's updates, once
SKIP_VM_TESTS=false tests/vm/vm.sh test vista64        # the whole suite
SKIP_VM_TESTS=false VX_VM_ONLY=reports tests/vm/vm.sh test win7x64   # one part
SKIP_VM_TESTS=false tests/vm/vm.sh apps win7x64        # real programs from out/apps
SKIP_VM_TESTS=false tests/vm/vm.sh video win7x64       # 4K video in browsers
SKIP_VM_TESTS=false tests/vm/vm.sh perf win7x64        # a slow PC
tests/vm/vm.sh shot win7x64                            # screenshot of a running VM
```

VM names: `vista32 vista64 win7x86 win7x64 win8x86 win8x64 win81x86 win81x64`;
all eight can run at once on a big host. Results: `out/vm/<vm>/results/`
(`results.txt` has every PASS/FAIL), screenshots in `shots/`.
`VX_VM_ONLY` picks one part: `reports menus bench ten setups diag mitig
shellx watch uninst upgrade`. The suite itself is `tests/vm/run.cmd`; the
programs it runs are `tests/vm/*.c` (built by `vm.sh`).

Before a VM run: `./build.sh`, `./package.sh`, then the Wine suite (vm.sh
takes `vxtest.exe` from it and refuses a stale one).

### Real programs and special cases, before a release

Each file in `tests/vm/cases/` says at its top what it checks and how to start it (`vm.sh run <vm> <case> [files]`).
Besides the full suite on all eight, a release needs these:

| Case | VMs | Checks |
|---|---|---|
| `regress.cmd` | vista64, win7x64 | real Brave and Spotify: windows there, no web process crashed |
| `steam-user.cmd` | vista64, win7x64, win81x64 | real Steam in a real account (`limited.exe` only imitates one: Steam's Chromium 109 fails with that on 7 even without VistaExt) |
| `startup.cmd` | vista64 | a browser started in the first minute after sign-in |
| `dllplace.cmd` | the 64-bit ones | Windows' own DLLs stay at their places (six restarts: `VX_VM_TIMEOUT=1800`) |
| `shutdown.cmd` | vista64 | Windows shuts down with web processes open |
| `sandbox.cmd` | all | Chromium's sandbox is on and holds |
| `mfwait.cmd` | vista64, win7x64, win81x64 | waiting work items, as Windows 8.1's own |
| `sharex.cmd` | the 64-bit ones | ShareX: its setup, three pictures of the screen, a second start (`VX_VM_NET=1 VX_VM_MEM=6144`) |
| `sharex-steam.cmd` | the 64-bit ones | ShareX 21 as Steam puts it on the disk: its window, three pictures, the same process afterwards, no error reports, a second start (`VX_VM_NET=1 VX_VM_MEM=6144`) |
| `dotnet.cmd` | the 64-bit ones | exceptions and COM in .NET 8, 9 and 10 programs (`tests/vm/dotnet`, built with `dotnet publish`) |
| `private.cmd` | any | private data in logs and reports: an older VistaExt writes them, the new one cleans them and writes none |
| `store.cmd` | any, with the network | "Get a Store app" by hand: the live Store, VLC, its setup. Which Store programs install and open: `setups.cmd` with `store:` and `winget:` in its list |
| `msix.cmd` | the 64-bit ones, vista32 | Windows 10 packages, good and forged; Claude's own |
| `claudesetup.cmd` | the 64-bit ones | Claude's own setup from the download to its window (network) |
| `counter.cmd` | vista32, vista64, win7x64 | the fast counter against Windows' own; `VX_VM_CPU=host,migratable=no,+invtsc`, or the VM hides the processor's constant counter |
| `lacking.cmd` | all | a program that imports a function nobody has starts |
| `tlslocal.cmd` | 64-bit, win81x86 | long TLS transfers with VistaExt's TLS |
| `ws.cmd` | vista32, win7x86 | WebSockets |
| `steam-service.cmd` | vista64 | the question about Steam's service: asked, answered, not asked again |
| `opencode.cmd` | vista64, win7x64 | opencode's command line with the real screen; types "hi" and photographs the answer (network, `opbase` = the "baseline" build) |
| `opwin.cmd`, `opdesk.cmd` | vista64, win7x64 | opencode's desktop app: started from a folder and asked "hi"; installed from Downloads |
| `opprobe.cmd` | vista64, win7x64 | what a program made with Bun does at start, one step at a time (`opprobe.js` as `opprobe\p.js`) |
| `backport.cmd` with `memory vt` in `cd\sections.txt` | all | Windows 10's screen codes in the command window |
| `apps.cmd`, `setups.cmd` | the 64-bit ones | a folder of programs, or of their installers, with a `list.txt`: installed, started, a picture and the texts of the windows. Look at the pictures: a window that hangs or shows an error counts as a window |
| `ffinst.cmd` | the 64-bit ones, vista32 | Mozilla's installers, online and full, from Downloads (network) |
| `upx.cmd` | vista64, win7x64 | programs packed with UPX (Rufus) |
| `marked.cmd` | vista32, vista64 | downloaded, signed setups: VistaExt asks and opens them; changed ones stay refused, unsigned ones get Vista's question (`src/vxtray/marked.c`) |
| `games.cmd` | any | the warning about games with an anti-cheat (`tests/games/gamestest.c`), and its pictures |
| `mta157.cmd` | vista32, vista64 | Multi Theft Auto 1.5.7 (its makers' last for XP and Vista) without VistaExt, then beside it |
| `anticheat.cmd` | vista64, win7x86 | a program that stops inside a (made-up) anti-cheat: the report and the crash window say so and advise no other version (`tests/vm/gamestop.c`) |
| `hang.cmd` | vista64 | a program whose window does not answer: where every thread stands, who has the loader's lock and what that one waits for (`tests/hw/vxhang.c`) |
| `trustlock.cmd` | vista64, win7x64 | signatures checked while a DLL is loaded and on another thread at once: Windows alone stands still on Vista and 7, with VistaExt it goes on |
| `pipe.cmd` | any | who may ask the service for what |
| `looks.cmd` | any | a picture of each window of VistaExt |
| `gdipstart.cmd` | vista32, vista64 | GDI+ 1.1 for a program that links to it |
| `ocinst.cmd`, `ocport.cmd` | vista64, win7x64 | opencode's setup from Downloads; its desktop app opened again after it was closed or ended |
| `conlist.cmd`, `bunport.cmd`, `bunquit.cmd`, `pwsh.cmd` | 64-bit | programs in a command window that start others; Bun's servers and its end; PowerShell 7 |

## 3. The hardware kit: hours of testing on a real PC

```
tests/vm/vm.sh kit          # -> out/dist/VistaExtTestKit.zip (needs no VM)
```

On the PC (VistaExt installed): unpack the zip, right-click `RUN-TESTS.cmd`,
"Run as administrator", choose the hours. It never installs or removes
VistaExt and changes none of the user's settings. The kit's own guide is
`tests/hw/README.txt` (in the zip as `README.txt`). What it does, in order:

1. **The PC:** Windows, updates installed and missing (`vxhwcheck updates`,
   the same list as the VistaExt window), hardware (`wmic`), drivers,
   `dxdiag`, services, and ~100 DLLs modern programs look for with their
   versions (`vxhwcheck dlls`).
2. **VistaExt:** `vxctl status/list/runtimes/logs`, registry, service, its
   files against the kit's build by SHA-256 (`vxhwcheck files`, only what
   Setup installs on that PC: `manifest-this-pc.txt`), and
   `vx-diagnostics.cmd`. Then the kit's own folder is taken back from
   VistaExt (`vxpatch /undo`, see `kit-undo.txt`): the service registers its
   test programs as soon as the kit is unzipped, which the suite's `/undo`
   checks would otherwise see.
3. **The suite** in "installed" mode (`run.cmd <kit> installed <folder>`):
   API sets, per-architecture programs, in-memory mode, Windows 10 headers,
   performance. Nothing installed or removed.
4. **Programs on the PC:** OBS, Discord, browsers, VS Code... checked with
   `vxpatch /check` (what they and their DLLs import that this Windows
   lacks). Not started.
5. **Programs to start:** `apps.txt` and the kit's `apps` folder, each run
   for a minute by `vxhwcheck app` (windows, memory, handles, children,
   crash or exit code), then closed.
6. **Soak:** until the hours are up, round after round: `vxtest` and
   `apitest` (64- and 32-bit) with VistaExt, the service, memory/handles of
   VistaExt's programs (`vxhwcheck stats`, for leaks), every program of step
   5, new crash events.

Everything lands in `VistaExt test <PC> <date>\` (`SUMMARY.txt` first).
That folder, zipped, is what to send for bug fixes.

### Automating it on hardware

- **Unattended:** `RUN-TESTS.cmd /hours 8 /yes /out \\server\share\vx`.
- **Nightly:** a scheduled task (see `tests/hw/README.txt`):
  `schtasks /create /tn "VistaExt test" /sc daily /st 23:00 /rl highest ...`
- **Many PCs:** the same `/out` share for all; each folder has the PC's name.
- **Remote control:** `tests/pc/` makes a spare Vista/7/8 PC reachable over
  SSH from the Linux host (Bitvise SSH Server, a test account): copy the kit
  over, start `RUN-TESTS.cmd /hours N /yes /out C:\vxresults` with
  `schtasks /run`, and fetch the folder back when `progress.txt` says it is
  done. `tests/pc/README.txt` has the steps.
- **A fresh PC every time:** the VM suite (level 2) is that; on hardware,
  `vxvm\run.cmd` from the kit installs, tests and removes VistaExt (only
  where VistaExt is not installed).

### Adding a check to the kit

- A new test program: add it to `build_tools` in `tests/vm/vm.sh` and to a
  section of `tests/vm/run.cmd`; sections called from `:installed_run` run
  in the kit, so they must not change the user's settings or remove anything.
- A new kind of measurement: a command in `tests/hw/vxhwcheck.c`, a test of
  it in `tests/hw/run.sh`, a step in `tests/hw/RUN-TESTS.cmd`.
- In the kit's batch files, inside `( ... )` use `!VAR!`, not `%VAR%`, for
  anything that can hold a path; the helper may import only what Vista has.
- Then `tests/vm/vm.sh kit` and try the zip on a real PC.

## 4. Analysis tools

In `tools/` on this branch (the main branch keeps only what builds VistaExt):

- `gapscan.py`, `gaprank.py`, `rescan.sh`: import tables of real programs
  against each Windows, ranked by how many programs a missing function blocks
- `apicheck.py`: every forwarder checked against real Windows files
- `overlaps.py`: VistaExt functions that replace one the Windows has itself
- `apisetseen.py`, `startcheck.py`, `traceparse.py`, `perfcompare.py`
- `getdeps.py`, `mscatalog.py`: Microsoft downloads for the test VMs
- `unpack-omaha-msi.sh`, `bcj2dec.c`: unpack Edge's offline .msi for `vm.sh apps`

## Keeping this branch up to date

Development happens on the main working branch with the tests next to it
(ignored there through `.git/info/exclude`). After a change:

```
tests/sync-testing-branch.sh        # merge the main branch in, copy the tests, push
PUSH=0 tests/sync-testing-branch.sh # the same without pushing
```
