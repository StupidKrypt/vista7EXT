# Architecture: options, decision, reasons

Decided 2026-12-22, from the audit of the same days and `PRIOR_ART.md`.

## A. Refactor what is there (chosen)

Keep the way in (Application Verifier provider per program, private companion DLLs,
imports pointed at them in memory), and rebuild the parts the audit found wrong.

- For: it already meets the hard requirements: nothing of Windows replaced, no
  driver, Safe Mode and switching off work, files and signatures untouched. It is
  the same way VxKex found independently. The audit's serious findings are in
  single parts, not in the design. What is wrong with the way in itself (entries go
  by file name) has a fix on 7 and later.
- Against: old Windows' loader decides when VistaExt sees a DLL (late on 8), and
  the entry by file name stays on Vista.

## B. Rewrite on one core DLL

One `vxcore.dll` with a table-driven dispatcher in place of about 45 companions.

- For: one place for version checks and logging.
- Against: imports by number cannot share one DLL (the numbers clash). Every
  program result would have to be earned again, with no test-suite yet that could
  tell whether the rewrite is as good. A year of measured Windows behaviour is in the
  present code.

## C. Private copies of Wine's DLLs

- For: large parts exist (Direct2D, DirectWrite, WinRT, Media Foundation).
- Against as the base: Wine's lower DLLs need Wine's own system part. As
  *components* for single DLLs without that dependency: yes, case by case.

## Decision

**Refactor, with components.** Not a rewrite. The parts to rebuild, in this order:

1. **Core** (`src/core`): one description of each Windows (what it has, which
   workarounds it needs), so that companions ask for a feature instead of a version.
   New OS-specific code goes into a file per Windows. Existing `#if VX_OS` blocks move
   when their file is touched.
2. **Log per program**: a shared-memory ring written by `vxload` and the companions, read
   by the service: missing DLLs, exports, COM and WinRT classes, failed TLS
   connections, the graphics backend and why. Off: one test of a flag.
3. **Registration**: path filters (`UseFilter`) on 7, 8 and 8.1; on Vista the name.
4. **Sandbox**: make sandboxed children work (imports on 8; tokens, job objects and
   mitigations answered as documented), then stop switching sandboxes off.
5. **Graphics**: a backend picker (`gfxpick`) that loads what the driver supports:
   Windows' own D3D11, DXVK 2.x, DXVK-Sarek, then software. Each is a separate
   download with its licence, checked by hash. DXGI, D3D11 and DirectComposition
   wrappers are rewritten against a picture-comparing test-suite that comes first.
6. **Runtimes**: a runtime set per Windows with `install`, `verify` and `remove`; an
   app's own redistributable that refuses this Windows gets ours in its place.
7. **Coverage tool**: `tools/gapscan.py` grows into a database in the repo: every
   target program by file, against each Windows' real exports, ranked.

## Rules that follow

- A companion asks "does this Windows have X", never "is this Windows 7".
- A function that does nothing says so in the log and returns the documented error.
- A result counts when it was seen on real Windows; `COMPATIBILITY.md` says where.
- Direct3D 12 on Vista and 8 is not planned: no driver there offers the Vulkan
  version vkd3d-proton needs (to be confirmed by the driver table in `PRIOR_ART.md`).
