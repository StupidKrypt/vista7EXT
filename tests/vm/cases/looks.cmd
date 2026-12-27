@echo off
rem A picture of every window of VistaExt's own, to look at them side by side.
rem   vmq.sh looks tests/vm/cases/looks.cmd <vm,...> VistaExtSetup.exe
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "B=x64"
if not exist "%SystemRoot%\SysWOW64" set "B=x86"
set "UI=%S%\bin\%B%\vmui.exe"
set "VX=%ProgramFiles%\VistaExt"
"%UI%" res 1024 768 >nul 2>&1
taskkill /f /im EOSNotify.exe >nul 2>&1
taskkill /f /im sidebar.exe >nul 2>&1
"%UI%" desktop >nul 2>&1
start "" "%S%\VistaExtSetup.exe"
call :shot 10 setup-1
"%UI%" key "VistaExt" 13
call :shot 5 setup-2
"%UI%" key "VistaExt" 13
call :shot 5 setup-3
taskkill /f /im VistaExtSetup.exe >nul 2>&1
start "" /wait "%S%\VistaExtSetup.exe" /quiet
call :shot 8 desktop
start "" "%VX%\vxtray.exe" /showflyout
call :shot 5 flyout
"%UI%" key "VistaExt" 27
start "" "%VX%\vxtray.exe" /showmenu
call :shot 4 menu
taskkill /f /im vxtray.exe >nul 2>&1
start "" "%VX%\vxcenter.exe"
call :shot 7 center
"%UI%" list > "%R%\center.txt"
taskkill /f /im vxcenter.exe >nul 2>&1
start "" "%VX%\vxcenter.exe" "%S%\bin\%B%\errtest.exe"
call :shot 7 center-program
taskkill /f /im vxcenter.exe >nul 2>&1
start "" "%SystemRoot%\System32\vxwatch.exe" /demo
call :shot 5 crash
"%UI%" list > "%R%\crash.txt"
taskkill /f /im vxwatch.exe >nul 2>&1
start "" "%VX%\VistaExtSetup.exe" /uninstall
if errorlevel 1 start "" "%S%\VistaExtSetup.exe" /uninstall
call :shot 7 uninstall
taskkill /f /im VistaExtSetup.exe >nul 2>&1
echo RESULT: 1 passed, 0 failed> "%R%\results.txt"
(echo done)>COM1
shutdown /s /t 3 /f
exit /b
:shot
ping -n %1 127.0.0.1 >nul
(echo SHOT %2)>COM1
ping -n 3 127.0.0.1 >nul
exit /b
