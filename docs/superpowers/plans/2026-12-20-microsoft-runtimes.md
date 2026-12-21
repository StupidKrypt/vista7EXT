# Microsoft's Newest Runtimes for Vista: Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** On Vista, programs VistaExt runs get Visual C++ 14.44.35211 and `d3dcompiler_47.dll`, downloaded from Microsoft on the user's PC and kept under VistaExt's own names.

**Architecture:** A new `vxctl runtimes` command downloads four fixed Microsoft files over HTTP, checks their SHA-256, unpacks them with Windows' `cabinet.dll` and `msdelta.dll`, and copies the DLLs into System32/SysWOW64 under VistaExt names. vxload, kernelvx and vxpatch map Microsoft's names to the copies with a new table, `VX_RTDLLS`. Unlike `VX_NEWDLLS`, it applies even though Windows has a `msvcp140.dll`, and only while the copy exists. vxpatch's "starts by itself?" test and vxauto's loader-message test learn the copies, and the setup runs the command on Vista.

**Tech Stack:** C (clang, lld, no CRT), Wine headers and import libraries, bash test runners, WinHTTP, CryptoAPI SHA-256, FDI (`cabinet.dll`), `msdelta.dll`, `version.dll`.

**Spec:** `docs/superpowers/specs/2026-12-20-microsoft-runtimes-design.md`

## Global Constraints

- Vista builds only (`VX_OS < 601`). On the 7 and 8 builds, `vxctl runtimes get` prints "not needed on this Windows" and exits 1. `VX_RTDLLS` is empty there.
- Never write, rename or delete System32's `msvcp140.dll`, `vcruntime140*.dll` or any other file of Microsoft's runtime setups.
- VistaExt's own release contains no Microsoft file. Downloads happen on the PC; the test runners fetch into `out/test/runtimes/cache` only.
- URLs and SHA-256 values exactly as in the spec's "Where the files come from" table. A file whose hash differs is deleted and never unpacked.
- Copy names from the spec's table: vcrtvx, vcrt1vx (x64 only), vcrtthvx, mscpvx, mscp1vx, mscp2vx, mscpawvx, mscpcvvx, concrtvx, vccorvx, vcompvx, d3dcvx (all `.dll`). Each is no longer than its original name.
- Expected file versions: 14.44.35211.0 for the runtime DLLs, 6.3.9600.18611 for `d3dcompiler_47.dll`.
- Offline or failed download never stops or fails VistaExt's install.
- This folder is not a git repository: there are no commit steps. Instead, each task ends with `./build.sh` and its tests passing.
- Wine results are mechanics only (memory: wine-checks-limits). A claim about real Vista needs the VM run in Task 5.

## Review Focus

1. **Some copies there, some not** (a download interrupted halfway, or x86 done but x64 not): no program may be pointed at a copy that is missing. The mapping checks each copy's file, not a global flag. Pinned in Task 2 ("one copy missing").
2. **A program that brings its own `msvcp140.dll`** in its folder keeps it, as without VistaExt. Pinned in Task 2 ("own copy wins").
3. **Running `vxctl runtimes get` twice, or after an update of VistaExt**: the second run leaves correct copies alone and exits 0 without downloading. Pinned in Task 1 ("second run").
4. **A copy in use during uninstall or a re-run** (a running program has `mscpvx.dll` loaded): it is replaced or deleted at restart with the same rename-aside approach install.cmd uses, never left half-written. Pinned in Task 1 ("busy copy").
5. **32-bit programs on 64-bit Vista**: they must get SysWOW64's copies, built from the x86 downloads. Pinned in Task 1 (both folders checked) and Task 5 (vista64 VM runs the x86 test program).

---

### Task 1: The download, check and unpack: `vxctl runtimes`

**Files:**
- Create: `src/common/runtimes.h` (the tables, shared by every later task)
- Create: `src/vxctl/runtimes.c` (orchestration, copies, list file), `src/vxctl/rtfetch.c` (HTTP download, SHA-256), `src/vxctl/rtunpack.c` (Burn container, FDI, msdelta)
- Modify: `src/vxctl/vxctl.c` (usage text, dispatch), `build.sh` (compile the three files into vxctl, link `-lwinhttp -lcabinet -lversion`; load `msdelta.dll` with LoadLibrary)
- Test: `tests/runtimes/run.sh`, `tests/runtimes/fetch.sh` (Linux side: download once into the cache and check hashes)

**Interfaces:**
- Produces, in `src/common/runtimes.h`:
  - `VX_RTDLLS`: X-macro of `VX_RTDLL(orig, priv, x64only)`, for example `VX_RTDLL(msvcp140, mscpvx, 0)`, `VX_RTDLL(vcruntime140_1, vcrt1vx, 1)`, `VX_RTDLL(d3dcompiler_47, d3dcvx, 0)`; the 12 rows of the spec, defined only `#if VX_OS < 601`, empty otherwise.
  - `typedef struct { const WCHAR *file, *url; const char *sha256; BYTE kind, arch; } vx_rt_download;` with `kind` `VX_RT_VCREDIST` (1) or `VX_RT_KB` (2), `arch` `VX_RT_X86` (1) or `VX_RT_X64` (2); `VX_RT_DOWNLOADS` = the 4 rows of the spec (file = the URL's last part).
  - `#define VX_RT_LIST L"runtimes.txt"` (in VistaExt's tool folder).
- Produces, in `src/vxctl/runtimes.c`: `int vx_runtimes_get(const WCHAR *from_dir)` (from_dir NULL: download), `int vx_runtimes_remove(void)`, `int vx_runtimes_status(void)`. Exit codes: 0 done (or already there), 1 not needed on this Windows, 2 download failed, 3 a file's hash differs, 4 unpacking failed, 5 not administrator.
- Produces, in `src/vxctl/rtfetch.c`: `BOOL rt_download(const WCHAR *url, const WCHAR *dest)`, `BOOL rt_sha256_ok(const WCHAR *path, const char *hex)`.
- Produces, in `src/vxctl/rtunpack.c`: `BOOL rt_unpack_vcredist(const WCHAR *exe, const WCHAR *outdir)` (writes `<name>.dll` files, the arch suffix removed), `BOOL rt_unpack_kb(const WCHAR *msu, const WCHAR *outdir_x64, const WCHAR *outdir_x86)` (writes `d3dcompiler_47.dll`; outdir_x86 may receive the 32-bit file from the x64 package).

- [ ] **Step 1: Write the Linux-side fetch and the failing test runner**

`tests/runtimes/fetch.sh`: for each of the 4 spec rows, `curl -sS -o out/test/runtimes/cache/<file> <url>` unless present, then `sha256sum -c`. Exit 0 if all four match. Exit 77 (skip) when offline.

`tests/runtimes/run.sh` (own prefix `out/test/runtimes/prefix`, both arches, like `tests/listsort/run.sh`), with checks:
- `vxctl runtimes get --from <cache as Windows path>` exits 0.
- "files": in the prefix's `windows/system32`, each 64-bit copy exists. On a 64-bit prefix `windows/syswow64` has each x86 copy, without `vcrt1vx.dll`. Checked on Linux with `tools/peexp.py`, then machine type (0x8664 / 0x14c) and file version (read with a small python check of the version resource or `strings -el`) equal to 14.44.35211.0 / 6.3.9600.18611.
- "list": `<tool folder>/runtimes.txt` lists exactly these paths.
- "second run": a second `get --from` with the cache folder emptied exits 0 (nothing to fetch, copies already correct).
- "bad file": with one cached file truncated by 1 byte, `get --from` exits 3 and leaves no copy from that download.
- "busy copy": with `mscpvx.dll` held open by a test process (`wine cmd /c` holding it via a tiny helper, or `tests/runtimes/hold.c` which LoadLibrary's it and sleeps), `remove` exits 0 and the file is gone or scheduled (MoveFileEx with MOVEFILE_DELAY_UNTIL_REBOOT recorded in `PendingFileRenameOperations`).
- "remove": `vxctl runtimes remove` deletes every listed copy and the list file.
- The Windows 7 build's `vxctl runtimes get` exits 1.

- [ ] **Step 2: Run it and see it fail**

Run: `tests/runtimes/fetch.sh && gamescope --backend headless -- tests/runtimes/run.sh`
Expected: FAIL (vxctl does not know `runtimes`).

- [ ] **Step 3: Implement**

- `rt_download`: WinHTTP, plain HTTP, following redirects only to `http://` URLs, written to `dest.part` then renamed. No TLS needed; the hash is the check.
- `rt_sha256_ok`: CryptoAPI, `PROV_RSA_AES` + `CALG_SHA_256` (available on Vista SP2).
- `rt_unpack_vcredist`: find each `MSCF\0\0\0\0` header in the .exe; the cabinet's length is the u32 at offset 8. Extract every cabinet with FDI from memory (FDI's file callbacks over a memory buffer). Recurse once into the extracted members that are themselves cabinets. Keep members named `<name>.dll_amd64` or `<name>.dll_x86` whose `<name>` is one of `VX_RTDLLS`' originals.
- `rt_unpack_kb`: .msu → FDI → `Windows6.1-KB4019990-<arch>.cab` → FDI → payload members and `_manifest_.cix.xml`. Find in the cix which payload member is the `amd64_...d3dcompiler...` and which the `x86_...` one. Each payload starts with `PA30`: `ApplyDeltaB(DELTA_DEFAULT_FLAGS_RAW, empty source, delta, &out)` from `msdelta.dll`, write it out, `DeltaFree`.
- After unpacking, every file is checked for machine type and the expected version (`GetFileVersionInfoW`). A wrong one counts as exit 4.
- Copies are installed through a temporary name and `MoveFileExW(MOVEFILE_REPLACE_EXISTING)`. A busy target is renamed aside (`<name>.vxold<n>`) and the aside file deleted at restart, as `installer/install.cmd`'s `:install_file` does.
- 64-bit Vista: the x64 downloads feed `System32`, the x86 downloads `SysWOW64`. vxctl is 64-bit there (install.cmd installs the native tools), so it writes `%windir%\SysWOW64` by its real path with no redirection involved. On 32-bit Vista: only the x86 downloads, into `System32`.
- Downloads go to `%ProgramData%\VistaExt\Downloads` and are deleted after unpacking. `--from` reads that folder instead of downloading and deletes nothing.
- `runtimes.txt`: one full path per line, OEM code page, like `installed.txt`, so `uninstall.cmd`'s `for /f` reads it.

- [ ] **Step 4: Run the tests**

Run: `./build.sh && tests/runtimes/fetch.sh && gamescope --backend headless -- tests/runtimes/run.sh`
Expected: every check PASS on x86_64 and i386. If Wine's `msdelta.dll` cannot expand `PA30`, the d3dcompiler checks print `SKIP: Wine's msdelta` and are covered by Task 5. Write down which happened in the runner's comment.

---

### Task 2: Giving the copies to programs: vxload, kernelvx, vxpatch

**Files:**
- Modify: `src/vxload/imports.c` (new table and target lookup), `src/vxload/vxload.c` (`dll_notification`), `src/vxload/vxload_int.h`
- Modify: `src/kernelvx/modules.c` (`private_dll`: LoadLibrary / GetModuleHandle by Microsoft's name)
- Modify: `src/vxpatch/imports.c` (`/rewrite` mapping and `locate`: analysis sees the copy's exports)
- Test: `tests/runtimes/rttest.c`, `tests/runtimes/run.sh` (more checks)

**Interfaces:**
- Consumes: `VX_RTDLLS` (Task 1).
- Produces, in vxload: `BOOL is_rt_copy(const UNICODE_STRING *full)`. TRUE when `full` is `<System32 or SysWOW64>\<priv>.dll` for a `VX_RTDLLS` row. `dll_notification` becomes `if (!in_windows(full) || is_rt_copy(full)) rewrite(base);`.
- Produces, in vxload `target()`: `static const char *rtdll_target(const char *dll)`, which returns the row's `priv ".dll"` when `System32\<priv>.dll` exists (checked once per row and cached, like `g_new[].state`) and `!in_program_dir(dll)`, else NULL. `target()` asks it after the companions and before `newdll_target`.
- Same rule in kernelvx `private_dll` and vxpatch's mapping. vxpatch checks `<sysdir>\<priv>.dll`, so `VX_SYSDIR` works in tests.

- [ ] **Step 1: Write the test program and the failing checks**

`tests/runtimes/rttest.c`: imports `msvcp140_atomic_wait.dll!__std_parallel_algorithms_hw_threads` (calls it, prints the count, exits 0 if > 0). On x64 it also imports `vcruntime140_1.dll!__CxxFrameHandler4` (import only, not called). Import libraries come from `.def` files made in the runner, as `tests/run_wine.sh` does with llvm-dlltool.

New checks in `run.sh`, after `get --from`:
- "rewrite": `vxpatch /rewrite rttest.exe`, then `tools/peexp.py rttest.exe imports` lists `mscpawvx.dll` (and `vcrt1vx.dll` on x64). `rttest.exe` exits 0.
- "one copy missing": with `vcrt1vx.dll` renamed away, `/rewrite` of a fresh copy keeps `vcruntime140_1.dll`.
- "own copy wins": with a file named `msvcp140_atomic_wait.dll` in rttest's folder (a copy of the real one), `/rewrite` keeps the import name.
- "LoadLibrary": `rttest.exe /load` calls `LoadLibraryW(L"d3dcompiler_47.dll")` through kernelvx (the program is rewritten, so its kernel32 is kernelvx). It exits 0 if the module's file name ends in `d3dcvx.dll`.

- [ ] **Step 2: Run them and see them fail**

Run: `./build.sh && gamescope --backend headless -- tests/runtimes/run.sh`
Expected: FAIL on "rewrite" (imports unchanged).

- [ ] **Step 3: Implement the three mappings and `is_rt_copy` as in Interfaces**

The copies import each other by Microsoft's names (`mscpawvx.dll` imports `MSVCP140.dll`). With `is_rt_copy`, vxload rewrites those too, so one process never mixes the 14.16 `msvcp140.dll` from System32 with the 14.44 satellites.

- [ ] **Step 4: Run the tests**

Run: `./build.sh && gamescope --backend headless -- tests/runtimes/run.sh && gamescope --backend headless -- tests/run_wine.sh`
Expected: all PASS, and the whole Wine suite ends with `ALL WINE TESTS PASSED`.

---

### Task 3: Recognising programs that need the copies: vxpatch and vxauto

**Files:**
- Modify: `src/vxpatch/native.c` (`is_absent_newdll` and `native_image`)
- Modify: `src/vxauto/events.c` (`loader_needs_us`), `src/vxauto/reportfile.c` (the "install a Visual C++ runtime" advice)
- Test: `tests/runtimes/run.sh` (more checks), with `VX_SYSDIR` pointing at a fake system folder that holds Vista's 14.16 `msvcp140.dll` (copied by the runner from `out/apps/sys/vista64-deps/Windows/System32` or `SysWOW64`) plus the copies.

**Interfaces:**
- Consumes: `VX_RTDLLS` (Task 1); the copies' presence rule (Task 2).
- Produces, in `native.c`: `static BOOL rt_copy_there(const char *orig)` and `static BOOL wants_newer_msvcp(const BYTE *image)`. The second is TRUE when the optional header's `MajorLinkerVersion == 14 && MinorLinkerVersion >= 40` and the image imports `msvcp140.dll`. `native_image` reports "not by itself" when `wants_newer_msvcp` holds, System32's `msvcp140.dll` file version is below 14.40 and `rt_copy_there("msvcp140.dll")`. The reason text: `"%s was built for Visual C++ 14.40 or newer; this Windows has an older one"`.

- [ ] **Step 1: Write the failing checks**

- "satellite missing": with the copies present, `vxpatch /native rttest.exe` (it imports `msvcp140_atomic_wait.dll`, absent from the fake system folder) exits 1 and the reason names `msvcp140_atomic_wait.dll`. Without the copies its answer stays what it is today (run it once before the change and assert the same output after).
- "linker 14.40": `rtnew.exe` imports `msvcp140.dll!_Query_perf_frequency`. The runner sets its `MinorLinkerVersion` byte to 44 with python, and a second copy `rtold.exe` to 16. `/native rtnew.exe` exits 1 and the reason names 14.40. `/native rtold.exe` exits 0.
- "loader message": vxauto's `loader_needs_us` is static. Test it through the existing path the suite uses for loader messages if there is one (search `tests/vxtest.c` and `run_wine.sh` for `loader_needs_us` callers). If there is none, compile `events.c`'s function into a small harness the same way `tests/lookup` compiles its subject, and check that the text `"The program can't start because vcruntime140_1.dll is missing"` returns TRUE when `vcrt1vx.dll` exists.

- [ ] **Step 2: Run them and see them fail**

Run: `./build.sh && gamescope --backend headless -- tests/runtimes/run.sh`
Expected: FAIL on "satellite missing" and "linker 14.40".

- [ ] **Step 3: Implement as in Interfaces**

In `reportfile.c`, where `names[]` (`msvcp`, `vcruntime`, …) leads to "install the Visual C++ runtime", Vista with the copies present gets instead: "VistaExt has Microsoft's newest Visual C++ runtime for the programs it runs: open the program with VistaExt (right-click, Open with VistaExt)." Without the copies: "VistaExt can get Microsoft's newest Visual C++ runtime: open VistaExt, More options, Missing updates."

- [ ] **Step 4: Run the tests**

Run: `./build.sh && gamescope --backend headless -- tests/runtimes/run.sh && gamescope --backend headless -- tests/run_wine.sh`
Expected: all PASS.

---

### Task 4: Setup, uninstall and the missing-updates entry

**Files:**
- Modify: `src/setup/vxsetup.c` (after `install.cmd` succeeds on Vista, unless `/noruntimes`: run `"%VX%\vxctl.exe" runtimes get` hidden, with its output appended to `setup.log`; also `--from "<Downloads>"` when the VM test copied the files there, see Task 5), `src/setup/wizard.c` (checkbox on the page before Install, default checked, text from the spec; the last page names the result), header comment of `vxsetup.c` (`/noruntimes`)
- Modify: `installer/uninstall.cmd` (before the tool folder is emptied: `"%VX%\vxctl.exe" runtimes remove`; and in the "vxauto.exe is missing" branch, delete every path in `runtimes.txt` whose file name is one of the copy names)
- Modify: `src/common/prereq.h` (Vista, `min == 0`: when `System32\mscpvx.dll` is missing, add "Microsoft's newest Visual C++ runtime and shader compiler, for the programs VistaExt runs" with the link `vistaext:runtimes`. Replace the Vista d3dcompiler entry's first line accordingly, and keep the June 2010 DirectX entry for `d3dcompiler_43`.)
- Modify: the task dialog link handler behind `ui_tell_links` (`src/common/ui.h`): an href `vistaext:runtimes` starts `vxctl.exe runtimes get` with `runas` and does not open a browser.
- Test: `tests/runtimes/run.sh` ("uninstall": run `uninstall.cmd /quiet` in the test prefix after `get --from`; no copy remains), VM in Task 5.

**Interfaces:**
- Consumes: `vxctl runtimes get|remove` and their exit codes (Task 1).

- [ ] **Step 1: Write the failing "uninstall" check** (as listed above)
- [ ] **Step 2: Run it and see it fail.** Run: `gamescope --backend headless -- tests/runtimes/run.sh`. Expected: FAIL "uninstall" (copies remain).
- [ ] **Step 3: Implement the five changes listed under Files**
- [ ] **Step 4: Run the tests.** Run: `./build.sh && ./package.sh && gamescope --backend headless -- tests/runtimes/run.sh && gamescope --backend headless -- tests/run_wine.sh`. Expected: all PASS.

---

### Task 5: Real Vista, and the documentation

**Files:**
- Modify: `tests/vm/run.cmd` (Vista VMs only: copy the 4 cached downloads from the test CD to `%USERPROFILE%\Downloads`, install with `VistaExtSetup.exe /quiet`, then run `rttest.exe` (both arches on vista64) and record the exit codes. Then OBS 31's folder from the CD: run `obs64.exe` with VistaExt's `Open with` path, and record the error report or how long it ran.)
- Modify: `tests/vm/vm.sh` (put `out/test/runtimes/cache/*` and the test programs on the CD)
- Modify: `docs/UPDATES.md` ("Runtimes": Vista gets 14.44 through VistaExt), `KNOWN_RISKS.md` (§0 row about the 14.44 runtime refusing Vista: now VistaExt gets it; a new row for what OBS 31 does now), `README.md` ("How it works" table: one row for the runtime copies)

- [ ] **Step 1: Check the VM drive**: `findmnt /dev/nvme1n1p1`. If it is not mounted, ask the user to run `! udisksctl mount -b /dev/nvme1n1p1`.
- [ ] **Step 2: Build, package, Wine suite**: `./build.sh && ./package.sh && gamescope --backend headless -- tests/run_wine.sh`. Expected: `ALL WINE TESTS PASSED`.
- [ ] **Step 3: Run the Vista VMs**: `SKIP_VM_TESTS=false tests/vm/vm.sh test vista32` and the same for `vista64`, in parallel. Expected: `rttest` exits 0 on every arch, `runtimes.txt` lists the copies, and uninstall leaves none.
- [ ] **Step 4: Record OBS 31's result** in KNOWN_RISKS.md, in plain words: what it stops at now. Write the docs changes.

---

## Self-review notes

- Spec coverage: files and names (T1), sources and hashes (T1), unpacking (T1), when it happens (T4), vxload/kernelvx (T2), vxauto/vxpatch (T3), reports (T3), tests in Wine and VMs (T1–T5), uninstall (T4), docs (T5).
- Left open on purpose, as the spec allows: the wizard's exact layout, and how vxauto reads `msvcp140.dll`'s version (GetFileVersionInfo is the obvious way).
