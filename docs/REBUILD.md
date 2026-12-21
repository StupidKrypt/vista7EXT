# Rebuilding VistaExt's core (started 2026-12-04)

Asked for: how would this layer be built today, from scratch, knowing every bug
and workaround so far? Then rewrite whatever deserves it, core functions too.

**Status (2026-12-12):** parts 1 to 3 are done (below) and have been in every
release since Beta 1.5 (2026-12-05). Beta 1.7 added Windows 8.1 and 32-bit
Windows 8, which the steps below were not yet tested on; their suites pass
(README, "Tests").

## What the bugs so far have in common

Every entry of the review notes, KNOWN_RISKS.md and the commit messages was sorted by
its cause. Five causes account for most of the work:

1. **Program files are changed.** A program made for Windows 10 says so in its
   header, and Windows refuses to start it. VistaExt lowers that number in the
   file. From this follow: a broken signature ("unknown publisher" in the UAC
   prompt, programs that check themselves), `wintrvx` to hide that, a full copy
   of every changed program (`.vxorig`, 180 MB for an Electron program), putting
   files back (now, later, when the program is closed, at uninstall), updates
   that bring a new file, Beta 1.4's worst bug, and a second complete way of
   working ("file mode") with its own rewriting, checksums and undo.
2. **262 API-set files in System32** (per architecture), an index of them, two
   pieces of code that choose between them, and everything that has to install,
   move, count, check and remove them.
3. **Guessing what will be started.** A program has to be registered before it
   starts. The folder watch, the early look, the "watch" registrations, PREPARE
   and LOOK all serve that.
4. **Answers worked out twice.** "Does this DLL have that function", "is this in
   the Windows folder", "which companion": in `vxload`, in `patchlib`, in
   `kernelvx`, each slightly different. Each difference was a bug once.
5. **Very large files.** `vxauto.c` (3,400 lines) holds about ten jobs,
   `patchlib.c` (2,800) and `vxload.c` (2,000) several each.

## What stays, and why

- **The way in: an Application Verifier provider** registered under the
  program's name (`Image File Execution Options`). Nothing else Windows offers
  runs before a program's imports are resolved. VxKex used a launcher first and
  moved to the same mechanism ("removes many bugs and deficiencies of the
  previous architecture", release notes of 1.0.0.999).
- **One companion DLL per Windows DLL.** Functions are also imported by number,
  and the numbers of two DLLs clash, so they cannot be one DLL.
- **Nothing of Windows' is replaced; no Windows process loads VistaExt.** So:
  no hook in Explorer (VxKex patches Explorer's `CreateProcess` check from a
  browser helper object), no AppInit_DLLs, no driver, no changed "open" verb for
  programs. Microsoft's own advice on in-process extensions: "A crash or hang in
  your extension will crash or hang Explorer" (learn.microsoft.com,
  windows/win32/shell/shell-exts). `IShellExecuteHook` would be the moment
  needed, but "Windows Vista removed" it (Raymond Chen, 2008-09-10).
- **Not taken over from VxKex: handing the layer to child processes by writing
  code into them** (a jump in the child's `NtOpenKey`). It would save the
  question to the service, but needs four variants of machine code, writes
  between 32- and 64-bit processes, and looks like an attack to antivirus
  software. The question to the service costs well under a millisecond when the
  program is known.

## Part 1: program files are never changed

The version check is in `kernel32`, in the process that *starts* the program,
after `NtCreateUserProcess` has already made the new process: it compares
`SubSystemVersion` of the `SECTION_IMAGE_INFORMATION` that call returned
(attribute 6) with the version in KUSER_SHARED_DATA (disassembly of Vista's and
7's kernel32, 64-bit: one call, right after the process was made).
Measured on clean VMs (`out/night/exp1.c`, 64-bit starter; a 64-bit and a 32-bit
program whose header says 10.0):

| | Vista SP2 x64 | 7 SP1 x64 | 8 x64 |
|---|---|---|---|
| plain start | error 193 | error 193 | error 193 |
| `Debugger` value for the program | the named program is started instead: Windows looks at this **before** the check | same | same |
| answer of `NtCreateUserProcess` corrected in the starting process | **runs**, file unchanged | **runs** | **runs** |

Vista reads the 32-bit registry view for a 32-bit program's `Debugger` value, 7
and 8 have one key for both. (Geoff Chappell's pages on
`LdrOpenImageFileOptionsKey` say the same.)

So:
- **A program VistaExt runs starts another one:** `vxload` is in the starting
  process and already stands in `NtCreateUserProcess`. It corrects the answer.
- **Anything else starts it** (Explorer, the service manager, the UAC service, a
  scheduled task): the program is registered with
  `Debugger = "...\VistaExt\vxrun.exe"`. Windows starts `vxrun` with the
  program's own command line; `vxrun` starts the program with the corrected
  answer and everything it was given itself, waits, and ends with its exit code.
  Only programs with such a header get the entry. (Using `Debugger` for a
  service's program is Microsoft's own documented way to debug one.)
- **An earlier VistaExt's changed files** are put back by the update. The code
  that puts files back stays for that; everything that changes files goes, "file
  mode" included.

What has to be shown before this replaces the old way: programs with a window,
console programs (output, input, exit code, Ctrl+C), services, programs that
need administrator rights, programs that start themselves again, programs that
are waited for, taskbar grouping, focus, and the time it costs.

## Part 2: one API-set DLL

An import from any API set goes to one DLL, `vxapi.dll`, which forwards every
function of every set VistaExt knows. Checked on the generated lists: of about
2,700 names, 19 (Vista) to 26 (8) lead to two different places, and those are
the same function reached through another DLL. One real mistake came to light:
`OpenSCManagerA` of `api-ms-win-service-winsvc-l1-1-0` led to
`NotifyServiceStatusChangeA` (a slip in One-Core-API's list).

It is also what Windows does: on 7 and later, loading an API set returns the
host DLL, with everything that DLL has.

Gone with it: 262 files per architecture in System32, their index and its
builder, the two ways `vxload` looked into them, their part in install, switch,
check and uninstall. What remains is the list of set *names* (a program that asks
for a set to find out what Windows can do must get the right answer).

## Part 3: one job per file

`vxauto`, `patchlib` and `vxload` are divided by job, and what both the service
and the loader need to know is in one place. Only after parts 1 and 2, because
those remove a good part of the code.

## Order of work

Each step ends with all suites passing on Vista, 7 and 8.

1. `vxapi.dll` (part 2).
2. `vxrun`, the corrected answer in `vxload` (part 1), beside the old way.
3. The old way removed; putting back what earlier versions changed.
4. Dividing the files (part 3).
5. Whatever the reading of every file on the way turns up (below).

## Done

1. **`vxapi.dll`** (2026-12-04). One file of 170 KB for 262 files and their index;
   the loader's part went from about 250 lines to 126 (`src/vxload/apisets.c`), the
   map extension of 7 and 8 from 245 to 149. The setup is 17.0 MB (was 23.6).

2. **`vxrun` and the corrected answer** (2026-12-04), beside the old way. A program
   whose header asks for a newer Windows gets the entry `Debugger` when it is
   registered (`runner_for` in `vxpatch/register.c`), in memory mode its file is not changed
   any more; `vxload` starts such a program without `vxrun`. Tried on Vista SP2 x64
   and 8 x64 with the packaged setup and nothing set by hand: programs put into
   Downloads, 64- and 32-bit, started by `cmd`, by Explorer and by each other, files
   byte for byte as before. The header of a DLL is not lowered any more at all:
   Windows does not look at it (measured on both, 64- and 32-bit, by import and by
   `LoadLibrary`; later on 7 x64 as well).

3. **The old way is gone** (2026-12-04). No program file is changed any more: no
   lowered header, no "file mode", no checksum, no `.vxorig` made, no signature
   hidden. What stays is the undo, for files that 1.4 and earlier changed: an update
   puts them back, at once or when the program is closed (`vxauto/earlier.c`,
   `vxpatch/putback.c`). `msifix` still changes the DLLs inside its own copy of a
   package, because Windows' `msiexec` loads those.

4. **One job per file** (2026-12-04).

   | | before | now | largest file |
   |---|---|---|---|
   | `vxauto.c` | 3,400 lines | 11 files | under 800 |
   | `patchlib.c` | 2,906 | 9 files | 535 |
   | `vxload.c` | 1,764 | 12 files | under 280 |
   | `kernelvx/misc.c` | 956 | by subject | 663 (`modules.c`) |

   What the service, the loader and the tools each had in a version of their own is
   in one place now: "is this Windows' own folder" (`common/windir.h`), starting a
   program (`common/startproc.h`), the DLLs' entry point (`common/dllmain.c`, was 23
   copies), the list of stand-ins (`common/companions.h`, now also for
   `tools/gapscan.py`).

## Part 1, results so far

`vxrunc` against a plain start of the same program (`out/night/given.c`: command
line, folder, environment, shortcut title, window state, C runtime data, pipes,
priority, console or none, exit code), seven kinds of start, 64- and 32-bit:
Vista SP2 x64 and 8 x64, no difference, at most about 15 ms more.

Also right on both: a service (start, state, stop, nothing left running), a program
with a window (focus, arguments, exit code, `WaitForInputIdle`; by `ShellExecuteEx`
and by Explorer), Ctrl+Break with and without a handler, and, for an account without
full rights, a normal program and one that needs administrator rights (UAC set to
agree by itself; the prompt itself was not looked at). One difference stays:
`CreateProcess` of a program that needs administrator rights shows the UAC prompt
where Windows gives the caller error 740, because the caller has `vxrun` by then.
Not yet tried: taskbar grouping, programs that start themselves again.

How to leave the `Debugger` entry alone differs: Vista and 7 have a field of two
bits in the start flags (value 0x200), 8 one bit (4), which Vista ignores. The
first try had only the latter: on Vista `vxrun` started itself without end until
the VM had no memory left. So a second "use the Debugger entry" from Windows is now
turned into an ordinary error, and `vxrun` starts nothing without its hook.

Asking again needs the caller's whole structure back, not just the flags: the
registry key's handle also lies over the file access that `CreateProcess` asks for.
Without it every start failed with "access denied" for an account without full
rights, and only for such an account. The test VMs sign in as the built-in
Administrator, who is never filtered, so nothing had shown it. (To try it in a VM:
`FilterAdministratorToken` = 1, `ConsentPromptBehaviorAdmin` = 0, restart.)

## Found on the way

- `OpenSCManagerA` of `api-ms-win-service-winsvc-l1-1-0` led to another function.
- `tools/apicheck.py`, which checks every forwarder against the real Windows files,
  no longer started (since `delay_imports` moved to `tools/peexp.py`).
- `tests/vxtest.c` did not compile since the nested-jobs check (4a0f018): Wine's
  headers lack two constants. The VM suites went on with the old test program, so
  the checks of four commits never ran. Now both scripts stop: `run_wine.sh` when
  it does not compile, `vm.sh` when the program is older than its source.
- Windows 8: a program that *looks up* `RoGetActivationFactory` through its API set
  got Windows' own (that set is `combase.dll` there, which had no companion), and so
  no ApiInformation. `olevx` now stands in for `combase` as well.
- Asking for an API set that VistaExt has but the program did not import returned no
  module (`GetModuleHandle`); on Windows 10 a set's DLL is always there. Visual C++'s
  `std::atomic::wait` asks this way.
- The crash window and the reports did not know `tbx.dll` as VistaExt's own.

Found while every file was read again for step 4:

**Programs that did not get VistaExt, or lost it**
- A program started by its short name right below a drive (`C:\PROGRA~1\...`) was
  not recognised: the folder looked into was the disk itself, not its root.
- `secur32`/`sspicli` and `ole32`, unloaded and loaded again, had lost the redirection
  (TLS 1.2, the told version).
- A program called `vxwatch.exe` in Windows\Temp counted as VistaExt's own, and the
  crashes of setup helpers in Windows\Temp were not reported.

**Functions that answered wrongly**
- `EventWriteTransfer` threw away the activity ids, on every Windows. Now only Vista
  has VistaExt's, and it keeps them.
- `SHCreateItemInKnownFolder` and `SHGetKnownFolderIDList` were replaced by worse
  versions, although every Windows since Vista has them. Removed. `tools/overlaps.py`
  lists everything VistaExt has and Windows has too, so that each is on purpose.
- `CM_Get_DevNode_PropertyW` was a stub on Vista. It answers now, and so does
  `CM_Get_Device_Interface_PropertyW` (game controllers: SDL, hidapi).
- `GetAddrInfoExW` with a time limit failed on Vista, which takes none (error 10022).
- `GetSystemTimePreciseAsFileTime` could mix readings of two clock ticks.
- WMI: for a moment after the start, a second thread could get the version unfinished.
- Windows 8 was thought to have no `ProcessPrng`: a mistake in a list.

**Others**
- Eleven internal helpers were exported by the 64-bit DLLs; the build now stops at that.
- `msifix` believed every 6.2 and 6.3 to be 8.0, so a package for exactly 8.1 was
  lowered on 8.1 too. And, started as administrator, it did not recognise its own
  folder for the copies (its owner is then the group, not the user).
- The question before uninstalling named the folders of setups that had run once
  ("Downloads") among the programs that need VistaExt.
- `tools/gapscan.py` knew neither VistaExt's `shcore`, `combase`, `d3d12` and
  `dcomp`, nor any later change of the list.

Found with the suites and programs after step 4 (4 December 2026):

- `vxrun` crashed on a 32-bit Vista: a 32-bit `kernel32.dll` has its imports in the same
  pages as code, and the page was made writable without staying executable. The same
  slip was in the two places that change a method table (`olevx`, `dwrvx`).
- The numbers of functions VistaExt implements led to Windows' own function, in every
  companion that keeps numbers, and `GetProcAddress` by number did not know VistaExt
  at all. Every program imports `msi.dll` by number.
- Setups that install their package themselves (`MsiInstallProduct`: WiX) never
  reached `msifix`, so the package was checked against the real Windows. `mvx.dll`.
- A program started through a symbolic link or a junction was not recognised, and its
  settings were not found. Paths are now compared as real paths (`common/realpath.c`).
- Windows Installer's service may not make symbolic links before Windows 8 (its list of
  privileges). On Vista and 7 it may while VistaExt is on.
- A list of forwarders measured for older code (`third_party/forward-fixes`) dropped
  `CoGetApartmentType` although VistaExt has it now: its own code wins over the list.
- An error report named what a program would lack *without* VistaExt. Now it names what
  Windows said was missing.
- `NtOpenKeyEx`: Windows 8's own ignores `REG_OPTION_OPEN_LINK`, only `OBJ_OPENLINK` in the
  attributes opens a link (measured); the review (K-8) had assumed both.
- Files inside a package are rewritten, not registered. Step 3 had taken away that a
  program's header is lowered there, too, and such a program got neither the told version
  nor anyone who looks at the programs it starts. Chrome's .msi installs on Windows 8 since.
- Setups that start `msiexec /i <package>` themselves (InstallShield and others) went past
  `msifix`. `vxload` gives msiexec the fixed copy (`mvx.dll` makes the command line).
- `uninstall.cmd` crashed after taking back the installer service's privilege: it wrote to
  a log that only the service has. (Uninstalling from Programs and Features did not.)
