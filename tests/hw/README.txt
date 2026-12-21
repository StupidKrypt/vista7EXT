VistaExt hardware test kit
==========================

Tests the VistaExt installed on a real Windows Vista SP2, 7 SP1, 8 or 8.1
PC, 32- or 64-bit, for as long as you like, and writes a detailed results
folder that you can send back for bug fixes.

It never installs or removes VistaExt and changes none of your settings.
The test programs it uses are its own copies in C:\vxt and C:\vxt-soak,
removed again at the end.

How to run it
-------------
1. Install VistaExt (VistaExtSetup.exe) if it is not installed yet.
2. Unpack this whole zip somewhere, for example to the desktop or a USB stick.
3. Optional: list programs to start in apps.txt, or put portable programs
   into the apps folder (see below).
4. Right-click RUN-TESTS.cmd and choose "Run as administrator".
5. Type how many hours the repeated part should run (0 = once, Enter = 2).
6. Leave the PC alone. It does not go to sleep while the test runs. Windows
   of test programs open and close by themselves.
7. At the end, a folder "VistaExt test <PC name> <date>" is on the desktop.
   Right-click it, "Send to", "Compressed (zipped) folder", and send the zip.

Options: /hours N (no question), /yes (ask nothing), /out <folder> (results
there instead of the desktop: a USB stick or a network share), /noapps
(start no programs), /nosuite (leave out the test programs' suite, which
takes 30-60 minutes).

Automatic runs
--------------
Every night at 23:00, 6 hours, results to a USB stick E: (in an
administrator command prompt; schtasks asks for your password):
   schtasks /create /tn "VistaExt test" /sc daily /st 23:00 /rl highest
            /ru %USERNAME% /tr "\"C:\VistaExtTestKit\RUN-TESTS.cmd\" /hours 6 /yes /out E:\VistaExt-results"
(one line). Once only: /sc once instead of /sc daily. Remove it again:
   schtasks /delete /tn "VistaExt test" /f
On several PCs at once, give each the same /out network share: every
results folder has the PC's name in it.

What it does
------------
1. This PC: Windows version and updates (installed, and the ones VistaExt
   needs that are missing, with where to get them), hardware, drivers,
   DirectX (dxdiag), services, and which of the DLLs modern programs look
   for are on this PC, with their versions (System32 and SysWOW64).
2. VistaExt: its version and settings, registered programs, its logs, its
   registry keys, its service, its files compared with the build this kit
   was made for (SHA-256), and VistaExt's own diagnostics.
3. The suite: test programs that need functions of Windows 8, 10 and 11
   (API sets, newer kernel32 functions, in-memory loading, Windows version
   answers, programs whose header asks for Windows 10), run with VistaExt,
   each checked for the right answers. Also performance numbers.
4. Programs on this PC: OBS, Discord, browsers, VS Code and others it finds
   are checked (not started) for what they need that this Windows lacks.
5. Programs to start (apps.txt and the apps folder): each is started for a
   minute, watched (windows, memory, handles, what it starts), and closed.
6. The repeated part, until the hours you chose have passed: the test
   programs again (64- and 32-bit), VistaExt's service, the memory and
   handles of VistaExt's own programs (to find leaks), every program from
   step 5 again, and new crashes.
At the end it collects the event logs, crash and hang events, Windows Error
Reporting entries and VistaExt's error reports.

What is in the results folder
-----------------------------
  SUMMARY.txt       the short version: failures (FAIL) and warnings (WARN)
  progress.txt      what happened when
  system\           Windows, hardware, drivers, updates, DLLs, dxdiag
  vistaext\         VistaExt's settings, logs, files, diagnostics
  suite\results.txt every check of the suite (PASS/FAIL), with details
  apps\             per program: what it lacks (check-*), each start (run-*)
  soak\rounds.txt   one line per round; vistaext-processes.txt for leaks
  events\           event logs, crashes and hangs, error reports
It holds no passwords or files of yours, but it does name the programs
installed on the PC and its hardware. Look through it before you send it
if that matters to you.

Without VistaExt installed
--------------------------
vxvm\run.cmd (as administrator) installs VistaExt from the copy in this kit,
runs the full suite (about 450 checks), and removes VistaExt again. Use it
only on a test PC: it refuses to run where VistaExt is installed.
