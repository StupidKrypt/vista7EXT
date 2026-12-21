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
    "%windir%\Sysnative\cmd.exe" /c ""%~f0" %*"
    exit /b %errorlevel%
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
    if exist "%VX%\installed.txt" for /f "usebackq delims=" %%f in ("%VX%\installed.txt") do (
        for %%p in ("%%f" "%%~dpfVistaExt.off\%%~nxf") do if exist "%%~p" (
            findstr /m /l /c:"VistaExt-owned-file" "%%~p" >nul 2>&1 && del /f /q "%%~p" >nul 2>&1
            rem (vxprop.dll before Beta 1.8 test 6 had no marker; no Windows file has its name)
            if /i "%%~nxp"=="vxprop.dll" del /f /q "%%~p" >nul 2>&1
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
