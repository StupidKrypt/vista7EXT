# VistaExt code audit (2026-11-24)

Findings, file by file, before any fix. Severity: **H** high (crash, a working
program broken, security), **M** medium (wrong in some cases, leak, race),
**L** low (cleanup, slow path, outdated). Each has an ID used by the fixes.

Method for "every API against every Windows": `tools/apicheck.py` (new)
checks every file of every build (out/<os>-<arch>) against copies of the
real system folders read from the test VMs' disks (out/apps/sys: Vista SP2,
7 SP1, 8 RTM, each bare and with KB2533623 + the C runtime; 64-bit System32
and 32-bit SysWOW64), the way the loader resolves imports, forwarders and
API sets.

## Status after the fixes (2026-11-27)

Verified with: the build (all six), tests/run_wine.sh (all pass),
tools/apicheck.py (no static import missing anywhere; no forwarder that
Windows resolves but VistaExt's copy breaks; the forwarders left that do
not resolve on a *bare* system are names an update adds, kept for updated
PCs). **Not verified on real Windows: VM testing is paused.** Everything
marked "fixed" needs the VM round ("test again") and your hardware test.

| ID | Outcome |
|---|---|
| A1 | OK (nothing to fix) |
| A2, A3, A4, A5 | fixed: third_party/forward-fixes/<os>-<arch>.txt (made by `tools/apicheck.py --fixes` from the real system files) - a forwarder no copy of that Windows resolves points at Windows' own host where its API-set schema has one (Windows 8: kernelbase, shcore, cfgmgr32), else is left out; tools/gen.py applies the list |
| A6 | fixed: stale out/*/vxapi removed; apicheck skips it |
| C1 | fixed: the folder is opened without following links; one that is not VistaExt's is moved aside and a new one made (nothing changed by name) |
| C2 | fixed: rep movsb / rep stosb |
| C3 | fixed: non-ASCII letters folded with ntdll's RtlUpcaseUnicodeChar |
| C4 | fixed: output buffer as long as the text |
| C5, U3 | kept: wsprintf truncates, never overruns; buffers sized for their texts. Replacing ~150 calls is churn without a defect |
| C6, U4 | fixed: SHGetKnownFolderPath through vx_shared_folder (diag.c) |
| V1, S1 | fixed: pipe created "O:SY" and first instance with FILE_FLAG_FIRST_PIPE_INSTANCE; every client (src/common/pipeclient.c, vxload's own) checks the owner is SYSTEM before sending anything, and connects with SECURITY_IDENTIFICATION unless the service must act as it |
| V2 | fixed: connect, write and read bounded (30 s for PREPARE, 10 min for a switch) |
| V3, V4 | fixed earlier in this session (Vista WOW64 stubs; Windows\Temp) |
| V5 | correction: the second query runs only for image mappings; no change |
| V6 | fixed: the verifier's callback rewrites only if the DLL notification could not be registered |
| K1 | fixed: vxload's NtCreateUserProcess hook in every process VistaExt runs (children already registered and Windows' own programs are not asked about); kernelvx's CreateProcess wrappers skip asking when vxload is there; ShellExecute still asks (an elevated start is made by AppInfo); Windows' space rule for unquoted paths; no 260-character limit in CreateProcessA |
| K2 | verified correct: Vista SP2's own RtlAcquire/ReleaseSRWLockShared/Exclusive (x86 and x64, disassembled from the VM disks) use 0 -> 0x11 / 0x11 -> 0 and bit 0, as VistaExt assumes; no change |
| K3 | fixed: LOAD_LIBRARY_SEARCH_* emulation searches exactly the folders named, in Microsoft's order; never the standard search |
| K4 | kept, documented: AddDllDirectory still adds to PATH, because the DLLs loaded from such a folder find their own dependencies through it (as Windows' implementation finds them in the user folders); without PATH those would break. The cost: child processes inherit the PATH entry |
| K5 | fixed: masks kept in a fixed table |
| K6 | fixed: the last region looked up is remembered |
| K7 | documented in sysinfo.c |
| K8 | fixed: trailing dots/spaces removed unless PATHCCH_DO_NOT_NORMALIZE_SEGMENTS |
| K9 | fixed: progress routine translated (stream started, chunk finished; same answer values) |
| K10, K11 | kept / OK |
| O1 | fixed: System32 by full path (olevx, uservx) |
| O2 | fixed: cookies are VistaExt's records; no handle leak |
| O3 | fixed: NULL checks |
| O4 | fixed: DPI cached |
| O5 | fixed: DPI argument honoured; exclusion rectangle avoided |
| O6 | fixed: the work's reference taken under the list lock |
| O7 | open: needs a check on real Vista/7 (custom DNS servers) |
| O8 | kept, documented |
| P1 | fixed: oobe and sysprep are not counted as "Windows has this name" |
| P2 | fixed: entries checked against size and time; emptied between pieces of work and when large; replaced entries retired, not freed, during a look |
| P3 | fixed: marker searched in the resource section only |
| P4 | fixed: the program file is read only if its folder has a DLL larger than it |
| P5 | fixed: KnownDLLs read from the registry (plus the fixed list) |
| P6 | kept, documented (KNOWN_RISKS) |
| S2 | fixed: PREPARE only from programs VistaExt runs (registered, or a patched file in their folder) or an administrator |
| S3 | fixed: 64 requests at a time |
| S4 | kept by design (documented) |
| S5 | fixed: the worker watches VistaExt's own values only |
| S6 | fixed: logged |
| U1 | fixed: unpacked into a folder only SYSTEM and Administrators can write (owner Administrators, protected ACL, never an existing name); same for the uninstall copy |
| U2 | fixed: srclient.dll from System32; SetDefaultDllDirectories(SYSTEM32) at start, SetDllDirectory("") where Windows lacks it |
| X1 | fixed for vxload (os_win7_win8_apisetmap.c, os_win8_maphook.c, built only into those Windows; vxload_int.h); kernelvx's per-Windows code stays in "#if VX_OS" guards per function, which the generator matches |

Found while fixing (new):
- **R1 H** fixed: the service used the patch library from several threads at
  once (each pipe request, the worker) while its caches and name buffers are
  shared: possible heap corruption. One recursive lock around its entry points.
- **R2** fixed: setup's remove_tree followed a junction inside its folder
  (running as administrator, that deletes the target's files); it removes
  only the link now.
- **R3** performance: programs that run by themselves are remembered by the
  service (path, size, time), so a helper started again and again is looked
  at once.

## Cross-cutting: API availability (tools/apicheck.py)

- **A1 (OK)** No static import of any VistaExt file is missing on any target:
  every .exe and .dll loads on bare and updated Vista SP2, 7 SP1 and 8, x86
  and x64. No delay import missing either.
- **A2 H** API-set copies whose forwarders point at a DLL that lacks the
  function on that Windows, although Windows' own API-set schema resolves
  it: a program VistaExt runs that imports one of these fails to start with
  VistaExt but starts without it. Windows 8: 26 functions (e.g.
  api-ms-win-core-shlwapi-legacy-l1-1-0!IsCharBlankW -> shlwapi, which
  lacks it on 8; Windows 8 has it in kernelbase), Windows 7: 1-3
  (IStream_Copy/IStream_ReadStr in api-ms-win-downlevel-shlwapi-l2-1-0 with
  the updates). Two causes: the generator (tools/gen.py) points forwarders
  at a fixed DLL instead of where that Windows has the function, and vxload
  / vxpatch redirect an api-ms-* import to VistaExt's copy even when
  Windows' own API set already resolves every imported function.
- **A3 M** Generator bug: vxs-ms-win-core-localization-l1-1-0!
  GetCPFileNameFromRegistry forwards to kernelvx, which does not export it
  (broken on every Windows).
- **A4 L** About 400-540 kernelvx exports per build forward to kernel32 names
  that Windows lacks (Windows 10-only names such as AllocLSCallback): a
  program importing one fails with or without VistaExt, so no regression,
  but vxload counts them as "exported" when choosing a copy (see A2) and
  GetProcAddress on kernelvx finds a name that cannot resolve. Should be
  dropped per build.
- **A5 L** Further forwarders to DLLs/functions that no target has
  (gamingtcui, Windows 10 COM/WinRT functions in combase/combvx, setupapi
  CM_* property functions, gdi32 D3DKMT* on Vista): same failure with or
  without VistaExt; dropped with A4.
- **A6 L** out/<os>-<arch>/vxapi: stale build output of the 1.2 approach
  (not built, not packaged any more); clean it.

## src/common

- **C1 M** diag.c secure_dir: checks "not a link" with GetFileAttributes,
  then calls SetNamedSecurityInfo by name. Between the two a user can put a
  junction there (ProgramData lets users create folders), and the service
  (SYSTEM) then sets owner and access list on the junction's target: a
  user can make the service rewrite the access list of an arbitrary folder
  (denial of service; users only get read). Fix: open the folder once with
  FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, check the
  handle, SetSecurityInfo on the handle.
- **C2 L** common.c memset/memcpy/memmove are byte loops; patchlib copies
  whole program files with them (msedge.dll 340 MB). Word-sized or
  `rep movsb` copy.
- **C3 L** vx_wcsicmp / all path compares fold ASCII only: non-ASCII letters
  in paths (C:\Users\Jürgen) compare case-sensitively. Windows compares file
  names with its upcase table (CompareStringOrdinal(..., TRUE), Vista+;
  RtlEqualUnicodeString in ntdll-only code).
- **C4 L** console.c con_write: lines over 4096 bytes in UTF-8 are dropped
  when output is redirected (WideCharToMultiByte fails on a small buffer).
- **C5 L** wsprintfW/wvsprintfW used for logs and paths: Microsoft
  documents a 1024-character output limit and recommends StrSafe
  (StringCchPrintf). Output is truncated, not overrun, but long paths in log
  lines get cut.
- **C6 L** diag.c uses SHGetFolderPath (documented as deprecated; works on
  every target). SHGetKnownFolderPath(FOLDERID_ProgramData) is Vista+.

## src/vxload/vxload.c

- **V1 H (security)** ask_service (watch mode), like kernelvx's
  CallNamedPipeW and the tools' pipe clients, opens \\.\pipe\VistaExt
  without checking who serves it and with the default impersonation level.
  When VistaExt's service is not running, any user can create that pipe
  first and then impersonate an elevated setup that connects (classic named
  pipe squatting -> elevation). Fix: client checks the pipe's server
  process (GetNamedPipeServerProcessId / FSCTL_PIPE_GET_PIPE_ATTRIBUTE
  "ServerProcessId") is VistaExt's service before writing anything, and/or
  connects with SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION where
  impersonation is not needed.
- **V2 M** ask_service / kernelvx PREPARE: the reply is read without a time
  limit (CallNamedPipe's timeout only covers connecting). A service stuck in
  a long registration blocks the program's CreateProcess for as long.
  Bounded read (overlapped + wait with timeout + cancel).
- **V3 (fixed, unverified)** stub_length: Vista's WOW64 stub form (no
  "add esp,4") was unknown, so on 64-bit Vista no ntdll hook was installed
  in 32-bit programs (watch mode, version registry hook, Windows 8 map
  hook n/a). Form read from Vista SP2 x64's SysWOW64\ntdll.dll; all 395
  stubs with arguments now match. Not yet VM-tested.
- **V4 (fixed, unverified)** in_windows / in_windows_nt treated
  C:\Windows\Temp as Windows' own (installers running as SYSTEM unpack
  there). Not yet VM-tested.
- **V5 L** hook_mvs (Windows 8): two NtQueryVirtualMemory calls for every
  NtMapViewOfSection, also data mappings (Chromium maps shared memory
  often). Cheap filter first (the section's attributes) would save it.
- **V6 L** rewrite() runs twice per DLL on Vista/7 (verifier callback and
  DLL notification); harmless (second pass finds nothing), small cost.
- **V7 OK** Offsets (PEB ApiSetMap 0x68/0x38, version fields, TEB, KUSER)
  match the public symbols; API-set map version 2 handling matches 7 and 8
  RTM; 8.1 (version 4) left alone. LdrRegisterDllNotification exists in
  Vista's ntdll (apicheck: no missing import).

## src/kernelvx

- **K1 H** Programs VistaExt fully runs ask the service about a child only in
  kernelvx's CreateProcessA/W. Children started any other way are never
  looked at before they start: ShellExecute(Ex) (shell32 calls kernel32
  directly), CreateProcessAsUser/WithToken, any Windows DLL starting a
  process. That is the same gap as the Discord error, for updaters and
  launchers VistaExt runs. Also wrong for the calls it does see:
  - an unquoted path with spaces ("C:\Program Files\x\y.exe -a") resolves to
    "C:\Program.exe"; Windows tries each space boundary in turn;
  - CreateProcessA converts into MAX_PATH buffers: a command line over 260
    characters (common) is dropped and nothing is asked.
  Fix: the NtCreateUserProcess hook from watch mode, in every process
  VistaExt runs (vxload installs it): it sees every start, with the image
  path Windows already resolved. The CreateProcess wrappers then only keep
  what else they do.
- **K2 H? (to verify)** synch.c TryAcquireSRWLockShared/Exclusive (Vista
  build) write the lock word themselves, assuming Vista's SRW lock layout
  is Windows 7's (shared count << 4 | 1). If Vista's encoding differs
  (ReactOS's Vista-style SRW uses an extra "shared" bit), a lock taken here
  and released by Vista's ReleaseSRWLockShared corrupts it. Verify by
  disassembling RtlAcquireSRWLockShared/RtlReleaseSRWLockShared in Vista
  SP2's own ntdll.dll (x86 and x64, from the VM disk). Discord's Update.exe
  uses these.
- **K3 M** load_ex (Vista, and 7 without KB2533623): LOAD_LIBRARY_SEARCH_*
  flags other than SYSTEM32 alone (APPLICATION_DIR, USER_DIRS,
  DEFAULT_DIRS, combinations) fall back to the standard search order, which
  includes PATH (and the current folder unless SetDllDirectory("") ran):
  weaker than the program asked for (DLL planting). Should search exactly
  the folders the flags name.
- **K4 M** AddDllDirectory emulation prepends to PATH: inherited by every
  child process (a different DLL search for programs VistaExt does not
  run). Should be kept in the process (searched by load_ex) instead.
- **K5 L** UpdateProcThreadAttribute (Win7/Win8 lenient branch) leaks a
  4/8-byte copy per call (once per child process). A small table of the few
  distinct masks avoids it.
- **K6 L** watch_veh: every access violation in the program (Java's,
  .NET's and WebAssembly's are deliberate and frequent) costs two system
  calls (VirtualQuery + NtQueryVirtualMemory for the module name).
- **K7 L** QueryUnbiasedInterruptTime (Vista) returns the biased interrupt
  time (includes time asleep); QueryInterruptTimePrecise returns the coarse
  one. Documented differences, not stated in the code.
- **K8 L** PathCchCanonicalize(Ex) never removes trailing dots/spaces from
  segments; Windows does unless PATHCCH_DO_NOT_NORMALIZE_SEGMENTS.
- **K9 L** CopyFile2: the progress routine (which can also cancel) is
  ignored.
- **K10 L** DllMain reads the registry (advapi32), queries the parent
  process and creates a mapping and a thread: allowed (advapi32 is a static
  import, initialized first) but more than Microsoft's DllMain guidance
  recommends; keep, note.
- **K11 OK** WaitOnAddress/WakeByAddress, the barrier, thread-pool Ex
  emulation, power requests/notifications, xstate, sysinfo, processor
  groups, file information classes: logic checked, no defect found.

## The other companions (uservx, advapivx, shellvx, ntvx, ws2vx, versvx, uenvvx, combase/combvx, shcore/shcrvx, d3d12/d3dvx, dxvx, bcryptprimitives, kernelbase, olevx, dnsvx, winhtvx, cfgmgrvx)

- **K1 (correction)** shellvx already asks the service before
  ShellExecute(Ex) the program calls itself (and .NET's Process.Start,
  which finds shellvx's through kernelvx's GetProcAddress). Still missed:
  starts made inside Windows' own DLLs (COM, shell verbs, IFileOperation),
  CreateProcessAsUser/WithToken, and the path problems in K1. The
  NtCreateUserProcess hook remains the right single fix.
- **O1 M** olevx RoGetAgileReference loads "combase.dll" and "combvx.dll" by
  bare name: the standard search order (program folder, current folder,
  PATH) applies, so a same-named file there is loaded into the program.
  Load from System32 by full path. (Same pattern, lower risk: uservx's
  LoadLibrary("kernelvx.dll"), olevx/wmi's "oleaut32.dll" - oleaut32 is a
  KnownDLL, so that one is safe.)
- **O2 L** combase CoIncrementMTAUsage: one event leaks if the other fails to
  be created; waits for its helper thread (deadlock if called from a
  DllMain); CoDecrementMTAUsage with a stale cookie signals whatever handle
  now has that value.
- **O3 L** Null-pointer crashes where Windows returns an error:
  GetRestrictedErrorInfo / RoGetMatchingRestrictedErrorInfo (info NULL),
  GetCurrentInputMessageSource / GetCIMSSM (NULL),
  GetDisplayAutoRotationPreferences / GetAutoRotationState (NULL),
  GetProcessDpiAwarenessInternal (NULL).
- **O4 L** shcrvx GetDpiForMonitor/scale factor asks a screen DC on every
  call (uservx caches it; the system DPI cannot change within a session on
  Vista/7).
- **O5 L** AdjustWindowRectExForDpi and SystemParametersInfoForDpi ignore the
  DPI argument (correct only at the system DPI); CalculatePopupWindowPosition
  ignores the exclusion rectangle.
- **O6 L** winhtvx: a resolver closed on one thread while another thread
  calls WinHttpGetProxyForUrlEx on it can be freed in between (a program
  bug, but a crash instead of an error). Status-callback records are a
  linear list searched on every WinHttpSetStatusCallback/CloseHandle.
- **O7 L (to verify)** dnsvx passes custom DNS servers through DnsQuery_W's
  4th parameter (IP4_ARRAY); Microsoft documents it as reserved in current
  docs. Verify on Vista/7 that it is honoured; else refuse custom servers
  with ERROR_NOT_SUPPORTED as for IPv6 ones.
- **O8 L** olevx WMI wrapper: each object an enumeration returns costs a
  Get("__CLASS") and possibly InheritsFrom (only with a version setting);
  COM identity (QueryInterface for IUnknown) differs between wrapper and
  object - documented limitation.
- **O9 OK** advapivx driver guard, ntvx growable function tables and
  RtlGetNtVersionNumbers, ws2vx GetHostNameW, versvx file versions,
  uenvvx AppContainer stubs, d3dvx, dxvx, bcryptprimitives, cfgmgrvx
  notifications, dnsvx async queries, winhtvx resolver: logic and
  structure layouts checked against the SDK headers; no defect found.

## src/vxpatch/patchlib.c

- **P1 H** vxp_windows_name refuses every program whose file name a Windows
  program has, and Windows Vista, 7 and 8 all have
  C:\Windows\System32\oobe\Setup.exe (checked on the VM disks). So no
  program called setup.exe can ever be set up in memory mode - Brave's,
  Chrome's and Edge's real installers, and countless others. Brave's
  setup.exe says "Windows 10" in its header, so it cannot start:
  BraveUpdate reports 0x80040C01 (installer failed to start). That oobe
  Setup.exe runs only during Windows' own setup and sysprep. Research the
  right rule: Image File Execution Options per-path filtering
  (UseFilter/FilterFullPath) where Windows supports it, and/or not counting
  setup-time-only programs (oobe, sysprep) as "Windows has this name".
- **P2 M** get_exports caches every DLL it ever looked at, for the life of
  the process. In the service that is every DLL of every program scanned:
  memory grows without bound, and a DLL updated since (a program update)
  is judged by its old exports until the service restarts.
- **P3 M (performance)** get_exports scans the whole file byte by byte for
  VistaExt's marker: every DLL a check touches is read completely (a 340 MB
  msedge.dll). The marker sits in the resources; reading only the resource
  section (or VistaExt's own files by name/location) avoids it.
- **P4 M (performance)** named_dlls_native (added in this session) scans
  the whole program file for DLL names on every check, also for programs
  whose folder has no DLL larger than the program file (then nothing can
  count). Check the folder's DLL sizes first.
- **P5 L** is_known: a fixed list of Known DLLs; the real list differs per
  Windows version (HKLM\SYSTEM\CurrentControlSet\Control\Session
  Manager\KnownDLLs). Read it from there.
- **P6 L (design)** In memory mode a program whose header asks for Windows
  10 still has that header lowered in its file (with a .vxorig backup):
  Windows checks it before any VistaExt code runs. This invalidates the
  file's Authenticode signature (UAC shows "unknown publisher" for such a
  program). Document; no in-memory alternative for programs started by
  processes VistaExt does not run.
- **P7 OK** write_file (ReplaceFile with a flushed temporary file), hard-link
  and reparse checks, IFEO set/restore of other tools' values, restore of
  updated programs (no downgrade), all-or-nothing undo: correct.

## src/vxauto/vxauto.c (the service)

- **S1 H (security)** The pipe \\.\pipe\VistaExt is created without
  FILE_FLAG_FIRST_PIPE_INSTANCE, and no client checks who serves it (V1).
  If any user creates that pipe before the service (it stopped, it is
  starting), clients connect to theirs; an elevated client (a watched
  setup, the tray icon of an administrator, kernelvx in an elevated
  program) can then be impersonated. Fix both ends: the service creates the
  first instance with FILE_FLAG_FIRST_PIPE_INSTANCE (and logs when it
  cannot), clients check the server process before sending anything.
- **S2 M** Any signed-in user may send PREPARE <path>: the file work runs as
  that user (impersonated), but the registration (Memory list, Image File
  Execution Options) is machine-wide. A user can thereby make a program of
  theirs be set up for every user (only programs that cannot run by
  themselves, or recent setups). Keep, but restrict PREPARE to paths the
  asking user can write, or to processes VistaExt runs. To decide.
- **S3 L** One thread per pipe connection, unbounded: a client that opens
  connections in a loop makes the service create threads without limit.
- **S4 L** client_is_admin accepts an administrator's non-elevated token
  (the "deny only" group): by design, so the tray switch needs no UAC
  prompt. Document.
- **S5 L** The worker watches the whole HKLM\SOFTWARE\VistaExt subtree:
  every registration the service writes itself wakes it again (and the new
  Hint value wakes every tray icon); harmless, avoidable churn.
- **S6 L** A watcher thread that gets a wait error stops watching all its
  folders without a log line.
- **S7 OK** Impersonation of the folder's user for file work, settings
  written as the service, link/junction checks, retries for files in use,
  the switch mutex (SYSTEM/Administrators only), event-log watching.

## UI programs and setup (vxcenter, vxtray, vxwatch, vxsetup, msifix, vxpatch)

Read for the risky patterns (buffers, process starts, file and registry
access, DLL loading); logic otherwise as before.
- **U1 M (security)** vxsetup unpacks install.cmd and VistaExt's files into
  the user's %TEMP%\VistaExtSetup.<pid> with the folder's default access
  list, then runs install.cmd as administrator: any non-elevated program of
  the same user can replace the script in between (a UAC bypass). Unpack
  into a folder only SYSTEM and Administrators can write.
- **U2 M (security)** vxsetup loads srclient.dll (System Restore) by bare
  name, and Windows' own DLLs it loads load others by name: a DLL of such a
  name next to VistaExtSetup.exe (Downloads) or next to the uninstall copy
  in %TEMP% runs with administrator rights (installer DLL planting,
  Microsoft's "Dynamic-Link Library Security"). Load srclient.dll from
  System32 by full path; at start, SetDefaultDllDirectories(
  LOAD_LIBRARY_SEARCH_SYSTEM32) where Windows has it (7/Vista with
  KB2533623, 8) and SetDllDirectory("") otherwise.
- **U3 L** wsprintfW everywhere (C5): fixed buffers sized for the texts;
  no overrun found (wsprintf stops at 1024 characters), long paths get cut
  in messages.
- **U4 L** SHGetFolderPathW (deprecated, works on all targets) in vxcenter,
  vxtray, vxsetup, msifix, diag.c.
- **U5 (area 4)** Right-click entries live in patchlib (vxp_shell_entries):
  exefile "VistaExt compatibility...", Directory "VistaExt: make programs
  in this folder compatible...", exefile+lnkfile "Open with VistaExt
  compatibility mode", Msi.Package "Install with VistaExt fixes", and .msi
  double-click redirected to msifix (the old command kept and put back).
  All under HKLM\SOFTWARE\Classes. Handled in area 4.

## Structure: shared and per-OS code

- **X1 M** Per-OS code is mixed into shared files with #if VX_OS blocks
  (vxload's API-set map and Windows 8 map hook, kernelvx's
  UpdateProcThreadAttribute branches, about 60 "#if VX_OS < 601/602"
  guards across the companions). It works (each build compiles only its
  part), but it is hard to see what each Windows gets. Proposal: per-OS
  files (src/<component>/os_vista.c, os_win7.c, os_win8.c) for the code
  that differs, shared files for the rest; the "Windows N has it" guards
  stay where they are, generated from one table (gen.py already knows
  which Windows has which function).

## Verified as not a problem

- All static imports of every file, every build: present on bare and
  updated Vista SP2, 7 SP1, 8 (A1).
- Undocumented offsets (PEB, TEB, KUSER_SHARED_DATA, API-set map v2).
- 32-bit ntdll stub forms on every target: Vista x86, Vista WOW64 (fixed in
  this session, V3), 7 x86, 7 WOW64, 8 WOW64 (read from the VM disks).
  Windows 8 x86 native is still unknown (no 32-bit Windows 8 disc).
