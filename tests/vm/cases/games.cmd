@echo off
rem The warning about games with an anti-cheat, on a real Windows (made-up games: tests/games/gamestest.c).
rem   vmq.sh games tests/vm/cases/games.cmd <vm,...> VistaExtSetup.exe gamestest-x86.exe
setlocal enableextensions enabledelayedexpansion
set "S=%~1\vxvm"
for %%i in (D E F G H I J K L M N O P) do if exist %%i:\vxresults.marker set "R=%%i:"
mode COM1:115200,n,8,1 >nul 2>&1
set "LOG=%R%\results.txt"
> "%LOG%" ver
start "" /wait "%S%\VistaExtSetup.exe" /quiet
taskkill /f /im EOSNotify.exe >nul 2>&1
ping -n 15 127.0.0.1 >nul
ver | find "6.2." >nul && (echo KEYS meta_l-d>COM1)
ping -n 4 127.0.0.1 >nul
taskkill /f /im vxtray.exe >nul 2>&1
md C:\made 2>nul
"%S%\gamestest-x86.exe" "%ProgramFiles%\VistaExt\vxtray.exe" C:\made >> "%LOG%" 2>&1
set "RC=!errorlevel!"
reg delete HKCU\SOFTWARE\VistaExt\Tray\Games /f >nul 2>&1
start "" "%ProgramFiles%\VistaExt\vxtray.exe"
ping -n 5 127.0.0.1 >nul
start "" "C:\made\Shooter\Binaries\Win64\shooter.exe" /window Shooter
ping -n 7 127.0.0.1 >nul
(echo SHOT 1-playing)>COM1
ping -n 4 127.0.0.1 >nul
(echo KEYS ret)>COM1
ping -n 4 127.0.0.1 >nul
taskkill /f /im shooter.exe >nul 2>&1
start "" "%ProgramFiles%\VistaExt\vxtray.exe" /run "C:\made\Second\second.exe" /window Second
ping -n 7 127.0.0.1 >nul
(echo SHOT 2-openwith)>COM1
ping -n 4 127.0.0.1 >nul
if !RC!==0 (>> "%LOG%" echo RESULT: 1 passed, 0 failed) else >> "%LOG%" echo RESULT: 0 passed, 1 failed
shutdown /s /t 3 /f
