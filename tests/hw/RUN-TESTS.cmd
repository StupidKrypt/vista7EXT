@echo off
rem VistaExt hardware test (the test kit: tests/vm/vm.sh kit builds it).
rem Run it as administrator on a Vista, 7, 8 or 8.1 PC that has VistaExt
rem installed. It tests that VistaExt, never installs or removes it, and
rem changes none of your settings. It can run for hours, and writes everything
rem it sees to a folder on the desktop: zip that folder and send it.
rem
rem   RUN-TESTS.cmd [/hours N] [/noapps] [/nosuite] [/yes] [/out <folder>]
rem     /hours N   how long the repeated part runs (0: once; asked if not given)
rem     /noapps    do not start the programs listed in apps.txt or in apps\
rem     /nosuite   leave out the test programs' suite (about 30-60 minutes)
rem     /yes       ask nothing (with /hours: unattended)
rem     /out F     put the results folder into F (a USB stick, a network share)
rem                instead of onto the desktop
setlocal enableextensions enabledelayedexpansion
title VistaExt hardware test
set "KIT=%~dp0"
set "KIT=%KIT:~0,-1%"
set "HOURS="
set "NOAPPS="
set "NOSUITE="
set "ASK=1"
set "OUTBASE=%USERPROFILE%\Desktop"
:args
if "%~1"=="" goto :args_done
if /i "%~1"=="/hours" (set "HOURS=%~2" & shift & shift & goto :args)
if /i "%~1"=="/noapps" (set "NOAPPS=1" & shift & goto :args)
if /i "%~1"=="/nosuite" (set "NOSUITE=1" & shift & goto :args)
if /i "%~1"=="/yes" (set "ASK=" & shift & goto :args)
if /i "%~1"=="/out" (set "OUTBASE=%~2" & shift & shift & goto :args)
echo Unknown option %1
exit /b 2
:args_done

set "ADMIN="
net session >nul 2>&1 && set "ADMIN=1"
if not defined ADMIN fltmc >nul 2>&1 && set "ADMIN=1"
if not defined ADMIN (
    echo Right-click RUN-TESTS.cmd and choose "Run as administrator".
    pause
    exit /b 1
)
set "OSA=x86"
if /i "%PROCESSOR_ARCHITECTURE%"=="AMD64" set "OSA=x64"
if /i "%PROCESSOR_ARCHITEW6432%"=="AMD64" set "OSA=x64"
set "H=%KIT%\vxvm\bin\%OSA%\vxhwcheck.exe"
set "NF=%KIT%\vxvm\bin\%OSA%\nofault.exe"
set "VX=%ProgramFiles%\VistaExt"
if not exist "%H%" (
    echo The kit is incomplete: !H! is missing. Unpack the whole zip and run it again.
    pause
    exit /b 1
)
if not exist "%VX%\vxauto.exe" (
    echo VistaExt is not installed on this PC.
    echo Install VistaExt first ^(VistaExtSetup.exe^), then run this again.
    echo.
    echo To test a PC without VistaExt instead: vxvm\run.cmd installs VistaExt
    echo from the kit, tests it and removes it again ^(results on the desktop^).
    pause
    exit /b 1
)

echo VistaExt hardware test
echo ======================
echo It tests the VistaExt installed on this PC: its files, Windows' updates
echo and DLLs, test programs that need newer Windows, the programs listed in
echo apps.txt and in the apps folder, and then all of it again and again for
echo as long as you choose. Nothing is installed or removed and none of your
echo settings is changed. Programs it starts are closed again after a minute.
echo Leave the PC alone while it runs; it keeps the PC from going to sleep.
echo.
if not defined HOURS if defined ASK (
    set /p "HOURS=How many hours should the repeated part run? (0 = once, Enter = 2): "
)
if not defined HOURS set "HOURS=2"
set /a HOURS=HOURS+0
if !HOURS! lss 0 set "HOURS=0"
if !HOURS! gtr 72 set "HOURS=72"

set "STAMP="
for /f "delims=" %%s in ('"%H%" stamp 2^>nul') do set "STAMP=%%s"
rem no date from the helper: it cannot run here (a function this Windows lacks,
rem blocked by antivirus...); without it, nothing below can work
if not defined STAMP (
    echo.
    echo The kit's helper ^(vxvm\bin\%OSA%\vxhwcheck.exe^) cannot run on this PC,
    echo so the test cannot run. Please send a photo of any error message
    echo Windows showed, and the kit's VERSION.txt.
    pause
    exit /b 1
)
set "R=%OUTBASE%\VistaExt test %COMPUTERNAME% %STAMP%"
mkdir "%R%\system" "%R%\vistaext" "%R%\apps" "%R%\soak" "%R%\events" 2>nul
set "S=%R%\SUMMARY.txt"
set "P=%R%\progress.txt"
set FAILS=0
set WARNS=0
> "%S%" echo VistaExt hardware test
> "%P%" echo VistaExt hardware test progress
for /f "delims=" %%m in ('"%H%" minutes') do set "T0=%%m"
set /a END=T0+HOURS*60
echo running> "%R%\running.flag"
set /a AWAKE=HOURS*3600+4*3600
start "" /b "%H%" awake !AWAKE! "%R%\running.flag"
echo.
echo Results: %R%
echo.

rem ------------------------------------------------------------- this PC
call :step "1/6 this PC: Windows, hardware, drivers, updates, DLLs"
set "K=HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion"
set "PN=?" & set "CSD=" & set "CV=?" & set "BLD=?"
for /f "tokens=2*" %%a in ('reg query "%K%" /v ProductName 2^>nul ^| find "REG_"') do set "PN=%%b"
for /f "tokens=2*" %%a in ('reg query "%K%" /v CSDVersion 2^>nul ^| find "REG_"') do set "CSD=%%b"
for /f "tokens=2*" %%a in ('reg query "%K%" /v CurrentVersion 2^>nul ^| find "REG_"') do set "CV=%%b"
for /f "tokens=2*" %%a in ('reg query "%K%" /v CurrentBuildNumber 2^>nul ^| find "REG_"') do set "BLD=%%b"
call :sum "Windows: !PN! !CSD!, version !CV!, build !BLD!, %OSA%"
call :sum "Started: %DATE% %TIME%; repeated part: !HOURS! hour(s)"
ver > "%R%\system\ver.txt"
systeminfo > "%R%\system\systeminfo.txt" 2>&1
wmic qfe list full /format:list > "%R%\system\updates-installed.txt" 2>&1
(
    for %%c in (os computersystem cpu memorychip baseboard bios diskdrive logicaldisk videocontroller sounddevice nicconfig) do (
        echo ==== %%c
        wmic %%c list full /format:list
    )
) > "%R%\system\hardware.txt" 2>&1
driverquery /v /fo csv > "%R%\system\drivers.csv" 2>&1
sc query type= service state= all > "%R%\system\services.txt" 2>&1
tasklist /v > "%R%\system\tasks-at-start.txt" 2>&1
set > "%R%\system\environment.txt"
reg query "%K%" > "%R%\system\windows-version.txt" 2>&1
powercfg -q > "%R%\system\power.txt" 2>&1
call :say "    (dxdiag: about a minute)"
start /wait "" dxdiag /t "%R%\system\dxdiag.txt"
"%H%" dlls > "%R%\system\dlls.txt" 2>&1
"%H%" updates > "%R%\system\updates-missing.txt" 2>&1
set "MISSING=!errorlevel!"
if "!MISSING!"=="0" (call :sum "Updates VistaExt needs: none missing") else (
    call :sum "WARN: !MISSING! update(s) VistaExt needs are missing (system\updates-missing.txt)"
    set /a WARNS+=1
    for /f "tokens=1*" %%a in ('findstr /b "MISSING" "%R%\system\updates-missing.txt"') do call :sum "      %%b"
)

rem ------------------------------------------------------------- VistaExt
call :step "2/6 VistaExt: version, settings, files, logs"
"%VX%\vxctl.exe" status > "%R%\vistaext\status.txt" 2>&1
for /f "tokens=1,* delims=:" %%a in ('findstr /c:"Build:" "%R%\vistaext\status.txt"') do call :sum "VistaExt:%%b"
type "%KIT%\VERSION.txt" > "%R%\vistaext\kit-version.txt" 2>nul
for /f "usebackq delims=" %%v in ("%KIT%\VERSION.txt") do call :sum "Test kit made for: %%v"
"%VX%\vxctl.exe" list > "%R%\vistaext\registered.txt" 2>&1
"%VX%\vxctl.exe" version > "%R%\vistaext\version-setting.txt" 2>&1
"%VX%\vxctl.exe" runtimes status > "%R%\vistaext\runtimes.txt" 2>&1
for %%l in (main decisions programs events setup crashes) do "%VX%\vxctl.exe" logs %%l --lines 2000 > "%R%\vistaext\log-%%l.txt" 2>&1
sc query VistaExtAuto > "%R%\vistaext\service.txt" 2>&1
sc qc VistaExtAuto >> "%R%\vistaext\service.txt" 2>&1
find "RUNNING" "%R%\vistaext\service.txt" >nul
if errorlevel 1 (call :fail "VistaExt's service (VistaExtAuto) is not running") else call :sum "VistaExt's service is running"
reg export "HKLM\SOFTWARE\VistaExt" "%R%\vistaext\registry-machine.reg" /y >nul 2>&1
reg export "HKCU\SOFTWARE\VistaExt" "%R%\vistaext\registry-user.reg" /y >nul 2>&1
reg query "HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options" /s > "%R%\vistaext\ifeo.txt" 2>&1
rem The kit's own test programs: VistaExt's service registers those that need
rem a newer Windows as soon as the kit is unzipped (in Downloads, say). Taken
rem back here (after the lists above have them), so that the suite sees only
rem what it sets up itself (its /undo checks: no other program of that name)
rem and they do not stay in VistaExt's list. The kit's folder is marked "not
rem with VistaExt" by this; its apps folder, registered later, still is.
"%VX%\vxpatch.exe" /undo /q "%KIT%" > "%R%\vistaext\kit-undo.txt" 2>&1
rem (where Setup puts them: installer/install.cmd)
set "OSB=win8"
if "!CV!"=="6.0" set "OSB=vista"
if "!CV!"=="6.1" set "OSB=win7"
set "RN=!OSB!\%OSA%\|%windir%\System32|%VX%"
set "RW="
if "%OSA%"=="x64" set "RW=!OSB!\x86\|%windir%\SysWOW64|%VX%\x86"
rem only what Setup puts on this PC: not the zip's own install.cmd and
rem documents, and on 64-bit Windows not the 32-bit tools (only the 32-bit
rem DLLs and crash window go to SysWOW64)
set "MF=%R%\vistaext\manifest-this-pc.txt"
type nul > "!MF!"
for /f "usebackq tokens=1,2*" %%a in ("%KIT%\manifest.txt") do (
    set "KEEP=1"
    set "LN=%%c"
    set "NM=%%~nc"
    if /i "%%c"=="install.cmd" set "KEEP="
    if /i "%%c"=="KNOWN_RISKS.md" set "KEEP="
    if /i "!NM:~0,7!"=="LICENSE" if "!LN:\=!"=="!LN!" set "KEEP="
    if "%OSA%"=="x64" if /i "%%~xc"==".exe" if /i not "%%~nxc"=="vxwatch.exe" if not "!LN:\x86\=!"=="!LN!" set "KEEP="
    if defined KEEP >>"!MF!" echo %%a %%b %%c
)
"%H%" files "!MF!" "!RN!" "!RW!" ".|%VX%" "webview2\|%VX%\webview2|%VX%" > "%R%\vistaext\files.txt" 2>&1
set "DIFF=!errorlevel!"
for /f "tokens=1*" %%a in ('findstr /c:"SUMMARY " "%R%\vistaext\files.txt"') do call :sum "VistaExt's files compared with the kit's build (!OSB! %OSA%): %%b"
if not "!DIFF!"=="0" (
    call :sum "WARN: !DIFF! of VistaExt's files differ from the kit's build (fine if the kit is for another build)"
    set /a WARNS+=1
)
call :say "    (VistaExt's own diagnostics)"
if exist "%VX%\vx-diagnostics.cmd" cmd /c ""%VX%\vx-diagnostics.cmd" /quiet" > "%R%\vistaext\vx-diagnostics.txt" 2>&1

rem ------------------------------------------------------------- the suite
if defined NOSUITE (call :sum "Test programs' suite: left out (/nosuite)") else (
    call :step "3/6 test programs that need newer Windows (the suite, 30-60 minutes)"
    call "%KIT%\vxvm\run.cmd" "%KIT%" installed "%R%\suite"
    set "SUITE=!errorlevel!"
    for /f "tokens=1*" %%a in ('findstr /b "RESULT:" "%R%\suite\results.txt" 2^>nul') do call :sum "Suite: %%b"
    if not "!SUITE!"=="0" (
        set /a FAILS+=!SUITE!
        for /f "delims=" %%f in ('findstr /b "FAIL:" "%R%\suite\results.txt" 2^>nul') do call :sum "  %%f"
    )
)

rem ------------------------------------------------------------- programs
call :step "4/6 programs on this PC: what they need that this Windows lacks"
set "APPS=%R%\apps"
> "%APPS%\found.txt" echo Programs found on this PC (checked only, not started)
for %%p in (
    "%ProgramFiles%\obs-studio\bin\64bit\obs64.exe"
    "%ProgramFiles%\obs-studio\bin\32bit\obs32.exe"
    "%ProgramFiles%\BraveSoftware\Brave-Browser\Application\brave.exe"
    "%ProgramFiles(x86)%\BraveSoftware\Brave-Browser\Application\brave.exe"
    "%LOCALAPPDATA%\BraveSoftware\Brave-Browser\Application\brave.exe"
    "%ProgramFiles%\Google\Chrome\Application\chrome.exe"
    "%ProgramFiles(x86)%\Google\Chrome\Application\chrome.exe"
    "%ProgramFiles(x86)%\Microsoft\Edge\Application\msedge.exe"
    "%ProgramFiles%\Microsoft\Edge\Application\msedge.exe"
    "%ProgramFiles%\Mozilla Firefox\firefox.exe"
    "%ProgramFiles(x86)%\Mozilla Firefox\firefox.exe"
    "%LOCALAPPDATA%\Programs\Microsoft VS Code\Code.exe"
    "%ProgramFiles%\Microsoft VS Code\Code.exe"
    "%LOCALAPPDATA%\Programs\signal-desktop\Signal.exe"
    "%LOCALAPPDATA%\Programs\obsidian\Obsidian.exe"
    "%APPDATA%\Spotify\Spotify.exe"
    "%APPDATA%\Telegram Desktop\Telegram.exe"
    "%ProgramFiles%\VideoLAN\VLC\vlc.exe"
    "%ProgramFiles(x86)%\VideoLAN\VLC\vlc.exe"
    "%ProgramFiles%\Notepad++\notepad++.exe"
    "%ProgramFiles%\7-Zip\7zFM.exe"
    "%ProgramFiles(x86)%\Steam\steam.exe"
    "%ProgramFiles%\Steam\steam.exe"
    "%ProgramFiles%\GIMP 2\bin\gimp-2.10.exe"
    "%ProgramFiles%\LibreOffice\program\soffice.bin"
    "%ProgramFiles%\Python313\python.exe"
    "%ProgramFiles%\nodejs\node.exe"
) do if exist "%%~p" call :static "%%~p"
for /d %%d in ("%LOCALAPPDATA%\Discord\app-*" "%LOCALAPPDATA%\DiscordPTB\app-*" "%LOCALAPPDATA%\DiscordCanary\app-*") do (
    if exist "%%~d\Discord.exe" call :static "%%~d\Discord.exe"
    if exist "%%~d\DiscordPTB.exe" call :static "%%~d\DiscordPTB.exe"
    if exist "%%~d\DiscordCanary.exe" call :static "%%~d\DiscordCanary.exe"
)
rem the programs to start: apps.txt (one path per line, # for comments) and apps\
> "%APPS%\torun.txt" type nul
if exist "%KIT%\apps.txt" for /f "usebackq eol=# delims=" %%l in ("%KIT%\apps.txt") do (
    set "L=%%~l"
    if exist "!L!" (>> "%APPS%\torun.txt" echo !L!) else call :sum "WARN: apps.txt names a program that is not there: !L!"
)
if exist "%KIT%\apps" for /r "%KIT%\apps" %%f in (*.exe) do (
    set "N=%%~nf"
    echo !N! | findstr /i "setup install uninst update crashpad helper" >nul || (>> "%APPS%\torun.txt" echo %%f)
)
set "NAPPS=0"
for /f "usebackq delims=" %%f in ("%APPS%\torun.txt") do (set /a NAPPS+=1 & call :static "%%f")
set "REGKIT="
dir /s /b "%KIT%\apps\*.exe" >nul 2>&1 && (
    "%VX%\vxctl.exe" list | find /i "%KIT%\apps" >nul || (
        "%VX%\vxctl.exe" add "%KIT%\apps" > "%APPS%\register.txt" 2>&1 && set "REGKIT=1"
    )
)
if defined NOAPPS set "NAPPS=0"
call :sum "Programs to start each round: !NAPPS! (apps.txt and the apps folder)"
if not "!NAPPS!"=="0" (
    call :step "5/6 starting each program for a minute"
    call :runapps first
)

rem ------------------------------------------------------------- again and again
call :step "6/6 the repeated part: until !HOURS! hour(s) have passed"
set "SK=%SystemDrive%\vxt-soak"
if exist "%SK%" rd /s /q "%SK%"
mkdir "%SK%\api" 2>nul
copy /y "%KIT%\vxvm\bin\%OSA%\vxtest.exe" "%SK%\api\vxtest.exe" >nul
copy /y "%KIT%\vxvm\bin\%OSA%\apitest.exe" "%SK%\api\apitest.exe" >nul
"%VX%\vxpatch.exe" /q "%SK%\api" > "%R%\soak\setup.txt" 2>&1
if "%OSA%"=="x64" (
    mkdir "%SK%\api32" 2>nul
    copy /y "%KIT%\vxvm\bin\x86\vxtest.exe" "%SK%\api32\vxtest.exe" >nul
    copy /y "%KIT%\vxvm\bin\x86\apitest.exe" "%SK%\api32\apitest.exe" >nul
    "%VX%\vxpatch.exe" /q "%SK%\api32" >> "%R%\soak\setup.txt" 2>&1
)
call :crashcount C0
set ROUND=0
set RFAIL=0
:round
set /a ROUND+=1
set "RL=round !ROUND! %TIME:~0,8%:"
"%H%" stats >> "%R%\soak\vistaext-processes.txt" 2>&1
for %%t in (vxtest apitest) do (
    "%NF%" 120 "%SK%\api\%%t.exe" > "%R%\soak\last-%%t.txt" 2>&1
    if errorlevel 1 (
        set /a RFAIL+=1
        set "RL=!RL! %%t FAIL;"
        copy /y "%R%\soak\last-%%t.txt" "%R%\soak\fail-round!ROUND!-%%t.txt" >nul
    ) else set "RL=!RL! %%t ok;"
    if exist "%SK%\api32\%%t.exe" (
        "%NF%" 120 "%SK%\api32\%%t.exe" > "%R%\soak\last-%%t32.txt" 2>&1
        if errorlevel 1 (
            set /a RFAIL+=1
            set "RL=!RL! %%t 32-bit FAIL;"
            copy /y "%R%\soak\last-%%t32.txt" "%R%\soak\fail-round!ROUND!-%%t32.txt" >nul
        ) else set "RL=!RL! %%t 32-bit ok;"
    )
)
sc query VistaExtAuto | find "RUNNING" >nul
if errorlevel 1 (set /a RFAIL+=1 & set "RL=!RL! SERVICE NOT RUNNING;") else set "RL=!RL! service ok;"
if not defined NOAPPS if not "!NAPPS!"=="0" call :runapps round!ROUND!
call :crashcount C1
set /a NEWC=C1-C0
set "RL=!RL! crashes of VistaExt's programs so far: !NEWC!"
>> "%R%\soak\rounds.txt" echo !RL!
echo     !RL!
for /f "delims=" %%m in ('"%H%" minutes') do set "NOW=%%m"
if !NOW! lss !END! goto :round

rem ------------------------------------------------------------- the end
call :say "Collecting the event logs and error reports"
"%H%" stats > "%R%\soak\vistaext-processes-end.txt" 2>&1
tasklist /v > "%R%\system\tasks-at-end.txt" 2>&1
wevtutil qe Application /c:1000 /rd:true /f:text > "%R%\events\application.txt" 2>&1
wevtutil qe System /c:500 /rd:true /f:text > "%R%\events\system.txt" 2>&1
wevtutil qe Application "/q:*[System[(EventID=1000 or EventID=1001 or EventID=1002 or EventID=1026)]]" /f:text > "%R%\events\crashes-and-hangs.txt" 2>&1
dir /s /b "%ProgramData%\Microsoft\Windows\WER" > "%R%\events\wer-reports.txt" 2>&1
dir /s /b "%LOCALAPPDATA%\Microsoft\Windows\WER" >> "%R%\events\wer-reports.txt" 2>&1
dir "%windir%\Minidump" > "%R%\events\minidumps.txt" 2>&1
if exist "%ProgramData%\VistaExt Diagnostics" xcopy "%ProgramData%\VistaExt Diagnostics" "%R%\vistaext\diagnostics\" /e /i /q /h /y >nul 2>&1
> "%R%\soak\exclude.txt" echo \Downloads\
if exist "%ProgramData%\VistaExt" xcopy "%ProgramData%\VistaExt" "%R%\vistaext\programdata\" /e /i /q /h /y /exclude:%R%\soak\exclude.txt >nul 2>&1
"%VX%\vxctl.exe" logs decisions --lines 3000 > "%R%\vistaext\log-decisions-end.txt" 2>&1
"%VX%\vxctl.exe" logs crashes --lines 3000 > "%R%\vistaext\log-crashes-end.txt" 2>&1
"%VX%\vxpatch.exe" /undo /q "%SK%\api" >nul 2>&1
if exist "%SK%\api32" "%VX%\vxpatch.exe" /undo /q "%SK%\api32" >nul 2>&1
rd /s /q "%SK%" 2>nul
if exist "%SystemDrive%\vxt" rd /s /q "%SystemDrive%\vxt" 2>nul
if defined REGKIT "%VX%\vxctl.exe" remove "%KIT%\apps" >nul 2>&1

call :sum "Repeated part: !ROUND! round(s), !RFAIL! failure(s) (soak\rounds.txt)"
if not "!RFAIL!"=="0" set /a FAILS+=RFAIL
call :crashcount C1
set /a NEWC=C1-C0
if not "!NEWC!"=="0" (call :fail "!NEWC! crash(es) of VistaExt's own programs during the test (events\crashes-and-hangs.txt)")
findstr /c:"RESULT CRASHED" /c:"RESULT NOSTART" "%APPS%\run-*.txt" > "%R%\events\app-problems.txt" 2>nul
move /y "%R%\events\app-problems.txt" "%APPS%\problems.txt" >nul
set "APROB=0"
for /f "usebackq delims=" %%l in ("%APPS%\problems.txt") do set /a APROB+=1
if not "!APROB!"=="0" (
    call :sum "WARN: !APROB! program start(s) crashed or did not start (apps\problems.txt)"
    set /a WARNS+=1
)
call :sum "Finished: %DATE% %TIME%"
call :sum "RESULT: !FAILS! failure(s), !WARNS! warning(s)"
del "%R%\running.flag" 2>nul
rem user names, addresses and passwords out of everything written (VistaExt 1.9.2 test 3 and newer)
"%VX%\vxctl.exe" private "%R%" 2>nul
echo.
echo ==========================================================================
type "%S%"
echo ==========================================================================
echo.
echo Everything is in: %R%
echo To send it: right-click that folder, "Send to",
echo "Compressed (zipped) folder", and send the zip file.
if defined ASK pause
exit /b 0

rem =========================================================================
:step
>> "%P%" echo %DATE% %TIME% %~1
echo.
echo === %~1
goto :eof

:say
>> "%P%" echo %DATE% %TIME% %~1
echo %~1
goto :eof

:sum
>> "%S%" echo %~1
>> "%P%" echo %DATE% %TIME% %~1
echo %~1
goto :eof

:fail
set /a FAILS+=1
call :sum "FAIL: %~1"
goto :eof

:static
rem static <program>: what it and the DLLs next to it import that this Windows
rem lacks, with VistaExt (vxpatch /check changes nothing)
set "SN=%~n1"
set "SO=%APPS%\check-%~n1.txt"
if exist "%SO%" set "SO=%APPS%\check-%~n1-%RANDOM%.txt"
> "%SO%" echo %~1
"%VX%\vxpatch.exe" /check "%~1" >> "%SO%" 2>&1
for %%d in ("%~dp1*.dll") do "%VX%\vxpatch.exe" /check "%%~d" >> "%SO%" 2>&1
set "SL="
for /f "delims=" %%l in ('findstr /c:"function(s) still missing" "%SO%"') do set "SL=%%l"
>> "%APPS%\found.txt" echo %~1: !SL!
goto :eof

:runapps
rem runapps <label>: each program for 60 seconds, then closed
set "RUNLBL=%~1"
for /f "usebackq delims=" %%f in ("%APPS%\torun.txt") do (
    "%H%" app 60 "%%f" > "%APPS%\run-%~1-%%~nf.txt" 2>&1
    for /f "tokens=1*" %%a in ('findstr /b "RESULT" "%APPS%\run-%~1-%%~nf.txt"') do (
        >> "%APPS%\results.txt" echo !RUNLBL! %%~nxf: %%b
        if "%~1"=="first" call :sum "  %%~nxf: %%b"
    )
    ping -n 6 127.0.0.1 >nul
)
goto :eof

:crashcount
rem crashcount <variable>: how many crash events (1000) name a VistaExt program
set "%~1=0"
wevtutil qe Application "/q:*[System[(EventID=1000)]]" /f:text > "%R%\events\crash-scan.txt" 2>nul
for /f "delims=" %%l in ('findstr /i "vxpatch.exe vxauto.exe vxcenter.exe vxtray.exe vxwatch.exe vxrun.exe msifix.exe vxctl.exe" "%R%\events\crash-scan.txt"') do set /a %~1+=1
goto :eof
