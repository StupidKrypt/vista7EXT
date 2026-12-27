@echo off
rem VistaExt uninstaller. Right-click and choose "Run as administrator".
rem The work is done by "vxauto.exe /remove" (src/vxauto/remove.c, "removing
rem VistaExt"); this script then deletes that program, itself and the folder.
rem
rem Option: /quiet (no questions or pauses: VistaExtSetup.exe /uninstall uses it)
rem Result: 0 removed (or the rest goes after a restart); 1 nothing removed;
rem         anything else: the removal did not finish.
setlocal enableextensions disabledelayedexpansion
if defined PROCESSOR_ARCHITEW6432 (
    rem (%errorlevel% in here would be the one from before this block, and this file is gone when the line below
    rem ends: so 0 or 1, without reading on)
    "%windir%\Sysnative\cmd.exe" /c ""%~f0" %*" && exit /b 0
    exit /b 1
)
setlocal enabledelayedexpansion
set "QUIET="
set "REBOOT="
for %%a in (%*) do (
    if /i "%%~a"=="/quiet" set "QUIET=1"
    if /i "%%~a"=="/reboot" set "REBOOT=1"
)
rem Administrator check: "net session" needs the Server service, so fltmc
rem (which also needs administrator rights) is tried as well.
set "ADMIN="
net session >nul 2>&1 && set "ADMIN=1"
if not defined ADMIN fltmc >nul 2>&1 && set "ADMIN=1"
if not defined ADMIN (
    echo Please right-click uninstall.cmd and choose "Run as administrator".
    if not defined QUIET pause
    exit /b 1
)
rem (a 32-bit command prompt's environment can come along: the 64-bit folder counts)
if defined ProgramW6432 (set "ProgramFiles=%ProgramW6432%") else if /i "%PROCESSOR_ARCHITECTURE%"=="AMD64" (
    for /f "tokens=2*" %%a in ('reg query "HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion" /v ProgramFilesDir 2^>nul ^| find "ProgramFilesDir"') do set "ProgramFiles=%%b"
)
set "VX=%ProgramFiles%\VistaExt"
if not exist "%VX%\vxauto.exe" (
    echo !VX!\vxauto.exe is missing. Cleaning up VistaExt directly...
    taskkill /f /im vxtray.exe >nul 2>&1
    taskkill /im vxcenter.exe >nul 2>&1
    taskkill /f /im vxwatch.exe >nul 2>&1
    sc stop VistaExtAuto >nul 2>&1
    sc delete VistaExtAuto >nul 2>&1
    rem first: a program that still names vxload.dll would not start without it (and
    rem VistaExt's own key, deleted below, holds the .msi command from before)
    call :put_back
    if exist "%VX%\installed.txt" for /f "usebackq delims=" %%f in ("%VX%\installed.txt") do (
        for %%p in ("%%f" "%%~dpfVistaExt.off\%%~nxf") do if exist "%%~p" (
            findstr /m /l /c:"VistaExt-owned-file" "%%~p" >nul 2>&1 && del /f /q "%%~p" >nul 2>&1
            rem (vxprop.dll before Beta 1.8 test 6 had no marker; no Windows file has its name)
            if /i "%%~nxp"=="vxprop.dll" del /f /q "%%~p" >nul 2>&1
            findstr /m /l /c:"VistaExt-owned-file" "%%~p" >nul 2>&1 && echo   still in use: %%~p
        )
    )
    reg delete "HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\Run" /v VistaExt /f >nul 2>&1
    reg delete "HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\VistaExt" /f >nul 2>&1
    reg delete "HKLM\SOFTWARE\VistaExt" /f >nul 2>&1
    reg delete "HKLM\SOFTWARE\Wow6432Node\VistaExt" /f >nul 2>&1
    if exist "%VX%\WebView2" rd /s /q "%VX%\WebView2" >nul 2>&1
    for %%f in ("%VX%\*") do if /i not "%%~ff"=="%~f0" del /f /q "%%~ff" >nul 2>&1
    if defined REBOOT (
        shutdown /r /t 5 /c "VistaExt uninstall restart" || echo Could not restart automatically. Please restart Windows manually.
    ) else if not defined QUIET (
        set "DO_REBOOT="
        set /p "DO_REBOOT=Restart your computer now? [y/N]: "
        if /i "!DO_REBOOT!"=="y" shutdown /r /t 5 /c "VistaExt uninstall restart" || echo Could not restart automatically. Please restart Windows manually.
        if /i "!DO_REBOOT!"=="yes" shutdown /r /t 5 /c "VistaExt uninstall restart" || echo Could not restart automatically. Please restart Windows manually.
    )
    if /i "%~dp0"=="%VX%\" (goto) 2>nul & del /f /q "%~f0" & rd "%VX%"
    rd "%VX%" >nul 2>&1
    exit /b 0
)
echo This removes VistaExt and puts every changed program back the way it was.
echo Close all programs that use VistaExt first.
if not defined QUIET pause

taskkill /im vxcenter.exe >nul 2>&1
"%VX%\vxauto.exe" /remove
set "RC=!errorlevel!"
if not "!RC!"=="0" if not "!RC!"=="1" if not "!RC!"=="3" (
    echo.
    echo Removing VistaExt did not finish ^(code !RC!^).
    echo Restart Windows and run uninstall.cmd again.
)
rem some files are in use: vxauto.exe and this script stay for another run
if "!RC!"=="3" (
    if defined REBOOT (
        shutdown /r /t 5 /c "VistaExt uninstall restart" || echo Could not restart automatically. Please restart Windows manually.
    ) else if not defined QUIET (
        set "DO_REBOOT="
        set /p "DO_REBOOT=Restart your computer now to finish removal? [y/N]: "
        if /i "!DO_REBOOT!"=="y" shutdown /r /t 5 /c "VistaExt uninstall restart" || echo Could not restart automatically. Please restart Windows manually.
        if /i "!DO_REBOOT!"=="yes" shutdown /r /t 5 /c "VistaExt uninstall restart" || echo Could not restart automatically. Please restart Windows manually.
    )
    exit /b 0
)
if not "!RC!"=="0" (
    if not defined QUIET pause
    exit /b !RC!
)
del /f /q "%VX%\vxauto.exe" >nul 2>&1
if exist "%VX%\vxauto.exe" (
    rem a virus scanner can hold a program that has just ended for a moment
    ping -n 4 127.0.0.1 >nul
    del /f /q "%VX%\vxauto.exe" >nul 2>&1
)
if exist "%VX%\WebView2" rd /s /q "%VX%\WebView2" >nul 2>&1
if defined REBOOT (
    shutdown /r /t 5 /c "VistaExt uninstall restart" || echo Could not restart automatically. Please restart Windows manually.
) else if not defined QUIET (
    set "DO_REBOOT="
    set /p "DO_REBOOT=Restart your computer now? [y/N]: "
    if /i "!DO_REBOOT!"=="y" shutdown /r /t 5 /c "VistaExt uninstall restart" || echo Could not restart automatically. Please restart Windows manually.
    if /i "!DO_REBOOT!"=="yes" shutdown /r /t 5 /c "VistaExt uninstall restart" || echo Could not restart automatically. Please restart Windows manually.
)
rem When running from the installed copy, delete this script and the (now
rem empty) folder last: "(goto)" ends the script before cmd reads further.
if /i "%~dp0"=="%VX%\" (goto) 2>nul & del /f /q "%~f0" & rd "%VX%"
if exist "%VX%\uninstall.cmd" del /f /q "%VX%\uninstall.cmd" >nul 2>&1
rd "%VX%" >nul 2>&1
exit /b 0

rem ---- without vxauto.exe: what it would undo in the registry (src/vxpatch/register.c,
rem ifeo_set; src/vxpatch/explorer.c) -----------------------------------------------
:put_back
for %%r in ("HKLM\SOFTWARE\Microsoft" "HKLM\SOFTWARE\Wow6432Node\Microsoft") do (
    for /f "delims=" %%k in ('reg query "%%~r\Windows NT\CurrentVersion\Image File Execution Options" 2^>nul ^| find /i "Image File Execution Options\"') do (
        reg query "%%k" /v VistaExt >nul 2>&1 && call :put_back_program "%%k"
        reg query "%%k" /v VerifierDlls 2>nul | find /i "vxload.dll" >nul && call :put_back_program "%%k"
        reg query "%%k" /v VistaExtArriving >nul 2>&1 && call :put_back_runner "%%k"
    )
)
set "MSIKEY=HKLM\SOFTWARE\Classes\Msi.Package\shell\Open\command"
reg query "%MSIKEY%" /ve 2>nul | find /i "msifix.exe" >nul && (
    set "MSICMD="
    for /f "tokens=2*" %%a in ('reg query "HKLM\SOFTWARE\VistaExt" /v MsiOpenCommand 2^>nul ^| find "MsiOpenCommand"') do set "MSICMD=%%b"
    if not defined MSICMD set "MSICMD="%%SystemRoot%%\System32\msiexec.exe" /i "%%1" %%*"
    set "MSICMD=!MSICMD:"=\"!"
    reg add "%MSIKEY%" /ve /t REG_EXPAND_SZ /d "!MSICMD!" /f >nul
)
for %%e in (msix msixbundle appx appxbundle) do (
    reg query "HKLM\SOFTWARE\Classes\.%%e" /ve 2>nul | find "VistaExt.Package" >nul && reg delete "HKLM\SOFTWARE\Classes\.%%e" /ve /f >nul 2>&1
)
for %%k in ("exefile\shell\VistaExtRun" "exefile\shell\VistaExt" "exefile\shell\VistaExtUses" "Directory\shell\VistaExt" "Directory\shell\VistaExtUses"
            "exefile\shellex\PropertySheetHandlers\VistaExt" "lnkfile\shellex\PropertySheetHandlers\VistaExt" "CLSID\{F8A888D0-2EAB-4191-83F4-40D4C8D4C1DE}" "VistaExt.Package") do (
    reg delete "HKLM\SOFTWARE\Classes\%%~k" /f >nul 2>&1
)
reg delete "HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\Shell Extensions\Approved" /v "{F8A888D0-2EAB-4191-83F4-40D4C8D4C1DE}" /f >nul 2>&1
exit /b 0

rem one program's Image File Execution Options: VistaExt's part of it
:put_back_program
set "OLDFLAG="
for /f "tokens=3" %%a in ('reg query %1 /v VistaExtPrevGlobalFlag 2^>nul ^| find "VistaExtPrevGlobalFlag"') do set "OLDFLAG=%%a"
if defined OLDFLAG (reg add %1 /v GlobalFlag /t REG_DWORD /d !OLDFLAG! /f >nul) else reg delete %1 /v GlobalFlag /f >nul 2>&1
set "DLLS="
for /f "tokens=2*" %%a in ('reg query %1 /v VerifierDlls 2^>nul ^| find "VerifierDlls"') do set "DLLS=%%b"
if defined DLLS (
    set "DLLS=!DLLS:vxload.dll=!"
    for /f "tokens=*" %%d in ("!DLLS!") do set "DLLS=%%d"
    if defined DLLS if "!DLLS: =!"=="" set "DLLS="
    if not defined DLLS (reg delete %1 /v VerifierDlls /f >nul 2>&1) else reg add %1 /v VerifierDlls /t REG_SZ /d "!DLLS!" /f >nul
)
reg query %1 /v VistaExtSetVerifierFlags >nul 2>&1 && reg delete %1 /v VerifierFlags /f >nul 2>&1
rem (a program that was just arriving, and Visual C++ setups on Vista, have only this part)
:put_back_runner
reg query %1 /v VistaExtSetDebugger >nul 2>&1 && (
    reg query %1 /v Debugger 2>nul | find /i "\vxrun" >nul && reg delete %1 /v Debugger /f >nul 2>&1
)
for %%v in (VistaExtPrevGlobalFlag VistaExtSetVerifierFlags VistaExtSetDebugger VistaExtArriving VistaExtRedist VistaExt) do reg delete %1 /v %%v /f >nul 2>&1
rem nothing else in it: the key was VistaExt's alone
set "REST="
for /f "delims=" %%l in ('reg query %1 2^>nul ^| findstr /r /c:"REG_" /c:"^HKEY.*Options\\[^\\]*\\."') do set "REST=1"
if not defined REST reg delete %1 /f >nul 2>&1
exit /b 0
