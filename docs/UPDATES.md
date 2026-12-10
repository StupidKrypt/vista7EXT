# Microsoft updates and runtimes to install, per Windows

Which updates and redistributable runtimes make Vista, 7, 8 and 8.1 run current
programs well, and which close the security holes that matter for the web. The
newest version of each that still installs on that Windows, the order, and where
it comes from.

VistaExt's setup and its window check the most important of these themselves
(`src/common/prereq.h`) and link Microsoft's download. This page is the longer
list behind that check.

Written 2026-12-10. Every entry gives its source. **Not checked** means it was
not confirmed in a source or a test: try it before relying on it.

## The short version

Install the updates of your Windows from top to bottom, restarting when an
update asks for it. Then install the runtimes (the same for all four). Use only
Microsoft's own files: Windows checks their signature before it installs them,
whichever way they came.

| | Vista SP2 | 7 SP1 | 8 | 8.1 |
|---|---|---|---|---|
| Microsoft's updates ended | 2017-04-11 | 2020-01-14 (paid ESU until 2023-01-10) | 2016-01-12 | 2023-01-10, no ESU |
| C runtime (`ucrtbase.dll`) | KB2999226 | KB3118401 | KB2999226 | KB3118401 |
| Newest .NET Framework | 4.6 | 4.8 | 4.6.1 | 4.8 |
| Newest Visual C++ 2015+ runtime | 14.29.30157 (VS 2019) | 14.44.35211 (VS 2022) | 14.44.35211 | 14.44.35211 |
| TLS 1.2 for Windows' own network functions | no update gives it; VistaExt's `secvx` does for the programs it runs | KB3140245 + Easy fix | built in | built in |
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
   Vista SP2 x64 (tested by VistaExt), but Vista's WinHTTP and WinINet do not
   use it, and Schannel then offers no AES-GCM. So it helps little.
   Programs VistaExt runs get TLS 1.2 with AES-GCM and ChaCha20 from
   `secvx.dll` instead (BearSSL; it has no TLS 1.3, and no 3DES).
   Microsoft's announcement: Microsoft Security blog, 2017-07-20, "TLS 1.2
   support added to Windows Server 2008"; it also says the protocols
   stay off until the registry values `DisabledByDefault` = 0 are set.
7. **.NET Framework 4.6** (the newest for Vista), and 3.5 SP1 for older programs.

**Updates for Server 2008 after April 2017.** Vista and Server 2008 SP2 are the
same Windows, but Microsoft's later updates are made for the server. Microsoft's
SHA-2 signing update for Server 2008 (KB4474419) was refused on Vista x64 in
2019 ("does not apply to your system": Born's Tech and Windows World,
2019-07-29). Without SHA-2 support no update signed only with SHA-2 installs,
which is every one since mid-2019. The unofficial tool **Legacy Update**
(legacyupdate.net) says it supports Vista SP2 and installs the prerequisites
itself. Its release 1.13 has a separate "Prepare for Extended Security Updates"
option for Server 2008's servicing stack. *Not checked*: which Server 2008
updates it installs on Vista, and whether they work there. Its help pages
refused automated reading.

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
4. **The monthly rollups through January 2020**, from Windows Update or Legacy
   Update. The last free one (January 2020) contains every earlier security
   fix, MS17-010 included (its own update: KB4012212).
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
upgrade to 8.1, which has updates until 2023: do that if the PC can. On 8:

1. **MS17-010, KB4012598** (Microsoft made it for 8 as well, in May 2017).
2. **Universal C Runtime, KB2999226.** The Windows 8 package is no longer in
   Microsoft's catalog under that number. VistaExt links the support page.
3. **Shader compiler D3DCompiler_47, KB4019990** (made for Server 2012, installs
   on 8: tested by VistaExt).
4. **.NET Framework 4.6.1** (the newest for 8). 3.5 is a Windows feature on 8:
   "Turn Windows features on or off", or `Dism /online /enable-feature
   /featurename:NetFX3 /All /Source:<DVD>\sources\sxs /LimitAccess` (Microsoft
   Learn, ".NET Framework 4.5 is default and .NET Framework 3.5 is optional").

Server 2012 (the same Windows as 8) had updates until October 2026, for
businesses that paid for the last three years. *Not checked*: whether its free
updates of 2016 to 2023 install on Windows 8.

## Windows 8.1

1. **Servicing stack KB2919442, then the "Update" KB2919355.** Microsoft: every
   later update for 8.1 needs KB2919355 (support.microsoft.com KB2919355).
2. **The monthly rollups through January 2023**, from Windows Update or Legacy
   Update. They contain MS17-010 (its own update: KB4012213).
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
  *Not checked*: whether 14.29.30157's installer runs on Vista. Its documentation
  says so, but some builds of that series are known to refuse; 14.16.27052 (VS
  2017's final, also listed for Vista SP2) is the fallback. A program built with
  a newer v14 still runs on an older v14 runtime only if it does not use what the
  newer one added: VistaExt's `vxapi` has the system functions, not the C++ ones.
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
| TLS 1.2 in WinHTTP by default | no | KB3140245 + Easy fix | *not checked* | yes |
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

