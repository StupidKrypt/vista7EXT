# Microsoft updates and runtimes to install, per Windows

Which updates and redistributable runtimes make Vista, 7, 8 and 8.1 run current
programs well, and which close the security holes that matter for the web. The
newest version of each that still installs on that Windows, the order, and where
it comes from.

VistaExt's setup and its window check the most important of these themselves
(`src/common/prereq.h`) and link Microsoft's download. This page is the longer
list behind that check.

Written 2026-12-10. Tested in VistaExt's VMs on 2026-12-11: Vista SP2 x86 and x64, Windows 7 SP1 x86 and x64, Windows 8 x86 and x64 (each the whole plan below), Windows 8.1 x86 and x64 (only the Embedded 8.1 rollups, which do not stay, and the runtimes; KB5022352 not yet). Every entry gives its source. **Not checked** means it was
not confirmed in a source or a test: try it before relying on it.

## The short version

Install the updates of your Windows from top to bottom, restarting when an
update asks for it. Then install the runtimes (the same for all four). Use only
Microsoft's own files: Windows checks their signature before it installs them,
whichever way they came.

| | Vista SP2 | 7 SP1 | 8 | 8.1 |
|---|---|---|---|---|
| Microsoft's updates ended | 2017-04-11; Server 2008 SP2's free ones, which install on Vista: 2020-01-14 | 2020-01-14 (paid ESU until 2023-01-10) | 2016-01-12; Embedded 8 Standard's, which install on 8: 2023-07-11 | 2023-01-10, no ESU |
| C runtime (`ucrtbase.dll`) | KB2999226 | KB3118401 | KB2999226 | KB3118401 |
| Newest .NET Framework | 4.6 | 4.8 | 4.6.1 | 4.8 |
| Newest Visual C++ 2015+ runtime | 14.29.30157 (VS 2019) | 14.44.35211 (VS 2022) | 14.44.35211 | 14.44.35211 |
| TLS 1.2 for Windows' own network functions | WinHTTP after KB4019276 and the updates to 2020 (no AES-GCM); not WinINet; VistaExt's `secvx` for the programs it runs | KB3140245 + Easy fix | KB3140245 + registry value | built in |
| Last Chrome / Edge / WebView2 | none (Chrome 49) | 109 | 109 | 109 |

Sources: .NET: Microsoft Learn, "Install .NET Framework on Windows and Windows
Server", table "Windows 8.1, 8, 7, Vista, XP". Visual C++: see "Runtimes" below.
Chrome and Edge: Google, "Chrome browser system requirements" (Chrome 109 last on
7, 8, 8.1; Chrome 49 the last for Vista: Chromium blog, 2015-11, "Updates to
Chrome platform support"); Microsoft Edge blog, 2022-12-09, "Microsoft Edge and WebView2 ending
support for Windows 7 and Windows 8/8.1" (Edge and WebView2 109 last). End
dates: Microsoft Support, "Windows 7 support ended on January 14, 2020", and the
Windows 8.1 page of the same kind.

## Windows Vista SP2

Vista needs SP1 (KB936330) before SP2 (KB948465). Everything below assumes SP2.

1. **Platform Update (KB971644, main part KB971512).** Direct2D, DirectWrite,
   Direct3D 11, WARP. Browsers, Discord, Spotify and the Epic Games Launcher do
   not start without it (VistaExt's tests). Microsoft Update Catalog.
2. **Internet Explorer 9.** The newest for Vista. Some setups need it. It has no
   TLS 1.2 (below).
3. **MS17-010, KB4012598.** The SMB flaw WannaCry spread by. Microsoft made it
   for Vista too, after Vista's end (support.microsoft.com KB4012598; how to
   check it: KB4023262, method 2, which VistaExt uses).
4. **DLL search update, KB3063858** (contains KB2533623). `SetDefaultDllDirectories`
   and the safe DLL search that current setups expect (Microsoft Learn,
   `SetDefaultDllDirectories`, Remarks; Microsoft's .NET install page lists
   KB3063858 for Windows 7 as well).
5. **Universal C Runtime, KB2999226.** Every program built with Visual C++ 2015
   or later needs it, Firefox among them (support.microsoft.com, "Update for
   Universal C Runtime in Windows").
6. **TLS 1.1 and 1.2, KB4019276.** Made for Server 2008 SP2. It installs on
   Vista SP2 x64 (tested by VistaExt). With the updates to 2020 (below) Vista's
   WinHTTP uses TLS 1.2; WinINet does not, and Schannel offers no AES-GCM.
   Programs VistaExt runs get TLS 1.2 with AES-GCM and ChaCha20 from
   `secvx.dll` instead (BearSSL; it has no TLS 1.3, and no 3DES).
   Microsoft's announcement: Microsoft Security blog, 2017-07-20, "TLS 1.2
   support added to Windows Server 2008"; it also says the protocols
   stay off until the registry values `DisabledByDefault` = 0 are set.
7. **.NET Framework 4.6** (the newest for Vista), and 3.5 SP1 for older programs.

**Updates for Server 2008 after April 2017.** Vista and Server 2008 SP2 are the
same Windows, but Microsoft's later updates are made for the server, and from
mid-2019 on they need SHA-2 signing support. Free ones came until January 2020
(after that: ESU, paid; ways around that licence are not part of this list).
They install on Vista SP2: VistaExt's test VMs, Vista SP2 x64 and x86 (English),
2026-12-11, in this order, after the steps above (KB4019276 included):

1. **Servicing stack KB4493730** (2019-04), then **SHA-2 support KB4474419**
   (the "v4" package for Server 2008), then **restart**
   (support.microsoft.com KB4534303, "Prerequisites").
2. **Servicing stack KB4536953** (2020-01), **restart**.
3. **Monthly rollup KB4534303** (2020-01, the last free one), **restart**.
   It contains every earlier fix, MS17-010 among them. Afterwards `ntoskrnl.exe`
   and `srv.sys` are 6.0.6003.20708, the versions of its file list, and Windows
   says build **6003** instead of 6002 (it is still Vista SP2).

One report from 2019 said KB4474419 was refused on Vista x64 ("does not apply to
your system": Born's Tech and Windows World, 2019-07-29); on the test VM, with
KB4493730 first, it installed, on 32-bit Vista as well. *Not checked*: Server
2008's own updates between these and April 2017 one by one (the rollup contains
them).

After these, Vista's WinHTTP reached sites that accept only TLS 1.2
(microsoft.com, google.com, Spotify's downloads: before the updates none). Which
update did it is *not checked* (KB4019276 with its registry values, or the
rollup). Internet Explorer's WinINet still did not, and discord.com and Steam's
store failed in both: Vista's SChannel offers no AES-GCM.

**Root certificates.** Vista fetches missing root certificates from Microsoft
when a site needs one ("automatic root update"; support.microsoft.com, "An
automatic updater of untrusted certificates is available for Windows Vista,
Windows Server 2008, Windows 7, and Windows Server 2008 R2", which also brings
the list of *distrusted* certificates: install it). *Not checked*: whether
Vista's updater still accepts Microsoft's current list (signed with SHA-2) in
2026. To see it: Event Viewer, Applications and Services Logs, CAPI2.

**Browser.** No Microsoft or Google browser for Vista is still updated, and
Firefox 52 ESR, the last one for Vista, has had no fix since 2018. Supermium
(github.com/win32ss/supermium) is a current Chromium for XP to 8.1, with Vista
supported since version 119 (its README; Wikipedia, "Supermium"). With VistaExt,
current Chrome and Firefox run as well (VistaExt's app tests,
KNOWN_RISKS.md).

## Windows 7 SP1

1. **SP1 (KB976932)**, then the **servicing stack update of April 2015 (KB3020369)**.
2. **Convenience rollup, KB3125574.** About every fix from SP1 to April 2016 in
   one package. It needs KB976932 and KB3020369 first (support.microsoft.com
   KB3125574, "Prerequisites").
3. **SHA-2 code signing: servicing stack KB4490628, then KB4474419**, then
   restart. Without them no update since 2019 installs (support.microsoft.com
   KB4472027, "2019 SHA-2 Code Signing Support requirement"). Install the
   servicing stack update on its own, with nothing else pending.
4. **Servicing stack KB4536952** (2020-01), restart, then **the monthly rollup
   KB4534310** (2020-01, the last free one), restart. It contains every earlier
   security fix, MS17-010 included (its own update: KB4012212). It needs step 3
   first (support.microsoft.com KB4534310, "Prerequisites"). Afterwards
   `ntoskrnl.exe` and `srv.sys` are 6.1.7601.24545. Tested on Windows 7 SP1 x64
   and x86 (English), 2026-12-11, after Internet Explorer 11 (so the rollup brings its
   fixes too).
5. **Internet Explorer 11.**
6. **TLS 1.1 and 1.2 for WinHTTP, KB3140245**, and Microsoft's "Easy fix" that
   turns them on (`DefaultSecureProtocols`; KB3140245 does not set it itself).
   On 64-bit Windows the setting is needed in both registry views. Without it,
   programs that use WinHTTP (many setups and updaters) cannot reach sites that
   accept only TLS 1.2 (support.microsoft.com KB3140245). Schannel itself has
   TLS 1.2 since 7 (Microsoft Learn, "TLS 1.2 support at Microsoft").
7. **Universal C Runtime, KB3118401** (newer than KB2999226, same purpose).
8. **Shader compiler D3DCompiler_47, KB4019990.** Programs that draw through
   ANGLE (Chromium, Electron, Flutter) can have a black window without it
   (support.microsoft.com KB4019990).
9. **DLL search update** (KB2533623, in KB3063858).
10. **.NET Framework 4.8.**

**After January 2020** Microsoft gave updates (ESU, until 2023-01-10) only to
companies that paid for them. Ways around that licence are not part of this
list.

**Browser.** Chrome and Edge 109 were the last. Mozilla still updates **Firefox
ESR 115** on 7, 8 and 8.1. The end date has moved several times; Mozilla's
support page ("Firefox support for Windows 7, 8 and 8.1") gives March 2027.
*Not checked*: that page would not load for automated reading; the date comes
from a search summary of it.

## Windows 8

Microsoft's updates for 8 ended in January 2016. Microsoft's advice was the free
upgrade to 8.1, which has updates until 2023: do that if the PC can. If not, 8
can get much further than 2016, because **Windows Embedded 8 Standard**, the same
Windows in its embedded edition, had updates until July 2023 (Microsoft
Lifecycle, "Windows Embedded 8 Standard"; the rollup pages below name it), for
32-bit and 64-bit. Their packages are made for that edition and Server 2012, not
for 8, and Microsoft does not say they are for 8. But the rollup's own list of
what it updates names 8's packages (its `update.mum` names the "ClientEdition"
and "Client-Features" packages), and they install on 8: VistaExt's test VMs,
Windows 8 x64 and x86 (English, no updates before), 2026-12-11, everything below in this
order. On the 32-bit VM every step ended without an error; that every file was
updated there was *not checked*.

1. **Servicing stack KB5027575** (2023-06), then **restart**. The rollup
   refuses to install while this restart is pending (0x800F082F).
2. **Monthly rollup KB5028232** (2023-07, the last for Embedded 8 Standard),
   restart. It contains every earlier fix, MS17-010 among them, and brings the
   kernel to 6.2.9200.24374 (which VistaExt checks). Microsoft's page
   (support.microsoft.com KB5028232) asks for the newest servicing stack first.
3. **KB3140245**, the TLS 1.1/1.2 default for WinHTTP (the Embedded 8 Standard
   package), then the registry value `DefaultSecureProtocols` = `0xA00` (or
   `0xA80`) as Microsoft's KB3140245 page describes, in both
   `HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\Internet Settings\WinHttp` and,
   on 64-bit Windows, the same under `Wow6432Node`. Microsoft's Easy fix for it
   does not run on 8 (its condition allows 7, or 8 only as a server).
4. **TLS 1.2 in Internet Explorer 10** (and every program that uses WinINet):
   Internet Options, Advanced, "Use TLS 1.1" and "Use TLS 1.2". Internet
   Explorer 8 to 10 have them off (Microsoft Learn, "TLS 1.2 support at
   Microsoft").
5. **.NET Framework 3.5**: a Windows feature on 8. "Turn Windows features on or
   off", or `Dism /online /enable-feature /featurename:NetFX3 /All
   /Source:<DVD>\sources\sxs /LimitAccess` (Microsoft Learn, ".NET Framework 4.5
   is default and .NET Framework 3.5 is optional"). Then its rollup
   **KB5028869** (2023-07, Embedded 8 Standard).
6. **.NET Framework 4.6.1**, the newest for 8 (Microsoft's offline installer
   NDP461-KB3102436).
7. **Shader compiler D3DCompiler_47, KB4019990** (the Server 2012 package).

What does not work on 8, tried the same way:

- **Internet Explorer 11** (KB4492872, for Embedded 8 Standard and Server
  2012): "not applicable to this Windows". 8 keeps Internet Explorer 10, so
  its cumulative updates for 11 do not apply either.
- **.NET Framework 4.8**: Microsoft's installer stops ("The .NET Framework 4.8
  is not supported on this operating system", 5100). The Embedded 8 Standard
  package of it (KB4486081) installs without an error, but changes no file:
  `clr.dll` stays 4.0.30319.17929 (4.5), and afterwards the installer thinks
  4.8 is there. Do not install KB4486081 on 8.
- **Server 2012's rollups after July 2023** (KB5031442 of October 2023 is the
  last free one): made for Server 2012 only (support.microsoft.com KB5031442).
  *Not checked* whether they install on 8.

The result, with the Visual C++ runtimes below: Windows' own HTTPS (WinHTTP,
WinINet) reaches microsoft.com, discord.com and Spotify's downloads, which all
failed before. Steam's store does not (WinHTTP 12175, a security error). Windows
8's SChannel has no cipher suite with ECDHE, RSA and AES-GCM (Microsoft Learn,
"TLS Cipher Suites in Windows 8"), which many current servers ask for: the
likely reason, *not checked*. Browsers bring their own TLS and are not affected.

## Windows 8.1

1. **Servicing stack KB2919442, then the "Update" KB2919355.** Microsoft: every
   later update for 8.1 needs KB2919355 (support.microsoft.com KB2919355).
   VistaExt's list of missing updates does not check for it (Beta 1.7), so install
   it first even if the list does not name it.
2. **Servicing stack KB5018922, restart, then the monthly rollup KB5022352**
   (2023-01, the last for 8.1; support.microsoft.com KB5022352). It contains
   every earlier fix, MS17-010 among them. The rollups of Windows Embedded 8.1
   Industry, which went on to July 2023 (KB5028228), do not stay on 8.1 itself:
   tried in VistaExt's test VMs, x86 and x64, 2026-12-11 (the installer says
   "restart needed"; after the restart the update is gone). KB5018922 and
   KB5022352 themselves are *not tested yet*.
3. **Universal C Runtime, KB3118401.**
4. **.NET Framework 4.8.**

8.1 comes with Internet Explorer 11, TLS 1.2 on, and D3DCompiler_47.

## Runtimes, for all four

Most programs and games need some of these. Install both the 32-bit (x86) and,
on 64-bit Windows, the 64-bit (x64) one. A program does not check whether a
runtime is there before it fails: the error is then "MSVCP140.dll was not found"
or similar.

| Runtime | Newest version | Vista | 7, 8, 8.1 | Download |
|---|---|---|---|---|
| Visual C++ 2005 SP1 | (MFC security update) | yes | yes | microsoft.com/download id 26347 |
| Visual C++ 2008 SP1 | 9.0.30729.5677 | yes | yes | download.microsoft.com/download/5/D/8/5D8C65CB-C849-4025-8E95-C3966CAFD8AE/vcredist_x86.exe (and `_x64`) |
| Visual C++ 2010 SP1 | 10.0.40219.325 | yes | yes | download.microsoft.com/download/1/6/5/165255E7-1014-4D0A-B094-B6A430A6BFFC/vcredist_x86.exe (and `_x64`) |
| Visual C++ 2012 Update 4 | 11.0.61030.0 | yes | yes | download.microsoft.com/download/1/6/B/16B06F60-3B20-4FF2-B699-5E9B7962F9AE/VSU_4/vcredist_x86.exe (and `_x64`) |
| Visual C++ 2013 | 12.0.40664.0 | yes | yes | aka.ms/highdpimfc2013x86enu (and `x64enu`) |
| Visual C++ 2015 to 2022 (v14) | 14.44.35211 | **14.29.30157** | yes | aka.ms/vs/17/release/14.44.35211/VC_redist.x86.exe (and `.x64`); Vista: aka.ms/vs/16/release/14.29.30157/VC_redist.x86.exe |
| DirectX End-User Runtimes (June 2010) | | yes | yes | download.microsoft.com/download/8/4/A/84A35BF1-DAFE-4AE8-82AF-AD2AE20B6B14/directx_Jun2010_redist.exe |

- Versions and links: Microsoft Learn, "Microsoft Visual C++ Redistributable
  latest supported downloads" (2005 to 2013), and "Lifecycle FAQ, Microsoft C++
  Build Tools, Redistributable" (14.29.30157 is VS 2019's final, 14.44.35211 VS
  2022's final). The address pattern for a given v14 version: Microsoft Learn,
  "Troubleshoot Visual C++ Redistributable installation problems", table
  "Download old versions".
- **Which v14 for which Windows.** The current one (aka.ms/vc14/..., VS 2026,
  14.50 and later) "supports only Windows 10 and 11" and Server 2016 to 2025
  (latest-supported-vc-redist). VS 2022's (to 14.44) "also installs on Windows 7
  SP1", Server 2012 and 2012 R2 (Visual Studio 2022 System Requirements). VS
  2019's (to 14.29) "also installs on ... Windows Vista SP2" (Visual Studio 2019
  System Requirements). On 8.1, the v14 runtime needs KB2919355 (Visual Studio
  2015 System Requirements).
  Tested on Vista SP2 x86 and x64 (2026-12-11): 14.44.35211 refuses (exit
  code 1); VS 2017's (aka.ms/vs/15/release/vc_redist.x86.exe and `.x64.exe`)
  installs. *Not checked*: whether 14.29.30157's installer runs on Vista. Its
  documentation says so, but some builds of that series are known to refuse;
  VS 2017's, which installed in the test, is the safe choice. A program built with
  a newer v14 still runs on an older v14 runtime only if it does not use what the
  newer one added: VistaExt's `vxapi` has the system functions, not the C++ ones.
- **Vista, programs VistaExt runs:** VistaExt's Setup gets 14.44.35211 and
  `d3dcompiler_47.dll` from Microsoft and keeps them under names of its own
  (`vxctl runtimes`; **Missing updates** in its window offers it later). Programs
  VistaExt does not run still need the older package above.
- The runtimes of 2005 to 2013 are one each. They do not replace each other: a
  program built with 2010 needs 2010's.
- **DirectX June 2010** brings the old D3DX9/10/11, XAudio 2.7, XInput 1.3 and
  D3DCompiler_43. Games of 2006 to 2014 need them on every Windows, 10 included,
  because Windows never had them itself.
- **.NET:** see the table at the top. .NET 5 and later (".NET", not
  "Framework") stopped with .NET 6 on 7 and 8.1 (Microsoft Learn, "Install .NET
  on Windows": "There is no longer a version of .NET that's supported on Windows
  7 and Windows 8.1"); a program that brings its own .NET 8 runtime is a matter
  for VistaExt.

## For the web: what matters

A current site needs, from the PC: TLS 1.2 (TLS 1.0 and 1.1 are switched off by
almost every site and CDN), AES-GCM or ChaCha20 with ECDHE, SHA-256
certificates, and the current root certificates (Let's Encrypt's ISRG Root X1,
DigiCert's and others' newer roots). A browser that brings its own TLS and root
list (Firefox, Chrome, Supermium) needs none of this from Windows. Everything
else that goes through Windows does: setups, updaters, launchers, Office,
Windows Update itself.

| | Vista | 7 | 8 | 8.1 |
|---|---|---|---|---|
| TLS 1.2 in Schannel | KB4019276, partly (no GCM, not in WinHTTP/WinINet) | yes | yes | yes |
| TLS 1.2 in WinHTTP by default | no | KB3140245 + Easy fix | KB3140245 + registry value | yes |
| TLS 1.3 | no | no | no | no |
| Root certificates fetched when needed | yes (*not checked* in 2026) | yes | yes | yes |

Turning automatic root updates off (`DisableRootAutoUpdate` = 1) breaks the
last row: VistaExt's check reports it (Microsoft Learn, "Configure Trusted Roots
and Disallowed Certificates").

## What helps speed and stability

- **The rollups above** (KB3125574 on 7, KB2919355 on 8.1, the Platform Update
  on Vista): they carry years of fixes for storage, USB, networking and memory
  that Microsoft never put on the install media.
- **Graphics driver**: the newest one its maker offers for that Windows, from
  the maker's site. Windows Update's drivers are often old.
- **No "optimizers", registry cleaners or update "packs"** from unknown
  sources. They replace Windows files with unsigned copies, which Windows Update
  can then no longer service.
- **AHCI** for SATA disks, set in the BIOS before Windows is installed (changing
  it later needs a driver change first); TRIM on SSDs is automatic only from 7.

