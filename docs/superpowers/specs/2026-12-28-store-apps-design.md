# "Get a Store app"

Status: design, agreed 2026-12-28.

## Why

Windows Vista, 7 and 8 have no Microsoft Store that still works, and people look for programs there first.

## What can be had, and what cannot

| In the Store | How it is delivered | VistaExt |
|---|---|---|
| ID begins with `XP` | the maker's own installer; the catalog names its address and SHA-256, without sign-in | downloaded from there |
| ID begins with `9`, a desktop program in a package | from Microsoft's servers after a work-account sign-in, where the maker allows it | not taken from there. If Microsoft's public winget list has the same program from the same maker, that one is offered |
| ID begins with `9`, anything else (UWP, paid, encrypted) | made for Windows 10's own app platform, or licensed | named, with the reason |

VistaExt does not go around the sign-in, and uses no third party's link service.

## Sources

- `storeedgefd.dsx.mp.microsoft.com/v9.0`: `manifestSearch` (POST), `packageManifests/<id>`; winget's "msstore" source.
- `cdn.winget.microsoft.com/cache`: `source2.msix` (an SQLite file inside: names, makers, hashes), then
  `packages/<id>/<hash>/versionData.mszyml`, then the manifest it names. Each file's SHA-256 is in the one before it.

Only the words searched for and the ID chosen are sent, with "VistaExt" as User-Agent, and only when the user searches or installs.

## The same program?

Never a guess. Either the package family name is in the list, or: the same maker, and the same name but for an addition
that begins with a bracket, a dash, a colon, "by" or "for". "Beta", "Preview", "Insider" and the like must agree.
The window names what will be installed before it does anything.

## Parts

- `vxstore.exe` (`src/vxstore/`): `search <words or link>`, `show <ref>`, `get <ref> [folder]`. Lines of text out; no window.
  It runs with VistaExt's own TLS (`secvx.dll`), as `vxupd.exe` does; the service registers both when it starts.
- `src/vxcenter/store.c`: the window: a search box, the list, Install.
- A download is kept only if its SHA-256 is the published one. It is marked as coming from the internet, so Windows asks
  and shows its signature as for any download, and is then opened like "Open with VistaExt".

## Not in it

Updating programs, silent installation, accounts, older versions of a program.
