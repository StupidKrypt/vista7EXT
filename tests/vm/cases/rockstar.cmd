@echo off
rem The Rockstar Games Launcher's installer on this Windows, first without
rem VistaExt, then with it (tests/vm/vm.sh run <vm> tests/vm/cases/rockstar.cmd
rem   out/apps/dl/rockstar/Rockstar-Games-Launcher.exe out/dist/VistaExtSetup.exe).
rem Collects what Windows and the installer say; the installer writes
rem installer_log.txt. Lines "SHOT <name>" on COM1 make a screenshot.
rem RESULT: passed = the installer ended with 0 and left Launcher.exe.
setlocal enableextensions enabledelayedexpansion
set "CDR=%~1"
if "%CDR%"=="" set "CDR=%~d0"
set "R="
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
if not defined R (
    (echo no results disk)>COM1
    shutdown /s /t 5 /f
    exit /b 1
)
set "LOG=%R%\results.txt"
set "VX=%ProgramFiles%\VistaExt"
set "RG=%ProgramFiles%\Rockstar Games\Launcher"
set "OSA=x86"
if /i "%PROCESSOR_ARCHITECTURE%"=="AMD64" set "OSA=x64"
set "B=%CDR%\vxvm\bin\%OSA%"
set /a OK=0, BAD=0
> "%LOG%" echo Rockstar Games Launcher installer
ver >> "%LOG%"
reg query "HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion" /v CSDVersion >> "%LOG%" 2>nul
reg query "HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion" /v BuildLabEx >> "%LOG%" 2>nul
wmic path win32_videocontroller get name,driverversion /format:list | find "=" >> "%LOG%"
wmic qfe get hotfixid 2>nul > "%R%\updates.txt"
if not "%OSA%"=="x64" (
    call :say "the launcher is 64-bit only: nothing to do on 32-bit Windows"
    goto :end
)
"%B%\vmui.exe" res 1280 1024 >> "%LOG%" 2>&1
for %%x in (sidebar.exe sipnotify.exe EOSNotify.exe) do taskkill /f /im %%x >nul 2>&1
rem where a user would have it: VistaExt's service watches Downloads
set "DL=%USERPROFILE%\Downloads"
if not exist "%DL%" mkdir "%DL%"

call :say "### 1. without VistaExt"
copy /y "%CDR%\vxvm\Rockstar-Games-Launcher.exe" "%DL%\Rockstar-Games-Launcher.exe" >nul
call :try plain
call :clean

call :say "### 2. with VistaExt"
start "" /wait "%CDR%\vxvm\VistaExtSetup.exe" /quiet
call :say "VistaExtSetup.exe /quiet: exit code !errorlevel!"
if not exist "%VX%\vxauto.exe" (
    call :say "VistaExt did not install"
    set /a BAD+=1
    goto :end
)
ping -n 21 127.0.0.1 >nul
copy /y "%CDR%\vxvm\Rockstar-Games-Launcher.exe" "%DL%\Rockstar-Games-Launcher.exe" >nul
rem as long as a person needs from the download to the double click
ping -n 21 127.0.0.1 >nul
"%VX%\vxctl.exe" list > "%R%\vxlist.txt" 2>&1
"%VX%\vxpatch.exe" /check "%DL%\Rockstar-Games-Launcher.exe" > "%R%\vxcheck.txt" 2>&1
call :try vistaext
call :launcher
if "!EC!"=="0" if exist "%RG%\Launcher.exe" (set /a OK+=1) else set /a BAD+=1
if not "!EC!"=="0" set /a BAD+=1
xcopy "%ProgramData%\VistaExt\*.log" "%R%\vxlogs\" /e /i /q /y >nul 2>&1
xcopy "%ProgramData%\VistaExt Diagnostics" "%R%\vxdiag\" /e /i /q /y >nul 2>&1

:end
wevtutil qe Application /c:80 /rd:true /f:text > "%R%\events-app.txt" 2>nul
wevtutil qe System /c:80 /rd:true /f:text > "%R%\events-sys.txt" 2>nul
call :say "RESULT: !OK! passed, !BAD! failed"
(echo done)>COM1
shutdown /s /t 5 /f
exit /b 0

rem try <name>: runs the installer silently for at most 15 minutes, with
rem screenshots, and keeps what it leaves behind; EC = its exit code
:try
set "NM=%~1"
set "EC=none"
del "%TEMP%\ec.txt" 2>nul
rem a batch file of its own: it waits for the installer and writes the exit code
setlocal disabledelayedexpansion
> "%TEMP%\runinst.cmd" echo @start "" /wait "%DL%\Rockstar-Games-Launcher.exe"
>> "%TEMP%\runinst.cmd" echo @call echo %%%%errorlevel%%%%^> "%TEMP%\ec.txt"
endlocal
start "" /min cmd /c "%TEMP%\runinst.cmd"
"%B%\vmui.exe" list > "%R%\windows-%~1.txt" 2>&1
for /l %%k in (1,1,90) do (
    if not exist "%TEMP%\ec.txt" (
        ping -n 11 127.0.0.1 >nul
        if %%k==1 call :pages
        set /a M=%%k %% 6
        if !M!==0 (
            2>nul >COM1 echo SHOT !NM!-%%k0s
            echo ---- %%k0 s >> "%R%\windows-!NM!.txt"
            "%B%\vmui.exe" list >> "%R%\windows-!NM!.txt" 2>&1
        )
    )
)
2>nul >COM1 echo SHOT %~1-end
"%B%\vmui.exe" list >> "%R%\windows-%~1.txt" 2>&1
ping -n 6 127.0.0.1 >nul
if exist "%TEMP%\ec.txt" set /p EC=<"%TEMP%\ec.txt"
call :say "%~1: exit code !EC! (none = still open after 15 minutes)"
tasklist /v > "%R%\tasks-%~1.txt" 2>&1
taskkill /f /im Rockstar-Games-Launcher.exe >nul 2>&1
taskkill /f /im vc_redist.x64.exe >nul 2>&1
taskkill /f /im vc_redist.x86.exe >nul 2>&1
mkdir "%R%\%~1" 2>nul
for /r "%SystemDrive%\Users" %%f in (installer_log.txt*) do if exist "%%f" copy /y "%%f" "%R%\%~1\" >nul 2>&1
for /r "%ProgramData%" %%f in (installer_log.txt*) do if exist "%%f" copy /y "%%f" "%R%\%~1\" >nul 2>&1
copy /y "%TEMP%\dd_vcredist*" "%R%\%~1\" >nul 2>&1
dir /s /b "%RG%" > "%R%\%~1\files.txt" 2>&1
if exist "%RG%\Launcher.exe" (call :say "%~1: Launcher.exe is there") else call :say "%~1: Launcher.exe is not there"
sc query "Rockstar Service" > "%R%\%~1\service.txt" 2>&1
reg query "HKLM\SOFTWARE\Rockstar Games" /s > "%R%\%~1\registry.txt" 2>&1
reg query "HKLM\SOFTWARE\WOW6432Node\Rockstar Games" /s >> "%R%\%~1\registry.txt" 2>&1
if exist "%R%\%~1\installer_log.txt" (type "%R%\%~1\installer_log.txt" >> "%LOG%") else call :say "%~1: no installer_log.txt"
goto :eof

:pages
rem The installer's pages, clicked through as a person would (positions in its
rem window, which is 1028x600). Its title is the page's name, in the chosen
rem language. \vxvm\lang.txt "ja": Japanese, whose terms are short enough for
rem Vista's and 7's rich edit control (richtest.c); otherwise English.
set "VM=%B%\vmui.exe"
"%VM%" wait 60 "Language select" || goto :eof
if exist "%CDR%\vxvm\lang-ja.txt" "%VM%" click "Language select" 617 343
ping -n 3 127.0.0.1 >nul
"%VM%" list >> "%R%\windows-!NM!.txt" 2>&1
rem Continue: language, welcome; then the terms (accept), the folder, install
rem (from page 5 on: installing, then "Finished" with Close at the same place)
for /l %%p in (1,1,40) do (
    call :front || goto :eof
    if %%p geq 6 ping -n 12 127.0.0.1 >nul
    if %%p leq 8 2>nul >COM1 echo SHOT !NM!-page%%p
    ping -n 3 127.0.0.1 >nul
    if %%p==3 (
        rem the terms: the box "I accept", then Continue
        "%VM%" click "!W!" 113 480 >nul
        ping -n 2 127.0.0.1 >nul
        2>nul >COM1 echo SHOT !NM!-page%%p-accepted
        ping -n 2 127.0.0.1 >nul
    )
    "%VM%" click "!W!" 913 533 >nul
    ping -n 4 127.0.0.1 >nul
    "%VM%" list >> "%R%\windows-!NM!.txt" 2>&1
)
goto :eof

:front
rem W = how to find the installer's window, whatever its title says now
set "W=class:Rockstar Games Launcher Installer"
"%VM%" wait 5 "!W!"
goto :eof

:launcher
rem the installer starts the launcher when it closes: what it does in 4 minutes
for /l %%k in (1,1,8) do (
    ping -n 31 127.0.0.1 >nul
    2>nul >COM1 echo SHOT launcher-%%k
    echo ---- launcher %%k >> "%R%\windows-launcher.txt"
    "%B%\vmui.exe" list >> "%R%\windows-launcher.txt" 2>&1
)
tasklist > "%R%\tasks-launcher.txt" 2>&1
mkdir "%R%\launcherlogs" 2>nul
for /r "%USERPROFILE%" %%f in (launcher.log* socialclub*.log* *.dmp) do if exist "%%f" copy /y "%%f" "%R%\launcherlogs\" >nul 2>&1
xcopy "%USERPROFILE%\Documents\Rockstar Games" "%R%\launcherlogs\docs\" /e /i /q /y >nul 2>&1
goto :eof

:clean
if exist "%RG%\uninstall.exe" start "" /wait "%RG%\uninstall.exe" /s
rd /s /q "%RG%" 2>nul
goto :eof

:say
echo %~1
>> "%LOG%" echo %~1
2>nul >COM1 echo %~1
goto :eof
