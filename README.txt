VistaExt - run programs made for newer Windows on Windows Vista, 7 and 8
========================================================================

Needs: Windows Vista SP2, Windows 7 SP1, Windows 8 or 8.1, 32- or 64-bit.
Before you start: read KNOWN_RISKS.md. Try it on a test PC first.

INSTALL
  Run VistaExtSetup.exe and follow it. It picks the right files for this
  Windows itself, and never replaces a file of Windows.
  It ends with a list of Windows updates and runtimes this PC still lacks,
  if any. The same list is in the VistaExt window (Start menu): "More
  options", "Missing updates".
  Silent install:                VistaExtSetup.exe /quiet
  Without the VistaExt service:  VistaExtSetup.exe /noauto

  The Start menu gets a folder "VistaExt" with two entries:
    VistaExt            turns VistaExt on or off (also in Safe Mode), and
                        has the settings for one program
    Uninstall VistaExt  removes it (see UNINSTALL)

UPDATE
  Run the new VistaExtSetup.exe. Your settings, and the programs VistaExt
  has set up, are kept. Restart Windows afterwards if programs were running.

USING PROGRAMS
  Install programs as usual, then start them. The VistaExt service makes
  a new program work as soon as its setup or updater has finished (it
  watches Program Files and every user's AppData).
  Games and programs with an anti-cheat system are NOT changed by itself:
  a changed game can get an account banned.
  When you start such a game, VistaExt warns you: an anti-cheat may take
  VistaExt itself for cheating (false flags, bans). You can switch the
  warning off for each game.

  A program does not start, or its setup refuses this Windows?
    Right-click it, or its shortcut, and choose "Open with VistaExt".
    After that a plain double-click works too.

  Its settings (the Windows version it is told, and others)?
    Right-click it, or its shortcut, choose "Properties", then the tab
    "VistaExt" next to "Compatibility".

  It still does not start?
    Hold Shift, right-click it, and choose "VistaExt settings..." (for a
    folder: without Shift). The window shows what is missing and lets you
    choose the Windows version the program is told. "Undo" makes it run
    without VistaExt again, and the service then leaves it alone.

  A program from the Microsoft Store?
    Open VistaExt from the Start menu and click "Get a Store app". Many
    programs there have an ordinary installer from their maker: VistaExt
    finds, checks and opens it. Apps that only the Store has cannot run.

  Installer packages (.msi): just double-click them. If a package refuses
  this Windows, VistaExt installs a corrected copy. It is kept in
  ProgramData\VistaExt\Packages, or next to the package if that comes with
  other files: Windows needs it for repairs, so do not delete it.

  A program crashes: a window says what happened and lets you start it
  again, told another Windows version. Windows 10 is often the one that
  works for new programs, but some need an older one.

WHAT CANNOT WORK
  * On 32-bit Windows: 64-bit programs. Current versions of Spotify and
    Steam are 64-bit only.
  * Programs that need a processor with newer instructions than yours, a
    newer graphics driver, DirectX 12, touch input or Windows Store (UWP)
    functions.
  * Programs that need a Windows function VistaExt does not have. The
    VistaExt window lists what is missing.

WEBVIEW2 PROGRAMS
  Programs built on Microsoft Edge WebView2 need its runtime. Get the
  "Fixed Version" WebView2 runtime from Microsoft (version 109 is the last
  one made for Windows 7), extract it, then in an administrator command
  prompt run:
     "%ProgramFiles%\VistaExt\vx-webview2-setup.cmd" "<extracted folder>" x64
  (or x86). Then tick "Uses Microsoft WebView2" for the program.

WHAT VISTAEXT CHANGES
  Only programs that cannot start on this Windows without it. A program
  that runs by itself is left exactly as it is.
  It redirects what a program needs from Windows while the program starts;
  the program's files stay as they are and keep their digital signatures.

COMMAND LINE (in %ProgramFiles%\VistaExt)
  vxpatch.exe /check <program or folder>     report only
  vxpatch.exe /auto <program or folder>      set up, recommended settings
  vxpatch.exe /winver:WIN10 <program>        set the Windows version it is told
  vxpatch.exe /undo <program or folder>      run it without VistaExt again
  msifix.exe /install <package.msi>          correct and install a package
  vxauto.exe /scan                           set up all installed programs now
  vxauto.exe /enable   or   /disable         turn VistaExt on or off
  vxauto.exe /reports 0   or   1             automatic error reports off or on
  To stop the service from setting up programs: set
  HKLM\SOFTWARE\VistaExt\Auto (DWORD) to 0.

WHEN SOMETHING GOES WRONG
  VistaExt saves an error report by itself when a setup or program it runs
  crashes, cannot start, or ends with an error: what happened, what you can
  do, the messages it showed, its logs, and a crash dump. A tip next to the
  clock says so; click it to open the report. All of them: right-click the
  icon next to the clock, "Help", "Open error reports". To turn this off:
  the same menu, "Automatic error reports". Nothing is ever sent.

  To have them copied to a USB drive or a folder by themselves: right-click the
  icon, "Copy diagnostics automatically", and choose the drive or a folder. New
  reports go to its folder "VistaExt Diagnostics"; if the drive is not plugged
  in, they are copied when it is. Crash dumps can hold private things.

  For a full snapshot of this PC as well:
  In the VistaExt window choose "More options", "Save diagnostics", or right-click
  the icon next to the clock, "Help", "Save diagnostics...". It collects a
  report and opens the folder %ProgramData%\VistaExt Diagnostics. Copy that
  whole folder to send it. Nothing is sent by itself.
  Crash dumps in it can contain what a program had open (web pages, for
  example): look through it first.
    errors          the error reports, a folder each (the last 40; only you
                    and administrators can open yours)
    programs.log    the setups and programs VistaExt ran, and how they ended
    events.log      every program crash Windows reported
    decisions.log   which programs VistaExt set up, and which it left alone
  Crashes are also in each user's %LOCALAPPDATA%\VistaExt\crashes.log.

UNINSTALL
  Start menu, VistaExt, "Uninstall VistaExt", or Programs and Features.
  (Or VistaExtSetup.exe /uninstall; /quiet asks nothing, /restorepoint then
  makes the restore point too.)
  Setup makes a System Restore point, turns VistaExt off and removes
  everything it installed. Your programs
  stay, but those that need VistaExt no longer start.
  Close the programs VistaExt runs first.
  Three things stay: the diagnostics folder (delete it when you no longer
  need it), corrected .msi packages of programs that are still installed,
  and the per-program settings of users who are not signed in.
