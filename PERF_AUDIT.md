# VistaExt performance audit (2026-11-27)

Recommendations only; nothing here is applied yet. Ranked by expected gain,
within three places: inside every program VistaExt runs (start-up and
per-call), in the service, and in the build. "Measured" means numbers from
KNOWN_RISKS §8/8b/8c or counted here; "estimate" means reasoned from the
code and must be measured (tests/vm/vxbench.c, tests/vm/perf.cmd) once VM
testing is back on. Already fixed in earlier passes, not repeated: the
verifier's hooks (heap 35x), WaitOnAddress, GetProcAddress's loader lock,
API-set copies mapped once per process, DPI DCs, shared-memory random names,
the crash recorder's loader calls.

Baseline (measured, Windows 7 x64): process start + exit 2.4 ms plain,
4.2 ms in memory mode. Most of the remaining 1.8 ms is items 1-5.

## A. Inside every program VistaExt runs

1. **API-set map (Windows 7 and 8): O(n^2) sort and a System32 scan at every
   process start.** extend_apiset_map lists System32 for vx?-ms-*.dll (an
   NtQueryDirectoryFile over ~2,500 entries) and insertion-sorts the merged
   map: 35 + 265 entries on 7, 356 + ~265 on 8, so up to ~100,000 name
   compares. Both inputs are already sorted (Windows' map by contract, and
   VistaExt's list is the same every time). Change: merge two sorted lists
   (linear); and have the service write the list of VistaExt's sets once (a
   small file or registry value, refreshed on install/update) so vxload
   reads one value instead of scanning the folder. Estimate: 1-3 ms off
   every process start on 7/8.
2. **API-set copies: 265 installed, cache of 160, linear search.** find_copy
   compares names one by one against up to 160 entries for every API-set
   import of every DLL, and gives up after 160 distinct sets (then imports
   are no longer redirected - also a correctness limit). Change: a hash
   table sized for all copies. Further: each copy used is opened, mapped and
   parsed separately (Chromium uses ~60 sets: ~60 opens + maps per process);
   one prebuilt index of all copies' sorted export names (generated at
   build time, installed next to them) mapped once per process would replace
   them. Estimate: 1-2 ms per Chromium process start.
3. **poke(): two NtProtectVirtualMemory calls per write.** rewrite() writes
   each renamed import name and each bound TimeDateStamp separately: four
   system calls per changed import, for the program and every DLL. Change:
   per image, unprotect the import directory's pages once, write everything,
   restore once. Estimate: hundreds of system calls fewer per process
   (0.3-1 ms for a browser).
4. **One crash-window process per program start.** kernelvx starts
   vxwatch.exe for every windowed program's main process: a whole extra
   process start (and its memory) each time a program is opened. Change: one
   watcher per user session that programs hand their process handle to
   (it waits on up to 63 per thread, RegisterWaitForSingleObject beyond).
   Estimate: one process start fewer per program launch (10-50 ms of CPU on
   a Vista-era PC; the program itself does not wait, the PC does).
5. **The program's settings are looked up twice.** kernelvx's and versvx's
   DllMain both walk HKCU and HKLM Layers for the exe and each parent
   folder (vx_effective_layer: ~10 registry calls each). Change: versvx asks
   kernelvx for the result (an export), or kernelvx stores it once.
   Estimate: 20-50 µs per process.
6. **GetProcAddress: 15 name compares per call.** companion_of compares the
   module's export name against every companion name on each call
   (thousands of calls at a browser's start). Change: remember the last few
   module handles and their answer. Estimate: small per call, noticeable in
   total at start-up.
7. **Registry hook (only with a version setting): 14 name compares on
   every NtQueryValueKey.** Change: switch on the name's length first (only
   names of the 14 lengths go further). Small.
8. **In file mode none of 1-3 apply** (the files are patched; vxload is
   not loaded): for programs started very often, file mode is the faster
   mode. Worth saying in the UI/docs.

## B. The service (a program waits for it before its child starts)

9. **The DLL export cache is emptied after every request** (added in the
   audit fixes, P2): each PREPARE re-reads and re-parses kernel32, user32,
   ntdll and every other system DLL's export table (thousands of names,
   allocations, a sort). Change: keep System32/SysWOW64 entries across
   flushes (they are checked against size and time anyway); empty only the
   program folders' entries. Estimate: a PREPARE from tens of ms down to a
   few ms. **High: a regression from the audit fixes.**
10. **A file-time check on every export lookup** (also from P2):
    get_exports calls GetFileAttributesEx for each lookup, and resolves()
    looks up per imported function: thousands of system calls per program
    check. Change: check each entry once per look (a generation counter).
    **High: a regression from the audit fixes.**
11. **The log file is opened, written and closed for every line**, with an
    impersonation round trip each time; a scan logs a line per changed
    import. Change: keep the handle open (FILE_APPEND_DATA), reopen on
    rotation; or buffer lines and write them together.
12. **Lowering a header copies the whole program file several times.** For a
    4-byte change: the file is read whole, copied in memory (own_copy),
    its PE checksum summed over every byte, written whole to .vxnew, and
    copied again as .vxorig (Discord.exe: 150 MB, so ~600 MB of I/O and a
    150 MB allocation). Change: CopyFile to .vxnew (the system copies, no
    user memory), write only the changed bytes at their offsets, update the
    checksum incrementally (it is a ones'-complement sum: subtract the old
    words, add the new, exact), flush, ReplaceFile. Estimate: 3-4x less I/O,
    no large allocations.
13. **Export names are sorted although Windows already sorts them.** The PE
    export name table must be sorted (the loader searches it by halves;
    checked: kernel32, user32, ntdll, shell32). Change: check order in one
    pass; sort only a file that is not sorted.
14. **same_but_patched** (undo and restore) reads both files whole and
    compares byte by byte. Change: compare sizes, then word-wise in chunks;
    stop at the 4,097th difference as now.
15. **pe_checksum** (where still needed) adds 16 bits per step. Change: 32
    or 64 bits per step with the carries folded at the end (same result).

## C. Other programs

16. **The tray icon wakes for every registry write under
    HKLM\SOFTWARE\VistaExt** (it watches the subtree), and re-reads its
    state each time: during a scan, every registration the service writes
    wakes every signed-in user's tray icon. Change: watch the key's own
    values, and the RestoreLater key on its own.

## D. Build

17. **Link-time optimisation** (-flto, with --gc-sections) would let the
    compiler inline the shared helpers (vx_wcsicmp, vx_wcscpyn...) across
    files. Estimate: a few percent in string-heavy paths; must be tested
    with the freestanding setup (no CRT) before adopting.

## How to verify

Before and after each change: tests/vm/vxbench.c (process start, heap,
LoadLibrary, GetProcAddress) and tests/vm/perf.cmd (slow-PC pass), on Vista
and 7, x86 and x64 - after "test again".
