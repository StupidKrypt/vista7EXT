@echo off
rem VistaExt test suite for a real Windows Vista / 7 VM (tests/vm/vm.sh test).
rem Started at logon from the test CD (%1 = its drive). It installs VistaExt
rem from the release folder with install.cmd, tests it, uninstalls it with
rem uninstall.cmd, writes the results to the results disk and shuts down.
rem Every program runs through nofault.exe, so a failure is an exit code,
rem never a pop-up waiting for a click.
rem By hand (any Vista/7 PC or VM): run \vxvm\run.cmd from the test CD as
rem administrator. The results then go to a folder on the desktop. Do this
rem on a test system: it installs and removes VistaExt. By hand there is no
rem Safe Mode part: its next step runs at logon and must be administrator,
rem which is certain only in the VMs (built-in Administrator, no UAC). Without
rem it, Windows would start in Safe Mode again and again.
rem The hardware kit (tests/hw/RUN-TESTS.cmd) calls it as
rem   run.cmd <kit folder> installed <results folder>
rem to test the VistaExt installed on the PC: nothing is installed or removed,
rem no setting of the user's is changed, and it returns instead of pausing.
setlocal enableextensions enabledelayedexpansion
set "CDR=%~1"
if "%CDR%"=="" set "CDR=%~d0"
set "SELF=%~f0"
set "R="
set "BYHAND="
set "INSTALLED="
if /i "%~2"=="installed" (
    set "INSTALLED=1"
    set "BYHAND=1"
    set "R=%~3"
    if not exist "%~3" mkdir "%~3"
)
rem (the results disk of a VM can take a moment after the start)
if not defined INSTALLED for /l %%t in (1,1,6) do if not defined R (
    for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
    if not defined R ping -n 3 127.0.0.1 >nul
)
mode COM1:115200,n,8,1 >nul 2>&1
if not defined R (
    set "BYHAND=1"
    set "R=%USERPROFILE%\Desktop\VistaExt test results"
)
if defined BYHAND if not defined INSTALLED (
    set "ADMIN="
    net session >nul 2>&1 && set "ADMIN=1"
    if not defined ADMIN fltmc >nul 2>&1 && set "ADMIN=1"
    if not defined ADMIN (
        echo Right-click run.cmd and choose "Run as administrator".
        pause
        exit /b 1
    )
    if exist "%ProgramFiles%\VistaExt\vxauto.exe" (
        echo VistaExt is already installed on this PC, and this test would remove it.
        echo Uninstall VistaExt first, restart Windows, then run this again.
        pause
        exit /b 1
    )
    echo This installs VistaExt, tests it and uninstalls it again.
    echo Results: !R!
    pause
    if not exist "!R!" mkdir "!R!"
)
set "LOG=%R%\results.txt"
set "T=%SystemDrive%\vxt"
set "VX=%ProgramFiles%\VistaExt"
set "SYS=%windir%\System32"
set "WOW=%windir%\SysWOW64"
set "LAYERS=HKLM\SOFTWARE\VistaExt\Layers"
rem VistaExt's diagnostics folder (src/common/diag.h)
set "DIAG=%ProgramData%\VistaExt Diagnostics"
set "MSISVC=HKLM\SYSTEM\CurrentControlSet\Services\msiserver"
set "IFEO=HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options"
rem the Safe Mode part restarts Windows twice; these carry the run across
set "SAFESTATE=%SystemDrive%\vxt-safe.state"
set "SAFEAFTER=%SystemDrive%\vxt-safe.after"
set PASS=0
set FAIL=0
set ERN=0
if exist "%SAFESTATE%" for /f "usebackq tokens=1,2" %%a in ("%SAFESTATE%") do (set "PASS=%%a" & set "FAIL=%%b")
if not exist "%SAFESTATE%" > "%LOG%" echo VistaExt test on real Windows

set "CV=?"
set "BLD=?"
set "PN=?"
set "CSD="
set "K=HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion"
for /f "tokens=2*" %%a in ('reg query "%K%" /v ProductName 2^>nul ^| find "REG_"') do set "PN=%%b"
for /f "tokens=2*" %%a in ('reg query "%K%" /v CSDVersion 2^>nul ^| find "REG_"') do set "CSD=%%b"
for /f "tokens=2*" %%a in ('reg query "%K%" /v CurrentVersion 2^>nul ^| find "REG_"') do set "CV=%%b"
for /f "tokens=2*" %%a in ('reg query "%K%" /v CurrentBuildNumber 2^>nul ^| find "REG_"') do set "BLD=%%b"
set "OSA=x86"
if /i "%PROCESSOR_ARCHITECTURE%"=="AMD64" set "OSA=x64"
set "REALVER=!CV!.!BLD!"
if exist "%SAFESTATE%" (
    set "B=%T%\bin\%OSA%"
    set "NF=!B!\nofault.exe"
    if "%~2"=="safemode" goto :safe_in
    if exist "%SAFEAFTER%" goto :safe_after
    if exist "%SystemDrive%\vxt-uninst.after" goto :uninst_after
)
call :say "Windows: !PN! !CSD!, version !CV!, build !BLD!, %OSA%"
call :say "Started: %DATE% %TIME%"

if exist "%T%" rd /s /q "%T%"
xcopy "%CDR%\vxvm" "%T%\" /e /i /q /y >nul
attrib -r "%T%\*" /s /d >nul
set "B=%T%\bin\%OSA%"
set "NF=%B%\nofault.exe"
if defined INSTALLED goto :installed_run
if exist "%T%\only-upgrade.txt" goto :upgrade
if exist "%T%\only-mitig.txt" (
    call :say "### mitigtest (no VistaExt): x64/x86 as this Windows has them"
    "%B%\mitigtest.exe" >> "%LOG%" 2>&1
    if "%OSA%"=="x64" "%T%\bin\x86\mitigtest.exe" >> "%LOG%" 2>&1
    goto :finish
)

goto :before_install

rem ------------------------------------------- the installed VistaExt (hardware kit)
:installed_run
call :say "### the VistaExt installed on this PC: nothing is installed or removed"
if not exist "%VX%\vxauto.exe" (
    set /a FAIL+=1
    call :say "FAIL: VistaExt is not installed in %VX%"
    goto :finish
)
"%B%\probe.exe" > "%R%\probe-%OSA%.txt" 2>&1
if "%OSA%"=="x64" "%T%\bin\x86\probe.exe" > "%R%\probe-x86.txt" 2>&1
call :bench
call :apisettests x64
call :apisettests x86
call :archtests x64
call :archtests x86
call :memtests x64
call :memtests x86
call :tentests x64
call :tentests x86
goto :finish

:before_install
rem ---------------------------------------------------------- before install
rem Microsoft's C runtime update (KB3118401, which VistaExt needs) brings its
rem own api-ms-win-core-synch-l1-2-0.dll. VistaExt never replaces a Windows
rem file, so where it is, programs need patching for that API set.
set "OWNSYS="
set "OWNWOW="
if exist "%SYS%\api-ms-win-core-synch-l1-2-0.dll" set "OWNSYS=1"
if "%OSA%"=="x64" if exist "%WOW%\api-ms-win-core-synch-l1-2-0.dll" set "OWNWOW=1"
if defined OWNSYS call :say "Windows' own api-ms-win-core-synch-l1-2-0.dll is here already (a Microsoft update)"
call :say "### before VistaExt: a program that imports through API sets"
call :run 60 "%B%\apitest.exe"
call :nonzero "API-set program cannot start without VistaExt" !RC!
rem what a program finds on this Windows: compared again with VistaExt installed
"%B%\probe.exe" > "%R%\probe-before.txt" 2>&1

rem ---------------------------------------------------------------- install
call :say "### install.cmd"
cmd /c ""%T%\VistaExt\install.cmd"" < nul > "%R%\install.txt" 2>&1
call :expect "install.cmd succeeds" 0 !errorlevel!
type "%R%\install.txt" | find "file(s) added" >> "%LOG%"
call :exists "kernelvx.dll added to System32" "%SYS%\kernelvx.dll"
call :exists "uservx.dll added to System32" "%SYS%\uservx.dll"
call :exists "VistaExt's API sets are in one file of its own: vxapi.dll" "%SYS%\vxapi.dll"
call :absent "... and not one file each, as before 1.5" "%SYS%\vxs-*"
if "%OSA%"=="x64" call :exists "32-bit kernelvx.dll added to SysWOW64" "%WOW%\kernelvx.dll"
if "%OSA%"=="x64" call :exists "32-bit API sets in SysWOW64" "%WOW%\vxapi.dll"
call :say "### programs VistaExt does not run see exactly what Windows has"
rem no file with a Windows name that is VistaExt's, in either system folder
set "WN=0"
for %%d in ("%SYS%" "%WOW%") do if exist "%%~d" (
    for %%f in ("%%~d\api-ms-win-*.dll" "%%~d\ext-ms-win-*.dll" "%%~d\combase.dll" "%%~d\shcore.dll" "%%~d\d3d12.dll" "%%~d\kernelbase.dll" "%%~d\bcryptprimitives.dll") do (
        findstr /m /l /c:"VistaExt-owned-file" "%%~f" >nul 2>&1 && (set /a WN+=1 & >>"%LOG%" echo   VistaExt's, with a Windows name: %%~f)
    )
)
call :expect "no VistaExt file with a Windows name (api-ms-win-*, combase, shcore, d3d12, kernelbase, bcryptprimitives)" 0 !WN!
"%B%\probe.exe" > "%R%\probe-after.txt" 2>&1
call :expect "a program VistaExt does not run loads none of VistaExt's DLLs by a Windows name" 0 !errorlevel!
"%B%\probe.exe" /ldr api-ms-win-core-url-l1-1-0.dll >nul 2>&1
set "URLRC=!errorlevel!"
if "%CV%"=="6.2" set "URLOWN=1"
if "%CV%"=="6.3" set "URLOWN=1"
if defined URLOWN (call :expect "Windows 8 and 8.1 have api-ms-win-core-url-l1-1-0 themselves" 0 !URLRC!) else (call :expect "... nor, through Windows' loader, an API set this Windows lacks (api-ms-win-core-url-l1-1-0)" 1 !URLRC!)
fc "%R%\probe-before.txt" "%R%\probe-after.txt" >nul
call :expect "... and finds exactly the DLLs it found before VistaExt was installed" 0 !errorlevel!
if "%OSA%"=="x64" (
    "%T%\bin\x86\probe.exe" > "%R%\probe-after-x86.txt" 2>&1
    call :expect "the same for a 32-bit program" 0 !errorlevel!
)
call :exists "tools installed: vxpatch, msifix, the VistaExt window" "%VX%\vxcenter.exe"
set "SM=%ALLUSERSPROFILE%\Microsoft\Windows\Start Menu\Programs"
call :startmenu
reg query "HKLM\SOFTWARE\Classes\exefile\shell\VistaExt" /v Extended >nul 2>&1
call :expect "right-click a program: 'VistaExt settings...' only with Shift held" 0 !errorlevel!
reg query "HKLM\SOFTWARE\Classes\Msi.Package\shell\VistaExtInstall" >nul 2>&1
call :expect "right-click a package: no entry of VistaExt's (its own 'Install' goes through msifix)" 1 !errorlevel!
reg query "HKLM\SOFTWARE\Classes\exefile\shell\VistaExtRun" /ve 2>nul | find "Open with VistaExt" >nul
call :expect "right-click a program: 'Open with VistaExt'" 0 !errorlevel!
reg query "HKLM\SOFTWARE\Classes\Directory\shell\VistaExtUses\command" /ve 2>nul | find "/uses" >nul
call :expect "right-click a folder: 'What does it use? (VistaExt)'" 0 !errorlevel!
"%ProgramFiles%\VistaExt\vxctl.exe" lacks "%SystemDrive%\vxlacks.txt"
call :expect "the list of what VistaExt lacks on this Windows" 0 !errorlevel!
find "CfRegisterSyncRoot" "%SystemDrive%\vxlacks.csv" >nul 2>&1
call :expect "... has a function of Windows 10 nobody added" 0 !errorlevel!
find "GetTickCount" "%SystemDrive%\vxlacks.csv" | find "kernel32.dll" >nul 2>&1
call :expect "... and none that this Windows has" 1 !errorlevel!
findstr /b /l /c:"\"CreateFile\"" /c:"\"VerQueryValueW\"" /c:"\"RtlVirtualUnwind\"" /c:"\"RoOriginateError\"" /c:"\"Ellipse\"" /c:"\"GetModuleInformation\"" "%SystemDrive%\vxlacks.csv"
call :expect "... no macro, no C++ helper, none from another DLL than the documentation says" 1 !errorlevel!
"%ProgramFiles%\VistaExt\vxctl.exe" uses "%ProgramFiles%\VistaExt\vxctl.exe" "%SystemDrive%\vxuses.txt" >nul
find "Files looked at:" "%SystemDrive%\vxuses.txt" >nul 2>&1
call :expect "the list of what a program uses" 0 !errorlevel!
reg query "HKLM\SOFTWARE\Classes\lnkfile\shell\VistaExtRun" >nul 2>&1
call :expect "right-click a shortcut: nothing registered (Windows shows the program's entry there)" 1 !errorlevel!
reg query "HKLM\SOFTWARE\Classes\exefile\shellex\PropertySheetHandlers\VistaExt" /ve 2>nul | find "{F8A888D0-2EAB-4191-83F4-40D4C8D4C1DE}" >nul
call :expect "Properties of a program: the tab VistaExt" 0 !errorlevel!
reg query "HKLM\SOFTWARE\Classes\lnkfile\shellex\PropertySheetHandlers\VistaExt" >nul 2>&1
call :expect "... and of a shortcut" 0 !errorlevel!
reg query "HKLM\SOFTWARE\Classes\CLSID\{F8A888D0-2EAB-4191-83F4-40D4C8D4C1DE}\InprocServer32" /ve 2>nul | find /i "vxprop.dll" >nul
call :expect "... its DLL registered" 0 !errorlevel!
call :exists "... and installed" "%SYS%\vxprop.dll"
findstr /i /l /c:"System32\kernelbase.dll" "%VX%\installed.txt" >nul
set "KB=!errorlevel!"
if "%CV%"=="6.0" call :expect "Vista: no kernelbase.dll added (kernelvx stands in for it, for programs VistaExt runs)" 1 !KB!
if "%CV%"=="6.1" call :expect "Windows 7: its own kernelbase.dll left alone" 1 !KB!
if "%CV%"=="6.2" call :expect "Windows 8: its own kernelbase.dll left alone" 1 !KB!
rem one installer, four builds: it must pick this Windows' and architecture's
set "WANTB=win7-%OSA%"
if "%CV%"=="6.0" set "WANTB=vista-%OSA%"
if "%CV%"=="6.2" set "WANTB=win8-%OSA%"
if "%CV%"=="6.3" set "WANTB=win8-%OSA%"
reg query "HKLM\SOFTWARE\VistaExt" /v Build 2>nul | find "!WANTB!" >nul
call :expect "the installer picked the build for this Windows (!WANTB!)" 0 !errorlevel!
if "%CV%"=="6.0" call :exists "Vista build: VistaExt's bcryptprimitives as bcryptprimvx.dll" "%SYS%\bcryptprimvx.dll"
if "%CV%"=="6.0" call :absent "Vista build: no bcryptprimitives.dll (Vista has none; programs VistaExt does not run must not find one)" "%SYS%\bcryptprimitives.dll"
if "%CV%"=="6.1" call :exists "Windows 7 build: bcryptprimvx.dll added" "%SYS%\bcryptprimvx.dll"
if "%CV%"=="6.2" call :absent "Windows 8 build: no bcryptprimvx.dll (Windows 8 has what it adds)" "%SYS%\bcryptprimvx.dll"
findstr /m /l /c:"VistaExt-owned-file" "%SYS%\kernelvx.dll" >nul 2>&1
call :expect "VistaExt's DLLs carry the ownership marker" 0 !errorlevel!
findstr /m /l /c:"VistaExt-owned-file" "%SYS%\kernel32.dll" >nul 2>&1
call :expect "Windows' own DLLs do not" 1 !errorlevel!

call :say "### the tray icon, its autostart and the defaults"
call :exists "the tray icon program is installed" "%VX%\vxtray.exe"
reg query "HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\Run" /v VistaExt 2>nul | find /i "vxtray.exe" >nul
call :expect "the tray icon starts with Windows (Run entry)" 0 !errorlevel!
reg query "HKLM\SOFTWARE\VistaExt" /v Version 2>nul | find "WIN10" >nul
call :expect "programs are told Windows 10 by default" 0 !errorlevel!
reg query "HKLM\SOFTWARE\VistaExt" /v Enabled 2>nul | find "0x1" >nul
call :expect "VistaExt is on after installing" 0 !errorlevel!
sc query VistaExtAuto | find "RUNNING" >nul
call :expect "VistaExt's service runs (hidden, no window)" 0 !errorlevel!
sc qc VistaExtAuto | find "DELAYED" >nul
call :expect "the service starts with Windows, not delayed (programs started at sign-in need it)" 1 !errorlevel!
rem Whoever can add an instance of the service's pipe answers other people's requests
"%B%\pipetest.exe" > "%R%\pipetest.txt" 2>&1
call :expect "an ordinary user can ask the service, but not answer in its name" 0 !errorlevel!
rem Windows 8 starts with its Start screen: to the desktop
if "%CV%"=="6.2" (
    2>nul >COM1 echo KEYS meta_l-d
    ping -n 4 127.0.0.1 >nul
)
start "" "%VX%\vxtray.exe" /showmenu
ping -n 5 127.0.0.1 >nul
tasklist /fi "imagename eq vxtray.exe" 2>nul | find /i "vxtray.exe" >nul
call :expect "the tray icon runs" 0 !errorlevel!
2>nul >COM1 echo SHOT tray-menu
ping -n 4 127.0.0.1 >nul
2>nul >COM1 echo KEYS esc
ping -n 2 127.0.0.1 >nul
start "" "%VX%\vxtray.exe"
ping -n 3 127.0.0.1 >nul
tasklist /fi "imagename eq vxtray.exe" 2>nul | find /c /i "vxtray.exe" | find "1" >nul
call :expect "only one tray icon per user, also when started again" 0 !errorlevel!
rem the tests below give programs their own versions; the global setting has its own part
call :run 60 "%VX%\vxauto.exe" /setver REAL

call :say "### a VistaExt file that Windows replaced (as Windows Update can) is left alone"
rem (a contract none of Vista, 7 and 8.0 has: VistaExt's own file on each)
set "REPL=%SYS%\api-ms-win-core-winrt-string-l1-1-1.dll"
copy /y "%SYS%\version.dll" "%REPL%" >nul
cmd /c ""%T%\VistaExt\install.cmd"" < nul > "%R%\install2.txt" 2>&1
call :expect "install.cmd again, over an existing install, succeeds" 0 !errorlevel!
fc /b "%REPL%" "%SYS%\version.dll" >nul
call :expect "reinstalling does not overwrite the Windows file" 0 !errorlevel!

rem ------------------------------------------------ recommended settings
call :say "### vxpatch /auto on a Chromium-style folder saves the Chromium options"
set "FC=%T%\fakechrome"
mkdir "%FC%" 2>nul
copy /y "%B%\vxtest.exe" "%FC%\app.exe" >nul
copy /y "%B%\memdll.dll" "%FC%\chrome_elf.dll" >nul
call :run 120 "%VX%\vxpatch.exe" /auto /q "%FC%"
reg query "%LAYERS%" /v "%FC%\\" 2>nul | find "ARGS:--disable-gpu --disable-gpu-compositing" >nul
call :expect "... the saved setting has the options, intact" 0 !errorlevel!
rem saved by 1.8.6 and older, which switched the sandbox off: gone once the setting is changed
reg add "%LAYERS%" /v "%FC%\\" /d "WIN10 ARGS:--no-sandbox=1 --disable-gpu --disable-gpu-compositing --mine" /f >nul
call :run 120 "%VX%\vxctl.exe" config "%FC%" --webview2
reg query "%LAYERS%" /v "%FC%\\" 2>nul | find "WEBVIEW2 ARGS:--disable-gpu --disable-gpu-compositing --mine" >nul
call :expect "... an old setting that is changed is saved without --no-sandbox" 0 !errorlevel!
call :run 120 "%VX%\vxpatch.exe" /undo /q "%FC%"
reg delete "%LAYERS%" /v "%FC%\\" /f >nul 2>&1
rem a renamed Chromium (Edge: msedge_elf.dll): only V8's and ICU's data
rem files, in a version folder below the program
set "FE=%T%\fakeedge"
mkdir "%FE%\1.0.0.0" 2>nul
copy /y "%B%\vxtest.exe" "%FE%\browser.exe" >nul
copy /y "%B%\memdll.dll" "%FE%\1.0.0.0\browser_elf.dll" >nul
> "%FE%\1.0.0.0\icudtl.dat" echo x
> "%FE%\1.0.0.0\v8_context_snapshot.bin" echo x
call :run 120 "%VX%\vxpatch.exe" /auto /q "%FE%"
reg query "%LAYERS%" /v "%FE%\\" 2>nul | find "ARGS:--disable-gpu --disable-gpu-compositing" >nul
call :expect "... a renamed Chromium (only V8/ICU data files) is recognized too" 0 !errorlevel!
call :run 120 "%VX%\vxpatch.exe" /undo /q "%FE%"
reg delete "%LAYERS%" /v "%FE%\\" /f >nul 2>&1

if exist "%T%\only-reports.txt" (
    call :menus
    if exist "%T%\only-menus.txt" goto :finish
    call :reports x64
    call :reports x86
    call :menuentries
    goto :finish
)
if exist "%T%\only-ten.txt" (
    call :tentests x64
    call :tentests x86
    goto :finish
)
if exist "%T%\only-setups.txt" (
    call :setuptests
    goto :finish
)
if exist "%T%\only-diag.txt" goto :diag
if exist "%T%\only-shellx.txt" goto :shellx
if exist "%T%\only-watch.txt" goto :watchdiag
if exist "%T%\only-uninst.txt" goto :uninst
rem --------------------------------------------------------- performance
call :bench
if exist "%T%\only-bench.txt" goto :finish

rem ------------------------------------------- programs importing API sets
call :apisettests x64
call :apisettests x86

rem ------------------------------------------------- programs, per architecture
call :archtests x64
call :archtests x86

rem ---------------------------------------- in-memory mode (vxload.dll)
call :memtests x64
call :memtests x86

rem -------------------------------------------------------------------- msi
call :msitests

rem ------------------------------------- the global version, setups, the switch
call :globaltests
call :setuptests
call :tentests x64
call :tentests x86
call :nativetests
call :diagtests
call :switchtests

rem ------------------------------------------------- Safe Mode (two restarts)
if defined BYHAND (call :say "### Safe Mode: not tested when run by hand") else call :safe_prepare
:safe_done

rem ------------------------------------------------------- VistaExt Center
call :say "### VistaExt window (picture: center.png)"
>>"%LOG%" 2>&1 "%NF%" 60 "%B%\guishot.exe" "%VX%\vxcenter.exe" "%T%\%OSA%\app\vxtest.exe" "%R%\center.bmp" /onscreen
call :expect "the VistaExt window opens and lists the program's needs" 0 !errorlevel!

call :menuentries
call :menus
call :reports x64
call :reports x86

rem -------------------------------------------------------------- uninstall
call :say "### uninstall.cmd while a program is running whose file an earlier version changed"
set "BUSY=%T%\busy"
mkdir "%BUSY%" 2>nul
rem the test program: it needs VistaExt on Vista, 7 and 8 alike (/wait keeps it open)
copy /y "%B%\vxtest.exe" "%BUSY%\vxbusy.exe" >nul
call :asearlier "%BUSY%\vxbusy.exe"
call :run 120 "%VX%\vxpatch.exe" /q "%T%\%OSA%\app\vxtest.exe"
start "" "%BUSY%\vxbusy.exe" /wait:300
ping -n 4 127.0.0.1 >nul
cmd /c ""%VX%\uninstall.cmd"" < nul > "%R%\uninstall-busy.txt" 2>&1
call :expect "uninstall.cmd stops: its file cannot be put back now" 1 !errorlevel!
call :exists "... and removes nothing: the DLLs stay" "%SYS%\kernelvx.dll"
call :exists "... and the tools stay" "%VX%\vxpatch.exe"
call :run 60 "%T%\%OSA%\app\vxtest.exe"
call :expect "... and the other programs keep working" 0 !RC!
taskkill /f /im vxbusy.exe >nul 2>&1
ping -n 3 127.0.0.1 >nul

call :say "### uninstall.cmd (with programs still set up, switched off and on once)"
set "APP=%T%\%OSA%\app\vxtest.exe"
call :run 120 "%VX%\vxpatch.exe" /q "%APP%"
rem Windows Search's filter host can have VistaExt's API-set DLLs loaded (with
rem the deps baseline's updates, a component it loads imports two of them; see
rem KNOWN_RISKS "New system DLLs"). uninstall.cmd then rightly leaves them for
rem a restart. Stopped here (a test VM) so that removal in this session is checked.
net stop WSearch >nul 2>&1
taskkill /f /im SearchFilterHost.exe >nul 2>&1
taskkill /f /im SearchProtocolHost.exe >nul 2>&1
cmd /c ""%VX%\uninstall.cmd"" < nul > "%R%\uninstall.txt" 2>&1
call :expect "uninstall.cmd succeeds" 0 !errorlevel!
rem (vxpatch /undoall once crashed here after its work, and nobody noticed)
call :has "... and vxpatch /undoall got to its end" "%R%\uninstall.txt" "program(s) put back."
if exist "%SYS%\kernelvx.dll" (
    rem who still has it loaded (diagnosis for the check below)
    >>"%LOG%" echo   processes with kernelvx.dll loaded:
    tasklist /m kernelvx.dll >> "%LOG%" 2>&1
)
call :absent "kernelvx.dll removed from System32" "%SYS%\kernelvx.dll"
if defined OWNSYS (call :exists "Windows' own API-set DLL kept" "%SYS%\api-ms-win-core-synch-l1-2-0.dll") else (call :absent "API-set DLLs removed" "%SYS%\api-ms-win-core-synch-l1-2-0.dll")
call :absent "VistaExt's API sets removed" "%SYS%\vxapi.dll"
if "%OSA%"=="x64" call :absent "32-bit kernelvx.dll removed from SysWOW64" "%WOW%\kernelvx.dll"
if "%CV%"=="6.0" call :absent "Vista: added kernelbase.dll removed" "%SYS%\kernelbase.dll"
if "%CV%"=="6.1" call :exists "Windows 7: its own kernelbase.dll still there" "%SYS%\kernelbase.dll"
call :absent "VistaExt folder removed" "%VX%"
if exist "%VX%" (>>"%LOG%" echo   left in %VX%:& dir /b /a "%VX%" >>"%LOG%" 2>&1)
reg query "HKLM\SOFTWARE\VistaExt" >nul 2>&1
call :expect "VistaExt settings removed" 1 !errorlevel!
reg query "HKLM\SOFTWARE\Classes\exefile\shell\VistaExt" >nul 2>&1
call :expect "Explorer entries removed" 1 !errorlevel!
reg query "HKLM\SOFTWARE\Classes\Directory\shell\VistaExtUses" >nul 2>&1
call :expect "... none on folders" 1 !errorlevel!
reg query "HKLM\SOFTWARE\Classes\lnkfile\shell\VistaExtRun" >nul 2>&1
call :expect "... none on shortcuts" 1 !errorlevel!
reg query "HKLM\SOFTWARE\Classes\exefile\shellex\PropertySheetHandlers\VistaExt" >nul 2>&1
call :expect "the tab in Properties removed" 1 !errorlevel!
reg query "HKLM\SOFTWARE\Classes\CLSID\{F8A888D0-2EAB-4191-83F4-40D4C8D4C1DE}" >nul 2>&1
call :expect "... and its registration" 1 !errorlevel!
fc /b "%APP%" "%T%\bin\%OSA%\vxtest.exe" >nul
call :expect "a program that was set up is as it was" 0 !errorlevel!
fc /b "%BUSY%\vxbusy.exe" "%B%\vxtest.exe" >nul
call :expect "... also the one an earlier version had changed and that was running before" 0 !errorlevel!
call :exists "the file Windows replaced is kept" "%REPL%"
reg query "HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\Run" /v VistaExt >nul 2>&1
call :expect "the tray icon's autostart is removed" 1 !errorlevel!
tasklist /fi "imagename eq vxtray.exe" 2>nul | find /i "vxtray.exe" >nul
call :expect "the tray icon is closed" 1 !errorlevel!
sc query VistaExtAuto >nul 2>&1
call :expect "the service is removed (sc: no such service)" 1060 !errorlevel!
reg query "HKCU\Software\VistaExt" >nul 2>&1
call :expect "the user's own VistaExt settings are removed" 1 !errorlevel!
call :absent "no VistaExt.off folder is left in System32" "%SYS%\VistaExt.off"
call :absent "Start menu: the VistaExt folder is removed" "%SM%\VistaExt"
call :absent "the change log is removed" "%ProgramData%\VistaExt\VistaExt.log"
reg query "%IFEO%" /s /d /f vxload.dll > "%R%\uninstall-ifeo.txt" 2>&1
reg query "%IFEO%" /s /d /f vxrun >> "%R%\uninstall-ifeo.txt" 2>&1
findstr /i /c:"VerifierDlls" /c:"Debugger" "%R%\uninstall-ifeo.txt" >nul
call :expect "no Image File Execution Options entry of VistaExt's is left, for any program" 1 !errorlevel!
if not "%CV%"=="6.2" if not "%CV%"=="6.3" (
    reg query "%MSISVC%" /v RequiredPrivileges | find "SeCreateSymbolicLinkPrivilege" >nul
    call :expect "removed: Windows Installer's service has only its own privileges again" 1 !errorlevel!
)
del /f /q "%REPL%" >nul 2>&1
call :run 60 "%B%\apitest.exe"
call :nonzero "API-set program cannot start again once VistaExt is removed" !RC!

rem ---------------------------------------------------------------- the end
:finish
wevtutil qe Application /c:40 /rd:true /f:text > "%R%\events.txt" 2>&1
rem VistaExt's own programs must never crash (event 1000: "Faulting application")
wevtutil qe Application "/q:*[System[(EventID=1000)]]" /f:text > "%R%\crashes.txt" 2>&1
findstr /i "vxpatch.exe vxauto.exe vxcenter.exe vxtray.exe vxwatch.exe msifix.exe VistaExtSetup VistaExtUninstall" "%R%\crashes.txt" >nul
call :expect "none of VistaExt's own programs crashed" 1 !errorlevel!
call :say "Finished: %DATE% %TIME%"
for /f "delims=" %%v in ('ver') do call :say "%%v %OSA%"
call :say "RESULT: !PASS! passed, !FAIL! failed"
echo done> "%R%\done.marker"
if defined INSTALLED exit /b !FAIL!
rem a picture of the result (for the release notes): a window of its own,
rem in front, with only the end of the run in it (this console may be
rem behind another window or scrolled); the host takes it within 2 s
> "%T%\result.txt" echo VistaExt test suite
for /f "delims=" %%v in ('ver') do >> "%T%\result.txt" echo %%v %OSA%
>> "%T%\result.txt" echo Finished: %DATE% %TIME%
>> "%T%\result.txt" echo.
>> "%T%\result.txt" echo RESULT: !PASS! passed, !FAIL! failed
if !FAIL! gtr 0 findstr /b /c:"FAIL:" "%LOG%" >> "%T%\result.txt"
start "VistaExt test result" cmd /k "mode con cols=80 lines=25 & color f0 & type %T%\result.txt"
ping -n 4 127.0.0.1 >nul
2>nul >COM1 echo SHOT result
ping -n 5 127.0.0.1 >nul
if defined BYHAND (
    echo.
    echo Results: !R!\results.txt
    pause
    exit /b 0
)
(echo VXTEST done)>COM1
shutdown /s /t 3 /f
exit /b 0

rem =========================================================================
:archtests
set "A=%~1"
if "%OSA%"=="x86" if "%A%"=="x64" goto :eof
set "W=%T%\%A%"
set "APP=%W%\app\vxtest.exe"
set "ORIG=%T%\bin\%A%\vxtest.exe"
mkdir "%W%\app" "%W%\wv2rt" 2>nul
copy /y "%ORIG%" "%APP%" >nul

call :say "### %A%: without VistaExt"
call :run 60 "%APP%"
call :expect "%A% the test program is refused by Windows - entry point not found" -1073741511 !RC!

call :say "### %A%: vxpatch /check, then vxpatch"
call :run 120 "%VX%\vxpatch.exe" /check "%APP%"
call :run 60 "%APP%"
call :expect "%A% /check changes nothing" -1073741511 !RC!
call :run 120 "%VX%\vxpatch.exe" "%APP%"
call :expect "%A% vxpatch sets the program up" 0 !RC!
fc /b "%APP%" "%ORIG%" >nul
call :expect "%A% ... without changing its file" 0 !errorlevel!

call :say "### %A%: the program with VistaExt's own code"
set VX_NO_NATIVE=1
call :run 60 "%APP%"
set VX_NO_NATIVE=
call :expect "%A% it runs, all checks pass - VistaExt's own code" 0 !RC!
call :say "### %A%: the program with Windows' own functions first"
call :run 60 "%APP%"
call :expect "%A% it runs, all checks pass - Windows' functions first" 0 !RC!

call :say "### %A%: Windows version setting"
call :run 60 "%VX%\vxpatch.exe" /q /winver:WIN11 "%APP%"
call :run 60 "%APP%" /expect:10.0.22631
call :expect "%A% set to Windows 11 with vxpatch /winver: versions and kernel32's file version agree" 0 !RC!
reg add "%LAYERS%" /v "%APP%" /d "WIN10 ARGS:--hello-from-vistaext" /f >nul
call :run 60 "%APP%" /expect:10.0.19045
call :expect "%A% set to Windows 10: GetVersionEx, RtlGetVersion and VerifyVersionInfo agree" 0 !RC!
reg add "%LAYERS%" /v "%APP%" /d "WIN7" /f >nul
call :run 60 "%APP%" /expect:6.1.7601
call :expect "%A% set to Windows 7" 0 !RC!
reg delete "%LAYERS%" /v "%APP%" /f >nul
reg add "%LAYERS%" /v "%W%\app\\" /d "WIN81" /f >nul
call :run 60 "%APP%" /expect:6.3.9600
call :expect "%A% folder set to Windows 8.1 applies to the program inside" 0 !RC!
reg delete "%LAYERS%" /v "%W%\app\\" /f >nul

call :say "### %A%: WebView2 runtime folder"
copy /y "%ORIG%" "%W%\wv2rt\msedgewebview2.exe" >nul
call :run 120 "%VX%\vxpatch.exe" /q /wv2runtime:%A% "%W%\wv2rt"
"%NF%" 60 "%APP%" > "%W%\wv2.txt" 2>&1
type "%W%\wv2.txt" | find "WEBVIEW2" >> "%LOG%"
find /i "wv2rt" "%W%\wv2.txt" >nul
call :expect "%A% the program is given the WebView2 runtime folder" 0 !errorlevel!
reg delete "HKLM\SOFTWARE\VistaExt\WebView2" /f >nul 2>&1

call :say "### %A%: the program updates itself"
copy /b /y "%ORIG%" + "%T%\run.cmd" "%W%\new1.exe" >nul
copy /y "%W%\new1.exe" "%APP%" >nul
call :run 60 "%APP%"
call :expect "%A% its new file runs at once" 0 !RC!

call :say "### %A%: vxpatch /undo"
call :run 120 "%VX%\vxpatch.exe" /undo "%APP%"
call :run 60 "%APP%"
call :expect "%A% /undo: refused by Windows again" -1073741511 !RC!
fc /b "%APP%" "%W%\new1.exe" >nul
call :expect "%A% ... and its file is still the new one" 0 !errorlevel!

rem What VistaExt up to 1.4 changed on disk: put back when the service starts
rem (it does after an update), and the program is set up instead.
call :say "### %A%: files that an earlier version changed"
mkdir "%W%\was" 2>nul
copy /y "%ORIG%" "%W%\was\vxwas.exe" >nul
call :asearlier "%W%\was\vxwas.exe"
fc /b "%W%\was\vxwas.exe" "%ORIG%" >nul
call :expect "%A% (the test changed one like that)" 1 !errorlevel!
rem one that updated itself since then: its old copy must not come back
copy /y "%ORIG%" "%W%\was\vxnew.exe" >nul
call :asearlier "%W%\was\vxnew.exe"
copy /y "%W%\new1.exe" "%W%\was\vxnew.exe" >nul
net stop VistaExtAuto >nul 2>&1
net start VistaExtAuto >nul 2>&1
for /l %%w in (1,1,30) do (if exist "%W%\was\*.vxorig" ping -n 3 127.0.0.1 >nul)
fc /b "%W%\was\vxwas.exe" "%ORIG%" >nul
call :expect "%A% its original is back" 0 !errorlevel!
call :absent "%A% ... its copy is gone" "%W%\was\vxwas.exe.vxorig"
call :run 60 "%W%\was\vxwas.exe"
call :expect "%A% ... and it runs" 0 !RC!
fc /b "%W%\was\vxnew.exe" "%W%\new1.exe" >nul
call :expect "%A% one that updated itself since then keeps its new file" 0 !errorlevel!
call :absent "%A% ... its outdated copy is gone" "%W%\was\vxnew.exe.vxorig"
call :run 60 "%W%\was\vxnew.exe"
call :expect "%A% ... and it runs" 0 !RC!
call :run 120 "%VX%\vxpatch.exe" /undo /q "%W%\was"
copy /y "%ORIG%" "%APP%" >nul
goto :eof

rem -------------------------------------------------------------------------
:apisettests
set "A=%~1"
if "%OSA%"=="x86" if "%A%"=="x64" goto :eof
set "W=%T%\%A%\api"
mkdir "%W%" 2>nul
copy /y "%T%\bin\%A%\apitest.exe" "%W%\apitest.exe" >nul
call :say "### %A%: program importing through API sets"
call :run 60 "%W%\apitest.exe"
call :nonzero "%A% unchanged it cannot start, exactly as without VistaExt (VistaExt's API sets are only for programs it runs)" !RC!
call :run 120 "%VX%\vxpatch.exe" /q "%W%\apitest.exe"
call :run 60 "%W%\apitest.exe"
call :expect "%A% set up: it gets VistaExt's API sets, and runs" 0 !RC!
call :run 120 "%VX%\vxpatch.exe" /undo /q "%W%\apitest.exe"
call :run 60 "%W%\apitest.exe"
call :nonzero "%A% undone: as before" !RC!
goto :eof

rem -------------------------------------------------------------------------
:msitests
set "M=%T%\msi"
mkdir "%M%" 2>nul
call :say "### msifix on a package that wants Windows 8.1 and Installer 5.0"
call :run 60 "%B%\msitest.exe" create "%M%\modern.msi" "%T%\bin\%OSA%\vxtest10.exe"
"%NF%" 120 "%VX%\msifix.exe" "%M%\modern.msi" "%M%\fixed.msi" > "%M%\fix.txt" 2>&1
set "RC=!errorlevel!"
type "%M%\fix.txt" >> "%LOG%"
call :expect "msifix makes a fixed copy" 0 !RC!
"%NF%" 60 "%B%\msitest.exe" dump "%M%\fixed.msi" "%M%\ca.exe" > "%M%\dump.txt" 2>&1
type "%M%\dump.txt" >> "%LOG%"
set "D=%M%\dump.txt"
call :has "64-bit check kept" "%D%" "[VersionNT64]"
call :has "XP check untouched" "%D%" "[VersionNT >= 501]"
call :has "negated check left as it is" "%D%" "[NOT (VersionNT >= 1000)]"
call :has "package platform kept" "%D%" "template=x64;1033"
call :has "package code kept" "%D%" "package code={11111111-2222-3333-4444-555555555555}"
call :has "install-step condition untouched without /all" "%D%" "[InstallFiles] [VersionNT >= 1000]"
call :has "custom action patched" "%M%\fix.txt" "custom action ModernCA: patched to use VistaExt"
if "%CV%"=="6.0" (
    call :has "Vista: Windows 8.1 check lowered" "%D%" "[Installed OR VersionNT >= 600]"
    rem (to this Windows' own build: 6003 after Server 2008 SP2's updates to 2020)
    call :has "Vista: build check lowered" "%D%" "WindowsBuild >= !BLD! AND VersionNT >= 600"
    call :has "Vista: schema lowered to 405" "%D%" "schema=405"
    call :has "Vista: Installer 5.0 table removed" "%D%" "MsiServiceConfig table: absent"
    call :hasnot "Vista: Installer 5.0 action removed" "%D%" "[MsiConfigureServices]"
)
if "%CV%"=="6.1" (
    call :has "Windows 7: Windows 8.1 check lowered" "%D%" "[Installed OR VersionNT >= 601]"
    call :has "Windows 7: build check lowered" "%D%" "WindowsBuild >= 7601 AND VersionNT>600"
    call :has "Windows 7: schema 500 kept" "%D%" "schema=500"
    call :has "Windows 7: Installer 5.0 table kept" "%D%" "MsiServiceConfig table: present"
)
rem The real test of the write-back (Wine cannot do this): the custom
rem action taken out of the fixed package must be the patched program.
call :say "### custom action from the fixed package"
call :run 60 "%M%\ca.exe"
call :expect "custom action stored in the fixed package is patched and runs (its header asked for Windows 10)" 0 !RC!
"%NF%" 60 "%B%\msitest.exe" dump "%M%\modern.msi" "%M%\caorig.exe" > "%M%\dumporig.txt" 2>&1
call :has "original package untouched" "%M%\dumporig.txt" "schema=500"
rem A setup (the EA app's) hands its package to MsiInstallProduct itself: that
rem must get the fixed copy, too (mvx.dll, msifix /prepare).
call :say "### a setup that installs its package itself"
set "PK=%ProgramData%\VistaExt\Packages\{11111111-2222-3333-4444-555555555555}"
rd /s /q "%PK%" 2>nul
"%NF%" 120 "%VX%\msifix.exe" /prepare "%M%\modern.msi" > "%M%\prep.txt" 2>&1
call :expect "msifix /prepare: this package needs a fixed copy" 100 !errorlevel!
type "%M%\prep.txt" >> "%LOG%"
>>"%LOG%" echo.
call :has "... and says where it is" "%M%\prep.txt" "Packages\\{11111111-2222-3333-4444-555555555555}\\modern.msi"
rd /s /q "%PK%" 2>nul
mkdir "%M%\own" 2>nul
copy /y "%B%\msitest.exe" "%M%\own\" >nul
call :run 120 "%VX%\vxpatch.exe" /q /force "%M%\own\msitest.exe"
call :run 180 "%M%\own\msitest.exe" install "%M%\modern.msi"
call :exists "a setup's MsiInstallProduct (by number) goes through a fixed copy" "%PK%\modern.msi"
rem ... or it starts msiexec (InstallShield): vxload gives that another command line
for %%o in ("" "-") do (
    rd /s /q "%PK%" 2>nul
    del "%M%\mx.log" 2>nul
    call :run 180 "%M%\own\msitest.exe" start "%%~o%M%\modern.msi" "%M%\mx.log"
    call :exists "a setup that starts msiexec (%%~o) goes through a fixed copy" "%PK%\modern.msi"
    type "%M%\mx.log" 2>nul > "%M%\mxa.txt"
    call :has "... and msiexec is given that copy, with the other arguments" "%M%\mxa.txt" "Packages\\{11111111-2222-3333-4444-555555555555}\\modern.msi"
)
"%NF%" 120 "%VX%\msifix.exe" /prepare "%PK%\modern.msi" > "%M%\prep2.txt" 2>&1
call :expect "msifix /prepare: a package that needs nothing stays as it is" 0 !errorlevel!
call :run 120 "%VX%\vxpatch.exe" /undo /q "%M%\own"
rd /s /q "%PK%" 2>nul
goto :eof

rem -------------------------------------------------------------------------
:memtests
set "A=%~1"
if "%OSA%"=="x86" if "%A%"=="x64" goto :eof
set "AD=%SYS%"
if "%OSA%"=="x64" if "%A%"=="x86" set "AD=%WOW%"
set "W=%T%\%A%\mem"
set "IFEO=HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options"
mkdir "%W%" "%T%\%A%\other" 2>nul
for %%f in (vxtest.exe memhost.exe memdll.dll apitest.exe crashtest.exe) do copy /y "%T%\bin\%A%\%%f" "%W%\" >nul
copy /y "%T%\bin\%A%\memdll.dll" "%W%\memdll2.dll" >nul
copy /y "%T%\bin\%A%\vxtest.exe" "%T%\%A%\other\vxtest.exe" >nul
call :say "### %A%: in-memory mode"
call :run 60 "%W%\memhost.exe"
call :expect "%A% memory: before, the program with a Windows 8 DLL is refused" -1073741511 !RC!
call :run 120 "%VX%\vxpatch.exe" "%W%"
call :expect "%A% memory: vxpatch /memory registers the folder" 0 !RC!
fc /b "%W%\vxtest.exe" "%T%\bin\%A%\vxtest.exe" >nul
call :expect "%A% memory: the program file is not changed" 0 !errorlevel!
fc /b "%W%\memdll.dll" "%T%\bin\%A%\memdll.dll" >nul
call :expect "%A% memory: the DLL file is not changed" 0 !errorlevel!
call :run 60 "%W%\vxtest.exe"
call :expect "%A% memory: the program runs, all checks pass" 0 !RC!
call :run 60 "%W%\memhost.exe"
call :expect "%A% memory: a DLL loaded at start and one loaded later are redirected too" 0 !RC!
rem (memhost also wants comctl32 version 6 despite "loadFrom" in its manifest,
rem and a shortcut object after SetDefaultDllDirectories: its exit codes 4, 5)
rem The same program through a link to its folder (the EA app: "EA Desktop" is a
rem symbolic link to the folder of its version), and through a junction
mklink /d "%T%\%A%\mem link" "%W%" >nul
mklink /j "%T%\%A%\mem junction" "%W%" >nul
call :run 60 "%T%\%A%\mem link\memhost.exe"
call :expect "%A% memory: a program started through a symbolic link is recognised" 0 !RC!
call :run 60 "%T%\%A%\mem junction\memhost.exe"
call :expect "%A% memory: ... and through a junction" 0 !RC!
rd "%T%\%A%\mem link" "%T%\%A%\mem junction"
rem The same program by its short name, right below the drive: C:\VXLONG~1\...
set "LONGDIR=%SystemDrive%\Vx long folder %A%"
mkdir "%LONGDIR%" 2>nul
for %%f in (memhost.exe memdll.dll memdll2.dll) do copy /y "%W%\%%f" "%LONGDIR%\" >nul
"%VX%\vxpatch.exe" /q "%LONGDIR%" >nul
for %%s in ("%LONGDIR%") do set "SHORTDIR=%%~fss"
if /i "!SHORTDIR!"=="%LONGDIR%" (call :say "  (this disk has no short names)") else (
    call :run 60 "!SHORTDIR!\memhost.exe"
    call :expect "%A% memory: a program started by its short name is recognised (!SHORTDIR!)" 0 !RC!
)
"%VX%\vxpatch.exe" /undo "%LONGDIR%" >nul
rd /s /q "%LONGDIR%"
call :run 60 "%T%\%A%\other\vxtest.exe"
call :expect "%A% memory: a program of the same name elsewhere is left alone" -1073741511 !RC!
rem API sets: the import goes to VistaExt's vxapi.dll (no api-ms file of
rem VistaExt's is in the system folder)
call :run 60 "%W%\apitest.exe"
call :expect "%A% memory: API-set imports go to VistaExt's own copy" 0 !RC!
rem TLS, both ends in one program: Windows' own, and what a program VistaExt
rem runs gets (on Vista secvx.dll, elsewhere Windows' own too)
copy /y "%T%\bin\%A%\tlslocal.exe" "%T%\%A%\other\" >nul
copy /y "%T%\bin\%A%\tlslocal.exe" "%W%\" >nul
call :run 120 "%T%\%A%\other\tlslocal.exe"
call :expect "%A% TLS: Windows' own, without VistaExt" 0 !RC!
"%VX%\vxpatch.exe" /q /force /winver:WIN10 "%W%\tlslocal.exe" >nul
set "SECVX="
if exist "%AD%\secvx.dll" set "SECVX=/secvx"
call :run 120 "%W%\tlslocal.exe" !SECVX!
call :expect "%A% TLS: in a program VistaExt runs !SECVX!" 0 !RC!
rem crash window: a windowed program that stops itself after 4 s
call :say "### %A%: crash window (picture: shots\crash-%A%.png)"
rem crashtest takes "told Windows 10" for "restarted from the crash window"
rem and ends at once: told this Windows' own version here, also on a PC whose
rem VistaExt tells every program Windows 10 (a real PC, the hardware kit)
reg add "HKCU\SOFTWARE\VistaExt\Layers" /v "%W%\crashtest.exe" /d REAL /f >nul 2>&1
del "%W%\restarted-as-10.txt" 2>nul
start "" "%W%\crashtest.exe"
call :watch_mark
ping -n 10 127.0.0.1 >nul
call :new_watchers
set "HW=1"
if !NEWW! GTR 0 set "HW=0"
if !HW!==1 (
    rem no window now: did it end, and how? (crash-details.log, "window:")
    >>"%LOG%" echo   the test's processes, and what the crash window noted:
    type "%T%\testpids.txt" >> "%LOG%"
    findstr /c:"window:" "%LOCALAPPDATA%\VistaExt\crash-details.log" >> "%LOG%" 2>&1
)
call :expect "%A% crash window appears after the program crashed" 0 !HW!
tasklist /fi "imagename eq crashtest.exe" 2>nul | find /i "crashtest.exe" >nul
call :expect "%A% ... and the program itself is gone (no Windows error box holding it)" 1 !errorlevel!
2>nul >COM1 echo SHOT crash-%A%
ping -n 6 127.0.0.1 >nul
call :new_watchers kill
rem a helper process (started by the program itself) that crashes gets no
rem window of its own: the main process is the one users see
start "" "%W%\crashtest.exe" /helper
call :watch_mark
ping -n 4 127.0.0.1 >nul
rem the program waits for its crashed helper (Windows Error Reporting may hold
rem it for a while); its own watcher runs, silently, until it ends: so wait for
rem the program to end before looking for a crash window
for /l %%w in (1,1,30) do (tasklist /fi "imagename eq crashtest.exe" 2>nul | find /i "crashtest.exe" >nul && ping -n 2 127.0.0.1 >nul)
ping -n 4 127.0.0.1 >nul
call :new_watchers
set "HW=1"
if !NEWW! GTR 0 (
    set "HW=0"
    rem a new watcher is still there: whose, and what is on screen
    2>nul >COM1 echo SHOT helper-!A!
    ping -n 6 127.0.0.1 >nul
    >>"%LOG%" echo   !NEWW! new watcher^(s^); still running:
    wmic process where "name='vxwatch.exe' or name='crashtest.exe' or name='WerFault.exe'" get ProcessId,ParentProcessId,CommandLine /format:list 2>nul | find "=" >> "%LOG%"
    wmic process get Name,ProcessId /format:csv 2>nul | find "," >> "%LOG%"
)
call :expect "%A% no crash window for a crashed helper process of a program" 1 !HW!
call :new_watchers kill
taskkill /f /im crashtest.exe >nul 2>&1
rem "Restart" with another version chosen: answered by the test hook, Windows 10
set VX_WATCH_TEST_CHOICE=WIN10
start "" "%W%\crashtest.exe"
set VX_WATCH_TEST_CHOICE=
for /l %%w in (1,1,20) do if not exist "%W%\restarted-as-10.txt" ping -n 2 127.0.0.1 >nul
call :exists "%A% crash window restarts the program told the chosen version (Windows 10)" "%W%\restarted-as-10.txt"
reg delete "HKCU\SOFTWARE\VistaExt\Layers" /v "%W%\crashtest.exe" /f >nul 2>&1
call :run 120 "%VX%\vxpatch.exe" /undo "%W%"
call :expect "%A% memory: /undo succeeds" 0 !RC!
call :run 60 "%W%\memhost.exe"
call :expect "%A% memory: after /undo it is refused again" -1073741511 !RC!
reg query "%IFEO%\memhost.exe" >nul 2>&1
call :expect "%A% memory: /undo removes the Image File Execution Options entry" 1 !errorlevel!
goto :eof

rem watch_mark: notes the test's own processes (crashtest.exe, its helper too), just started
:watch_mark
type nul > "%T%\testpids.txt"
for /l %%w in (1,1,2) do (
    ping -n 2 127.0.0.1 >nul
    for /f "tokens=2 delims=," %%i in ('tasklist /fi "imagename eq crashtest.exe" /fo csv /nh 2^>nul') do >>"%T%\testpids.txt" echo p%%~ip
)
goto :eof

rem new_watchers [kill]: NEWW = how many crash windows (vxwatch.exe) of those run now: the program itself starts
rem its own. Others belong to programs the user started meanwhile (a real PC). With "kill" they are closed.
:new_watchers
set "NEWW=0"
for /f "tokens=2,3 delims=," %%p in ('wmic process where "name='vxwatch.exe'" get ParentProcessId^,ProcessId /format:csv 2^>nul ^| find ","') do (
    for /f "delims=" %%q in ("%%q") do findstr /x /c:"p%%pp" "%T%\testpids.txt" >nul 2>&1 && (
        set /a NEWW+=1
        if /i "%~1"=="kill" taskkill /f /pid %%q >nul 2>&1
    )
)
goto :eof

rem ---------------------------------------------------------------------------
:menuentries
call :say "### right-click a program's shortcut: 'Open with VistaExt'"
set "LR=%T%\lnkrun"
mkdir "%LR%" 2>nul
copy /y "%B%\vxtest.exe" "%LR%\vxlnk.exe" >nul
>"%T%\mklnk.vbs" echo Set s = CreateObject("WScript.Shell").CreateShortcut(WScript.Arguments(0))
>>"%T%\mklnk.vbs" echo s.TargetPath = WScript.Arguments(1)
>>"%T%\mklnk.vbs" echo s.Arguments = "/wait:90"
>>"%T%\mklnk.vbs" echo s.WorkingDirectory = WScript.Arguments(2)
>>"%T%\mklnk.vbs" echo s.Save
cscript //nologo "%T%\mklnk.vbs" "%LR%\VxLnk.lnk" "%LR%\vxlnk.exe" "%LR%" >>"%LOG%" 2>&1
call :run 60 "%LR%\vxlnk.exe"
call :nonzero "before: the program cannot start without VistaExt's mode" !RC!
rem the menus as Explorer has them: one entry each, and the shortcut's is chosen
cscript //nologo "%T%\menu.vbs" "%LR%\vxlnk.exe" >>"%LOG%" 2>&1
call :expect "a program's right-click menu has one VistaExt entry" 1 !errorlevel!
cscript //nologo "%T%\menu.vbs" "%LR%" >>"%LOG%" 2>&1
call :expect "a folder's right-click menu has two VistaExt entries (the second: What does it use?)" 2 !errorlevel!
cscript //nologo "%T%\menu.vbs" "%LR%\VxLnk.lnk" "Open with VistaExt" >>"%LOG%" 2>&1
call :expect "a shortcut's right-click menu has one VistaExt entry" 1 !errorlevel!
set "LUP="
for /l %%w in (1,1,15) do if not defined LUP (tasklist /fi "imagename eq vxlnk.exe" 2>nul | find /i "vxlnk.exe" >nul && set "LUP=1" || ping -n 2 127.0.0.1 >nul)
if defined LUP (call :pass "the shortcut's program starts with VistaExt and its own arguments (/wait keeps it open)") else (call :fail "the shortcut's program starts with VistaExt and its own arguments")
taskkill /f /im vxlnk.exe >nul 2>&1
ping -n 3 127.0.0.1 >nul
call :run 60 "%LR%\vxlnk.exe"
call :expect "after: a plain double-click runs it too (it stays set up)" 0 !RC!
call :run 120 "%VX%\vxpatch.exe" /undo /q "%LR%"
goto :eof

rem ---------------------------------------------------------------------------
:reports
rem automatic error reports: every way a program goes wrong, and what the
rem report says then (tests/vm/errtest.c)
set "A=%~1"
if "%OSA%"=="x86" if "%A%"=="x64" goto :eof
call :say "### %A%: automatic error reports"
set "E=%T%\err-%A%"
mkdir "%E%" 2>nul
for %%f in (errtest.exe errcon.exe errnofn.exe errnodll.exe) do copy /y "%T%\bin\%A%\%%f" "%E%\" >nul
copy /y "%T%\bin\%A%\errtest.exe" "%E%\errsetup.exe" >nul
copy /y "%T%\bin\%A%\errnative.exe" "%E%\errwatchsetup.exe" >nul
rem "Open with VistaExt", as the tray program asks the service for it
for %%f in (errtest errcon errnofn errnodll errsetup) do (
    "%VX%\vxauto.exe" /pipe OPENWITH "%E%\%%f.exe" > "%T%\ow.txt" 2>&1
    find "open=0" "%T%\ow.txt" >nul
    call :expect "%A% the service sets %%f.exe up (Open with VistaExt)" 0 !errorlevel!
)
tasklist /fi "imagename eq vxtray.exe" 2>nul | find /i "vxtray.exe" >nul || start "" "%VX%\vxtray.exe"

call :errcase "%E%\errtest.exe" /av
call :expect "%A% crash: the program ends as it does without reports" -1073741819 !RC!
call :rhas "what happened, in words" "errtest.exe stopped unexpectedly: memory access violation"
call :rhas "where it stopped" "Place         errtest.exe+0x"
call :rhas "the processor" "It has no"
call :rhas "what ran" "errtest.exe  (run with VistaExt"
call :exists "%A% ... a crash dump" "!REP!\crash.dmp"
set "SZ=0"
for %%z in ("!REP!\crash.dmp") do set "SZ=%%~zz"
set "BIG=1"
if !SZ! GTR 8000 set "BIG=0"
call :expect "%A% ... the dump has something in it (!SZ! bytes)" 0 !BIG!
find "it wrote to 0x" "!REP!\stack.txt" >nul 2>&1
call :expect "%A% ... stack.txt: what it did" 0 !errorlevel!
find "   0  errtest.exe+0x" "!REP!\stack.txt" >nul 2>&1
call :expect "%A% ... stack.txt: the stack starts in the program" 0 !errorlevel!
rem (32-bit without frame pointers: kernel32's frame cannot be told, ntdll's can)
set "BOT=kernel32.*BaseThreadInitThunk"
if "%A%"=="x86" set "BOT=   [12]  ntdll.dll"
findstr /i /r /c:"!BOT!" "!REP!\stack.txt" >nul 2>&1
call :expect "%A% ... stack.txt: and reaches Windows' start of the program" 0 !errorlevel!
tasklist /fi "imagename eq vxwatch.exe" 2>nul | find /i "vxwatch.exe" >nul
call :expect "%A% ... the crash window is shown too" 0 !errorlevel!
2>nul >COM1 echo SHOT report-window-%A%
ping -n 4 127.0.0.1 >nul
taskkill /f /im vxwatch.exe >nul 2>&1
icacls "!REP!" > "%T%\acl.txt" 2>&1
type "%T%\acl.txt" >> "%LOG%"
find "BUILTIN\Users" "%T%\acl.txt" >nul
call :expect "%A% ... other users cannot read it" 1 !errorlevel!

call :errcase "%E%\errcon.exe" /so
call :expect "%A% stack overflow: the same end" -1073741571 !RC!
call :rhas "in words" "stack overflow"
call :exists "%A% ... a crash dump" "!REP!\crash.dmp"

call :errcase "%E%\errcon.exe" /trap
call :rhas "a deliberate stop is told from a processor that is too old" "put there to stop the program"

call :errcase "%E%\errcon.exe" /fastfail
call :rhas "fail fast, also where Windows calls it an access violation" "it stopped itself (security check"

call :errcase "%E%\errcon.exe" /cpp
call :rhas "a C++ exception: its class and text" "runtime_error@std@@: VistaExt test: the answer is missing"

call :errcase "%E%\errtest.exe" /electron
call :rhas "a crash in a DLL of VistaExt, in a program that ends itself then" "Place         kernelvx.dll+0x"
call :exists "%A% ... a crash dump all the same" "!REP!\crash.dmp"
call :exists "%A% ... and the stack" "!REP!\stack.txt"

call :errcase "%E%\errtest.exe" /early:7
call :rhas "a program that closes at once" "closed right after it started (code 7)"
call :rhas "the function it asked for in vain" "NoSuchFunctionVx in "
call :rhas "the DLL it asked for in vain" "nosuchvx.dll (file)"

call :errcase "%E%\errnofn.exe"
call :expect "%A% a function nobody has: refused" -1073741511 !RC!
call :rhas "named" "NoSuchFunctionVx"
call :rhas "in words" "errnofn.exe could not start"
call :errcase "%E%\errnodll.exe"
call :expect "%A% a DLL nobody has: refused" -1073741515 !RC!
call :rhas "named" "nosuchvx.dll"

call :errcase "%E%\errsetup.exe" /setup:1603
call :rhas "a setup that fails" "The setup errsetup.exe ended with an error (code 1603)"
call :rhas "the message box it showed" "This setup needs the update KB1234567."
call :rhas "what it started, and how that ended" "ended with 9, 0x00000009"
find "the reason is here" "!REP!\logs\vxerrsetup.log" >nul 2>&1
call :expect "%A% ... the log it wrote is in the report" 0 !errorlevel!
2>nul >COM1 echo SHOT report-tip-%A%
ping -n 4 127.0.0.1 >nul

call :errcase "%E%\errsetup.exe" /helper
call :rhas "a setup's helper that crashes" "vxerrhelper.exe stopped unexpectedly"
call :rhas "and the setup with it, in the same report" "Then errsetup.exe, which had started it, ended too, with code 5"
taskkill /f /im vxwatch.exe >nul 2>&1

"%VX%\vxauto.exe" /prepare "%E%\errwatchsetup.exe" >> "%LOG%" 2>&1
call :errcase "%E%\errwatchsetup.exe" /setup:4
call :rhas "a setup that is only watched" "watches it (a setup that runs by itself"
call :rhas "its message box" "KB1234567"
call :rhas "what it started" "ended with 9, 0x00000009"

copy /y "%T%\bin\%A%\errten.exe" "%E%\errtensetup.exe" >nul
"%VX%\vxauto.exe" /prepare "%E%\errtensetup.exe" >> "%LOG%" 2>&1
reg query "HKLM\SOFTWARE\VistaExt\Memory" 2>nul | findstr /i /r /c:"errtensetup.exe *REG_SZ *setup$" >nul
call :expect "%A% a setup made to say it needs Windows 10 is set up before it runs" 0 !errorlevel!

call :errcase "%E%\errwatchsetup.exe" /task:6
call :rhas "a task dialog's main words" "The main words"
call :rhas "and its smaller ones" "The smaller words say why."
call :errcase "%E%\errwatchsetup.exe" /old
findstr /i /c:"vxerrold.exe  (setup, watched only)" "%DIAG%\programs.log" >nul 2>&1
call :expect "%A% a helper with old dates is watched too" 0 !errorlevel!
call :errcase "%E%\errwatchsetup.exe" /delay
call :rhas "a watched setup that lacks a DLL is set up" "Start it again: VistaExt only watched it"
reg query "HKLM\SOFTWARE\VistaExt" /v ReportRun 2>nul | find /i "errwatchsetup.exe" >nul
call :expect "%A% ... the tip starts it again" 0 !errorlevel!
2>nul >COM1 echo SHOT again-tip-%A%
ping -n 4 127.0.0.1 >nul
call :errcase "%E%\errwatchsetup.exe" /setup:4
call :rhas "then it runs with VistaExt" "runs it (a setup)"

taskkill /f /im vxwatch.exe >nul 2>&1

call :errcase "%E%\errsetup.exe" /exit:0
call :expect "%A% a setup that ends well: no report" "" "!REP!"
call :errcase "%E%\errsetup.exe" /exit:3010
call :expect "%A% a setup that asks for a restart: no report" "" "!REP!"
find "errsetup.exe" "%DIAG%\programs.log" >nul 2>&1
call :expect "%A% ... but both are in programs.log" 0 !errorlevel!

"%VX%\vxauto.exe" /pipe REPORTS 0 | find "reports=0" >nul
call :expect "%A% the reports can be turned off" 0 !errorlevel!
call :errcase "%E%\errcon.exe" /av
call :expect "%A% ... then a crash makes none" "" "!REP!"
"%VX%\vxauto.exe" /pipe REPORTS 1 | find "reports=1" >nul
call :expect "%A% ... and on again" 0 !errorlevel!
call :errcase "%E%\errcon.exe" /av
call :rhas "reports again" "errcon.exe stopped unexpectedly"

rem too many of the same: three in an hour
for /l %%w in (1,1,3) do call :errcase "%E%\errcon.exe" /av
call :expect "%A% the same crash again and again: no more than three reports" "" "!REP!"
xcopy "%DIAG%\programs.log" "%R%\" /y /q >nul 2>&1
call :run 120 "%VX%\vxpatch.exe" /undo /q "%E%"
goto :eof

:errcase
rem errcase <program> [arguments]: runs it; REP is the new report's folder ("": none)
if exist "%DIAG%\errors" rd /s /q "%DIAG%\errors" >nul 2>&1
set "REP="
call :run 60 %*
set "ERC=!RC!"
ping -n 5 127.0.0.1 >nul
for /f "delims=" %%d in ('dir /b /ad "%DIAG%\errors" 2^>nul') do set "REP=%DIAG%\errors\%%d"
set "RC=!ERC!"
if not defined REP goto :eof
set /a ERN+=1
xcopy "!REP!" "%R%\errors\%A%-!ERN!" /e /i /q /y >nul 2>&1
goto :eof

:rhas
rem rhas <what> <text in report.txt>
findstr /l /c:%2 "!REP!\report.txt" >nul 2>&1
call :expect "%A% ... report: %~1" 0 !errorlevel!
goto :eof

:menus
rem what Explorer shows, as pictures (the menus' entries are counted elsewhere):
rem items on the desktop, chosen by their first letter
call :say "### pictures of the right-click menus (shots\menu-*.png)"
set "MD=%USERPROFILE%\Desktop"
mkdir "%MD%\V folder" 2>nul
copy /y "%B%\errtest.exe" "%MD%\W program.exe" >nul
copy /y "%B%\errtest.exe" "%MD%\X setup.msi" >nul
>"%T%\mklnk2.vbs" echo Set s = CreateObject("WScript.Shell").CreateShortcut(WScript.Arguments(0))
>>"%T%\mklnk2.vbs" echo s.TargetPath = WScript.Arguments(1)
>>"%T%\mklnk2.vbs" echo s.Save
cscript //nologo "%T%\mklnk2.vbs" "%MD%\Y shortcut.lnk" "%MD%\W program.exe" >nul
ping -n 4 127.0.0.1 >nul
2>nul >COM1 echo KEYS meta_l-d
ping -n 4 127.0.0.1 >nul
for %%k in (v w x y) do (
    2>nul >COM1 echo KEYS %%k
    ping -n 3 127.0.0.1 >nul
    2>nul >COM1 echo KEYS compose
    ping -n 4 127.0.0.1 >nul
    2>nul >COM1 echo SHOT menu-%%k
    ping -n 4 127.0.0.1 >nul
    2>nul >COM1 echo KEYS esc
    ping -n 2 127.0.0.1 >nul
)
rd /s /q "%MD%\V folder"
del "%MD%\W program.exe" "%MD%\X setup.msi" "%MD%\Y shortcut.lnk"
2>nul >COM1 echo KEYS meta_l-d
ping -n 3 127.0.0.1 >nul
goto :eof

rem ---------------------------------------------------------------------------
:bench
rem VistaExt's cost: the same measurements on plain Windows and with VistaExt
rem (numbers only: nothing here passes or fails)
set "W=%T%\bench"
mkdir "%W%\native" "%W%\mem" 2>nul
copy /y "%B%\vxbench-native.exe" "%W%\native\" >nul
for %%d in (native mem) do copy /y "%B%\benchdll.dll" "%W%\%%d\" >nul
copy /y "%B%\vxbench.exe" "%W%\mem\" >nul
call :say "### performance: plain Windows (no VistaExt)"
call :run 600 "%W%\native\vxbench-native.exe"
call :run 120 "%VX%\vxpatch.exe" /q "%W%\mem"
call :say "### performance: with VistaExt"
call :run 600 "%W%\mem\vxbench.exe"
call :say "### performance: with VistaExt, verifier.dll left as Windows sets it up (VX_KEEP_VERIFIER=1)"
set VX_KEEP_VERIFIER=1
call :run 600 "%W%\mem\vxbench.exe"
set VX_KEEP_VERIFIER=
call :run 120 "%VX%\vxpatch.exe" /undo /q "%W%\mem"
goto :eof

rem =========================================================================
:globaltests
call :say "### the Windows version programs are told (the tray icon's setting)"
set "GV=%T%\global"
mkdir "%GV%" 2>nul
copy /y "%B%\vxtest.exe" "%GV%\vxtest.exe" >nul
call :run 120 "%VX%\vxpatch.exe" /q "%GV%"
call :run 60 "%VX%\vxauto.exe" /pipe STATUS
call :expect "the service answers the tray icon (status)" 0 !RC!
call :run 60 "%VX%\vxauto.exe" /pipe SETVER WIN11
call :expect "the service takes a new global version, as the tray icon asks" 0 !RC!
call :run 60 "%GV%\vxtest.exe" /expectall:10.0.22631
call :expect "global Windows 11: GetVersionEx, RtlGetVersion, RtlGetNtVersionNumbers, VerifyVersionInfo, kernel32's file version, registry and WMI agree" 0 !RC!
call :run 60 "%VX%\vxauto.exe" /pipe SETVER VER:10.0.26100
call :run 60 "%GV%\vxtest.exe" /expectall:10.0.26100
call :expect "global custom version 10.0.26100: everything agrees" 0 !RC!
call :run 60 "%VX%\vxauto.exe" /pipe SETVER WIN81
call :run 60 "%GV%\vxtest.exe" /expectall:6.3.9600
call :expect "global Windows 8.1: everything agrees, the registry as Windows 8.1 has it" 0 !RC!
reg add "%LAYERS%" /v "%GV%\vxtest.exe" /d "WIN10" /f >nul
call :run 60 "%GV%\vxtest.exe" /expectall:10.0.19045
call :expect "a program's own setting (Windows 10) wins over the global one" 0 !RC!
reg add "%LAYERS%" /v "%GV%\vxtest.exe" /d "REAL" /f >nul
call :run 60 "%GV%\vxtest.exe" /expectall:!REALVER!
call :expect "a program set to this Windows' own version sees the real one, everywhere" 0 !RC!
reg delete "%LAYERS%" /v "%GV%\vxtest.exe" /f >nul
rem its header says from which Windows on it runs: 6.1, Windows 7 (Telegram)
call :run 60 "%VX%\vxauto.exe" /pipe SETVER WIN10
copy /y "%B%\vxtest7.exe" "%GV%\vxold.exe" >nul
copy /y "%B%\vxtest7.exe" "%GV%\vxold-setup.exe" >nul
call :run 120 "%VX%\vxpatch.exe" /auto /q "%GV%\vxold.exe"
call :run 60 "%GV%\vxold.exe" /expectall:6.1.7601
call :expect "a program made to run from Windows 7 on is told Windows 7, not Windows 10" 0 !RC!
call :run 120 "%VX%\vxpatch.exe" /auto /q "%GV%\vxold-setup.exe"
call :run 60 "%GV%\vxold-setup.exe" /expectall:10.0.19045
call :expect "... a setup with such a header is told the global version" 0 !RC!
reg delete "%LAYERS%" /v "%GV%\vxold.exe" /f >nul 2>&1
call :run 60 "%VX%\vxauto.exe" /pipe SETVER WIN99
call :expect "a version VistaExt does not know is refused" 1 !RC!
call :run 60 "%VX%\vxauto.exe" /pipe SETVER REAL
call :run 120 "%VX%\vxpatch.exe" /undo /q "%GV%"
goto :eof

:tentests
rem tentests <x64|x86>: programs whose header asks for Windows 10. Windows
rem starts vxrun in their place (Image File Execution Options, "Debugger"),
rem and their files stay exactly as they are.
set "A=%~1"
if "%A%"=="x64" if not "%OSA%"=="x64" goto :eof
call :say "### %A% programs whose header asks for Windows 10: they start, and their files stay as they are"
set "TD=%USERPROFILE%\Downloads\vx ten %A%"
set "TX=vxten%A%.exe"
mkdir "%TD%\other" 2>nul
copy /y "%T%\bin\%A%\vxtest10.exe" "%TD%\%TX%" >nul
rem (while the file is still being written, its entry may name vxrun.exe:
rem its header is not readable yet; vxrunc.exe once it is)
for /l %%w in (1,1,30) do (reg query "%IFEO%\%TX%" /v Debugger 2>nul | findstr /i /c:"VistaExt\vxrunc.exe" >nul || ping -n 2 127.0.0.1 >nul)
reg query "%IFEO%\%TX%" /v Debugger 2>nul | findstr /i /c:"VistaExt\vxrunc.exe" >nul
set "TRC=!errorlevel!"
call :expect "%A% ten: the service sets it up by itself" 0 !TRC!
if not "!TRC!"=="0" reg query "%IFEO%\%TX%" /v Debugger >> "%LOG%" 2>&1
call :run 90 "%TD%\%TX%"
call :expect "%A% ten: started by a program VistaExt is not in, it runs with VistaExt" 0 !RC!
call :run 90 "%TD%\%TX%" /expect:1.2.3
call :nonzero "%A% ten: its exit code arrives" !RC!
rem (a token as UAC gives one. Windows 7 noticed with it that the start lacked
rem the access to the file; Vista only did with a real sign-in of that kind)
call :run 90 "%B%\limited.exe" "%TD%\%TX%"
call :expect "%A% ten: the same without administrator rights" 0 !RC!
fc /b "%TD%\%TX%" "%T%\bin\%A%\vxtest10.exe" >nul
call :expect "%A% ten: its file is as it was" 0 !errorlevel!
call :absent "%A% ten: no copy of it is kept" "%TD%\%TX%.vxorig"
copy /y "%T%\bin\%A%\probe.exe" "%TD%\other\%TX%" >nul
call :run 60 "%TD%\other\%TX%"
call :expect "%A% ten: another program of the same name runs without VistaExt" 0 !RC!
call :run 120 "%VX%\vxpatch.exe" /undo /q "%TD%\%TX%"
reg query "%IFEO%\%TX%" >nul 2>&1
call :expect "%A% ten: /undo removes the entry" 1 !errorlevel!
rem another tool's entry is its own
copy /y "%T%\bin\%A%\vxtest10.exe" "%TEMP%\vxtendbg%A%.exe" >nul
reg add "%IFEO%\vxtendbg%A%.exe" /v Debugger /d "C:\nosuch\tool.exe" /f >nul
call :run 120 "%VX%\vxpatch.exe" /q "%TEMP%\vxtendbg%A%.exe"
reg query "%IFEO%\vxtendbg%A%.exe" /v Debugger 2>nul | find "C:\nosuch\tool.exe" >nul
call :expect "%A% ten: another tool's Debugger entry is left alone" 0 !errorlevel!
call :run 120 "%VX%\vxpatch.exe" /undo /q "%TEMP%\vxtendbg%A%.exe"
reg query "%IFEO%\vxtendbg%A%.exe" /v Debugger 2>nul | find "C:\nosuch\tool.exe" >nul
call :expect "%A% ten: ... by /undo, too" 0 !errorlevel!
reg delete "%IFEO%\vxtendbg%A%.exe" /f >nul 2>&1
del /f /q "%TEMP%\vxtendbg%A%.exe" >nul 2>&1
rd /s /q "%TD%" >nul 2>&1
goto :eof

:setuptests
call :say "### a setup saved to Downloads, double-clicked, and the helper it unpacks to Temp"
rem setups that run as they are are left alone by default; these tests turn
rem the tray icon's "setup programs are told it too" on, and off again at the end
call :run 60 "%VX%\vxauto.exe" /pipe SETUPS 1
set "DL=%USERPROFILE%\Downloads"
if not exist "%DL%" mkdir "%DL%"
call :run 60 "%VX%\vxauto.exe" /pipe SETVER WIN10
copy /y "%B%\spawntest.exe" "%DL%\vxsetuptest.exe" >nul
copy /y "%B%\vxbench-native.exe" "%DL%\vxplain.exe" >nul
copy /y "%B%\vxtest.exe" "%DL%\notepad.exe" >nul
copy /y "%B%\vercheck.exe" "%DL%\vxver-setup.exe" >nul
copy /y "%B%\vercheck.exe" "%DL%\vxver.exe" >nul
copy /y "%B%\vercheck.exe" "%DL%\vxdriver-setup.exe" >nul
copy /y "%SYS%\wusa.exe" "%DL%\ms-setup.exe" >nul
for /l %%w in (1,1,20) do (reg query "%IFEO%\vxsetuptest.exe" /v VistaExt >nul 2>&1 || ping -n 2 127.0.0.1 >nul)
ping -n 6 127.0.0.1 >nul
reg query "%IFEO%\vxsetuptest.exe" /v VistaExt >nul 2>&1
call :expect "the service registers a new setup in Downloads that cannot run without VistaExt" 0 !errorlevel!
call :run 90 "%DL%\vxsetuptest.exe" "%B%\vxtest.exe"
call :expect "it runs like on newer Windows, and the helper it unpacks to Temp and starts at once runs too (CreateProcess)" 0 !RC!
call :run 90 "%DL%\vxsetuptest.exe" "%B%\vxtest.exe" /shell
call :expect "... also when the helper is started through ShellExecute" 0 !RC!
start "" /wait "%DL%\vxsetuptest.exe" "%B%\vxtest.exe"
call :expect "... and when the setup is started with cmd's START, as a shortcut would" 0 !errorlevel!
call :run 90 "%DL%\vxsetuptest.exe" "%B%\vercheck.exe"
call :expect "a new helper of a setup, which runs as it is but wants Windows 10, is told it too" 0 !RC!
reg query "%IFEO%\vxplain.exe" >nul 2>&1
call :expect "a program that runs on this Windows as it is (not a setup) is left alone" 1 !errorlevel!
call :run 60 "%DL%\vxver-setup.exe"
call :expect "a setup that runs as it is but refuses this Windows (like Spotify's) is told the chosen version" 0 !RC!
call :run 60 "%DL%\vxver.exe"
call :expect "the same program not named or described as a setup is left alone: it refuses, as without VistaExt" 1 !RC!
reg query "%IFEO%\vxdriver-setup.exe" /v VistaExt >nul 2>&1
call :expect "a driver package sees the real Windows (not registered)" 1 !errorlevel!
reg query "%IFEO%\ms-setup.exe" /v VistaExt >nul 2>&1
call :expect "a setup signed by Microsoft sees the real Windows (not registered)" 1 !errorlevel!
set VX_NO_DIALOGS=1
call :run 60 "%DL%\vxver-setup.exe" /driver
set VX_NO_DIALOGS=
call :expect "a setup told another version may not install a driver that Windows loads while starting" 5 !RC!
sc query vxtestdrv >nul 2>&1
call :expect "... no such driver service exists" 1060 !errorlevel!
call :run 60 "%DL%\vxver-setup.exe"
call :expect "... and when run again it sees this Windows' real version (and refuses it)" 1 !RC!
reg delete "HKCU\Software\VistaExt\Layers" /v "%DL%\vxver-setup.exe" /f >nul 2>&1
call :run 60 "%VX%\vxauto.exe" /pipe SETUPS 0
copy /y "%B%\vercheck.exe" "%DL%\vxver2-setup.exe" >nul
for /l %%w in (1,1,20) do (reg query "%IFEO%\vxver2-setup.exe" /v VistaExt >nul 2>&1 || ping -n 2 127.0.0.1 >nul)
call :run 60 "%DL%\vxver2-setup.exe"
call :expect "with 'setup programs are told it too' off (the default), such a setup is only watched: it sees this Windows' real version (it refuses, as without VistaExt)" 1 !RC!
rem (NVIDIA's setup, opened with VistaExt, unpacks NVAPP2\setup.exe, which checks
rem the version itself: it was only watched and refused, a real Windows 7 PC)
call :run 90 "%DL%\vxsetuptest.exe" "%B%\vercheck.exe"
call :expect "... but a new helper of another name, unpacked by a setup that is told the version, is told it too" 0 !RC!
call :say "### a setup that runs by itself and unpacks a helper that does not (Discord's on Vista)"
copy /y "%B%\spawnnative.exe" "%DL%\vxnative-setup.exe" >nul
for /l %%w in (1,1,20) do (reg query "%IFEO%\vxnative-setup.exe" /v VistaExt >nul 2>&1 || ping -n 2 127.0.0.1 >nul)
ping -n 3 127.0.0.1 >nul
reg query "HKLM\SOFTWARE\VistaExt\Memory" /v "%DL%\vxnative-setup.exe" 2>nul | find "watch" >nul
call :expect "the service registers it only to watch what it starts" 0 !errorlevel!
rem (Omaha's online setups, Brave's: the server offers nothing for Windows 7, 0x80040809)
> "%T%\omaha.txt" echo Gact2.0Omaha
copy /y /b "%B%\spawnnative.exe" + "%T%\omaha.txt" "%DL%\vxomaha-setup.exe" >nul
for /l %%w in (1,1,20) do (reg query "%IFEO%\vxomaha-setup.exe" /v VistaExt >nul 2>&1 || ping -n 2 127.0.0.1 >nul)
ping -n 3 127.0.0.1 >nul
reg query "HKLM\SOFTWARE\VistaExt\Memory" /v "%DL%\vxomaha-setup.exe" 2>nul | findstr /r /c:"REG_SZ *setup$" >nul
call :expect "an online setup of Google's Omaha (it runs by itself) is told the version, not only watched" 0 !errorlevel!
del /f /q "%DL%\vxomaha-setup.exe" >nul 2>&1
rem (Firefox's and Thunderbird's installers: compressed, so nothing in them says that they refuse this Windows)
> "%T%\mozilla.txt" echo ;^^!@Install@^^!UTF-8^^!
>> "%T%\mozilla.txt" echo Title="Mozilla Firefox"
copy /y /b "%B%\spawnnative.exe" + "%T%\mozilla.txt" "%DL%\vxmoz-setup.exe" >nul
for /l %%w in (1,1,20) do (reg query "%IFEO%\vxmoz-setup.exe" /v VistaExt >nul 2>&1 || ping -n 2 127.0.0.1 >nul)
ping -n 3 127.0.0.1 >nul
rem (no exclamation mark in the pattern: cmd took the file name for a part of a variable, and find waited for the keyboard)
find "@Install@" "%T%\mozilla.txt" >nul <nul
call :expect "(the mark is in the file)" 0 !errorlevel!
reg query "HKLM\SOFTWARE\VistaExt\Memory" /v "%DL%\vxmoz-setup.exe" 2>nul | findstr /r /c:"REG_SZ *setup$" >nul
call :expect "Mozilla's installer is told the version, not only watched" 0 !errorlevel!
del /f /q "%DL%\vxmoz-setup.exe" >nul 2>&1
call :run 60 "%DL%\vxnative-setup.exe"
call :expect "... and it runs unchanged" 2 !RC!
call :run 90 "%DL%\vxnative-setup.exe" "%B%\vxtest.exe" /squirrel
call :expect "the helper it unpacks into AppData\Local and starts at once runs too" 0 !RC!
call :run 90 "%DL%\vxnative-setup.exe" "%B%\probe.exe" /squirrel
call :expect "... and a helper that runs by itself is left alone (it finds none of VistaExt's DLLs)" 0 !RC!
call :run 90 "%DL%\vxnative-setup.exe" "%B%\probe10.exe" /squirrel /shell
rem (probe exits with the number of VistaExt's DLLs it finds: it runs with VistaExt)
set "OK=0"
if !RC! GEQ 1 if !RC! LEQ 50 set "OK=1"
call :expect "... and a helper whose header asks for Windows 10 (Discord.exe), started with ShellExecuteEx, runs too, with VistaExt" 1 !OK!
call :run 90 "%DL%\vxnative-setup.exe" "%B%\probe10.exe" /explorer
call :expect "... and what it installs and has Explorer start at once is set up before that (Signal)" 0 !RC!
del /f /q "%DL%\vxnative-setup.exe" >nul 2>&1
rd /s /q "%LOCALAPPDATA%\VxSquirrelTemp" >nul 2>&1
if "%OSA%"=="x64" (
    rem Discord's setup and Squirrel's Update.exe are 32-bit: the same on 64-bit Windows (WOW64)
    copy /y "%T%\bin\x86\spawnnative.exe" "%DL%\vxnative32-setup.exe" >nul
    for /l %%w in (1,1,20) do (reg query "%IFEO%\vxnative32-setup.exe" /v VistaExt >nul 2>&1 || ping -n 2 127.0.0.1 >nul)
    ping -n 3 127.0.0.1 >nul
    call :run 90 "%DL%\vxnative32-setup.exe" "%T%\bin\x86\vxtest.exe" /squirrel
    call :expect "32-bit: the helper it unpacks and starts at once runs" 0 !RC!
    call :run 90 "%DL%\vxnative32-setup.exe" "%T%\bin\x64\probe10.exe" /explorer
    call :expect "32-bit: what it installs and has Explorer start at once is set up before that" 0 !RC!
    call :run 90 "%DL%\vxnative32-setup.exe" "%T%\bin\x64\probe10.exe" /squirrel /shell
    set "OK=0"
    if !RC! GEQ 1 if !RC! LEQ 50 set "OK=1"
    call :expect "32-bit: a 64-bit helper whose header asks for Windows 10, started with ShellExecuteEx, runs with VistaExt" 1 !OK!
    "%DL%\vxnative32-setup.exe" "%T%\bin\x86\probe.exe" /squirrel > "%T%\watch32.txt" 2>&1
    type "%T%\watch32.txt" >> "%LOG%"
    findstr /c:"NtCreateUserProcess hooked" "%T%\watch32.txt" >nul
    call :expect "32-bit: VistaExt's watch is in place in the watched setup (Vista's WOW64 stubs too)" 0 !errorlevel!
    del /f /q "%DL%\vxnative32-setup.exe" >nul 2>&1
    rd /s /q "%LOCALAPPDATA%\VxSquirrelTemp" >nul 2>&1
)
reg query "%IFEO%\notepad.exe" /v VistaExt >nul 2>&1
call :expect "a setup named like a Windows program (notepad.exe) is never registered by name" 1 !errorlevel!
find /i "Windows has a program of the same name" "%ProgramData%\VistaExt\VistaExt.log" >nul
call :expect "... and the log says why" 0 !errorlevel!
del /f /q "%DL%\vxsetuptest.exe" "%DL%\vxplain.exe" "%DL%\notepad.exe" "%DL%\vxver*.exe" "%DL%\vxdriver-setup.exe" "%DL%\ms-setup.exe" "%TEMP%\vxchild-*.exe" >nul 2>&1
call :say "    (removed; waiting for VistaExt to forget it)"
for /l %%w in (1,1,30) do (reg query "%IFEO%\vxsetuptest.exe" /v VistaExt >nul 2>&1 && ping -n 3 127.0.0.1 >nul)
reg query "%IFEO%\vxsetuptest.exe" /v VistaExt >nul 2>&1
call :expect "a deleted setup's registration is removed too" 1 !errorlevel!
copy /y "%ProgramData%\VistaExt\VistaExt.log" "%R%\VistaExt-setups.log" >nul 2>&1
call :run 60 "%VX%\vxauto.exe" /pipe SETVER REAL
goto :eof

:switchtests
call :say "### switching VistaExt off and on (the tray icon's switch)"
set "SW=%T%\switch"
mkdir "%SW%\mem" "%SW%\file" "%SW%\busy" 2>nul
copy /y "%B%\vxtest.exe" "%SW%\mem\vxtest.exe" >nul
copy /y "%B%\vxtest.exe" "%SW%\file\vxfile.exe" >nul
copy /y "%B%\vxtest.exe" "%SW%\busy\vxbusy2.exe" >nul
call :run 120 "%VX%\vxpatch.exe" /q "%SW%\mem"
rem (two whose files an earlier version changed, one of them running)
call :asearlier "%SW%\file\vxfile.exe"
call :asearlier "%SW%\busy\vxbusy2.exe"
start "" "%SW%\busy\vxbusy2.exe" /wait:300
ping -n 4 127.0.0.1 >nul
call :run 180 "%VX%\vxauto.exe" /pipe DISABLE
call :expect "the service switches VistaExt off" 0 !RC!
reg query "HKLM\SOFTWARE\VistaExt" /v Enabled 2>nul | find "0x0" >nul
call :expect "off: the setting says so" 0 !errorlevel!
call :absent "off: kernelvx.dll is out of System32" "%SYS%\kernelvx.dll"
call :absent "off: vxload.dll is out of System32" "%SYS%\vxload.dll"
call :exists "off: ... kept aside in System32\VistaExt.off" "%SYS%\VistaExt.off\kernelvx.dll"
if "%OSA%"=="x64" call :absent "off: 32-bit kernelvx.dll is out of SysWOW64" "%WOW%\kernelvx.dll"
reg query "%IFEO%\vxtest.exe" /v VerifierDlls >nul 2>&1
call :expect "off: the program's Image File Execution Options entry is gone" 1 !errorlevel!
fc /b "%SW%\file\vxfile.exe" "%B%\vxtest.exe" >nul
call :expect "off: a file that an earlier version changed is put back" 0 !errorlevel!
call :run 60 "%SW%\mem\vxtest.exe"
call :expect "off: a program that needs VistaExt is refused, exactly as on Windows without it" -1073741511 !RC!
call :run 60 "%B%\apitest.exe"
call :nonzero "off: the API-set program cannot start, as before installing" !RC!
reg query "HKLM\SOFTWARE\Classes\exefile\shell\VistaExt" >nul 2>&1
call :expect "off: Explorer's VistaExt entries are gone" 1 !errorlevel!
reg query "HKLM\SOFTWARE\Classes\lnkfile\shell\VistaExtRun" >nul 2>&1
call :expect "off: ... none on shortcuts" 1 !errorlevel!
reg query "HKLM\SOFTWARE\Classes\Msi.Package\shell\Open\command" /ve 2>nul | find /i "msifix" >nul
call :expect "off: double-clicking an .msi is Windows' own again" 1 !errorlevel!
if not "%CV%"=="6.2" if not "%CV%"=="6.3" (
    reg query "%MSISVC%" /v RequiredPrivileges | find "SeCreateSymbolicLinkPrivilege" >nul
    call :expect "off: Windows Installer's service has only its own privileges again" 1 !errorlevel!
)
tasklist /fi "imagename eq vxbusy2.exe" 2>nul | find /i "vxbusy2.exe" >nul
call :expect "off: a changed program that was running keeps running" 0 !errorlevel!
"%VX%\vxauto.exe" /pipe STATUS 2>nul | find "waiting=1" >nul
call :expect "off: ... and is put back once it is closed (waiting)" 0 !errorlevel!
taskkill /f /im vxbusy2.exe >nul 2>&1
for /l %%w in (1,1,30) do (fc /b "%SW%\busy\vxbusy2.exe" "%B%\vxtest.exe" >nul 2>&1 || ping -n 3 127.0.0.1 >nul)
fc /b "%SW%\busy\vxbusy2.exe" "%B%\vxtest.exe" >nul
call :expect "off: ... closed: its original is back" 0 !errorlevel!
copy /y "%ProgramData%\VistaExt\VistaExt.log" "%R%\VistaExt-switch.log" >nul 2>&1
call :run 180 "%VX%\vxauto.exe" /pipe ENABLE
call :expect "the service switches VistaExt on again" 0 !RC!
call :exists "on: kernelvx.dll is back" "%SYS%\kernelvx.dll"
call :exists "on: vxload.dll is back" "%SYS%\vxload.dll"
call :absent "on: nothing left aside" "%SYS%\VistaExt.off\kernelvx.dll"
reg query "%IFEO%\vxtest.exe" /v VerifierDlls >nul 2>&1
call :expect "on: the Image File Execution Options entry is back" 0 !errorlevel!
reg query "%MSISVC%" /v RequiredPrivileges | find "SeCreateSymbolicLinkPrivilege" >nul
call :expect "on: Windows Installer's service may make symbolic links, as on Windows 8" 0 !errorlevel!
call :run 60 "%SW%\mem\vxtest.exe"
call :expect "on: the program runs again" 0 !RC!
call :run 60 "%SW%\file\vxfile.exe"
call :expect "on: ... and the one that was put back meanwhile" 0 !RC!
call :run 60 "%SW%\busy\vxbusy2.exe"
call :expect "on: ... also the one that was running" 0 !RC!
fc /b "%SW%\file\vxfile.exe" "%B%\vxtest.exe" >nul
call :expect "on: ... its file unchanged" 0 !errorlevel!
reg query "HKLM\SOFTWARE\Classes\exefile\shell\VistaExt" >nul 2>&1
call :expect "on: Explorer's entries are back" 0 !errorlevel!
reg query "HKLM\SOFTWARE\Classes\exefile\shell\VistaExtRun\command" /ve 2>nul | find /i "vxtray.exe" >nul
call :expect "on: ... 'Open with VistaExt' too" 0 !errorlevel!
call :say "### a switch interrupted midway (power cut) is finished when the service starts"
reg add "HKLM\SOFTWARE\VistaExt" /v Enabled /t REG_DWORD /d 0 /f >nul
net stop VistaExtAuto >nul 2>&1
net start VistaExtAuto >nul 2>&1
ping -n 4 127.0.0.1 >nul
call :absent "set to off, then the service started: VistaExt's files are moved aside" "%SYS%\kernelvx.dll"
reg add "HKLM\SOFTWARE\VistaExt" /v Enabled /t REG_DWORD /d 1 /f >nul
net stop VistaExtAuto >nul 2>&1
net start VistaExtAuto >nul 2>&1
ping -n 4 127.0.0.1 >nul
call :exists "set to on, then the service started: they are back" "%SYS%\kernelvx.dll"
call :run 60 "%SW%\mem\vxtest.exe"
call :expect "... and programs run again" 0 !RC!
call :run 120 "%VX%\vxpatch.exe" /undo /q "%SW%\mem"
call :run 120 "%VX%\vxpatch.exe" /undo /q "%SW%\file"
call :run 120 "%VX%\vxpatch.exe" /undo /q "%SW%\busy"
goto :eof

rem ---- Safe Mode: Windows starts in it with VistaExt on; VistaExt does
rem ---- nothing there, and its Start menu switch turns it off. Then Windows
rem ---- starts normally, VistaExt stays off, and is turned on again.
:safe_prepare
call :say "### Safe Mode (Windows restarts twice)"
set "SF=%T%\safe"
mkdir "%SF%" 2>nul
copy /y "%B%\vxtest.exe" "%SF%\vxtest.exe" >nul
call :run 120 "%VX%\vxpatch.exe" /q "%SF%"
call :run 60 "%SF%\vxtest.exe"
call :expect "before: the program runs with VistaExt" 0 !RC!
> "%SAFESTATE%" echo !PASS! !FAIL!
reg add "HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\RunOnce" /v "*vxsafe" /d "cmd /c \"%SELF%\" %CDR% safemode" /f >nul
bcdedit /set {current} safeboot minimal >nul
call :say "    restarting into Safe Mode"
shutdown /r /t 3 /f
exit

:safe_in
call :say "--- in Safe Mode ---"
set "SF=%T%\safe"
call :say "SAFEBOOT_OPTION=%SAFEBOOT_OPTION%"
if /i "%SAFEBOOT_OPTION%"=="MINIMAL" (call :pass "Windows started in Safe Mode, with VistaExt installed and on") else (call :fail "Windows started in Safe Mode")
call :run 60 "%SF%\vxtest.exe"
call :expect "Safe Mode: VistaExt does nothing (the program is refused as without it)" -1073741511 !RC!
sc query VistaExtAuto 2>nul | find "RUNNING" >nul
call :expect "Safe Mode: VistaExt's service does not run" 1 !errorlevel!
call :run 180 "%VX%\vxauto.exe" /disable
call :expect "Safe Mode: turning VistaExt off (the VistaExt window's switch) works without the service" 0 !RC!
call :absent "Safe Mode: VistaExt's files are out of System32" "%SYS%\kernelvx.dll"
reg query "HKLM\SOFTWARE\VistaExt" /v Enabled 2>nul | find "0x0" >nul
call :expect "Safe Mode: switched off for the next normal start too" 0 !errorlevel!
bcdedit /deletevalue {current} safeboot >nul
> "%SAFESTATE%" echo !PASS! !FAIL!
> "%SAFEAFTER%" echo after
call :say "    restarting normally"
shutdown /r /t 3 /f
exit

:safe_after
call :say "--- normal start after Safe Mode ---"
set "SF=%T%\safe"
set "SM=%ALLUSERSPROFILE%\Microsoft\Windows\Start Menu\Programs"
del /f /q "%SAFESTATE%" "%SAFEAFTER%" >nul 2>&1
for /l %%w in (1,1,30) do (sc query VistaExtAuto 2>nul | find "RUNNING" >nul || ping -n 3 127.0.0.1 >nul)
sc query VistaExtAuto 2>nul | find "RUNNING" >nul
call :expect "Windows starts normally again; VistaExt's service runs" 0 !errorlevel!
call :absent "VistaExt stays off" "%SYS%\kernelvx.dll"
call :run 60 "%SF%\vxtest.exe"
call :expect "still off: the program is refused as without VistaExt" -1073741511 !RC!
call :run 180 "%VX%\vxauto.exe" /pipe ENABLE
call :expect "turned on again from the tray icon's switch" 0 !RC!
call :run 60 "%SF%\vxtest.exe"
call :expect "... and the program runs again" 0 !RC!
call :run 120 "%VX%\vxpatch.exe" /undo /q "%SF%"
set "REPL=%SYS%\api-ms-win-core-winrt-string-l1-1-1.dll"
set "OWNSYS="
if exist "%SYS%\api-ms-win-core-synch-l1-2-0.dll" findstr /m /l /c:"VistaExt-owned-file" "%SYS%\api-ms-win-core-synch-l1-2-0.dll" >nul 2>&1 || set "OWNSYS=1"
goto :safe_done

rem ---- uninstalling with VistaExtSetup.exe while a program VistaExt runs is open
:uninst
call :say "### uninstall (VistaExtSetup.exe) while a program VistaExt runs is open"
set "UN=%T%\uninst"
mkdir "%UN%" 2>nul
copy /y "%B%\vxtest.exe" "%UN%\vxbusy3.exe" >nul
call :run 120 "%VX%\vxpatch.exe" /q "%UN%"
start "" "%UN%\vxbusy3.exe" /wait:600
ping -n 5 127.0.0.1 >nul
tasklist /fi "imagename eq vxbusy3.exe" 2>nul | find /i "vxbusy3.exe" >nul
call :expect "a program VistaExt runs is open" 0 !errorlevel!
copy /y "%T%\VistaExtSetup.exe" "%VX%\VistaExtSetup.exe" >nul
start "" /wait "%VX%\VistaExtSetup.exe" /uninstall /quiet
call :wait_uninstaller
copy /y "%ProgramData%\VistaExt\setup.log" "%R%\uninst-setup.log" >nul 2>&1
reg query "HKLM\SYSTEM\CurrentControlSet\Control\Session Manager" /v PendingFileRenameOperations > "%R%\uninst-pending.txt" 2>&1
rem (switched off first: the file is in VistaExt.off by then)
findstr /i /r /c:"System32\\kernelvx\.dll" /c:"System32\\VistaExt\.off\\kernelvx\.dll" "%R%\uninst-pending.txt" >nul
call :expect "a VistaExt file the open program uses is deleted when Windows restarts" 0 !errorlevel!
rem installed again before the restart: Windows must no longer delete these files
start "" /wait "%T%\VistaExtSetup.exe" /quiet
call :expect "it installs again before the restart" 0 !errorlevel!
sc query VistaExtAuto 2>nul | find "RUNNING" >nul
call :expect "... with its service" 0 !errorlevel!
reg query "HKLM\SYSTEM\CurrentControlSet\Control\Session Manager" /v PendingFileRenameOperations > "%R%\uninst-again.txt" 2>&1
rem (the old copies in VistaExt.off, which the open program uses, may go)
findstr /i /r /c:"System32\\kernelvx\.dll" /c:"Program Files\\VistaExt\\vx" "%R%\uninst-again.txt" >nul
call :expect "... and the restart would not delete the new files" 1 !errorlevel!
set "OSB=win7"
if "%CV%"=="6.0" set "OSB=vista"
if "%CV%"=="6.2" set "OSB=win8"
if "%CV%"=="6.3" set "OSB=win8"
rem (each order follows a "\0"; a move's new name a "\0" and an exclamation mark)
rem switched off now, the new files go to VistaExt.off: then nothing there may be deleted
call :run 120 "%VX%\vxauto.exe" /disable
call :expect "... switched off before the restart (3: a restart finishes it, files are in use)" 3 !RC!
reg query "HKLM\SYSTEM\CurrentControlSet\Control\Session Manager" /v PendingFileRenameOperations > "%R%\uninst-off.txt" 2>&1
findstr /i /r /c:"0\\??\\%SystemDrive%\\Windows\\System32\\VistaExt\.off\\kernelvx\.dll" "%R%\uninst-off.txt" >nul
call :expect "... the restart would not delete them in VistaExt.off either" 1 !errorlevel!
dir "%SYS%\*vx.dll" "%SYS%\VistaExt.off" > "%R%\uninst-off-files.txt" 2>&1
call :run 120 "%VX%\vxauto.exe" /enable
call :expect "... and switched on again (3: a restart finishes it, files are in use)" 3 !RC!
call :exists "... its files are in place" "%SYS%\kernelvx.dll"
fc /b "%SYS%\kernelvx.dll" "%T%\VistaExt\!OSB!\%OSA%\kernelvx.dll" >nul 2>&1
call :say "    (kernelvx.dll is this version's: !errorlevel!, 0 is yes)"
copy /y "%T%\VistaExtSetup.exe" "%VX%\VistaExtSetup.exe" >nul
start "" /wait "%VX%\VistaExtSetup.exe" /uninstall /quiet
call :wait_uninstaller
rem (its file stays for another run of uninstall.cmd until the restart)
sc query VistaExtAuto >nul 2>&1
call :expect "the service is gone" 1060 !errorlevel!
reg query "HKLM\SOFTWARE\VistaExt" >nul 2>&1
call :expect "settings are gone" 1 !errorlevel!
> "%SAFESTATE%" echo !PASS! !FAIL!
> "%SystemDrive%\vxt-uninst.after" echo after
call :say "    restarting"
shutdown /r /t 3 /f
exit

:uninst_after
call :say "--- after the restart ---"
del /f /q "%SAFESTATE%" "%SystemDrive%\vxt-uninst.after" >nul 2>&1
call :absent "kernelvx.dll is gone from System32" "%SYS%\kernelvx.dll"
call :absent "vxload.dll is gone" "%SYS%\vxload.dll"
if "%OSA%"=="x64" call :absent "32-bit kernelvx.dll is gone from SysWOW64" "%WOW%\kernelvx.dll"
dir /b "%SYS%\api-ms-win-core-winrt-string-l1-1-1.dll" "%SYS%\vxapi.dll" "%SYS%\vxs-*" > "%T%\left.txt" 2>nul
for /f %%c in ('find /c /v "" ^< "%T%\left.txt"') do call :say "    VistaExt API-set files left: %%c"
call :absent "VistaExt's folder in Program Files is gone" "%VX%"
call :absent "the log folder is gone" "%ProgramData%\VistaExt"
call :absent "no VistaExt.off folder is left" "%SYS%\VistaExt.off"
if "%OSA%"=="x64" call :absent "no VistaExt.off folder is left in SysWOW64" "%WOW%\VistaExt.off"
call :absent "no old copy an update set aside is left" "%SYS%\*.vxold*"
goto :finish

rem ---- a program that runs on this Windows by itself is never changed
:nativetests
call :say "### a program VistaExt runs without sandbox asks for Windows 10's process protections for its child"
set "MT=%T%\vxmitig"
mkdir "%MT%" 2>nul
copy /y "%B%\mitigtest.exe" "%MT%\vxmitig.exe" >nul
call :run 120 "%VX%\vxpatch.exe" /q /winver:WIN10 "%MT%\vxmitig.exe"
call :run 60 "%MT%\vxmitig.exe" /w10 --no-sandbox
call :expect "the child starts (the protections this Windows knows are kept, the others left out)" 0 !RC!
call :run 120 "%VX%\vxpatch.exe" /undo /q "%MT%\vxmitig.exe"
rd /s /q "%MT%" >nul 2>&1
call :say "### a program VistaExt runs: Windows' own DLLs in it find the API sets the told Windows has; its children not"
set "VP=%T%\vxpathtest"
mkdir "%VP%" 2>nul
copy /y "%B%\probe.exe" "%VP%\vxpprobe.exe" >nul
copy /y "%B%\probe.exe" "%VP%\vxpchild.exe" >nul
call :run 120 "%VX%\vxpatch.exe" /q /winver:WIN10 "%VP%\vxpprobe.exe"
rem (Windows 10's processthreads-l1-1-3, which neither 7 nor 8 has; checked
rem in their apisetschema.dll)
call :run 60 "%VP%\vxpprobe.exe" /child api-ms-win-core-processthreads-l1-1-3.dll
rem Windows 7, 8 and 8.1: VistaExt adds its API sets to the program's own API-set
rem map (Vista has none, and its own DLLs use no API sets)
if "%CV%"=="6.0" (call :expect "Vista: neither (Vista has no API-set map)" 1 !RC!) else call :expect "the program loads an API set Windows lacks through Windows' loader; a program it starts does not" 11 !RC!
call :run 120 "%VX%\vxpatch.exe" /undo /q "%VP%\vxpprobe.exe"
rd /s /q "%VP%" >nul 2>&1
call :say "### a small starter that loads its big main DLL by name (firefox.exe and xul.dll)"
set "NM=%SystemDrive%\VxNamedTest"
mkdir "%NM%\1.0" 2>nul
rem the starter: a program that runs by itself, with the DLL's name in it
> "%NM%\name.txt" echo vxbigcore.dll
copy /y /b "%B%\probe.exe" + "%NM%\name.txt" "%NM%\vxstarter.exe" >nul
rem its main code, larger than it, in a version folder, needing functions this Windows lacks
copy /y /b "%B%\memdll.dll" + "%B%\probe.exe" + "%B%\probe.exe" + "%B%\probe.exe" "%NM%\1.0\vxbigcore.dll" >nul
call :run 60 "%VX%\vxpatch.exe" /native "%NM%\vxstarter.exe"
call :expect "the starter cannot run by itself: its main DLL cannot load" 1 !RC!
rem the same DLL smaller than the starter: an optional part (Chromium's dxcompiler.dll), not counted
copy /y /b "%B%\probe.exe" + "%B%\probe.exe" + "%B%\probe.exe" + "%B%\probe.exe" + "%B%\probe.exe" + "%NM%\name.txt" "%NM%\vxstarter.exe" >nul
copy /y /b "%B%\memdll.dll" "%NM%\1.0\vxbigcore.dll" >nul
call :run 60 "%VX%\vxpatch.exe" /native "%NM%\vxstarter.exe"
call :expect "... a smaller optional DLL it names does not make it need VistaExt" 0 !RC!
rd /s /q "%NM%" >nul 2>&1
rem (CEF and Chromium programs import WINSPOOL.DRV: it was looked for as
rem "WINSPOOL.DRV.dll", and every one of them counted as needing VistaExt)
call :run 60 "%VX%\vxpatch.exe" /native "%B%\drvimp.exe"
call :expect "a program that imports from winspool.drv runs by itself" 0 !RC!
call :say "### the service leaves a program that runs by itself alone, whatever else is in its folder"
set "NP=%ProgramFiles%\VxNativeTest"
set "NN=%ProgramFiles%\VxNeedsTest"
mkdir "%NP%" "%NN%" 2>nul
rem a program that runs as it is, next to a DLL it does not load at start
rem that needs functions this Windows lacks (an optional part)
copy /y "%B%\probe.exe" "%NP%\vxnative.exe" >nul
copy /y "%B%\memdll.dll" "%NP%\optional.dll" >nul
rem a program that loads such a DLL at start: it cannot run by itself
copy /y "%B%\memhost.exe" "%NN%\vxneeds.exe" >nul
copy /y "%B%\memdll.dll" "%NN%\memdll.dll" >nul
copy /y "%B%\memdll.dll" "%NN%\memdll2.dll" >nul
rem (memdll imports WaitOnAddress from kernel32: even Windows 8 has it only in
rem kernelbase, so on every Windows it cannot start by itself)
rem (the early look, 3 s after the last change: an installer's last page starts the
rem program at once. The full look comes after 20 s.)
set "EARLY=1"
for /l %%w in (1,1,14) do if !EARLY!==1 (
    reg query "HKLM\SOFTWARE\VistaExt\Memory" /v "%NN%\vxneeds.exe" >nul 2>&1 && (set "EARLY=0") || ping -n 2 127.0.0.1 >nul
)
call :expect "a new program that certainly needs VistaExt is set up within 14 s" 0 !EARLY!
for /l %%w in (1,1,40) do (find /i "VxNeedsTest" "%DIAG%\decisions.log" >nul 2>&1 || ping -n 3 127.0.0.1 >nul)
for /l %%w in (1,1,20) do (find /i "VxNativeTest" "%DIAG%\decisions.log" >nul 2>&1 || ping -n 3 127.0.0.1 >nul)
ping -n 6 127.0.0.1 >nul
reg query "HKLM\SOFTWARE\VistaExt\Memory" /v "%NN%\vxneeds.exe" >nul 2>&1
call :expect "a program whose DLL needs VistaExt at start is set up" 0 !errorlevel!
call :run 60 "%NN%\vxneeds.exe"
call :expect "... and runs" 0 !RC!
reg query "HKLM\SOFTWARE\VistaExt\Memory" /v "%NP%\vxnative.exe" >nul 2>&1
call :expect "a program that runs by itself is not set up, although a DLL next to it needs VistaExt" 1 !errorlevel!
reg query "%IFEO%\vxnative.exe" >nul 2>&1
call :expect "... no Image File Execution Options entry for it" 1 !errorlevel!
reg query "%LAYERS%" /v "%NP%\\" >nul 2>&1
call :expect "... and no settings saved for its folder" 1 !errorlevel!
call :run 60 "%NP%\vxnative.exe"
call :expect "... it runs exactly as without VistaExt (none of VistaExt's DLLs)" 0 !RC!
find /i "VxNativeTest: its programs run on this Windows by themselves" "%DIAG%\decisions.log" >nul 2>&1
call :expect "... and the diagnostics folder's decisions.log says why" 0 !errorlevel!
find /i "vxneeds.exe: cannot start on this Windows by itself" "%DIAG%\decisions.log" >nul 2>&1
call :expect "decisions.log says why the other one was set up" 0 !errorlevel!
call :say "### looking again: a program an earlier version set up that runs by itself is put back"
copy /y "%B%\probe.exe" "%T%\vxreview.exe" >nul
reg add "HKLM\SOFTWARE\VistaExt\Memory" /v "%T%\vxreview.exe" /d "" /f >nul
rem (a setup that refused this Windows until it was told a newer one)
copy /y "%B%\probe.exe" "%T%\vxrefused.exe" >nul
reg add "HKLM\SOFTWARE\VistaExt\Memory" /v "%T%\vxrefused.exe" /d "setup" /f >nul
mkdir "%T%\vxuserdir" 2>nul
copy /y "%B%\probe.exe" "%T%\vxuserdir\vxuser.exe" >nul
rem (a version setting makes vxpatch register it although nothing is missing)
call :run 120 "%VX%\vxpatch.exe" /q /winver:WIN10 "%T%\vxuserdir\vxuser.exe"
call :run 300 "%VX%\vxauto.exe" /review
call :expect "vxauto /review succeeds" 0 !RC!
reg query "HKLM\SOFTWARE\VistaExt\Memory" /v "%T%\vxreview.exe" >nul 2>&1
call :expect "an automatic registration of a program that runs by itself is taken back" 1 !errorlevel!
reg query "HKLM\SOFTWARE\VistaExt\Memory" /v "%T%\vxuserdir\vxuser.exe" 2>nul | find "user" >nul
call :expect "one the user chose (vxpatch, right-click) stays" 0 !errorlevel!
reg query "HKLM\SOFTWARE\VistaExt\Memory" /v "%T%\vxrefused.exe" 2>nul | find "setup" >nul
call :expect "a setup that is told a newer Windows stays one" 0 !errorlevel!
call :run 120 "%VX%\vxpatch.exe" /undo /q "%T%\vxrefused.exe"
del /f /q "%T%\vxrefused.exe" >nul 2>&1
call :run 120 "%VX%\vxpatch.exe" /undo /q "%T%\vxuserdir\vxuser.exe"
reg query "HKLM\SOFTWARE\VistaExt\Memory" /v "%NN%\vxneeds.exe" >nul 2>&1
call :expect "one that cannot run by itself stays" 0 !errorlevel!
rd /s /q "%NP%" >nul 2>&1
rd /s /q "%NN%" >nul 2>&1
del /f /q "%T%\vxreview.exe" >nul 2>&1
rd /s /q "%T%\vxuserdir" >nul 2>&1
goto :eof

rem ---- the diagnostics folder: errors are written there as they happen
:diagtests
call :say "### diagnostics folder (%DIAG%)"
call :exists "it exists, with its README" "%DIAG%\README.txt"
for /f "delims=" %%a in ('"%VX%\vxauto.exe" /diagdir 2^>nul') do set "DD=%%a"
if /i "!DD!"=="%DIAG%" (call :pass "vxauto /diagdir names it") else (call :fail "vxauto /diagdir names it [!DD!]")
rem only administrators may write there (a folder every user could write to
rem would let one plant a link the service writes through)
icacls "%DIAG%" > "%R%\diag-acl.txt" 2>&1
find /i "BUILTIN\Users:(OI)(CI)(RX)" "%R%\diag-acl.txt" >nul
call :expect "every user may read it" 0 !errorlevel!
findstr /i /c:"Users:(OI)(CI)(M)" /c:"Users:(OI)(CI)(F)" /c:"Users:(OI)(CI)(W)" /c:"Users:(M)" /c:"Users:(F)" /c:"Users:(W)" /c:"Users:(CI)(AD)" /c:"Users:(CI)(WD)" "%R%\diag-acl.txt" >nul
call :expect "... and no user may change it (nothing inherited from ProgramData)" 1 !errorlevel!
rem a crash of a program VistaExt does not run: Windows reports it to its
rem event log (no "stopped working" window in this test VM), the service
rem writes it to events.log
reg add "HKLM\SOFTWARE\Microsoft\Windows\Windows Error Reporting" /v DontShowUI /t REG_DWORD /d 1 /f >nul
copy /y "%B%\probe.exe" "%T%\vxcrashme.exe" >nul
start "" /wait "%T%\vxcrashme.exe" /crash
for /l %%w in (1,1,30) do (find /i "vxcrashme.exe" "%DIAG%\events.log" >nul 2>&1 || ping -n 2 127.0.0.1 >nul)
find /i "vxcrashme.exe" "%DIAG%\events.log" >nul 2>&1
call :expect "a crash of any program is written to events.log" 0 !errorlevel!
find /i "not a program VistaExt runs" "%DIAG%\events.log" >nul 2>&1
call :expect "... saying that VistaExt does not run it" 0 !errorlevel!
call :exists "crashes of programs VistaExt runs are in the user's crash-details.log" "%LOCALAPPDATA%\VistaExt\crash-details.log"
call :say "### Save diagnostics (vx-diagnostics.cmd)"
cmd /c ""%VX%\vx-diagnostics.cmd" /quiet" > "%R%\diag-run.txt" 2>&1
call :expect "it runs" 0 !errorlevel!
set "REP="
for /d %%d in ("%DIAG%\report-*") do set "REP=%%~d"
if defined REP (call :pass "a report folder is made (!REP!)") else (call :fail "a report folder is made")
if defined REP (
    for %%f in (system.txt vistaext.txt programs.txt files.txt processes.txt events-application.txt events-system.txt) do call :exists "report: %%f" "!REP!\%%f"
    set "CDL="
    for %%f in ("!REP!\logs\crash-details-*.log") do set "CDL=%%~f"
    if defined CDL (call :pass "report: each user's crash details are copied") else (call :fail "report: each user's crash details are copied")
    find /i "without VistaExt:" "!REP!\programs.txt" >nul 2>&1
    call :expect "report: programs.txt says for each program whether it would start without VistaExt" 0 !errorlevel!
    xcopy "%DIAG%" "%R%\diagnostics\" /e /i /q /y >nul 2>&1
)
del /f /q "%T%\vxcrashme.exe" >nul 2>&1
goto :eof

:shellx
rem ---- (VX_VM_ONLY=shellx) what makes ShellExecuteEx of a setup's helper fail
call :say "### experiment: ShellExecuteEx of a helper from a setup VistaExt runs"
set "DL=%USERPROFILE%\Downloads"
if not exist "%DL%" mkdir "%DL%"
call :run 60 "%VX%\vxauto.exe" /pipe SETUPS 1
call :run 60 "%VX%\vxauto.exe" /pipe SETVER WIN10
copy /y "%B%\spawntest.exe" "%DL%\vxsetuptest.exe" >nul
for /l %%w in (1,1,20) do (reg query "%IFEO%\vxsetuptest.exe" /v VistaExt >nul 2>&1 || ping -n 2 127.0.0.1 >nul)
ping -n 6 127.0.0.1 >nul
call :say "--- A: helper needs VistaExt, CreateProcess"
call :run 90 "%DL%\vxsetuptest.exe" "%B%\vxtest.exe"
call :say "--- B: helper needs VistaExt, ShellExecute"
call :run 90 "%DL%\vxsetuptest.exe" "%B%\vxtest.exe" /shell
call :say "--- C: helper runs by itself (probe), ShellExecute"
call :run 90 "%DL%\vxsetuptest.exe" "%B%\probe.exe" /shell
call :say "--- D: B again, setup told this Windows' own version"
call :run 60 "%VX%\vxauto.exe" /pipe SETVER REAL
call :run 90 "%DL%\vxsetuptest.exe" "%B%\vxtest.exe" /shell
call :say "--- E: B with the service stopped (no registration of the helper)"
call :run 60 "%VX%\vxauto.exe" /pipe SETVER WIN10
net stop VistaExtAuto >nul 2>&1
call :run 90 "%DL%\vxsetuptest.exe" "%B%\probe.exe" /shell
net start VistaExtAuto >nul 2>&1
call :say "--- F: plain cmd START of a registered helper copy"
copy /y "%B%\vxtest.exe" "%TEMP%\vxchild-manual.exe" >nul
call :run 120 "%VX%\vxpatch.exe" /q "%TEMP%\vxchild-manual.exe"
start "" /wait "%TEMP%\vxchild-manual.exe"
call :say "    START exit !errorlevel!"
call :say "--- H: B under the debugger with the loader's messages (GlobalFlag 0x102)"
set "SIF=%IFEO%\vxsetuptest.exe"
reg query "%SIF%" > "%R%\shellx-sif.txt" 2>&1
reg add "%SIF%" /v GlobalFlag /t REG_DWORD /d 0x102 /f >nul 2>&1
"%NF%" 120 "%B%\vxdbg.exe" 60 "%DL%\vxsetuptest.exe" "%B%\probe.exe" /shell > "%R%\shellx-dbg.txt" 2>&1
reg add "%SIF%" /v GlobalFlag /t REG_DWORD /d 0x100 /f >nul 2>&1
call :say "--- G: the setup not registered (unchanged spawntest), probe helper, ShellExecute"
call :run 120 "%VX%\vxpatch.exe" /undo /q "%DL%\vxsetuptest.exe"
reg add "HKLM\SOFTWARE\VistaExt\Layers" /v "%DL%\vxsetuptest.exe" /d OFF /f >nul
copy /y "%B%\vxtest.exe" "%DL%\vxplainhost.exe" >nul
copy /y "%ProgramData%\VistaExt\VistaExt.log" "%R%\shellx-VistaExt.log" >nul 2>&1
reg query "%IFEO%" /s > "%R%\shellx-ifeo.txt" 2>&1
goto :finish

rem ---- the Start menu: one folder "VistaExt" with exactly two entries
:startmenu
call :exists "Start menu: VistaExt (the window with the on/off switch)" "%SM%\VistaExt\VistaExt.lnk"
call :exists "Start menu: Uninstall VistaExt" "%SM%\VistaExt\Uninstall VistaExt.lnk"
set "NLNK=0"
for %%f in ("%SM%\VistaExt\*") do set /a NLNK+=1
call :expect "Start menu: nothing else in the VistaExt folder" 2 !NLNK!
call :absent "Start menu: no shortcut of an earlier version (VistaExt Center)" "%SM%\VistaExt Center.lnk"
call :absent "Start menu: ... (tray icon)" "%SM%\VistaExt tray icon.lnk"
call :absent "Start menu: ... (Turn off)" "%SM%\Turn off VistaExt (also in Safe Mode).lnk"
goto :eof

rem ---- updating (VX_VM_ONLY=upgrade): an earlier release installed, programs
rem ---- made compatible with it and one of them running, then this release
rem ---- over it (also once while switched off), then the new uninstaller
:upgrade
set "SM=%ALLUSERSPROFILE%\Microsoft\Windows\Start Menu\Programs"
set "ARPK=HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\VistaExt"
set "OSB=win7"
if "%CV%"=="6.0" set "OSB=vista"
if "%CV%"=="6.2" set "OSB=win8"
if "%CV%"=="6.3" set "OSB=win8"
set "NEWK=%T%\VistaExt\!OSB!\%OSA%\kernelvx.dll"
set "UP=%T%\upgrade"
mkdir "%UP%\file" "%UP%\mem" "%UP%\busy" "%UP%\ten" 2>nul
call :say "### update: the earlier release installed and used"
start "" /wait "%T%\VistaExtSetup-old.exe" /quiet
call :expect "the earlier release installs" 0 !errorlevel!
set "OLDV=?"
for /f "tokens=2*" %%a in ('reg query "%ARPK%" /v DisplayVersion 2^>nul ^| find "REG_"') do set "OLDV=%%b"
call :say "    installed: VistaExt !OLDV!"
copy /y "%B%\vxtest14.exe" "%UP%\file\vxup.exe" >nul
copy /y "%B%\vxtest14.exe" "%UP%\mem\vxupmem.exe" >nul
copy /y "%B%\vxtest14.exe" "%UP%\busy\vxupbusy.exe" >nul
call :run 120 "%VX%\vxpatch.exe" /file /q "%UP%\file\vxup.exe"
call :run 120 "%VX%\vxpatch.exe" /memory /q "%UP%\mem"
copy /y "%B%\vxtest10.exe" "%UP%\ten\vxupten.exe" >nul
call :run 120 "%VX%\vxpatch.exe" /memory /q "%UP%\ten"
call :run 120 "%VX%\vxpatch.exe" /file /q "%UP%\busy\vxupbusy.exe"
call :run 60 "%UP%\file\vxup.exe"
rem (the test program's own checks are this release's: against the earlier
rem release's DLLs some fail, so here only that it starts and runs counts -
rem its exit code is then the number of failed checks, not a loader error)
call :ran "earlier release: a patched program starts and runs" !RC!
call :run 60 "%UP%\mem\vxupmem.exe"
call :ran "earlier release: an in-memory program starts and runs" !RC!
call :run 60 "%VX%\vxauto.exe" /setver WIN81
rem what earlier versions did: a program that runs by itself set up automatically
copy /y "%B%\probe.exe" "%UP%\vxupnative.exe" >nul
reg add "HKLM\SOFTWARE\VistaExt\Memory" /v "%UP%\vxupnative.exe" /d "" /f >nul
start "" "%UP%\busy\vxupbusy.exe" /wait:900
ping -n 5 127.0.0.1 >nul

call :say "### update: the new setup sees the installed version (picture: setup-existing.png)"
rem this release's version, from its install.cmd ("1.2.0")
set "NEWV=?"
for /f "tokens=7" %%a in ('findstr /c:"/v DisplayVersion /d" "%T%\VistaExt\install.cmd"') do set "NEWV=%%~a"
call :say "    this release: VistaExt !NEWV!"
set "WANTUPD=Update VistaExt to !NEWV!"
echo !OLDV!| find "!NEWV!" >nul && set "WANTUPD=Reinstall VistaExt !NEWV!"
>>"%LOG%" 2>&1 "%NF%" 60 "%B%\guishot.exe" "%T%\VistaExtSetup.exe" - "%R%\setup-existing.bmp" /onscreen /class:NativeHWNDHost
call :expect "the setup window opens" 0 !errorlevel!
call :has "it offers: !WANTUPD!" "%LOG%" "!WANTUPD!"
call :has "it offers: Uninstall VistaExt" "%LOG%" "ninstall VistaExt"

call :say "### update to this release while a program patched by the earlier one runs"
start "" /wait "%T%\VistaExtSetup.exe" /quiet
call :expect "the update succeeds" 0 !errorlevel!
copy /y "%ProgramData%\VistaExt\setup.log" "%R%\upgrade-setup.log" >nul 2>&1
reg query "%ARPK%" /v DisplayVersion 2>nul | find "!NEWV!" >nul
call :expect "Programs and Features shows the new version" 0 !errorlevel!
fc /b "%SYS%\kernelvx.dll" "!NEWK!" >nul
call :expect "the new kernelvx.dll is in place" 0 !errorlevel!
call :has "the file the running program had loaded was set aside, not left old" "%R%\upgrade-setup.log" "old copy deleted at restart"
reg query "HKLM\SYSTEM\CurrentControlSet\Control\Session Manager" /v PendingFileRenameOperations 2>nul | find /i ".vxold" >nul
call :expect "... and that old copy is deleted when Windows restarts" 0 !errorlevel!
call :hasnot "no file failed" "%R%\upgrade-setup.log" "could not"
tasklist /fi "imagename eq vxupbusy.exe" 2>nul | find /i "vxupbusy.exe" >nul
call :expect "the running program kept running" 0 !errorlevel!
set "WN=0"
for %%d in ("%SYS%" "%WOW%") do if exist "%%~d" (
    for %%f in ("%%~d\api-ms-win-*.dll" "%%~d\ext-ms-win-*.dll" "%%~d\combase.dll" "%%~d\shcore.dll" "%%~d\d3d12.dll" "%%~d\kernelbase.dll" "%%~d\bcryptprimitives.dll") do (
        findstr /m /l /c:"VistaExt-owned-file" "%%~f" >nul 2>&1 && (set /a WN+=1 & >>"%LOG%" echo   still there: %%~f)
    )
)
call :expect "the update removed the earlier version's files with Windows names (or set them aside for the restart)" 0 !WN!
call :absent "... and its 260 API-set files" "%SYS%\vxs-*.dll"
call :absent "... and their index" "%SYS%\vxapisets.idx"
if "%OSA%"=="x64" call :absent "... in SysWOW64 too" "%WOW%\vx?-ms-*.dll"
call :exists "the API sets are in vxapi.dll now" "%SYS%\vxapi.dll"
"%B%\probe.exe" > "%R%\probe-upgraded.txt" 2>&1
call :expect "a program VistaExt does not run loads none of VistaExt's DLLs by a Windows name" 0 !errorlevel!
reg query "HKLM\SOFTWARE\VistaExt\Memory" /v "%UP%\vxupnative.exe" >nul 2>&1
call :expect "the earlier automatic set-up of a program that runs by itself is taken back" 1 !errorlevel!
reg query "HKLM\SOFTWARE\VistaExt" /v Version 2>nul | find "WIN81" >nul
call :expect "settings kept: the Windows version programs are told" 0 !errorlevel!
reg query "HKLM\SOFTWARE\VistaExt" /v Enabled 2>nul | find "0x1" >nul
call :expect "VistaExt is still on" 0 !errorlevel!
call :startmenu
call :run 60 "%UP%\file\vxup.exe"
call :expect "a program the earlier release changed on disk still runs" 0 !RC!
fc /b "%UP%\file\vxup.exe" "%B%\vxtest14.exe" >nul
call :expect "... and its original file is back" 0 !errorlevel!
call :absent "... without a copy beside it" "%UP%\file\vxup.exe.vxorig"
call :run 60 "%UP%\mem\vxupmem.exe"
call :expect "an in-memory program the earlier release registered still runs" 0 !RC!
rem (1.4 changed its header on disk)
call :run 60 "%UP%\ten\vxupten.exe"
call :expect "... also one whose header asks for Windows 10" 0 !RC!
fc /b "%UP%\ten\vxupten.exe" "%B%\vxtest10.exe" >nul
call :expect "... its original file is back too" 0 !errorlevel!
call :run 120 "%VX%\vxauto.exe" /review
reg query "HKLM\SOFTWARE\VistaExt\Memory" /v "%UP%\ten\vxupten.exe" >nul 2>&1
call :expect "... it stays set up when it is looked at again" 0 !errorlevel!
call :run 60 "%UP%\ten\vxupten.exe"
call :expect "... and still runs" 0 !RC!
for /l %%w in (1,1,20) do (sc query VistaExtAuto 2>nul | find "RUNNING" >nul || ping -n 2 127.0.0.1 >nul)
sc query VistaExtAuto 2>nul | find "RUNNING" >nul
call :expect "the service runs again" 0 !errorlevel!
ping -n 4 127.0.0.1 >nul
reg query "HKLM\SOFTWARE\VistaExt\Memory" 2>nul | find /i "\SquirrelTemp\Update.exe" >nul
call :expect "the helper of Squirrel setups is registered before it exists" 0 !errorlevel!
fc /b "%VX%\VistaExtSetup.exe" "%T%\VistaExtSetup.exe" >nul
call :expect "the uninstaller is the new one" 0 !errorlevel!
taskkill /f /im vxupbusy.exe >nul 2>&1
for /l %%w in (1,1,30) do (if exist "%UP%\busy\vxupbusy.exe.vxorig" ping -n 2 127.0.0.1 >nul)
fc /b "%UP%\busy\vxupbusy.exe" "%B%\vxtest14.exe" >nul
call :expect "the program that was running: its original is back once it is closed" 0 !errorlevel!
call :run 60 "%UP%\busy\vxupbusy.exe"
call :expect "... and it starts again with the new version" 0 !RC!

call :say "### update while VistaExt is switched off: it stays off"
call :run 180 "%VX%\vxauto.exe" /disable
call :absent "off: kernelvx.dll is out of System32" "%SYS%\kernelvx.dll"
start "" /wait "%T%\VistaExtSetup.exe" /quiet
call :expect "setup over a switched-off VistaExt succeeds" 0 !errorlevel!
copy /y "%ProgramData%\VistaExt\setup.log" "%R%\upgrade-off-setup.log" >nul 2>&1
reg query "HKLM\SOFTWARE\VistaExt" /v Enabled 2>nul | find "0x0" >nul
call :expect "VistaExt stays off" 0 !errorlevel!
call :absent "... its files stay out of System32" "%SYS%\kernelvx.dll"
fc /b "%SYS%\VistaExt.off\kernelvx.dll" "!NEWK!" >nul
call :expect "... the new ones wait in VistaExt.off" 0 !errorlevel!
reg query "HKLM\SOFTWARE\Classes\exefile\shell\VistaExt" >nul 2>&1
call :expect "... no Explorer entries while off" 1 !errorlevel!
call :run 60 "%UP%\file\vxup.exe"
call :nonzero "... a program that needs VistaExt is refused, as without it" !RC!
call :run 180 "%VX%\vxauto.exe" /enable
call :expect "turned on again" 0 !RC!
fc /b "%SYS%\kernelvx.dll" "!NEWK!" >nul
call :expect "... the new kernelvx.dll is back in System32" 0 !errorlevel!
call :run 60 "%UP%\file\vxup.exe"
call :expect "... the program runs again" 0 !RC!
call :run 60 "%UP%\mem\vxupmem.exe"
call :expect "... the other one too" 0 !RC!

call :say "### Uninstall VistaExt (Start menu entry): restore point, off, removed"
set "LNKT="
for /f "delims=" %%a in ('findstr /m /l /c:"VistaExtSetup.exe" "%SM%\VistaExt\Uninstall VistaExt.lnk"') do set "LNKT=1"
if defined LNKT (call :pass "the Uninstall entry starts VistaExtSetup.exe") else (call :fail "the Uninstall entry starts VistaExtSetup.exe")
net stop WSearch >nul 2>&1
taskkill /f /im SearchFilterHost.exe >nul 2>&1
taskkill /f /im SearchProtocolHost.exe >nul 2>&1
start "" /wait "%VX%\VistaExtSetup.exe" /uninstall /quiet /restorepoint
call :wait_uninstaller
copy /y "%ProgramData%\VistaExt\setup.log" "%R%\upgrade-uninstall.log" >nul 2>&1
call :has "it turned VistaExt off first" "%R%\upgrade-uninstall.log" "Switching VistaExt off"
fc /b "%UP%\file\vxup.exe" "%B%\vxtest14.exe" >nul
call :expect "the program's file is as it always was" 0 !errorlevel!
call :exists "... and stays installed" "%UP%\file\vxup.exe"
reg query "%IFEO%\vxupmem.exe" /v VistaExt >nul 2>&1
call :expect "its registration is removed" 1 !errorlevel!
call :absent "kernelvx.dll is removed" "%SYS%\kernelvx.dll"
if exist "%SYS%\VistaExt.off" (
    >>"%LOG%" echo   in VistaExt.off until the restart:
    dir /a "%SYS%\VistaExt.off" >>"%LOG%" 2>&1
    reg query "HKLM\SYSTEM\CurrentControlSet\Control\Session Manager" /v PendingFileRenameOperations >>"%LOG%" 2>&1
    tasklist /m kernelvx.dll >>"%LOG%" 2>&1
)
rem (a file a running Windows process has loaded goes at the restart, with
rem the folder: checked after the restart)
if exist "%VX%" (>>"%LOG%" echo   in %VX% until the restart:& dir /b /a "%VX%" >>"%LOG%" 2>&1)
call :absent "the Start menu folder is removed" "%SM%\VistaExt"
reg query "HKLM\SOFTWARE\VistaExt" >nul 2>&1
call :expect "settings are removed" 1 !errorlevel!
reg query "%ARPK%" >nul 2>&1
call :expect "the Programs and Features entry is removed" 1 !errorlevel!
wmic /namespace:\\root\default path SystemRestore get Description 2>nul | find "Before removing VistaExt" >nul
if errorlevel 1 (call :say "    info: no restore point listed (System Restore may be off in this VM)") else (call :say "    info: restore point 'Before removing VistaExt' created")
rem what was in use goes at the restart: restart and check (as :uninst_after)
> "%SAFESTATE%" echo !PASS! !FAIL!
> "%SystemDrive%\vxt-uninst.after" echo after
call :say "    restarting"
shutdown /r /t 3 /f
exit

rem ---- diagnostics (VX_VM_ONLY=diag): the in-memory loader's own report
:watchdiag
rem the crash watcher with 32-bit programs: which processes exist when
call :say "### diagnostics: crash watchers of 32-bit programs"
set "WD=%T%\watchdiag"
mkdir "%WD%" 2>nul
copy /y "%T%\bin\x86\crashtest.exe" "%WD%\" >nul
call :run 120 "%VX%\vxpatch.exe" /q "%WD%"
call :say "--- a program that keeps running, then is ended (taskkill /f)"
start "" "%WD%\crashtest.exe" /stay
ping -n 6 127.0.0.1 >nul
call :procs "running"
taskkill /f /im crashtest.exe >nul 2>&1
ping -n 6 127.0.0.1 >nul
call :procs "5 s after it was ended"
taskkill /f /im vxwatch.exe >nul 2>&1
call :say "--- a program whose helper crashes"
start "" "%WD%\crashtest.exe" /helper
ping -n 3 127.0.0.1 >nul
call :procs "2 s"
ping -n 7 127.0.0.1 >nul
call :procs "8 s"
ping -n 23 127.0.0.1 >nul
call :procs "30 s"
ping -n 16 127.0.0.1 >nul
call :procs "45 s"
2>nul >COM1 echo SHOT watchdiag
ping -n 6 127.0.0.1 >nul
copy /y "%LOCALAPPDATA%\VistaExt\crashes.log" "%R%\crashes.log" >nul 2>&1
goto :finish

:procs
call :say "  processes (%~1):"
wmic process where "name='vxwatch.exe' or name='crashtest.exe' or name='WerFault.exe'" get ProcessId,ParentProcessId,CommandLine /format:list 2>nul | find "=" >> "%LOG%"
goto :eof

:diag
call :say "### diagnostics: vxload under vxdbg, VX_TRACE=1"
set "DG=%T%\diag"
mkdir "%DG%" 2>nul
copy /y "%B%\vxtest.exe" "%DG%\vxtest.exe" >nul
copy /y "%B%\memhost.exe" "%DG%\memhost.exe" >nul
copy /y "%B%\memdll.dll" "%DG%\memdll.dll" >nul
copy /y "%B%\memdll.dll" "%DG%\memdll2.dll" >nul
call :run 120 "%VX%\vxpatch.exe" /q "%DG%"
call :run 60 "%VX%\vxauto.exe" /pipe SETVER WIN11
set VX_TRACE=1
"%NF%" 120 "%B%\vxdbg.exe" 60 "%DG%\vxtest.exe" /expectall:10.0.22631 > "%R%\diag-vxtest.txt" 2>&1
rem a program with a DLL it loads at start and one it loads later, with the
rem loader's own messages (GlobalFlag 2, added to VistaExt's 0x100)
set "MIF=HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\memhost.exe"
reg query "%MIF%" > "%R%\diag-memhost-ifeo.txt" 2>&1
reg add "%MIF%" /v GlobalFlag /t REG_DWORD /d 0x102 /f >nul 2>&1
"%NF%" 120 "%B%\vxdbg.exe" 60 "%DG%\memhost.exe" > "%R%\diag-memhost.txt" 2>&1
reg add "%MIF%" /v GlobalFlag /t REG_DWORD /d 0x100 /f >nul 2>&1
set "DL=%USERPROFILE%\Downloads"
if not exist "%DL%" mkdir "%DL%"
copy /y "%B%\spawntest.exe" "%DL%\vxsetuptest.exe" >nul
ping -n 12 127.0.0.1 >nul
reg query "HKLM\SOFTWARE\VistaExt\Memory" > "%R%\diag-memory.txt" 2>&1
"%NF%" 120 "%B%\vxdbg.exe" 60 "%DL%\vxsetuptest.exe" "%B%\vxtest.exe" > "%R%\diag-spawn.txt" 2>&1
set VX_TRACE=
reg query "HKLM\SOFTWARE\VistaExt\Memory" >> "%R%\diag-memory.txt" 2>&1
reg query "%IFEO%" /s > "%R%\diag-ifeo.txt" 2>&1
copy /y "%ProgramData%\VistaExt\VistaExt.log" "%R%\diag-VistaExt.log" >nul 2>&1
goto :finish

rem ------------------------------------------------------------- helpers
:asearlier
rem asearlier <program file>: changed on disk as VistaExt 1.4's "file mode" did it
copy /y "%~1" "%~1.vxorig" >nul
call :run 120 "%VX%\vxpatch.exe" /rewrite /q "%~1"
reg add "HKLM\SOFTWARE\VistaExt\Patched" /v "%~1" /d "" /f >nul
goto :eof

:run
rem run <seconds> <program> [arguments]: output to the log, exit code in RC
>>"%LOG%" 2>&1 "%NF%" %*
set "RC=%errorlevel%"
goto :eof

:say
>>"%LOG%" echo %~1
2>nul >COM1 echo %~1
echo %~1
goto :eof

:expect
rem expect <name> <wanted exit code> <exit code>
if "%~2"=="%~3" goto :pass
set /a FAIL+=1
call :say "FAIL: %~1 [exit %~3, wanted %~2]"
goto :eof

:wait_uninstaller
rem The uninstaller goes on from a copy in Temp (VistaExtUninstall.<n>\VistaExtSetup.exe)
rem and ends after closing the restore point and scheduling what was in
rem use for the restart: wait for it to end (at most 10 minutes).
ping -n 4 127.0.0.1 >nul
for /l %%w in (1,1,200) do (tasklist /fi "imagename eq VistaExtSetup.exe" 2>nul | find /i "VistaExtSetup" >nul && ping -n 4 127.0.0.1 >nul)
tasklist /fi "imagename eq VistaExtSetup.exe" 2>nul | find /i "VistaExtSetup" >nul
call :expect "the uninstaller has finished" 1 !errorlevel!
goto :eof

:ran
rem ran <name> <exit code>: the program started and ended by itself (0 to
rem 999: not a loader error or crash code, which are large or negative)
if %~2 GEQ 0 if %~2 LSS 1000 goto :pass
set /a FAIL+=1
call :say "FAIL: %~1 [exit %~2]"
goto :eof

:nonzero
rem nonzero <name> <exit code>: the program must have failed
if not "%~2"=="0" goto :pass
goto :fail

:exists
if exist "%~2" goto :pass
goto :fail

:absent
if not exist "%~2" goto :pass
goto :fail

rem (findstr: a backslash in the text is written twice)
:has
findstr /l /c:"%~3" "%~2" >nul && goto :pass
goto :fail

:hasnot
findstr /l /c:"%~3" "%~2" >nul || goto :pass
goto :fail

:pass
set /a PASS+=1
call :say "PASS: %~1"
goto :eof

:fail
set /a FAIL+=1
call :say "FAIL: %~1"
goto :eof
