# VistaExt review (started 2026-11-29)

Full review requested 2026-11-29: audit every area first, then fix after
research, one area at a time. Builds on AUDIT.md (2026-11-24, fixed
2026-11-27) and PERF_AUDIT.md; items listed there are not repeated.
VM tests run only when asked for (tests/vm/vm.sh, SKIP_VM_TESTS=true by
default); the user allowed them from the night of 2026-12-03.

Severity: H crash / broken program / security, M wrong in some cases,
L minor, nit cosmetic. "Unverified" = needs a real system file or real
hardware that isn't available here.

## Starting state

- Current tree builds for all six targets with no warnings; Wine tests
  pass (40/40), checked on a scratch copy.
- PERF_AUDIT.md ("fix them all", 2026-11-27): items 1-3, 5-7, 9-16 are in
  the code. Item 4 (one crash watcher per session) stopped after its first
  file, src/common/watchpipe.c, which nothing used (deleted 2026-12-03).
  Item 17 (LTO) not started. None of these are tested on real Windows.

## Area order

1. vxload (in-memory mode)
2. kernelvx, ntvx, src/common
3. other companion DLLs, API-set generation (gen.py)
4. service (vxauto), patcher (patchlib/vxpatch), msifix
5. UI programs (vxtray, vxcenter, vxwatch, setup wizard)
6. installers (VistaExtSetup, install/uninstall.cmd, third-party installers)

## Area 1: vxload

Checked: src/vxload/vxload.c, os_win7_win8_apisetmap.c, os_win8_maphook.c,
vxload_int.h, src/common/ntinternals.h, companions.h.

Verified:
- The code-hook matcher (stub_length) recognises NtQueryValueKey,
  NtCreateUserProcess and NtMapViewOfSection in all six real ntdll.dll
  copies here (Vista SP2, 7 SP1, 8 RTM; x64 and WOW64).
- LdrRegisterDllNotification: Windows Vista and later (Microsoft Learn).
- Windows 8 map hook cannot deadlock on its own mappings: API-set copies
  and the index are mapped as data (MEM_MAPPED); the hook acts on
  MEM_IMAGE only.
- PERF item 7 (name-length filter in the registry hook) is in.

Findings:
- V-1 M (unverified): native 32-bit Windows 8/8.1. Its ntdll stubs are
  believed to have a different shape from any in stub_length. If so,
  the three hooks are silently not installed there: on Windows 8 the
  loader resolves a DLL's imports before vxload hears of it, so program
  DLLs that need companions fail to load; registry version values and
  child-process preparation are missing too. No 32-bit Windows 8 ntdll is
  available here and no Win8 x86 VM result exists. 8.1 stub shapes (any
  architecture) are not checked either; only 8 RTM copies exist here.
- V-2 L: the API-set index (vxapisets.idx) is trusted without checking
  the copy exists. A missing copy (deleted by hand, interrupted update)
  points imports at a file that isn't there and the program fails to
  start; the folder-scan fallback would have left the import alone.
- V-3 L: wmi_hooks() race: a second thread arriving while the first loads
  olevx gets FALSE, so that WMI locator isn't wrapped (WMI shows the real
  version in that one case; no crash).
- V-4 L (unverified): image paths in "\\?\C:\..." form are not
  normalised (only "\??\" is), so registered(), in_windows() and the
  child check would not match such a path.
- V-5 L: bound imports without an import name table (old Borland-style
  binaries): the DLL name is rewritten but the bound timestamp is kept,
  so the loader cannot re-resolve. Rare; same check needed in patchlib.
- V-6 nit: trace() raises DBG_PRINTEXCEPTION_C with no handler (only with
  VX_TRACE=1 and a debugger attached; a debugger that passes it on ends
  the process).
- V-7 nit: extend_apiset_map de-duplicates value arrays with an O(n^2)
  loop (~63k compares on Windows 8); is_cv_key accepts any 11-character
  key name in place of Wow6432Node.

## Area 2: kernelvx, ntvx, src/common (audited 2026-12-02, nothing changed yet)

Checked: all of src/kernelvx, src/ntvx and src/common. How each finding was
established is given; "by reading" = not reproduced.

- K-1 M (measured): path.c, used on Vista and 7 only, does not match Windows.
  Compared with the PathCch functions in the real Windows 8 x64
  kernelbase.dll (loaded under Wine without its DllMain): 592 of 1995 calls
  differ. Many are the same few causes. The ones that matter:
  - PathCchRenameExtension loses the new extension when the name has another
    dot: "C:\a.b.c" to "q" gives "C:\a.b", Windows "C:\a.b.q".
  - ".." at the end leaves a backslash: "C:\a\b\.." gives "C:\a\",
    Windows "C:\a". PathCchCombine/Append(x, "..") likewise.
  - "C:a" becomes "C:\a" (another file); "C:/a/b" becomes "C:\/a/b".
  - "\\?\C:\a" keeps its prefix, Windows gives "C:\a"; "\\srv\sh" + "\x"
    loses the server ("\x").
  - Trailing dots and spaces are stripped from every segment; Windows strips
    only dots at the very end. "//" inside a path is collapsed, Windows
    keeps it. A share's root keeps a backslash Windows removes.
  - An extension containing a space counts as one; not on Windows.
  Fix: rebuild path.c against the real DLL as a test table.
- K-2 M (by reading): main.c companion_of(), g_recent: h and name are
  compared, then m is read separately, so a slot being reused can give
  another DLL's m or -1. One GetProcAddress can wrongly fail. The comment
  "racing threads only cost a recompute" is wrong.
- K-3 M (by reading): main.c load_ex(), Vista/7 without KB2533623: holds
  g_dll_dirs_lock shared while LoadLibraryExW runs DllMains. A DllMain that
  calls AddDllDirectory/RemoveDllDirectory deadlocks; also a lock-order
  inversion with the loader lock.
- K-4 L (by reading): start_watch() sets SEM_NOGPFAULTERRORBOX for the
  process and child processes inherit it, so Windows' crash box is gone for
  programs VistaExt does not run; if vxwatch fails to start nothing shows.
- K-5 L (by reading): vx_SetThreadErrorMode (Vista): count and SetErrorMode
  are not atomic together; a thread that ends with the mode set leaks it.
- K-6 L (by reading): pool.c: timer/wait records leak when a cleanup group
  frees the objects; SetThreadpoolTimerEx with an absolute due time can
  wrongly return TRUE after the clock is set back.
- K-7 L (by reading): QueryUnbiasedInterruptTimePrecise on 7 and 8 gives
  time including sleep, although QueryUnbiasedInterruptTime is there.
- K-8 L (by reading): ntvx NtOpenKeyEx (Vista) drops REG_OPTION_OPEN_LINK,
  so it opens a registry link's target instead of the link. The comment that
  options only widen access is wrong. OBJ_OPENLINK would do the same job.
- K-9 L (by reading): vx_RaiseFailFastException (Vista) makes no Windows
  error report.
- K-10 L (by reading): vx_notify_window() waits for a new thread: called
  from a DllMain it deadlocks.
- K-11 L (unverified): PowerRegisterForEffectivePowerModeNotifications
  never calls back; Windows may call at once with the current mode.
- Nits: where_of() reads mbi if VirtualQuery fails; stack_message() misses a
  text run at the end of its range; runs_here() is TRUE in a same-named
  unregistered program; LoadLibraryA fails for names over MAX_PATH; a
  setting longer than 600 characters is treated as absent.

Sound on reading: WaitOnAddress, barriers, SRW try-locks, xstate, the precise
clock, pipeclient (owner check, time limits), diag (links, access list),
userrun, notifywnd apart from K-10.

## Area 3: other companions, API sets, gen.py (audited 2026-12-02)

- C-1 H (confirmed from sources, not run on real Windows): ws2vx exports
  GetAddrInfoExCancel on Vista and 7. .NET 6 and 8 take that export as proof
  that overlapped lookups work (dotnet/runtime NameResolutionPal.Windows.cs,
  SupportsGetAddrInfoAsync), then call GetAddrInfoExW with an OVERLAPPED.
  Microsoft Learn gives that for Windows 8 and later; ws2vx's own comment
  says Vista/7 reject it. .NET throws SocketException for any error but
  WSATRY_AGAIN or cancelled, so async name lookups (HttpClient) fail in .NET
  programs VistaExt runs. Real ws2_32 of Vista and 7 lacks the export, so
  without VistaExt they use the synchronous path and work.
  Fix: implement overlapped GetAddrInfoExW, with cancel and result, in ws2vx
  (Chromium imports the names, so they cannot simply be removed).
- C-2 M (confirmed on the real file): Windows 8.0 has its own SHCore.dll
  without GetDpiForMonitor, SetProcessDpiAwareness, GetProcessDpiAwareness,
  GetScaleFactorForMonitor and Register/UnregisterScaleChangeEvent (8.1).
  companions.h treats shcore as a DLL Windows lacks, and newdll_target()
  steps aside when System32 has one: a program importing these from
  shcore.dll does not start on Windows 8.0. Fix: on win8 a companion that
  forwards to the real one.
- C-3 M (by reading): advapivx refuse_driver() shows a MessageBox. In a
  service (session 0) nobody can see or close it, so the install hangs;
  silent installs wait too. Skip it on a window station that isn't visible.
- C-4 L (by reading, client effect unverified): winhtvx resolvers never send
  HANDLE_CLOSING, and a callback can still come just after
  WinHttpCloseHandle. A program that frees its context on close can crash;
  one that waits for HANDLE_CLOSING waits for ever.
- C-5 L (by reading): combase HSTRING sizes overflow for lengths near 2^31
  (32-bit) or 2^32-1 (64-bit), and in WindowsConcatString. Refuse them.
- C-6 nit: AreDpiAwarenessContextsEqual says per-monitor v1 and v2 are
  equal, and two invalid ones too.
- C-7 nit: shellvx prepare() mis-parses a file name that is already quoted.
- C-8 nit: system_dpi() is in both uservx and shcore.

Sound on reading: cfgmgrvx, dnsvx, uenvvx, dxvx, d3d12, bcryptprimitives,
versvx, olevx and its WMI wrappers, gen.py.

## Area 4: service (vxauto), patcher (patchlib, vxpatch), msifix (audited 2026-12-02)

Checked: src/vxauto/vxauto.c, src/vxpatch/*, src/msifix/msifix.c.
"Run" = reproduced under Wine with the unchanged code (scratch build).

Uninstalling:
- P-1 H (run, win7-x64): "vxpatch /undoall" crashes. vxp_restore_all() calls
  mem_unregister_under(NULL, ...), which calls vx_wcslen(NULL). The programs
  registered for the in-memory mode keep their Image File Execution Options.
  uninstall.cmd does not notice: "if errorlevel 1" is false for a crash code
  (negative; also run), so it deletes vxload.dll and the rest. By the comment
  at vxp_windows_name() a registered program then no longer starts, and
  reinstalling it does not help (the entry goes by file name).
  The setup wizard turns VistaExt off first, which removes those entries;
  uninstall.cmd run by hand does not. On real Windows the wizard can still
  show a "vxpatch has stopped working" box.
- P-2 H (run): without a "Patched" key vxp_restore_all() returns before it
  looks at the in-memory list: "0 restored", exit 0, registrations left.
  Same result as P-1 for uninstall.cmd run by hand.

Memory safety (the service runs as SYSTEM and reads files from folders users
can write to; reading as the user does not protect the service's own memory):
- P-3 H (run, win7-x64 and vista-x86): get_exports() adds up the length of all
  export names in 32 bits. A 6 MB DLL whose names all point at one long string
  wraps it: too small a buffer, then a heap overflow with the file's bytes.
- P-4 H (run, both): why_missing() formats a function name of any length into
  600 characters on the stack (wsprintf writes up to 1024). A missing function
  with a very long name is enough. named_dlls_native() can also write about
  540 characters into the callers' why[400] (long program name; by reading).
- P-5 M (run, both): get_exports(): NumberOfFunctions * 4 wraps, so the table
  is read past the end of the file: crash.
- P-6 M (by reading): files on "fixed" disks are mapped without exception
  handling. A bad sector, or an external USB hard disk (Windows calls those
  fixed too) pulled out while it is read, ends the service.
  With S-7 the service stays down until restart after any of P-3 to P-6, and
  a bad file is met again at the next start.

Patcher, other:
- P-7 M (by reading): mem_unregister_under() loops for ever if an entry cannot
  be deleted: "same index again". "vxpatch /undo <program>" without
  administrator rights does that (vxpatch is asInvoker).
- P-8 M (by reading; default value's type not checked on a real Windows yet):
  the .msi double-click command is saved and put back as REG_SZ. If Windows'
  own is REG_EXPAND_SZ ("%SystemRoot%\System32\msiexec.exe" ...), it is not
  expanded any more after switching off or uninstalling.
- P-9 L (by reading): same_but_patched() takes a same-size update with up to
  4096 changed bytes for the old file; undo then puts the old version back.
- P-10 L: vxpatch does not refuse the Windows folder or a drive root.
- P-11 L: a backup put back has the folder's default permissions, not the
  original file's own.
- P-12 nit: usage text of vxpatch and msifix does not mention Windows 8.

Service:
- S-1 M (by reading): make_compatible(), scan_all() and do_due_folders() work
  without the switch lock, and patchlib does not look at "Enabled" for file
  changes: switching off during a scan can leave a program changed while
  VistaExt's DLLs are moved away. vxpatch and VistaExt Center take no lock
  against the service either (both use <file>.vxnew).
- S-2 dismissed: patchlib's caches have one lock (pl_lock).
- S-3 M (by reading): WATCH_WHAT has no FILE_NOTIFY_CHANGE_DIR_NAME: a program
  folder moved into place as a whole is not noticed.
- S-4 L/M: pipe_client() uses FlushFileBuffers: 64 clients that never read
  block the pipe until they exit.
- S-5 L: a watched folder that disappears stays in g_roots and is not watched
  again until the service restarts; handle, event and buffer leak.
- S-6 L: stopping does not interrupt reconcile/review, gives no wait hint, and
  reports STOPPED after 30 s while the worker may still be patching.
- S-7 M: install_service() sets no failure actions (a crashed service stays
  down), does not update an existing service's path, and prints "installed and
  started" without checking StartService.
- S-8 L: a log line that does not fit in 1400 bytes is logged as a time only.
- S-9 L: vx_lookup_layer() in the service reads SYSTEM's HKCU, not the user's.
- S-10 L: known_native goes by the .exe only; changed DLLs are not seen.
- S-11 nits: too_often counts registrations that changed nothing; a stale
  error number in "in use; moved when Windows restarts".
Sound on reading: pipe ownership and administrator check, work in user folders
as that user, link checks, finishing an interrupted switch, ReplaceFile use.

msifix:
- M-1 M (by reading): the fixed copy goes to ProgramData\VistaExt\Packages,
  without the package's external .cab files or folders. Such a package then
  asks for its source and fails. It needs the files next to it, or SOURCEDIR.
- M-2 M (by reading): every package goes there under its file name only.
  A second "setup.msi" replaces the first (needed for repairs), and one another
  user made cannot be overwritten: double-clicking an .msi then fails.
- M-3 M: a package for ARM, double-clicked, shows nothing at all.
- M-4 L: each double-clicked .msi is copied whole before it is looked at;
  open it read-only first and copy only if something must change.
- M-5 L: rewrite() can cut a condition that grows past the buffer.
- M-6 nit: says "Windows 7" on Windows 8 and 8.1.

More on P-1 (found 2026-12-02): it also happened in the earlier VM runs
(version 1.3.0). The event logs in out/vm/*-unresults and *-suiteresults have
"Faulting application vxpatch.exe ... c0000005", and every uninstall.txt there
lacks the "patched file(s) restored." line. The tests passed because they only
check uninstall.cmd's result and one program name.
P-8: the default command is REG_EXPAND_SZ in the real SOFTWARE hives of Vista
SP2 x64 and 7 SP1 x64 (read from the VM base disks). VistaExt writes it back as
REG_SZ. Whether double-clicking an .msi then still works is not tested.

## Area 5: windows and messages (audited 2026-12-02)

Checked: vxtray.c, vxcenter.c, vxwatch.c, setup/vxsetup.c.

- U-1 M (run): the crash window saves its choice for the user (HKCU), and that
  one wins. VistaExt Center and vxpatch write HKLM only and never clear it.
  After one "Restart with this setting", changing or undoing that program in
  VistaExt Center has no effect, and Center shows the old choice again.
- U-2 M (by reading): while VistaExt is off, its DLLs are moved away, but
  Check and Apply stay usable. Center then says functions are "still missing
  after VistaExt", and Apply uses file mode and may change the header.
  Say "VistaExt is off" and offer to turn it on.
- U-3 M (calculated with Segoe UI): the setup wizard has fixed pixel sizes but
  declares itself DPI-aware. Its text area is 220 px high. At 125% the finish
  page needs 260 px with one missing update and 360 px with both on Vista, so
  the advice about missing updates is cut off. At 100% it fits, except with
  both updates missing and files in use (255 px). The page for an installed
  version needs 240 px at 125%, and its buttons start at 200 px.
  vxtray's version dialog and the uninstall progress window are fixed too.
- U-4 M: the crash window comes to the front, stays on top and has "Restart
  with this setting" as its default button, with another Windows version
  already selected. Enter pressed while typing changes the program's setting.
  There is no plain "Restart".
- U-5 M (by reading): the tray icon waits 2 minutes for the elevated switch,
  then says "The change was not made" while it is still working (the service
  path allows 10 minutes, Center 5).
- U-6 L: cancelling the UAC prompt gives a warning about the service.
- U-7 L: "Open with VistaExt compatibility mode" on a Windows Installer
  (advertised) shortcut probably says it leads nowhere: GetPath does not give
  the program for those. Not tested.
- U-8 L: setup says "The setup file is damaged, download it again" for every
  unpacking error, also a full disk.
- U-9 L: vxwatch.exe has no manifest (old-style buttons, blurred at high DPI).
- U-10 L: Center is too tall for a 768-line screen at 150%.
- U-11 nit: private_dir() failing: the caller removes whatever folder name was
  tried last, or an uninitialised one.
- U-12 nit: the manifests list only Vista and 7 as supported.

UI plan (nothing changed; needs the user's OK):
1. One name per thing: "VistaExt" for the window (not also "VistaExt Center"),
   "VistaExt service" (not "automatic mode"), "Windows version told to programs"
   (not "Tell it it runs on", "this setting"), "Undo changes".
2. Right-click menu: one entry, "VistaExt...", opening the window with that
   program, plus "Open with VistaExt". The same words on .msi files.
3. Main window: the on/off switch first. Then program, Windows version, Apply
   and run. Chromium, WebView2, extra options and the log go under "More".
   A clear state while VistaExt is off.
4. Tray menu: state, on/off, version, open VistaExt, exit. The log, diagnostics
   and "setup programs" move into the window.
5. Crash window: "Close" is the default; "Restart" without a change; the
   version choice behind it. One setting per program, shown the same in both.
6. Setup: text area that fits its text at any DPI; missing updates on their own
   page with name, number and what will not work; plain error causes.
7. Error texts: what happened, then what to do. No error numbers alone.

## Area 6: installers (audited 2026-12-02)

VistaExt's own:
- I-1 H: uninstall.cmd relies on "/undoall" (P-1, P-2) and takes a crash for
  success. It should switch off first, as the wizard does, and test for any
  result that is not 0. Its test should look for any VistaExt IFEO entry.
- I-2 M (by reading): uninstall.cmd deletes crashes.log but not
  crash-details.log, so %LOCALAPPDATA%\VistaExt stays for every user who had a
  crash. Settings of users not signed in stay too.
- I-3 M (by reading): no service pack check in setup or install.cmd, although
  Vista SP2 or 7 SP1 is needed.
- I-4 M (by reading): install.cmd ends with 0 also if files could not be
  written, so the wizard says "VistaExt is installed".
- I-5 M: the check for missing updates covers only the C runtime and Vista's
  Platform Update. It does not look for KB2533623, TLS 1.2 (KB3140245 and its
  setting on 7), .NET 4.5 or the root certificates. It runs only at
  the end of VistaExt's setup, not when another program's setup fails.
- I-6 L (by reading): install.cmd replaces the DLLs before it stops the
  service; a service marked for deletion (Services window open) is not made
  again and only the log says so.
- I-7 L: a "!" in the path of the unpacked folder (a user name in TEMP) breaks
  install.cmd (delayed expansion).
- I-8 nit: a missing build leaves an empty VistaExt folder; no
  QuietUninstallString; README.txt names auto.log and only Vista and 7.
Good: picks the build and architecture itself, never replaces Windows' files,
updates files in use by renaming, keeps settings, unpacks to a protected folder.

Spotify, Discord, Steam (setups of 2026-11-18/19 in out/apps/dl, VM runs in
KNOWN_RISKS section 11). None has been seen running from its own setup.
- Spotify: 64-bit only; asks for Windows 10 itself. Spotify names 64-bit
  Windows 10 as its minimum. On Windows 7 its setup starts by itself, so it is
  only watched and refuses: it passes when "Setup programs are told it too" is
  on (off by default since 1.3). It then stopped at its download (error 57;
  TLS 1.2 or certificates of the VM).
- Discord: needs .NET Framework 4.5 or later for its updater; stopped there.
  Discord ended support for 7, 8 and 8.1 in March 2024.
- Steam: installs and uninstalls; its first update needs TLS 1.2. Steam ended
  support for 7, 8 and 8.1 on 2024-01-01 and is now a 64-bit program: current
  versions cannot run on 32-bit Windows at all, with or without VistaExt.
- To do: offer "tell this setup Windows 10" when a watched setup refuses;
  check TLS 1.2, root certificates and .NET before it starts; say on 32-bit
  Windows that current Spotify and Steam are 64-bit only. Then test on a
  fully updated machine.

## Removed or rebuilt (the user's OK, 2026-12-03: "do everything")

1. src/kernelvx/path.c: rebuilt from what Windows 8's own kernelbase.dll (x64)
   answers (K-1). tests/path holds a table of 27,323 answers and the checker:
   0 wrong, 303 different on purpose (the first comment in path.c lists them).
   Also 420,000 random calls against the real DLL: 46 differ, all for nonsense
   paths with "\\?\" in the middle. The new file is 45 lines longer than
   the old one, mostly comments.
2. src/common/watchpipe.c: deleted. Nothing used it.
3. uninstall.cmd's work: now "vxauto /remove" (remove_all in vxauto.c). The
   .cmd only checks for administrator rights, calls it, and deletes
   vxauto.exe, itself and the folder. New: only VistaExt's own running
   windows are ended, not every program of that name; links are never
   followed. If files are in use, vxauto.exe stays for the second run.
   Run in Wine with a pretend installation: normal, a file in use (then
   again), a changed program running (then again). Not run on real Windows.
4. msifix: looks at the package read-only first (M-1, M-2, M-4).
5. patchlib.c: exports are read in one pass into a block that grows (P-3,
   P-5). The old vxpatch crashes on two of four malformed files, the new one
   on none. Same output as before for 61,374 real files.
6. system_dpi(): one copy, src/common/dpi.h, also used by the windows (ui.h).
7. Right-click entries: fewer, by the UI plan.

## API check against real system files (run 2026-12-02)

tools/apicheck.py on a fresh build of the unchanged source, against the real
files of Vista x64, 7 x64 and 8 x64 (32-bit builds against SysWOW64; 8.1 and
32-bit Windows 8 are not available here):
- Every VistaExt file loads on its Windows: no static or delay import is
  missing in any build.
- A-1 L: the build depends on the Wine installed on the build machine:
  tools/gen.py takes its list of kernel32 names from Wine's DLLs. After a Wine
  update the same source also exports IsEnclaveTypeSupported, forwarded to a
  kernel32 that has it on none of these systems. The project's own out/
  (2026-11-27) does not have it. Keep the name list in the project instead.
- A-2 nit: dxvx and ntvx forward some names that exist only with certain
  updates. Without those, a program gets what it gets without VistaExt.
The check looks at names only; what the functions do was checked by reading,
and by running for path.c.

## Changes made 2026-12-02: the four windows (user asked for UI and readability changes)

Compiled and linked for win7-x64 and vista-x86, without warnings. NOT RUN:
tests are paused at the user's request. out/ still has the old programs.
- New src/common/ui.h: scaling, fonts, measured text, centring, message loop;
  used by vxsetup, vxcenter, vxtray and vxwatch instead of a copy in each.
- vxsetup: one function per page; controls go below the measured text and the
  window grows (U-3). Unpacking failure: no longer cleans up a folder name
  that was never set.
- vxcenter: built in parts; program settings are grey while VistaExt is off,
  refreshed when the window is activated (U-2). "Undo changes".
- vxtray: menu split up, clear "Turn VistaExt on/off", saying no to the UAC
  prompt shows no error, waits 10 minutes instead of 2 for an elevated change.
- vxwatch: "Close" is the default button, and "Restart" keeps the version
  unless another one is chosen (part of U-4; it still comes to the front).
- Texts in README.txt, README.md, install.cmd, vx-webview2-setup.cmd and
  comments follow the new names.
To test when tests are allowed: all four windows at 100, 125 and 150%, each
wizard page, the tray menu as administrator and as standard user, and the
crash window's restart with and without another version.
Not touched: U-1 and every fix outside the windows (P-1 to P-6, S-7, C-1...).

## Changes made 2026-12-03: fixes for the findings above

STATE: written and syntax-checked; the seven programs also link (win7-x64 and
vista-x86). NOTHING HAS BEEN RUN, and the DLLs have not been linked. out/ still
has the old files. The user wants tests only when all code and UI work is done.

New findings of 2026-12-03 (fixed unless noted):
- P-13, P-14: two more in patchlib.c, fixed with P-1 to P-11.
- I-9 M: setup said the restore point was kept after a failed install, but it
  was deleted. Now it is deleted only if nothing was changed.
- M-7 M: msifix started "msiexec.exe" by name only, so one lying in the current
  folder (Downloads) would have run. It uses System32's full path now.
- U-13 M: "Open with VistaExt" did nothing for a setup the service already
  watched (probably Spotify's). The choice now replaces the watching.
- vxload read import names through a bound table without a name table, where
  there are addresses, not names (with V-5).

Fixed:
- Patcher: P-1 to P-5, P-7 to P-14 (P-12: usage texts). P-6: mapping kept on
  purpose; the service restarts after a fault (S-7).
- Service: S-1, S-3 to S-11. vxpatch, the VistaExt window and the service share
  one lock (Global\VistaExtSwitch).
- msifix: M-1 to M-7.
- Windows: U-1, U-4, U-7, U-9, U-10, U-12, U-13 and the UI plan (U-2, U-3, U-5,
  U-6, U-8 and U-11: 2026-12-02).
- Installers: I-1 to I-9. New list of missing updates (src/common/prereq.h).
- kernelvx, ntvx: K-2 (numbered cache entries), K-3 (folders copied, no lock
  during a load), K-4 (Windows' crash box is off only once vxwatch runs, and
  not for programs started with CreateProcess), K-5 (one lock; a thread that
  ends gives its mode back), K-6 (both clocks must agree), K-7, K-8, K-10
  (refuses inside a DllMain), K-11 ("balanced" is reported once), the nits in
  where_of, stack_message and LoadLibraryA.
- Companions: C-1 (overlapped GetAddrInfoEx for .NET), C-2 (Windows 8.0: shcrvx
  forwards to Windows' shcore.dll and adds the 8.1 functions; 8.1 uses
  Windows' own), C-3 (no message box in services and silent installs), C-4
  (HANDLE_CLOSING is the last callback), C-5, C-6, C-7.
- vxload: V-2 to V-5, V-7.
- Build: A-1 (Wine's name lists are in third_party/winenames).
- README.txt rewritten; README.md and KNOWN_RISKS.md use the new names.
- tests/vm/run.cmd: uninstalling must reach its end, leave no registration for
  any program, and none of VistaExt's own programs may have crashed.

Not fixed, known:
- V-1: 32-bit Windows 8 and 8.1 cannot be checked here.
- V-6: only with VX_TRACE=1 under a debugger.
- K-1: path.c, waits for the OK to rebuild it. C-8 likewise.
- K-4: programs started through ShellExecute still inherit the error mode.
- K-6: small records stay when a cleanup group frees timers or waits.
- K-9: no Windows error report on Vista for RaiseFailFastException.
- Nits: runs_here() for a same-named program; a setting over 600 characters.
- WebSockets over WinHTTP need Windows 8.

Microsoft's documentation used (learn.microsoft.com unless noted):
- /windows/win32/api/winuser/nf-winuser-wsprintfw (1,024 characters)
- /windows/win32/api/winsvc/ns-winsvc-service_failure_actionsw (last repeats)
- /windows/win32/memory/reading-and-writing-from-a-file-view
- /windows/win32/api/winreg/nf-winreg-regenumvaluew
- /windows-server/administration/windows-commands/if (errorlevel)
- /windows/win32/sr/calling-srsetrestorepoint (cancelled = deleted)
- support.microsoft.com KB3140245 (TLS 1.2), KB2999226 (C runtime), KB948465
- /dotnet/framework/install/how-to-determine-which-versions-are-installed
- /windows/win32/api/ws2tcpip/nf-ws2tcpip-getaddrinfoexw, ...getaddrinfoexcancel,
  ...getaddrinfoexoverlappedresult; .NET: NameResolutionPal.Windows.cs
- /windows/win32/api/powersetting/nf-powersetting-powerregisterforeffectivepowermodenotifications
- /windows/win32/api/winhttp/nf-winhttp-winhttpclosehandle (last callback)
- /windows/win32/services/interactive-services (WSF_VISIBLE, session 0)
- /windows/win32/api/winstring/nf-winstring-windowspreallocatestringbuffer and
  ...windowsconcatstring (what too long a string returns)
Windows 8.0's SHCore.dll: its export list, read from the real file.
From memory, not looked up: the supportedOS GUIDs of 8 and 8.1, the SDDL "OW"
entry, CSDVersion, RegDisablePredefinedCache, MsiGetShortcutTarget, the
meanings of msiexec's error codes, PEB.LoaderLock's place (K-10).

## Testing 2026-12-03 (Wine only; nothing has run on real Windows)

Done with the final build (all six targets, no warnings, no stack frame of
4 KB or more):
- tools/apicheck.py: the same result as the old build. No static import is
  missing anywhere; the forwarders left over are A-2.
- tests/run_wine.sh passed.
  New in run_wine.sh: tests/path (PathCch) and tests/lookup (GetAddrInfoExW
  with an event, a routine, cancelled, 200 at once; 32 and 64 bits).
- Without a display seven checks fail (they need a window): run the tests with
  one ("gamescope --backend headless -- tests/run_wine.sh" shows nothing).
- Malformed files: the old vxpatch crashes on two of four, the new one on none.
- "vxauto /remove": a pretend installation in Wine (see "Removed or rebuilt").
- The main, crash and setup windows at 100, 125 and 150%, on a 1366x768 screen.
  The crash window does not take the keyboard. Not looked at: the tray menu and
  its "custom version" window, and real Windows themes.

Found by these tests and fixed:
- The crash window cut a long word (a program's own message) at the edge:
  ui_break_words (ui.h) breaks it. "Copy details" still copies it whole.
- The main window with "More" open was 14 pixels too tall for 768 lines at
  150%, and did not count the taskbar: it now uses the work area
  (SPI_GETWORKAREA, as Microsoft's SM_CYFULLSCREEN text advises).
- "0 functions missing, but kernelvx.dll is not installed" for a program that
  names kernel32 twice.
- tests/guishot.c was not DPI-aware, so every picture was of 100%.
- tests/run_wine.sh: Wine links the test prefix's Downloads, Desktop... to the
  user's real ones, and VistaExt's service looks at Downloads. Nothing there was
  changed (checked); the links are now cut first.

Still to do: the new test CD by hand on a real PC.

More sources: /windows/win32/api/winuser/nf-winuser-drawtextw (DT_WORDBREAK
breaks between words only), ...nf-winuser-getsystemmetrics (SM_CYFULLSCREEN),
/windows/win32/api/winreg/nf-winreg-regdeletetreew (from memory: the rights its
key needs).

## Testing on a real PC (2026-12-02)

The test PC is 64-bit with a processor that has no SSSE3, SSE4 or AVX.
- T-1 H, changed, not run: run.cmd by hand set Windows to Safe Mode and relied
  on a RunOnce step to undo it. The VMs log on as the built-in Administrator
  without UAC; on a normal PC that step may lack administrator rights, and
  Windows would keep starting in Safe Mode. By hand the part is now skipped,
  and the test refuses to start where VistaExt is installed.
  DO NOT use a test CD made before this (out/vm/test.iso of 2026-11-23).
  Way out if it happened: in Safe Mode, a command prompt as administrator,
  "bcdedit /deletevalue {current} safeboot", restart.
- The CPU has no SSSE3, SSE4.1/4.2 or AVX. win7-x64 kernelvx, vxload, vxauto
  and vista-x64 kernelvx use none of them (disassembly searched). A modern
  program that needs them stops with 0xC000001D there whatever VistaExt does.
- Next: full build, package.sh, vm.sh testcd.

## Night of 2026-12-03 to 04, branch overnight-2026-12-03

Asked for: one right-click entry, "Open with VistaExt" as easy as possible,
programs that still run once they are installed, automatic error reports with a
switch in the tray icon, everything tested on each Windows.

### New or rebuilt
- **Right-click menu**: one entry for programs and their shortcuts, one for
  folders. It goes through the service, so it asks no administrator question.
- **Automatic error reports** (src/vxauto/reports.c, reportfile.c; kernelvx/
  watch.c): every setup and program VistaExt runs or watches is followed to its
  end. A crash, a start that fails or a setup's error code makes a folder in
  ProgramData\VistaExt Diagnostics\errors, with a text in plain words. On by
  default, switched in the tray icon's menu. Nothing is sent anywhere.
- **wintrvx** (wintrust companion): a program whose header VistaExt changed is
  checked by its untouched original, and only if nothing but VistaExt's two
  header fields differs. Programs that check themselves (Spotify) run.
- **combase**: HSTRINGs have Windows' own layout and reference count (C++/WinRT
  builds and frees them itself); an empty Windows.Data.Json.JsonObject.

### Found with the real setups and fixed
| Where | What happened | Cause | Fix |
|---|---|---|---|
| Spotify, 7 | download failed, codes 50 and 52 | WinINet is told Windows 10 and takes Windows 8's way | Internet Explorer's DLLs get the real version (vxload) |
| Spotify, 7 | stopped without a word | its self-check saw the changed header | wintrvx |
| Spotify, 7 | Spotify.dll did not load | needs a JsonObject | combase/json.c |
| Discord, Vista | updater stopped at once | the Commit of a new shortcut's property store fails on Vista | olevx/shelllink.c |
| Discord, Vista | "tcp open error 10022" | WSA_FLAG_NO_HANDLE_INHERIT is from 7 SP1 | ws2vx, in two steps |
| Discord, Vista | "tcp connect error, Access is denied" | SetFileCompletionNotificationModes needs write access on Vista | kernelvx (measured: tests/vm/afdtest.c) |
| Discord, 7 (and Vista) | its window stayed empty ("The specified procedure could not be found", Discord's renderer_js.log) | its modules discord_utils and discord_voice need functions nothing had: D3DKMTOpenAdapterFromLuid, CoIncrementMTAUsage through ole32, CreateDirect3D11DeviceFromDXGIDevice, the API set security-sddl-ansi, CommandLineToArgvW through shcore, on Vista EnableTraceEx2 | gdivx, d11vx (new), olevx, gen.py, advapivx; each module loaded by itself: tests/vm/loadtest.c |
| Steam, Vista | first start from the setup's last page failed | the setup starts it through Explorer, before the service's 20 quiet seconds | an early look after 3 s (vxauto.c, early_look) |
| Nearly every program, 8 | set up for nothing, told Windows 10 | Windows 8's kernel32 forwards InitOnceComplete, SleepConditionVariableSRW... to an API set; the loader looks in the DLL behind the set, VistaExt looked in the set's stub file, which has fewer names | patchlib.c, resolves(): Windows itself is asked |
| Spotify, 8 | its web installer crashed in vxload.dll; no shortcut | shell32 maps the first 64 KB of an .exe, and VistaExt looked for its import table beyond them | os_win8_maphook.c, whole_image() |
| Discord, 8 | crashed in vxload.dll at the start | the same (two of three reports have the same place) | the same |
| Discord, 8 | crashed in uxtheme.dll before that | uxtheme's numbers 133 and 135 are Windows 10's dark mode functions; Windows 8 has others there | kernelvx: not found by number, if told Windows 10 |
| Spotify and others, 7 and 8 | download fails without the TLS 1.2 settings of KB3140245 | WinHTTP and WinINet of 7 and 8 start with TLS 1.0 | winhtvx, vxload: 1.1 and 1.2 are on for the program; the registry is not changed |
| Steam, 8 | crashed in bcrypt.dll | an algorithm pseudo-handle (0x81), Windows 10 | bcryvx, new |
| Steam, 8 | its pages crashed in libcef.dll | Chromium 126 uses IDWriteFactory3 without looking whether it got one | dwrvx, new. (Not set up for nothing any more, Steam also takes the version of its pages it has for 7 and 8) |
| Spotify, 7 and 8 | had to be started twice | its setup starts by itself, only to say that it requires Windows 10 | the sentence is looked for in a setup before its first start (patchlib.c, vxp_asks_for_ten) |
| Error reports | no dump of a crash in an Electron program | Electron's own handler ends the program before Windows' last filter is asked | in VistaExt's own DLLs the dump is made at once (kernelvx/watch.c); elsewhere in such a program the report has the place, but no stack |

Found by scanning the programs' files with a stricter tools/gapscan.py (it
now looks into .node, .ocx and .pyd files, and asks for each function of an API
set this Windows does not know; before, "the set exists" was enough, and that is
why Discord's modules were missed):
- Spotify on Windows 8.0: RoOriginateLanguageException is from 8.1 (olevx).
- SpotifyLauncher.exe: DnsServiceRegister and its helpers, Windows 10 (dnsvx).
  Registering says "not supported": no Windows before 10 answers mDNS.
- The Epic Games Launcher's dbghelp.dll on Vista: RtlUTF8ToUnicodeN (ntvx).

### What Vista cannot do
Discord's and Steam's download servers accept only TLS 1.2 with AES-GCM. Vista
has no TLS 1.2 at all. KB4019276 (made for Server 2008 SP2) installs on Vista SP2
x64 and adds it to SChannel, but WinHTTP and WinINet do not use it, and SChannel
offers no AES-GCM suite: not after BCryptAddContextFunction, not after a restart
(tests/vm/tlstest.c). The provider's own list is closed even to administrators,
and VistaExt does not force it open. So on Vista Discord opens and says "Update
failed", and Steam says it must be online. A TLS library of VistaExt's own would
be the way; not started, it needs the user's decision.

### Results (build of commit e177d29, VMs, 2026-12-03)
| Test | 7 SP1 x64 | 7 SP1 x86 | Vista SP2 x64 | Vista SP2 x86 | 8 x64 |
|---|---|---|---|---|---|
| Full suite (passed/failed) | 386/0 | 284/0 | 388/0 | 286/0 | 381/0 |
| Uninstall leaves nothing | in the full suite | 49/0 | in the full suite | 50/0 | 54/0 |
| Update from Beta 1.1 | | 57/0 | | 57/0 | |

The release build of Beta 1.4 (only the version number changed, 2026-12-04): the
same numbers in the full suites. Update from Beta 1.3: 7 x64 59/0, Vista x64 59/0,
7 x86 57/0, Vista x86 57/0, 8 x64 58/1. The one failure is Beta 1.3 itself, before
the update: its map hook reads beyond a part of an image mapped alone (fixed in
bdad5d5), and this release's test program checks that. After the update it passes.

Wine and msi tests pass. Program start and end on 7 x86, in microseconds: 2,843
without VistaExt, 3,983 with its file changed, 6,070 and 8,164 in memory (two
runs; before the last new companions 2,964, 3,931, 8,429 and 7,466: no
difference beyond the spread). The real setups: KNOWN_RISKS.md, section 11.

Not tested: 32-bit Windows 8, any 8.1, real hardware and graphics drivers
(so also D3DKMTOpenAdapterFromLuid with a real card), logging in, playback,
voice, games, whether the tray icon reads message boxes of setups that run as
administrator for a standard user, other languages than English.

### More sources (learn.microsoft.com unless noted)
- /windows/win32/seccng/cng-algorithm-pseudo-handles ("Beginning with Windows 10"),
  /windows/win32/api/bcrypt/nf-bcrypt-bcrypthash, -bcryptgenrandom, -bcryptcreatehash
  and -bcryptgeneratesymmetrickey (objects without a buffer: Windows 7),
  -bcryptderivekeypbkdf2 (Windows 7); test values: FIPS 180, FIPS 197, RFC 4231, RFC 6070
- /windows/win32/winhttp/option-flags: "Windows 8 and Windows 7. By default, only SSL3
  and TLS1 are enabled"; KB3140245
- Chromium's base/win/dark_mode_support.cc and github.com/ysc3839/win32-darkmode
  (uxtheme's numbers); the order of IDWriteFactory3's methods: Wine's dwrite_3.idl
- /windows-hardware/drivers/ddi/d3dkmthk/nf-d3dkmthk-d3dkmtopenadapterfromluid,
  ...-d3dkmtenumadapters, ...-d3dkmtopenadapterfromgdidisplayname (Vista: fails
  without a WDDM driver)
- /windows/win32/api/windows.graphics.directx.direct3d11.interop/nf-windows-graphics-directx-direct3d11-interop-createdirect3d11devicefromdxgidevice,
  /windows/win32/api/combaseapi/nf-combaseapi-coincrementmtausage,
  /windows/win32/api/roerrorapi/nf-roerrorapi-rooriginatelanguageexception
- /windows/win32/api/evntrace/nf-evntrace-enabletraceex2 and -enabletraceex (how
  the arguments of one become the other's), ns-evntrace-enable_trace_parameters
- /windows/win32/api/windns/nf-windns-dnsserviceregister, -dnsserviceconstructinstance
- /windows-hardware/drivers/ddi/ntifs/nf-ntifs-rtlutf8tounicoden, -rtlunicodetoutf8n
- /windows/win32/api/winsock2/nf-winsock2-wsasocketw: the flag is "supported on
  Windows 7 with SP1, Windows Server 2008 R2 with SP1, and later"
- /windows/win32/api/winbase/nf-winbase-setfilecompletionnotificationmodes; mio's
  src/sys/windows/afd.rs (github.com/tokio-rs/mio)
- /windows/win32/secauthn/prioritizing-schannel-cipher-suites,
  /windows-server/security/tls/manage-tls,
  /windows/win32/api/bcrypt/nf-bcrypt-bcryptaddcontextfunction,
  /windows/win32/secauthn/tls-cipher-suites-in-windows-7
- microsoft.com/en-us/security/blog/2017/07/20/tls-1-2-support-added-to-windows-server-2008/
  (off by default; Vista not mentioned), catalog.update.microsoft.com KB4019276.
  Its article on support.microsoft.com is gone (404).
- /windows/win32/api/winnt/ne-winnt-token_information_class,
  /cpp/intrinsics/fastfail
- /windows/win32/shell/appids, /windows/win32/properties/props-system-appusermodel-id
- /windows/win32/api/mscat/nf-mscat-cryptcatadminacquirecontext2,
  ...nf-mscat-cryptcatadmincalchashfromfilehandle2,
  /windows/win32/api/wintrust/ns-wintrust-wintrust_data, ...wintrust_file_info
- github.com/microsoft/cppwinrt strings/base_string.h (HSTRING); CEF's
  cef_certificate_util_win.cc and bootstrap_win.cc; Wine's windows.data.json.idl
- /windows/win32/api/shobjidl_core/nf-shobjidl_core-icontextmenu-querycontextmenu,
  /windows/win32/shell/context
- /windows/win32/api/minidumpapiset/nf-minidumpapiset-minidumpwritedump,
  /windows/win32/api/errhandlingapi/nf-errhandlingapi-seterrormode,
  /windows/win32/api/winbase/nf-winbase-getnamedpipeclientprocessid
- /windows/win32/winauto/event-constants, /windows/win32/api/winuser/nf-winuser-setwineventhook,
  /windows/win32/api/oleacc/nf-oleacc-accessibleobjectfromwindow
- /windows/win32/msi/error-codes, /windows/win32/api/shellapi/nf-shellapi-shell_notifyiconw
- /windows/win32/api/winbase/ns-winbase-file_basic_info, /windows/win32/api/fileapi/nf-fileapi-setfiletime
- /cpp/build/reference/error-handling-and-notification, /cpp/build/exception-handling-x64
- /windows/win32/secauthn/protocols-in-tls-ssl--schannel-ssp-, KB3140245
- /windows/win32/dlls/dynamic-link-library-search-order: of a known DLL "the
  system uses its copy" (the early look relies on it)
- nsis.sourceforge.io/StdUtils_plug-in: ExecShellAsUser is "ShellExecute() as
  NON-elevated user from elevated installer". How it does that the page does not
  say; that Steam.exe comes from Explorer was concluded from the logs.

## Night of 2026-12-04 to 05, branch overnight-2026-12-04

Not pushed. `main` and Beta 1.4 are as they were.

### Two bugs of the released Beta 1.4
- **Installing again before the restart** removed VistaExt's files and service. Fixed in b16b7b7.
- **Updating** patched programs with a Windows 10 header on disk and they did not start any more (Spotify, Discord). Fixed in 0100ece; a program 1.4 did this to is repaired by the update.

### New or rebuilt
- The windows follow each Windows: main window, tray flyout, crash window, setup as Windows' own wizard, icons (3781190, 2db00f1, d2a69ef).
- TLS 1.2 on Vista for programs VistaExt runs, with BearSSL (f56b921). On 7 and 8 the Windows 10 way of asking for TLS is translated to Windows' own (e3d10a7).
- SHA-256 file signatures on Vista (eaad56b), Windows 7's folder listing options on Vista (e05ddcd), a second job for a process on Vista and 7 (4a0f018).
- Font fallback and the sandbox switch for Chromium 152 and later (98b09f1).
- Setups that refuse this Windows, and programs Windows could not start, are set up and offered again (302f852, d917ed4).
- `dcomp`, `ncrypt` and `tbs` companions; services are looked at when they are registered (f693838, ef26b0b).

### Mistakes of that night worth remembering
- `findstr "A: B"` searches for `A:` **or** `B`. A clean-up line with it deleted every service of the Windows 7 test VM. Use `findstr /c:"..."`.
- `tools/addwinexports.py` dropped the export numbers of every DLL that was not in the given folder. Found in the diff, restored, and the tool fixed.
- A key press can go to Vista's Start menu instead of a message box. Earlier "failures" of Signal and Obsidian on Vista were this; use clicks.

### Sources (learn.microsoft.com unless noted)
- /windows/win32/uxguide/: vis-layout, win-wizards, winenv-ctrl-panels, winenv-notification, ctrl-command-links, vis-icons
- /windows/win32/secauthn/: "Creating a Secure Connection Using Schannel", InitializeSecurityContext (Schannel), EncryptMessage, DecryptMessage; /windows/win32/api/schannel/: SCHANNEL_CRED, SCH_CREDENTIALS; CertVerifyCertificateChainPolicy; RFC 5246
- "Windows Authenticode Portable Executable Signature Format"; CryptInstallOIDFunctionAddress
- /windows/win32/api/tbs/nf-tbs-tbsi_getdeviceinfo, ns-tbs-tpm_device_info, /windows/win32/tbs/tbs-return-codes
- /windows/win32/api/ncrypt/nf-ncrypt-ncryptcreateclaim, -ncryptverifyclaim (Windows 10)
- ApiInformation.IsApiContractPresent
- Electron `electron_api_app.cc`; Chromium's DirectWrite font proxy and `sandbox_win.cc`; Skia's `SkFontMgr_win_dw.cpp`
- From measurements or disassembly, no page read: nested jobs, `FindFirstFileExW` levels on Vista, DirectComposition's functions, Delphi's AVX check, Windows 7's `bcrypt.dll`

## 2026-12-05: Windows 11 retest and UI audit, branch overnight-2026-12-04

Beta 1.5 released from `main` (02c9c13) in the morning; what follows is on the branch, not pushed.

### Windows 11 chosen for the whole PC (f3e7955)
- Firefox's pages load on Vista, 7 and 8: its own sandbox switches are set for it (a security trade-off, KNOWN_RISKS.md "Windows 11 retest").
- Brave's first start, Chromium's `REG_NOTIFY_THREAD_AGNOSTIC`, Firefox's wordless setup refusal on Vista, Chromium setup success codes, sign-out `0xC0000142` and report logs matched by name: see the same section.

### UI audit (995c95e)
Read again: vxprop, vxcenter, vxtray, vxwatch, setup. Found and fixed (M unless noted):
- Window: Apply with a typed path saved the previous program's settings for the new one.
- Window and Properties tab: unticking a setting the program's folder also has did nothing (the program's empty value was deleted, the folder's counted again). A program's own "nothing" is now saved as `DEFAULT`; older versions skip the unknown word, which means the same. Wine test.
- Setup: when the restore point failed and the user chose not to install, the wizard could not be closed.
- Properties tab (L): a declined administrator question left no word; a settings-only change that did not save counted as done.
- Tray (L): a second change could start while one ran; Save diagnostics asked for administrator rights with its script missing.
- Crash window (nit): a custom version showed as "Custom".

### Mistakes worth remembering
- `pkill -f apprun2.sh` inside a command line that contains "apprun2.sh" ends that command's own shell. Use `pgrep -f 'apprun2[.]sh'`.
- Test VMs' live disks grow by 10 GB and more with each round of app installs; the disk filled up. Watch the free space during app rounds.
- A test `cmd | grep -q` under `pipefail` reports the first command's exit code: use `${PIPESTATUS[1]}`.

## 2026-12-10: the API companions read again; updates per Windows

Asked for: bugs, stability, speed and UI in the API layer; and which Microsoft updates and runtimes each Windows should have, with the security ones for the web. The list is `docs/UPDATES.md`.

Read again: `secvx` (all), `kernelvx` `synch.c`, `pool.c`, `thread.c`, `memory.c`, `bcryvx`, `bcryptprimitives`, `uservx` (DPI, input). PERF_AUDIT.md's items were checked against the code: the ones still meaningful after the rebuild are in (export cache kept for Windows' DLLs, `GetProcAddress`'s recent answers, the log handle kept open).

- `SetThreadpoolWaitEx` (Vista, 7), M: a wait on a process or thread that had ended, whose handle the program then closed, could be answered "cancelled" (TRUE) when the same handle number had meanwhile been given to another process or thread still running. Callers free the callback's data on TRUE: a use-after-free. The process's or thread's id is now kept with the setting and compared. Wine test (the number is given out again there, so the case is really tested).
- `secvx` (Vista), L: 3DES is no longer offered (Sweet32, CVE-2016-2183; Chrome 93 removed it, Firefox 93 disabled it: developer.chrome.com "Deprecations and removals in Chrome 93", Mozilla Security blog 2021-10-05).
- `secvx` (Vista), L: a program that allowed only TLS 1.3 got TLS 1.2 without being told. Such credentials now go to Windows, which refuses them, as on 7 and 8.
- Docs: `secvx` was described as giving TLS 1.3; BearSSL has none. LAYOUT.md corrected.
- Still open: AUDIT O7 (custom DNS servers through `DnsQuery`'s reserved parameter: Microsoft's page says only "reserved", so it needs real Vista and 7); REVIEW K-4, K-6, K-9 as before.
- Vista SP2 x64 suite with these changes: 446 passed, 2 failed. Both failures are "CreateProcessW: the child is in the job of its list" (job lists, ec1031c), only in the two `vxtest` runs right after the normal restart that follows Safe Mode; the same check passed in the 43 other runs. Not looked into yet; likely the test then runs inside a job already (Vista has no nested jobs).

## 2026-12-11: Windows 8 updated as far as it goes; Beta 1.6

Asked for: "focus on updating windows 8". Microsoft's updates for 8 ended in 2016, but Windows Embedded 8 Standard, the same Windows, had them until July 2023, for x86 and x64. Tried on the Windows 8 x64 test VM from its clean install (`tools/getdeps.py`, plan `win8`; `docs/UPDATES.md`, "Windows 8"):

- Install on 8: servicing stack KB5027575, then (after a restart; before it the rollup fails with 0x800F082F) the last monthly rollup KB5028232 (kernel 6.2.9200.24374); KB3140245 for TLS 1.2 in WinHTTP; .NET 3.5 from the DVD and its rollup KB5028869; .NET 4.6.1; D3DCompiler_47 (KB4019990); the Visual C++ runtimes to 14.44.35211; DirectX June 2010.
- Do not: Internet Explorer 11 for Embedded 8 / Server 2012 (KB4492872) is "not applicable"; .NET 4.8's installer refuses 8 (5100), and its Embedded 8 package KB4486081 installs without changing a file (`clr.dll` stays 4.5) and then makes 4.8's installer think it is there. Microsoft's Easy fix for KB3140245 refuses 8 (its condition: 7, or 8 as a server).
- Result: Windows' own HTTPS reaches microsoft.com, discord.com and Spotify's downloads (before: only google.com); .NET's too. Steam's store still fails through Windows (12175); 8's SChannel has no ECDHE-RSA-AES-GCM suite (Microsoft Learn, "TLS Cipher Suites in Windows 8"), the likely reason.
- VistaExt's update check (`prereq.h`) on 8: the rollup with its servicing stack when the kernel is older than 6.2.9200.24374 (MS17-010 is in it, so that entry is not shown twice), and KB3140245 with Microsoft's page for the registry value instead of the Easy fix.
- Test tools: `vm.sh deps` for Windows 8 (.NET 3.5's source from the VM's own DVD, read with 7z: the DVD is UDF); `VX_VM_RAM=1` puts a run's disk in memory and keeps only the result, compressed (the home disk has about 20 GB free); `vm.sh run <vm> <script.cmd>` for looking at something inside a VM; `getdeps.py` removes links to packages a plan no longer has.
- Legacy Update was tried for all VMs at the user's request and dropped at their request: updating every VM through it needs more disk space than there is.
- Version 1.6.0, "Beta 1.6".
- VistaExt's suite on the updated Windows 8 x64 first failed 47 runs: `SetProcessMitigationPolicy` passes Windows 8's own answer on, and the updated Windows refuses making a protection weaker again and DEP for a 64-bit process (error 50; Microsoft Learn: "cannot be made less restrictive", SetProcessDEPPolicy "supported for 32-bit processes only"). The test now reports Windows' answer on 8 and checks VistaExt's own on Vista and 7 as before.
- "ten: the service sets it up by itself" read the program's entry once, as soon as there was one; while the file is still being copied its header cannot be read and the entry names vxrun.exe, vxrunc.exe after. The test waits for the final one and writes the entry to the log if it never comes.
- Vista's 2 failures after the Safe Mode restart: the test now tells apart a run inside a job its children cannot leave (Vista and 7 have no nested jobs: Microsoft Learn, "Nested Jobs"), where VistaExt leaves the child out of the second job on purpose; it reports that instead of failing.

## 2026-12-11, after Beta 1.6: Vista and 7 updated as far as they go for free

Asked for: after the release, the other Windows versions. Vista's and 7's update plans had stopped short of the last free security updates; they were run from the clean installs as Windows 8's was (`VX_DEPS_OUT=deps-new.qcow2`: the earlier baselines kept).

- Windows 7 SP1 x64: servicing stack KB4536952, then the monthly rollup KB4534310 (2020-01, the last free one) install; `ntoskrnl.exe` and `srv.sys` 6.1.7601.24545, as its file list says. Windows' own HTTPS then reaches discord.com too. VistaExt's suite: 446 of 446.
- Vista SP2 x64: Server 2008 SP2's updates install: servicing stack KB4493730, SHA-2 support KB4474419 v4 (one 2019 report said Vista refuses it; with KB4493730 first it did not), servicing stack KB4536953, rollup KB4534303 (2020-01). `ntoskrnl.exe` and `srv.sys` 6.0.6003.20708; Windows says build 6003 (`CurrentBuildNumber` 6003, `CurrentBuild` stays 6002). WinHTTP then reaches microsoft.com, google.com, Spotify (before: nothing); WinINet and AES-GCM sites still not.
- `prereq.h`: on Vista, SHA-2 support (Server 2008's) and the updates to 2020; on 7, the updates to 2020 (kernel versions above); the MS17-010 entry is not shown with them (they contain it).
- Found by the suite on build 6003, M: Server 2008's later ole32 loads COM objects with `LOAD_WITH_ALTERED_SEARCH_PATH | LOAD_LIBRARY_SAFE_CURRENT_DIRS` (0x2008, read from its code; before: 8). VistaExt's Vista fix for a name without a folder after `SetDefaultDllDirectories` matched 8 only, so on updated Vista a program that asks for safe DLL folders (Inno Setup's setups) got no shortcut object again (0x80070057). The fix takes 0x2008 too and keeps 0x2000 where Vista takes it. Windows alone fails both ways on both builds (measured with a probe, no VistaExt).
- Tests: msifix lowers an installer's build check to this Windows' build (6003 there), the test expected 6002; `CurrentBuild` 6002 at build 6003 is Windows' own.

## 2026-12-12: Windows 8.1, 32-bit 8, Windows 10 APIs for Qt 6; Beta 1.7

- Windows 8.1 (x86, x64) and Windows 8 x86 VMs. Fixed for them: the 32-bit
  system-call stub shape, the version-4 API-set map, 8.1 refusing cookie-less
  images that ask for 6.3+ (startproc.h; probe10 now has a cookie, tests/vm/loadcfg.c).
- Windows 10 APIs added from what 60 real programs import: IsApiSetImplemented,
  ApiSetQueryApiSetPresence (src/common/apiquery.c), feature staging,
  UiaRaiseNotificationEvent, an icuuc stand-in, the UISettings class
  (src/combase/uisettings.c), Qt 6 GDI fonts, and set imports resolved by
  gen.py from third_party/apiset-imports.txt.
- An adversarial review of that batch found 8 problems; all fixed (alias
  match, the resolver's architecture and companion checks, unnamed sets, the
  exact accent colour, RoActivateInstance on 8, an inherited QT_QPA_PLATFORM;
  Qt on msvcrt.dll documented in KNOWN_RISKS).
- Suites (2026-12-12): Vista x86 327/327, x64 448/448; 7 x86 325/325, x64
  446/446; 8 x86 318/318, x64 439/439; 8.1 x86 316/316, x64 437/437. Wine passes.
- tests/vm/run.cmd now shows the result in a window of its own before the
  result picture (on 7 and 8 the console was behind or scrolled); this change
  was made after the suites above and has not run yet.
- Version 1.7.0, "Beta 1.7".

## 2026-12-12, after Beta 1.7: installing programs as a normal user would

Asked for: fix what stops a normal user installing programs. Real setups were
run in the VMs by double-click or with their silent switches (Brave and Chrome
online, VS Code, Obsidian, Discord, GIMP, Chrome and Edge MSI).

- Brave's online setup (Omaha) on 7: "No update is available" (0x80040809,
  no answer from its server for this Windows). Omaha's setups (the
  "Gact2.0Omaha" tag, vxp_omaha_setup) are now told the chosen version when
  one is told. Brave installs and starts on 7 and 8.1.
- VS Code's user setup, Inno Setup, refuses 7 and 8.1 ("does not support the
  version of Windows"). It is Microsoft-signed, and Microsoft's signed setups
  were never told. Now only Microsoft's parts of Windows and runtimes
  (microsoft_component: updates, VC++, .NET, DirectX, WebView2 ...) are left
  alone; a Microsoft application's setup is treated as anyone's. VS Code:
  refused, "Start it again", installed on 7 and 8.1.
- A setup that is told the version now passes it on to a helper it unpacked
  just now, whatever its name (before: NSIS uninstallers only). NVIDIA's app
  setup checks the version in such a helper (NVAPP2\setup.exe); NVIDIA's
  setup itself was not run in a VM.
- A program importing a driver-named DLL (WINSPOOL.DRV) counted as unable to
  start by itself: ".dll" was added to every name. CEF programs got the
  Chromium flags for nothing.
- Squirrel's SquirrelTemp\Update.exe is registered to be watched before it
  exists; if the file that comes cannot start by itself (Discord's on Vista),
  it is now set up. Discord installs and starts on Vista.
- A name the program's own DLL lacks (Steam's tier0 mid-update) no longer
  makes the program "need VistaExt"; only app-local API-set DLLs are checked.
- ARM64 programs in a setup's folder (Brave's ...Arm64.exe helpers) are left
  out.
- Inno Setup 5's refusal ("requires Windows version 6.1 or later") is
  recognised as naming a version.
- Obsidian on Vista: refused, "Start it again", its wizard runs. GIMP 3 on
  Vista installs (/ALLUSERS; without it Inno asks who to install for).
- Not fixed: Edge's MSI on 7 (its embedded updater, run by msiexec as a
  custom action, ends with 0x8007007F); Chrome's first-run page on 7 shows
  cards without text (not checked further).
- Tests: tests/vm/run.cmd checks a program importing winspool.drv runs by
  itself (drvimp.exe, built by vm.sh), a told setup's new helper of another
  name is told too, and an Omaha-tagged setup is registered as a setup.
- Suites (2026-12-12, with these changes): Vista x86 330/330, x64 451/451;
  7 x86 328/328, x64 449/449; 8 x86 321/321, x64 442/442; 8.1 x86 319/319,
  x64 440/440. Wine passes.
