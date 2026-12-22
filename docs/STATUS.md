# Status

Updated 2026-12-22. Keep this current: a new session starts here.

## Milestone 1: audit (in progress)

| Step | State |
|---|---|
| Read the whole repo, `docs/AUDIT.md` | 6 of 12 areas read and checked (loader, service, kernel32, setup, graphics, build); the other 6 are being read. Reports so far: `out/audit/*.md` (local) |
| VMs reachable, recorded, snapshots | Done (table below) |
| Rockstar Games Launcher on Vista: real cause | **Found** (below) |
| `docs/PRIOR_ART.md` | First version; open questions listed there |
| `docs/ARCHITECTURE.md` | Not started: needs the finished audit |

**Next step:** finish `docs/AUDIT.md` from the reports, then
`docs/ARCHITECTURE.md`, then milestone 2. No product code has been changed yet.

## First code to change (milestone 2)

1. The audit's two security findings of the highest grade. Details stay in
   the local audit reports until a build with the fixes is out.
2. The rich edit fix for the Rockstar installer (below).
3. Chromium's and Firefox's sandbox are switched off without asking. Not
   allowed as the solution any more.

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
- **Fix to make:** on Vista and 7, `EM_STREAMIN` into a rich edit control raises the
  limit as Windows 8's does (`uservx`), for every program.
- Not looked at yet: whether the launcher itself starts, signs in and updates.
  vc_redist 14.44 refuses Vista (exit code 1); the installer goes on without it.

## Test machines (QEMU/KVM, `out/vm`, on the drive "1tb nvme")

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
